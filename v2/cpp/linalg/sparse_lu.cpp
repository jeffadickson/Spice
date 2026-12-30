#include "linalg/solver.hpp"

#if defined(SPICE_V2_HAS_AMD)
#include <amd.h>
#if defined(SPICE_V2_HAS_BTF)
#include <btf.h>
#endif
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <numeric>
#include <vector>

namespace spice::linalg {

namespace {

constexpr double kSparsePivotTol = 1.0e-30;
constexpr double kSparseRefineTrigger = 1.0e-12;
constexpr int kSparseMaxRefine = 3;

#if defined(SPICE_V2_HAS_AMD) && defined(SPICE_V2_HAS_BTF)
// BTF returns P*A*Q in upper block form. Extract only diagonal blocks
// for symbolic ordering. Numeric LU still sees every off-block coupling
// and selects pivots in physical row coordinates.
int order_blocks(int n, std::vector<int>& ap, std::vector<int>& ai,
                 std::vector<int>& order, std::size_t& block_count) {
    const auto size = order.size();
    std::vector<int> p(size), q(size), bounds(size + 1), work(5 * size);
    double effort = 0;
    int matches = 0;
    const int blocks = btf_order(n, ap.data(), ai.data(), 0, &effort, p.data(),
                                 q.data(), bounds.data(), &matches, work.data());
    // A deficient matching flags unmatched columns. Never use those as indices.
    if (matches != n || blocks < 1 || blocks > n || bounds[0] != 0 || bounds[blocks] != n)
        return AMD_INVALID;
    block_count = static_cast<std::size_t>(blocks);
    if (blocks == 1)
        return amd_order(n, ap.data(), ai.data(), order.data(), nullptr, nullptr);

    std::vector<int> inverse(size, -1), ptr, rows, permutation;
    for (int i = 0; i < n; ++i) {
        if (p[i] < 0 || p[i] >= n || inverse[p[i]] >= 0 || q[i] < 0 || q[i] >= n)
            return AMD_INVALID;
        inverse[p[i]] = i;
    }
    for (int b = 0; b < blocks; ++b) {
        const int begin = bounds[b], end = bounds[b + 1];
        if (end <= begin || end > n) return AMD_INVALID;
        if (end == begin + 1) {
            order[begin] = q[begin];
            continue;
        }
        ptr.assign(1, 0);
        rows.clear();
        for (int k = begin; k < end; ++k) {
            const int col = q[k];
            for (int j = ap[col]; j < ap[col + 1]; ++j) {
                const int row = inverse[ai[j]];
                if (row >= end) return AMD_INVALID;
                if (row >= begin) rows.push_back(row - begin);
            }
            // Row matching may destroy the original CSC sort order.
            std::sort(rows.begin() + ptr.back(), rows.end());
            ptr.push_back(static_cast<int>(rows.size()));
        }
        permutation.resize(static_cast<std::size_t>(end - begin));
        const int status = amd_order(end - begin, ptr.data(), rows.data(), permutation.data(), nullptr, nullptr);
        if (status != AMD_OK) return status;
        for (int k = begin; k < end; ++k) {
            const int local = permutation[k - begin];
            if (local < 0 || local >= end - begin) return AMD_INVALID;
            order[k] = q[begin + local];
        }
    }
    return AMD_OK;
}
#endif

/*
 * Pure C++20 left-looking Gilbert-Peierls sparse LU solver with partial pivoting
 * (real64 & complex64). Numeric work depends on fill and pivot order.
 * Keep a bounded symbolic prefix for successive matrices of the same
 * analyzed pattern (ARCH-LIN-003).
 */
template <typename Scalar>
class SparseLuImpl final {
public:
    explicit SparseLuImpl(BackendPreference ordering) : ordering_(ordering) {}

    std::string name() const {
        if (ordering_ == BackendPreference::SparseBtfAmd) return "sparse_btf_amd";
        if (ordering_ == BackendPreference::SparseAmd) return "sparse_amd";
        return ordering_ == BackendPreference::SparseDegree ? "sparse_degree" : "sparse_lu";
    }

