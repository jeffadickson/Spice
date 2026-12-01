using System.Numerics;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Runtime.Intrinsics;
using System.Runtime.Intrinsics.Arm;
using System.Runtime.Intrinsics.X86;
using Spice.Ir;

namespace Spice.Sdk;

/// <summary>
/// Hardware-accelerated .NET 11 SIMD waveform analytics, differential parity comparison,
/// complex AC/RF transforms, and downsampling built on <see cref="Vector{T}"/> and
/// <see cref="Vector256{T}"/> / <see cref="Vector512{T}"/> intrinsics.
///
/// RyuJIT automatically specializes <see cref="Vector{T}"/> to the host CPU's widest
/// SIMD register (AVX-512 8-wide, AVX2 4-wide, SSE2/NEON 2-wide) at runtime with zero
/// external native dependencies.
/// </summary>
public static class SimdWaveformOps
{
    /// <summary>True when JIT hardware SIMD vectorization is active on this host.</summary>
    public static bool IsHardwareAccelerated => Vector.IsHardwareAccelerated;

    /// <summary>Active hardware lane count for <see cref="double"/> elements.</summary>
    public static int DoubleLaneCount => Vector<double>.Count;

    /// <summary>Human-readable active .NET SIMD ISA label for diagnostics and info JSON.</summary>
    public static string RuntimeIsaName
    {
        get
        {
            if (Avx512F.IsSupported) return "avx512f";
            if (Avx2.IsSupported && Fma.IsSupported) return "avx2+fma";
            if (Avx2.IsSupported) return "avx2";
            if (Avx.IsSupported) return "avx";
            if (Sse2.IsSupported) return "sse2";
            if (AdvSimd.Arm64.IsSupported) return "neon";
            return Vector.IsHardwareAccelerated ? "vector" : "scalar";
        }
    }

    /// <summary>
    /// Zero-copy span extraction for <see cref="double"/> arrays and <see cref="List{T}"/> instances,
    /// falling back to a single array copy only for custom <see cref="IReadOnlyList{T}"/> implementations.
    /// </summary>
    public static ReadOnlySpan<double> AsReadOnlySpan(IReadOnlyList<double> values)
    {
        if (values is double[] arr) return arr;
        if (values is List<double> list) return CollectionsMarshal.AsSpan(list);
        var copy = new double[values.Count];
        for (int i = 0; i < copy.Length; ++i) copy[i] = values[i];
        return copy;
    }

    /// <summary>
    /// Zero-copy span extraction for <see cref="ComplexSample"/> arrays and lists.
    /// </summary>
    public static ReadOnlySpan<ComplexSample> AsReadOnlySpan(IReadOnlyList<ComplexSample> values)
    {
        if (values is ComplexSample[] arr) return arr;
        if (values is List<ComplexSample> list) return CollectionsMarshal.AsSpan(list);
        var copy = new ComplexSample[values.Count];
        for (int i = 0; i < copy.Length; ++i) copy[i] = values[i];
        return copy;
    }

    /// <summary>
    /// Single-pass hardware-vectorized (Min, Max) over <paramref name="values"/>.
    /// Returns (NaN, NaN) if <paramref name="values"/> is empty or contains any NaN sample (fail-closed).
    /// </summary>
    public static (double Min, double Max) MinMax(ReadOnlySpan<double> values)
    {
        if (values.IsEmpty) return (double.NaN, double.NaN);

        int i = 0;
        int n = values.Length;
        double minVal = values[0];
        double maxVal = values[0];

        if (Avx2.IsSupported && n >= 4)
        {
            ref double r = ref MemoryMarshal.GetReference(values);
            var vmin0 = Vector256.LoadUnsafe(ref r, 0);
            var vmax0 = vmin0;
            var ordMask = Avx.CompareEqual(vmin0, vmin0);
            i = 4;
            if (n >= 8)
            {
                var vmin1 = Vector256.LoadUnsafe(ref r, 4);
                var vmax1 = vmin1;
                ordMask = Avx.And(ordMask, Avx.CompareEqual(vmin1, vmin1));
                i = 8;
                for (; i + 8 <= n; i += 8)
                {
                    var v0 = Vector256.LoadUnsafe(ref r, (nuint)i);
                    var v1 = Vector256.LoadUnsafe(ref r, (nuint)(i + 4));
                    ordMask = Avx.And(ordMask, Avx.CompareEqual(v0, v0));
                    ordMask = Avx.And(ordMask, Avx.CompareEqual(v1, v1));
                    vmin0 = Avx.Min(vmin0, v0);
                    vmax0 = Avx.Max(vmax0, v0);
                    vmin1 = Avx.Min(vmin1, v1);
                    vmax1 = Avx.Max(vmax1, v1);
                }
                vmin0 = Avx.Min(vmin0, vmin1);
                vmax0 = Avx.Max(vmax0, vmax1);
            }
            for (; i + 4 <= n; i += 4)
            {
                var v0 = Vector256.LoadUnsafe(ref r, (nuint)i);
                ordMask = Avx.And(ordMask, Avx.CompareEqual(v0, v0));
                vmin0 = Avx.Min(vmin0, v0);
                vmax0 = Avx.Max(vmax0, v0);
            }
            if (Avx.MoveMask(ordMask) != 0xF)
            {
                return (double.NaN, double.NaN);
            }
            var loMin = Sse2.Min(vmin0.GetLower(), vmin0.GetUpper());
            var loMax = Sse2.Max(vmax0.GetLower(), vmax0.GetUpper());
            minVal = Math.Min(loMin.ToScalar(), loMin.GetElement(1));
            maxVal = Math.Max(loMax.ToScalar(), loMax.GetElement(1));
        }
        else if (Vector.IsHardwareAccelerated && n >= Vector<double>.Count)
        {
            int w = Vector<double>.Count;
            var vmin = new Vector<double>(values);
            var vmax = vmin;
            var allNonNan = Vector.Equals(vmin, vmin);
            i = w;
            for (; i + w <= n; i += w)
            {
                var v = new Vector<double>(values.Slice(i));
                allNonNan &= Vector.Equals(v, v);
                vmin = Vector.Min(vmin, v);
                vmax = Vector.Max(vmax, v);
            }
            if (allNonNan != new Vector<long>(-1))
            {
                return (double.NaN, double.NaN);
            }
            minVal = vmin[0];
            maxVal = vmax[0];
            for (int lane = 1; lane < w; ++lane)
            {
                if (vmin[lane] < minVal) minVal = vmin[lane];
                if (vmax[lane] > maxVal) maxVal = vmax[lane];
            }
        }

        if (double.IsNaN(minVal) || double.IsNaN(maxVal))
        {
            return (double.NaN, double.NaN);
        }

        for (; i < n; ++i)
        {
            double v = values[i];
            if (double.IsNaN(v)) return (double.NaN, double.NaN);
            if (v < minVal) minVal = v;
            if (v > maxVal) maxVal = v;
        }
        return (minVal, maxVal);
    }

