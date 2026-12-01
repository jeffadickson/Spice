using System.Net.Http.Json;
using System.Text.Json;
using Spice.App;
using Spice.Cameo;
using Spice.Ir;
using Spice.Sdk;
using Xunit;

namespace Spice.Tests;

/// <summary>
/// Comprehensive test suite for .NET 11 hardware-accelerated SIMD waveform kernels
/// (<see cref="SimdWaveformOps"/>) and their integration across <see cref="DifferentialComparer"/>,
/// <see cref="CameoSimulationHost"/>, <see cref="WorkbenchServer"/>, and <see cref="Program"/>.
/// </summary>
public sealed class SimdWaveformOpsTests
{
    private static readonly int[] AlignmentSizes = [0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 63, 64, 65, 1025];

    private sealed class CustomReadOnlyList<T>(T[] backing) : IReadOnlyList<T>
    {
        public T this[int index] => backing[index];
        public int Count => backing.Length;
        public IEnumerator<T> GetEnumerator() => ((IEnumerable<T>)backing).GetEnumerator();
        System.Collections.IEnumerator System.Collections.IEnumerable.GetEnumerator() => backing.GetEnumerator();
    }

    [Fact]
    public void RuntimeCapabilities_AreSelfConsistent()
    {
        Assert.False(string.IsNullOrWhiteSpace(SimdWaveformOps.RuntimeIsaName));
        Assert.True(SimdWaveformOps.DoubleLaneCount >= 1);
        if (SimdWaveformOps.IsHardwareAccelerated)
        {
            Assert.True(SimdWaveformOps.DoubleLaneCount >= 2);
            Assert.NotEqual("scalar", SimdWaveformOps.RuntimeIsaName);
        }
    }

    [Fact]
    public void AsReadOnlySpan_SupportsArrayListAndCustomReadOnlyList()
    {
        double[] arr = [1.0, -2.5, 3.25, 4.75, 5.5];
        var list = new List<double>(arr);
        var custom = new CustomReadOnlyList<double>(arr);

        Assert.True(SimdWaveformOps.AsReadOnlySpan(arr).SequenceEqual(arr));
        Assert.True(SimdWaveformOps.AsReadOnlySpan(list).SequenceEqual(arr));
        Assert.True(SimdWaveformOps.AsReadOnlySpan(custom).SequenceEqual(arr));

        ComplexSample[] cArr = [new(1.0, 2.0), new(-3.0, 4.0)];
        var cList = new List<ComplexSample>(cArr);
        var cCustom = new CustomReadOnlyList<ComplexSample>(cArr);

        Assert.Equal(2, SimdWaveformOps.AsReadOnlySpan(cArr).Length);
        Assert.Equal(2, SimdWaveformOps.AsReadOnlySpan(cList).Length);
        Assert.Equal(2, SimdWaveformOps.AsReadOnlySpan(cCustom).Length);
    }

