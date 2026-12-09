#pragma once

/*
 * C++26 std::simd Data-Parallel Numerical Kernels (spice::simd).
 *
 * Provides contract-checked, hardware-vectorized double-precision kernels for
 * SPICE MNA/Newton/DenseLU/Harmonic-Balance hot loops with a 3-tier backend:
 *   1. ISO C++26 <simd> (P1928: std::simd::vec<double>) when __cpp_lib_simd >= 202506L.
 *   2. ISO Parallelism TS v2 <experimental/simd> (std::experimental::native_simd<double>,
 *      the direct predecessor of C++26 std::simd — active on GCC 14+ and Clang 20+ libstdc++).
 *   3. Hardware AVX2 / SSE2 intrinsics (<immintrin.h>) on MSVC /std:c++latest (or scalar fallback).
 *
 * IEEE 754 semantics:
 *   - Strict finite-value propagation: any NaN or +/-Inf returns false (for fill kernels)
 *     or +Inf (for infinity norms), matching the scalar Newton/LU convergence contracts.
 *   - Deterministic tail handling for arbitrary non-multiple-of-lane vector lengths.
 */

#include "core/contracts.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <string_view>

#if __has_include(<simd>) && defined(__cpp_lib_simd) && __cpp_lib_simd >= 202506L
    #include <simd>
    #define SPICE_SIMD_BACKEND_STD_CPP26 1
    #define SPICE_SIMD_BACKEND_EXP_TS2 0
    #define SPICE_SIMD_BACKEND_AVX2 0
    #define SPICE_SIMD_BACKEND_SSE2 0
#elif __has_include(<experimental/simd>) && !(defined(__clang__) && defined(__AVX512F__))
    // Note: libstdc++ <experimental/simd> hits an internal GCC-only static_assert
    // in bits/simd_x86.h when compiled by Clang / Intel icpx with __AVX512F__ enabled.
    // On Clang/icpx + AVX-512, fall through to hardware <immintrin.h> AVX2+FMA intrinsics.
    #include <experimental/simd>
    #define SPICE_SIMD_BACKEND_STD_CPP26 0
    #define SPICE_SIMD_BACKEND_EXP_TS2 1
    #define SPICE_SIMD_BACKEND_AVX2 0
    #define SPICE_SIMD_BACKEND_SSE2 0
#elif defined(__AVX2__)
    #include <immintrin.h>
    #define SPICE_SIMD_BACKEND_STD_CPP26 0
    #define SPICE_SIMD_BACKEND_EXP_TS2 0
    #define SPICE_SIMD_BACKEND_AVX2 1
    #define SPICE_SIMD_BACKEND_SSE2 0
#elif defined(_M_X64) || defined(__SSE2__)
    #include <emmintrin.h>
    #define SPICE_SIMD_BACKEND_STD_CPP26 0
    #define SPICE_SIMD_BACKEND_EXP_TS2 0
    #define SPICE_SIMD_BACKEND_AVX2 0
    #define SPICE_SIMD_BACKEND_SSE2 1
#else
    #define SPICE_SIMD_BACKEND_STD_CPP26 0
    #define SPICE_SIMD_BACKEND_EXP_TS2 0
    #define SPICE_SIMD_BACKEND_AVX2 0
    #define SPICE_SIMD_BACKEND_SSE2 0
#endif

namespace spice::simd {

#if SPICE_SIMD_BACKEND_STD_CPP26
namespace stdsimd = std::simd;
using DoubleVec = stdsimd::vec<double>;
inline constexpr std::string_view kSimdBackendName = "std::simd";
inline constexpr std::size_t kDoubleLanes = DoubleVec::size();
#elif SPICE_SIMD_BACKEND_EXP_TS2
namespace stdx = std::experimental;
using DoubleVec = stdx::native_simd<double>;
inline constexpr std::string_view kSimdBackendName = "std::experimental::simd";
inline constexpr std::size_t kDoubleLanes = DoubleVec::size();
#elif SPICE_SIMD_BACKEND_AVX2
inline constexpr std::string_view kSimdBackendName = "avx2-intrinsics";
inline constexpr std::size_t kDoubleLanes = 4;
#elif SPICE_SIMD_BACKEND_SSE2
inline constexpr std::string_view kSimdBackendName = "sse2-intrinsics";
inline constexpr std::size_t kDoubleLanes = 2;
#else
inline constexpr std::string_view kSimdBackendName = "scalar";
inline constexpr std::size_t kDoubleLanes = 1;
#endif

static_assert(kDoubleLanes >= 1, "SIMD double lane count must be at least 1");

namespace detail {

[[nodiscard]] bool runtime_avx2_fma_supported() noexcept;
[[nodiscard]] std::string_view runtime_isa_name() noexcept;
[[nodiscard]] std::size_t runtime_double_lanes() noexcept;

void axpy_avx2(double* y, double alpha, const double* x, std::size_t n) noexcept;
[[nodiscard]] bool linear_combine2_avx2(
    double* out, double a, const double* x, double b, const double* y, std::size_t n) noexcept;
[[nodiscard]] bool linear_combine2_add_avx2(
    double* out, double a, const double* x, double b, const double* y, const double* bias, std::size_t n) noexcept;
void negated_limiting_rhs_avx2(
    double* rhs, const double* res, double f_scale, const double* f_lim,
    double alpha, const double* q_lim, std::size_t n) noexcept;
[[nodiscard]] double dot_avx2(const double* a, const double* b, std::size_t n) noexcept;
[[nodiscard]] double max_abs_avx2(const double* x, std::size_t n) noexcept;
[[nodiscard]] double scaled_residual_segment_avx2(
    const double* res, const double* x, std::size_t n, double abstol, double reltol) noexcept;
[[nodiscard]] double scaled_update_segment_avx2(
    const double* x, const double* dx, std::size_t n, double abstol, double reltol) noexcept;
void exp_batch_avx2(double* out, const double* x, std::size_t n) noexcept;
void shockley_diode_batch_avx2(
    std::size_t count, const double* vd, const double* is_eff, const double* inv_nvt,
    const double* gmin, const double* tt_s, double* out_i, double* out_g,
    double* out_q, double* out_c) noexcept;
void mosfet_l1_channel_batch_avx2(
    std::size_t count, const double* vgs, const double* vds, const double* vbs,
    const double* vth0_mag, const double* gamma, const double* phi, const double* sqrt_phi,
    const double* beta, const double* lambda, const double* c_ox_tot,
    double* out_ids, double* out_gm, double* out_gds, double* out_gmb,
    double* out_qd, double* out_qs,
    double* out_dqd_dvgs, double* out_dqd_dvds, double* out_dqd_dvbs,
    double* out_dqs_dvgs, double* out_dqs_dvds, double* out_dqs_dvbs) noexcept;

}  // namespace detail

/* Runtime ISA & active lane-width introspection (reports avx2+fma / 4 lanes when CPU supports it). */
[[nodiscard]] inline bool runtime_avx2_fma_active() noexcept {
    return detail::runtime_avx2_fma_supported();
}
[[nodiscard]] inline std::string_view runtime_isa_name() noexcept {
    return detail::runtime_isa_name();
}
[[nodiscard]] inline std::size_t runtime_double_lanes() noexcept {
    return detail::runtime_double_lanes();
}

/*
 * y[i] += alpha * x[i] for i in [0, y.size()).
 * Used in DenseLu row elimination and Newton state updates.
 */
inline void axpy(
    std::span<double> y,
    double alpha,
    std::span<const double> x) noexcept {
    SPICE_CONTRACT_PRE(y.size() == x.size());
    SPICE_CONTRACT_PRE(std::isfinite(alpha));
    const std::size_t n = y.size();
    if (n >= 4 && detail::runtime_avx2_fma_supported()) {
        detail::axpy_avx2(y.data(), alpha, x.data(), n);
        return;
    }
    std::size_t i = 0;

#if SPICE_SIMD_BACKEND_STD_CPP26
    const DoubleVec va(alpha);
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        const auto vx = stdsimd::unchecked_load<DoubleVec>(x.subspan(i, kDoubleLanes));
        auto vy = stdsimd::unchecked_load<DoubleVec>(y.subspan(i, kDoubleLanes));
        vy += va * vx;
        stdsimd::unchecked_store(vy, y.subspan(i, kDoubleLanes));
    }
#elif SPICE_SIMD_BACKEND_EXP_TS2
    const DoubleVec va(alpha);
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        DoubleVec vx(x.data() + i, stdx::element_aligned);
        DoubleVec vy(y.data() + i, stdx::element_aligned);
        vy += va * vx;
        vy.copy_to(y.data() + i, stdx::element_aligned);
    }
