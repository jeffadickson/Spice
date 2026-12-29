#pragma once

#include "analysis/analyses.hpp"
#include <algorithm>
#include <cmath>

namespace spice::analysis {

// A display-only Hermite segment. The slopes are normalized by the
// interval secant, so evaluation never scales large derivatives by time.
struct OutputSegment {
    double left, right, start, end;

    // u is the fraction of this accepted interval, never an absolute time.
    [[nodiscard]] double at(double u) const noexcept {
        const double t = std::clamp(u, 0.0, 1.0);
        const double weight = t * t * (3 - 2 * t) +
            t * (1 - t) * ((1 - t) * start - t * end);
        return std::lerp(left, right, std::clamp(weight, 0.0, 1.0));
    }
};

// Fritsch-Butland weighted harmonic tangent relative to the central
// secant. Set zero slope at an extremum. At a boundary use the local
// secant instead of extrapolating from another smooth interval.
[[nodiscard]] inline double output_tangent(double h, double adjacent_h,
                                           double slope, double adjacent) noexcept {
    if (adjacent == 0 || std::signbit(slope) != std::signbit(adjacent)) return 0;
    if (!std::isfinite(adjacent)) return 1;
    const double share = h / (h + adjacent_h);
    return 3 / ((2 - share) + (1 + share) * (slope / adjacent));
}

// Caller supplies a validated, strictly increasing accepted trace and a
// valid interval and column. Do not borrow a slope across a source corner.
[[nodiscard]] inline OutputSegment output_segment(const TransientResult& trace,
        std::size_t i, std::size_t col, bool left_corner, bool right_corner) {
    const auto& rows = trace.samples;
    const double a = rows[i].values[col], b = rows[i + 1].values[col];
    const double h = rows[i + 1].time_s - rows[i].time_s;
    const double slope = (b - a) / h;
    OutputSegment segment{a, b, 1, 1};
    if (slope == 0 || !std::isfinite(slope)) return segment;
    if (i && !left_corner) {
        const double d = rows[i].time_s - rows[i - 1].time_s;
        segment.start = output_tangent(h, d, slope, (a - rows[i - 1].values[col]) / d);
    }
    if (i + 2 < rows.size() && !right_corner) {
        const double d = rows[i + 2].time_s - rows[i + 1].time_s;
        segment.end = output_tangent(h, d, slope, (rows[i + 2].values[col] - b) / d);
    }
    return segment;
}

} // namespace spice::analysis