    [Fact]
    public void AllAlignmentTailSizes_MatchScalarReferencesExactly()
    {
        var rng = new Random(20261201);
        foreach (int n in AlignmentSizes)
        {
            var axis = new double[n];
            var a = new double[n];
            var b = new double[n];
            var re = new double[n];
            var im = new double[n];
            var cRef = new ComplexSample[n];
            var cCand = new ComplexSample[n];
            var mags = new double[n];

            for (int i = 0; i < n; ++i)
            {
                axis[i] = i * 1e-6 + 0.1e-6 * rng.NextDouble();
                a[i] = (rng.NextDouble() - 0.5) * 20.0;
                b[i] = a[i] + (rng.NextDouble() - 0.5) * 1e-4;
                re[i] = (rng.NextDouble() - 0.5) * 10.0;
                im[i] = (rng.NextDouble() - 0.5) * 10.0;
                cRef[i] = new ComplexSample(re[i], im[i]);
                cCand[i] = new ComplexSample(re[i] + (rng.NextDouble() - 0.5) * 1e-4, im[i] + (rng.NextDouble() - 0.5) * 1e-4);
                mags[i] = Math.Pow(10.0, -12.0 + 18.0 * rng.NextDouble());
            }

            if (n == 0)
            {
                var (mn, mx) = SimdWaveformOps.MinMax(a);
                Assert.True(double.IsNaN(mn));
                Assert.True(double.IsNaN(mx));
                Assert.True(double.IsNaN(SimdWaveformOps.PeakToPeak(a)));
                Assert.True(double.IsNaN(SimdWaveformOps.Mean(a)));
                Assert.True(double.IsNaN(SimdWaveformOps.Rms(a)));
                Assert.Equal(0.0, SimdWaveformOps.MaxAbs(a));
                Assert.Equal(0.0, SimdWaveformOps.Sum(a));
                Assert.Equal(0.0, SimdWaveformOps.Dot(a, b));
                Assert.Equal(0.0, SimdWaveformOps.TrapezoidalIntegral(axis, a));
                var cmpEmpty = SimdWaveformOps.CompareRealSeries(a, b, 1e-6, 1e-4);
                Assert.True(cmpEmpty.Passed);
                Assert.Equal(0.0, cmpEmpty.MaxAbsError);
                continue;
            }

            // MinMax / Min / Max / PeakToPeak / MaxAbs
            double sMin = a.Min();
            double sMax = a.Max();
            double sMaxAbs = a.Max(Math.Abs);
            var (vMin, vMax) = SimdWaveformOps.MinMax(a);
            Assert.Equal(sMin, vMin);
            Assert.Equal(sMax, vMax);
            Assert.Equal(sMin, SimdWaveformOps.Min(a));
            Assert.Equal(sMax, SimdWaveformOps.Max(a));
            Assert.Equal(sMax - sMin, SimdWaveformOps.PeakToPeak(a), 12);
            Assert.Equal(sMaxAbs, SimdWaveformOps.MaxAbs(a));

            // Sum / Mean / Dot / Rms / MeanAndStdDev
            double sSum = 0.0, sDot = 0.0;
            for (int i = 0; i < n; ++i)
            {
                sSum += a[i];
                sDot += a[i] * b[i];
            }
            double sMean = sSum / n;
            double sVar = 0.0;
            double sSq = 0.0;
            for (int i = 0; i < n; ++i)
            {
                double d = a[i] - sMean;
                sVar += d * d;
                sSq += a[i] * a[i];
            }
            double sStd = Math.Sqrt(sVar / n);
            double sRms = Math.Sqrt(sSq / n);

            Assert.True(Math.Abs(SimdWaveformOps.Sum(a) - sSum) <= 1e-11 * (1.0 + Math.Abs(sSum)));
            Assert.True(Math.Abs(SimdWaveformOps.Mean(a) - sMean) <= 1e-12 * (1.0 + Math.Abs(sMean)));
            Assert.True(Math.Abs(SimdWaveformOps.Dot(a, b) - sDot) <= 1e-10 * (1.0 + Math.Abs(sDot)));
            Assert.True(Math.Abs(SimdWaveformOps.Rms(a) - sRms) <= 1e-12 * (1.0 + sRms));
            var (vMean, vStd) = SimdWaveformOps.MeanAndStdDev(a);
            Assert.True(Math.Abs(vMean - sMean) <= 1e-12 * (1.0 + Math.Abs(sMean)));
            Assert.True(Math.Abs(vStd - sStd) <= 1e-12 * (1.0 + sStd));

            // TrapezoidalIntegral
            double sInt = 0.0;
            for (int i = 0; i < n - 1; ++i) sInt += 0.5 * (axis[i + 1] - axis[i]) * (a[i + 1] + a[i]);
            double vInt = SimdWaveformOps.TrapezoidalIntegral(axis, a);
            Assert.True(Math.Abs(vInt - sInt) <= 1e-12 * (1.0 + Math.Abs(sInt)));

            // Axpy
            var yCopy = (double[])a.Clone();
            SimdWaveformOps.Axpy(yCopy, -2.75, b);
            for (int i = 0; i < n; ++i)
            {
                double expected = a[i] + (-2.75) * b[i];
                Assert.True(Math.Abs(yCopy[i] - expected) <= 1e-12 * (1.0 + Math.Abs(expected)));
            }

            // ScaleOffset
            var affine = new double[n];
            SimdWaveformOps.ScaleOffset(a, affine, 3.5, -1.25);
            for (int i = 0; i < n; ++i)
            {
                double expected = 3.5 * a[i] - 1.25;
                Assert.True(Math.Abs(affine[i] - expected) <= 1e-12 * (1.0 + Math.Abs(expected)));
            }

            // ComplexMagnitude (SOA + ComplexSample) & ComplexPhaseDeg & MagnitudeToDb
            var soaMag = new double[n];
            SimdWaveformOps.ComplexMagnitude(re, im, soaMag);
            var aoaMag = SimdWaveformOps.ComplexMagnitude(cRef);
            var dbBuf = new double[n];
            SimdWaveformOps.MagnitudeToDb(mags, dbBuf, 1e-30);
            var cDb = SimdWaveformOps.ComplexMagnitudeDb(cRef, 1e-30);
            var phase = SimdWaveformOps.ComplexPhaseDeg(cRef);
            for (int i = 0; i < n; ++i)
            {
                double expMag = Math.Sqrt(re[i] * re[i] + im[i] * im[i]);
                Assert.True(Math.Abs(soaMag[i] - expMag) <= 1e-13 * (1.0 + expMag));
                Assert.True(Math.Abs(aoaMag[i] - expMag) <= 1e-13 * (1.0 + expMag));

                double expDb = 20.0 * Math.Log10(Math.Max(mags[i], 1e-30));
                Assert.True(Math.Abs(dbBuf[i] - expDb) <= 1e-12, $"FastDb256 delta {Math.Abs(dbBuf[i] - expDb)} at mag={mags[i]}");

                double expCDb = 20.0 * Math.Log10(Math.Max(expMag, 1e-30));
                Assert.True(Math.Abs(cDb[i] - expCDb) <= 1e-12);

                double expPh = Math.Atan2(im[i], re[i]) * (180.0 / Math.PI);
                Assert.Equal(expPh, phase[i], 12);
            }

            // CompareRealSeries
            var realCmp = SimdWaveformOps.CompareRealSeries(a, b, 1e-3, 1e-3);
            Assert.True(realCmp.Passed);
            var realStrict = SimdWaveformOps.CompareRealSeries(a, b, 1e-12, 0.0);
            Assert.Equal(a.Zip(b, (x, y) => Math.Abs(x - y)).All(d => d <= 1e-12), realStrict.Passed);

            // CompareComplexSeries
            var complexCmp = SimdWaveformOps.CompareComplexSeries(cRef, cCand, 1e-3, 1e-3);
            Assert.True(complexCmp.Passed);
        }
    }