    core::Diagnostic analyze(const core::CscPattern& pattern) {
        stats_.structural_blocks = 0;
        auto diag = pattern.validate();
        if (!diag.ok()) {
            analyzed_ = false;
            factored_ = false;
            return diag;
        }
        reach_.clear();
        l_cols_.clear();
        u_cols_.clear();
        pattern_ = pattern;
        n_ = pattern.dimension;
        // Static incidence degree defers highly connected columns. Keep
        // rows in physical order for partial pivoting and the original
        // matrix for residuals. Ties retain the input column order.
        analyzed_ = factored_ = false;
        order_.clear();
#if defined(SPICE_V2_HAS_AMD)
        if (ordering_ == BackendPreference::SparseAmd || ordering_ == BackendPreference::SparseBtfAmd) {
            // AMD forms the structural union A + transpose(A). Its output
            // maps elimination positions to original columns. Numeric LU
            // still selects rows independently by partial pivoting.
            constexpr auto max_index = std::numeric_limits<int>::max();
            if (n_ > static_cast<std::uint32_t>(max_index) || pattern.nnz() > static_cast<std::size_t>(max_index))
                return core::Diagnostic::error(core::StatusCode::ResourceExhausted, "AMD index range exceeded");
            // Validated CSC offsets end at nnz and each row is below n.
            const auto narrow = [](auto index) { return static_cast<int>(index); };
            std::vector<int> pointers(pattern.col_ptr.size()), rows(pattern.nnz());
            std::transform(pattern.col_ptr.begin(), pattern.col_ptr.end(), pointers.begin(), narrow);
            std::transform(pattern.row_idx.begin(), pattern.row_idx.end(), rows.begin(), narrow);
            if (rows.empty()) rows.push_back(0); // AMD requires a non-null array even for an empty pattern.
            std::vector<int> permutation(n_);
            int status = AMD_OK;
#if defined(SPICE_V2_HAS_BTF)
            if (ordering_ == BackendPreference::SparseBtfAmd) {
                status = order_blocks(static_cast<int>(n_), pointers, rows, permutation, stats_.structural_blocks);
            } else
#endif
            {
                status = amd_order(static_cast<int>(n_), pointers.data(), rows.data(),
                                   permutation.data(), nullptr, nullptr);
            }
            if (status != AMD_OK)
                return core::Diagnostic::error(status == AMD_OUT_OF_MEMORY ? core::StatusCode::ResourceExhausted
                                                                           : core::StatusCode::NumericalFailure,
                                               "AMD ordering failed");
            std::vector<bool> seen(n_);
            for (const auto index : permutation) {
                if (index < 0 || static_cast<std::uint32_t>(index) >= n_ || seen[index])
                    return core::Diagnostic::error(core::StatusCode::NumericalFailure, "invalid AMD permutation");
                seen[index] = true;
                order_.push_back(static_cast<std::uint32_t>(index));
            }
        }
#endif
        if (ordering_ == BackendPreference::SparseDegree) {
            std::vector<std::size_t> degree(n_, 0);
            for (auto row : pattern.row_idx) ++degree[row];
            order_.resize(n_);
            std::iota(order_.begin(), order_.end(), 0u);
            for (auto col : order_) degree[col] += pattern.col_ptr[col + 1] - pattern.col_ptr[col];
            std::stable_sort(order_.begin(), order_.end(),
                             [&](auto a, auto b) { return degree[a] < degree[b]; });
        }
        analyzed_ = true;
        factored_ = false;
        ++stats_.symbolic_analyses;
        return core::Diagnostic::success();
    }