    /// <summary>Hardware-vectorized minimum value over <paramref name="values"/>.</summary>
    public static double Min(ReadOnlySpan<double> values) => MinMax(values).Min;

    /// <summary>Hardware-vectorized maximum value over <paramref name="values"/>.</summary>
    public static double Max(ReadOnlySpan<double> values) => MinMax(values).Max;

    /// <summary>Hardware-vectorized peak-to-peak amplitude (Max - Min) in a single pass.</summary>
    public static double PeakToPeak(ReadOnlySpan<double> values)
    {
        if (values.IsEmpty) return double.NaN;
        var (min, max) = MinMax(values);
        return max - min;
    }

    /// <summary>Hardware-vectorized infinity norm max_i |x[i]| (propagates NaN fail-closed).</summary>
    public static double MaxAbs(ReadOnlySpan<double> values)
    {
        if (values.IsEmpty) return 0.0;
        int i = 0;
        int n = values.Length;
        double worst = 0.0;

        if (Avx2.IsSupported && n >= 4)
        {
            ref double r = ref MemoryMarshal.GetReference(values);
            var absMask = Vector256.Create(0x7FFF_FFFF_FFFF_FFFFL).AsDouble();
            var acc0 = Vector256<double>.Zero;
            var acc1 = Vector256<double>.Zero;
            var ordMask = Avx.CompareEqual(acc0, acc0);
            for (; i + 8 <= n; i += 8)
            {
                var v0 = Vector256.LoadUnsafe(ref r, (nuint)i);
                var v1 = Vector256.LoadUnsafe(ref r, (nuint)(i + 4));
                ordMask = Avx.And(ordMask, Avx.CompareEqual(v0, v0));
                ordMask = Avx.And(ordMask, Avx.CompareEqual(v1, v1));
                acc0 = Avx.Max(acc0, Avx.And(v0, absMask));
                acc1 = Avx.Max(acc1, Avx.And(v1, absMask));
            }
            for (; i + 4 <= n; i += 4)
            {
                var v0 = Vector256.LoadUnsafe(ref r, (nuint)i);
                ordMask = Avx.And(ordMask, Avx.CompareEqual(v0, v0));
                acc0 = Avx.Max(acc0, Avx.And(v0, absMask));
            }
            if (Avx.MoveMask(ordMask) != 0xF)
            {
                return double.NaN;
            }
            acc0 = Avx.Max(acc0, acc1);
            var lo = Sse2.Max(acc0.GetLower(), acc0.GetUpper());
            worst = Math.Max(lo.ToScalar(), lo.GetElement(1));
        }
        else if (Vector.IsHardwareAccelerated && n >= Vector<double>.Count)
        {
            int w = Vector<double>.Count;
            var vacc = Vector<double>.Zero;
            var allNonNan = new Vector<long>(-1);
            for (; i + w <= n; i += w)
            {
                var v = new Vector<double>(values.Slice(i));
                allNonNan &= Vector.Equals(v, v);
                vacc = Vector.Max(vacc, Vector.Abs(v));
            }
            if (allNonNan != new Vector<long>(-1))
            {
                return double.NaN;
            }
            for (int lane = 0; lane < w; ++lane)
            {
                double v = vacc[lane];
                if (v > worst) worst = v;
            }
        }
        for (; i < n; ++i)
        {
            double v = Math.Abs(values[i]);
            if (double.IsNaN(v)) return double.NaN;
            if (v > worst) worst = v;
        }
        return worst;
    }

    /// <summary>2× unrolled hardware-vectorized summation.</summary>
    public static double Sum(ReadOnlySpan<double> values)
    {
        int n = values.Length;
        int i = 0;
        double sum = 0.0;

        int w = Vector<double>.Count;
        if (Vector.IsHardwareAccelerated && n >= w)
        {
            var acc0 = Vector<double>.Zero;
            var acc1 = Vector<double>.Zero;
            int w2 = w * 2;
            for (; i + w2 <= n; i += w2)
            {
                acc0 += new Vector<double>(values.Slice(i));
                acc1 += new Vector<double>(values.Slice(i + w));
            }
            for (; i + w <= n; i += w)
            {
                acc0 += new Vector<double>(values.Slice(i));
            }
            sum = Vector.Sum(acc0 + acc1);
        }

        for (; i < n; ++i) sum += values[i];
        return sum;
    }

    /// <summary>Hardware-vectorized arithmetic mean.</summary>
    public static double Mean(ReadOnlySpan<double> values) =>
        values.IsEmpty ? double.NaN : Sum(values) / values.Length;

