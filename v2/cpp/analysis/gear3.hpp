#pragma once

#include <cmath>

namespace spice::analysis::detail {

// Require three contiguous accepted intervals within one smooth segment.
// Eligibility uses the actual interval after source alignment and retries.
inline bool gear3_ready(unsigned smooth, bool first_order, bool corner, double h, double k) noexcept {
    return smooth >= 3 && !first_order && !corner && h > 0 && h <= 0.5*k;
}

// ARCH-QUAL-091. Time is in seconds. For a trial h following accepted
// intervals k,l,m, differentiate the cubic interpolant through Q(n..n-3)
// at the new endpoint. Difference form annihilates a constant charge.
// Extrapolate x(n) separately through the four accepted solution vectors.
struct Gear3 {
    double alpha, d2, d3;
    double p2, p3, p4, error_scale;

    // The corrector error for t^4 is h*a*b/alpha, while the cubic
    // predictor misses by h*a*b*c. The measured difference contains both.
    static Gear3 weights(double h, double k, double l, double m) noexcept {
        const double a = h + k, b = a + l, c = b + m;
        const double alpha = 1/h + 1/a + 1/b;
        return {alpha, h*b/(a*k*l), -h*a/(b*(k+l)*l),
                -h*b*c/(k*l*(l+m)), h*a*c/((k+l)*l*m),
                -h*a*b/((k+l+m)*(l+m)*m), 1/(1+alpha*c)};
    }

    // Reject degenerate spacing or overflow before assembling the DAE.
    bool valid() const noexcept {
        return std::isfinite(alpha) && alpha > 0 && std::isfinite(d2) && d2 > 0 &&
               std::isfinite(d3) && d3 < 0 && std::isfinite(p2) && p2 < 0 &&
               std::isfinite(p3) && p3 > 0 && std::isfinite(p4) && p4 < 0 &&
               error_scale > 0 && error_scale < 1;
    }

    double previous(double q1, double q2, double q3) const noexcept {
        return d2*(q2-q1) + d3*(q3-q1);
    }
    double current(double q, double q1, double q2, double q3) const noexcept {
        return alpha*(q-q1) + previous(q1,q2,q3);
    }
    double predict(double x1, double x2, double x3, double x4) const noexcept {
        return x1 + p2*(x2-x1) + p3*(x3-x1) + p4*(x4-x1);
    }
};

} // namespace spice::analysis::detail