#elif SPICE_SIMD_BACKEND_AVX2
    const __m256d va = _mm256_set1_pd(alpha);
    for (; i + 4 <= n; i += 4) {
        const __m256d vx = _mm256_loadu_pd(x.data() + i);
        const __m256d vy = _mm256_loadu_pd(y.data() + i);
        const __m256d vr = _mm256_add_pd(vy, _mm256_mul_pd(va, vx));
        _mm256_storeu_pd(y.data() + i, vr);
    }
#elif SPICE_SIMD_BACKEND_SSE2
    const __m128d va = _mm_set1_pd(alpha);
    for (; i + 2 <= n; i += 2) {
        const __m128d vx = _mm_loadu_pd(x.data() + i);
        const __m128d vy = _mm_loadu_pd(y.data() + i);
        const __m128d vr = _mm_add_pd(vy, _mm_mul_pd(va, vx));
        _mm_storeu_pd(y.data() + i, vr);
    }
#endif

    for (; i < n; ++i) {
        y[i] += alpha * x[i];
    }
}

/*
 * out[i] = a * x[i] + b * y[i], returning false immediately if any result is nonfinite.
 * Used in Newton Jacobian assembly: J = f_scale * G + alpha * C.
 */
[[nodiscard]] inline bool linear_combine2(
    std::span<double> out,
    double a,
    std::span<const double> x,
    double b,
    std::span<const double> y) noexcept {
    SPICE_CONTRACT_PRE(out.size() == x.size());
    SPICE_CONTRACT_PRE(out.size() == y.size());
    SPICE_CONTRACT_PRE(std::isfinite(a) && std::isfinite(b));
    const std::size_t n = out.size();
    if (n >= 4 && detail::runtime_avx2_fma_supported()) {
        return detail::linear_combine2_avx2(out.data(), a, x.data(), b, y.data(), n);
    }
    std::size_t i = 0;

#if SPICE_SIMD_BACKEND_STD_CPP26
    const DoubleVec va(a);
    const DoubleVec vb(b);
    const DoubleVec vmax(std::numeric_limits<double>::max());
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        const auto vx = stdsimd::unchecked_load<DoubleVec>(x.subspan(i, kDoubleLanes));
        const auto vy = stdsimd::unchecked_load<DoubleVec>(y.subspan(i, kDoubleLanes));
        const DoubleVec vr = va * vx + vb * vy;
        if (!stdsimd::all_of(std::abs(vr) <= vmax)) [[unlikely]] {
            return false;
        }
        stdsimd::unchecked_store(vr, out.subspan(i, kDoubleLanes));
    }
#elif SPICE_SIMD_BACKEND_EXP_TS2
    const DoubleVec va(a);
    const DoubleVec vb(b);
    const DoubleVec vmax(std::numeric_limits<double>::max());
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        DoubleVec vx(x.data() + i, stdx::element_aligned);
        DoubleVec vy(y.data() + i, stdx::element_aligned);
        const DoubleVec vr = va * vx + vb * vy;
        if (!stdx::all_of(stdx::abs(vr) <= vmax)) [[unlikely]] {
            return false;
        }
        vr.copy_to(out.data() + i, stdx::element_aligned);
    }
#elif SPICE_SIMD_BACKEND_AVX2
    const __m256d va = _mm256_set1_pd(a);
    const __m256d vb = _mm256_set1_pd(b);
    const __m256d vsign = _mm256_set1_pd(-0.0);
    const __m256d vmax = _mm256_set1_pd(std::numeric_limits<double>::max());
    for (; i + 4 <= n; i += 4) {
        const __m256d vx = _mm256_loadu_pd(x.data() + i);
        const __m256d vy = _mm256_loadu_pd(y.data() + i);
        const __m256d vr = _mm256_add_pd(_mm256_mul_pd(va, vx), _mm256_mul_pd(vb, vy));
        const __m256d vabs = _mm256_andnot_pd(vsign, vr);
        if (_mm256_movemask_pd(_mm256_cmp_pd(vabs, vmax, _CMP_LE_OQ)) != 0xF) [[unlikely]] {
            return false;
        }
        _mm256_storeu_pd(out.data() + i, vr);
    }