    core::Diagnostic factor(std::span<const Scalar> values) {
        if (!analyzed_) {
            return core::Diagnostic::error(
                core::StatusCode::InvalidArgument, "factor() called before analyze()");
        }
        if (values.size() != pattern_.nnz()) {
            factored_ = false;
            return core::Diagnostic::error(
                core::StatusCode::InvalidArgument, "CSC value count mismatch");
        }
        // ARCH-QUAL-066. A live factor owns a finite, validated CSC snapshot
        // for this analysis. Compare every bit (including signed zero) before
        // reusing it. A changed RHS still requires a solve and error checks.
        if (factored_ && !values.empty() &&
            std::memcmp(values.data(), orig_values_.data(), values.size_bytes()) == 0) {
            ++stats_.factor_reuses;
            return core::Diagnostic::success();
        }
        for (const Scalar& v : values) {
            if (!is_finite_scalar(v)) {
                factored_ = false;
                return core::Diagnostic::error(
                    core::StatusCode::NumericalFailure, "nonfinite matrix entry");
            }
        }

        orig_values_.assign(values.begin(), values.end());

        /* L is stored by columns (strictly lower triangular, unit diagonal implicit).
         * U is stored by columns (upper triangular, diagonal stored separately in u_diag_).
         * row_perm_[orig_row] = pivot_step (or kUnassigned if row not yet pivoted). */
        constexpr std::uint32_t kUnassigned = std::numeric_limits<std::uint32_t>::max();
        row_perm_.assign(n_, kUnassigned);
        // On a numeric change only the reach order is eligible for replay.
        // A failed attempt cannot supply a complete symbolic trace.
        bool replay = factored_;
        factored_ = false;
        inv_row_perm_.resize(n_);
        l_cols_.resize(n_);
        u_cols_.resize(n_);
        u_diag_.resize(n_);
        // Cancellation can make symbolic reach much denser than the
        // factors. Retain at most 32 row indices per input entry overall.
        const auto prior_columns = reach_.size();
        std::size_t remaining = 32 * pattern_.nnz();
        Reach scratch;

        // Reset even after a singular column aborts a prior factorization.
        auto& work = numeric_;
        auto& visited_stamp = visited_;
        auto& stack = stack_;
        auto& dfs_pos = positions_;
        work.assign(n_, Scalar{0});
        visited_stamp.assign(n_, 0);
        stack.clear();
        dfs_pos.assign(n_, 0);
        for (std::uint32_t col = 0; col < n_; ++col) {
            const auto input_col = order_.empty() ? col : order_[col];
            const auto stamp = col + 1;
            replay = replay && col < prior_columns;
            if (remaining && col == reach_.size()) reach_.emplace_back();
            auto& [topo, candidates] = remaining ? reach_[col] : scratch;
            if (replay) {
                for (std::size_t k = pattern_.col_ptr[input_col]; k < pattern_.col_ptr[input_col + 1]; ++k)
                    work[pattern_.row_idx[k]] = values[k];
            } else {
                topo.clear();
                candidates.clear();
                /* Symbolic reach in L for column `col` (DFS over already-pivoted rows). */
                for (std::size_t k = pattern_.col_ptr[input_col]; k < pattern_.col_ptr[input_col + 1]; ++k) {
                    const std::uint32_t row = pattern_.row_idx[k];
                    work[row] = values[k];
                    if (visited_stamp[row] == stamp) continue;

                    const std::uint32_t p = row_perm_[row];
                    if (p == kUnassigned) {
                        visited_stamp[row] = stamp;
                        continue;
                    }

                    /* Iterative DFS from pivoted row `row` (factor column `p`). */
                    stack.clear();
                    stack.push_back(row);
                    visited_stamp[row] = stamp;
                    dfs_pos[row] = 0;

                    while (!stack.empty()) {
                        const std::uint32_t cur_row = stack.back();
                        const std::uint32_t cur_p = row_perm_[cur_row];
                        const auto& lcol = l_cols_[cur_p];
                        std::uint32_t& pos = dfs_pos[cur_row];
                        bool pushed = false;
                        while (pos < lcol.size()) {
                            const std::uint32_t next_row = lcol[pos++].first;
                            if (visited_stamp[next_row] != stamp) {
                                visited_stamp[next_row] = stamp;
                                if (row_perm_[next_row] != kUnassigned) {
                                    dfs_pos[next_row] = 0;
                                    stack.push_back(next_row);
                                    pushed = true;
                                    break;
                                }
                            }
                        }
                        if (!pushed) {
                            topo.push_back(cur_row);
                            stack.pop_back();
                        }
                    }
                }

                // Preserve first-encounter order for ties, including zero
                // candidates that may become nonzero on the next Newton step.
                auto collect = [&](std::uint32_t row) {
                    if (row_perm_[row] == kUnassigned && visited_stamp[row] == stamp) {
                        candidates.push_back(row);
                        visited_stamp[row] = 0;
                    }
                };
                for (std::size_t idx = topo.size(); idx-- > 0;)
                    for (const auto& entry : l_cols_[row_perm_[topo[idx]]]) collect(entry.first);
                for (std::size_t k = pattern_.col_ptr[input_col]; k < pattern_.col_ptr[input_col + 1]; ++k)
                    collect(pattern_.row_idx[k]);
            }

            /* Numeric sparse triangular solve: L * x = A(:, col) in reverse post-order. */
            for (std::size_t idx = topo.size(); idx-- > 0;) {
                const std::uint32_t r = topo[idx];
                const std::uint32_t p = row_perm_[r];
                const Scalar xj = work[r];
                if (xj == Scalar{0}) continue;
                for (const auto& [l_row, l_val] : l_cols_[p]) {
                    work[l_row] -= l_val * xj;
                }
            }

            /* Separate upper entries (already pivoted) and unpivoted candidates. */
            std::uint32_t pivot_row = kUnassigned;
            double max_abs = -1.0;

            /* Collect all rows touched during reach: pivoted ones go to U, unpivoted to L. */
            auto& ucol = u_cols_[col];
            auto& lcol = lower_scratch_;
            ucol.clear();
            ucol.reserve(topo.size());

            for (std::size_t idx = topo.size(); idx-- > 0;) {
                const std::uint32_t r = topo[idx];
                const Scalar val = work[r];
                if (val != Scalar{0}) {
                    ucol.emplace_back(row_perm_[r], val);
                }
                work[r] = Scalar{0};
            }
            // The next column depends on the pivot and ordered nonzero
            // lower rows. Cancellation can remove an edge without a pivot change.
            std::size_t count = 0;
            for (const auto row : candidates) {
                const Scalar value = work[row];
                work[row] = Scalar{0};
                const double magnitude = std::abs(value);
                if (magnitude > max_abs) {
                    max_abs = magnitude;
                    pivot_row = row;
                }
                if (value != Scalar{0}) {
                    if (count == lcol.size()) lcol.emplace_back(row, value);
                    else lcol[count] = {row, value};
                    ++count;
                }
            }
            lcol.resize(count);

            if (pivot_row == kUnassigned || !std::isfinite(max_abs) || max_abs <= kSparsePivotTol) {
                factored_ = false;
                return core::Diagnostic::error(
                    core::StatusCode::NumericalFailure, "singular matrix in SparseLu");
            }

            replay = replay && inv_row_perm_[col] == pivot_row;
            row_perm_[pivot_row] = col;
            inv_row_perm_[col] = pivot_row;

            /* Extract pivot value from lcol and scale remaining strictly lower entries. */
            Scalar pivot_val{0};
            std::size_t write_idx = 0;
            for (std::size_t i = 0; i < lcol.size(); ++i) {
                if (lcol[i].first == pivot_row) {
                    pivot_val = lcol[i].second;
                } else {
                    lcol[write_idx++] = lcol[i];
                }
            }
            lcol.resize(write_idx);
            u_diag_[col] = pivot_val;
            for (auto& entry : lcol) {
                entry.second /= pivot_val;
            }
            const auto& prior = l_cols_[col];
            replay = replay && std::equal(lcol.begin(), lcol.end(), prior.begin(), prior.end(),
                                          [](const auto& a, const auto& b) { return a.first == b.first; });
            // The previous column buffer becomes scratch. Retain its capacity
            // and avoid copying the scaled lower entries on every refactor.
            // Bound capacity drift on uneven columns (one dense column
            // must not gradually turn all its sparse neighbors dense).
            if (lcol.capacity() <= 2 * lcol.size() + 8)
                l_cols_[col].swap(lcol);
            else
                l_cols_[col].assign(lcol.begin(), lcol.end());

            if (remaining) {
                const auto cost = topo.capacity() + candidates.capacity();
                if (cost >= remaining) {
                    reach_.resize(cost == remaining ? col + 1 : col);
                    remaining = 0;
                    replay = false;
                } else {
                    remaining -= cost;
                }
            }
        }

        factored_ = true;
        ++stats_.numeric_factorizations;
        return core::Diagnostic::success();
    }

