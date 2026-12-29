#include "devices/semiconductor_devices.hpp"
#include "core/bsim_silicon.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace spice::devices {

namespace {

using core::CscPattern;
using core::Diagnostic;
using core::SlotId;
using core::StatusCode;
using core::UnknownId;
using dae::Device;
using dae::DeviceDescriptor;
using dae::EvalContext;
using dae::StampTarget;

constexpr double kEps0 = 8.8541878128e-12;    /* Vacuum permittivity (F/m) */
constexpr double kEpsOx = 3.9 * kEps0;        /* SiO2 permittivity (F/m) */
constexpr double kBoltzmannQ = 8.617333262e-5; /* k_B / q (V/K) */

/*
 * K-variable forward-mode Dual number for machine-precision analytical Jacobians
 * dF/dx and dQ/dx across multi-terminal + internal-node nonlinear semiconductor equations.
 */
template <std::size_t K>
struct DualN {
    double v{0.0};
    std::array<double, K> d{};

    static DualN constant(double c) noexcept {
        DualN r{};
        r.v = c;
        return r;
    }
    static DualN variable(double val, std::size_t idx) noexcept {
        DualN r{};
        r.v = val;
        r.d[idx] = 1.0;
        return r;
    }

    DualN operator-() const noexcept {
        DualN r{};
        r.v = -v;
        for (std::size_t i = 0; i < K; ++i) r.d[i] = -d[i];
        return r;
    }

    DualN operator+(const DualN& o) const noexcept {
        DualN r{};
        r.v = v + o.v;
        for (std::size_t i = 0; i < K; ++i) r.d[i] = d[i] + o.d[i];
        return r;
    }
    DualN operator-(const DualN& o) const noexcept {
        DualN r{};
        r.v = v - o.v;
        for (std::size_t i = 0; i < K; ++i) r.d[i] = d[i] - o.d[i];
        return r;
    }
    DualN operator*(const DualN& o) const noexcept {
        DualN r{};
        r.v = v * o.v;
        for (std::size_t i = 0; i < K; ++i) r.d[i] = v * o.d[i] + o.v * d[i];
        return r;
    }
    DualN operator/(const DualN& o) const noexcept {
        const double inv = 1.0 / o.v;
        const double inv2 = inv * inv;
        DualN r{};
        r.v = v * inv;
        for (std::size_t i = 0; i < K; ++i) r.d[i] = (d[i] * o.v - v * o.d[i]) * inv2;
        return r;
    }
};

using Dual4 = DualN<4>;
using Dual5 = DualN<5>;
using Dual6 = DualN<6>;
using Dual7 = DualN<7>;

template <std::size_t K>
DualN<K> operator+(double c, const DualN<K>& x) noexcept {
    return DualN<K>::constant(c) + x;
}
template <std::size_t K>
DualN<K> operator+(const DualN<K>& x, double c) noexcept {
    return x + DualN<K>::constant(c);
}
template <std::size_t K>
DualN<K> operator-(double c, const DualN<K>& x) noexcept {
    return DualN<K>::constant(c) - x;
}
template <std::size_t K>
DualN<K> operator-(const DualN<K>& x, double c) noexcept {
    return x - DualN<K>::constant(c);
}
template <std::size_t K>
DualN<K> operator*(double c, const DualN<K>& x) noexcept {
    DualN<K> r{};
    r.v = c * x.v;
    for (std::size_t i = 0; i < K; ++i) r.d[i] = c * x.d[i];
    return r;
}
template <std::size_t K>
DualN<K> operator*(const DualN<K>& x, double c) noexcept {
    return c * x;
}
template <std::size_t K>
DualN<K> operator/(const DualN<K>& x, double c) noexcept {
    return (1.0 / c) * x;
}
template <std::size_t K>
DualN<K> operator/(double c, const DualN<K>& x) noexcept {
    return DualN<K>::constant(c) / x;
}

template <std::size_t K>
DualN<K> d_sqrt(const DualN<K>& x) noexcept {
    const double s = std::sqrt(std::max(x.v, 1.0e-30));
    const double k = 0.5 / s;
    DualN<K> r{};
    r.v = s;
    for (std::size_t i = 0; i < K; ++i) r.d[i] = k * x.d[i];
    return r;
}

/* Overflow-safe exponential with C^1 linear continuation above x_max = 40. */
template <std::size_t K>
DualN<K> d_safe_exp(const DualN<K>& x, double x_max = 40.0) noexcept {
    DualN<K> r{};
    if (x.v <= x_max) {
        const double e = std::exp(std::max(x.v, -80.0));
        const double de = (x.v < -80.0) ? 0.0 : e;
        r.v = e;
        for (std::size_t i = 0; i < K; ++i) r.d[i] = de * x.d[i];
        return r;
    }
    const double em = std::exp(x_max);
    r.v = em * (1.0 + (x.v - x_max));
    for (std::size_t i = 0; i < K; ++i) r.d[i] = em * x.d[i];
    return r;
}

/* Overflow-safe log(1 + exp(x)) = softplus(x) with exact sigmoid derivative. */
template <std::size_t K>
DualN<K> d_softplus(const DualN<K>& x) noexcept {
    double val = 0.0;
    double sig = 0.0;
    if (x.v > 35.0) {
        val = x.v;
        sig = 1.0;
    } else if (x.v < -35.0) {
        const double e = std::exp(x.v);
        val = e;
        sig = e;
    } else {
        const double e = std::exp(x.v);
        val = std::log1p(e);
        sig = e / (1.0 + e);
    }
    DualN<K> r{};
    r.v = val;
    for (std::size_t i = 0; i < K; ++i) r.d[i] = sig * x.d[i];
    return r;
}

template <std::size_t K>
DualN<K> d_tanh(const DualN<K>& x) noexcept {
    const double xc = std::clamp(x.v, -30.0, 30.0);
    const double th = std::tanh(xc);
    const double dth = (std::abs(x.v) > 30.0) ? 0.0 : (1.0 - th * th);
    DualN<K> r{};
    r.v = th;
    for (std::size_t i = 0; i < K; ++i) r.d[i] = dth * x.d[i];
    return r;
}

/* Overflow-safe ln(cosh(x)) with exact derivative tanh(x). */
template <std::size_t K>
DualN<K> d_log_cosh(const DualN<K>& x) noexcept {
    const double ax = std::abs(x.v);
    const double val = ax + std::log1p(std::exp(-2.0 * ax)) - std::log(2.0);
    const double th = std::tanh(std::clamp(x.v, -30.0, 30.0));
    DualN<K> r{};
    r.v = val;
    for (std::size_t i = 0; i < K; ++i) r.d[i] = th * x.d[i];
    return r;
}

/* Smooth lower floor: smooth_max(x, floor_val, eps) = floor + 0.5*((x-f) + sqrt((x-f)^2 + eps^2)). */
template <std::size_t K>
DualN<K> d_smooth_floor(const DualN<K>& x, double floor_val, double eps = 1.0e-3) noexcept {
    const DualN<K> dx = x - floor_val;
    return floor_val + 0.5 * (dx + d_sqrt(dx * dx + eps * eps));
}

/* SPICE3f5 silicon bandgap Varshni temperature model referenced to eg_nom at tnom_k. */
double spice_bandgap_ev(double t_k, double eg_nom_ev, double tnom_k) noexcept {
    const double shift =
        7.02e-4 * ((t_k * t_k) / (t_k + 1108.0) - (tnom_k * tnom_k) / (tnom_k + 1108.0));
    return std::max(0.1, eg_nom_ev - shift);
}

/* SPICE3f5 saturation current temperature scaling: exact identity when t_k == tnom_k. */
double spice_scale_is(
    double is_nom,
    double t_k,
    double tnom_k,
    double eg_nom_ev,
    double xti,
    double n_em) noexcept {
    if (is_nom <= 0.0 || std::abs(t_k - tnom_k) < 1.0e-9) return is_nom;
    const double ratio = t_k / tnom_k;
    const double vt_t = kBoltzmannQ * t_k;
    const double vt_nom = kBoltzmannQ * tnom_k;
    const double exp_arg = std::clamp((eg_nom_ev / vt_nom - eg_nom_ev / vt_t) / std::max(0.1, n_em), -60.0, 60.0);
    return is_nom * std::pow(ratio, xti / std::max(0.1, n_em)) * std::exp(exp_arg);
}

/* SPICE3f5 junction potential & zero-bias capacitance temperature scaling. */
void spice_scale_vj_cjo(
    double vj_nom,
    double cjo_nom,
    double m_grad,
    double t_k,
    double tnom_k,
    double eg_nom_ev,
    double& out_vj,
    double& out_cjo) noexcept {
    if (std::abs(t_k - tnom_k) < 1.0e-9) {
        out_vj = vj_nom;
        out_cjo = cjo_nom;
        return;
    }
    const double ratio = t_k / tnom_k;
    const double vt_t = kBoltzmannQ * t_k;
    const double eg_t = spice_bandgap_ev(t_k, eg_nom_ev, tnom_k);
    const double vj_t = ratio * vj_nom - 3.0 * vt_t * std::log(ratio) - (ratio * eg_nom_ev - eg_t);
    out_vj = std::max(0.05, vj_t);
    const double factor = 1.0 + m_grad * (4.0e-4 * (t_k - tnom_k) + (1.0 - out_vj / vj_nom));
    out_cjo = std::max(0.0, cjo_nom * factor);
}

/* Smooth PN junction current I = Is * (safe_exp(v / nvt) - 1) + gmin * v. */
template <std::size_t K>
DualN<K> pn_junction_current(const DualN<K>& v, double is_amps, double nvt, double gmin = 1.0e-12) noexcept {
    if (is_amps <= 0.0) return gmin * v;
    const DualN<K> arg = v / nvt;
    if (arg.v < 0.0) {
        /* Exact expm1 near zero for zero cancellation error. */
        const double val = is_amps * std::expm1(std::max(arg.v, -80.0));
        const double g = (arg.v < -80.0) ? 0.0 : (is_amps / nvt) * std::exp(arg.v);
        DualN<K> r{};
        r.v = val;
        for (std::size_t i = 0; i < K; ++i) r.d[i] = g * v.d[i];
        return r + gmin * v;
    }
    return is_amps * (d_safe_exp(arg, 40.0) - 1.0) + gmin * v;
}

/* Smooth reverse breakdown current (negative current when v < -bv_volts). */
template <std::size_t K>
DualN<K> pn_breakdown_current(const DualN<K>& v, double bv_volts, double ibv_amps, double nvt) noexcept {
    if (bv_volts <= 0.0 || ibv_amps <= 0.0) return DualN<K>::constant(0.0);
    const DualN<K> arg = -(v + bv_volts) / nvt;
    if (arg.v < -60.0) return DualN<K>::constant(0.0);
    return -ibv_amps * d_safe_exp(arg, 40.0);
}

/* Smooth PN depletion charge Q_dep(v) with C^1 continuation above fc*vj. */
template <std::size_t K>
DualN<K> pn_depletion_charge(const DualN<K>& v, double cj0, double vj, double mj, double fc = 0.5) noexcept {
    if (cj0 <= 0.0) return DualN<K>::constant(0.0);
    const double v_fc = fc * vj;
    const double one_m_fc = 1.0 - fc;
    if (v.v <= v_fc) {
        const double base = std::max(1.0 - v.v / vj, 1.0e-6);
        const double q = (cj0 * vj / (1.0 - mj)) * (1.0 - std::pow(base, 1.0 - mj));
        const double c = cj0 * std::pow(base, -mj);
        DualN<K> r{};
        r.v = q;
        for (std::size_t i = 0; i < K; ++i) r.d[i] = c * v.d[i];
        return r;
    }
    const double q_fc = (cj0 * vj / (1.0 - mj)) * (1.0 - std::pow(one_m_fc, 1.0 - mj));
    const double c_fc = cj0 * std::pow(one_m_fc, -mj);
    const double dc_fc = (cj0 * mj / vj) * std::pow(one_m_fc, -mj - 1.0);
    const DualN<K> dv = v - v_fc;
    return q_fc + c_fc * dv + 0.5 * dc_fc * dv * dv;
}

double node_v(std::span<const double> x, std::optional<UnknownId> u) noexcept {
    return u.has_value() ? x[u->value] : 0.0;
}

template <std::size_t K>
void record_dense_block(StencilCoords& coords, const std::array<std::optional<UnknownId>, K>& terms) {
    for (std::size_t r = 0; r < K; ++r) {
        if (!terms[r].has_value()) continue;
        for (std::size_t c = 0; c < K; ++c) {
            if (!terms[c].has_value()) continue;
            coords.emplace_back(terms[r]->value, terms[c]->value);
        }
    }
}

template <std::size_t K>
Diagnostic bind_dense_block(
    const CscPattern& pat,
    const std::array<std::optional<UnknownId>, K>& terms,
    std::array<std::array<std::optional<SlotId>, K>, K>& out_slots) {
    for (std::size_t r = 0; r < K; ++r) {
        for (std::size_t c = 0; c < K; ++c) {
            out_slots[r][c].reset();
            if (!terms[r].has_value() || !terms[c].has_value()) continue;
            SlotId slot{};
            if (!pat.find_slot(terms[r]->value, terms[c]->value, slot)) {
                return Diagnostic::error(StatusCode::InvalidArgument, "missing semiconductor CSC slot");
            }
            out_slots[r][c] = slot;
        }
    }
    return Diagnostic::success();
}

template <std::size_t K, std::size_t D = K>
Diagnostic stamp_terminal_duals(
    StampTarget& t,
    const std::array<std::optional<UnknownId>, K>& terms,
    const std::array<std::array<std::optional<SlotId>, K>, K>& slots,
    const std::array<DualN<D>, K>& f_terms,
    const std::array<DualN<D>, K>& q_terms) {
    static_assert(D >= K, "DualN derivative width must cover terminal block");
    for (std::size_t r = 0; r < K; ++r) {
        if (!terms[r].has_value()) continue;
        if (!t.add_f(*terms[r], f_terms[r].v) || !t.add_q(*terms[r], q_terms[r].v)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "semiconductor residual stamp failed");
        }
        for (std::size_t c = 0; c < K; ++c) {
            if (!slots[r][c].has_value()) continue;
            if (!t.add_df(*slots[r][c], f_terms[r].d[c]) || !t.add_dq(*slots[r][c], q_terms[r].d[c])) {
                return Diagnostic::error(StatusCode::NumericalFailure, "semiconductor Jacobian stamp failed");
            }
        }
    }
    return Diagnostic::success();
}