#elif SPICE_SIMD_BACKEND_SSE2
    const __m128d va = _mm_set1_pd(a);
    const __m128d vb = _mm_set1_pd(b);
    const __m128d vsign = _mm_set1_pd(-0.0);
    const __m128d vmax = _mm_set1_pd(std::numeric_limits<double>::max());
    for (; i + 2 <= n; i += 2) {
        const __m128d vx = _mm_loadu_pd(x.data() + i);
        const __m128d vy = _mm_loadu_pd(y.data() + i);
        const __m128d vr = _mm_add_pd(_mm_mul_pd(va, vx), _mm_mul_pd(vb, vy));
        const __m128d vabs = _mm_andnot_pd(vsign, vr);
        if (_mm_movemask_pd(_mm_cmple_pd(vabs, vmax)) != 0x3) [[unlikely]] {
            return false;
        }
        _mm_storeu_pd(out.data() + i, vr);
    }
#endif

    for (; i < n; ++i) {
        const double v = a * x[i] + b * y[i];
        if (!std::isfinite(v)) [[unlikely]] {
            return false;
        }
        out[i] = v;
    }
    return true;
}

/*
 * out[i] = a * x[i] + b * y[i] + bias[i], returning false if any result is nonfinite.
 * Used in Newton transient DAE residual assembly: R = f_scale * F + alpha * Q + history.
 */
[[nodiscard]] inline bool linear_combine2_add(
    std::span<double> out,
    double a,
    std::span<const double> x,
    double b,
    std::span<const double> y,
    std::span<const double> bias) noexcept {
    SPICE_CONTRACT_PRE(out.size() == x.size());
    SPICE_CONTRACT_PRE(out.size() == y.size());
    SPICE_CONTRACT_PRE(out.size() == bias.size());
    SPICE_CONTRACT_PRE(std::isfinite(a) && std::isfinite(b));
    const std::size_t n = out.size();
    if (n >= 4 && detail::runtime_avx2_fma_supported()) {
        return detail::linear_combine2_add_avx2(out.data(), a, x.data(), b, y.data(), bias.data(), n);
    }
    std::size_t i = 0;

#if SPICE_SIMD_BACKEND_STD_CPP26
    const DoubleVec va(a);
    const DoubleVec vb(b);
    const DoubleVec vmax(std::numeric_limits<double>::max());
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        const auto vx = stdsimd::unchecked_load<DoubleVec>(x.subspan(i, kDoubleLanes));
        const auto vy = stdsimd::unchecked_load<DoubleVec>(y.subspan(i, kDoubleLanes));
        const auto vc = stdsimd::unchecked_load<DoubleVec>(bias.subspan(i, kDoubleLanes));
        const DoubleVec vr = va * vx + vb * vy + vc;
        if (!stdsimd::all_of(std::abs(vr) <= vmax)) [[unlikely]] {
            return false;
        }
        stdsimd::unchecked_store(vr, out.subspan(i, kDoubleLanes));
    }
#elif SPICE_SIMD_BACKEND_EXP_TS2
    const DoubleVec va(a);
    const DoubleVec vb(b);
    const DoubleVec vmax(std::numeric_limits<double>::max());
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        DoubleVec vx(x.data() + i, stdx::element_aligned);
        DoubleVec vy(y.data() + i, stdx::element_aligned);
        DoubleVec vc(bias.data() + i, stdx::element_aligned);
        const DoubleVec vr = va * vx + vb * vy + vc;
        if (!stdx::all_of(stdx::abs(vr) <= vmax)) [[unlikely]] {
            return false;
        }
        vr.copy_to(out.data() + i, stdx::element_aligned);
    }
#elif SPICE_SIMD_BACKEND_AVX2
    const __m256d va = _mm256_set1_pd(a);
    const __m256d vb = _mm256_set1_pd(b);
    const __m256d vsign = _mm256_set1_pd(-0.0);
    const __m256d vmax = _mm256_set1_pd(std::numeric_limits<double>::max());
    for (; i + 4 <= n; i += 4) {
        const __m256d vx = _mm256_loadu_pd(x.data() + i);
        const __m256d vy = _mm256_loadu_pd(y.data() + i);
        const __m256d vc = _mm256_loadu_pd(bias.data() + i);
        const __m256d vr = _mm256_add_pd(
            _mm256_add_pd(_mm256_mul_pd(va, vx), _mm256_mul_pd(vb, vy)), vc);
        const __m256d vabs = _mm256_andnot_pd(vsign, vr);
        if (_mm256_movemask_pd(_mm256_cmp_pd(vabs, vmax, _CMP_LE_OQ)) != 0xF) [[unlikely]] {
            return false;
        }
        _mm256_storeu_pd(out.data() + i, vr);
    }
#elif SPICE_SIMD_BACKEND_SSE2
    const __m128d va = _mm_set1_pd(a);
    const __m128d vb = _mm_set1_pd(b);
    const __m128d vsign = _mm_set1_pd(-0.0);
    const __m128d vmax = _mm_set1_pd(std::numeric_limits<double>::max());
    for (; i + 2 <= n; i += 2) {
        const __m128d vx = _mm_loadu_pd(x.data() + i);
        const __m128d vy = _mm_loadu_pd(y.data() + i);
        const __m128d vc = _mm_loadu_pd(bias.data() + i);
        const __m128d vr = _mm_add_pd(
            _mm_add_pd(_mm_mul_pd(va, vx), _mm_mul_pd(vb, vy)), vc);
        const __m128d vabs = _mm_andnot_pd(vsign, vr);
        if (_mm_movemask_pd(_mm_cmple_pd(vabs, vmax)) != 0x3) [[unlikely]] {
            return false;
        }
        _mm_storeu_pd(out.data() + i, vr);
    }
#endif

    for (; i < n; ++i) {
        const double v = a * x[i] + b * y[i] + bias[i];
        if (!std::isfinite(v)) [[unlikely]] {
            return false;
        }
        out[i] = v;
    }
    return true;
}

