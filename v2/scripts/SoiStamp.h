#pragma once
#include <stddef.h>
#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

// ARCH-QUAL-073. Convert a local row-major G + rate*C stamp to farads.
// The two disjoint spans have exactly count active entries. No reduction,
// approximate reciprocal or access to padding, including odd-sized matrices.
static inline void soi_extract_capacitance(double *total, const double *g, size_t count, double rate)
{
    size_t i = 0;
#if defined(_M_X64) || defined(__SSE2__)
    const __m128d scale = _mm_set1_pd(rate);
    for (; count - i >= 2; i += 2)
    {
        const __m128d delta = _mm_sub_pd(_mm_loadu_pd(total + i), _mm_loadu_pd(g + i));
        _mm_storeu_pd(total + i, _mm_div_pd(delta, scale));
    }
#endif
    for (; i < count; ++i)
        total[i] = (total[i] - g[i]) / rate;
}