    core::Diagnostic solve(std::span<const Scalar> rhs, std::span<Scalar> out_x) {
        if (!factored_) {
            return core::Diagnostic::error(
                core::StatusCode::InvalidArgument, "solve() called without valid numeric factors");
        }
        if (rhs.size() != n_ || out_x.size() != n_) {
            return core::Diagnostic::error(
                core::StatusCode::InvalidArgument, "RHS or output vector dimension mismatch");
        }
        for (const Scalar& v : rhs) {
            if (!is_finite_scalar(v)) {
                return core::Diagnostic::error(
                    core::StatusCode::NumericalFailure, "nonfinite RHS entry");
            }
        }

        solve_with_factors(rhs, out_x);
        for (const Scalar& v : out_x) {
            if (!is_finite_scalar(v)) {
                return core::Diagnostic::error(
                    core::StatusCode::NumericalFailure, "nonfinite SparseLu solution");
            }
        }

        double best_err = compute_backward_error(out_x, rhs);
        if (best_err > kSparseRefineTrigger) {
            std::vector<Scalar> residual(n_);
            std::vector<Scalar> dx(n_);
            std::vector<Scalar> candidate(n_);
            for (int iter = 0; iter < kSparseMaxRefine && best_err > kSparseRefineTrigger; ++iter) {
                compute_residual(out_x, rhs, residual);
                solve_with_factors(residual, dx);
                bool finite = true;
                for (std::uint32_t i = 0; i < n_; ++i) {
                    candidate[i] = out_x[i] + dx[i];
                    if (!is_finite_scalar(candidate[i])) {
                        finite = false;
                        break;
                    }
                }
                if (!finite) break;
                const double cand_err = compute_backward_error(candidate, rhs);
                if (cand_err < best_err) {
                    std::copy(candidate.begin(), candidate.end(), out_x.begin());
                    best_err = cand_err;
                } else {
                    break;
                }
            }
        }

        ++stats_.solves;
        return core::Diagnostic::success();
    }