/*
 * rhs[i] = -(res[i] + f_scale * f_lim[i] + alpha * q_lim[i]).
 * Used in Newton OSDI $limit right-hand-side assembly.
 */
inline void negated_limiting_rhs(
    std::span<double> rhs,
    std::span<const double> res,
    double f_scale,
    std::span<const double> f_lim,
    double alpha,
    std::span<const double> q_lim) noexcept {
    SPICE_CONTRACT_PRE(rhs.size() == res.size());
    SPICE_CONTRACT_PRE(rhs.size() == f_lim.size());
    SPICE_CONTRACT_PRE(rhs.size() == q_lim.size());
    const std::size_t n = rhs.size();
    if (n >= 4 && detail::runtime_avx2_fma_supported()) {
        detail::negated_limiting_rhs_avx2(rhs.data(), res.data(), f_scale, f_lim.data(), alpha, q_lim.data(), n);
        return;
    }
    std::size_t i = 0;

#if SPICE_SIMD_BACKEND_STD_CPP26
    const DoubleVec vfs(f_scale);
    const DoubleVec val(alpha);
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        const auto vr = stdsimd::unchecked_load<DoubleVec>(res.subspan(i, kDoubleLanes));
        const auto vfl = stdsimd::unchecked_load<DoubleVec>(f_lim.subspan(i, kDoubleLanes));
        const auto vql = stdsimd::unchecked_load<DoubleVec>(q_lim.subspan(i, kDoubleLanes));
        const DoubleVec vout = -(vr + vfs * vfl + val * vql);
        stdsimd::unchecked_store(vout, rhs.subspan(i, kDoubleLanes));
    }
#elif SPICE_SIMD_BACKEND_EXP_TS2
    const DoubleVec vfs(f_scale);
    const DoubleVec val(alpha);
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        DoubleVec vr(res.data() + i, stdx::element_aligned);
        DoubleVec vfl(f_lim.data() + i, stdx::element_aligned);
        DoubleVec vql(q_lim.data() + i, stdx::element_aligned);
        const DoubleVec vout = -(vr + vfs * vfl + val * vql);
        vout.copy_to(rhs.data() + i, stdx::element_aligned);
    }
#elif SPICE_SIMD_BACKEND_AVX2
    const __m256d vfs = _mm256_set1_pd(f_scale);
    const __m256d val = _mm256_set1_pd(alpha);
    const __m256d vneg = _mm256_set1_pd(-0.0);
    for (; i + 4 <= n; i += 4) {
        const __m256d vr = _mm256_loadu_pd(res.data() + i);
        const __m256d vfl = _mm256_loadu_pd(f_lim.data() + i);
        const __m256d vql = _mm256_loadu_pd(q_lim.data() + i);
        const __m256d vsum = _mm256_add_pd(
            vr, _mm256_add_pd(_mm256_mul_pd(vfs, vfl), _mm256_mul_pd(val, vql)));
        _mm256_storeu_pd(rhs.data() + i, _mm256_xor_pd(vsum, vneg));
    }
#elif SPICE_SIMD_BACKEND_SSE2
    const __m128d vfs = _mm_set1_pd(f_scale);
    const __m128d val = _mm_set1_pd(alpha);
    const __m128d vneg = _mm_set1_pd(-0.0);
    for (; i + 2 <= n; i += 2) {
        const __m128d vr = _mm_loadu_pd(res.data() + i);
        const __m128d vfl = _mm_loadu_pd(f_lim.data() + i);
        const __m128d vql = _mm_loadu_pd(q_lim.data() + i);
        const __m128d vsum = _mm_add_pd(
            vr, _mm_add_pd(_mm_mul_pd(vfs, vfl), _mm_mul_pd(val, vql)));
        _mm_storeu_pd(rhs.data() + i, _mm_xor_pd(vsum, vneg));
    }
#endif

    for (; i < n; ++i) {
        rhs[i] = -(res[i] + f_scale * f_lim[i] + alpha * q_lim[i]);
    }
}

/*
 * Inner product sum_i a[i] * b[i].
 * Used in DenseLu triangular substitution and Harmonic Balance DFT projections.
 */
[[nodiscard]] inline double dot(
    std::span<const double> a,
    std::span<const double> b) noexcept {
    SPICE_CONTRACT_PRE(a.size() == b.size());
    const std::size_t n = a.size();
    if (n >= 4 && detail::runtime_avx2_fma_supported()) {
        return detail::dot_avx2(a.data(), b.data(), n);
    }
    std::size_t i = 0;
    double sum = 0.0;

#if SPICE_SIMD_BACKEND_STD_CPP26
    DoubleVec acc(0.0);
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        const auto va = stdsimd::unchecked_load<DoubleVec>(a.subspan(i, kDoubleLanes));
        const auto vb = stdsimd::unchecked_load<DoubleVec>(b.subspan(i, kDoubleLanes));
        acc += va * vb;
    }
    sum = stdsimd::reduce(acc);
#elif SPICE_SIMD_BACKEND_EXP_TS2
    DoubleVec acc(0.0);
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        DoubleVec va(a.data() + i, stdx::element_aligned);
        DoubleVec vb(b.data() + i, stdx::element_aligned);
        acc += va * vb;
    }
    sum = stdx::reduce(acc);
#elif SPICE_SIMD_BACKEND_AVX2
    __m256d acc = _mm256_setzero_pd();
    for (; i + 4 <= n; i += 4) {
        const __m256d va = _mm256_loadu_pd(a.data() + i);
        const __m256d vb = _mm256_loadu_pd(b.data() + i);
        acc = _mm256_add_pd(acc, _mm256_mul_pd(va, vb));
    }
    alignas(32) double tmp[4];
    _mm256_store_pd(tmp, acc);
    sum = (tmp[0] + tmp[1]) + (tmp[2] + tmp[3]);
#elif SPICE_SIMD_BACKEND_SSE2
    __m128d acc = _mm_setzero_pd();
    for (; i + 2 <= n; i += 2) {
        const __m128d va = _mm_loadu_pd(a.data() + i);
        const __m128d vb = _mm_loadu_pd(b.data() + i);
        acc = _mm_add_pd(acc, _mm_mul_pd(va, vb));
    }
    alignas(16) double tmp[2];
    _mm_store_pd(tmp, acc);
    sum = tmp[0] + tmp[1];
