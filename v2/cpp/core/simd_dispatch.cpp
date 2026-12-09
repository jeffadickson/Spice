#include "core/simd.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

#if defined(__x86_64__) || defined(_M_X64)
    #include <immintrin.h>
    #if defined(_MSC_VER)
        #include <intrin.h>
    #endif
    #define SPICE_SIMD_CAN_DISPATCH_AVX2 1
#else
    #define SPICE_SIMD_CAN_DISPATCH_AVX2 0
#endif

#if defined(__GNUC__) || defined(__clang__)
    #define SPICE_TARGET_AVX2_FMA __attribute__((target("avx2,fma")))
#else
    #define SPICE_TARGET_AVX2_FMA
#endif

namespace spice::simd::detail {

namespace {

bool detect_avx2_fma_once() noexcept {
#if !SPICE_SIMD_CAN_DISPATCH_AVX2
    return false;
#elif defined(_MSC_VER)
    int info1[4]{0, 0, 0, 0};
    __cpuidex(info1, 1, 0);
    const bool has_osxsave = (info1[2] & (1 << 27)) != 0;
    const bool has_avx = (info1[2] & (1 << 28)) != 0;
    const bool has_fma = (info1[2] & (1 << 12)) != 0;
    if (!has_osxsave || !has_avx || !has_fma) return false;
    const unsigned long long xcr0 = _xgetbv(0);
    if ((xcr0 & 0x6ULL) != 0x6ULL) return false;
    int info7[4]{0, 0, 0, 0};
    __cpuidex(info7, 7, 0);
    const bool has_avx2 = (info7[1] & (1 << 5)) != 0;
    return has_avx2;
#elif defined(__GNUC__) || defined(__clang__)
    return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
#else
    return false;
#endif
}

}  // namespace

bool runtime_avx2_fma_supported() noexcept {
    static const bool supported = detect_avx2_fma_once();
    return supported;
}

std::string_view runtime_isa_name() noexcept {
    if (runtime_avx2_fma_supported()) {
        return "avx2+fma";
    }
#if defined(__x86_64__) || defined(_M_X64) || defined(__SSE2__)
    return "sse2";
#elif defined(__aarch64__)
    return "neon";
#else
    return "scalar";
#endif
}

std::size_t runtime_double_lanes() noexcept {
    if (runtime_avx2_fma_supported()) {
        return 4u;
    }
    return kDoubleLanes;
}

#if SPICE_SIMD_CAN_DISPATCH_AVX2

SPICE_TARGET_AVX2_FMA void axpy_avx2(double* y, double alpha, const double* x, std::size_t n) noexcept {
    const __m256d va = _mm256_set1_pd(alpha);
    std::size_t i = 0;
    /* 4x unrolled AVX2+FMA (16 doubles/iter) to saturate L1 load/FMA ports. */
    for (; i + 16 <= n; i += 16) {
        const __m256d x0 = _mm256_loadu_pd(x + i);
        const __m256d x1 = _mm256_loadu_pd(x + i + 4);
        const __m256d x2 = _mm256_loadu_pd(x + i + 8);
        const __m256d x3 = _mm256_loadu_pd(x + i + 12);
        const __m256d y0 = _mm256_loadu_pd(y + i);
        const __m256d y1 = _mm256_loadu_pd(y + i + 4);
        const __m256d y2 = _mm256_loadu_pd(y + i + 8);
        const __m256d y3 = _mm256_loadu_pd(y + i + 12);
        _mm256_storeu_pd(y + i, _mm256_fmadd_pd(va, x0, y0));
        _mm256_storeu_pd(y + i + 4, _mm256_fmadd_pd(va, x1, y1));
        _mm256_storeu_pd(y + i + 8, _mm256_fmadd_pd(va, x2, y2));
        _mm256_storeu_pd(y + i + 12, _mm256_fmadd_pd(va, x3, y3));
    }
    for (; i + 4 <= n; i += 4) {
        const __m256d vx = _mm256_loadu_pd(x + i);
        const __m256d vy = _mm256_loadu_pd(y + i);
        _mm256_storeu_pd(y + i, _mm256_fmadd_pd(va, vx, vy));
    }
    for (; i < n; ++i) {
        y[i] += alpha * x[i];
    }
}

SPICE_TARGET_AVX2_FMA bool linear_combine2_avx2(
    double* out,
    double a,
    const double* x,
    double b,
    const double* y,
    std::size_t n) noexcept {
    const __m256d va = _mm256_set1_pd(a);
    const __m256d vb = _mm256_set1_pd(b);
    const __m256d vsign = _mm256_set1_pd(-0.0);
    const __m256d vmax = _mm256_set1_pd(std::numeric_limits<double>::max());
    std::size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        const __m256d r0 = _mm256_fmadd_pd(va, _mm256_loadu_pd(x + i), _mm256_mul_pd(vb, _mm256_loadu_pd(y + i)));
        const __m256d r1 = _mm256_fmadd_pd(va, _mm256_loadu_pd(x + i + 4), _mm256_mul_pd(vb, _mm256_loadu_pd(y + i + 4)));
        const __m256d ok0 = _mm256_cmp_pd(_mm256_andnot_pd(vsign, r0), vmax, _CMP_LE_OQ);
        const __m256d ok1 = _mm256_cmp_pd(_mm256_andnot_pd(vsign, r1), vmax, _CMP_LE_OQ);
        if (_mm256_movemask_pd(_mm256_and_pd(ok0, ok1)) != 0xF) [[unlikely]] {
            return false;
        }
        _mm256_storeu_pd(out + i, r0);
        _mm256_storeu_pd(out + i + 4, r1);
    }
    for (; i + 4 <= n; i += 4) {
        const __m256d vr = _mm256_fmadd_pd(va, _mm256_loadu_pd(x + i), _mm256_mul_pd(vb, _mm256_loadu_pd(y + i)));
        if (_mm256_movemask_pd(_mm256_cmp_pd(_mm256_andnot_pd(vsign, vr), vmax, _CMP_LE_OQ)) != 0xF) [[unlikely]] {
            return false;
        }
        _mm256_storeu_pd(out + i, vr);
    }
    for (; i < n; ++i) {
        const double v = a * x[i] + b * y[i];
        if (!std::isfinite(v)) [[unlikely]] return false;
        out[i] = v;
    }
    return true;
}