/* ==================== 1. Native MOSFET Device (Levels 1/2/3 + BSIM3v3/BSIM4) ==================== */
class MosfetDevice final : public Device {
public:
    MosfetDevice(
        std::optional<UnknownId> d,
        std::optional<UnknownId> g,
        std::optional<UnknownId> s,
        std::optional<UnknownId> b,
        core::MosfetSpec spec,
        std::optional<UnknownId> di = std::nullopt,
        std::optional<UnknownId> si = std::nullopt)
        : terms_{d, g, s, b, di, si}, spec_(std::move(spec)) {
        if (spec_.level == 49 || spec_.level == 54) {
            // Nominal electrostatics are bias independent. Keep them outside Newton.
            const double length = std::max(1e-9, spec_.l_m - 2 * spec_.ld_m);
            const double ratio_si_ox = core::bsim::silicon_f_per_m / core::bsim::oxide_f_per_m(spec_.level);
            const double xdep = std::sqrt(2 * core::bsim::silicon_f_per_m * spec_.phi_volts /
                                          (core::bsim::charge_c * 1e6 * spec_.depletion_cm3));
            xdep0_m_ = xdep;
            if (spec_.capmod == 0) cv_factor_ += std::pow(spec_.clc_m / length, spec_.cle);
            cdep_ratio_ = ratio_si_ox * spec_.tox_m / xdep;
            length_ratio_ = length / std::sqrt(ratio_si_ox * spec_.tox_m * xdep);
            const double u = spec_.dsub * length_ratio_;
            const double width = std::max(1e-9, spec_.w_m - 2.0 * spec_.wd_m);
            narrow_v_ = spec_.tox_m * spec_.phi_volts / (width + spec_.w0_m);
            pocket_v_ = spec_.k1_v12 * std::sqrt(spec_.phi_volts) *
                        (std::sqrt(1.0 + spec_.pocket_m / length) - 1.0);
            // Nominal silicon homojunction with source/drain density 1e20 cm^-3.
            const double ni = core::bsim::intrinsic_cm3();
            built_in_v_ = core::bsim::nominal_vt * std::log(spec_.depletion_cm3 * (1e20 / (ni * ni)));
            // Nominal VBM is -3 V. Bound the reverse potential before
            // evaluating the surface potential under Newton excursions.
            if (spec_.k2 < 0.0) {
                const double ratio = 0.5 * spec_.k1_v12 / spec_.k2;
                reverse_limit_ = std::clamp(0.9 * (spec_.phi_volts - ratio * ratio), -30.0, -3.0);
            }
            if (spec_.level == 49) {
                const auto attenuation = [](double normalized) {
                    const double tail = std::exp(-0.5 * normalized);
                    return tail * (1.0 + 2.0 * tail);
                };
                dibl_geom_ = attenuation(u);
                output_dibl_ = std::max(0.0, spec_.pdiblc1 * attenuation(spec_.drout * length_ratio_) +
                                             spec_.pdiblc2);
            } else {
                // Equivalent negative-exponent form avoids overflow for long gates.
                const auto attenuation = [](double normalized) {
                    const double clipped = std::min(normalized, 34.0);
                    const double gap = -std::expm1(-clipped);
                    return std::exp(-clipped) / (gap * gap + 2.0 * std::exp(-34.0 - clipped));
                };

                dibl_geom_ = attenuation(u);
                output_dibl_ = std::max(0.0, spec_.pdiblc1 * attenuation(spec_.drout * length_ratio_) +
                                             spec_.pdiblc2);
                mstar_ = 0.5 + std::atan(spec_.minv) / std::acos(-1.0);
            }
        }
        desc_.kind_id = (spec_.level == 54)   ? "spice.mosfet.bsim4"
                        : (spec_.level == 49) ? "spice.mosfet.bsim3"
                        : (spec_.level == 6)  ? "spice.mosfet.level6"
                        : (spec_.level == 3)  ? "spice.mosfet.level3"
                        : (spec_.level == 2)  ? "spice.mosfet.level2"
                                              : "spice.mosfet.level1";
        desc_.display_name = spec_.is_pmos ? "PMOS Transistor" : "NMOS Transistor";
        desc_.pins = {{"d", "drain"}, {"g", "gate"}, {"s", "source"}, {"b", "bulk"}};
    }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }

    Diagnostic bind_slots(const CscPattern& pat) override {
        return bind_dense_block<6>(pat, terms_, slots_);
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& target) override {
        const double sgn = spec_.is_pmos ? -1.0 : 1.0;
        const double vt = std::max(0.01, kBoltzmannQ * ctx.temperature_k);
        const bool has_rd = (spec_.rd_ohms > 0.0 && terms_[4].has_value());
        const bool has_rs = (spec_.rs_ohms > 0.0 && terms_[5].has_value());

        /* Polarity-normalized terminal voltages in Dual6 space (0=d, 1=g, 2=s, 3=b, 4=di, 5=si). */
        const Dual6 vd_ext = sgn * Dual6::variable(node_v(ctx.x, terms_[0]), 0);
        const Dual6 vg_raw = sgn * Dual6::variable(node_v(ctx.x, terms_[1]), 1);
        const Dual6 vs_ext = sgn * Dual6::variable(node_v(ctx.x, terms_[2]), 2);
        const Dual6 vb_raw = sgn * Dual6::variable(node_v(ctx.x, terms_[3]), 3);
        const Dual6 vd_raw = has_rd ? (sgn * Dual6::variable(node_v(ctx.x, terms_[4]), 4)) : vd_ext;
        const Dual6 vs_raw = has_rs ? (sgn * Dual6::variable(node_v(ctx.x, terms_[5]), 5)) : vs_ext;

        /* Automatic symmetric drain/source swap for Vds < 0. */
        const bool reversed = (vd_raw.v < vs_raw.v);
        const Dual6 vd = reversed ? vs_raw : vd_raw;
        const Dual6 vs = reversed ? vd_raw : vs_raw;
        const Dual6 vg = vg_raw;
        const Dual6 vb = vb_raw;

        const Dual6 vgs = vg - vs;
        const Dual6 vds = vd - vs;
        const Dual6 vbs = vb - vs;
        const Dual6 vbd = vb - vd;

        const double vth0_mag = std::abs(spec_.vth0_volts);
        const double mult = spec_.m_mult;
        const double w = std::max(1.0e-9, spec_.w_m - 2.0 * spec_.wd_m);
        const double l = std::max(1.0e-9, spec_.l_m - 2.0 * spec_.ld_m);
        const bool bsim_channel = spec_.level == 49 || spec_.level == 54;
        const double cox = (bsim_channel ? core::bsim::oxide_f_per_m(spec_.level) : kEpsOx) / spec_.tox_m;

        Dual6 ids_chan = Dual6::constant(0.0);
        Dual6 qg_int = Dual6::constant(0.0);
        Dual6 qd_int = Dual6::constant(0.0);
        Dual6 qs_int = Dual6::constant(0.0);
        Dual6 qb_int = Dual6::constant(0.0);

        if (spec_.level == 1) {
            /* Shichman-Hodges Level 1 with body effect, lambda, and Meyer channel capacitances. */
            const Dual6 phi_m_vbs = d_smooth_floor(spec_.phi_volts - vbs, 0.02, 5.0e-3);
            const Dual6 vth = vth0_mag + spec_.gamma_v12 * (d_sqrt(phi_m_vbs) - std::sqrt(spec_.phi_volts));
            const Dual6 vov = vgs - vth;
            const double beta = mult * spec_.kp_a_per_v2 * (w / l);

            /* Smooth subthreshold transition width (1 mV) and exact-zero-at-Vds=0 smooth Vds_eff
             * (eliminates step discontinuity across the symmetric Vds=0 drain/source swap). */
            const Dual6 vov_pos = d_smooth_floor(vov, 0.0, 1.0e-3);
            constexpr double kVdsDelta = 1.0e-3;
            const Dual6 vds_diff = vov_pos - vds - kVdsDelta;
            const Dual6 vds_eff =
                vov_pos - 0.5 * (vds_diff + d_sqrt(vds_diff * vds_diff + 4.0 * kVdsDelta * vov_pos));
            ids_chan = beta * (vov_pos * vds_eff - 0.5 * vds_eff * vds_eff) * (1.0 + spec_.lambda_per_v * vds) +
                       1.0e-12 * vds;

            /* Smooth charge-conserving Ward-Dutton intrinsic channel charge (Dual6-exact C = dQ/dx,
             * exact Qg + Qd + Qs + Qb = 0, continuous across cutoff/linear/saturation and Vds = 0). */
            const double c_ox_tot = mult * cox * w * l;
            const Dual6 q_inv = c_ox_tot * vov_pos;
            const Dual6 sat_ratio = vds_eff / (vov_pos + 1.0e-3);
            const Dual6 d_part = 0.5 - 0.1 * sat_ratio;
            const Dual6 s_part = 1.0 - d_part;
            qd_int = -d_part * q_inv;
            qs_int = -s_part * q_inv;
            qb_int = -0.15 * c_ox_tot * (vg - vb);
            qg_int = -(qd_int + qs_int + qb_int);
        } else if (spec_.level == 6) {
            // Level 6 power law in folded source coordinates. Use the
            // tangent continuation in forward body bias and common overlap
            // and junction charges below, without a level-1 channel charge.
            const double root = std::sqrt(spec_.phi_volts);
            Dual6 body = vbs.v <= 0 ? d_sqrt(spec_.phi_volts - vbs) : root - vbs / (2 * root);
            if (body.v < 0) body = Dual6::constant(0);
            const Dual6 drive = vgs - sgn * spec_.vth0_volts - spec_.gamma_v12 * (body - root);
            double saturation_v = 0;
            if (drive.v > 0) {
                const auto power = [&](double exponent) {
                    const double value = std::pow(drive.v, exponent);
                    return value + (exponent * value / drive.v) * (drive - drive.v);
                };
                const Dual6 knee = spec_.kv6 * power(spec_.nv6);
                saturation_v = knee.v;
                const Dual6 saturation = mult * spec_.kc6 * (w / l) * power(spec_.nc6);
                ids_chan = saturation * (1.0 + (spec_.lambda_per_v - spec_.lambda1_6 * vbs) * vds);
                if (vds.v < knee.v) {
                    const Dual6 fraction = vds / knee;
                    ids_chan = ids_chan * fraction * (2.0 - fraction);
                }
            }
            // Meyer ports integrate incremental capacitance, not C(V)*V.
            // Store charge in physical D/S order so reversal preserves history.
            const double area = mult * w * l * cox;
            const double ratio = std::clamp(-drive.v / spec_.phi_volts, 0.0, 1.0);
            const double channel = (2.0/3.0) * area * std::max(0.0, 1.0 - 2.0 * ratio);
            const double knee = std::max(0.025, saturation_v);
            const double partition = knee / (2.0*knee - std::min(knee, vds.v));
            double cs = channel * (1.0 - (1.0-partition)*(1.0-partition));
            double cd = channel * (1.0 - partition*partition);
            if (reversed) std::swap(cs,cd);
            const std::array<double,3> caps{cd,cs,area*ratio};
            const std::array<Dual6,3> ports{vg-vd_raw,vg-vs_raw,vg-vb};
            const bool transient = ctx.mode == dae::AnalysisMode::Transient;
            const bool advance = transient && ctx.time_s > 0 && accepted_.valid;
            std::array<Dual6,3> charge;
            for (std::size_t i=0;i<ports.size();++i) {
                // Freeze endpoint capacitance for the Meyer Newton companion.
                const double c = advance ? 0.5*(accepted_.cap[i]+caps[i]) : caps[i];
                charge[i] = advance ? accepted_.q[i] + c*(ports[i]-accepted_.v[i]) : c*ports[i];
                trial_.cap[i]=caps[i];
                trial_.q[i]=charge[i].v;
                trial_.v[i]=ports[i].v;
            }
            trial_.valid=transient;
            qd_int = -charge[reversed ? 1 : 0];
            qs_int = -charge[reversed ? 0 : 1];
            qb_int = -charge[2];
            qg_int = -(qd_int+qs_int+qb_int);
        } else if (spec_.level == 2) {
            /*
             * Grove-Frohman Level 2 bulk-charge 3/2-power MOSFET model:
             *   I_ds = beta * [ (Vov + gamma*sqrt(phi-Vbs))*Vds_eff - 0.5*Vds_eff^2
             *                   - (2/3)*gamma*((phi-Vbs+Vds_eff)^(3/2) - (phi-Vbs)^(3/2)) ]
             *          * (1 + lambda*Vds) / (1 + theta*Vov)
             */
            const Dual6 phi_m_vbs = d_smooth_floor(spec_.phi_volts - vbs, 0.02, 5.0e-3);
            const Dual6 sqrt_phi_vbs = d_sqrt(phi_m_vbs);
            const Dual6 vth = vth0_mag + spec_.gamma_v12 * (sqrt_phi_vbs - std::sqrt(spec_.phi_volts));
            const Dual6 vov = vgs - vth;
            const Dual6 vov_pos = d_smooth_floor(vov, 0.0, 1.0e-3);

            /* Exact analytical Grove-Frohman saturation voltage where dI/dVds = 0. */
            const double g = spec_.gamma_v12;
            const Dual6 disc = g * g + 4.0 * (vov_pos + phi_m_vbs + g * sqrt_phi_vbs);
            const Dual6 u_sat = 0.5 * (-g + d_sqrt(disc));
            Dual6 vdsat = d_smooth_floor(u_sat * u_sat - phi_m_vbs, 0.0, 1.0e-4);

            const Dual6 kp_eff = spec_.kp_a_per_v2 / (1.0 + spec_.theta_per_v * vov_pos);
            if (spec_.vmax_m_per_s > 0.0) {
                const Dual6 mu_s = kp_eff / cox;
                const Dual6 vc = (spec_.vmax_m_per_s * l) / mu_s;
                vdsat = vdsat + vc - d_sqrt(vdsat * vdsat + vc * vc);
            }
            constexpr double kVdsDelta = 1.0e-3;
            const Dual6 vds_diff = vdsat - vds - kVdsDelta;
            const Dual6 vds_eff =
                vdsat - 0.5 * (vds_diff + d_sqrt(vds_diff * vds_diff + 4.0 * kVdsDelta * vdsat));
            const Dual6 phi_p_vds = phi_m_vbs + vds_eff;
            const Dual6 bulk_term =
                (2.0 / 3.0) * g * (phi_p_vds * d_sqrt(phi_p_vds) - phi_m_vbs * sqrt_phi_vbs);
            const Dual6 beta_eff = mult * kp_eff * (w / l);
            ids_chan = beta_eff * ((vov_pos + g * sqrt_phi_vbs) * vds_eff - 0.5 * vds_eff * vds_eff - bulk_term) *
                           (1.0 + spec_.lambda_per_v * vds) +
                       1.0e-12 * vds;

            /* Smooth charge-conserving Ward-Dutton intrinsic channel charge (Dual6-exact C = dQ/dx). */
            const double c_ox_tot = mult * cox * w * l;
            const Dual6 q_inv = c_ox_tot * vov_pos;
            const Dual6 sat_ratio = vds_eff / (vdsat + 1.0e-3);
            const Dual6 d_part = 0.5 - 0.1 * sat_ratio;
            const Dual6 s_part = 1.0 - d_part;
            qd_int = -d_part * q_inv;
            qs_int = -s_part * q_inv;
            qb_int = -0.15 * c_ox_tot * (vg - vb);
            qg_int = -(qd_int + qs_int + qb_int);
        } else if (spec_.level == 3) {
            /*
             * SPICE3f5 Empirical Short-Channel Level 3 MOSFET model:
             *   - Body effect + DIBL threshold shift sigma = ETA * 8.15e-22 / (Cox * Leff^3)
             *   - Vertical-field mobility degradation mu_s = mu0 / (1 + THETA * Vov)
             *   - Velocity saturation Vdsat = Vdsat0 + Vc - sqrt(Vdsat0^2 + Vc^2) & lateral-field deg
             *   - Channel-length modulation via LAMBDA / KAPPA
             */
            const Dual6 phi_m_vbs = d_smooth_floor(spec_.phi_volts - vbs, 0.02, 5.0e-3);
            const Dual6 sqrt_phi_vbs = d_sqrt(phi_m_vbs);
            const double sigma = spec_.eta_l3 * (8.15e-22 / (cox * l * l * l));
            const Dual6 vth =
                vth0_mag + spec_.gamma_v12 * (sqrt_phi_vbs - std::sqrt(spec_.phi_volts)) - sigma * vds;
            const Dual6 vov = vgs - vth;
            const Dual6 vov_pos = d_smooth_floor(vov, 0.0, 1.0e-3);

            const Dual6 f_b = spec_.gamma_v12 / (2.0 * sqrt_phi_vbs);
            const Dual6 one_p_fb = 1.0 + f_b;
            const Dual6 vdsat0 = vov_pos / one_p_fb;
            const Dual6 kp_s = spec_.kp_a_per_v2 / (1.0 + spec_.theta_per_v * vov_pos);

            Dual6 vdsat = vdsat0;
            Dual6 vc = Dual6::constant(1.0e9);
            if (spec_.vmax_m_per_s > 0.0) {
                const Dual6 mu_s = kp_s / cox;
                vc = (spec_.vmax_m_per_s * l) / mu_s;
                vdsat = vdsat0 + vc - d_sqrt(vdsat0 * vdsat0 + vc * vc);
            }
            constexpr double kVdsDelta = 1.0e-3;
            const Dual6 vds_diff = vdsat - vds - kVdsDelta;
            const Dual6 vds_eff =
                vdsat - 0.5 * (vds_diff + d_sqrt(vds_diff * vds_diff + 4.0 * kVdsDelta * vdsat));
            const Dual6 lat_deg = (spec_.vmax_m_per_s > 0.0) ? (1.0 + vds_eff / vc) : Dual6::constant(1.0);
            const Dual6 beta_eff = (mult * kp_s * (w / l)) / lat_deg;

            /* Channel-length modulation (LAMBDA plus empirical KAPPA saturation slope). */
            Dual6 clm = 1.0 + spec_.lambda_per_v * vds;
            if (spec_.kappa > 0.0 && spec_.lambda_per_v == 0.0) {
                const Dual6 dv_sat = d_smooth_floor(vds - vdsat, 0.0, 1.0e-3);
                const double xd = 3.0e-8; /* ~30 nm characteristic depletion width */
                const Dual6 dl = xd * d_sqrt(spec_.kappa * dv_sat + 1.0e-9) - xd * std::sqrt(1.0e-9);
                const Dual6 l_ratio = d_smooth_floor(1.0 - dl / l, 0.25, 0.02);
                clm = 1.0 / l_ratio;
            }
            ids_chan = beta_eff * (vov_pos - 0.5 * one_p_fb * vds_eff) * vds_eff * clm + 1.0e-12 * vds;

            /* Smooth charge-conserving Ward-Dutton intrinsic channel charge (Dual6-exact C = dQ/dx). */
            const double c_ox_tot = mult * cox * w * l;
            const Dual6 q_inv = c_ox_tot * vov_pos;
            const Dual6 sat_ratio = vds_eff / (vdsat + 1.0e-3);
            const Dual6 d_part = 0.5 - 0.1 * sat_ratio;
            const Dual6 s_part = 1.0 - d_part;
            qd_int = -d_part * q_inv;
            qs_int = -s_part * q_inv;
            qb_int = -0.15 * c_ox_tot * (vg - vb);
            qg_int = -(qd_int + qs_int + qb_int);
        } else {
            /*
             * Reduced BSIM3v3 (LEVEL=49) and BSIM4 (LEVEL=54) transport:
             *   - Unified subthreshold / strong-inversion Vgsteff (BSIM Eq. 2.4.1)
             *   - Body effect (K1, K2) + Short-channel DIBL (ETA0)
             *   - Vertical-field mobility degradation (U0, UA, UB, UC)
             *   - Velocity saturation (VSAT) + smooth Vdseff + Rdsw + CLM Early voltage (PCLM)
             *   - Charge-conserving Ward-Dutton intrinsic channel charge partition (Qg+Qd+Qs+Qb = 0)
             */
            const double phi_s = std::max(0.4, spec_.phi_volts);
            // Limit only the channel body potential. Junction currents and
            // depletion charge below still use the true terminal voltages.
            const Dual6 reverse_offset = vbs - reverse_limit_ - 0.001;
            const Dual6 root = d_sqrt(reverse_offset * reverse_offset - 0.004 * reverse_limit_);
            const Dual6 reverse = reverse_offset.v >= 0.0 ? reverse_limit_ + 0.5 * (reverse_offset + root)
                : reverse_limit_ * (1.0 - 0.002 / (root - reverse_offset));
            // BSIM3's hard forward clamp changes slope at Vbs = 0.
            // Join both body and surface potential over the existing 1 mV
            // limiter scale. Quintic weights have zero first and second
            // derivatives at each end. Keep junction bias unmodified.
            constexpr double join_v = 0.001;
            Dual6 channel_body = reverse;
            Dual6 weight_forward(0.0);
            if (spec_.level == 49 && vbs.v > 0.0) {
                if (vbs.v >= join_v) {
                    channel_body = vbs;
                } else {
                    const Dual6 t = vbs / join_v;
                    weight_forward = t * t * t * (10.0 + t * (6.0 * t - 15.0));
                    channel_body = reverse + weight_forward * (vbs - reverse);
                }
            }
            if (spec_.level == 54) {
                const double forward = 0.95 * phi_s;
                const Dual6 gap = forward - reverse - 0.001;
                channel_body = forward - 0.5 * (gap + d_sqrt(gap * gap + 0.004 * forward));
            }
            const double sqrt_phi = std::sqrt(phi_s);
            Dual6 sqrt_phi_vbs;
            if (spec_.level == 49 && vbs.v > 0.0) {
                sqrt_phi_vbs = (phi_s * sqrt_phi) / (phi_s + 0.5 * channel_body);
                if (vbs.v < join_v) {
                    const Dual6 back = d_sqrt(phi_s - channel_body);
                    sqrt_phi_vbs = back + weight_forward * (sqrt_phi_vbs - back);
                }
            } else {
                sqrt_phi_vbs = d_sqrt(phi_s - channel_body);
            }

            /* Short-channel DIBL scaling (stronger at short L, vanishes at long L). */
            // Depletion depth varies with body bias. Keep this dependence in
            // the differentiated path so the AC body derivative follows DC.
            const Dual6 body = spec_.dvt2_per_v * channel_body;
            const Dual6 scale = body.v >= -0.5 ? 1.0 + body : (1.0 + 3.0 * body) / (3.0 + 8.0 * body);
            const Dual6 u = (spec_.dvt1 * length_ratio_) / (scale * d_sqrt(sqrt_phi_vbs / sqrt_phi));
            const Dual6 tail = d_safe_exp((spec_.level == 49 ? -0.5 : -1.0) * u);
            const Dual6 gap = 1.0 - tail;
            const Dual6 theta = spec_.level == 49 ? tail * (1.0 + 2.0 * tail)
                : tail / (gap * gap + 2.0 * std::exp(-34.0) * tail);
            const Dual6 rolloff = spec_.dvt0 * theta * (built_in_v_ - phi_s);
            const Dual6 narrow = (spec_.k3 + spec_.k3b_per_v * channel_body) * narrow_v_;
            const Dual6 vth = vth0_mag + spec_.k1_v12 * (sqrt_phi_vbs - sqrt_phi) - spec_.k2 * channel_body +
                              narrow + pocket_v_ - rolloff -
                              (spec_.eta0 + spec_.etab_per_v * channel_body) * dibl_geom_ * vds;

            // Both families use the biased depletion depth for slope, while
            // the inversion denominator retains the zero-bias capacitance.
            const Dual6 coupling = spec_.cdsc_f_m2 + spec_.cdscb_f_m2_v * channel_body +
                                   spec_.cdscd_f_m2_v * vds;
            const Dual6 increment = spec_.nfactor * cdep_ratio_ * sqrt_phi / sqrt_phi_vbs +
                                    (spec_.cit_f_m2 + coupling * theta) / cox;
            const Dual6 n_sub = increment.v >= -0.5 ? 1.0 + increment :
                                (1.0 + 3.0 * increment) / (3.0 + 8.0 * increment);
            const double channel_vt = std::max(0.01, core::bsim::thermal_v_per_k * ctx.temperature_k);
            const Dual6 nvt = n_sub * channel_vt;
            // BSIM3 fixes the inversion weight at one half. BSIM4 additionally
            // varies the transition shape and offset through MINV and VOFFL.
            const double offset = spec_.voff_volts + (spec_.level == 54 ? spec_.voffl_vm / l : 0.0);
            const Dual6 overdrive = vgs - vth;
            const Dual6 num = nvt * d_softplus(mstar_ * overdrive / nvt);
            const Dual6 den = mstar_ + (n_sub / cdep_ratio_) *
                d_safe_exp((offset - (1.0 - mstar_) * overdrive) / nvt, 35.0);
            const Dual6 vgsteff = num / den;

            // Default mobility modes use the actual biased threshold. Continue
            // the denominator smoothly if the degradation approaches -1.
            const Dual6 field = (vgsteff + 2.0 * vth) / spec_.tox_m;
            const Dual6 loss = field * (spec_.ua_m_per_v + spec_.uc_m_per_v2 * channel_body +
                                        spec_.ub_m2_per_v2 * field);
            const Dual6 mobility_divisor = loss.v >= -0.8 ? 1.0 + loss : (0.6 + loss) / (7.0 + 10.0 * loss);
            const Dual6 u_eff = spec_.u0_m2_per_vs / mobility_divisor;

            // Body depletion shares the channel length with both junctions.
            const Dual6 xdep = xdep0_m_ * sqrt_phi_vbs / sqrt_phi;
            const Dual6 share = l / (l + 2.0 * d_sqrt(spec_.junction_depth_m * xdep));
            const Dual6 body_gain = 0.5 * spec_.k1_v12 / sqrt_phi_vbs +
                (spec_.level == 54 ? spec_.k2 - spec_.k3b_per_v * narrow_v_ : 0.0);
            const Dual6 bulk = 1.0 + body_gain * spec_.bulk_a0 * share *
                (1.0 - spec_.ags_per_v * share * share * vgsteff);
            const Dual6 limited = bulk.v >= 0.1 ? bulk : (0.2 - bulk) / (3.0 - 20.0 * bulk);
            const Dual6 bias = spec_.keta_per_v * channel_body;
            const Dual6 abulk = limited * (bias.v >= -0.9 ? 1.0 / (1.0 + bias)
                                                          : (17.0 + 20.0 * bias) / (0.8 + bias));

            // Intrinsic parasitic resistance (WR=1). BSIM4 uses reciprocal
            // gate dependence and a smooth positive resistance floor.
            const Dual6 gate_term = spec_.prwg_per_v * vgsteff;
            const Dual6 body_term = spec_.prwb_per_sqrt_v * (sqrt_phi_vbs - sqrt_phi);
            const double r0 = spec_.rdsw_ohm_um * 1e-6 / w;
            Dual6 rds{};
            if (spec_.level == 49) {
                const Dual6 change = gate_term + body_term;
                rds = r0 * (change.v >= -0.9 ? 1.0 + change : (0.8 + change) / (17.0 + 20.0 * change));
            } else {
                if (gate_term.v <= -1.0)
                    return Diagnostic::error(StatusCode::NumericalFailure, "BSIM4 PRWG denominator nonpositive");
                const Dual6 weight = 1.0 / (1.0 + gate_term) + body_term;
                rds = spec_.rdswmin_ohm_um * 1e-6 / w +
                      0.5 * r0 * (weight + d_sqrt(weight * weight + 0.01));
            }

            // Rationalize the smaller saturation root (unit velocity exponent).
            // This remains well conditioned when parasitic resistance vanishes.
            const Dual6 esat_l = (2.0 * spec_.vsat_m_per_s * l) / u_eff;
            const Dual6 vgst_2vt = vgsteff + 2.0 * channel_vt;
            const Dual6 loading = w * spec_.vsat_m_per_s * cox * rds;
            const Dual6 linear = vgst_2vt * (1.0 + 3.0 * abulk * loading) + abulk * esat_l;
            const Dual6 constant = vgst_2vt * (esat_l + 2.0 * vgst_2vt * loading);
            const Dual6 discriminant = linear * linear - 4.0 * abulk * abulk * loading * constant;
            const Dual6 vdsat = 2.0 * constant / (linear + d_sqrt(discriminant));

            // The rational form yields exactly zero current at Vds=0 while
            // retaining its derivative. Apply Rds to conductance before Vdseff.
            const double delta = std::max(1.0e-4, spec_.delta_vds);
            const Dual6 diff = vdsat - vds - delta;
            const Dual6 vdseff = 2.0 * vdsat * vds /
                (vdsat + vds + delta + d_sqrt(diff * diff + 4.0 * delta * vdsat));
            // BSIM4 places the inversion centroid in series with the oxide
            // for transport. Use the nominal derived flat-band voltage.
            Dual6 transport_cox = Dual6::constant(cox);
            if (spec_.level == 54 && spec_.ados > 0.0) {
                const Dual6 drive = (vgsteff + std::max(0.0, 4.0 * spec_.k1_v12 * sqrt_phi)) /
                                    (2.0e8 * spec_.tox_m);
                const double exponent = 0.7 * spec_.bdos;
                // Differentiate the real power only on its positive domain.
                const double power = std::pow(drive.v, exponent);
                Dual6 factor = Dual6::constant(power);
                if (drive.v > 0.0 && exponent > 0.0)
                    factor = factor + (exponent * power / drive.v) * (drive - drive.v);
                const Dual6 centroid = (spec_.ados * 1.9e-9) / (1.0 + factor);
                transport_cox = cox / (1.0 + (cox / (11.7 * kEps0)) * centroid);
            }
            const Dual6 channel_g = (w / l) * u_eff * transport_cox * vgsteff *
                (1.0 - (abulk * vdseff) / (2.0 * vgst_2vt)) / (1.0 + vdseff / esat_l);
            const Dual6 ids_rds = vdseff * channel_g / (1.0 + rds * channel_g);

            const Dual6 excess = vds - vdseff;
            const Dual6 inv_dibl = output_dibl_ * (vgst_2vt + abulk * vdsat) / (vgst_2vt * vgst_2vt);
            const Dual6 saturation_charge = 1.0 - 0.5 * abulk * vdsat / vgst_2vt;
            const Dual6 vasat = (esat_l + vdsat + 2.0 * loading * vgsteff * saturation_charge) /
                                (1.0 + loading * abulk);
            const double litl = std::sqrt(3.0 * spec_.junction_depth_m * spec_.tox_m);
            Dual6 clm_factor{};
            if (spec_.level == 54) {
                clm_factor = 1.0 + excess * inv_dibl;
                if (excess.v > 1.0e-10 && spec_.pclm > 0.0) {
                    const Dual6 cclm = (1.0 + rds * channel_g / (1.0 + rds * channel_g)) *
                        (l / (spec_.pclm * litl)) * (1.0 + vdsat / esat_l);
                    const Dual6 ratio = cclm * excess / vasat;
                    // log1p retains small changes near the linear region. Propagate its tangent.
                    const Dual6 growth = std::log1p(ratio.v) + (ratio - ratio.v) / (1.0 + ratio.v);
                    clm_factor = clm_factor * (1.0 + growth / cclm);
                }
            } else {
                // BSIM3 combines Early voltages in parallel before adding
                // Vasat. The reciprocal form permits output DIBL to vanish.
                Dual6 inv_early = inv_dibl;
                if (excess.v > 1.0e-10) {
                    inv_early = inv_early + (spec_.pclm * litl / l) * abulk /
                        ((abulk + vgsteff / esat_l) * excess);
                }
                clm_factor = 1.0 + excess * inv_early / (1.0 + vasat * inv_early);
            }

            ids_chan = mult * ids_rds * clm_factor + 1.0e-12 * vds;

            const double area_cap = mult * cox * w * l;
            if (spec_.capmod > 0 && ctx.mode != dae::AnalysisMode::OperatingPoint &&
                ctx.mode != dae::AnalysisMode::DcSweep) {
                return Diagnostic::error(StatusCode::Unsupported, "native BSIM dynamic charge requires CAPMOD=0");
            }
            if (spec_.xpart >= 0.0 && spec_.capmod == 0) {
                // Quasi-static CAPMOD=0. Differentiate terminal charge once for
                // both the AC matrix and the transient companion Jacobian.
                const Dual6 flat_drive = vgs - spec_.vfbcv_v;
                const Dual6 cv_body = channel_body.v < 0.0 ? vbs :
                    (spec_.level == 49 ? phi_s * channel_body / (phi_s + channel_body) : channel_body);
                const Dual6 surface = flat_drive - cv_body;
                const Dual6 drive = flat_drive - phi_s - spec_.k1_v12 * sqrt_phi_vbs;
                if (surface.v <= 0.0) {
                    qg_int = area_cap * surface;
                } else if (drive.v <= 0.0) {
                    const double half = 0.5 * spec_.k1_v12;
                    qg_int = area_cap * spec_.k1_v12 * (d_sqrt(half * half + surface) - half);
                } else {
                    // CV uses the zero-gate bulk factor, excluding AGS.
                    const Dual6 base = 1.0 + body_gain * spec_.bulk_a0 * share;
                    const Dual6 cv_bulk = (base.v >= 0.1 ? base : (0.2 - base) / (3.0 - 20.0 * base))
                        * (bias.v >= -0.9 ? 1.0 / (1.0 + bias) : (17.0 + 20.0 * bias) / (0.8 + bias))
                        * cv_factor_;
                    const Dual6 sat = drive / cv_bulk;
                    const Dual6 drop = vds.v >= sat.v ? sat : vds;
                    const Dual6 span = 2.0 * sat - drop;
                    const Dual6 ratio = drop / span;
                    const Dual6 curvature = drop * ratio / 3.0;
                    qg_int = area_cap * (flat_drive - phi_s - 0.5 * (drop - curvature));
                    const Dual6 weight = 0.25 * area_cap * cv_bulk;
                    const Dual6 channel = -2.0 * weight * (span + curvature);
                    if (spec_.xpart > 0.5) {
                        qd_int = -weight * span * (1.0 - ratio) * (1.0 - ratio);
                    } else if (spec_.xpart == 0.5) {
                        qd_int = 0.5 * channel;
                    } else {
                        // First moment of the channel sheet, tending to 40% in saturation.
                        qd_int = weight * (drop - span - drop * (2.0 + ratio + 0.2 * ratio * ratio) / 3.0);
                    }
                    qs_int = channel - qd_int;
                }
                qb_int = -(qg_int + qd_int + qs_int);
            } else if (spec_.xpart >= 0.0 && spec_.capmod < 0) {
                // Compatibility approximation for omitted CAPMOD only.
                const Dual6 channel = -area_cap * vgsteff;
                const double split = spec_.xpart < 0.5 ? 0.1 : (spec_.xpart > 0.5 ? 0.5 : 0.0);
                qd_int = (0.5 - split * vdseff / (vdsat + 1.0e-4)) * channel;
                qs_int = channel - qd_int;
                qb_int = -0.15 * area_cap * (vg - vb);
                qg_int = -(channel + qb_int);
            }
        }

        /* Overlap capacitances + bulk junction capacitances & diodes. */
        // Overlaps and junctions belong to physical terminals even in reverse operation.
        const double cgso = mult * (reversed ? spec_.cgdo_f_per_m : spec_.cgso_f_per_m) * w;
        const double cgdo = mult * (reversed ? spec_.cgso_f_per_m : spec_.cgdo_f_per_m) * w;
        const double cgbo = mult * spec_.cgbo_f_per_m * l;
        const Dual6 q_gs_ov = cgso * (vg - vs);
        const Dual6 q_gd_ov = cgdo * (vg - vd);
        const Dual6 q_gb_ov = cgbo * (vg - vb);
        const auto junction_q = [&](const Dual6& voltage, bool drain) {
            Dual6 q = pn_depletion_charge(voltage, mult * (drain ? spec_.cbd_farads : spec_.cbs_farads), 0.8, 0.5);
            if (spec_.level == 54) {
                // Nominal silicon depletion. FC=0 continues the charge with
                // the zero-bias capacitance and slope under forward bias.
                const double bottom = drain ? spec_.drain_bottom_f : spec_.source_bottom_f;
                const double edge = drain ? spec_.drain_edge_f : spec_.source_edge_f;
                q = q + pn_depletion_charge(voltage, mult * bottom, 1.0, 0.5, 0.0)
                      + pn_depletion_charge(voltage, mult * edge, 1.0, 0.33, 0.0);
            }
            return q;
        };
        const Dual6 q_bs_j = junction_q(vbs, reversed);
        const Dual6 q_bd_j = junction_q(vbd, !reversed);

        const Dual6 ibs = pn_junction_current(vbs, mult * spec_.js_amps, vt, spec_.junction_gmin_siemens);
        const Dual6 ibd = pn_junction_current(vbd, mult * spec_.js_amps, vt, spec_.junction_gmin_siemens);

        /* Terminal currents (passive sign convention: current entering each terminal). */
        const Dual6 i_d_eff = ids_chan - ibd;
        const Dual6 i_s_eff = -ids_chan - ibs;
        const Dual6 i_b_eff = ibs + ibd;
        const Dual6 i_g_eff = Dual6::constant(0.0);

        const Dual6 q_g_eff = qg_int + q_gs_ov + q_gd_ov + q_gb_ov;
        const Dual6 q_d_eff = qd_int - q_gd_ov - q_bd_j;
        const Dual6 q_s_eff = qs_int - q_gs_ov - q_bs_j;
        const Dual6 q_b_eff = qb_int - q_gb_ov + q_bs_j + q_bd_j;

        /* Unswap drain/source if Vds < 0, route to internal nodes when RD/RS present, and restore PMOS sign. */
        std::array<Dual6, 6> f_terms{};
        std::array<Dual6, 6> q_terms{};
        const std::size_t idx_d = has_rd ? 4u : 0u;
        const std::size_t idx_s = has_rs ? 5u : 2u;

        f_terms[idx_d] = f_terms[idx_d] + (reversed ? i_s_eff : i_d_eff);
        f_terms[1] = f_terms[1] + i_g_eff;
        f_terms[idx_s] = f_terms[idx_s] + (reversed ? i_d_eff : i_s_eff);
        f_terms[3] = f_terms[3] + i_b_eff;

        q_terms[idx_d] = q_terms[idx_d] + (reversed ? q_s_eff : q_d_eff);
        q_terms[1] = q_terms[1] + q_g_eff;
        q_terms[idx_s] = q_terms[idx_s] + (reversed ? q_d_eff : q_s_eff);
        q_terms[3] = q_terms[3] + q_b_eff;

        if (has_rd) {
            const Dual6 i_rd = (vd_ext - vd_raw) / (spec_.rd_ohms / mult);
            f_terms[0] = f_terms[0] + i_rd;
            f_terms[4] = f_terms[4] - i_rd;
        }
        if (has_rs) {
            const Dual6 i_rs = (vs_ext - vs_raw) / (spec_.rs_ohms / mult);
            f_terms[2] = f_terms[2] + i_rs;
            f_terms[5] = f_terms[5] - i_rs;
        }

        for (std::size_t i = 0; i < 6u; ++i) {
            f_terms[i] = sgn * f_terms[i];
            q_terms[i] = sgn * q_terms[i];
        }
        return stamp_terminal_duals<6>(target, terms_, slots_, f_terms, q_terms);
    }

    void commit_trial() noexcept override { if (trial_.valid) accepted_ = trial_; }
    void rollback_trial() noexcept override { trial_ = accepted_; }