    [Fact]
    public void MagnitudeToDb_FastDb256_IsAccurateAcross42DecadesAndHandlesSpecials()
    {
        const int count = 2048;
        var mags = new double[count];
        var dbs = new double[count];
        for (int i = 0; i < count; ++i)
        {
            double exp = -30.0 + 42.0 * i / (count - 1);
            mags[i] = Math.Pow(10.0, exp);
        }
        SimdWaveformOps.MagnitudeToDb(mags, dbs, 1e-30);
        double maxErr = 0.0;
        for (int i = 0; i < count; ++i)
        {
            double expected = 20.0 * Math.Log10(Math.Max(mags[i], 1e-30));
            maxErr = Math.Max(maxErr, Math.Abs(dbs[i] - expected));
        }
        Assert.True(maxErr < 1e-12, $"FastDb256 max error across 42 decades was {maxErr:E3} dB");

        // Special values: negative, 0, NaN, +Infinity, below floor
        double[] specials = [-5.0, 0.0, 1e-40, 1.0, double.NaN, double.PositiveInfinity, 10.0, 1e-15, double.NegativeInfinity];
        var outSpecials = new double[specials.Length];
        SimdWaveformOps.MagnitudeToDb(specials, outSpecials, 1e-30);

        Assert.Equal(-600.0, outSpecials[0], 10);
        Assert.Equal(-600.0, outSpecials[1], 10);
        Assert.Equal(-600.0, outSpecials[2], 10);
        Assert.Equal(0.0, outSpecials[3], 12);
        Assert.True(double.IsNaN(outSpecials[4]));
        Assert.True(double.IsPositiveInfinity(outSpecials[5]));
        Assert.Equal(20.0, outSpecials[6], 12);
        Assert.Equal(-300.0, outSpecials[7], 11);
        Assert.Equal(-600.0, outSpecials[8], 10);
    }