#endif

    for (; i < n; ++i) {
        sum += a[i] * b[i];
    }
    return sum;
}

/*
 * Infinity norm max_i |x[i]|, returning +Inf if any element is nonfinite.
 */
[[nodiscard]] inline double max_abs(std::span<const double> x) noexcept {
    const std::size_t n = x.size();
    if (n >= 4 && detail::runtime_avx2_fma_supported()) {
        return detail::max_abs_avx2(x.data(), n);
    }
    std::size_t i = 0;
    double worst = 0.0;

#if SPICE_SIMD_BACKEND_STD_CPP26
    DoubleVec vw(0.0);
    const DoubleVec vmax(std::numeric_limits<double>::max());
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        const auto vx = stdsimd::unchecked_load<DoubleVec>(x.subspan(i, kDoubleLanes));
        const DoubleVec vabs = std::abs(vx);
        if (!stdsimd::all_of(vabs <= vmax)) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        vw = std::max(vw, vabs);
    }
    worst = stdsimd::reduce_max(vw);
#elif SPICE_SIMD_BACKEND_EXP_TS2
    DoubleVec vw(0.0);
    const DoubleVec vmax(std::numeric_limits<double>::max());
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        DoubleVec vx(x.data() + i, stdx::element_aligned);
        const DoubleVec vabs = stdx::abs(vx);
        if (!stdx::all_of(vabs <= vmax)) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        vw = stdx::max(vw, vabs);
    }
    worst = stdx::hmax(vw);
#elif SPICE_SIMD_BACKEND_AVX2
    __m256d vw = _mm256_setzero_pd();
    const __m256d vsign = _mm256_set1_pd(-0.0);
    const __m256d vmax = _mm256_set1_pd(std::numeric_limits<double>::max());
    for (; i + 4 <= n; i += 4) {
        const __m256d vx = _mm256_loadu_pd(x.data() + i);
        const __m256d vabs = _mm256_andnot_pd(vsign, vx);
        if (_mm256_movemask_pd(_mm256_cmp_pd(vabs, vmax, _CMP_LE_OQ)) != 0xF) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        vw = _mm256_max_pd(vw, vabs);
    }
    alignas(32) double tmp[4];
    _mm256_store_pd(tmp, vw);
    worst = std::max(std::max(tmp[0], tmp[1]), std::max(tmp[2], tmp[3]));
#elif SPICE_SIMD_BACKEND_SSE2
    __m128d vw = _mm_setzero_pd();
    const __m128d vsign = _mm_set1_pd(-0.0);
    const __m128d vmax = _mm_set1_pd(std::numeric_limits<double>::max());
    for (; i + 2 <= n; i += 2) {
        const __m128d vx = _mm_loadu_pd(x.data() + i);
        const __m128d vabs = _mm_andnot_pd(vsign, vx);
        if (_mm_movemask_pd(_mm_cmple_pd(vabs, vmax)) != 0x3) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        vw = _mm_max_pd(vw, vabs);
    }
    alignas(16) double tmp[2];
    _mm_store_pd(tmp, vw);
    worst = std::max(tmp[0], tmp[1]);
#endif

    for (; i < n; ++i) {
        if (!std::isfinite(x[i])) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        worst = std::max(worst, std::abs(x[i]));
    }
    return worst;
}

namespace detail {

[[nodiscard]] inline double scaled_residual_segment(
    std::span<const double> res,
    std::span<const double> x,
    double abstol,
    double reltol) noexcept {
    const std::size_t n = res.size();
    if (n >= 4 && runtime_avx2_fma_supported()) {
        return scaled_residual_segment_avx2(res.data(), x.data(), n, abstol, reltol);
    }
    std::size_t i = 0;
    double worst = 0.0;

#if SPICE_SIMD_BACKEND_STD_CPP26
    DoubleVec vw(0.0);
    const DoubleVec vabs_tol(abstol);
    const DoubleVec vrel_tol(reltol);
    const DoubleVec vone(1.0);
    const DoubleVec vmax(std::numeric_limits<double>::max());
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        const auto vr = stdsimd::unchecked_load<DoubleVec>(res.subspan(i, kDoubleLanes));
        const auto vx = stdsimd::unchecked_load<DoubleVec>(x.subspan(i, kDoubleLanes));
        const DoubleVec vabs_r = std::abs(vr);
        if (!stdsimd::all_of(vabs_r <= vmax)) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        const DoubleVec vscale = vabs_tol + vrel_tol * std::max(vone, std::abs(vx));
        vw = std::max(vw, vabs_r / vscale);
    }
    worst = stdsimd::reduce_max(vw);
#elif SPICE_SIMD_BACKEND_EXP_TS2
    DoubleVec vw(0.0);
    const DoubleVec vabs_tol(abstol);
    const DoubleVec vrel_tol(reltol);
    const DoubleVec vone(1.0);
    const DoubleVec vmax(std::numeric_limits<double>::max());
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        DoubleVec vr(res.data() + i, stdx::element_aligned);
        DoubleVec vx(x.data() + i, stdx::element_aligned);
        const DoubleVec vabs_r = stdx::abs(vr);
        if (!stdx::all_of(vabs_r <= vmax)) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        const DoubleVec vscale = vabs_tol + vrel_tol * stdx::max(vone, stdx::abs(vx));
        vw = stdx::max(vw, vabs_r / vscale);
    }
    worst = stdx::hmax(vw);
#elif SPICE_SIMD_BACKEND_AVX2
    __m256d vw = _mm256_setzero_pd();
    const __m256d vabs_tol = _mm256_set1_pd(abstol);
    const __m256d vrel_tol = _mm256_set1_pd(reltol);
    const __m256d vone = _mm256_set1_pd(1.0);
    const __m256d vsign = _mm256_set1_pd(-0.0);
    const __m256d vmax = _mm256_set1_pd(std::numeric_limits<double>::max());
    for (; i + 4 <= n; i += 4) {
        const __m256d vr = _mm256_loadu_pd(res.data() + i);
        const __m256d vx = _mm256_loadu_pd(x.data() + i);
        const __m256d vabs_r = _mm256_andnot_pd(vsign, vr);
        if (_mm256_movemask_pd(_mm256_cmp_pd(vabs_r, vmax, _CMP_LE_OQ)) != 0xF) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        const __m256d vabs_x = _mm256_andnot_pd(vsign, vx);
        const __m256d vscale = _mm256_add_pd(vabs_tol, _mm256_mul_pd(vrel_tol, _mm256_max_pd(vone, vabs_x)));
        vw = _mm256_max_pd(vw, _mm256_div_pd(vabs_r, vscale));
    }
    alignas(32) double tmp[4];
    _mm256_store_pd(tmp, vw);
    worst = std::max(std::max(tmp[0], tmp[1]), std::max(tmp[2], tmp[3]));