    [[nodiscard]] SolverStats stats() const noexcept { return stats_; }

private:
    static bool is_finite_scalar(double v) noexcept { return std::isfinite(v); }
    static bool is_finite_scalar(Complex v) noexcept {
        return std::isfinite(v.real()) && std::isfinite(v.imag());
    }

    void solve_with_factors(std::span<const Scalar> rhs, std::span<Scalar> out_x) {
        /* Forward solve L * y = rhs in original-row space (L entries are indexed by original row). */
        // Factor work is dead until the next factorization.
        auto& y = numeric_;
        y.assign(rhs.begin(), rhs.end());
        for (std::uint32_t col = 0; col < n_; ++col) {
            const std::uint32_t piv_row = inv_row_perm_[col];
            const Scalar y_col = y[piv_row];
            out_x[col] = y_col;
            if (y_col == Scalar{0}) continue;
            for (const auto& [l_row, l_val] : l_cols_[col]) {
                y[l_row] -= l_val * y_col;
            }
        }
        /* Backward solve U * x = P * y (U rows are indexed by pivot step `0..col-1`). */
        for (std::uint32_t col = n_; col-- > 0;) {
            const Scalar x_col = out_x[col] / u_diag_[col];
            out_x[col] = x_col;
            if (x_col == Scalar{0}) continue;
            for (const auto& [u_row, u_val] : u_cols_[col]) {
                out_x[u_row] -= u_val * x_col;
            }
        }
        // Restore physical unknown order for both solves and refinement.
        if (!order_.empty()) {
            for (std::uint32_t col = 0; col < n_; ++col) y[order_[col]] = out_x[col];
            std::copy(y.begin(), y.end(), out_x.begin());
        }
    }