private:
    struct MeyerState {
        std::array<double,3> cap{}, q{}, v{};
        bool valid{};
    } accepted_, trial_;
    DeviceDescriptor desc_;
    std::array<std::optional<UnknownId>, 6> terms_;
    std::array<std::array<std::optional<SlotId>, 6>, 6> slots_;
    core::MosfetSpec spec_;
    double dibl_geom_{0.0}, cdep_ratio_{0.0}, mstar_{0.5};
    double length_ratio_{0.0}, narrow_v_{0.0}, pocket_v_{0.0}, built_in_v_{0.0};
    double cv_factor_{1.0};
    double xdep0_m_{0.0}, output_dibl_{0.0}, reverse_limit_{-30.0};
};

/* ==================== 2. Native Gummel-Poon BJT Device (NPN / PNP) ==================== */
class BjtDevice final : public Device {
public:
    BjtDevice(
        std::optional<UnknownId> c,
        std::optional<UnknownId> b,
        std::optional<UnknownId> e,
        core::BjtSpec spec,
        std::optional<UnknownId> s,
        std::optional<UnknownId> ci,
        std::optional<UnknownId> bi,
        std::optional<UnknownId> ei)
        : terms_{c, b, e, s, ci, bi, ei}, spec_(std::move(spec)) {
        desc_.kind_id = "spice.bjt.gp";
        desc_.display_name = spec_.is_pnp ? "PNP BJT (Gummel-Poon)" : "NPN BJT (Gummel-Poon)";
        desc_.pins = {{"c", "collector"}, {"b", "base"}, {"e", "emitter"}, {"s", "substrate"}};
    }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }

    Diagnostic bind_slots(const CscPattern& pat) override {
        return bind_dense_block<7>(pat, terms_, slots_);
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& target) override {
        const double sgn = spec_.is_pnp ? -1.0 : 1.0;
        const double t_k = std::max(50.0, ctx.temperature_k);
        const double tnom_k = spec_.tnom_c + 273.15;
        const double vt = std::max(0.005, kBoltzmannQ * t_k);
        const double scale = spec_.area * spec_.m_mult;

        /* SPICE3f5 temperature scaling (exact identity when t_k == tnom_k). */
        const double t_ratio = t_k / tnom_k;
        const double beta_t_scale =
            (std::abs(spec_.xtb) > 0.0 && std::abs(t_k - tnom_k) > 1.0e-9)
                ? std::pow(t_ratio, spec_.xtb)
                : 1.0;
        const double bf_t = std::max(1.0e-3, spec_.bf * beta_t_scale);
        const double br_t = std::max(1.0e-3, spec_.br * beta_t_scale);
        const double is_t = spice_scale_is(spec_.is_amps, t_k, tnom_k, spec_.eg_ev, spec_.xti, 1.0);
        const double ise_t =
            (spec_.ise_amps > 0.0)
                ? (spice_scale_is(spec_.ise_amps, t_k, tnom_k, spec_.eg_ev, spec_.xti, spec_.ne) / beta_t_scale)
                : 0.0;
        const double isc_t =
            (spec_.isc_amps > 0.0)
                ? (spice_scale_is(spec_.isc_amps, t_k, tnom_k, spec_.eg_ev, spec_.xti, spec_.nc) / beta_t_scale)
                : 0.0;

        double vje_t = spec_.vje_volts;
        double cje_t = spec_.cje_farads;
        spice_scale_vj_cjo(spec_.vje_volts, spec_.cje_farads, spec_.mje, t_k, tnom_k, spec_.eg_ev, vje_t, cje_t);

        double vjc_t = spec_.vjc_volts;
        double cjc_t = spec_.cjc_farads;
        spice_scale_vj_cjo(spec_.vjc_volts, spec_.cjc_farads, spec_.mjc, t_k, tnom_k, spec_.eg_ev, vjc_t, cjc_t);

        double vjs_t = spec_.vjs_volts;
        double cjs_t = spec_.cjs_farads;
        spice_scale_vj_cjo(spec_.vjs_volts, spec_.cjs_farads, spec_.mjs, t_k, tnom_k, spec_.eg_ev, vjs_t, cjs_t);

        /* Terminal & internal node indices: 0=c, 1=b, 2=e, 3=s, 4=ci, 5=bi, 6=ei */
        const bool has_rc = (spec_.rc_ohms > 0.0 && terms_[4].has_value());
        const bool has_rb = (spec_.rb_ohms > 0.0 && terms_[5].has_value());
        const bool has_re = (spec_.re_ohms > 0.0 && terms_[6].has_value());

        const Dual7 vc_ext = sgn * Dual7::variable(node_v(ctx.x, terms_[0]), 0);
        const Dual7 vb_ext = sgn * Dual7::variable(node_v(ctx.x, terms_[1]), 1);
        const Dual7 ve_ext = sgn * Dual7::variable(node_v(ctx.x, terms_[2]), 2);
        const Dual7 vs_ext = sgn * Dual7::variable(node_v(ctx.x, terms_[3]), 3);
        const Dual7 vc_int = has_rc ? (sgn * Dual7::variable(node_v(ctx.x, terms_[4]), 4)) : vc_ext;
        const Dual7 vb_int = has_rb ? (sgn * Dual7::variable(node_v(ctx.x, terms_[5]), 5)) : vb_ext;
        const Dual7 ve_int = has_re ? (sgn * Dual7::variable(node_v(ctx.x, terms_[6]), 6)) : ve_ext;

        const Dual7 vbe = vb_int - ve_int;
        const Dual7 vbc = vb_int - vc_int;
        const Dual7 vbc_ext = vb_ext - vc_int;
        const Dual7 vsc = vs_ext - vc_int;

        const double is_s = scale * is_t;
        const Dual7 ifwd = pn_junction_current(vbe, is_s, spec_.nf * vt, 0.0);
        const Dual7 irev = pn_junction_current(vbc, is_s, spec_.nr * vt, 0.0);

        /* Gummel-Poon Early voltage (q1) and high-level injection knee (q2). */
        Dual7 inv_q1 = Dual7::constant(1.0);
        if (spec_.vaf_volts > 0.0) inv_q1 = inv_q1 - vbc / spec_.vaf_volts;
        if (spec_.var_volts > 0.0) inv_q1 = inv_q1 - vbe / spec_.var_volts;
        // Keep the Early denominator and its AC derivative exact outside
        // the guard band. A global soft floor biases even ordinary forward gain.
        const Dual7 early = inv_q1.v >= 0.12 ? inv_q1 :
            inv_q1.v <= 0.08 ? Dual7::constant(0.1) :
            0.1 + (inv_q1 - 0.08) * (inv_q1 - 0.08) / 0.08;
        const Dual7 q1 = 1.0 / early;

        Dual7 q2 = Dual7::constant(0.0);
        if (spec_.ikf_amps > 0.0) q2 = q2 + ifwd / (scale * spec_.ikf_amps);
        if (spec_.ikr_amps > 0.0) q2 = q2 + irev / (scale * spec_.ikr_amps);
        const Dual7 qb = 0.5 * q1 * (1.0 + d_sqrt(d_smooth_floor(1.0 + 4.0 * q2, 1.0e-4, 1.0e-4)));

        const Dual7 it = (ifwd - irev) / qb;

        Dual7 ib_be = ifwd / bf_t + spec_.junction_gmin_siemens * vbe;
        if (ise_t > 0.0) {
            ib_be = ib_be + pn_junction_current(vbe, scale * ise_t, spec_.ne * vt, 0.0);
        }
        Dual7 ib_bc = irev / br_t + spec_.junction_gmin_siemens * vbc;
        if (isc_t > 0.0) {
            ib_bc = ib_bc + pn_junction_current(vbc, scale * isc_t, spec_.nc * vt, 0.0);
        }

        const Dual7 ic_int = it - ib_bc;
        const Dual7 ib_int = ib_be + ib_bc;
        const Dual7 ie_int = -(ic_int + ib_int);

        /* Bias-dependent forward transit time TF_eff (XTF, VTF, ITF). */
        Dual7 tf_eff = Dual7::constant(spec_.tf_s);
        if (spec_.tf_s > 0.0 && spec_.xtf > 0.0) {
            const Dual7 if_pos = d_smooth_floor(ifwd, 0.0, 1.0e-12);
            Dual7 ratio_itf = Dual7::constant(1.0);
            if (spec_.itf_amps > 0.0) {
                ratio_itf = if_pos / (if_pos + scale * spec_.itf_amps);
            }
            Dual7 vtf_exp = Dual7::constant(1.0);
            if (spec_.vtf_volts > 0.0) {
                vtf_exp = d_safe_exp(vbc / (1.44 * spec_.vtf_volts), 20.0);
            }
            tf_eff = spec_.tf_s * (1.0 + spec_.xtf * ratio_itf * ratio_itf * vtf_exp);
        }

        /* Depletion + diffusion charges with XCJC external/internal split and substrate CJS. */
        const Dual7 qbe = pn_depletion_charge(vbe, scale * cje_t, vje_t, spec_.mje, spec_.fc) +
                          tf_eff * (ifwd / qb);
        const Dual7 qbc_int =
            pn_depletion_charge(vbc, scale * spec_.xcjc * cjc_t, vjc_t, spec_.mjc, spec_.fc) +
            spec_.tr_s * irev;
        const Dual7 qbc_ext =
            (spec_.xcjc < 1.0 && cjc_t > 0.0)
                ? pn_depletion_charge(vbc_ext, scale * (1.0 - spec_.xcjc) * cjc_t, vjc_t, spec_.mjc, spec_.fc)
                : Dual7::constant(0.0);
        const Dual7 qcs =
            (cjs_t > 0.0)
                ? pn_depletion_charge(vsc, scale * cjs_t, vjs_t, spec_.mjs, spec_.fc)
                : Dual7::constant(0.0);

        /* Assemble terminal and internal-node KCL currents & charges (strictly conserving sum=0). */
        std::array<Dual7, 7> f_terms{};
        std::array<Dual7, 7> q_terms{};

        const std::size_t idx_c = has_rc ? 4u : 0u;
        const std::size_t idx_b = has_rb ? 5u : 1u;
        const std::size_t idx_e = has_re ? 6u : 2u;

        f_terms[idx_c] = f_terms[idx_c] + ic_int;
        f_terms[idx_b] = f_terms[idx_b] + ib_int;
        f_terms[idx_e] = f_terms[idx_e] + ie_int;

        q_terms[idx_b] = q_terms[idx_b] + qbe + qbc_int;
        q_terms[idx_e] = q_terms[idx_e] - qbe;
        q_terms[idx_c] = q_terms[idx_c] - qbc_int;

        /* External B-Ci split capacitance (1 - XCJC) * CJC */
        q_terms[1] = q_terms[1] + qbc_ext;
        q_terms[idx_c] = q_terms[idx_c] - qbc_ext;

        /* Collector-substrate capacitance CJS (between S and Ci) */
        q_terms[3] = q_terms[3] + qcs;
        q_terms[idx_c] = q_terms[idx_c] - qcs;

        /* Parasitic ohmic resistances RC, RE, and current-dependent RBB(Ib). */
        if (has_rc) {
            const double rc_eff = spec_.rc_ohms / scale;
            const Dual7 i_rc = (vc_ext - vc_int) / rc_eff;
            f_terms[0] = f_terms[0] + i_rc;
            f_terms[4] = f_terms[4] - i_rc;
        }
        if (has_re) {
            const double re_eff = spec_.re_ohms / scale;
            const Dual7 i_re = (ve_ext - ve_int) / re_eff;
            f_terms[2] = f_terms[2] + i_re;
            f_terms[6] = f_terms[6] - i_re;
        }
        if (has_rb) {
            const double rb_eff = spec_.rb_ohms / scale;
            const double rbm_eff = (spec_.rbm_ohms > 0.0 ? std::min(spec_.rbm_ohms, spec_.rb_ohms) : spec_.rb_ohms) / scale;
            Dual7 rbb = Dual7::constant(rb_eff);
            if (spec_.irb_amps > 0.0 && rbm_eff < rb_eff) {
                const Dual7 ib_mag = d_sqrt(ib_int * ib_int + 1.0e-30);
                rbb = rbm_eff + (rb_eff - rbm_eff) / (1.0 + ib_mag / (scale * spec_.irb_amps));
            }
            const Dual7 i_rb = (vb_ext - vb_int) / rbb;
            f_terms[1] = f_terms[1] + i_rb;
            f_terms[5] = f_terms[5] - i_rb;
        }

        for (std::size_t i = 0; i < 7u; ++i) {
            f_terms[i] = sgn * f_terms[i];
            q_terms[i] = sgn * q_terms[i];
        }
        return stamp_terminal_duals<7>(target, terms_, slots_, f_terms, q_terms);
    }

    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}