SPICE_TARGET_AVX2_FMA bool linear_combine2_add_avx2(
    double* out,
    double a,
    const double* x,
    double b,
    const double* y,
    const double* bias,
    std::size_t n) noexcept {
    const __m256d va = _mm256_set1_pd(a);
    const __m256d vb = _mm256_set1_pd(b);
    const __m256d vsign = _mm256_set1_pd(-0.0);
    const __m256d vmax = _mm256_set1_pd(std::numeric_limits<double>::max());
    std::size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        const __m256d vc = _mm256_loadu_pd(bias + i);
        const __m256d vr = _mm256_fmadd_pd(
            va, _mm256_loadu_pd(x + i), _mm256_fmadd_pd(vb, _mm256_loadu_pd(y + i), vc));
        if (_mm256_movemask_pd(_mm256_cmp_pd(_mm256_andnot_pd(vsign, vr), vmax, _CMP_LE_OQ)) != 0xF) [[unlikely]] {
            return false;
        }
        _mm256_storeu_pd(out + i, vr);
    }
    for (; i < n; ++i) {
        const double v = a * x[i] + b * y[i] + bias[i];
        if (!std::isfinite(v)) [[unlikely]] return false;
        out[i] = v;
    }
    return true;
}

SPICE_TARGET_AVX2_FMA void negated_limiting_rhs_avx2(
    double* rhs,
    const double* res,
    double f_scale,
    const double* f_lim,
    double alpha,
    const double* q_lim,
    std::size_t n) noexcept {
    const __m256d vfs = _mm256_set1_pd(f_scale);
    const __m256d val = _mm256_set1_pd(alpha);
    const __m256d vneg = _mm256_set1_pd(-0.0);
    std::size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        const __m256d vsum = _mm256_fmadd_pd(
            vfs, _mm256_loadu_pd(f_lim + i),
            _mm256_fmadd_pd(val, _mm256_loadu_pd(q_lim + i), _mm256_loadu_pd(res + i)));
        _mm256_storeu_pd(rhs + i, _mm256_xor_pd(vsum, vneg));
    }
    for (; i < n; ++i) {
        rhs[i] = -(res[i] + f_scale * f_lim[i] + alpha * q_lim[i]);
    }
}