    /// <summary>
    /// 4-accumulator FMA/AVX2 (or <see cref="Vector{T}"/>) dot product sum_i a[i] * b[i].
    /// </summary>
    public static double Dot(ReadOnlySpan<double> a, ReadOnlySpan<double> b)
    {
        if (a.Length != b.Length)
        {
            throw new ArgumentException($"Vector lengths must match ({a.Length} != {b.Length}).");
        }
        int n = a.Length;
        int i = 0;
        double total = 0.0;

        if (Avx2.IsSupported && Fma.IsSupported && n >= 4)
        {
            ref double ra = ref MemoryMarshal.GetReference(a);
            ref double rb = ref MemoryMarshal.GetReference(b);
            var acc0 = Vector256<double>.Zero;
            var acc1 = Vector256<double>.Zero;
            var acc2 = Vector256<double>.Zero;
            var acc3 = Vector256<double>.Zero;
            for (; i + 16 <= n; i += 16)
            {
                acc0 = Fma.MultiplyAdd(Vector256.LoadUnsafe(ref ra, (nuint)i), Vector256.LoadUnsafe(ref rb, (nuint)i), acc0);
                acc1 = Fma.MultiplyAdd(Vector256.LoadUnsafe(ref ra, (nuint)(i + 4)), Vector256.LoadUnsafe(ref rb, (nuint)(i + 4)), acc1);
                acc2 = Fma.MultiplyAdd(Vector256.LoadUnsafe(ref ra, (nuint)(i + 8)), Vector256.LoadUnsafe(ref rb, (nuint)(i + 8)), acc2);
                acc3 = Fma.MultiplyAdd(Vector256.LoadUnsafe(ref ra, (nuint)(i + 12)), Vector256.LoadUnsafe(ref rb, (nuint)(i + 12)), acc3);
            }
            for (; i + 4 <= n; i += 4)
            {
                acc0 = Fma.MultiplyAdd(Vector256.LoadUnsafe(ref ra, (nuint)i), Vector256.LoadUnsafe(ref rb, (nuint)i), acc0);
            }
            var sumV = (acc0 + acc1) + (acc2 + acc3);
            total = Vector256.Sum(sumV);
        }
        else if (Vector.IsHardwareAccelerated && n >= Vector<double>.Count)
        {
            int w = Vector<double>.Count;
            var acc0 = Vector<double>.Zero;
            var acc1 = Vector<double>.Zero;
            for (; i + w * 2 <= n; i += w * 2)
            {
                acc0 += new Vector<double>(a.Slice(i)) * new Vector<double>(b.Slice(i));
                acc1 += new Vector<double>(a.Slice(i + w)) * new Vector<double>(b.Slice(i + w));
            }
            for (; i + w <= n; i += w)
            {
                acc0 += new Vector<double>(a.Slice(i)) * new Vector<double>(b.Slice(i));
            }
            total = Vector.Sum(acc0 + acc1);
        }

        for (; i < n; ++i) total += a[i] * b[i];
        return total;
    }

    /// <summary>Hardware-vectorized Root-Mean-Square: sqrt(mean(x[i]^2)).</summary>
    public static double Rms(ReadOnlySpan<double> values) =>
        values.IsEmpty ? double.NaN : Math.Sqrt(Dot(values, values) / values.Length);

    /// <summary>
    /// Hardware-vectorized mean and population standard deviation (useful for Monte Carlo & corner sweeps).
    /// </summary>
    public static (double Mean, double StdDev) MeanAndStdDev(ReadOnlySpan<double> values)
    {
        if (values.IsEmpty) return (double.NaN, double.NaN);
        double mean = Mean(values);
        int n = values.Length;
        int i = 0;
        double sumSq = 0.0;

        if (Avx2.IsSupported && Fma.IsSupported && n >= 4)
        {
            ref double r = ref MemoryMarshal.GetReference(values);
            var vMean = Vector256.Create(mean);
            var acc0 = Vector256<double>.Zero;
            var acc1 = Vector256<double>.Zero;
            for (; i + 8 <= n; i += 8)
            {
                var d0 = Vector256.LoadUnsafe(ref r, (nuint)i) - vMean;
                var d1 = Vector256.LoadUnsafe(ref r, (nuint)(i + 4)) - vMean;
                acc0 = Fma.MultiplyAdd(d0, d0, acc0);
                acc1 = Fma.MultiplyAdd(d1, d1, acc1);
            }
            for (; i + 4 <= n; i += 4)
            {
                var d0 = Vector256.LoadUnsafe(ref r, (nuint)i) - vMean;
                acc0 = Fma.MultiplyAdd(d0, d0, acc0);
            }
            sumSq = Vector256.Sum(acc0 + acc1);
        }
        else if (Vector.IsHardwareAccelerated && n >= Vector<double>.Count)
        {
            int w = Vector<double>.Count;
            var vMean = new Vector<double>(mean);
            var acc = Vector<double>.Zero;
            for (; i + w <= n; i += w)
            {
                var d = new Vector<double>(values.Slice(i)) - vMean;
                acc += d * d;
            }
            sumSq = Vector.Sum(acc);
        }

        for (; i < n; ++i)
        {
            double d = values[i] - mean;
            sumSq += d * d;
        }
        return (mean, Math.Sqrt(sumSq / n));
    }

    /// <summary>
    /// Hardware-vectorized trapezoidal definite integral: sum_i 0.5 * (y[i] + y[i+1]) * (t[i+1] - t[i]).
    /// </summary>
    public static double TrapezoidalIntegral(ReadOnlySpan<double> axis, ReadOnlySpan<double> values)
    {
        if (axis.Length != values.Length)
        {
            throw new ArgumentException($"Axis and value lengths must match ({axis.Length} != {values.Length}).");
        }
        if (axis.Length < 2) return 0.0;

        int segs = axis.Length - 1;
        int i = 0;
        double sum2 = 0.0; // accumulate 2 * integral, halve once at end

        if (Avx2.IsSupported && Fma.IsSupported && segs >= 4)
        {
            ref double rt = ref MemoryMarshal.GetReference(axis);
            ref double ry = ref MemoryMarshal.GetReference(values);
            var acc0 = Vector256<double>.Zero;
            var acc1 = Vector256<double>.Zero;
            for (; i + 8 <= segs; i += 8)
            {
                var dt0 = Vector256.LoadUnsafe(ref rt, (nuint)(i + 1)) - Vector256.LoadUnsafe(ref rt, (nuint)i);
                var sy0 = Vector256.LoadUnsafe(ref ry, (nuint)(i + 1)) + Vector256.LoadUnsafe(ref ry, (nuint)i);
                acc0 = Fma.MultiplyAdd(dt0, sy0, acc0);

                var dt1 = Vector256.LoadUnsafe(ref rt, (nuint)(i + 5)) - Vector256.LoadUnsafe(ref rt, (nuint)(i + 4));
                var sy1 = Vector256.LoadUnsafe(ref ry, (nuint)(i + 5)) + Vector256.LoadUnsafe(ref ry, (nuint)(i + 4));
                acc1 = Fma.MultiplyAdd(dt1, sy1, acc1);
            }
            for (; i + 4 <= segs; i += 4)
            {
                var dt0 = Vector256.LoadUnsafe(ref rt, (nuint)(i + 1)) - Vector256.LoadUnsafe(ref rt, (nuint)i);
                var sy0 = Vector256.LoadUnsafe(ref ry, (nuint)(i + 1)) + Vector256.LoadUnsafe(ref ry, (nuint)i);
                acc0 = Fma.MultiplyAdd(dt0, sy0, acc0);
            }
            sum2 = Vector256.Sum(acc0 + acc1);
        }
        else if (Vector.IsHardwareAccelerated && segs >= Vector<double>.Count)
        {
            int w = Vector<double>.Count;
            var acc = Vector<double>.Zero;
            for (; i + w <= segs; i += w)
            {
                var dt = new Vector<double>(axis.Slice(i + 1)) - new Vector<double>(axis.Slice(i));
                var sy = new Vector<double>(values.Slice(i + 1)) + new Vector<double>(values.Slice(i));
                acc += dt * sy;
            }
            sum2 = Vector.Sum(acc);
        }

        for (; i < segs; ++i)
        {
            sum2 += (axis[i + 1] - axis[i]) * (values[i + 1] + values[i]);
        }
        return 0.5 * sum2;
    }

