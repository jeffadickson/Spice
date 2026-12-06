using System.Globalization;
using Spice.Ir;

namespace Spice.Sdk;

/// <summary>
/// Configuration for closed-loop discrete-time programmable MCU co-simulation coupled
/// step-by-step to the C++26 state-preserving <see cref="NativeLiveSession"/> analog plant.
/// Models a digital PI/PID controller sampling V(out) and driving a buck/boost power stage.
/// </summary>
public sealed record LiveMcuBuckConfig(
    double VinVolts = 12.0,
    double TargetVoutVolts = 5.0,
    double InductanceH = 100e-6,
    double CapacitanceF = 47e-6,
    double LoadResistanceOhms = 10.0,
    double SwitchRdsOnOhms = 0.08,
    double SampleRateHz = 20_000.0,
    double Kp = 0.06,
    double Ki = 160.0,
    double Kd = 2.0e-5,
    double DurationS = 8.0e-3,
    double InitialDuty = 0.42,
    double? LoadStepTimeS = 3.0e-3,
    double? LoadStepResistanceOhms = 5.0);

/// <summary>
/// Output telemetry from a closed-loop programmable MCU + C++26 analog plant co-simulation run.
/// </summary>
public sealed record LiveMcuCosimResult(
    double[] TimeS,
    double[] VoutVolts,
    double[] InductorCurrentA,
    double[] DutyPercent,
    double[] ErrorVolts,
    double FinalVoutVolts,
    double FinalDutyPercent,
    double SteadyStateErrorMv,
    double OvershootPercent,
    double SettlingTimeMs,
    string ControllerSummary);