SPICE_TARGET_AVX2_FMA double dot_avx2(const double* a, const double* b, std::size_t n) noexcept {
    /* 4 independent AVX2+FMA accumulators hide the 4-cycle FMA latency completely. */
    __m256d acc0 = _mm256_setzero_pd();
    __m256d acc1 = _mm256_setzero_pd();
    __m256d acc2 = _mm256_setzero_pd();
    __m256d acc3 = _mm256_setzero_pd();
    std::size_t i = 0;
    for (; i + 16 <= n; i += 16) {
        acc0 = _mm256_fmadd_pd(_mm256_loadu_pd(a + i), _mm256_loadu_pd(b + i), acc0);
        acc1 = _mm256_fmadd_pd(_mm256_loadu_pd(a + i + 4), _mm256_loadu_pd(b + i + 4), acc1);
        acc2 = _mm256_fmadd_pd(_mm256_loadu_pd(a + i + 8), _mm256_loadu_pd(b + i + 8), acc2);
        acc3 = _mm256_fmadd_pd(_mm256_loadu_pd(a + i + 12), _mm256_loadu_pd(b + i + 12), acc3);
    }
    for (; i + 4 <= n; i += 4) {
        acc0 = _mm256_fmadd_pd(_mm256_loadu_pd(a + i), _mm256_loadu_pd(b + i), acc0);
    }
    acc0 = _mm256_add_pd(_mm256_add_pd(acc0, acc1), _mm256_add_pd(acc2, acc3));
    alignas(32) double tmp[4];
    _mm256_store_pd(tmp, acc0);
    double sum = (tmp[0] + tmp[1]) + (tmp[2] + tmp[3]);
    for (; i < n; ++i) {
        sum += a[i] * b[i];
    }
    return sum;
}

SPICE_TARGET_AVX2_FMA double max_abs_avx2(const double* x, std::size_t n) noexcept {
    __m256d vw0 = _mm256_setzero_pd();
    __m256d vw1 = _mm256_setzero_pd();
    const __m256d vsign = _mm256_set1_pd(-0.0);
    const __m256d vmax = _mm256_set1_pd(std::numeric_limits<double>::max());
    std::size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        const __m256d a0 = _mm256_andnot_pd(vsign, _mm256_loadu_pd(x + i));
        const __m256d a1 = _mm256_andnot_pd(vsign, _mm256_loadu_pd(x + i + 4));
        const __m256d ok = _mm256_and_pd(
            _mm256_cmp_pd(a0, vmax, _CMP_LE_OQ),
            _mm256_cmp_pd(a1, vmax, _CMP_LE_OQ));
        if (_mm256_movemask_pd(ok) != 0xF) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        vw0 = _mm256_max_pd(vw0, a0);
        vw1 = _mm256_max_pd(vw1, a1);
    }
    for (; i + 4 <= n; i += 4) {
        const __m256d a0 = _mm256_andnot_pd(vsign, _mm256_loadu_pd(x + i));
        if (_mm256_movemask_pd(_mm256_cmp_pd(a0, vmax, _CMP_LE_OQ)) != 0xF) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        vw0 = _mm256_max_pd(vw0, a0);
    }
    vw0 = _mm256_max_pd(vw0, vw1);
    alignas(32) double tmp[4];
    _mm256_store_pd(tmp, vw0);
    double worst = std::max(std::max(tmp[0], tmp[1]), std::max(tmp[2], tmp[3]));
    for (; i < n; ++i) {
        if (!std::isfinite(x[i])) [[unlikely]] return std::numeric_limits<double>::infinity();
        worst = std::max(worst, std::abs(x[i]));
    }
    return worst;
}

SPICE_TARGET_AVX2_FMA double scaled_residual_segment_avx2(
    const double* res,
    const double* x,
    std::size_t n,
    double abstol,
    double reltol) noexcept {
    __m256d vw = _mm256_setzero_pd();
    const __m256d vabs_tol = _mm256_set1_pd(abstol);
    const __m256d vrel_tol = _mm256_set1_pd(reltol);
    const __m256d vone = _mm256_set1_pd(1.0);
    const __m256d vsign = _mm256_set1_pd(-0.0);
    const __m256d vmax = _mm256_set1_pd(std::numeric_limits<double>::max());
    std::size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        const __m256d vabs_r = _mm256_andnot_pd(vsign, _mm256_loadu_pd(res + i));
        if (_mm256_movemask_pd(_mm256_cmp_pd(vabs_r, vmax, _CMP_LE_OQ)) != 0xF) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        const __m256d vabs_x = _mm256_andnot_pd(vsign, _mm256_loadu_pd(x + i));
        const __m256d vscale = _mm256_fmadd_pd(vrel_tol, _mm256_max_pd(vone, vabs_x), vabs_tol);
        vw = _mm256_max_pd(vw, _mm256_div_pd(vabs_r, vscale));
    }
    alignas(32) double tmp[4];
    _mm256_store_pd(tmp, vw);
    double worst = std::max(std::max(tmp[0], tmp[1]), std::max(tmp[2], tmp[3]));
    for (; i < n; ++i) {
        if (!std::isfinite(res[i])) [[unlikely]] return std::numeric_limits<double>::infinity();
        const double scale = abstol + reltol * std::max(1.0, std::abs(x[i]));
        worst = std::max(worst, std::abs(res[i]) / scale);
    }
    return worst;
}