    /// <summary>Hardware-vectorized y[i] += alpha * x[i] (4× unrolled AVX2+FMA / Vector&lt;double&gt;).</summary>
    public static void Axpy(Span<double> y, double alpha, ReadOnlySpan<double> x)
    {
        if (y.Length != x.Length)
        {
            throw new ArgumentException($"Span lengths must match ({y.Length} != {x.Length}).");
        }
        int n = y.Length;
        int i = 0;

        if (Avx2.IsSupported && Fma.IsSupported && n >= 4)
        {
            ref double ry = ref MemoryMarshal.GetReference(y);
            ref double rx = ref MemoryMarshal.GetReference(x);
            var va = Vector256.Create(alpha);
            for (; i + 16 <= n; i += 16)
            {
                var r0 = Fma.MultiplyAdd(va, Vector256.LoadUnsafe(ref rx, (nuint)i), Vector256.LoadUnsafe(ref ry, (nuint)i));
                var r1 = Fma.MultiplyAdd(va, Vector256.LoadUnsafe(ref rx, (nuint)(i + 4)), Vector256.LoadUnsafe(ref ry, (nuint)(i + 4)));
                var r2 = Fma.MultiplyAdd(va, Vector256.LoadUnsafe(ref rx, (nuint)(i + 8)), Vector256.LoadUnsafe(ref ry, (nuint)(i + 8)));
                var r3 = Fma.MultiplyAdd(va, Vector256.LoadUnsafe(ref rx, (nuint)(i + 12)), Vector256.LoadUnsafe(ref ry, (nuint)(i + 12)));
                r0.StoreUnsafe(ref ry, (nuint)i);
                r1.StoreUnsafe(ref ry, (nuint)(i + 4));
                r2.StoreUnsafe(ref ry, (nuint)(i + 8));
                r3.StoreUnsafe(ref ry, (nuint)(i + 12));
            }
            for (; i + 4 <= n; i += 4)
            {
                var r0 = Fma.MultiplyAdd(va, Vector256.LoadUnsafe(ref rx, (nuint)i), Vector256.LoadUnsafe(ref ry, (nuint)i));
                r0.StoreUnsafe(ref ry, (nuint)i);
            }
        }
        else if (Vector.IsHardwareAccelerated && n >= Vector<double>.Count)
        {
            int w = Vector<double>.Count;
            var va = new Vector<double>(alpha);
            for (; i + w <= n; i += w)
            {
                var vy = new Vector<double>(y.Slice(i)) + va * new Vector<double>(x.Slice(i));
                vy.CopyTo(y.Slice(i));
            }
        }

        for (; i < n; ++i) y[i] += alpha * x[i];
    }

    /// <summary>Hardware-vectorized affine transform dst[i] = scale * src[i] + offset.</summary>
    public static void ScaleOffset(ReadOnlySpan<double> src, Span<double> dst, double scale, double offset)
    {
        if (src.Length != dst.Length)
        {
            throw new ArgumentException($"Span lengths must match ({src.Length} != {dst.Length}).");
        }
        int n = src.Length;
        int i = 0;

        if (Avx2.IsSupported && Fma.IsSupported && n >= 4)
        {
            ref double rs = ref MemoryMarshal.GetReference(src);
            ref double rd = ref MemoryMarshal.GetReference(dst);
            var vs = Vector256.Create(scale);
            var vo = Vector256.Create(offset);
            for (; i + 8 <= n; i += 8)
            {
                Fma.MultiplyAdd(vs, Vector256.LoadUnsafe(ref rs, (nuint)i), vo).StoreUnsafe(ref rd, (nuint)i);
                Fma.MultiplyAdd(vs, Vector256.LoadUnsafe(ref rs, (nuint)(i + 4)), vo).StoreUnsafe(ref rd, (nuint)(i + 4));
            }
            for (; i + 4 <= n; i += 4)
            {
                Fma.MultiplyAdd(vs, Vector256.LoadUnsafe(ref rs, (nuint)i), vo).StoreUnsafe(ref rd, (nuint)i);
            }
        }
        else if (Vector.IsHardwareAccelerated && n >= Vector<double>.Count)
        {
            int w = Vector<double>.Count;
            var vs = new Vector<double>(scale);
            var vo = new Vector<double>(offset);
            for (; i + w <= n; i += w)
            {
                (vs * new Vector<double>(src.Slice(i)) + vo).CopyTo(dst.Slice(i));
            }
        }

        for (; i < n; ++i) dst[i] = scale * src[i] + offset;
    }

