#pragma once

#include <algorithm>
#include <cmath>

namespace spice::analysis::detail {

// ARCH-QUAL-079. For three successive trap intervals b, a, h, the
// secant over each interval is the mean of its endpoint derivatives.
// For v'(t) = A*t^2 + B*t + C, the quadratic extrapolation residual
// is A*h*(h+a)*(h+b)/2. The local quadrature error is A*h^3/6.
// This conversion requires accepted trapezoidal history, not BE seeds.
inline double trap_voltage_scale(double h, double h_plus_a, double b) noexcept {
    return h * h / (3.0 * h_plus_a * (h + b));
}

// Only cancel an alternating component supported by both estimates.
// Scale the earlier signed defect to the trial interval (cubic LTE).
// Bound the discount at half the current magnitude even at a reversal.
inline double reversal_magnitude(double current, double previous, double ratio) noexcept {
    const double raw = std::abs(current);
    if (std::signbit(previous) == std::signbit(current)) return raw;
    const double prior = std::abs(previous * ratio * ratio * ratio);
    return std::max(0.5 * raw, raw - 0.5 * prior);
}

// ARCH-QUAL-090. Estimate the next magnitude from two signed trap
// defects in volts, expressed at the same interval using cubic scaling.
// A reversal supplies no trend. Only a forecast above the measured norm
// can limit future growth. It never participates in accepting this trial.
inline double forecast_magnitude(double current, double previous, double ratio) noexcept {
    const double prior = previous * ratio * ratio * ratio;
    if (std::signbit(prior) != std::signbit(current)) return 0.0;
    return std::max(0.0, 2.0 * std::abs(current) - std::abs(prior));
}

// The independent charge and voltage limits have already been applied.
// Avoid cutting a successful interval on the strength of a forecast alone.
inline double forecast_growth(double h, double proposal, double safety,
                              double norm, double predicted) noexcept {
    if (!(predicted > norm && proposal > h)) return proposal;
    return std::min(proposal, std::max(h, safety * h * std::pow(predicted, -1.0 / 3.0)));
}

// ARCH-QUAL-085. Smooth consecutive voltage-based limits in seconds,
// not ratios relative to different intervals. A missing estimate breaks
// the history. This may suppress growth but never tightens a cut or
// overrides a smaller charge, breakpoint or maximum-step limit.
inline double filtered_growth(double h, double proposed, double previous, double current) noexcept {
    if (proposed <= h || !(previous > 0.0 && previous < current)) return proposed;
    return std::clamp(std::sqrt(previous) * std::sqrt(current), h, proposed);
}

// ARCH-QUAL-088. Never promote across a source discontinuity. A first
// order step needs 5% charge headroom before resuming trapezoidal history.
inline bool promote_trap(bool corner, bool first_order, double limit, double h) noexcept {
    return !corner && (!first_order || (std::isfinite(limit) && limit > 1.05 * h));
}

// Share a short event tail without increasing either proposed interval.
inline bool split_event(double remaining, double h, double floor) noexcept {
    return remaining > h && remaining - h < 0.5 * h && remaining >= 2.0 * floor;
}

} // namespace spice::analysis::detail
