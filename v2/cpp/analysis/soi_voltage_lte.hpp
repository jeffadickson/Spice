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

} // namespace spice::analysis::detail