private:
    DeviceDescriptor desc_;
    std::array<std::optional<UnknownId>, 7> terms_;
    std::array<std::array<std::optional<SlotId>, 7>, 7> slots_;
    core::BjtSpec spec_;
};

/* ==================== 3. Native Shichman-Hodges JFET Device (NJF / PJF) ==================== */
class JfetDevice final : public Device {
public:
    JfetDevice(
        std::optional<UnknownId> d,
        std::optional<UnknownId> g,
        std::optional<UnknownId> s,
        core::JfetSpec spec,
        std::optional<UnknownId> di = std::nullopt,
        std::optional<UnknownId> si = std::nullopt)
        : terms_{d, g, s, di, si}, spec_(std::move(spec)) {
        desc_.kind_id = spec_.level == 2 ? "spice.jfet.ps_dc" : "spice.jfet";
        desc_.display_name = spec_.is_pjf ? "P-Channel JFET" : "N-Channel JFET";
        desc_.pins = {{"d", "drain"}, {"g", "gate"}, {"s", "source"}};
        desc_.supports_noise = true;
    }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }

    Diagnostic bind_slots(const CscPattern& pat) override {
        return bind_dense_block<5>(pat, terms_, slots_);
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& target) override {
        const double sgn = spec_.is_pjf ? -1.0 : 1.0;
        const double t_k = std::max(50.0, spec_.instance_temp_c ? *spec_.instance_temp_c + 273.15 : ctx.temperature_k);
        const double tnom_k = spec_.tnom_c + 273.15;
        const double dt = t_k - tnom_k;
        const double vt = std::max(0.005, kBoltzmannQ * t_k);
        const double scale = spec_.area * spec_.m_mult;

        /* SPICE3f5 / PSpice JFET temperature scaling: exact identity when t_k == tnom_k. */
        const double vto_t = spec_.vto_volts + spec_.vtotc_v_per_k * dt;
        const double beta_t =
            (std::abs(dt) > 1.0e-9 && spec_.betatce_pct_per_k != 0.0)
                ? (spec_.beta_a_per_v2 * std::pow(1.01, std::clamp(spec_.betatce_pct_per_k * dt, -50.0, 50.0)))
                : spec_.beta_a_per_v2;
        const double is_t = spice_scale_is(spec_.is_amps, t_k, tnom_k, 1.11, 3.0, spec_.n_emission);
        double pb_t = spec_.pb_volts;
        double cgs_t = spec_.cgs_farads;
        double cgd_t = spec_.cgd_farads;
        spice_scale_vj_cjo(spec_.pb_volts, spec_.cgs_farads, 0.5, t_k, tnom_k, 1.11, pb_t, cgs_t);
        double pb_dummy = spec_.pb_volts;
        spice_scale_vj_cjo(spec_.pb_volts, spec_.cgd_farads, 0.5, t_k, tnom_k, 1.11, pb_dummy, cgd_t);

        const bool has_rd = (spec_.rd_ohms > 0.0 && terms_[3].has_value());
        const bool has_rs = (spec_.rs_ohms > 0.0 && terms_[4].has_value());

        /* Indices: 0=d, 1=g, 2=s, 3=di, 4=si */
        const Dual5 vd_ext = sgn * Dual5::variable(node_v(ctx.x, terms_[0]), 0);
        const Dual5 vg = sgn * Dual5::variable(node_v(ctx.x, terms_[1]), 1);
        const Dual5 vs_ext = sgn * Dual5::variable(node_v(ctx.x, terms_[2]), 2);
        const Dual5 vd_int = has_rd ? (sgn * Dual5::variable(node_v(ctx.x, terms_[3]), 3)) : vd_ext;
        const Dual5 vs_int = has_rs ? (sgn * Dual5::variable(node_v(ctx.x, terms_[4]), 4)) : vs_ext;

        const bool reversed = (vd_int.v < vs_int.v);
        const Dual5 vd = reversed ? vs_int : vd_int;
        const Dual5 vs = reversed ? vd_int : vs_int;

        const Dual5 vgs = vg - vs;
        const Dual5 vgd = vg - vd;
        const Dual5 vds = vd - vs;

        Dual5 ids{};
        if (spec_.level == 2) {
            // Static Parker-Skellern subset: P=Q=2, Z=1, XI=1000,
            // no traps or subthreshold extension. Rationalize the difference
            // of two knee radii to retain the slope at zero drain bias.
            const Dual5 drive = vgs - vto_t;
            if (drive.v > 0.0) {
                const double headroom = 1000.0 * (pb_t - vto_t);
                const Dual5 sat = drive / (1.0 + drive / headroom);
                const Dual5 axis = std::sqrt(2.0) * vds;
                const Dual5 plus = axis + sat;
                const Dual5 minus = axis - sat;
                const Dual5 drop = 2.0 * axis * sat /
                    (d_sqrt(plus * plus + sat * sat) + d_sqrt(minus * minus + sat * sat));
                const Dual5 per_area = beta_t * drop * (2.0 * drive - drop) * (1.0 + spec_.lambda_per_v * vds);
                ids = scale * per_area / (1.0 + spec_.delta_per_watt * vds * per_area);
            }
        } else {
            // Retain the level 1 smoothed Shichman-Hodges law.
            const Dual5 vov = d_smooth_floor(vgs - vto_t, 0.0, 2.0e-3);
            const Dual5 vds_eff = vov - 0.5 * (vov - vds + d_sqrt((vov - vds) * (vov - vds) + 1.0e-6));
            ids = scale * beta_t * (2.0 * vov * vds_eff - vds_eff * vds_eff) *
                  (1.0 + spec_.lambda_per_v * vds) + 1.0e-12 * vds;
        }

        const double nvt = spec_.n_emission * vt;
        const Dual5 igs = pn_junction_current(vgs, scale * is_t, nvt, spec_.junction_gmin_siemens);
        const Dual5 igd = pn_junction_current(vgd, scale * is_t, nvt, spec_.junction_gmin_siemens);

        const Dual5 qgs = pn_depletion_charge(vgs, scale * cgs_t, pb_t, 0.5, spec_.fc);
        const Dual5 qgd = pn_depletion_charge(vgd, scale * cgd_t, pb_t, 0.5, spec_.fc);

        const Dual5 i_d_eff = reversed ? (-ids - igs) : (ids - igd);
        const Dual5 i_g_eff = igs + igd;
        const Dual5 i_s_eff = reversed ? (ids - igd) : (-ids - igs);

        const Dual5 q_d_eff = reversed ? (-qgs) : (-qgd);
        const Dual5 q_g_eff = qgs + qgd;
        const Dual5 q_s_eff = reversed ? (-qgd) : (-qgs);

        std::array<Dual5, 5> f_terms{};
        std::array<Dual5, 5> q_terms{};
        const std::size_t idx_d = has_rd ? 3u : 0u;
        const std::size_t idx_s = has_rs ? 4u : 2u;

        f_terms[idx_d] = f_terms[idx_d] + i_d_eff;
        f_terms[1] = f_terms[1] + i_g_eff;
        f_terms[idx_s] = f_terms[idx_s] + i_s_eff;

        q_terms[idx_d] = q_terms[idx_d] + q_d_eff;
        q_terms[1] = q_terms[1] + q_g_eff;
        q_terms[idx_s] = q_terms[idx_s] + q_s_eff;

        if (has_rd) {
            const Dual5 i_rd = (vd_ext - vd_int) / (spec_.rd_ohms / scale);
            f_terms[0] = f_terms[0] + i_rd;
            f_terms[3] = f_terms[3] - i_rd;
        }
        if (has_rs) {
            const Dual5 i_rs = (vs_ext - vs_int) / (spec_.rs_ohms / scale);
            f_terms[2] = f_terms[2] + i_rs;
            f_terms[4] = f_terms[4] - i_rs;
        }

        for (std::size_t i = 0; i < 5u; ++i) {
            f_terms[i] = sgn * f_terms[i];
            q_terms[i] = sgn * q_terms[i];
        }
        return stamp_terminal_duals<5>(target, terms_, slots_, f_terms, q_terms);
    }

    void evaluate_noise(
        double freq_hz,
        double temperature_k,
        std::span<const double> x_op,
        std::vector<dae::NoiseSourceContribution>& out_sources) const override {
        constexpr double kBoltzmannJ = 1.380649e-23;
        const double t_k = std::max(50.0, temperature_k);
        const double tnom_k = spec_.tnom_c + 273.15;
        const double dt = t_k - tnom_k;
        const double scale = spec_.area * spec_.m_mult;
        const double sgn = spec_.is_pjf ? -1.0 : 1.0;

        const bool has_rd = (spec_.rd_ohms > 0.0 && terms_[3].has_value());
        const bool has_rs = (spec_.rs_ohms > 0.0 && terms_[4].has_value());
        const auto d_node = has_rd ? terms_[3] : terms_[0];
        const auto s_node = has_rs ? terms_[4] : terms_[2];

        const double vd_v = sgn * node_v(x_op, d_node);
        const double vg_v = sgn * node_v(x_op, terms_[1]);
        const double vs_v = sgn * node_v(x_op, s_node);
        const double vds = std::abs(vd_v - vs_v);
        const double vgs = vg_v - std::min(vd_v, vs_v);

        const double vto_t = spec_.vto_volts + spec_.vtotc_v_per_k * dt;
        const double beta_t =
            (std::abs(dt) > 1.0e-9 && spec_.betatce_pct_per_k != 0.0)
                ? (spec_.beta_a_per_v2 * std::pow(1.01, std::clamp(spec_.betatce_pct_per_k * dt, -50.0, 50.0)))
                : spec_.beta_a_per_v2;
        const double vov = std::max(0.0, vgs - vto_t);
        const double vds_eff = std::min(vov, vds);
        const double id = scale * beta_t * (2.0 * vov * vds_eff - vds_eff * vds_eff) * (1.0 + spec_.lambda_per_v * vds);
        const double gm = 2.0 * scale * beta_t * vds_eff * (1.0 + spec_.lambda_per_v * vds);

        const double s_th = 4.0 * kBoltzmannJ * t_k * (2.0 / 3.0) * std::max(0.0, gm);
        if (s_th > 0.0) {
            out_sources.push_back(dae::NoiseSourceContribution{spec_.id, "id_thermal", d_node, s_node, s_th});
        }
        if (spec_.kf > 0.0 && id > 0.0) {
            const double f_eff = std::max(1.0e-3, freq_hz);
            const double s_fn = spec_.kf * std::pow(id, spec_.af) / f_eff;
            out_sources.push_back(dae::NoiseSourceContribution{spec_.id, "id_flicker", d_node, s_node, s_fn});
        }
        if (has_rd) {
            const double s_rd = 4.0 * kBoltzmannJ * t_k / (spec_.rd_ohms / scale);
            out_sources.push_back(dae::NoiseSourceContribution{spec_.id, "rd_thermal", terms_[0], terms_[3], s_rd});
        }
        if (has_rs) {
            const double s_rs = 4.0 * kBoltzmannJ * t_k / (spec_.rs_ohms / scale);
            out_sources.push_back(dae::NoiseSourceContribution{spec_.id, "rs_thermal", terms_[2], terms_[4], s_rs});
        }
    }

    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}