    /// <summary>
    /// Hardware-vectorized complex AC magnitude over contiguous SOA real/imaginary spans:
    /// dst[i] = sqrt(real[i]^2 + imag[i]^2).
    /// </summary>
    public static void ComplexMagnitude(ReadOnlySpan<double> real, ReadOnlySpan<double> imag, Span<double> dst)
    {
        if (real.Length != imag.Length || real.Length != dst.Length)
        {
            throw new ArgumentException($"Span lengths must match ({real.Length}, {imag.Length}, {dst.Length}).");
        }
        int n = real.Length;
        int i = 0;

        if (Avx2.IsSupported && Fma.IsSupported && n >= 4)
        {
            ref double rr = ref MemoryMarshal.GetReference(real);
            ref double ri = ref MemoryMarshal.GetReference(imag);
            ref double rd = ref MemoryMarshal.GetReference(dst);
            for (; i + 8 <= n; i += 8)
            {
                var re0 = Vector256.LoadUnsafe(ref rr, (nuint)i);
                var im0 = Vector256.LoadUnsafe(ref ri, (nuint)i);
                Avx.Sqrt(Fma.MultiplyAdd(re0, re0, im0 * im0)).StoreUnsafe(ref rd, (nuint)i);

                var re1 = Vector256.LoadUnsafe(ref rr, (nuint)(i + 4));
                var im1 = Vector256.LoadUnsafe(ref ri, (nuint)(i + 4));
                Avx.Sqrt(Fma.MultiplyAdd(re1, re1, im1 * im1)).StoreUnsafe(ref rd, (nuint)(i + 4));
            }
            for (; i + 4 <= n; i += 4)
            {
                var re0 = Vector256.LoadUnsafe(ref rr, (nuint)i);
                var im0 = Vector256.LoadUnsafe(ref ri, (nuint)i);
                Avx.Sqrt(Fma.MultiplyAdd(re0, re0, im0 * im0)).StoreUnsafe(ref rd, (nuint)i);
            }
        }
        else if (Vector.IsHardwareAccelerated && n >= Vector<double>.Count)
        {
            int w = Vector<double>.Count;
            for (; i + w <= n; i += w)
            {
                var re = new Vector<double>(real.Slice(i));
                var im = new Vector<double>(imag.Slice(i));
                Vector.SquareRoot(re * re + im * im).CopyTo(dst.Slice(i));
            }
        }

        for (; i < n; ++i)
        {
            double re = real[i];
            double im = imag[i];
            dst[i] = Math.Sqrt(re * re + im * im);
        }
    }

    /// <summary>
    /// Hardware-vectorized complex AC magnitude: dst[i] = sqrt(re[i]^2 + im[i]^2).
    /// </summary>
    public static void ComplexMagnitude(ReadOnlySpan<ComplexSample> src, Span<double> dst)
    {
        if (src.Length != dst.Length)
        {
            throw new ArgumentException($"Span lengths must match ({src.Length} != {dst.Length}).");
        }
        int n = src.Length;
        int i = 0;

        if (Avx2.IsSupported && Fma.IsSupported && n >= 4)
        {
            ref ComplexSample rs = ref MemoryMarshal.GetReference(src);
            ref double rd = ref MemoryMarshal.GetReference(dst);
            for (; i + 4 <= n; i += 4)
            {
                var c0 = Unsafe.Add(ref rs, i);
                var c1 = Unsafe.Add(ref rs, i + 1);
                var c2 = Unsafe.Add(ref rs, i + 2);
                var c3 = Unsafe.Add(ref rs, i + 3);
                var re = Vector256.Create(c0.Real, c1.Real, c2.Real, c3.Real);
                var im = Vector256.Create(c0.Imaginary, c1.Imaginary, c2.Imaginary, c3.Imaginary);
                var mag = Avx.Sqrt(Fma.MultiplyAdd(re, re, im * im));
                mag.StoreUnsafe(ref rd, (nuint)i);
            }
        }
        else if (Vector.IsHardwareAccelerated && Vector<double>.Count == 2 && n >= 2)
        {
            for (; i + 2 <= n; i += 2)
            {
                var c0 = src[i];
                var c1 = src[i + 1];
                var re = Vector128.Create(c0.Real, c1.Real);
                var im = Vector128.Create(c0.Imaginary, c1.Imaginary);
                var mag = Vector128.Sqrt(re * re + im * im);
                dst[i] = mag[0];
                dst[i + 1] = mag[1];
            }
        }

        for (; i < n; ++i)
        {
            var c = src[i];
            dst[i] = Math.Sqrt(c.Real * c.Real + c.Imaginary * c.Imaginary);
        }
    }

    /// <summary>Allocates and computes hardware-vectorized AC magnitudes.</summary>
    public static double[] ComplexMagnitude(IReadOnlyList<ComplexSample> src)
    {
        var dst = new double[src.Count];
        ComplexMagnitude(AsReadOnlySpan(src), dst);
        return dst;
    }

    /// <summary>
    /// Hardware-vectorized 20 * log10(max(mag[i], floor)) using IEEE-754 exponent/mantissa
    /// decomposition and a degree-17 rational series on Vector256&lt;double&gt; (&lt; 1e-13 accuracy).
    /// Non-finite inputs (NaN, +Infinity) match <see cref="Math.Log10"/> exactly.
    /// </summary>
    public static void MagnitudeToDb(ReadOnlySpan<double> mag, Span<double> dst, double floor = 1e-30)
    {
        if (mag.Length != dst.Length)
        {
            throw new ArgumentException($"Span lengths must match ({mag.Length} != {dst.Length}).");
        }
        if (!(floor > 0.0) || !double.IsFinite(floor))
        {
            throw new ArgumentOutOfRangeException(nameof(floor), "Floor must be strictly positive and finite.");
        }
        int n = mag.Length;
        int i = 0;

        if (Avx2.IsSupported && Fma.IsSupported && n >= 4)
        {
            ref double rm = ref MemoryMarshal.GetReference(mag);
            ref double rd = ref MemoryMarshal.GetReference(dst);
            var vFloor = Vector256.Create(floor);
            var vMaxVal = Vector256.Create(double.MaxValue);
            var v20Log10E = Vector256.Create(20.0 / Math.Log(10.0));
            var v20Log10_2 = Vector256.Create(20.0 * Math.Log10(2.0));
            for (; i + 4 <= n; i += 4)
            {
                var raw = Vector256.LoadUnsafe(ref rm, (nuint)i);
                // Put raw second so x86 vmaxpd preserves NaN if raw has any NaN lane.
                var x = Avx.Max(vFloor, raw);
                if (Avx.MoveMask(Avx.CompareLessThanOrEqual(x, vMaxVal)) != 0xF)
                {
                    for (int k = i; k < i + 4; ++k)
                    {
                        dst[k] = 20.0 * Math.Log10(Math.Max(mag[k], floor));
                    }
                    continue;
                }
                var db = FastDb256(x, v20Log10E, v20Log10_2);
                db.StoreUnsafe(ref rd, (nuint)i);
            }
        }

        for (; i < n; ++i)
        {
            dst[i] = 20.0 * Math.Log10(Math.Max(mag[i], floor));
        }
    }