    [Theory]
    [InlineData(0)]
    [InlineData(3)]
    [InlineData(5)]
    [InlineData(16)]
    [InlineData(18)]
    public void NonFiniteValues_FailClosedInMinMaxMaxAbsAndDifferentialCompare(int badIndex)
    {
        const int n = 19; // covers vector blocks + scalar tail
        var r = Enumerable.Range(0, n).Select(i => 1.0 + 0.1 * i).ToArray();
        var c = (double[])r.Clone();
        c[badIndex] = double.NaN;

        var (mn, mx) = SimdWaveformOps.MinMax(c);
        Assert.True(double.IsNaN(mn));
        Assert.True(double.IsNaN(mx));
        Assert.True(double.IsNaN(SimdWaveformOps.MaxAbs(c)));

        var realNan = SimdWaveformOps.CompareRealSeries(r, c, 1e3, 1e3);
        Assert.False(realNan.Passed);

        c[badIndex] = double.PositiveInfinity;
        var realInf = SimdWaveformOps.CompareRealSeries(r, c, 1e3, 1e3);
        Assert.False(realInf.Passed);

        var cRef = Enumerable.Range(0, n).Select(i => new ComplexSample(1.0 + i, -0.5 * i)).ToArray();
        var cCand = (ComplexSample[])cRef.Clone();
        cCand[badIndex] = new ComplexSample(double.NaN, 0.0);
        Assert.False(SimdWaveformOps.CompareComplexSeries(cRef, cCand, 1e3, 1e3).Passed);

        cCand[badIndex] = new ComplexSample(1.0, double.NegativeInfinity);
        Assert.False(SimdWaveformOps.CompareComplexSeries(cRef, cCand, 1e3, 1e3).Passed);
    }

    [Fact]
    public void MinMaxDecimate_PreservesSharpGlitchesAndBounds()
    {
        const int n = 10_000;
        var axis = Enumerable.Range(0, n).Select(i => i * 1e-9).ToArray();
        var vals = Enumerable.Range(0, n).Select(i => Math.Sin(i * 0.01)).ToArray();
        vals[3456] = 42.5;   // sharp positive glitch
        vals[7890] = -39.25; // sharp negative droop

        var (decAxis, decVals) = SimdWaveformOps.MinMaxDecimate(axis, vals, maxBuckets: 256);
        Assert.Equal(512, decAxis.Length);
        Assert.Equal(512, decVals.Length);
        var (dMin, dMax) = SimdWaveformOps.MinMax(decVals);
        Assert.Equal(-39.25, dMin);
        Assert.Equal(42.5, dMax);
    }

    [Fact]
    public void RandomizedPropertyTrials_30Seeds_MatchScalarAcrossAllKernels()
    {
        var rng = new Random(20261201);
        for (int trial = 0; trial < 30; ++trial)
        {
            int n = rng.Next(1, 4096);
            var axis = new double[n];
            var x = new double[n];
            var y = new double[n];
            double t = 0.0;
            for (int i = 0; i < n; ++i)
            {
                t += 1e-9 + rng.NextDouble() * 1e-8;
                axis[i] = t;
                x[i] = (rng.NextDouble() - 0.5) * 100.0;
                y[i] = x[i] + (rng.NextDouble() - 0.5) * 1e-2;
            }

            var (mn, mx) = SimdWaveformOps.MinMax(x);
            Assert.Equal(x.Min(), mn);
            Assert.Equal(x.Max(), mx);

            double scalarDot = 0.0;
            for (int i = 0; i < n; ++i) scalarDot += x[i] * y[i];
            Assert.True(Math.Abs(SimdWaveformOps.Dot(x, y) - scalarDot) <= 1e-9 * (1.0 + Math.Abs(scalarDot)));

            double scalarTrap = 0.0;
            for (int i = 0; i < n - 1; ++i) scalarTrap += 0.5 * (axis[i + 1] - axis[i]) * (x[i + 1] + x[i]);
            Assert.True(Math.Abs(SimdWaveformOps.TrapezoidalIntegral(axis, x) - scalarTrap) <= 1e-11 * (1.0 + Math.Abs(scalarTrap)));

            var cmp = SimdWaveformOps.CompareRealSeries(x, y, 1e-2, 0.0);
            double maxDiff = 0.0;
            for (int i = 0; i < n; ++i) maxDiff = Math.Max(maxDiff, Math.Abs(x[i] - y[i]));
            Assert.Equal(maxDiff, cmp.MaxAbsError, 12);
            Assert.Equal(maxDiff <= 1e-2, cmp.Passed);
        }
    }