private:
    DeviceDescriptor desc_;
    std::array<std::optional<UnknownId>, 5> terms_;
    std::array<std::array<std::optional<SlotId>, 5>, 5> slots_;
    core::JfetSpec spec_;
};

/* ==================== 4. Native Power VDMOS Device (N-Chan / P-Chan) ==================== */
class VdmosDevice final : public Device {
public:
    VdmosDevice(
        std::optional<UnknownId> d,
        std::optional<UnknownId> g,
        std::optional<UnknownId> s,
        core::VdmosSpec spec,
        std::optional<UnknownId> di,
        std::optional<UnknownId> gi,
        std::optional<UnknownId> si)
        : terms_{d, g, s, di, gi, si}, spec_(std::move(spec)) {
        desc_.kind_id = "spice.vdmos";
        desc_.display_name = spec_.is_pchan ? "P-Channel Power VDMOS" : "N-Channel Power VDMOS";
        desc_.pins = {{"d", "drain"}, {"g", "gate"}, {"s", "source"}};
    }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }

    Diagnostic bind_slots(const CscPattern& pat) override {
        return bind_dense_block<6>(pat, terms_, slots_);
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& target) override {
        const double sgn = spec_.is_pchan ? -1.0 : 1.0;
        const double t_k = std::max(50.0, ctx.temperature_k);
        const double tnom_k = spec_.tnom_c + 273.15;
        const double dt = t_k - tnom_k;
        const double vt = std::max(0.005, kBoltzmannQ * t_k);
        const double mult = spec_.m_mult;

        /* Temperature-scaled VDMOS parameters. */
        const double vto_mag = std::max(0.05, std::abs(spec_.vto_volts) + spec_.vtotc_v_per_k * dt);
        const double kp_t =
            (std::abs(spec_.kptc) > 0.0 && std::abs(dt) > 1.0e-9)
                ? spec_.kp_a_per_v2 * std::pow(t_k / tnom_k, -spec_.kptc)
                : spec_.kp_a_per_v2;
        const double is_t = spice_scale_is(spec_.is_amps, t_k, tnom_k, spec_.eg_ev, spec_.xti, spec_.n_emission);
        double vj_t = spec_.vj_volts;
        double cjo_t = spec_.cjo_farads;
        spice_scale_vj_cjo(spec_.vj_volts, spec_.cjo_farads, spec_.m_grading, t_k, tnom_k, spec_.eg_ev, vj_t, cjo_t);

        /* Indices: 0=d, 1=g, 2=s, 3=di, 4=gi, 5=si */
        const bool has_rd = (spec_.rd_ohms > 0.0 && terms_[3].has_value());
        const bool has_rg = (spec_.rg_ohms > 0.0 && terms_[4].has_value());
        const bool has_rs = (spec_.rs_ohms > 0.0 && terms_[5].has_value());

        const Dual6 vd_ext = sgn * Dual6::variable(node_v(ctx.x, terms_[0]), 0);
        const Dual6 vg_ext = sgn * Dual6::variable(node_v(ctx.x, terms_[1]), 1);
        const Dual6 vs_ext = sgn * Dual6::variable(node_v(ctx.x, terms_[2]), 2);
        const Dual6 vd_int = has_rd ? (sgn * Dual6::variable(node_v(ctx.x, terms_[3]), 3)) : vd_ext;
        const Dual6 vg_int = has_rg ? (sgn * Dual6::variable(node_v(ctx.x, terms_[4]), 4)) : vg_ext;
        const Dual6 vs_int = has_rs ? (sgn * Dual6::variable(node_v(ctx.x, terms_[5]), 5)) : vs_ext;

        /* Symmetric drain/source swap for reverse channel conduction. */
        const bool reversed = (vd_int.v < vs_int.v);
        const Dual6 vd_ch = reversed ? vs_int : vd_int;
        const Dual6 vs_ch = reversed ? vd_int : vs_int;
        const Dual6 vgs = vg_int - vs_ch;
        const Dual6 vds = vd_ch - vs_ch;

        /* Smooth subthreshold + strong-inversion VDMOS channel with THETA and LAMBDA.
         * Use vds_eff = s(vov) - s(vov - vds) so vds_eff(0) == 0 identically and the
         * channel current is strictly C^1 across the drain-source symmetry reversal at Vds = 0. */
        const double ksub = spec_.ksubthres_volts;
        const Dual6 vov = ksub * d_softplus((vgs - vto_mag) / ksub);
        const Dual6 s_vov = 0.5 * (vov + d_sqrt(vov * vov + 1.0e-6));
        const Dual6 s_diff = 0.5 * ((vov - vds) + d_sqrt((vov - vds) * (vov - vds) + 1.0e-6));
        const Dual6 vds_eff = s_vov - s_diff;
        const Dual6 mob_factor = 1.0 / (1.0 + spec_.theta_per_v * vov);
        const Dual6 ids_chan =
            mult * kp_t * mob_factor * (vov * vds_eff - 0.5 * vds_eff * vds_eff) *
                (1.0 + spec_.lambda_per_v * vds) +
            1.0e-12 * vds;

        /* Antiparallel body diode (conducts source -> drain for N-channel, i.e. v_bd = vs_int - vd_int). */
        const Dual6 v_bd_raw = vs_int - vd_int;
        const double nvt_bd = spec_.n_emission * vt;
        Dual6 v_bd = v_bd_raw;
        if (spec_.rb_ohms > 0.0 && is_t > 0.0) {
            /* Solve local 1D junction voltage v_j + (rb/mult) * I_d(v_j) = v_bd_raw with exact implicit derivative. */
            const double rb_eff = spec_.rb_ohms / mult;
            const double is_eff = mult * is_t;
            double vj_loc = std::min(v_bd_raw.v, 0.8);
            for (int iter = 0; iter < 16; ++iter) {
                const double arg = vj_loc / nvt_bd;
                double id_loc = 0.0;
                double gd_loc = 0.0;
                if (arg <= 40.0) {
                    const double ev = std::exp(std::max(arg, -80.0));
                    id_loc = is_eff * std::expm1(std::max(arg, -80.0));
                    gd_loc = (arg < -80.0) ? 0.0 : (is_eff * ev / nvt_bd);
                } else {
                    const double ev = std::exp(40.0);
                    gd_loc = (is_eff * ev) / nvt_bd;
                    id_loc = is_eff * std::expm1(40.0) + gd_loc * (vj_loc - 40.0 * nvt_bd);
                }
                if (spec_.bv_volts > 0.0) {
                    const double barg = -(vj_loc + spec_.bv_volts) / nvt_bd;
                    if (barg > -60.0) {
                        if (barg <= 40.0) {
                            const double eb = std::exp(barg);
                            id_loc -= mult * spec_.ibv_amps * eb;
                            gd_loc += (mult * spec_.ibv_amps * eb) / nvt_bd;
                        } else {
                            const double eb = std::exp(40.0);
                            const double gb = (mult * spec_.ibv_amps * eb) / nvt_bd;
                            id_loc -= mult * spec_.ibv_amps * eb * (1.0 + (barg - 40.0));
                            gd_loc += gb;
                        }
                    }
                }
                const double res = vj_loc + rb_eff * id_loc - v_bd_raw.v;
                const double dres = 1.0 + rb_eff * gd_loc;
                const double dv = -res / dres;
                vj_loc += std::clamp(dv, -0.5, 0.5);
                if (std::abs(res) <= 1.0e-13 * (1.0 + std::abs(v_bd_raw.v))) break;
            }
            const double arg_f = vj_loc / nvt_bd;
            double gd_f = (arg_f <= 40.0)
                              ? ((arg_f < -80.0) ? 0.0 : (is_eff * std::exp(arg_f) / nvt_bd))
                              : (is_eff * std::exp(40.0) / nvt_bd);
            if (spec_.bv_volts > 0.0) {
                const double barg_f = -(vj_loc + spec_.bv_volts) / nvt_bd;
                if (barg_f > -60.0) {
                    gd_f += (mult * spec_.ibv_amps * std::exp(std::min(barg_f, 40.0))) / nvt_bd;
                }
            }
            const double dvj_dvbd = 1.0 / (1.0 + rb_eff * gd_f);
            v_bd.v = vj_loc;
            for (std::size_t k = 0; k < 6u; ++k) v_bd.d[k] = dvj_dvbd * v_bd_raw.d[k];
        }

        const Dual6 i_bd_fwd = pn_junction_current(v_bd, mult * is_t, nvt_bd, 0.0);
        const Dual6 i_bd_bv = pn_breakdown_current(v_bd, spec_.bv_volts, mult * spec_.ibv_amps, nvt_bd);
        const Dual6 i_bd = i_bd_fwd + i_bd_bv;

        /* Nonlinear charge-conserving VDMOS capacitances (Cgs, nonlinear Miller Cgd(Vgd), body Cds). */
        const Dual6 v_gs_int = vg_int - vs_int;
        const Dual6 v_gd_int = vg_int - vd_int;
        const Dual6 q_gs = (mult * spec_.cgs_farads) * v_gs_int;

        Dual6 q_gd = Dual6::constant(0.0);
        if (spec_.cgdmax_farads > 0.0 || spec_.cgdmin_farads > 0.0) {
            const double cmin = mult * spec_.cgdmin_farads;
            const double cmax = mult * std::max(spec_.cgdmax_farads, spec_.cgdmin_farads);
            const double a = spec_.a_cgd;
            if (v_gd_int.v <= 0.0) {
                /* Cgd(v) = cmin + (cmax - cmin) * (1 + tanh(a * v)) -> exact C^1 integral Q_gd(v). */
                q_gd = cmin * v_gd_int + (cmax - cmin) * (v_gd_int + d_log_cosh(a * v_gd_int) / a);
            } else {
                q_gd = cmax * v_gd_int;
            }
        }
        const Dual6 q_bd =
            pn_depletion_charge(v_bd, mult * cjo_t, vj_t, spec_.m_grading, spec_.fc) +
            spec_.tt_s * i_bd_fwd;

        /* Intrinsic terminal currents & charges at (di, gi, si). */
        const Dual6 id_int_chan = reversed ? (-ids_chan) : ids_chan;
        const Dual6 id_int = id_int_chan - i_bd;
        const Dual6 is_int = -id_int_chan + i_bd;

        std::array<Dual6, 6> f_terms{};
        std::array<Dual6, 6> q_terms{};

        const std::size_t idx_d = has_rd ? 3u : 0u;
        const std::size_t idx_g = has_rg ? 4u : 1u;
        const std::size_t idx_s = has_rs ? 5u : 2u;

        f_terms[idx_d] = f_terms[idx_d] + id_int;
        f_terms[idx_s] = f_terms[idx_s] + is_int;

        q_terms[idx_g] = q_terms[idx_g] + q_gs + q_gd;
        q_terms[idx_d] = q_terms[idx_d] - q_gd - q_bd;
        q_terms[idx_s] = q_terms[idx_s] - q_gs + q_bd;

        if (has_rd) {
            const Dual6 i_rd = (vd_ext - vd_int) / (spec_.rd_ohms / mult);
            f_terms[0] = f_terms[0] + i_rd;
            f_terms[3] = f_terms[3] - i_rd;
        }
        if (has_rg) {
            const Dual6 i_rg = (vg_ext - vg_int) / (spec_.rg_ohms / mult);
            f_terms[1] = f_terms[1] + i_rg;
            f_terms[4] = f_terms[4] - i_rg;
        }
        if (has_rs) {
            const Dual6 i_rs = (vs_ext - vs_int) / (spec_.rs_ohms / mult);
            f_terms[2] = f_terms[2] + i_rs;
            f_terms[5] = f_terms[5] - i_rs;
        }

        for (std::size_t i = 0; i < 6u; ++i) {
            f_terms[i] = sgn * f_terms[i];
            q_terms[i] = sgn * q_terms[i];
        }
        return stamp_terminal_duals<6>(target, terms_, slots_, f_terms, q_terms);
    }

    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}