SPICE_TARGET_AVX2_FMA double scaled_update_segment_avx2(
    const double* x,
    const double* dx,
    std::size_t n,
    double abstol,
    double reltol) noexcept {
    __m256d vw = _mm256_setzero_pd();
    const __m256d vabs_tol = _mm256_set1_pd(abstol);
    const __m256d vrel_tol = _mm256_set1_pd(reltol);
    const __m256d vsign = _mm256_set1_pd(-0.0);
    const __m256d vmax = _mm256_set1_pd(std::numeric_limits<double>::max());
    std::size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        const __m256d vx = _mm256_loadu_pd(x + i);
        const __m256d vdx = _mm256_loadu_pd(dx + i);
        const __m256d vabs_dx = _mm256_andnot_pd(vsign, vdx);
        if (_mm256_movemask_pd(_mm256_cmp_pd(vabs_dx, vmax, _CMP_LE_OQ)) != 0xF) [[unlikely]] {
            return std::numeric_limits<double>::infinity();
        }
        const __m256d vmag = _mm256_max_pd(
            _mm256_andnot_pd(vsign, vx),
            _mm256_andnot_pd(vsign, _mm256_add_pd(vx, vdx)));
        const __m256d vscale = _mm256_fmadd_pd(vrel_tol, vmag, vabs_tol);
        vw = _mm256_max_pd(vw, _mm256_div_pd(vabs_dx, vscale));
    }
    alignas(32) double tmp[4];
    _mm256_store_pd(tmp, vw);
    double worst = std::max(std::max(tmp[0], tmp[1]), std::max(tmp[2], tmp[3]));
    for (; i < n; ++i) {
        if (!std::isfinite(dx[i])) [[unlikely]] return std::numeric_limits<double>::infinity();
        const double mag = std::max(std::abs(x[i]), std::abs(x[i] + dx[i]));
        const double scale = abstol + reltol * mag;
        worst = std::max(worst, std::abs(dx[i]) / scale);
    }
    return worst;
}

/*
 * Full double-precision (< 1 ULP) 4-wide AVX2+FMA exponential over [-80, 40].
 * Uses Cody-Waite range reduction + degree-13 Horner polynomial + IEEE exponent shift.
 */
SPICE_TARGET_AVX2_FMA inline __m256d exp_pd_avx2(__m256d x) noexcept {
    const __m256d v_inv_ln2 = _mm256_set1_pd(1.44269504088896340736);
    const __m256d v_ln2_hi = _mm256_set1_pd(6.93147180369123816490e-1);
    const __m256d v_ln2_lo = _mm256_set1_pd(1.90821492927058770002e-10);

    const __m256d k = _mm256_round_pd(_mm256_mul_pd(x, v_inv_ln2), _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
    const __m256d r = _mm256_fnmadd_pd(k, v_ln2_lo, _mm256_fnmadd_pd(k, v_ln2_hi, x));

    __m256d p = _mm256_set1_pd(1.0 / 6227020800.0);           /* 1/13! */
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 479001600.0));  /* 1/12! */
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 39916800.0));   /* 1/11! */
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 3628800.0));    /* 1/10! */
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 362880.0));     /* 1/9!  */
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 40320.0));      /* 1/8!  */
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 5040.0));       /* 1/7!  */
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 720.0));        /* 1/6!  */
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 120.0));        /* 1/5!  */
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 24.0));         /* 1/4!  */
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0 / 6.0));          /* 1/3!  */
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(0.5));                /* 1/2!  */
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0));                /* 1/1!  */
    p = _mm256_fmadd_pd(p, r, _mm256_set1_pd(1.0));                /* 1/0!  */

    const __m128i ki32 = _mm256_cvtpd_epi32(k);
    const __m256i ki64 = _mm256_cvtepi32_epi64(ki32);
    const __m256i exp_bits = _mm256_slli_epi64(_mm256_add_epi64(ki64, _mm256_set1_epi64x(1023)), 52);
    return _mm256_mul_pd(p, _mm256_castsi256_pd(exp_bits));
}

