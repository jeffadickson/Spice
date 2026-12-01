using Spice.Ir;

namespace Spice.Sdk;

public sealed record DifferentialMetric(
    string SignalId,
    double MaxAbsError,
    double MaxRelError,
    bool Passed);

public sealed record DifferentialReport(
    bool Passed,
    IReadOnlyList<DifferentialMetric> Metrics,
    string? FailureReason = null);

/// <summary>
/// Compares two ISimulationBackend ResultManifestIr outputs (e.g., XyceBackend
/// vs. NativeCppBackend) during Strangler Fig parity qualification (ARCH-COMPAT-002).
/// </summary>
public static class DifferentialComparer
{
    public static DifferentialReport Compare(
        ResultManifestIr reference,
        ResultManifestIr candidate,
        double absTol = 1.0e-6,
        double relTol = 1.0e-4)
    {
        if (reference.Status != RunTerminalStatus.Succeeded || !reference.Complete)
        {
            return new DifferentialReport(false, [], $"Reference backend failed: {reference.ErrorMessage}");
        }
        if (candidate.Status != RunTerminalStatus.Succeeded || !candidate.Complete)
        {
            return new DifferentialReport(false, [], $"Candidate backend failed: {candidate.ErrorMessage}");
        }

        var metrics = new List<DifferentialMetric>();

        if (reference.RealData is not null && candidate.RealData is not null)
        {
            foreach (var (sig, refVals) in reference.RealData.SignalValues)
            {
                if (!candidate.RealData.SignalValues.TryGetValue(sig, out var candVals))
                {
                    return new DifferentialReport(false, metrics, $"Candidate missing signal '{sig}'.");
                }
                if (refVals.Count != candVals.Count)
                {
                    return new DifferentialReport(false, metrics, $"Sample count mismatch on '{sig}': {refVals.Count} vs {candVals.Count}.");
                }

                var (maxAbs, maxRel, ok) = SimdWaveformOps.CompareRealSeries(
                    SimdWaveformOps.AsReadOnlySpan(refVals),
                    SimdWaveformOps.AsReadOnlySpan(candVals),
                    absTol,
                    relTol);
                metrics.Add(new DifferentialMetric(sig, maxAbs, maxRel, ok));
            }
            return new DifferentialReport(metrics.All(m => m.Passed), metrics);
        }

        if (reference.ComplexData is not null && candidate.ComplexData is not null)
        {
            foreach (var (sig, refVals) in reference.ComplexData.SignalValues)
            {
                if (!candidate.ComplexData.SignalValues.TryGetValue(sig, out var candVals))
                {
                    return new DifferentialReport(false, metrics, $"Candidate missing complex signal '{sig}'.");
                }
                if (refVals.Count != candVals.Count)
                {
                    return new DifferentialReport(false, metrics, $"Complex sample count mismatch on '{sig}'.");
                }

                var (maxAbs, maxRel, ok) = SimdWaveformOps.CompareComplexSeries(
                    SimdWaveformOps.AsReadOnlySpan(refVals),
                    SimdWaveformOps.AsReadOnlySpan(candVals),
                    absTol,
                    relTol);
                metrics.Add(new DifferentialMetric(sig, maxAbs, maxRel, ok));
            }
            return new DifferentialReport(metrics.All(m => m.Passed), metrics);
        }

        return new DifferentialReport(false, [], "Backends returned incompatible or empty series payloads.");
    }
}