private:
    DeviceDescriptor desc_;
    std::array<std::optional<UnknownId>, 6> terms_;
    std::array<std::array<std::optional<SlotId>, 6>, 6> slots_;
    core::VdmosSpec spec_;
};

/* ==================== 5. Native Statz / Curtice MESFET Device (NMF / PMF) ==================== */
class MesfetDevice final : public Device {
public:
    MesfetDevice(
        std::optional<UnknownId> d,
        std::optional<UnknownId> g,
        std::optional<UnknownId> s,
        core::MesfetSpec spec,
        std::optional<UnknownId> di,
        std::optional<UnknownId> si)
        : terms_{d, g, s, di, si}, spec_(std::move(spec)) {
        desc_.kind_id = (spec_.level == 2) ? "spice.mesfet.curtice" : "spice.mesfet.statz";
        desc_.display_name = spec_.is_pmf ? "P-Channel MESFET" : "N-Channel MESFET";
        desc_.pins = {{"d", "drain"}, {"g", "gate"}, {"s", "source"}};
    }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }

    Diagnostic bind_slots(const CscPattern& pat) override {
        return bind_dense_block<5>(pat, terms_, slots_);
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& target) override {
        const double sgn = spec_.is_pmf ? -1.0 : 1.0;
        const double vt = std::max(0.005, kBoltzmannQ * std::max(50.0, ctx.temperature_k));
        const double scale = spec_.area * spec_.m_mult;

        /* Indices: 0=d, 1=g, 2=s, 3=di, 4=si */
        const bool has_rd = (spec_.rd_ohms > 0.0 && terms_[3].has_value());
        const bool has_rs = (spec_.rs_ohms > 0.0 && terms_[4].has_value());

        const Dual5 vd_ext = sgn * Dual5::variable(node_v(ctx.x, terms_[0]), 0);
        const Dual5 vg = sgn * Dual5::variable(node_v(ctx.x, terms_[1]), 1);
        const Dual5 vs_ext = sgn * Dual5::variable(node_v(ctx.x, terms_[2]), 2);
        const Dual5 vd_int = has_rd ? (sgn * Dual5::variable(node_v(ctx.x, terms_[3]), 3)) : vd_ext;
        const Dual5 vs_int = has_rs ? (sgn * Dual5::variable(node_v(ctx.x, terms_[4]), 4)) : vs_ext;

        const bool reversed = (vd_int.v < vs_int.v);
        const Dual5 vd = reversed ? vs_int : vd_int;
        const Dual5 vs = reversed ? vd_int : vs_int;

        const Dual5 vgs = vg - vs;
        const Dual5 vgd = vg - vd;
        const Dual5 vds = vd - vs;

        const Dual5 vov = d_smooth_floor(vgs - spec_.vto_volts, 0.0, 2.0e-3);
        Dual5 ids = Dual5::constant(0.0);
        if (spec_.level == 2) {
            /* Curtice quadratic MESFET: Beta * Vov^2 * (1 + Lambda*Vds) * tanh(Alpha*Vds). */
            ids = scale * spec_.beta_a_per_v2 * (vov * vov) * (1.0 + spec_.lambda_per_v * vds) *
                      d_tanh(spec_.alpha_per_v * vds) +
                  1.0e-12 * vds;
        } else {
            /* Statz/Raytheon MESFET (SPICE3f5): Beta * Vov^2 / (1 + B*Vov) * (1 + Lambda*Vds) * Ksat. */
            const Dual5 u = spec_.alpha_per_v * vds;
            Dual5 ksat = Dual5::constant(1.0);
            if (u.v < 3.0) {
                const Dual5 one_m = 1.0 - u / 3.0;
                ksat = 1.0 - one_m * one_m * one_m;
            }
            ids = scale * (spec_.beta_a_per_v2 * vov * vov / (1.0 + spec_.b_doping * vov)) *
                      (1.0 + spec_.lambda_per_v * vds) * ksat +
                  1.0e-12 * vds;
        }

        const double nvt = spec_.n_emission * vt;
        const Dual5 igs = pn_junction_current(vgs, scale * spec_.is_amps, nvt, spec_.junction_gmin_siemens);
        const Dual5 igd = pn_junction_current(vgd, scale * spec_.is_amps, nvt, spec_.junction_gmin_siemens);

        const Dual5 qgs = pn_depletion_charge(vgs, scale * spec_.cgs_farads, spec_.pb_volts, 0.5, spec_.fc);
        const Dual5 qgd = pn_depletion_charge(vgd, scale * spec_.cgd_farads, spec_.pb_volts, 0.5, spec_.fc);

        const Dual5 i_d_eff = reversed ? (-ids - igs) : (ids - igd);
        const Dual5 i_g_eff = igs + igd;
        const Dual5 i_s_eff = reversed ? (ids - igd) : (-ids - igs);

        const Dual5 q_d_eff = reversed ? (-qgs) : (-qgd);
        const Dual5 q_g_eff = qgs + qgd;
        const Dual5 q_s_eff = reversed ? (-qgd) : (-qgs);

        std::array<Dual5, 5> f_terms{};
        std::array<Dual5, 5> q_terms{};

        const std::size_t idx_d = has_rd ? 3u : 0u;
        const std::size_t idx_s = has_rs ? 4u : 2u;

        f_terms[idx_d] = f_terms[idx_d] + i_d_eff;
        f_terms[1] = f_terms[1] + i_g_eff;
        f_terms[idx_s] = f_terms[idx_s] + i_s_eff;

        q_terms[idx_d] = q_terms[idx_d] + q_d_eff;
        q_terms[1] = q_terms[1] + q_g_eff;
        q_terms[idx_s] = q_terms[idx_s] + q_s_eff;

        if (has_rd) {
            const Dual5 i_rd = (vd_ext - vd_int) / (spec_.rd_ohms / scale);
            f_terms[0] = f_terms[0] + i_rd;
            f_terms[3] = f_terms[3] - i_rd;
        }
        if (has_rs) {
            const Dual5 i_rs = (vs_ext - vs_int) / (spec_.rs_ohms / scale);
            f_terms[2] = f_terms[2] + i_rs;
            f_terms[4] = f_terms[4] - i_rs;
        }

        for (std::size_t i = 0; i < 5u; ++i) {
            f_terms[i] = sgn * f_terms[i];
            q_terms[i] = sgn * q_terms[i];
        }
        return stamp_terminal_duals<5>(target, terms_, slots_, f_terms, q_terms);
    }

    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}

