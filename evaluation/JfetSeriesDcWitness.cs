using System;

/// <summary>Independent, bounded DC witness for the forward level-1 JFET square law with a drain resistor.</summary>
public static class JfetSeriesDcWitness
{
    /// <summary>Returns positive drain current in amperes, independently bracketing the intrinsic drain voltage.</summary>
    /// <remarks>Grounded source, nonpositive gate bias, negative threshold, B=1, no forward gate conduction or charge.
    /// The resistor law supplies a monotone bracket. This is a finite numerical reference, not a general JFET solver.</remarks>
    public static double Solve(double drainVolts, double gateVolts, double thresholdVolts,
        double betaAmpsPerVoltSquared, double lambdaPerVolt, double drainOhms)
    {
        if (!double.IsFinite(drainVolts) || drainVolts < 0 || !double.IsFinite(gateVolts) || gateVolts > 0
            || !double.IsFinite(thresholdVolts) || thresholdVolts >= 0
            || !double.IsFinite(betaAmpsPerVoltSquared) || betaAmpsPerVoltSquared <= 0
            || !double.IsFinite(lambdaPerVolt) || lambdaPerVolt < 0
            || !double.IsFinite(drainOhms) || drainOhms <= 0)
            throw new ArgumentOutOfRangeException(nameof(drainVolts), "Outside the independent witness profile.");
        double low = 0, high = drainVolts;
        double overdrive = Math.Max(0, gateVolts - thresholdVolts);
        double Channel(double intrinsic) => betaAmpsPerVoltSquared * (1 + lambdaPerVolt * intrinsic)
            * (intrinsic < overdrive ? intrinsic * (2 * overdrive - intrinsic) : overdrive * overdrive);
        // Finite scalar inputs alone do not bound products or the resistor current.
        if (!double.IsFinite(Channel(drainVolts)) || !double.IsFinite(drainVolts / drainOhms))
            throw new ArgumentOutOfRangeException(nameof(drainVolts), "Witness bracket arithmetic overflows.");
        for (int iteration = 0; iteration < 128; iteration++)
        {
            double middle = low + (high - low) / 2;
            if (middle == low || middle == high) break;
            if (Channel(middle) > (drainVolts - middle) / drainOhms) high = middle;
            else low = middle;
        }
        return Channel(low + (high - low) / 2);
    }
}