    void compute_residual(
        std::span<const Scalar> x,
        std::span<const Scalar> rhs,
        std::vector<Scalar>& out_res) const {
        out_res.assign(rhs.begin(), rhs.end());
        for (std::uint32_t col = 0; col < n_; ++col) {
            const Scalar xj = x[col];
            for (std::size_t k = pattern_.col_ptr[col]; k < pattern_.col_ptr[col + 1]; ++k) {
                out_res[pattern_.row_idx[k]] -= orig_values_[k] * xj;
            }
        }
    }

    double compute_backward_error(
        std::span<const Scalar> x,
        std::span<const Scalar> rhs) const noexcept {
        if constexpr (std::is_same_v<Scalar, double>) {
            return real_backward_error(pattern_, orig_values_, x, rhs);
        } else {
            return complex_backward_error(pattern_, orig_values_, x, rhs);
        }
    }

    BackendPreference ordering_;
    std::vector<std::uint32_t> order_;
    core::CscPattern pattern_;
    std::uint32_t n_{0};
    bool analyzed_{false};
    bool factored_{false};
    std::vector<Scalar> orig_values_;
    std::vector<std::uint32_t> row_perm_;
    std::vector<std::uint32_t> inv_row_perm_;
    std::vector<std::vector<std::pair<std::uint32_t, Scalar>>> l_cols_;
    std::vector<std::vector<std::pair<std::uint32_t, Scalar>>> u_cols_;
    struct Reach {
        std::vector<std::uint32_t> topo;
        std::vector<std::uint32_t> candidates;
    };
    std::vector<Reach> reach_;
    std::vector<std::pair<std::uint32_t, Scalar>> lower_scratch_;
    std::vector<Scalar> numeric_;
    std::vector<std::uint32_t> visited_, stack_, positions_;
    std::vector<Scalar> u_diag_;
    SolverStats stats_;
};

class SparseRealSolver final : public RealLinearSolver {
public:
    explicit SparseRealSolver(BackendPreference ordered) : impl_(ordered) {}
    std::string name() const override { return impl_.name(); }
    core::Diagnostic analyze(const core::CscPattern& pattern) override { return impl_.analyze(pattern); }
    core::Diagnostic factor(std::span<const double> values) override { return impl_.factor(values); }
    core::Diagnostic solve(std::span<const double> rhs, std::span<double> out_x) override {
        return impl_.solve(rhs, out_x);
    }
    SolverStats stats() const noexcept override { return impl_.stats(); }

private:
    SparseLuImpl<double> impl_;
};

class SparseComplexSolver final : public ComplexLinearSolver {
public:
    explicit SparseComplexSolver(BackendPreference ordered) : impl_(ordered) {}
    std::string name() const override { return impl_.name(); }
    core::Diagnostic analyze(const core::CscPattern& pattern) override { return impl_.analyze(pattern); }
    core::Diagnostic factor(std::span<const Complex> values) override { return impl_.factor(values); }
    core::Diagnostic solve(std::span<const Complex> rhs, std::span<Complex> out_x) override {
        return impl_.solve(rhs, out_x);
    }
    SolverStats stats() const noexcept override { return impl_.stats(); }

private:
    SparseLuImpl<Complex> impl_;
};

}  // namespace

std::unique_ptr<RealLinearSolver> make_sparse_real_solver(BackendPreference ordered) {
    return std::make_unique<SparseRealSolver>(ordered);
}

std::unique_ptr<ComplexLinearSolver> make_sparse_complex_solver(BackendPreference ordered) {
    return std::make_unique<SparseComplexSolver>(ordered);
}

}  // namespace spice::linalg
