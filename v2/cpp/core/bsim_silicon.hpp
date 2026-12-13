#pragma once

#include <cmath>

namespace spice::core::bsim {

// Calibration conventions for the reduced silicon BSIM3/4 profiles only.
// Use the same constants during elaboration and transport. See b3temp.c
// and b4temp.c in ngspice. These are not general-purpose SI constants.
inline constexpr double thermal_v_per_k = 8.617087e-5;
inline constexpr double charge_c = 1.60219e-19;
inline constexpr double silicon_f_per_m = 1.03594e-10;
inline constexpr double nominal_k = 300.15;
inline constexpr double nominal_vt = nominal_k * thermal_v_per_k;

constexpr double oxide_f_per_m(int level) noexcept {
    return level == 49 ? 3.453133e-11 : 3.9 * 8.85418e-12;
}

// The rounded exponent in the nominal silicon fit leaves a small residual
// even at the reference temperature. Retain it for both phi and Vbi.
inline double intrinsic_cm3() noexcept {
    constexpr double bandgap_ev = 1.16 - 7.02e-4 * nominal_k * nominal_k / (nominal_k + 1108.0);
    return 1.45e10 * std::exp(21.5565981 - bandgap_ev / (2.0 * nominal_vt));
}

} // namespace spice::core::bsim