    /// <summary>Allocates and computes hardware-vectorized AC dB series directly from complex samples.</summary>
    public static double[] ComplexMagnitudeDb(IReadOnlyList<ComplexSample> src, double floor = 1e-30)
    {
        var buf = new double[src.Count];
        ComplexMagnitude(AsReadOnlySpan(src), buf);
        MagnitudeToDb(buf, buf, floor);
        return buf;
    }

    /// <summary>Computes AC phase in degrees into a pre-allocated buffer (zero LINQ allocations).</summary>
    public static void ComplexPhaseDeg(ReadOnlySpan<ComplexSample> src, Span<double> dst)
    {
        if (src.Length != dst.Length)
        {
            throw new ArgumentException($"Span lengths must match ({src.Length} != {dst.Length}).");
        }
        const double RadToDeg = 180.0 / Math.PI;
        for (int i = 0; i < src.Length; ++i)
        {
            var c = src[i];
            dst[i] = Math.Atan2(c.Imaginary, c.Real) * RadToDeg;
        }
    }

    /// <summary>Allocates and computes AC phase in degrees with zero LINQ overhead.</summary>
    public static double[] ComplexPhaseDeg(IReadOnlyList<ComplexSample> src)
    {
        var dst = new double[src.Count];
        ComplexPhaseDeg(AsReadOnlySpan(src), dst);
        return dst;
    }

    /// <summary>
    /// Hardware-vectorized differential comparison of two real-valued simulation waveforms:
    /// checks |ref[i] - cand[i]| &lt;= absTol + relTol * max(|ref[i]|, |cand[i]|) and reports
    /// exact (MaxAbsError, MaxRelError, Passed). Any NaN/Inf fails closed.
    /// </summary>
    public static (double MaxAbsError, double MaxRelError, bool Passed) CompareRealSeries(
        ReadOnlySpan<double> reference,
        ReadOnlySpan<double> candidate,
        double absTol,
        double relTol)
    {
        if (reference.Length != candidate.Length)
        {
            throw new ArgumentException($"Series lengths must match ({reference.Length} != {candidate.Length}).");
        }
        int n = reference.Length;
        int i = 0;
        double maxAbs = 0.0;
        double maxRel = 0.0;
        bool ok = true;

        if (Avx2.IsSupported && Fma.IsSupported && n >= 4)
        {
            ref double rr = ref MemoryMarshal.GetReference(reference);
            ref double rc = ref MemoryMarshal.GetReference(candidate);
            var absMask = Vector256.Create(0x7FFF_FFFF_FFFF_FFFFL).AsDouble();
            var vAbsTol = Vector256.Create(absTol);
            var vRelTol = Vector256.Create(relTol);
            var vZero = Vector256<double>.Zero;
            var vOne = Vector256.Create(1.0);
            var vMaxVal = Vector256.Create(double.MaxValue);
            var vMaxAbs = Vector256<double>.Zero;
            var vMaxRel = Vector256<double>.Zero;

            for (; i + 4 <= n; i += 4)
            {
                var vr = Vector256.LoadUnsafe(ref rr, (nuint)i);
                var vc = Vector256.LoadUnsafe(ref rc, (nuint)i);
                var absR = Avx.And(vr, absMask);
                var absC = Avx.And(vc, absMask);
                var diff = Avx.And(vr - vc, absMask);

                var finMask = Avx.And(
                    Avx.And(Avx.CompareLessThanOrEqual(absR, vMaxVal), Avx.CompareLessThanOrEqual(absC, vMaxVal)),
                    Avx.CompareLessThanOrEqual(diff, vMaxVal));
                if (Avx.MoveMask(finMask) != 0xF)
                {
                    ok = false;
                    for (int k = i; k < i + 4; ++k)
                    {
                        double d = Math.Abs(reference[k] - candidate[k]);
                        double dn = Math.Max(Math.Abs(reference[k]), Math.Abs(candidate[k]));
                        double rl = dn > 0.0 ? d / dn : 0.0;
                        if (d > maxAbs || double.IsNaN(d)) maxAbs = d;
                        if (rl > maxRel || double.IsNaN(rl)) maxRel = rl;
                    }
                    continue;
                }

                var denom = Avx.Max(absR, absC);
                var limit = Fma.MultiplyAdd(vRelTol, denom, vAbsTol);
                if (Avx.MoveMask(Avx.CompareGreaterThan(diff, limit)) != 0)
                {
                    ok = false;
                }

                var pos = Avx.CompareGreaterThan(denom, vZero);
                var safeDenom = Avx.BlendVariable(vOne, denom, pos);
                var rel = Avx.BlendVariable(vZero, diff / safeDenom, pos);
                vMaxAbs = Avx.Max(vMaxAbs, diff);
                vMaxRel = Avx.Max(vMaxRel, rel);
            }

            var loA = Sse2.Max(vMaxAbs.GetLower(), vMaxAbs.GetUpper());
            var loR = Sse2.Max(vMaxRel.GetLower(), vMaxRel.GetUpper());
            double ma = Math.Max(loA.ToScalar(), loA.GetElement(1));
            double mr = Math.Max(loR.ToScalar(), loR.GetElement(1));
            if (ma > maxAbs) maxAbs = ma;
            if (mr > maxRel) maxRel = mr;
        }
        else if (Vector.IsHardwareAccelerated && n >= Vector<double>.Count)
        {
            int w = Vector<double>.Count;
            var vAbsTol = new Vector<double>(absTol);
            var vRelTol = new Vector<double>(relTol);
            var vZero = Vector<double>.Zero;
            var vMaxVal = new Vector<double>(double.MaxValue);
            var vMaxAbs = Vector<double>.Zero;
            var vMaxRel = Vector<double>.Zero;

            for (; i + w <= n; i += w)
            {
                var vr = new Vector<double>(reference.Slice(i));
                var vc = new Vector<double>(candidate.Slice(i));
                var absR = Vector.Abs(vr);
                var absC = Vector.Abs(vc);
                var diff = Vector.Abs(vr - vc);

                // Fail closed if any lane is NaN or +/-Infinity.
                var finiteMask = Vector.LessThanOrEqual(absR, vMaxVal) &
                                 Vector.LessThanOrEqual(absC, vMaxVal) &
                                 Vector.LessThanOrEqual(diff, vMaxVal);
                if (finiteMask != new Vector<long>(-1))
                {
                    ok = false;
                    for (int k = i; k < i + w; ++k)
                    {
                        double d = Math.Abs(reference[k] - candidate[k]);
                        double dn = Math.Max(Math.Abs(reference[k]), Math.Abs(candidate[k]));
                        double rl = dn > 0.0 ? d / dn : 0.0;
                        if (d > maxAbs || double.IsNaN(d)) maxAbs = d;
                        if (rl > maxRel || double.IsNaN(rl)) maxRel = rl;
                    }
                    continue;
                }

                var denom = Vector.Max(absR, absC);
                var limit = vAbsTol + vRelTol * denom;
                if (Vector.GreaterThanAny(diff, limit))
                {
                    ok = false;
                }

                var posMask = Vector.GreaterThan(denom, vZero);
                var safeDenom = Vector.ConditionalSelect(posMask, denom, Vector<double>.One);
                var rel = Vector.ConditionalSelect(posMask, diff / safeDenom, vZero);

                vMaxAbs = Vector.Max(vMaxAbs, diff);
                vMaxRel = Vector.Max(vMaxRel, rel);
            }

            for (int lane = 0; lane < w; ++lane)
            {
                if (vMaxAbs[lane] > maxAbs) maxAbs = vMaxAbs[lane];
                if (vMaxRel[lane] > maxRel) maxRel = vMaxRel[lane];
            }
        }

        for (; i < n; ++i)
        {
            double r = reference[i];
            double c = candidate[i];
            double diff = Math.Abs(r - c);
            double denom = Math.Max(Math.Abs(r), Math.Abs(c));
            double rel = denom > 0.0 ? diff / denom : 0.0;
            if (diff > maxAbs || double.IsNaN(diff)) maxAbs = diff;
            if (rel > maxRel || double.IsNaN(rel)) maxRel = rel;
            if (!double.IsFinite(r) || !double.IsFinite(c) || diff > absTol + relTol * denom)
            {
                ok = false;
            }
        }
        return (maxAbs, maxRel, ok);
    }