private:
    DeviceDescriptor desc_;
    std::array<std::optional<UnknownId>, 5> terms_;
    std::array<std::array<std::optional<SlotId>, 5>, 5> slots_;
    core::MesfetSpec spec_;
};

/* ==================== 6. Native Hefner-Style Power IGBT Device (NIGBT / PIGBT) ==================== */
class IgbtDevice final : public Device {
public:
    IgbtDevice(
        std::optional<UnknownId> c,
        std::optional<UnknownId> g,
        std::optional<UnknownId> e,
        core::IgbtSpec spec,
        std::optional<UnknownId> q_node = std::nullopt)
        : terms_{c, g, e, q_node}, spec_(std::move(spec)) {
        desc_.kind_id = "spice.igbt";
        desc_.display_name = spec_.is_pigbt ? "P-Channel Power IGBT" : "N-Channel Power IGBT";
        desc_.pins = {{"c", "collector"}, {"g", "gate"}, {"e", "emitter"}};
    }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }

    Diagnostic bind_slots(const CscPattern& pat) override {
        return bind_dense_block<4>(pat, terms_, slots_);
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& target) override {
        const double sgn = spec_.is_pigbt ? -1.0 : 1.0;
        const double scale = spec_.area * spec_.m_mult;
        const bool has_tail = (spec_.tau_s > 0.0 && spec_.beta_pnp > 0.0 && terms_[3].has_value());

        /* Indices: 0=c, 1=g, 2=e, 3=q_node (excess PNP base current state in A) */
        const Dual4 vc = sgn * Dual4::variable(node_v(ctx.x, terms_[0]), 0);
        const Dual4 vg = sgn * Dual4::variable(node_v(ctx.x, terms_[1]), 1);
        const Dual4 ve = sgn * Dual4::variable(node_v(ctx.x, terms_[2]), 2);
        const Dual4 x_q = has_tail ? Dual4::variable(node_v(ctx.x, terms_[3]), 3) : Dual4::constant(0.0);

        const Dual4 vge = vg - ve;
        const Dual4 vce = vc - ve;
        const Dual4 vgc = vg - vc;

        /* Smooth MOS gate channel overdrive and PNP emitter-base knee drop. */
        const Dual4 vov = spec_.ksub_volts * d_softplus((vge - spec_.vt_volts) / spec_.ksub_volts);
        const Dual4 v_eff = 0.05 * d_softplus((vce - spec_.vce_knee_volts) / 0.05);

        const Dual4 kp_eff = (scale * spec_.kp_a_per_v2) / (1.0 + spec_.theta_per_v * vov);
        const Dual4 vds_eff =
            vov - 0.5 * (vov - v_eff + d_sqrt((vov - v_eff) * (vov - v_eff) + 1.0e-4));
        const Dual4 i_mos =
            kp_eff * (vov * vds_eff - 0.5 * vds_eff * vds_eff) * (1.0 + spec_.lambda_per_v * v_eff);

        /* Conductivity-modulated wide-base PNP stage with carrier-lifetime turn-off tail ODE.
         * Internal node v_q is scaled by kRScale = 0.05 Ohm so v_q stays ~0.1..2V (voltage scale)
         * while F_q = v_q/kRScale - beta_pnp*i_mos has units of Amperes (matching KCL abstol):
         *   (v_q/kRScale) + tau * d(v_q/kRScale)/dt = beta_pnp * i_mos. */
        constexpr double kRScale = 0.05;
        const Dual4 i_q_pos = d_smooth_floor(x_q / kRScale, 0.0, 1.0e-3);
        const Dual4 i_pnp =
            has_tail ? (i_q_pos * (v_eff / (v_eff + 0.02))) : (spec_.beta_pnp * i_mos);
        const Dual4 i_raw = i_mos + i_pnp;

        const double r_on = spec_.rc_on_ohms / scale;
        const Dual4 i_ce = (r_on > 0.0) ? (i_raw / (1.0 + (r_on * i_raw) / (v_eff + 0.05))) : i_raw;
        const Dual4 i_bv = (spec_.bv_volts > 0.0)
                               ? (-pn_breakdown_current(-vce, spec_.bv_volts, scale * 1.0e-3, 0.2))
                               : Dual4::constant(0.0);
        const Dual4 i_c_tot = i_ce + i_bv + 1.0e-12 * vce;

        const Dual4 q_ge = (scale * spec_.cgs_farads) * vge;
        const Dual4 q_gc = (scale * spec_.cgd_farads) * vgc;
        const Dual4 q_ce = (scale * spec_.cce_farads) * vce;

        std::array<Dual4, 4> f_terms{};
        std::array<Dual4, 4> q_terms{};
        f_terms[0] = sgn * i_c_tot;
        f_terms[1] = Dual4::constant(0.0);
        f_terms[2] = -f_terms[0];

        q_terms[0] = sgn * (-q_gc + q_ce);
        q_terms[1] = sgn * (q_ge + q_gc);
        q_terms[2] = sgn * (-q_ge - q_ce);

        if (has_tail) {
            f_terms[3] = (x_q / kRScale) - spec_.beta_pnp * i_mos;
            q_terms[3] = (spec_.tau_s / kRScale) * x_q;
        }
        return stamp_terminal_duals<4>(target, terms_, slots_, f_terms, q_terms);
    }

    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}