#elif SPICE_SIMD_BACKEND_SSE2
    __m128d vw = _mm_setzero_pd();
    const __m128d vabs_tol = _mm_set1_pd(abstol);
    const __m128d vrel_tol = _mm_set1_pd(reltol);
    const __m128d vone = _mm_set1_pd(1.0);
    const __m128d vsign = _mm_set1_pd(-0.0);
    const __m128d vmax = _mm_set1_pd(std::numeric_limits<double>::max());
    for (; i + 2 <= n; i += 2) {
        const __m128d vr = _mm_loadu_pd(res.data() + i);
        const __m128d vx = _mm_loadu_pd(x.data() + i);
        const __m128d vabs_r = _mm_andnot_pd(vsign, vr);
        if (_mm_movemask_pd(_mm_cmple_pd(vabs_r, vmax)) != 0x3) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        const __m128d vabs_x = _mm_andnot_pd(vsign, vx);
        const __m128d vscale = _mm_add_pd(vabs_tol, _mm_mul_pd(vrel_tol, _mm_max_pd(vone, vabs_x)));
        vw = _mm_max_pd(vw, _mm_div_pd(vabs_r, vscale));
    }
    alignas(16) double tmp[2];
    _mm_store_pd(tmp, vw);
    worst = std::max(tmp[0], tmp[1]);
#endif

    for (; i < n; ++i) {
        if (!std::isfinite(res[i])) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        const double scale = abstol + reltol * std::max(1.0, std::abs(x[i]));
        worst = std::max(worst, std::abs(res[i]) / scale);
    }
    return worst;
}

[[nodiscard]] inline double scaled_update_segment(
    std::span<const double> x,
    std::span<const double> dx,
    double abstol,
    double reltol) noexcept {
    const std::size_t n = dx.size();
    if (n >= 4 && runtime_avx2_fma_supported()) {
        return scaled_update_segment_avx2(x.data(), dx.data(), n, abstol, reltol);
    }
    std::size_t i = 0;
    double worst = 0.0;

#if SPICE_SIMD_BACKEND_STD_CPP26
    DoubleVec vw(0.0);
    const DoubleVec vabs_tol(abstol);
    const DoubleVec vrel_tol(reltol);
    const DoubleVec vmax(std::numeric_limits<double>::max());
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        const auto vx = stdsimd::unchecked_load<DoubleVec>(x.subspan(i, kDoubleLanes));
        const auto vdx = stdsimd::unchecked_load<DoubleVec>(dx.subspan(i, kDoubleLanes));
        const DoubleVec vabs_dx = std::abs(vdx);
        if (!stdsimd::all_of(vabs_dx <= vmax)) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        const DoubleVec vmag = std::max(std::abs(vx), std::abs(vx + vdx));
        const DoubleVec vscale = vabs_tol + vrel_tol * vmag;
        vw = std::max(vw, vabs_dx / vscale);
    }
    worst = stdsimd::reduce_max(vw);
#elif SPICE_SIMD_BACKEND_EXP_TS2
    DoubleVec vw(0.0);
    const DoubleVec vabs_tol(abstol);
    const DoubleVec vrel_tol(reltol);
    const DoubleVec vmax(std::numeric_limits<double>::max());
    for (; i + kDoubleLanes <= n; i += kDoubleLanes) {
        DoubleVec vx(x.data() + i, stdx::element_aligned);
        DoubleVec vdx(dx.data() + i, stdx::element_aligned);
        const DoubleVec vabs_dx = stdx::abs(vdx);
        if (!stdx::all_of(vabs_dx <= vmax)) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        const DoubleVec vmag = stdx::max(stdx::abs(vx), stdx::abs(vx + vdx));
        const DoubleVec vscale = vabs_tol + vrel_tol * vmag;
        vw = stdx::max(vw, vabs_dx / vscale);
    }
    worst = stdx::hmax(vw);
#elif SPICE_SIMD_BACKEND_AVX2
    __m256d vw = _mm256_setzero_pd();
    const __m256d vabs_tol = _mm256_set1_pd(abstol);
    const __m256d vrel_tol = _mm256_set1_pd(reltol);
    const __m256d vsign = _mm256_set1_pd(-0.0);
    const __m256d vmax = _mm256_set1_pd(std::numeric_limits<double>::max());
    for (; i + 4 <= n; i += 4) {
        const __m256d vx = _mm256_loadu_pd(x.data() + i);
        const __m256d vdx = _mm256_loadu_pd(dx.data() + i);
        const __m256d vabs_dx = _mm256_andnot_pd(vsign, vdx);
        if (_mm256_movemask_pd(_mm256_cmp_pd(vabs_dx, vmax, _CMP_LE_OQ)) != 0xF) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        const __m256d vmag = _mm256_max_pd(
            _mm256_andnot_pd(vsign, vx),
            _mm256_andnot_pd(vsign, _mm256_add_pd(vx, vdx)));
        const __m256d vscale = _mm256_add_pd(vabs_tol, _mm256_mul_pd(vrel_tol, vmag));
        vw = _mm256_max_pd(vw, _mm256_div_pd(vabs_dx, vscale));
    }
    alignas(32) double tmp[4];
    _mm256_store_pd(tmp, vw);
    worst = std::max(std::max(tmp[0], tmp[1]), std::max(tmp[2], tmp[3]));