    [Fact]
    public void CameoSimulationHost_ExposesVectorizedMeasurementFunctionsEndToEnd()
    {
        const string script = """
            net.design("simd_cameo_meas")
            net.vsrc("V1", "in", "GND", 5.0, 1.0)
            net.part("R1", "spice.resistor", "ohms=1k")
            net.part("C1", "spice.capacitor", "farads=1u")
            net.chain("in -> R1 -> out -> C1 -> GND")

            let ok_tran = sim.tran(units.qty(0.1, "ms"), units.qty(5.0, "ms"), true)
            sim.assert_true("tran_succeeded", ok_tran)

            let v_min = sim.min("v(out)")
            let v_max = sim.max("v(out)")
            let v_pp  = sim.pp("v(out)")
            let v_avg = sim.avg("v(out)")
            let v_rms = sim.rms("v(out)")
            let v_std = sim.stddev("v(out)")
            let v_int = sim.integ("v(out)")

            sim.assert_near("pp_matches_max_minus_min", v_pp, v_max - v_min, 1e-9, 1e-9)
            sim.assert_true("avg_in_range", v_avg > 3.0 && v_avg < 4.5)
            sim.assert_true("rms_ge_avg", v_rms >= v_avg)
            sim.assert_true("stddev_positive", v_std > 0.5 && v_std < 2.0)
            sim.assert_true("integ_positive", v_int > 0.015 && v_int < 0.025)

            let ok_ac = sim.ac(units.qty(10.0, "Hz"), units.qty(100.0, "kHz"), 10)
            sim.assert_true("ac_succeeded", ok_ac)
            let mags = sim.mag("v(out)")
            let dbs = sim.db("v(out)")
            let phs = sim.phase_deg("v(out)")
            sim.assert_true("ac_series_populated", #mags > 20 && #dbs == #mags && #phs == #mags)
            """;

        using var backend = new NativeCppBackend(enableAudits: true);
        var res = CameoSimulationHost.RunScript(script, backend);
        Assert.True(res.Succeeded, string.Join("; ", res.Diagnostics.Select(d => d.Message)));
        Assert.All(res.Assertions, a => Assert.True(a.Passed, $"{a.Label}: {a.Detail}"));
    }

    [Fact]
    public async Task WorkbenchApiInfo_AndCliBenchSimd_ReportDotNetSimdCapabilities()
    {
        await using var server = new WorkbenchServer(port: 0);
        server.Start();
        using var http = new HttpClient { BaseAddress = new Uri(server.BaseUrl) };
        using var infoDoc = await http.GetFromJsonAsync<JsonDocument>("/api/info");
        Assert.NotNull(infoDoc);
        var root = infoDoc!.RootElement;
        Assert.Equal(SimdWaveformOps.RuntimeIsaName, root.GetProperty("dotnet_simd_isa").GetString());
        Assert.Equal(SimdWaveformOps.DoubleLaneCount, root.GetProperty("dotnet_simd_double_lanes").GetInt32());

        // Smoke-test spice-app bench-simd --json exit code
        var exit = await Program.Main(["bench-simd", "--samples", "1024", "--iters", "5", "--json"]);
        Assert.Equal(0, exit);
    }
}