    /// <summary>
    /// Hardware-vectorized differential comparison of two complex AC/RF waveforms.
    /// </summary>
    public static (double MaxAbsError, double MaxRelError, bool Passed) CompareComplexSeries(
        ReadOnlySpan<ComplexSample> reference,
        ReadOnlySpan<ComplexSample> candidate,
        double absTol,
        double relTol)
    {
        if (reference.Length != candidate.Length)
        {
            throw new ArgumentException($"Complex series lengths must match ({reference.Length} != {candidate.Length}).");
        }
        int n = reference.Length;
        int i = 0;
        double maxAbs = 0.0;
        double maxRel = 0.0;
        bool ok = true;

        if (Avx2.IsSupported && Fma.IsSupported && n >= 4)
        {
            ref ComplexSample rRef = ref MemoryMarshal.GetReference(reference);
            ref ComplexSample rCand = ref MemoryMarshal.GetReference(candidate);
            var vAbsTol = Vector256.Create(absTol);
            var vRelTol = Vector256.Create(relTol);
            var vZero = Vector256<double>.Zero;
            var vOne = Vector256.Create(1.0);
            var vMaxVal = Vector256.Create(double.MaxValue);
            var vMaxAbs = Vector256<double>.Zero;
            var vMaxRel = Vector256<double>.Zero;

            for (; i + 4 <= n; i += 4)
            {
                var r0 = Unsafe.Add(ref rRef, i);
                var r1 = Unsafe.Add(ref rRef, i + 1);
                var r2 = Unsafe.Add(ref rRef, i + 2);
                var r3 = Unsafe.Add(ref rRef, i + 3);
                var c0 = Unsafe.Add(ref rCand, i);
                var c1 = Unsafe.Add(ref rCand, i + 1);
                var c2 = Unsafe.Add(ref rCand, i + 2);
                var c3 = Unsafe.Add(ref rCand, i + 3);

                var rr = Vector256.Create(r0.Real, r1.Real, r2.Real, r3.Real);
                var ri = Vector256.Create(r0.Imaginary, r1.Imaginary, r2.Imaginary, r3.Imaginary);
                var cr = Vector256.Create(c0.Real, c1.Real, c2.Real, c3.Real);
                var ci = Vector256.Create(c0.Imaginary, c1.Imaginary, c2.Imaginary, c3.Imaginary);

                var dr = rr - cr;
                var di = ri - ci;
                var diff = Avx.Sqrt(Fma.MultiplyAdd(dr, dr, di * di));
                var rMag = Avx.Sqrt(Fma.MultiplyAdd(rr, rr, ri * ri));
                var cMag = Avx.Sqrt(Fma.MultiplyAdd(cr, cr, ci * ci));

                var finMask = Avx.And(
                    Avx.And(Avx.CompareLessThanOrEqual(diff, vMaxVal), Avx.CompareLessThanOrEqual(rMag, vMaxVal)),
                    Avx.CompareLessThanOrEqual(cMag, vMaxVal));
                if (Avx.MoveMask(finMask) != 0xF)
                {
                    ok = false;
                    for (int k = i; k < i + 4; ++k)
                    {
                        double dkr = reference[k].Real - candidate[k].Real;
                        double dki = reference[k].Imaginary - candidate[k].Imaginary;
                        double d = Math.Sqrt(dkr * dkr + dki * dki);
                        double rm = Math.Sqrt(reference[k].Real * reference[k].Real + reference[k].Imaginary * reference[k].Imaginary);
                        double cm = Math.Sqrt(candidate[k].Real * candidate[k].Real + candidate[k].Imaginary * candidate[k].Imaginary);
                        double dn = Math.Max(rm, cm);
                        double rl = dn > 0.0 ? d / dn : 0.0;
                        if (d > maxAbs || double.IsNaN(d)) maxAbs = d;
                        if (rl > maxRel || double.IsNaN(rl)) maxRel = rl;
                    }
                    continue;
                }

                var denom = Avx.Max(rMag, cMag);
                var limit = Fma.MultiplyAdd(vRelTol, denom, vAbsTol);
                if (Avx.MoveMask(Avx.CompareGreaterThan(diff, limit)) != 0)
                {
                    ok = false;
                }

                var pos = Avx.CompareGreaterThan(denom, vZero);
                var safeDenom = Avx.BlendVariable(vOne, denom, pos);
                var rel = Avx.BlendVariable(vZero, diff / safeDenom, pos);
                vMaxAbs = Avx.Max(vMaxAbs, diff);
                vMaxRel = Avx.Max(vMaxRel, rel);
            }

            var loA = Sse2.Max(vMaxAbs.GetLower(), vMaxAbs.GetUpper());
            var loR = Sse2.Max(vMaxRel.GetLower(), vMaxRel.GetUpper());
            double ma = Math.Max(loA.ToScalar(), loA.GetElement(1));
            double mr = Math.Max(loR.ToScalar(), loR.GetElement(1));
            if (ma > maxAbs) maxAbs = ma;
            if (mr > maxRel) maxRel = mr;
        }

        for (; i < n; ++i)
        {
            double dr = reference[i].Real - candidate[i].Real;
            double di = reference[i].Imaginary - candidate[i].Imaginary;
            double diff = Math.Sqrt(dr * dr + di * di);
            double refMag = Math.Sqrt(reference[i].Real * reference[i].Real + reference[i].Imaginary * reference[i].Imaginary);
            double candMag = Math.Sqrt(candidate[i].Real * candidate[i].Real + candidate[i].Imaginary * candidate[i].Imaginary);
            double denom = Math.Max(refMag, candMag);
            double rel = denom > 0.0 ? diff / denom : 0.0;
            if (diff > maxAbs || double.IsNaN(diff)) maxAbs = diff;
            if (rel > maxRel || double.IsNaN(rel)) maxRel = rel;
            if (!double.IsFinite(diff) || !double.IsFinite(refMag) || !double.IsFinite(candMag) || diff > absTol + relTol * denom)
            {
                ok = false;
            }
        }
        return (maxAbs, maxRel, ok);
    }