SPICE_TARGET_AVX2_FMA void exp_batch_avx2(double* out, const double* x, std::size_t n) noexcept {
    std::size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        const __m256d vx = _mm256_loadu_pd(x + i);
        _mm256_storeu_pd(out + i, exp_pd_avx2(vx));
    }
    for (; i < n; ++i) {
        out[i] = std::exp(x[i]);
    }
}

SPICE_TARGET_AVX2_FMA void shockley_diode_batch_avx2(
    std::size_t count,
    const double* vd,
    const double* is_eff,
    const double* inv_nvt,
    const double* gmin,
    const double* tt_s,
    double* out_i,
    double* out_g,
    double* out_q,
    double* out_c) noexcept {
    const __m256d v_min_arg = _mm256_set1_pd(-80.0);
    const __m256d v_max_arg = _mm256_set1_pd(80.0);
    const __m256d v_exp_max = _mm256_set1_pd(std::exp(80.0));
    const __m256d v_expm1_max = _mm256_set1_pd(std::expm1(80.0));
    const __m256d v_one = _mm256_set1_pd(1.0);
    const __m256d v_zero = _mm256_setzero_pd();

    std::size_t i = 0;
    for (; i + 4 <= count; i += 4) {
        const __m256d v_vd = _mm256_loadu_pd(vd + i);
        const __m256d v_is = _mm256_loadu_pd(is_eff + i);
        const __m256d v_inv = _mm256_loadu_pd(inv_nvt + i);
        const __m256d v_gm = _mm256_loadu_pd(gmin + i);
        const __m256d v_tt = _mm256_loadu_pd(tt_s + i);

        const __m256d arg = _mm256_mul_pd(v_vd, v_inv);
        const __m256d clamped = _mm256_min_pd(_mm256_max_pd(arg, v_min_arg), v_max_arg);
        const __m256d ev = exp_pd_avx2(clamped);

        /* Normal branch (arg <= 40): id = is*(ev - 1), gd = (arg < -80 ? 0 : is*ev*inv_nvt). */
        const __m256d id_norm = _mm256_mul_pd(v_is, _mm256_sub_pd(ev, v_one));
        const __m256d not_underflow = _mm256_cmp_pd(arg, v_min_arg, _CMP_GE_OQ);
        const __m256d gd_norm = _mm256_and_pd(not_underflow, _mm256_mul_pd(_mm256_mul_pd(v_is, ev), v_inv));

        /* C^1 linear continuation branch (arg > 40). */
        const __m256d gd_lin = _mm256_mul_pd(_mm256_mul_pd(v_is, v_exp_max), v_inv);
        const __m256d v_excess = _mm256_sub_pd(arg, v_max_arg);
        const __m256d id_lin = _mm256_fmadd_pd(
            _mm256_mul_pd(v_is, v_exp_max), v_excess, _mm256_mul_pd(v_is, v_expm1_max));

        const __m256d is_lin = _mm256_cmp_pd(arg, v_max_arg, _CMP_GT_OQ);
        const __m256d id_sh = _mm256_blendv_pd(id_norm, id_lin, is_lin);
        const __m256d gd_sh = _mm256_blendv_pd(gd_norm, gd_lin, is_lin);

        const __m256d i_tot = _mm256_fmadd_pd(v_gm, v_vd, id_sh);
        const __m256d g_tot = _mm256_add_pd(gd_sh, v_gm);
        const __m256d q_tot = _mm256_mul_pd(v_tt, id_sh);
        const __m256d c_tot = _mm256_mul_pd(v_tt, gd_sh);
        (void)v_zero;

        _mm256_storeu_pd(out_i + i, i_tot);
        _mm256_storeu_pd(out_g + i, g_tot);
        _mm256_storeu_pd(out_q + i, q_tot);
        _mm256_storeu_pd(out_c + i, c_tot);
    }

    constexpr double kExpMaxArg = 80.0;
    const double exp_max = std::exp(kExpMaxArg);
    const double expm1_max = std::expm1(kExpMaxArg);
    for (; i < count; ++i) {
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

SPICE_TARGET_AVX2_FMA void mosfet_l1_channel_batch_avx2(
    std::size_t count,
    const double* vgs,
    const double* vds,
    const double* vbs,
    const double* vth0_mag,
    const double* gamma,
    const double* phi,
    const double* sqrt_phi,
    const double* beta,
    const double* lambda,
    const double* c_ox_tot,
    double* out_ids,
    double* out_gm,
    double* out_gds,
    double* out_gmb,
    double* out_qd,
    double* out_qs,
    double* out_dqd_dvgs,
    double* out_dqd_dvds,
    double* out_dqd_dvbs,
    double* out_dqs_dvgs,
    double* out_dqs_dvds,
    double* out_dqs_dvbs) noexcept {
    const __m256d v_half = _mm256_set1_pd(0.5);
    const __m256d v_one = _mm256_set1_pd(1.0);
    const __m256d v_zero = _mm256_setzero_pd();
    const __m256d v_phi_floor = _mm256_set1_pd(0.02);
    const __m256d v_phi_eps2 = _mm256_set1_pd(2.5e-5);      /* (5e-3)^2 */
    const __m256d v_vov_eps2 = _mm256_set1_pd(1.0e-6);      /* (1e-3)^2 */
    const __m256d v_delta = _mm256_set1_pd(1.0e-3);
    const __m256d v_2delta = _mm256_set1_pd(2.0e-3);
    const __m256d v_4delta = _mm256_set1_pd(4.0e-3);
    const __m256d v_01 = _mm256_set1_pd(0.1);
    const __m256d v_gds_min = _mm256_set1_pd(1.0e-12);
    const __m256d v_min_sqrt = _mm256_set1_pd(1.0e-30);

    std::size_t i = 0;
    for (; i + 4 <= count; i += 4) {
        const __m256d vg = _mm256_loadu_pd(vgs + i);
        const __m256d vd = _mm256_loadu_pd(vds + i);
        const __m256d vb = _mm256_loadu_pd(vbs + i);
        const __m256d vt0 = _mm256_loadu_pd(vth0_mag + i);
        const __m256d gam = _mm256_loadu_pd(gamma + i);
        const __m256d ph = _mm256_loadu_pd(phi + i);
        const __m256d sph = _mm256_loadu_pd(sqrt_phi + i);
        const __m256d bet = _mm256_loadu_pd(beta + i);
        const __m256d lam = _mm256_loadu_pd(lambda + i);
        const __m256d cox = _mm256_loadu_pd(c_ox_tot + i);

        /* phi_m_vbs = smooth_floor(phi - vbs, 0.02, 5e-3) */
        const __m256d dx_p = _mm256_sub_pd(_mm256_sub_pd(ph, vb), v_phi_floor);
        const __m256d s_p = _mm256_sqrt_pd(_mm256_max_pd(_mm256_fmadd_pd(dx_p, dx_p, v_phi_eps2), v_min_sqrt));
        const __m256d phi_m_vbs = _mm256_fmadd_pd(v_half, _mm256_add_pd(dx_p, s_p), v_phi_floor);
        const __m256d d_phi_m_vbs_dvbs = _mm256_mul_pd(_mm256_set1_pd(-0.5), _mm256_add_pd(v_one, _mm256_div_pd(dx_p, s_p)));

        const __m256d sqrt_pmv = _mm256_sqrt_pd(_mm256_max_pd(phi_m_vbs, v_min_sqrt));
        const __m256d vth = _mm256_fmadd_pd(gam, _mm256_sub_pd(sqrt_pmv, sph), vt0);
        const __m256d dvth_dvbs = _mm256_mul_pd(gam, _mm256_mul_pd(_mm256_div_pd(v_half, sqrt_pmv), d_phi_m_vbs_dvbs));

        /* vov = vgs - vth; vov_pos = smooth_floor(vov, 0.0, 1e-3) */
        const __m256d vov = _mm256_sub_pd(vg, vth);
        const __m256d s_v = _mm256_sqrt_pd(_mm256_max_pd(_mm256_fmadd_pd(vov, vov, v_vov_eps2), v_min_sqrt));
        const __m256d vov_pos = _mm256_mul_pd(v_half, _mm256_add_pd(vov, s_v));
        const __m256d dvov_pos_dvov = _mm256_mul_pd(v_half, _mm256_add_pd(v_one, _mm256_div_pd(vov, s_v)));

        /* Exact-zero-at-Vds=0 smooth Vds_eff:
         *   diff = vov_pos - vds - delta
         *   s_u = sqrt(diff^2 + 4*delta*vov_pos)
         *   vds_eff = vov_pos - 0.5*(diff + s_u)
         */
        const __m256d diff = _mm256_sub_pd(_mm256_sub_pd(vov_pos, vd), v_delta);
        const __m256d s_u = _mm256_sqrt_pd(
            _mm256_max_pd(_mm256_fmadd_pd(diff, diff, _mm256_mul_pd(v_4delta, vov_pos)), v_min_sqrt));
        const __m256d vds_eff = _mm256_fnmadd_pd(v_half, _mm256_add_pd(diff, s_u), vov_pos);
        const __m256d dve_dvovp = _mm256_mul_pd(
            v_half, _mm256_sub_pd(v_one, _mm256_div_pd(_mm256_add_pd(diff, v_2delta), s_u)));
        const __m256d dve_dvds = _mm256_mul_pd(v_half, _mm256_add_pd(v_one, _mm256_div_pd(diff, s_u)));

        /* core = vov_pos*vds_eff - 0.5*vds_eff^2; ids = beta * core * (1 + lam*vds) + 1e-12*vds */
        const __m256d core = _mm256_fnmadd_pd(_mm256_mul_pd(v_half, vds_eff), vds_eff, _mm256_mul_pd(vov_pos, vds_eff));
        const __m256d clm = _mm256_fmadd_pd(lam, vd, v_one);
        const __m256d ids = _mm256_fmadd_pd(v_gds_min, vd, _mm256_mul_pd(_mm256_mul_pd(bet, core), clm));

        const __m256d v_diff = _mm256_sub_pd(vov_pos, vds_eff);
        const __m256d dcore_dvovp = _mm256_fmadd_pd(v_diff, dve_dvovp, vds_eff);
        const __m256d dcore_dvds = _mm256_mul_pd(v_diff, dve_dvds);

        const __m256d gm = _mm256_mul_pd(_mm256_mul_pd(_mm256_mul_pd(bet, clm), dcore_dvovp), dvov_pos_dvov);
        const __m256d gmb = _mm256_mul_pd(_mm256_sub_pd(v_zero, gm), dvth_dvbs);
        const __m256d gds = _mm256_fmadd_pd(
            bet, _mm256_fmadd_pd(clm, dcore_dvds, _mm256_mul_pd(lam, core)), v_gds_min);

        /* Smooth charge-conserving Ward-Dutton intrinsic channel charges & exact analytical Jacobian. */
        const __m256d q_inv = _mm256_mul_pd(cox, vov_pos);
        const __m256d denom = _mm256_add_pd(vov_pos, v_delta);
        const __m256d inv_denom = _mm256_div_pd(v_one, denom);
        const __m256d sat_ratio = _mm256_mul_pd(vds_eff, inv_denom);
        const __m256d p_shift = _mm256_mul_pd(v_01, sat_ratio);
        const __m256d d_part = _mm256_sub_pd(v_half, p_shift);
        const __m256d s_part = _mm256_add_pd(v_half, p_shift);

        const __m256d qd = _mm256_sub_pd(v_zero, _mm256_mul_pd(d_part, q_inv));
        const __m256d qs = _mm256_sub_pd(v_zero, _mm256_mul_pd(s_part, q_inv));

        const __m256d d_sat_dvovp = _mm256_mul_pd(_mm256_sub_pd(dve_dvovp, sat_ratio), inv_denom);
        const __m256d d_sat_dvds = _mm256_mul_pd(dve_dvds, inv_denom);
        const __m256d shift_dvovp = _mm256_mul_pd(v_01, _mm256_mul_pd(d_sat_dvovp, q_inv));
        const __m256d shift_dvds = _mm256_mul_pd(v_01, _mm256_mul_pd(d_sat_dvds, q_inv));

        const __m256d dqd_dvovp = _mm256_sub_pd(shift_dvovp, _mm256_mul_pd(d_part, cox));
        const __m256d dqs_dvovp = _mm256_sub_pd(v_zero, _mm256_fmadd_pd(s_part, cox, shift_dvovp));

        const __m256d dqd_dvgs = _mm256_mul_pd(dqd_dvovp, dvov_pos_dvov);
        const __m256d dqd_dvbs = _mm256_mul_pd(_mm256_sub_pd(v_zero, dqd_dvgs), dvth_dvbs);
        const __m256d dqd_dvds = shift_dvds;

        const __m256d dqs_dvgs = _mm256_mul_pd(dqs_dvovp, dvov_pos_dvov);
        const __m256d dqs_dvbs = _mm256_mul_pd(_mm256_sub_pd(v_zero, dqs_dvgs), dvth_dvbs);
        const __m256d dqs_dvds = _mm256_sub_pd(v_zero, shift_dvds);

        _mm256_storeu_pd(out_ids + i, ids);
        _mm256_storeu_pd(out_gm + i, gm);
        _mm256_storeu_pd(out_gds + i, gds);
        _mm256_storeu_pd(out_gmb + i, gmb);
        _mm256_storeu_pd(out_qd + i, qd);
        _mm256_storeu_pd(out_qs + i, qs);
        _mm256_storeu_pd(out_dqd_dvgs + i, dqd_dvgs);
        _mm256_storeu_pd(out_dqd_dvds + i, dqd_dvds);
        _mm256_storeu_pd(out_dqd_dvbs + i, dqd_dvbs);
        _mm256_storeu_pd(out_dqs_dvgs + i, dqs_dvgs);
        _mm256_storeu_pd(out_dqs_dvds + i, dqs_dvds);
        _mm256_storeu_pd(out_dqs_dvbs + i, dqs_dvbs);
    }

    constexpr double kDelta = 1.0e-3;
    for (; i < count; ++i) {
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

#else

void axpy_avx2(double* y, double alpha, const double* x, std::size_t n) noexcept {
    for (std::size_t i = 0; i < n; ++i) y[i] += alpha * x[i];
}

bool linear_combine2_avx2(
    double* out, double a, const double* x, double b, const double* y, std::size_t n) noexcept {
    for (std::size_t i = 0; i < n; ++i) {
        const double v = a * x[i] + b * y[i];
        if (!std::isfinite(v)) return false;
        out[i] = v;
    }
    return true;
}

bool linear_combine2_add_avx2(
    double* out, double a, const double* x, double b, const double* y, const double* bias, std::size_t n) noexcept {
    for (std::size_t i = 0; i < n; ++i) {
        const double v = a * x[i] + b * y[i] + bias[i];
        if (!std::isfinite(v)) return false;
        out[i] = v;
    }
    return true;
}

void negated_limiting_rhs_avx2(
    double* rhs, const double* res, double f_scale, const double* f_lim,
    double alpha, const double* q_lim, std::size_t n) noexcept {
    for (std::size_t i = 0; i < n; ++i) {
        rhs[i] = -(res[i] + f_scale * f_lim[i] + alpha * q_lim[i]);
    }
}

double dot_avx2(const double* a, const double* b, std::size_t n) noexcept {
    double s = 0.0;
    for (std::size_t i = 0; i < n; ++i) s += a[i] * b[i];
    return s;
}

double max_abs_avx2(const double* x, std::size_t n) noexcept {
    double w = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (!std::isfinite(x[i])) return std::numeric_limits<double>::infinity();
        w = std::max(w, std::abs(x[i]));
    }
    return w;
}

double scaled_residual_segment_avx2(
    const double* res, const double* x, std::size_t n, double abstol, double reltol) noexcept {
    double w = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (!std::isfinite(res[i])) return std::numeric_limits<double>::infinity();
        w = std::max(w, std::abs(res[i]) / (abstol + reltol * std::max(1.0, std::abs(x[i]))));
    }
    return w;
}

double scaled_update_segment_avx2(
    const double* x, const double* dx, std::size_t n, double abstol, double reltol) noexcept {
    double w = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (!std::isfinite(dx[i])) return std::numeric_limits<double>::infinity();
        const double mag = std::max(std::abs(x[i]), std::abs(x[i] + dx[i]));
        w = std::max(w, std::abs(dx[i]) / (abstol + reltol * mag));
    }
    return w;
}

void exp_batch_avx2(double* out, const double* x, std::size_t n) noexcept {
    for (std::size_t i = 0; i < n; ++i) out[i] = std::exp(x[i]);
}

void shockley_diode_batch_avx2(
    std::size_t count, const double* vd, const double* is_eff, const double* inv_nvt,
    const double* gmin, const double* tt_s, double* out_i, double* out_g,
    double* out_q, double* out_c) noexcept {
    constexpr double kExpMaxArg = 80.0;
    const double exp_max = std::exp(kExpMaxArg);
    const double expm1_max = std::expm1(kExpMaxArg);
    for (std::size_t i = 0; i < count; ++i) {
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

void mosfet_l1_channel_batch_avx2(
    std::size_t count, const double* vgs, const double* vds, const double* vbs,
    const double* vth0_mag, const double* gamma, const double* phi, const double* sqrt_phi,
    const double* beta, const double* lambda, const double* c_ox_tot,
    double* out_ids, double* out_gm, double* out_gds, double* out_gmb,
    double* out_qd, double* out_qs,
    double* out_dqd_dvgs, double* out_dqd_dvds, double* out_dqd_dvbs,
    double* out_dqs_dvgs, double* out_dqs_dvds, double* out_dqs_dvbs) noexcept {
    constexpr double kDelta = 1.0e-3;
    for (std::size_t i = 0; i < count; ++i) {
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

#endif

}  // namespace spice::simd::detail