#elif SPICE_SIMD_BACKEND_SSE2
    __m128d vw = _mm_setzero_pd();
    const __m128d vabs_tol = _mm_set1_pd(abstol);
    const __m128d vrel_tol = _mm_set1_pd(reltol);
    const __m128d vsign = _mm_set1_pd(-0.0);
    const __m128d vmax = _mm_set1_pd(std::numeric_limits<double>::max());
    for (; i + 2 <= n; i += 2) {
        const __m128d vx = _mm_loadu_pd(x.data() + i);
        const __m128d vdx = _mm_loadu_pd(dx.data() + i);
        const __m128d vabs_dx = _mm_andnot_pd(vsign, vdx);
        if (_mm_movemask_pd(_mm_cmple_pd(vabs_dx, vmax)) != 0x3) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        const __m128d vmag = _mm_max_pd(
            _mm_andnot_pd(vsign, vx),
            _mm_andnot_pd(vsign, _mm_add_pd(vx, vdx)));
        const __m128d vscale = _mm_add_pd(vabs_tol, _mm_mul_pd(vrel_tol, vmag));
        vw = _mm_max_pd(vw, _mm_div_pd(vabs_dx, vscale));
    }
    alignas(16) double tmp[2];
    _mm_store_pd(tmp, vw);
    worst = std::max(tmp[0], tmp[1]);
#endif

    for (; i < n; ++i) {
        if (!std::isfinite(dx[i])) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        const double mag = std::max(std::abs(x[i]), std::abs(x[i] + dx[i]));
        const double scale = abstol + reltol * mag;
        worst = std::max(worst, std::abs(dx[i]) / scale);
    }
    return worst;
}

}  // namespace detail

/*
 * Dimensional scaled infinity norm of Newton residual R(x) (ARCH-EQ-002).
 * Splits at n_nodes so KCL rows (iabstol) and branch rows (vabstol) vectorize
 * branch-free across full SIMD lanes.
 */
[[nodiscard]] inline double scaled_residual_inf_norm(
    std::span<const double> res,
    std::span<const double> x,
    std::size_t n_nodes,
    double iabstol,
    double vabstol,
    double reltol) noexcept {
    SPICE_CONTRACT_PRE(res.size() == x.size());
    SPICE_CONTRACT_PRE(n_nodes <= res.size());
    SPICE_CONTRACT_PRE(iabstol > 0.0 && vabstol > 0.0 && reltol >= 0.0);

    const double node_norm = detail::scaled_residual_segment(
        res.first(n_nodes), x.first(n_nodes), iabstol, reltol);
    if (!std::isfinite(node_norm)) [[unlikely]] {
        return node_norm;
    }
    const double branch_norm = detail::scaled_residual_segment(
        res.subspan(n_nodes), x.subspan(n_nodes), vabstol, reltol);
    return std::max(node_norm, branch_norm);
}

/*
 * Dimensional scaled infinity norm of Newton update dx (ARCH-EQ-002).
 */
[[nodiscard]] inline double scaled_update_inf_norm(
    std::span<const double> x,
    std::span<const double> dx,
    std::size_t n_nodes,
    double vabstol,
    double iabstol,
    double reltol) noexcept {
    SPICE_CONTRACT_PRE(x.size() == dx.size());
    SPICE_CONTRACT_PRE(n_nodes <= dx.size());
    SPICE_CONTRACT_PRE(vabstol > 0.0 && iabstol > 0.0 && reltol >= 0.0);

    const double node_norm = detail::scaled_update_segment(
        x.first(n_nodes), dx.first(n_nodes), vabstol, reltol);
    if (!std::isfinite(node_norm)) [[unlikely]] {
        return node_norm;
    }
    const double branch_norm = detail::scaled_update_segment(
        x.subspan(n_nodes), dx.subspan(n_nodes), iabstol, reltol);
    return std::max(node_norm, branch_norm);
}

/*
 * Vectorized < 1 ULP double-precision exponential over [-80, 40].
 */
inline void exp_batch(std::span<double> out, std::span<const double> x) noexcept {
    SPICE_CONTRACT_PRE(out.size() == x.size());
    if (out.size() >= 4 && detail::runtime_avx2_fma_supported()) {
        detail::exp_batch_avx2(out.data(), x.data(), out.size());
        return;
    }
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = std::exp(x[i]);
    }
}

/*
 * Batched SOA Shockley diode physics kernel (I, G, Q_tt, C_tt) across SIMD lanes.
 */
inline void shockley_diode_batch(
    std::span<const double> vd,
    std::span<const double> is_eff,
    std::span<const double> inv_nvt,
    std::span<const double> gmin,
    std::span<const double> tt_s,
    std::span<double> out_i,
    std::span<double> out_g,
    std::span<double> out_q,
    std::span<double> out_c) noexcept {
    const std::size_t n = vd.size();
    SPICE_CONTRACT_PRE(is_eff.size() == n && inv_nvt.size() == n && gmin.size() == n && tt_s.size() == n);
    SPICE_CONTRACT_PRE(out_i.size() == n && out_g.size() == n && out_q.size() == n && out_c.size() == n);
    if (n >= 4 && detail::runtime_avx2_fma_supported()) {
        detail::shockley_diode_batch_avx2(
            n, vd.data(), is_eff.data(), inv_nvt.data(), gmin.data(), tt_s.data(),
            out_i.data(), out_g.data(), out_q.data(), out_c.data());
        return;
    }
    constexpr double kExpMaxArg = 80.0;
    const double exp_max = std::exp(kExpMaxArg);
    const double expm1_max = std::expm1(kExpMaxArg);
    for (std::size_t i = 0; i < n; ++i) {
        const double arg = vd[i] * inv_nvt[i];
        double id_sh = 0.0;
        double gd_sh = 0.0;
        if (arg <= kExpMaxArg) {
            const double ca = std::max(arg, -80.0);
            const double ev = std::exp(ca);
            id_sh = is_eff[i] * std::expm1(ca);
            gd_sh = (arg < -80.0) ? 0.0 : (is_eff[i] * ev * inv_nvt[i]);
        } else {
            gd_sh = is_eff[i] * exp_max * inv_nvt[i];
            id_sh = is_eff[i] * expm1_max + (is_eff[i] * exp_max) * (arg - kExpMaxArg);
        }
        out_i[i] = id_sh + gmin[i] * vd[i];
        out_g[i] = gd_sh + gmin[i];
        out_q[i] = tt_s[i] * id_sh;
        out_c[i] = tt_s[i] * gd_sh;
    }
}

/*
 * Batched SOA MOSFET Level-1 Shichman-Hodges channel + exact analytical derivatives
 * (ids, gm, gds, gmb) + charge-conserving Ward-Dutton channel charges & analytical Jacobian.
 */