    /// <summary>
    /// SIMD min-max envelope decimation for large waveforms (preserves all sharp peaks/glitches
    /// when downsampling 100k–10M transient points for UI plotting or summary export).
    /// </summary>
    public static (double[] Axis, double[] Values) MinMaxDecimate(
        ReadOnlySpan<double> axis,
        ReadOnlySpan<double> values,
        int maxBuckets)
    {
        if (axis.Length != values.Length)
        {
            throw new ArgumentException($"Axis and value lengths must match ({axis.Length} != {values.Length}).");
        }
        if (maxBuckets < 1 || axis.Length <= maxBuckets * 2)
        {
            return (axis.ToArray(), values.ToArray());
        }

        var outAxis = new double[maxBuckets * 2];
        var outVals = new double[maxBuckets * 2];
        int n = axis.Length;
        for (int b = 0; b < maxBuckets; ++b)
        {
            int start = (int)((long)b * n / maxBuckets);
            int end = (int)((long)(b + 1) * n / maxBuckets);
            if (end <= start) end = Math.Min(start + 1, n);
            var slice = values.Slice(start, end - start);
            var (minV, maxV) = MinMax(slice);
            outAxis[b * 2] = axis[start];
            outVals[b * 2] = minV;
            outAxis[b * 2 + 1] = axis[end - 1];
            outVals[b * 2 + 1] = maxV;
        }
        return (outAxis, outVals);
    }

    [MethodImpl(MethodImplOptions.AggressiveInlining)]
    private static Vector256<double> FastDb256(
        Vector256<double> x,
        Vector256<double> v20Log10E,
        Vector256<double> v20Log10_2)
    {
        // IEEE-754 double decomposition: x = m * 2^e with m in [sqrt(0.5), sqrt(2)]
        // so u = (m - 1)/(m + 1) satisfies |u| <= 0.171573 and ln(m) = 2*u*sum_{k=0..8} u^(2k)/(2k+1)
        // is accurate to < 1 ULP (< 1e-15 relative error) across the full normal double range.
        var bits = x.AsInt64();
        var expBits = Avx2.ShiftRightLogical(bits, 52);

        // Exact branchless int64-to-double exponent conversion in 2 AVX2 instructions (zero lane spills):
        // (1.5 * 2^52 - 1023 + expBits).AsDouble() - 1.5 * 2^52 == (double)(expBits - 1023).
        const double MagicDouble = 6755399441055744.0; // 1.5 * 2^52 (0x4338_0000_0000_0000)
        var magicExpBias = Vector256.Create(0x4338_0000_0000_0000L - 1023L);
        var eDbl = Avx2.Add(expBits, magicExpBias).AsDouble() - Vector256.Create(MagicDouble);

        var mantMask = Vector256.Create(0x000F_FFFF_FFFF_FFFFL);
        var oneBits = Vector256.Create(0x3FF0_0000_0000_0000L);
        var m = (Avx2.And(bits, mantMask) | oneBits).AsDouble();

        // Shift m into [sqrt(0.5), sqrt(2)] by dividing by 2 and incrementing e when m > sqrt(2).
        var vSqrt2 = Vector256.Create(1.4142135623730950488);
        var gtSqrt2 = Avx.CompareGreaterThan(m, vSqrt2);
        m = Avx.BlendVariable(m, m * Vector256.Create(0.5), gtSqrt2);
        eDbl = Avx.BlendVariable(eDbl, eDbl + Vector256.Create(1.0), gtSqrt2);

        var vOne = Vector256.Create(1.0);
        var u = (m - vOne) / (m + vOne);
        var u2 = u * u;

        var poly = Vector256.Create(1.0 / 17.0);
        poly = Fma.MultiplyAdd(poly, u2, Vector256.Create(1.0 / 15.0));
        poly = Fma.MultiplyAdd(poly, u2, Vector256.Create(1.0 / 13.0));
        poly = Fma.MultiplyAdd(poly, u2, Vector256.Create(1.0 / 11.0));
        poly = Fma.MultiplyAdd(poly, u2, Vector256.Create(1.0 / 9.0));
        poly = Fma.MultiplyAdd(poly, u2, Vector256.Create(1.0 / 7.0));
        poly = Fma.MultiplyAdd(poly, u2, Vector256.Create(1.0 / 5.0));
        poly = Fma.MultiplyAdd(poly, u2, Vector256.Create(1.0 / 3.0));
        poly = Fma.MultiplyAdd(poly, u2, vOne);

        var lnM = (u + u) * poly;
        return Fma.MultiplyAdd(eDbl, v20Log10_2, lnM * v20Log10E);
    }
}