/// <summary>
/// Closed-loop MCU-in-the-loop co-simulator coupling a discrete-time digital PI/PID control law
/// against the live C++26 state-preserving <see cref="NativeLiveSession"/> MNA analog plant.
/// Every control tick reads the real solved V(out), updates the digital integrator &amp; PWM duty,
/// and hot-swaps the drive voltage into the running C++26 solver preserving C/L energy state.
/// </summary>
public static class LiveMcuCosimEngine
{
    public static LiveMcuCosimResult RunDigitalBuck(NativeCppBackend backend, LiveMcuBuckConfig cfg)
    {
        ArgumentNullException.ThrowIfNull(backend);
        ArgumentNullException.ThrowIfNull(cfg);

        double fs = Math.Clamp(cfg.SampleRateHz, 1_000.0, 500_000.0);
        double ts = 1.0 / fs;
        int totalTicks = Math.Clamp((int)Math.Ceiling(cfg.DurationS / ts), 10, 2000);
        const int subStepsPerTick = 2;
        double subDt = ts / subStepsPerTick;

        static string BuildPlantNetlist(double vSwAvg, double rSw, double lH, double cF, double rLoad) =>
            FormattableString.Invariant($"""
                * Digital Buck Analog Plant (C++26 LiveSession)
                Vsw sw 0 {vSwAvg:G9}
                Rsw sw sw_l {rSw:G6}
                L1 sw_l out {lH:E6} IC=0
                Resr out cap_n 0.08
                C1 cap_n 0 {cF:E6} IC=0
                Rload out 0 {rLoad:G6}
                .end
                """);

        double ffDuty = Math.Clamp(cfg.TargetVoutVolts / Math.Max(0.5, cfg.VinVolts), 0.05, 0.90);
        double duty = Math.Clamp(cfg.InitialDuty, 0.0, 0.95);
        double integrator = ffDuty;
        double prevVout = 0.0;
        double iFilter = 0.0;
        double currentRload = Math.Max(0.1, cfg.LoadResistanceOhms);

        using var live = backend.CreateLiveSession(
            BuildPlantNetlist(cfg.VinVolts * duty, cfg.SwitchRdsOnOhms, cfg.InductanceH, cfg.CapacitanceF, currentRload),
            method: 1, startup: 1);

        var times = new double[totalTicks];
        var vouts = new double[totalTicks];
        var iLs = new double[totalTicks];
        var duties = new double[totalTicks];
        var errs = new double[totalTicks];

        double maxVout = 0.0;
        double settlingTimeS = cfg.DurationS;
        double band = Math.Max(0.02 * Math.Abs(cfg.TargetVoutVolts), 0.05);
        bool inBand = false;

        for (int k = 0; k < totalTicks; ++k)
        {
            var chunk = live.Step(subDt, subStepsPerTick, $"mcu_tick_{k}");
            double tNow = chunk.RealData!.AxisValues[^1];
            double vNow = chunk.RealData.SignalValues["V(out)"][^1];
            double iNow = chunk.RealData.SignalValues.TryGetValue("I(L1)", out var il) ? il[^1] : 0.0;

            times[k] = tNow;
            vouts[k] = vNow;
            iLs[k] = iNow;
            duties[k] = duty * 100.0;
            double err = cfg.TargetVoutVolts - vNow;
            errs[k] = err;

            if (vNow > maxVout) maxVout = vNow;
            if (Math.Abs(err) <= band)
            {
                if (!inBand) { settlingTimeS = tNow; inBand = true; }
            }
            else if (!(cfg.LoadStepTimeS.HasValue && tNow >= cfg.LoadStepTimeS.Value))
            {
                inBand = false;
            }

            // Discrete-time MCU PID + inner high-pass inductor-current damping (damps LC double pole with zero DC offset)
            double dVdt = k == 0 ? 0.0 : (vNow - prevVout) / ts;
            prevVout = vNow;
            iFilter += 0.35 * (iNow - iFilter);
            double iRippleDamp = 0.05 * (iNow - iFilter);
            double candidateInt = Math.Clamp(integrator + cfg.Ki * err * ts, 0.02, 0.95);
            double rawDuty = cfg.Kp * err + candidateInt - cfg.Kd * dVdt - iRippleDamp;
            double clampedDuty = Math.Clamp(rawDuty, 0.02, 0.95);
            if (Math.Abs(rawDuty - clampedDuty) < 1e-9 || (err * (clampedDuty - rawDuty) > 0))
            {
                integrator = candidateInt;
            }
            duty = clampedDuty;

            // Optional dynamic load step disturbance
            if (cfg.LoadStepTimeS.HasValue && cfg.LoadStepResistanceOhms.HasValue && tNow >= cfg.LoadStepTimeS.Value)
            {
                currentRload = Math.Max(0.1, cfg.LoadStepResistanceOhms.Value);
            }

            // State-preserving hot-swap of PWM switch drive + load into C++26 LiveSession
            live.UpdateNetlist(BuildPlantNetlist(
                cfg.VinVolts * duty, cfg.SwitchRdsOnOhms, cfg.InductanceH, cfg.CapacitanceF, currentRload));
        }

        double finalV = vouts[^1];
        double finalD = duties[^1];
        double ssErrMv = (finalV - cfg.TargetVoutVolts) * 1e3;
        double overshootPct = cfg.TargetVoutVolts > 1e-6
            ? Math.Max(0.0, (maxVout - cfg.TargetVoutVolts) / cfg.TargetVoutVolts * 100.0)
            : 0.0;

        string summary = FormattableString.Invariant(
            $"MCU PI Loop ({fs / 1e3:F0} kHz, Kp={cfg.Kp:G3}, Ki={cfg.Ki:G3}): {cfg.VinVolts:F1}V -> {finalV:F3}V (target {cfg.TargetVoutVolts:F2}V, err={ssErrMv:+0.0;-0.0}mV, duty={finalD:F1}%)");

        return new LiveMcuCosimResult(
            times, vouts, iLs, duties, errs,
            finalV, finalD, ssErrMv, overshootPct, settlingTimeS * 1e3, summary);
    }
}
