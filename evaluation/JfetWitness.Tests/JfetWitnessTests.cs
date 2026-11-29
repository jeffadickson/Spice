using System;
using Xunit;

/// <summary>Independent refined-ngspice samples and malformed-domain checks for the evaluation witness.</summary>
public sealed class JfetWitnessTests
{
    /// <summary>Generated finite profiles must balance the resistor and channel laws without negative intrinsic drain voltage.</summary>
    [FsCheck.Xunit.Property(MaxTest = 64, Replay = "2381,20261129")]
    public bool Root_balances_independent_branch_laws(byte voltage, byte bias, byte strength, byte resistance)
    {
        double drain = (voltage + 1) / 32.0, gate = -bias / 128.0;
        double beta = (strength + 1) / 100000.0, ohms = 1 + 2 * resistance;
        double current = JfetSeriesDcWitness.Solve(drain, gate, -3.5, beta, .002, ohms);
        double intrinsic = drain - current * ohms, overdrive = gate + 3.5;
        double branchCurrent = beta * (1 + .002 * intrinsic)
            * (intrinsic < overdrive ? 2 * overdrive * intrinsic - intrinsic * intrinsic : overdrive * overdrive);
        return current >= 0 && intrinsic >= -1e-12 && intrinsic <= drain
            && Math.Abs(current - branchCurrent) <= 1e-12 + 1e-10 * current;
    }

    /// <summary>Reference values come from the explicitly refined native sweep, not this root implementation.</summary>
    [Theory]
    [InlineData(1, -1, 0.001295654855318369)]
    [InlineData(2, 0, 0.003165561446236437)]
    [InlineData(3, 0, 0.00428565004065688)]
    [InlineData(4, 0, 0.004953418544501922)]
    public void Agrees_with_refined_native_coordinates(double drain, double gate, double expected)
        => Assert.InRange(Math.Abs(JfetSeriesDcWitness.Solve(drain, gate, -3.5, 4.1e-4, .002, 200) - expected), 0, 1e-11);

    /// <summary>Zero bias and cutoff must retain exact zero current independently of a numerical reference.</summary>
    [Fact]
    public void Zero_bias_and_cutoff_remain_zero()
    {
        Assert.Equal(0, JfetSeriesDcWitness.Solve(0, -1, -3.5, 4.1e-4, .002, 200));
        Assert.Equal(0, JfetSeriesDcWitness.Solve(10, -4, -3.5, 4.1e-4, .002, 200));
    }

    /// <summary>Reject unsupported physics and nonfinite/overflowing arithmetic instead of manufacturing a current.</summary>
    [Theory]
    [InlineData(-1, -1, -3.5, 4.1e-4, .002, 200)]
    [InlineData(double.NaN, -1, -3.5, 4.1e-4, .002, 200)]
    [InlineData(1, 1, -3.5, 4.1e-4, .002, 200)]
    [InlineData(1, double.NaN, -3.5, 4.1e-4, .002, 200)]
    [InlineData(1, -1, 0, 4.1e-4, .002, 200)]
    [InlineData(1, -1, double.NaN, 4.1e-4, .002, 200)]
    [InlineData(1, -1, -3.5, 0, .002, 200)]
    [InlineData(1, -1, -3.5, double.NaN, .002, 200)]
    [InlineData(1, -1, -3.5, 4.1e-4, -1, 200)]
    [InlineData(1, -1, -3.5, 4.1e-4, double.NaN, 200)]
    [InlineData(1, -1, -3.5, 4.1e-4, .002, 0)]
    [InlineData(1, -1, -3.5, 4.1e-4, .002, double.NaN)]
    [InlineData(double.MaxValue, 0, -3.5, 4.1e-4, 2, 200)]
    public void Refuses_invalid_domain(double drain, double gate, double threshold, double beta, double lambda, double ohms)
        => Assert.Throws<ArgumentOutOfRangeException>(() => JfetSeriesDcWitness.Solve(drain, gate, threshold, beta, lambda, ohms));
}