private:
    DeviceDescriptor desc_;
    std::array<std::optional<UnknownId>, 4> terms_;
    std::array<std::array<std::optional<SlotId>, 4>, 4> slots_;
    core::IgbtSpec spec_;
};

/* ==================== 7. Native Power Thyristor (SCR) & Bidirectional Triac (TRIAC) ==================== */
class ThyristorDevice final : public Device {
public:
    ThyristorDevice(
        std::optional<UnknownId> a,
        std::optional<UnknownId> g,
        std::optional<UnknownId> k,
        core::ThyristorSpec spec,
        std::optional<UnknownId> latch_node)
        : terms_{a, g, k, latch_node}, spec_(std::move(spec)) {
        desc_.kind_id = spec_.is_triac ? "spice.triac" : "spice.scr";
        desc_.display_name = spec_.is_triac ? "Power TRIAC" : "Power SCR Thyristor";
        if (spec_.is_triac) {
            desc_.pins = {{"mt2", "main terminal 2"}, {"g", "gate"}, {"mt1", "main terminal 1"}};
        } else {
            desc_.pins = {{"a", "anode"}, {"g", "gate"}, {"k", "cathode"}};
        }
    }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }

    Diagnostic bind_slots(const CscPattern& pat) override {
        return bind_dense_block<4>(pat, terms_, slots_);
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& target) override {
        const double t_k = std::max(50.0, ctx.temperature_k);
        const double vt = std::max(0.005, kBoltzmannQ * t_k);
        const double scale = spec_.area * spec_.m_mult;

        /* Indices: 0=a (MT2), 1=g (gate), 2=k (MT1), 3=latch state x_s in [0, 1] */
        const Dual4 va = Dual4::variable(node_v(ctx.x, terms_[0]), 0);
        const Dual4 vg = Dual4::variable(node_v(ctx.x, terms_[1]), 1);
        const Dual4 vk = Dual4::variable(node_v(ctx.x, terms_[2]), 2);
        const bool has_latch = terms_[3].has_value();
        const Dual4 xs = has_latch ? Dual4::variable(node_v(ctx.x, terms_[3]), 3) : Dual4::constant(0.0);

        const Dual4 vak = va - vk;
        const Dual4 vgk = vg - vk;

        auto d_sigmoid = [](const Dual4& u) -> Dual4 {
            const double uc = std::clamp(u.v, -40.0, 40.0);
            const double s = 1.0 / (1.0 + std::exp(-uc));
            const double ds = (u.v > -40.0 && u.v < 40.0) ? (s * (1.0 - s)) : 0.0;
            Dual4 r{};
            r.v = s;
            for (std::size_t i = 0; i < 4u; ++i) r.d[i] = ds * u.d[i];
            return r;
        };

        /* 1. Gate-cathode (or gate-MT1) shunt resistance + junction diode. */
        const double rgk_eff = spec_.rgk_ohms / scale;
        const double igt_eff = spec_.igt_amps * scale;
        const double nvt_g = 2.0 * vt;
        const double is_g = igt_eff * std::exp(-std::min(spec_.vgt_volts / nvt_g, 35.0));
        Dual4 ig_diode = pn_junction_current(vgk, is_g, nvt_g, 0.0);
        if (spec_.is_triac) {
            /* TRIAC gate conducts symmetrically in both polarities (Quadrants I..IV). */
            ig_diode = ig_diode - pn_junction_current(-vgk, is_g, nvt_g, 0.0);
        }
        const Dual4 i_g = (vgk / rgk_eff) + ig_diode;

        const double igt_eps = 0.05 * igt_eff;
        const Dual4 i_trig_ratio =
            spec_.is_triac
                ? (d_sqrt(i_g * i_g + igt_eps * igt_eps) - igt_eps) / igt_eff
                : d_smooth_floor(i_g, 0.0, igt_eps) / igt_eff;

        /* 2. Smooth latch conduction factor s_cond in [~0, 1] with negligible OFF leakage (< 1e-12). */
        const Dual4 s_lo = d_smooth_floor(xs - 0.15, 0.0, 5.0e-3) / 0.85;
        const Dual4 s_hi = d_smooth_floor(xs - 1.0, 0.0, 5.0e-3) / 0.85;
        const Dual4 s_clamp = s_lo - s_hi;
        const Dual4 s_cond = s_clamp * s_clamp * s_clamp;

        /* 3. Anode-cathode conduction (unidirectional for SCR, symmetric for TRIAC). */
        const double rtm_eff = spec_.rtm_ohms / scale;
        const Dual4 v_fwd = d_smooth_floor(vak - spec_.vtm_volts, 0.0, 0.05);
        Dual4 i_on = v_fwd / rtm_eff;
        if (spec_.is_triac) {
            const Dual4 v_rev = d_smooth_floor(-vak - spec_.vtm_volts, 0.0, 0.05);
            i_on = i_on - (v_rev / rtm_eff);
        }

        const Dual4 i_rev_bv =
            spec_.is_triac
                ? Dual4::constant(0.0)
                : pn_breakdown_current(vak, spec_.vbr_volts, scale * 1.0e-3, 0.5);
        const Dual4 i_ak = s_cond * i_on + 1.0e-9 * vak + i_rev_bv;

        /* 4. Regenerative latch state ODE:
         *    k_scale * (x_s - s_target) + k_scale * tau * d(x_s)/dt = 0
         *    Latches ON when gate trigger >= IGT (with |Vak| > Vtm), when |Vak| > VBO (breakover),
         *    and remains latched while |I_ak| > I_H (holding current); turns off below I_H. */
        const Dual4 v_mag = spec_.is_triac ? (d_sqrt(vak * vak + 1.0e-4) - 0.01) : vak;
        const Dual4 fwd_enable = d_sigmoid(8.0 * (v_mag - 0.5 * spec_.vtm_volts));
        const Dual4 u_gate = 1.5 * i_trig_ratio * fwd_enable;
        const Dual4 u_breakover = 2.0 * d_smooth_floor(v_mag - spec_.vbo_volts, 0.0, 0.5);

        const double ih_eff = spec_.ih_amps * scale;
        const double ih_eps = 0.05 * ih_eff;
        const Dual4 i_hold_mag =
            spec_.is_triac
                ? (d_sqrt(i_ak * i_ak + ih_eps * ih_eps) - ih_eps)
                : d_smooth_floor(i_ak, 0.0, ih_eps);
        const Dual4 u_hold = i_hold_mag / ih_eff;

        const Dual4 s_target = d_sigmoid(6.0 * (u_gate + u_breakover + u_hold - 1.0));

        const Dual4 q_ak = (scale * spec_.cak_farads) * vak;
        const double tau = std::max(spec_.ton_s, 1.0e-9);
        const double k_latch_scale = std::max(ih_eff, 1.0e-3);

        std::array<Dual4, 4> f_terms{};
        std::array<Dual4, 4> q_terms{};
        f_terms[0] = i_ak;
        f_terms[1] = i_g;
        f_terms[2] = -(i_ak + i_g);

        q_terms[0] = q_ak;
        q_terms[1] = Dual4::constant(0.0);
        q_terms[2] = -q_ak;

        if (has_latch) {
            f_terms[3] = k_latch_scale * (xs - s_target);
            q_terms[3] = (k_latch_scale * tau) * xs;
        }
        return stamp_terminal_duals<4>(target, terms_, slots_, f_terms, q_terms);
    }

    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}

private:
    DeviceDescriptor desc_;
    std::array<std::optional<UnknownId>, 4> terms_;
    std::array<std::array<std::optional<SlotId>, 4>, 4> slots_;
    core::ThyristorSpec spec_;
};

}  // namespace

void record_mosfet_stencil(
    StencilCoords& coords,
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    std::optional<core::UnknownId> b,
    std::optional<core::UnknownId> di,
    std::optional<core::UnknownId> si) {
    record_dense_block<6>(coords, {d, g, s, b, di, si});
}

std::unique_ptr<dae::Device> create_mosfet_device(
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    std::optional<core::UnknownId> b,
    core::MosfetSpec spec,
    std::optional<core::UnknownId> di,
    std::optional<core::UnknownId> si) {
    return std::make_unique<MosfetDevice>(d, g, s, b, std::move(spec), di, si);
}

void record_bjt_stencil(
    StencilCoords& coords,
    std::optional<core::UnknownId> c,
    std::optional<core::UnknownId> b,
    std::optional<core::UnknownId> e,
    std::optional<core::UnknownId> s,
    std::optional<core::UnknownId> ci,
    std::optional<core::UnknownId> bi,
    std::optional<core::UnknownId> ei) {
    record_dense_block<7>(coords, {c, b, e, s, ci, bi, ei});
}

std::unique_ptr<dae::Device> create_bjt_device(
    std::optional<core::UnknownId> c,
    std::optional<core::UnknownId> b,
    std::optional<core::UnknownId> e,
    core::BjtSpec spec,
    std::optional<core::UnknownId> s,
    std::optional<core::UnknownId> ci,
    std::optional<core::UnknownId> bi,
    std::optional<core::UnknownId> ei) {
    return std::make_unique<BjtDevice>(c, b, e, std::move(spec), s, ci, bi, ei);
}

void record_jfet_stencil(
    StencilCoords& coords,
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    std::optional<core::UnknownId> di,
    std::optional<core::UnknownId> si) {
    record_dense_block<5>(coords, {d, g, s, di, si});
}

std::unique_ptr<dae::Device> create_jfet_device(
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    core::JfetSpec spec,
    std::optional<core::UnknownId> di,
    std::optional<core::UnknownId> si) {
    return std::make_unique<JfetDevice>(d, g, s, std::move(spec), di, si);
}

void record_igbt_stencil(
    StencilCoords& coords,
    std::optional<core::UnknownId> c,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> e,
    std::optional<core::UnknownId> q_node) {
    record_dense_block<4>(coords, {c, g, e, q_node});
}

std::unique_ptr<dae::Device> create_igbt_device(
    std::optional<core::UnknownId> c,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> e,
    core::IgbtSpec spec,
    std::optional<core::UnknownId> q_node) {
    return std::make_unique<IgbtDevice>(c, g, e, std::move(spec), q_node);
}

void record_thyristor_stencil(
    StencilCoords& coords,
    std::optional<core::UnknownId> a,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> k,
    std::optional<core::UnknownId> latch_node) {
    record_dense_block<4>(coords, {a, g, k, latch_node});
}

std::unique_ptr<dae::Device> create_thyristor_device(
    std::optional<core::UnknownId> a,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> k,
    core::ThyristorSpec spec,
    std::optional<core::UnknownId> latch_node) {
    return std::make_unique<ThyristorDevice>(a, g, k, std::move(spec), latch_node);
}

void record_vdmos_stencil(
    StencilCoords& coords,
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    std::optional<core::UnknownId> di,
    std::optional<core::UnknownId> gi,
    std::optional<core::UnknownId> si) {
    record_dense_block<6>(coords, {d, g, s, di, gi, si});
}

std::unique_ptr<dae::Device> create_vdmos_device(
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    core::VdmosSpec spec,
    std::optional<core::UnknownId> di,
    std::optional<core::UnknownId> gi,
    std::optional<core::UnknownId> si) {
    return std::make_unique<VdmosDevice>(d, g, s, std::move(spec), di, gi, si);
}

void record_mesfet_stencil(
    StencilCoords& coords,
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    std::optional<core::UnknownId> di,
    std::optional<core::UnknownId> si) {
    record_dense_block<5>(coords, {d, g, s, di, si});
}

std::unique_ptr<dae::Device> create_mesfet_device(
    std::optional<core::UnknownId> d,
    std::optional<core::UnknownId> g,
    std::optional<core::UnknownId> s,
    core::MesfetSpec spec,
    std::optional<core::UnknownId> di,
    std::optional<core::UnknownId> si) {
    return std::make_unique<MesfetDevice>(d, g, s, std::move(spec), di, si);
}

}  // namespace spice::devices