inline void mosfet_l1_channel_batch(
    std::span<const double> vgs,
    std::span<const double> vds,
    std::span<const double> vbs,
    std::span<const double> vth0_mag,
    std::span<const double> gamma,
    std::span<const double> phi,
    std::span<const double> sqrt_phi,
    std::span<const double> beta,
    std::span<const double> lambda,
    std::span<const double> c_ox_tot,
    std::span<double> out_ids,
    std::span<double> out_gm,
    std::span<double> out_gds,
    std::span<double> out_gmb,
    std::span<double> out_qd,
    std::span<double> out_qs,
    std::span<double> out_dqd_dvgs,
    std::span<double> out_dqd_dvds,
    std::span<double> out_dqd_dvbs,
    std::span<double> out_dqs_dvgs,
    std::span<double> out_dqs_dvds,
    std::span<double> out_dqs_dvbs) noexcept {
    const std::size_t n = vgs.size();
    SPICE_CONTRACT_PRE(vds.size() == n && vbs.size() == n && vth0_mag.size() == n);
    SPICE_CONTRACT_PRE(gamma.size() == n && phi.size() == n && sqrt_phi.size() == n);
    SPICE_CONTRACT_PRE(beta.size() == n && lambda.size() == n && c_ox_tot.size() == n);
    SPICE_CONTRACT_PRE(out_ids.size() == n && out_gm.size() == n && out_gds.size() == n && out_gmb.size() == n);
    SPICE_CONTRACT_PRE(out_qd.size() == n && out_qs.size() == n);
    SPICE_CONTRACT_PRE(out_dqd_dvgs.size() == n && out_dqd_dvds.size() == n && out_dqd_dvbs.size() == n);
    SPICE_CONTRACT_PRE(out_dqs_dvgs.size() == n && out_dqs_dvds.size() == n && out_dqs_dvbs.size() == n);
    if (n >= 4 && detail::runtime_avx2_fma_supported()) {
        detail::mosfet_l1_channel_batch_avx2(
            n, vgs.data(), vds.data(), vbs.data(), vth0_mag.data(), gamma.data(),
            phi.data(), sqrt_phi.data(), beta.data(), lambda.data(), c_ox_tot.data(),
            out_ids.data(), out_gm.data(), out_gds.data(), out_gmb.data(),
            out_qd.data(), out_qs.data(),
            out_dqd_dvgs.data(), out_dqd_dvds.data(), out_dqd_dvbs.data(),
            out_dqs_dvgs.data(), out_dqs_dvds.data(), out_dqs_dvbs.data());
        return;
    }
    constexpr double kDelta = 1.0e-3;
    for (std::size_t i = 0; i < n; ++i) {
        const double dx_p = (phi[i] - vbs[i]) - 0.02;
        const double s_p = std::sqrt(std::max(dx_p * dx_p + 2.5e-5, 1.0e-30));
        const double phi_m_vbs = 0.02 + 0.5 * (dx_p + s_p);
        const double d_phi_m_vbs_dvbs = -0.5 * (1.0 + dx_p / s_p);
        const double sqrt_pmv = std::sqrt(std::max(phi_m_vbs, 1.0e-30));
        const double vth = vth0_mag[i] + gamma[i] * (sqrt_pmv - sqrt_phi[i]);
        const double dvth_dvbs = gamma[i] * (0.5 / sqrt_pmv) * d_phi_m_vbs_dvbs;

        const double vov = vgs[i] - vth;
        const double s_v = std::sqrt(std::max(vov * vov + 1.0e-6, 1.0e-30));
        const double vov_pos = 0.5 * (vov + s_v);
        const double dvov_pos_dvov = 0.5 * (1.0 + vov / s_v);

        const double diff = vov_pos - vds[i] - kDelta;
        const double s_u = std::sqrt(std::max(diff * diff + 4.0 * kDelta * vov_pos, 1.0e-30));
        const double vds_eff = vov_pos - 0.5 * (diff + s_u);
        const double dve_dvovp = 0.5 * (1.0 - (diff + 2.0 * kDelta) / s_u);
        const double dve_dvds = 0.5 * (1.0 + diff / s_u);

        const double core = vov_pos * vds_eff - 0.5 * vds_eff * vds_eff;
        const double clm = 1.0 + lambda[i] * vds[i];
        out_ids[i] = beta[i] * core * clm + 1.0e-12 * vds[i];

        const double v_diff = vov_pos - vds_eff;
        const double dcore_dvovp = vds_eff + v_diff * dve_dvovp;
        const double dcore_dvds = v_diff * dve_dvds;

        out_gm[i] = beta[i] * clm * dcore_dvovp * dvov_pos_dvov;
        out_gmb[i] = -out_gm[i] * dvth_dvbs;
        out_gds[i] = beta[i] * (clm * dcore_dvds + lambda[i] * core) + 1.0e-12;

        const double q_inv = c_ox_tot[i] * vov_pos;
        const double inv_denom = 1.0 / (vov_pos + kDelta);
        const double sat_ratio = vds_eff * inv_denom;
        const double d_part = 0.5 - 0.1 * sat_ratio;
        const double s_part = 0.5 + 0.1 * sat_ratio;
        out_qd[i] = -d_part * q_inv;
        out_qs[i] = -s_part * q_inv;

        const double d_sat_dvovp = (dve_dvovp - sat_ratio) * inv_denom;
        const double d_sat_dvds = dve_dvds * inv_denom;
        const double shift_dvovp = 0.1 * d_sat_dvovp * q_inv;
        const double shift_dvds = 0.1 * d_sat_dvds * q_inv;
        const double dqd_dvovp = shift_dvovp - d_part * c_ox_tot[i];
        const double dqs_dvovp = -(s_part * c_ox_tot[i] + shift_dvovp);

        out_dqd_dvgs[i] = dqd_dvovp * dvov_pos_dvov;
        out_dqd_dvbs[i] = -out_dqd_dvgs[i] * dvth_dvbs;
        out_dqd_dvds[i] = shift_dvds;

        out_dqs_dvgs[i] = dqs_dvovp * dvov_pos_dvov;
        out_dqs_dvbs[i] = -out_dqs_dvgs[i] * dvth_dvbs;
        out_dqs_dvds[i] = -shift_dvds;
    }
}

}  // namespace spice::simd
