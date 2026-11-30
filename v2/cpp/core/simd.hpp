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
#elif __has_include(<experimental/simd>)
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

}  // namespace spice::simd
