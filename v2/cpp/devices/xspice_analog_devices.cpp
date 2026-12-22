#include "devices/xspice_analog_devices.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <queue>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <csignal>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace spice::devices {

namespace {

using core::Diagnostic;
using core::SlotId;
using core::StatusCode;
using core::UnknownId;
using core::XspiceAnalogKind;
using core::XspiceAnalogSpec;
using core::CscPattern;
using dae::AnalysisMode;
using dae::Device;
using dae::DeviceDescriptor;
using dae::EvalContext;
using dae::StampTarget;

using CoordList = std::vector<std::pair<std::uint32_t, std::uint32_t>>;

constexpr double kSpeedOfLightMps = 299792458.0;
constexpr double kDbToNeper = 0.057564627324851146; /* ln(10) / 40 */

double node_v(std::span<const double> x, std::optional<UnknownId> u) noexcept {
    return u.has_value() ? x[u->value] : 0.0;
}

void add_coord(CoordList& coords, std::optional<UnknownId> r, std::optional<UnknownId> c) {
    if (r.has_value() && c.has_value()) {
        coords.emplace_back(r->value, c->value);
    }
}

void add_coord(CoordList& coords, std::optional<UnknownId> r, UnknownId c) {
    if (r.has_value()) coords.emplace_back(r->value, c.value);
}

void add_coord(CoordList& coords, UnknownId r, std::optional<UnknownId> c) {
    if (c.has_value()) coords.emplace_back(r.value, c->value);
}

void add_coord(CoordList& coords, UnknownId r, UnknownId c) {
    coords.emplace_back(r.value, c.value);
}

bool bind_opt(const CscPattern& pat, std::optional<UnknownId> r, std::optional<UnknownId> c, std::optional<SlotId>& out) {
    out.reset();
    if (!r.has_value() || !c.has_value()) return true;
    SlotId s{};
    if (!pat.find_slot(r->value, c->value, s)) return false;
    out = s;
    return true;
}

bool bind_rc(const CscPattern& pat, UnknownId r, UnknownId c, std::optional<SlotId>& out) {
    out.reset();
    SlotId s{};
    if (!pat.find_slot(r.value, c.value, s)) return false;
    out = s;
    return true;
}

bool stamp_f(StampTarget& t, std::optional<UnknownId> r, double v) noexcept {
    return !r.has_value() || t.add_f(*r, v);
}

bool stamp_df(StampTarget& t, std::optional<SlotId> s, double v) noexcept {
    return !s.has_value() || t.add_df(*s, v);
}

double get_num(const XspiceAnalogSpec& spec, const char* key, double fallback) noexcept {
    const auto it = spec.num_params.find(key);
    return (it != spec.num_params.end()) ? it->second : fallback;
}

bool get_bool(const XspiceAnalogSpec& spec, const char* key, bool fallback) noexcept {
    const auto it = spec.bool_params.find(key);
    return (it != spec.bool_params.end()) ? it->second : fallback;
}

std::string get_str(const XspiceAnalogSpec& spec, const char* key, const char* fallback) {
    const auto it = spec.str_params.find(key);
    return (it != spec.str_params.end()) ? it->second : std::string(fallback);
}

const std::vector<double>* get_arr(const XspiceAnalogSpec& spec, const char* key) noexcept {
    const auto it = spec.arr_params.find(key);
    return (it != spec.arr_params.end()) ? &it->second : nullptr;
}

/* Smooth quadratic corner approximating min(x, x_c) over [x_c - d, x_c + d]. */
void smooth_upper_corner(double x, double x_c, double d, double& y, double& dy_dx, double& dy_dxc) noexcept {
    if (d <= 0.0) {
        if (x <= x_c) {
            y = x; dy_dx = 1.0; dy_dxc = 0.0;
        } else {
            y = x_c; dy_dx = 0.0; dy_dxc = 1.0;
        }
        return;
    }
    if (x <= x_c - d) {
        y = x; dy_dx = 1.0; dy_dxc = 0.0;
    } else if (x >= x_c + d) {
        y = x_c; dy_dx = 0.0; dy_dxc = 1.0;
    } else {
        const double t = x - (x_c - d);
        y = x - (t * t) / (4.0 * d);
        const double u = t / (2.0 * d);
        dy_dx = 1.0 - u;
        dy_dxc = u;
    }
}

/* Smooth quadratic corner approximating max(x, x_c) over [x_c - d, x_c + d]. */
void smooth_lower_corner(double x, double x_c, double d, double& y, double& dy_dx, double& dy_dxc) noexcept {
    if (d <= 0.0) {
        if (x >= x_c) {
            y = x; dy_dx = 1.0; dy_dxc = 0.0;
        } else {
            y = x_c; dy_dx = 0.0; dy_dxc = 1.0;
        }
        return;
    }
    if (x >= x_c + d) {
        y = x; dy_dx = 1.0; dy_dxc = 0.0;
    } else if (x <= x_c - d) {
        y = x_c; dy_dx = 0.0; dy_dxc = 1.0;
    } else {
        const double t = (x_c + d) - x;
        y = x + (t * t) / (4.0 * d);
        const double u = t / (2.0 * d);
        dy_dx = 1.0 - u;
        dy_dxc = u;
    }
}

/* Smooth quadratic ramp from 0 at u<=0 to 1 at u>=1 (matches XSPICE smooth transition). */
double smooth_step_quad(double u) noexcept {
    if (u <= 0.0) return 0.0;
    if (u >= 1.0) return 1.0;
    if (u <= 0.5) return 2.0 * u * u;
    const double v = 1.0 - u;
    return 1.0 - 2.0 * v * v;
}

/* Smooth ReLU (slope 0 -> 1 over [-d, +d]) for PWL corner rounding. */
double smooth_relu(double u, double d) noexcept {
    if (d <= 0.0) return (u > 0.0) ? u : 0.0;
    if (u <= -d) return 0.0;
    if (u >= d) return u;
    const double t = u + d;
    return (t * t) / (4.0 * d);
}

void write_ac_slot(
    std::span<std::complex<double>> a_vals,
    std::span<const std::size_t> slot_remap,
    std::optional<SlotId> s,
    std::complex<double> val) noexcept {
    if (!s.has_value()) return;
    const std::size_t idx = slot_remap.empty() ? s->value : slot_remap[s->value];
    if (idx < a_vals.size()) a_vals[idx] = val;
}

/* Base class for XSPICE models requiring frequency-dependent complex AC matrix stamping. */
class XspiceAcOverridableDevice : public Device {
public:
    virtual void overwrite_ac_matrix(
        double omega,
        std::span<std::complex<double>> a_vals,
        std::span<const std::size_t> slot_remap) const noexcept = 0;
};

/* Helper for linear interpolation over committed transient samples. */
template <std::size_t N>
struct TimeHistSample {
    double t{0.0};
    std::array<double, N> v{};
};

template <std::size_t N>
std::array<double, N> sample_history_linear(
    const std::vector<TimeHistSample<N>>& hist,
    double target_t) noexcept {
    if (hist.empty()) return {};
    if (target_t <= hist.front().t) return hist.front().v;
    if (target_t >= hist.back().t) return hist.back().v;
    auto it = std::lower_bound(
        hist.begin(), hist.end(), target_t,
        [](const TimeHistSample<N>& s, double t) { return s.t < t; });
    if (it == hist.begin()) return hist.front().v;
    if (it == hist.end()) return hist.back().v;
    const auto& s1 = *it;
    const auto& s0 = *(it - 1);
    const double dt = s1.t - s0.t;
    const double a = (dt > 0.0) ? std::clamp((target_t - s0.t) / dt, 0.0, 1.0) : 0.0;
    std::array<double, N> out{};
    for (std::size_t k = 0; k < N; ++k) out[k] = s0.v[k] + a * (s1.v[k] - s0.v[k]);
    return out;
}

/* Record dense Jacobian block over a small list of optional unknowns. */
template <std::size_t K>
void record_block(CoordList& coords, const std::array<std::optional<UnknownId>, K>& u) {
    for (std::size_t r = 0; r < K; ++r) {
        for (std::size_t c = 0; c < K; ++c) add_coord(coords, u[r], u[c]);
    }
}

template <std::size_t K>
bool bind_block(
    const CscPattern& pat,
    const std::array<std::optional<UnknownId>, K>& u,
    std::array<std::array<std::optional<SlotId>, K>, K>& s) {
    for (std::size_t r = 0; r < K; ++r) {
        for (std::size_t c = 0; c < K; ++c) {
            if (!bind_opt(pat, u[r], u[c], s[r][c])) return false;
        }
    }
    return true;
}

/* 1. Potentiometer (bot, wiper, top) */
class PotentiometerDevice final : public Device {
public:
    PotentiometerDevice(std::span<const std::optional<UnknownId>> p, const XspiceAnalogSpec& spec, CoordList& coords)
        : u_{p[0], p[1], p[2]} {
        const double r = std::max(1.0e-6, get_num(spec, "r", 10000.0));
        const double pos = std::clamp(get_num(spec, "position", 0.5), 0.0, 1.0);
        const bool is_log = get_bool(spec, "log", false);
        const double lm = get_num(spec, "log_multiplier", 10.0);
        const double frac = is_log ? std::clamp(std::pow(10.0, -lm * pos), 0.0, 1.0) : pos;
        g_bot_ = 1.0 / std::max(1.0e-6, frac * r);
        g_top_ = 1.0 / std::max(1.0e-6, (1.0 - frac) * r);
        record_block<3>(coords, u_);
        desc_.kind_id = "xspice.potentiometer";
        desc_.display_name = "XSPICE Potentiometer";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return bind_block<3>(pat, u_, s_) ? Diagnostic::success()
                                          : Diagnostic::error(StatusCode::InvalidArgument, "missing potentiometer slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double vb = node_v(ctx.x, u_[0]);
        const double vw = node_v(ctx.x, u_[1]);
        const double vt = node_v(ctx.x, u_[2]);
        const double ib = g_bot_ * (vw - vb);
        const double it = g_top_ * (vt - vw);
        if (!stamp_f(t, u_[0], -ib) || !stamp_f(t, u_[1], ib - it) || !stamp_f(t, u_[2], it) ||
            !stamp_df(t, s_[0][0], g_bot_) || !stamp_df(t, s_[0][1], -g_bot_) ||
            !stamp_df(t, s_[1][0], -g_bot_) || !stamp_df(t, s_[1][1], g_bot_ + g_top_) || !stamp_df(t, s_[1][2], -g_top_) ||
            !stamp_df(t, s_[2][1], -g_top_) || !stamp_df(t, s_[2][2], g_top_)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "potentiometer stamp failed");
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::array<std::optional<UnknownId>, 3> u_;
    std::array<std::array<std::optional<SlotId>, 3>, 3> s_{};
    double g_bot_{0.0}, g_top_{0.0};
};

/* 2. Pswitch (cp, cn, p, n) */
class PswitchDevice final : public Device {
public:
    PswitchDevice(std::span<const std::optional<UnknownId>> p, const XspiceAnalogSpec& spec, CoordList& coords)
        : u_{p[0], p[1], p[2], p[3]},
          cntl_off_(get_num(spec, "cntl_off", 0.0)),
          cntl_on_(get_num(spec, "cntl_on", 1.0)),
          r_on_(std::max(1.0e-9, get_num(spec, "r_on", 1.0))),
          r_off_(std::max(1.0e-9, get_num(spec, "r_off", 1.0e6))),
          g_cntl_(get_num(spec, "r_cntl_in", 1.0e9) > 0.0 ? (1.0 / get_num(spec, "r_cntl_in", 1.0e9)) : 0.0),
          is_log_(get_bool(spec, "log", false)) {
        record_block<4>(coords, u_);
        desc_.kind_id = "xspice.pswitch";
        desc_.display_name = "XSPICE Controlled Switch";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return bind_block<4>(pat, u_, s_) ? Diagnostic::success()
                                          : Diagnostic::error(StatusCode::InvalidArgument, "missing pswitch slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double vc = node_v(ctx.x, u_[0]) - node_v(ctx.x, u_[1]);
        const double vd = node_v(ctx.x, u_[2]) - node_v(ctx.x, u_[3]);
        const double i_in = g_cntl_ * vc;

        const double span = cntl_on_ - cntl_off_;
        double u = 0.0;
        double du_dvc = 0.0;
        if (std::abs(span) < 1.0e-12) {
            u = (vc >= cntl_on_) ? 1.0 : 0.0;
        } else {
            const double u_raw = (vc - cntl_off_) / span;
            u = std::clamp(u_raw, 0.0, 1.0);
            if (u_raw > 0.0 && u_raw < 1.0) du_dvc = 1.0 / span;
        }

        double r = r_off_;
        double dr_dvc = 0.0;
        if (is_log_) {
            const double s = u * u * (3.0 - 2.0 * u);
            const double ds_dvc = 6.0 * u * (1.0 - u) * du_dvc;
            const double l0 = std::log(r_off_);
            const double l1 = std::log(r_on_);
            r = std::exp(l0 + s * (l1 - l0));
            dr_dvc = r * (l1 - l0) * ds_dvc;
        } else {
            r = r_off_ + u * (r_on_ - r_off_);
            dr_dvc = (r_on_ - r_off_) * du_dvc;
        }
        const double g = 1.0 / r;
        const double i = g * vd;
        const double di_dvc = -vd * g * g * dr_dvc;

        if (!stamp_f(t, u_[0], i_in) || !stamp_f(t, u_[1], -i_in) ||
            !stamp_f(t, u_[2], i) || !stamp_f(t, u_[3], -i) ||
            !stamp_df(t, s_[0][0], g_cntl_) || !stamp_df(t, s_[0][1], -g_cntl_) ||
            !stamp_df(t, s_[1][0], -g_cntl_) || !stamp_df(t, s_[1][1], g_cntl_) ||
            !stamp_df(t, s_[2][2], g) || !stamp_df(t, s_[2][3], -g) ||
            !stamp_df(t, s_[3][2], -g) || !stamp_df(t, s_[3][3], g) ||
            !stamp_df(t, s_[2][0], di_dvc) || !stamp_df(t, s_[2][1], -di_dvc) ||
            !stamp_df(t, s_[3][0], -di_dvc) || !stamp_df(t, s_[3][1], di_dvc)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "pswitch stamp failed");
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::array<std::optional<UnknownId>, 4> u_;
    std::array<std::array<std::optional<SlotId>, 4>, 4> s_{};
    double cntl_off_{0.0}, cntl_on_{1.0}, r_on_{1.0}, r_off_{1.0e6}, g_cntl_{1.0e-9};
    bool is_log_{false};
};

/* 3. Climit (in, hi, lo, out; 1 branch unknown) */
class ClimitDevice final : public Device {
public:
    ClimitDevice(std::span<const std::optional<UnknownId>> p, UnknownId br, const XspiceAnalogSpec& spec, CoordList& coords)
        : u_{p[0], p[1], p[2], p[3], br},
          in_offset_(get_num(spec, "in_offset", 0.0)),
          gain_(get_num(spec, "gain", 1.0)),
          upper_delta_(get_num(spec, "upper_delta", 0.0)),
          lower_delta_(get_num(spec, "lower_delta", 0.0)),
          limit_range_(get_num(spec, "limit_range", 1.0e-6)),
          fraction_(get_bool(spec, "fraction", false)) {
        add_coord(coords, u_[3], br);
        for (std::size_t c = 0; c < 4u; ++c) add_coord(coords, br, u_[c]);
        desc_.kind_id = "xspice.climit";
        desc_.display_name = "XSPICE Controlled Limiter";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        bool ok = bind_opt(pat, u_[3], u_[4], s_out_br_);
        for (std::size_t c = 0; c < 4u; ++c) ok = ok && bind_opt(pat, u_[4], u_[c], s_br_[c]);
        return ok ? Diagnostic::success() : Diagnostic::error(StatusCode::InvalidArgument, "missing climit slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double v_in = node_v(ctx.x, u_[0]);
        const double v_hi = node_v(ctx.x, u_[1]);
        const double v_lo = node_v(ctx.x, u_[2]);
        const double v_out = node_v(ctx.x, u_[3]);
        const double i_br = ctx.x[u_[4]->value];

        const double x = gain_ * (v_in + in_offset_);
        const double u_lim = v_hi - upper_delta_;
        const double l_lim = v_lo + lower_delta_;
        const double d = std::max(1.0e-12, fraction_ ? (limit_range_ * (u_lim - l_lim)) : limit_range_);

        double y1 = 0.0, dy1_dx = 0.0, dy1_du = 0.0;
        smooth_upper_corner(x, u_lim, d, y1, dy1_dx, dy1_du);
        double y = 0.0, dy_dy1 = 0.0, dy_dl = 0.0;
        smooth_lower_corner(y1, l_lim, d, y, dy_dy1, dy_dl);

        const double dy_din = dy_dy1 * dy1_dx * gain_;
        const double dy_dhi = dy_dy1 * dy1_du;
        const double dy_dlo = dy_dl;

        if (!stamp_f(t, u_[3], i_br) || !stamp_df(t, s_out_br_, 1.0) ||
            !t.add_f(*u_[4], v_out - y) ||
            !stamp_df(t, s_br_[0], -dy_din) || !stamp_df(t, s_br_[1], -dy_dhi) ||
            !stamp_df(t, s_br_[2], -dy_dlo) || !stamp_df(t, s_br_[3], 1.0)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "climit stamp failed");
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::array<std::optional<UnknownId>, 5> u_;
    std::optional<SlotId> s_out_br_;
    std::array<std::optional<SlotId>, 4> s_br_{};
    double in_offset_{0.0}, gain_{1.0}, upper_delta_{0.0}, lower_delta_{0.0}, limit_range_{1.0e-6};
    bool fraction_{false};
};

/* 4. Ilimit (in, pos, neg, out; KCL current-limited output with supply currents) */
class IlimitDevice final : public Device {
public:
    IlimitDevice(std::span<const std::optional<UnknownId>> p, const XspiceAnalogSpec& spec, CoordList& coords)
        : u_{p[0], p[1], p[2], p[3]},
          in_offset_(get_num(spec, "in_offset", 0.0)),
          gain_(get_num(spec, "gain", 1.0)),
          r_out_source_(std::max(1.0e-6, get_num(spec, "r_out_source", 1.0))),
          r_out_sink_(std::max(1.0e-6, get_num(spec, "r_out_sink", 1.0))),
          i_limit_source_(std::max(1.0e-12, get_num(spec, "i_limit_source", 1.0))),
          i_limit_sink_(std::max(1.0e-12, get_num(spec, "i_limit_sink", 1.0))),
          v_pwr_range_(std::max(1.0e-9, get_num(spec, "v_pwr_range", 1.0e-6))),
          i_source_range_(std::max(1.0e-12, get_num(spec, "i_source_range", 1.0e-6))),
          i_sink_range_(std::max(1.0e-12, get_num(spec, "i_sink_range", 1.0e-6))),
          r_out_domain_(std::max(1.0e-9, get_num(spec, "r_out_domain", 1.0e-6))) {
        record_block<4>(coords, u_);
        desc_.kind_id = "xspice.ilimit";
        desc_.display_name = "XSPICE Current Limiter";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return bind_block<4>(pat, u_, s_) ? Diagnostic::success()
                                          : Diagnostic::error(StatusCode::InvalidArgument, "missing ilimit slot");
    }
    void eval_currents(const std::array<double, 4>& v, std::array<double, 4>& f) const noexcept {
        double v_eq = gain_ * (v[0] + in_offset_);
        double dummy1 = 0.0, dummy2 = 0.0;
        smooth_upper_corner(v_eq, v[1], v_pwr_range_, v_eq, dummy1, dummy2);
        smooth_lower_corner(v_eq, v[2], v_pwr_range_, v_eq, dummy1, dummy2);

        const double dv = v_eq - v[3];
        const double u_r = (dv + r_out_domain_) / (2.0 * r_out_domain_);
        const double r_out = r_out_sink_ + (r_out_source_ - r_out_sink_) * smooth_step_quad(u_r);
        double i_out = dv / r_out;
        smooth_upper_corner(i_out, i_limit_source_, i_source_range_, i_out, dummy1, dummy2);
        smooth_lower_corner(i_out, -i_limit_sink_, i_sink_range_, i_out, dummy1, dummy2);

        auto supply_split = [](double val, double d_rng) noexcept -> double {
            if (val <= 0.0) return 0.0;
            if (val >= 2.0 * d_rng) return val;
            return (val * val) / (4.0 * d_rng);
        };
        const double i_pos = supply_split(i_out, i_source_range_);
        const double i_neg = supply_split(-i_out, i_sink_range_);
        f[0] = 0.0;
        f[1] = i_pos;   /* current drawn from pos supply node */
        f[2] = -i_neg;  /* current returned into neg supply node */
        f[3] = -i_out;  /* current driven out into output node */
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        std::array<double, 4> v{
            node_v(ctx.x, u_[0]), node_v(ctx.x, u_[1]), node_v(ctx.x, u_[2]), node_v(ctx.x, u_[3])};
        std::array<double, 4> f0{};
        eval_currents(v, f0);
        for (std::size_t r = 0; r < 4u; ++r) {
            if (!stamp_f(t, u_[r], f0[r])) return Diagnostic::error(StatusCode::NumericalFailure, "ilimit f stamp failed");
        }
        constexpr double h = 1.0e-7;
        for (std::size_t c = 0; c < 4u; ++c) {
            if (!u_[c].has_value()) continue;
            auto vp = v; vp[c] += h;
            auto vm = v; vm[c] -= h;
            std::array<double, 4> fp{}, fm{};
            eval_currents(vp, fp);
            eval_currents(vm, fm);
            for (std::size_t r = 0; r < 4u; ++r) {
                const double df = (fp[r] - fm[r]) / (2.0 * h);
                if (!stamp_df(t, s_[r][c], df)) return Diagnostic::error(StatusCode::NumericalFailure, "ilimit J stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::array<std::optional<UnknownId>, 4> u_;
    std::array<std::array<std::optional<SlotId>, 4>, 4> s_{};
    double in_offset_{0.0}, gain_{1.0};
    double r_out_source_{1.0}, r_out_sink_{1.0};
    double i_limit_source_{1.0}, i_limit_sink_{1.0};
    double v_pwr_range_{1.0e-6}, i_source_range_{1.0e-6}, i_sink_range_{1.0e-6}, r_out_domain_{1.0e-6};
};

/* 5. Sidiode (p, n) */
class SidiodeDevice final : public Device {
public:
    SidiodeDevice(std::span<const std::optional<UnknownId>> p, const XspiceAnalogSpec& spec, CoordList& coords)
        : u_{p[0], p[1]},
          g_on_(1.0 / std::max(1.0e-9, get_num(spec, "ron", 1.0))),
          g_off_(1.0 / std::max(1.0e-9, get_num(spec, "roff", 1.0e6))),
          g_rev_(1.0 / std::max(1.0e-9, get_num(spec, "rrev", get_num(spec, "ron", 1.0)))),
          vfwd_(get_num(spec, "vfwd", 0.0)),
          vrev_(get_num(spec, "vrev", 1.0e30)),
          ilimit_(get_num(spec, "ilimit", 0.0)),
          revilimit_(get_num(spec, "revilimit", 0.0)),
          eps_(std::max(0.0, get_num(spec, "epsilon", 0.0))),
          reveps_(std::max(0.0, get_num(spec, "revepsilon", 0.0))) {
        record_block<2>(coords, u_);
        desc_.kind_id = "xspice.sidiode";
        desc_.display_name = "XSPICE Simple Diode";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return bind_block<2>(pat, u_, s_) ? Diagnostic::success()
                                          : Diagnostic::error(StatusCode::InvalidArgument, "missing sidiode slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double v = node_v(ctx.x, u_[0]) - node_v(ctx.x, u_[1]);
        double i = 0.0;
        double g = g_off_;
        if (v >= vfwd_) {
            if (eps_ > 0.0 && v < vfwd_ + eps_) {
                const double dv = v - vfwd_;
                const double slope = (g_on_ - g_off_) / eps_;
                i = g_off_ * v + 0.5 * slope * dv * dv;
                g = g_off_ + slope * dv;
            } else if (ilimit_ > 0.0) {
                const double v_knee = vfwd_ + eps_;
                const double i_d = g_off_ * v_knee + 0.5 * (g_on_ - g_off_) * eps_;
                const double b2 = g_on_ / ilimit_;
                const double arg = b2 * (v - v_knee);
                const double ac = std::clamp(arg, -30.0, 30.0);
                const double th = std::tanh(ac);
                const double sec2 = (std::abs(arg) > 30.0) ? 0.0 : (1.0 - th * th);
                i = i_d + (ilimit_ - i_d) * th;
                g = (ilimit_ - i_d) * b2 * sec2;
            } else {
                i = g_off_ * vfwd_ + g_on_ * (v - vfwd_);
                g = g_on_;
            }
        } else if (v <= -vrev_) {
            const double vn = -v;
            if (reveps_ > 0.0 && vn < vrev_ + reveps_) {
                const double dv = vn - vrev_;
                const double slope = (g_rev_ - g_off_) / reveps_;
                i = -(g_off_ * vn + 0.5 * slope * dv * dv);
                g = g_off_ + slope * dv;
            } else if (revilimit_ > 0.0) {
                const double v_knee = vrev_ + reveps_;
                const double i_rd = g_off_ * v_knee + 0.5 * (g_rev_ - g_off_) * reveps_;
                const double b2 = g_rev_ / revilimit_;
                const double arg = b2 * (vn - v_knee);
                const double ac = std::clamp(arg, -30.0, 30.0);
                const double th = std::tanh(ac);
                const double sec2 = (std::abs(arg) > 30.0) ? 0.0 : (1.0 - th * th);
                i = -(i_rd + (revilimit_ - i_rd) * th);
                g = (revilimit_ - i_rd) * b2 * sec2;
            } else {
                i = -(g_off_ * vrev_ + g_rev_ * (vn - vrev_));
                g = g_rev_;
            }
        } else {
            i = g_off_ * v;
            g = g_off_;
        }
        if (!stamp_f(t, u_[0], i) || !stamp_f(t, u_[1], -i) ||
            !stamp_df(t, s_[0][0], g) || !stamp_df(t, s_[0][1], -g) ||
            !stamp_df(t, s_[1][0], -g) || !stamp_df(t, s_[1][1], g)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "sidiode stamp failed");
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::array<std::optional<UnknownId>, 2> u_;
    std::array<std::array<std::optional<SlotId>, 2>, 2> s_{};
    double g_on_, g_off_, g_rev_, vfwd_, vrev_, ilimit_, revilimit_, eps_, reveps_;
};

/* 6. Spice2Poly (in_0_p, in_0_n, ..., out_p, out_n; 1 branch unknown) */
class Spice2PolyDevice final : public Device {
public:
    Spice2PolyDevice(std::span<const std::optional<UnknownId>> p, UnknownId br, const XspiceAnalogSpec& spec, CoordList& coords)
        : out_p_(p[p.size() - 2u]), out_n_(p[p.size() - 1u]), br_(br), m_(get_num(spec, "m", 1.0)) {
        const std::size_t n_in = (p.size() >= 2u) ? ((p.size() - 2u) / 2u) : 0u;
        in_p_.reserve(n_in);
        in_n_.reserve(n_in);
        for (std::size_t k = 0; k < n_in; ++k) {
            in_p_.push_back(p[2u * k]);
            in_n_.push_back(p[2u * k + 1u]);
            add_coord(coords, br_, in_p_.back());
            add_coord(coords, br_, in_n_.back());
        }
        if (const auto* c = get_arr(spec, "coef")) coef_ = *c;
        build_exponents(n_in);
        add_coord(coords, out_p_, br_);
        add_coord(coords, out_n_, br_);
        add_coord(coords, br_, out_p_);
        add_coord(coords, br_, out_n_);
        desc_.kind_id = "xspice.spice2poly";
        desc_.display_name = "XSPICE SPICE2POLY";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        bool ok = bind_opt(pat, out_p_, br_, s_op_br_) && bind_opt(pat, out_n_, br_, s_on_br_) &&
                  bind_opt(pat, br_, out_p_, s_br_op_) && bind_opt(pat, br_, out_n_, s_br_on_);
        s_br_ip_.resize(in_p_.size());
        s_br_in_.resize(in_n_.size());
        for (std::size_t k = 0; k < in_p_.size(); ++k) {
            ok = ok && bind_opt(pat, br_, in_p_[k], s_br_ip_[k]) && bind_opt(pat, br_, in_n_[k], s_br_in_[k]);
        }
        return ok ? Diagnostic::success() : Diagnostic::error(StatusCode::InvalidArgument, "missing spice2poly slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const std::size_t n_in = in_p_.size();
        std::vector<double> x(n_in, 0.0);
        for (std::size_t k = 0; k < n_in; ++k) x[k] = node_v(ctx.x, in_p_[k]) - node_v(ctx.x, in_n_[k]);

        double val = 0.0;
        std::vector<double> grad(n_in, 0.0);
        for (std::size_t ti = 0; ti < coef_.size() && ti < terms_.size(); ++ti) {
            const double c = m_ * coef_[ti];
            const auto& term = terms_[ti];
            double prod = 1.0;
            for (std::size_t idx : term) prod *= x[idx];
            val += c * prod;
            for (std::size_t pos = 0; pos < term.size(); ++pos) {
                double p_other = 1.0;
                for (std::size_t q = 0; q < term.size(); ++q) {
                    if (q != pos) p_other *= x[term[q]];
                }
                grad[term[pos]] += c * p_other;
            }
        }
        const double i_br = ctx.x[br_.value];
        const double v_out = node_v(ctx.x, out_p_) - node_v(ctx.x, out_n_);
        if (!stamp_f(t, out_p_, i_br) || !stamp_f(t, out_n_, -i_br) ||
            !stamp_df(t, s_op_br_, 1.0) || !stamp_df(t, s_on_br_, -1.0) ||
            !t.add_f(br_, v_out - val) ||
            !stamp_df(t, s_br_op_, 1.0) || !stamp_df(t, s_br_on_, -1.0)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "spice2poly stamp failed");
        }
        for (std::size_t k = 0; k < n_in; ++k) {
            if (!stamp_df(t, s_br_ip_[k], -grad[k]) || !stamp_df(t, s_br_in_[k], grad[k])) {
                return Diagnostic::error(StatusCode::NumericalFailure, "spice2poly grad stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    void build_exponents(std::size_t n_in) {
        terms_.clear();
        terms_.push_back({}); /* degree 0 */
        if (n_in == 0u) return;
        std::vector<std::size_t> cur;
        auto gen = [&](auto&& self, std::size_t rem, std::size_t start_var) -> void {
            if (rem == 0u) {
                terms_.push_back(cur);
                return;
            }
            for (std::size_t v = start_var; v < n_in; ++v) {
                cur.push_back(v);
                self(self, rem - 1u, v);
                cur.pop_back();
            }
        };
        for (std::size_t deg = 1u; terms_.size() < coef_.size() && deg <= 12u; ++deg) {
            gen(gen, deg, 0u);
        }
    }
    DeviceDescriptor desc_;
    std::vector<std::optional<UnknownId>> in_p_, in_n_;
    std::optional<UnknownId> out_p_, out_n_;
    UnknownId br_;
    double m_{1.0};
    std::vector<double> coef_;
    std::vector<std::vector<std::size_t>> terms_;
    std::optional<SlotId> s_op_br_, s_on_br_, s_br_op_, s_br_on_;
    std::vector<std::optional<SlotId>> s_br_ip_, s_br_in_;
};

/* 7. MultiInputPwl (in_0_p, in_0_n, ..., out_p, out_n; 1 branch unknown) */
class MultiInputPwlDevice final : public Device {
public:
    MultiInputPwlDevice(std::span<const std::optional<UnknownId>> p, UnknownId br, const XspiceAnalogSpec& spec, CoordList& coords)
        : out_p_(p[p.size() - 2u]), out_n_(p[p.size() - 1u]), br_(br), mode_(get_str(spec, "model", "and")) {
        const std::size_t n_in = (p.size() >= 2u) ? ((p.size() - 2u) / 2u) : 0u;
        for (std::size_t k = 0; k < n_in; ++k) {
            in_p_.push_back(p[2u * k]);
            in_n_.push_back(p[2u * k + 1u]);
            add_coord(coords, br_, in_p_.back());
            add_coord(coords, br_, in_n_.back());
        }
        if (const auto* xa = get_arr(spec, "x")) x_ = *xa;
        if (const auto* ya = get_arr(spec, "y")) y_ = *ya;
        add_coord(coords, out_p_, br_);
        add_coord(coords, out_n_, br_);
        add_coord(coords, br_, out_p_);
        add_coord(coords, br_, out_n_);
        desc_.kind_id = "xspice.multi_input_pwl";
        desc_.display_name = "XSPICE Multi-Input PWL";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        bool ok = bind_opt(pat, out_p_, br_, s_op_br_) && bind_opt(pat, out_n_, br_, s_on_br_) &&
                  bind_opt(pat, br_, out_p_, s_br_op_) && bind_opt(pat, br_, out_n_, s_br_on_);
        s_br_ip_.resize(in_p_.size());
        s_br_in_.resize(in_n_.size());
        for (std::size_t k = 0; k < in_p_.size(); ++k) {
            ok = ok && bind_opt(pat, br_, in_p_[k], s_br_ip_[k]) && bind_opt(pat, br_, in_n_[k], s_br_in_[k]);
        }
        return ok ? Diagnostic::success() : Diagnostic::error(StatusCode::InvalidArgument, "missing multi_input_pwl slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const std::size_t n_in = in_p_.size();
        std::size_t sel = 0u;
        double x_ctrl = (n_in > 0u) ? (node_v(ctx.x, in_p_[0]) - node_v(ctx.x, in_n_[0])) : 0.0;
        const bool want_max = (mode_ == "or" || mode_ == "nor");
        const bool invert = (mode_ == "nand" || mode_ == "nor");
        for (std::size_t k = 1u; k < n_in; ++k) {
            const double vk = node_v(ctx.x, in_p_[k]) - node_v(ctx.x, in_n_[k]);
            if (want_max ? (vk > x_ctrl) : (vk < x_ctrl)) {
                x_ctrl = vk;
                sel = k;
            }
        }
        double y_out = 0.0;
        double slope = 0.0;
        if (!x_.empty() && x_.size() == y_.size()) {
            const std::size_t n = x_.size();
            if (invert) {
                /* Match ngspice multi_input_pwl reverse table step lookup for NAND/NOR. */
                if (x_ctrl <= x_.front()) {
                    y_out = y_.back();
                } else if (x_ctrl >= x_.back()) {
                    y_out = y_.front();
                } else {
                    std::size_t seg = 0u;
                    while (seg + 1u < n && x_ctrl >= x_[seg + 1u]) ++seg;
                    const std::size_t rev_idx = (n >= 2u + seg) ? (n - 2u - seg) : 0u;
                    y_out = y_[rev_idx];
                }
            } else {
                if (x_ctrl <= x_.front()) {
                    y_out = y_.front();
                } else if (x_ctrl >= x_.back()) {
                    y_out = y_.back();
                } else {
                    std::size_t seg = 0u;
                    while (seg + 1u < n && x_ctrl >= x_[seg + 1u]) ++seg;
                    const double dx = x_[seg + 1u] - x_[seg];
                    slope = (std::abs(dx) > 0.0) ? ((y_[seg + 1u] - y_[seg]) / dx) : 0.0;
                    y_out = y_[seg] + slope * (x_ctrl - x_[seg]);
                }
            }
        }
        const double i_br = ctx.x[br_.value];
        const double v_out = node_v(ctx.x, out_p_) - node_v(ctx.x, out_n_);
        if (!stamp_f(t, out_p_, i_br) || !stamp_f(t, out_n_, -i_br) ||
            !stamp_df(t, s_op_br_, 1.0) || !stamp_df(t, s_on_br_, -1.0) ||
            !t.add_f(br_, v_out - y_out) ||
            !stamp_df(t, s_br_op_, 1.0) || !stamp_df(t, s_br_on_, -1.0)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "multi_input_pwl stamp failed");
        }
        if (n_in > 0u && slope != 0.0) {
            if (!stamp_df(t, s_br_ip_[sel], -slope) || !stamp_df(t, s_br_in_[sel], slope)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "multi_input_pwl slope stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::vector<std::optional<UnknownId>> in_p_, in_n_;
    std::optional<UnknownId> out_p_, out_n_;
    UnknownId br_;
    std::string mode_;
    std::vector<double> x_, y_;
    std::optional<SlotId> s_op_br_, s_on_br_, s_br_op_, s_br_on_;
    std::vector<std::optional<SlotId>> s_br_ip_, s_br_in_;
};

/* 8. Hyst (in, out; 1 branch unknown with transactional branch hysteresis) */
class HystDevice final : public Device {
public:
    HystDevice(std::span<const std::optional<UnknownId>> p, UnknownId br, const XspiceAnalogSpec& spec, CoordList& coords)
        : in_(p[0]), out_(p[1]), br_(br),
          in_low_(get_num(spec, "in_low", 0.0)),
          in_high_(get_num(spec, "in_high", 1.0)),
          hyst_(std::max(0.0, get_num(spec, "hyst", 0.0))),
          out_lo_(get_num(spec, "out_lower_limit", 0.0)),
          out_hi_(get_num(spec, "out_upper_limit", 1.0)),
          domain_(std::max(1.0e-12, get_bool(spec, "fraction", false)
                                        ? get_num(spec, "input_domain", 0.01) * std::max(1.0e-12, in_high_ - in_low_)
                                        : get_num(spec, "input_domain", 0.01))) {
        add_coord(coords, out_, br_);
        add_coord(coords, br_, in_);
        add_coord(coords, br_, out_);
        desc_.kind_id = "xspice.hyst";
        desc_.display_name = "XSPICE Hysteresis";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return (bind_opt(pat, out_, br_, s_out_br_) && bind_opt(pat, br_, in_, s_br_in_) &&
                bind_opt(pat, br_, out_, s_br_out_))
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::InvalidArgument, "missing hyst slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double vin = node_v(ctx.x, in_);
        const double vout = node_v(ctx.x, out_);
        const double ibr = ctx.x[br_.value];

        bool rising = accepted_rising_;
        if (!initialized_) {
            rising = (vin <= 0.5 * (in_low_ + in_high_));
        }
        const double tl = rising ? (in_low_ + hyst_) : (in_low_ - hyst_);
        const double th = rising ? (in_high_ + hyst_) : (in_high_ - hyst_);
        const double span = std::max(1.0e-12, th - tl);
        const double slope = (out_hi_ - out_lo_) / span;
        const double d = domain_;
        const double y_lin = out_lo_ + slope * (vin - tl);
        /* Apply smooth quadratic corners at lower (tl -> out_lo_) and upper (th -> out_hi_) knees. */
        double y1 = 0.0, d1 = 0.0, dc1 = 0.0;
        double y = 0.0, d2 = 0.0, dc2 = 0.0;
        const double dy_k = slope * d;
        smooth_lower_corner(y_lin, out_lo_, dy_k, y1, d1, dc1);
        smooth_upper_corner(y1, out_hi_, dy_k, y, d2, dc2);
        const double dy_dvin = d2 * d1 * slope;

        trial_rising_ = rising;
        trial_init_ = true;
        if (vin >= in_high_ + hyst_ + d) trial_rising_ = false;
        else if (vin <= in_low_ - hyst_ - d) trial_rising_ = true;

        if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0) ||
            !t.add_f(br_, vout - y) ||
            !stamp_df(t, s_br_out_, 1.0) || !stamp_df(t, s_br_in_, -dy_dvin)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "hyst stamp failed");
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {
        accepted_rising_ = trial_rising_;
        initialized_ = trial_init_;
    }
    void rollback_trial() noexcept override {
        trial_rising_ = accepted_rising_;
        trial_init_ = initialized_;
    }
    void reset_history() noexcept override {
        initialized_ = false;
        trial_init_ = false;
        accepted_rising_ = true;
        trial_rising_ = true;
    }
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> in_, out_;
    UnknownId br_;
    double in_low_, in_high_, hyst_, out_lo_, out_hi_, domain_;
    bool initialized_{false}, trial_init_{false};
    bool accepted_rising_{true}, trial_rising_{true};
    std::optional<SlotId> s_out_br_, s_br_in_, s_br_out_;
};

/* 9. Pwlts (out; 1 branch unknown time-indexed smoothed PWL source) */
class PwltsDevice final : public Device {
public:
    PwltsDevice(std::span<const std::optional<UnknownId>> p, UnknownId br, const XspiceAnalogSpec& spec, CoordList& coords)
        : out_(p[0]), br_(br),
          domain_(std::max(0.0, get_num(spec, "input_domain", 0.0))),
          fraction_(get_bool(spec, "fraction", false)),
          limit_(get_bool(spec, "limit", false)) {
        if (const auto* xa = get_arr(spec, "x_array")) x_ = *xa;
        if (const auto* ya = get_arr(spec, "y_array")) y_ = *ya;
        add_coord(coords, out_, br_);
        add_coord(coords, br_, out_);
        desc_.kind_id = "xspice.pwlts";
        desc_.display_name = "XSPICE Time-Indexed PWL";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return (bind_opt(pat, out_, br_, s_out_br_) && bind_opt(pat, br_, out_, s_br_out_))
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::InvalidArgument, "missing pwlts slot");
    }
    double eval_at(double t) const noexcept {
        if (x_.empty() || x_.size() != y_.size()) return 0.0;
        const std::size_t n = x_.size();
        if (n == 1u) return y_[0];
        std::vector<double> slopes(n - 1u, 0.0);
        for (std::size_t k = 0; k + 1u < n; ++k) {
            const double dx = x_[k + 1u] - x_[k];
            slopes[k] = (std::abs(dx) > 0.0) ? ((y_[k + 1u] - y_[k]) / dx) : 0.0;
        }
        auto knot_d = [&](std::size_t k) noexcept -> double {
            if (!fraction_) return domain_;
            const double dl = (k > 0u) ? (x_[k] - x_[k - 1u]) : (x_[1] - x_[0]);
            const double dr = (k + 1u < n) ? (x_[k + 1u] - x_[k]) : (x_[n - 1u] - x_[n - 2u]);
            return domain_ * std::min(dl, dr);
        };
        const double m0 = limit_ ? 0.0 : slopes.front();
        double val = y_.front() + m0 * (t - x_.front());
        if (limit_) {
            val += (slopes.front() - 0.0) * smooth_relu(t - x_.front(), knot_d(0u));
        }
        for (std::size_t k = 1u; k + 1u < n; ++k) {
            val += (slopes[k] - slopes[k - 1u]) * smooth_relu(t - x_[k], knot_d(k));
        }
        if (limit_) {
            val += (0.0 - slopes.back()) * smooth_relu(t - x_.back(), knot_d(n - 1u));
        }
        return val;
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double y = eval_at(ctx.time_s);
        const double vout = node_v(ctx.x, out_);
        const double ibr = ctx.x[br_.value];
        if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0) ||
            !t.add_f(br_, vout - y) || !stamp_df(t, s_br_out_, 1.0)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "pwlts stamp failed");
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> out_;
    UnknownId br_;
    double domain_{0.0};
    bool fraction_{false}, limit_{false};
    std::vector<double> x_, y_;
    std::optional<SlotId> s_out_br_, s_br_out_;
};

/* 10. InductorIc (p, n; 1 branch unknown with OP current IC and AC j*omega*L) */
class InductorIcDevice final : public XspiceAcOverridableDevice {
public:
    InductorIcDevice(std::span<const std::optional<UnknownId>> p, UnknownId br, const XspiceAnalogSpec& spec, CoordList& coords)
        : p_(p[0]), n_(p[1]), br_(br),
          l_(std::max(1.0e-18, get_num(spec, "l", 1.0e-6))),
          ic_(get_num(spec, "ic", 0.0)) {
        add_coord(coords, p_, br_);
        add_coord(coords, n_, br_);
        add_coord(coords, br_, p_);
        add_coord(coords, br_, n_);
        coords.emplace_back(br_.value, br_.value);
        desc_.kind_id = "xspice.inductoric";
        desc_.display_name = "XSPICE Inductor with IC";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return (bind_opt(pat, p_, br_, s_p_br_) && bind_opt(pat, n_, br_, s_n_br_) &&
                bind_opt(pat, br_, p_, s_br_p_) && bind_opt(pat, br_, n_, s_br_n_) &&
                bind_rc(pat, br_, br_, s_br_br_))
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::InvalidArgument, "missing inductoric slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double i_l = ctx.x[br_.value];
        const double v = node_v(ctx.x, p_) - node_v(ctx.x, n_);
        if (!stamp_f(t, p_, i_l) || !stamp_f(t, n_, -i_l) ||
            !stamp_df(t, s_p_br_, 1.0) || !stamp_df(t, s_n_br_, -1.0)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "inductoric KCL stamp failed");
        }
        if (ctx.mode == AnalysisMode::Transient) {
            if (!t.add_q(br_, -l_ * i_l) || !t.add_dq(*s_br_br_, -l_)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "inductoric flux stamp failed");
            }
            if (ctx.is_dc_op) {
                if (!t.add_f(br_, i_l - ic_) || !stamp_df(t, s_br_br_, 1.0)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "inductoric OP stamp failed");
                }
            } else {
                if (!t.add_f(br_, v) || !stamp_df(t, s_br_p_, 1.0) || !stamp_df(t, s_br_n_, -1.0)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "inductoric tran stamp failed");
                }
            }
        } else if (ctx.mode == AnalysisMode::AcLinearize) {
            if (!t.add_f(br_, v) || !t.add_q(br_, -l_ * i_l) ||
                !stamp_df(t, s_br_p_, 1.0) || !stamp_df(t, s_br_n_, -1.0) ||
                !t.add_dq(*s_br_br_, -l_)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "inductoric ac stamp failed");
            }
        } else {
            /* OP/DC forces initial current ic_ identically. */
            if (!t.add_f(br_, i_l - ic_) || !stamp_df(t, s_br_br_, 1.0)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "inductoric OP stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void overwrite_ac_matrix(
        double omega,
        std::span<std::complex<double>> a_vals,
        std::span<const std::size_t> slot_remap) const noexcept override {
        write_ac_slot(a_vals, slot_remap, s_br_p_, {1.0, 0.0});
        write_ac_slot(a_vals, slot_remap, s_br_n_, {-1.0, 0.0});
        write_ac_slot(a_vals, slot_remap, s_br_br_, {0.0, -omega * l_});
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> p_, n_;
    UnknownId br_;
    double l_, ic_;
    std::optional<SlotId> s_p_br_, s_n_br_, s_br_p_, s_br_n_, s_br_br_;
};

/* 11. Int (in, out; 1 branch unknown + 1 internal state node with smooth rail clamping) */
class IntDevice final : public Device {
public:
    IntDevice(
        std::span<const std::optional<UnknownId>> p,
        UnknownId br,
        UnknownId st,
        const XspiceAnalogSpec& spec,
        CoordList& coords)
        : in_(p[0]), out_(p[1]), br_(br), st_(st),
          in_offset_(get_num(spec, "in_offset", 0.0)),
          gain_(get_num(spec, "gain", 1.0)),
          out_lo_(get_num(spec, "out_lower_limit", -1.0e30)),
          out_hi_(get_num(spec, "out_upper_limit", 1.0e30)),
          limit_range_(std::max(1.0e-9, get_num(spec, "limit_range", 1.0e-6))),
          out_ic_(get_num(spec, "out_ic", 0.0)) {
        add_coord(coords, out_, br_);
        add_coord(coords, br_, out_);
        add_coord(coords, br_, st_);
        coords.emplace_back(st_.value, st_.value);
        add_coord(coords, st_, in_);
        desc_.kind_id = "xspice.int";
        desc_.display_name = "XSPICE Integrator";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return (bind_opt(pat, out_, br_, s_out_br_) && bind_opt(pat, br_, out_, s_br_out_) &&
                bind_rc(pat, br_, st_, s_br_st_) && bind_rc(pat, st_, st_, s_st_st_) &&
                bind_opt(pat, st_, in_, s_st_in_))
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::InvalidArgument, "missing int slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double vin = node_v(ctx.x, in_);
        const double vout = node_v(ctx.x, out_);
        const double y = ctx.x[st_.value];
        const double ibr = ctx.x[br_.value];

        if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0) ||
            !t.add_f(br_, vout - y) || !stamp_df(t, s_br_out_, 1.0) || !stamp_df(t, s_br_st_, -1.0)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "int output stamp failed");
        }
        if (ctx.mode == AnalysisMode::Transient) {
            if (!t.add_q(st_, y) || !t.add_dq(*s_st_st_, 1.0)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "int charge stamp failed");
            }
            if (ctx.is_dc_op) {
                if (!t.add_f(st_, y - out_ic_) || !stamp_df(t, s_st_st_, 1.0)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "int OP stamp failed");
                }
            } else {
                const double u_drive = gain_ * (vin + in_offset_);
                double clamp_s = 1.0;
                double dclamp_dy = 0.0;
                if (u_drive > 0.0) {
                    const double r = (out_hi_ - y) / limit_range_;
                    clamp_s = std::clamp(r, 0.0, 1.0);
                    if (r > 0.0 && r < 1.0) dclamp_dy = -1.0 / limit_range_;
                } else if (u_drive < 0.0) {
                    const double r = (y - out_lo_) / limit_range_;
                    clamp_s = std::clamp(r, 0.0, 1.0);
                    if (r > 0.0 && r < 1.0) dclamp_dy = 1.0 / limit_range_;
                }
                const double f_st = -clamp_s * u_drive;
                if (!t.add_f(st_, f_st) ||
                    !stamp_df(t, s_st_st_, -dclamp_dy * u_drive) ||
                    !stamp_df(t, s_st_in_, -clamp_s * gain_)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "int state stamp failed");
                }
            }
        } else {
            if (!t.add_f(st_, y - out_ic_) || !stamp_df(t, s_st_st_, 1.0)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "int OP stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> in_, out_;
    UnknownId br_, st_;
    double in_offset_, gain_, out_lo_, out_hi_, limit_range_, out_ic_;
    std::optional<SlotId> s_out_br_, s_br_out_, s_br_st_, s_st_st_, s_st_in_;
};

/* 12. Memristor (p, n; 1 internal resistance state node) */
class MemristorDevice final : public Device {
public:
    MemristorDevice(
        std::span<const std::optional<UnknownId>> p,
        UnknownId r_st,
        const XspiceAnalogSpec& spec,
        CoordList& coords)
        : p_(p[0]), n_(p[1]), st_(r_st),
          rmin_(std::max(1.0e-3, get_num(spec, "rmin", 1000.0))),
          rmax_(std::max(rmin_ + 1.0, get_num(spec, "rmax", 10000.0))),
          rinit_(std::clamp(get_num(spec, "rinit", 5000.0), rmin_, rmax_)),
          alpha_(get_num(spec, "alpha", 0.0)),
          beta_(get_num(spec, "beta", 0.0)),
          vt_(std::max(0.0, get_num(spec, "vt", 0.0))) {
        add_coord(coords, p_, p_); add_coord(coords, p_, n_); add_coord(coords, p_, st_);
        add_coord(coords, n_, p_); add_coord(coords, n_, n_); add_coord(coords, n_, st_);
        add_coord(coords, st_, p_); add_coord(coords, st_, n_); coords.emplace_back(st_.value, st_.value);
        desc_.kind_id = "xspice.memristor";
        desc_.display_name = "XSPICE Threshold Memristor";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return (bind_opt(pat, p_, p_, s_pp_) && bind_opt(pat, p_, n_, s_pn_) && bind_opt(pat, p_, st_, s_ps_) &&
                bind_opt(pat, n_, p_, s_np_) && bind_opt(pat, n_, n_, s_nn_) && bind_opt(pat, n_, st_, s_ns_) &&
                bind_opt(pat, st_, p_, s_sp_) && bind_opt(pat, st_, n_, s_sn_) && bind_rc(pat, st_, st_, s_ss_))
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::InvalidArgument, "missing memristor slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double v = node_v(ctx.x, p_) - node_v(ctx.x, n_);
        const double r_raw = ctx.x[st_.value];
        const double r_eff = std::clamp(r_raw, rmin_, rmax_);
        const double g = 1.0 / r_eff;
        const double i = g * v;
        const double di_dr = (r_raw > rmin_ && r_raw < rmax_) ? (-i * g) : 0.0;

        if (!stamp_f(t, p_, i) || !stamp_f(t, n_, -i) ||
            !stamp_df(t, s_pp_, g) || !stamp_df(t, s_pn_, -g) || !stamp_df(t, s_ps_, di_dr) ||
            !stamp_df(t, s_np_, -g) || !stamp_df(t, s_nn_, g) || !stamp_df(t, s_ns_, -di_dr)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "memristor I stamp failed");
        }
        if (ctx.mode == AnalysisMode::Transient) {
            if (!t.add_q(st_, r_raw) || !t.add_dq(*s_ss_, 1.0)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "memristor charge stamp failed");
            }
            if (ctx.is_dc_op) {
                if (!t.add_f(st_, r_raw - rinit_) || !stamp_df(t, s_ss_, 1.0)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "memristor OP stamp failed");
                }
            } else {
                double rate = alpha_ * v;
                double drate_dv = alpha_;
                if (v > vt_) {
                    rate += beta_ * (v - vt_);
                    drate_dv += beta_;
                } else if (v < -vt_) {
                    rate += beta_ * (v + vt_);
                    drate_dv += beta_;
                }
                const double dr_win = std::max(1.0e-3, 1.0e-3 * (rmax_ - rmin_));
                double win = 1.0;
                double dwin_dr = 0.0;
                if (rate > 0.0) {
                    const double u = (rmax_ - r_raw) / dr_win;
                    win = std::clamp(u, 0.0, 1.0);
                    if (u > 0.0 && u < 1.0) dwin_dr = -1.0 / dr_win;
                } else if (rate < 0.0) {
                    const double u = (r_raw - rmin_) / dr_win;
                    win = std::clamp(u, 0.0, 1.0);
                    if (u > 0.0 && u < 1.0) dwin_dr = 1.0 / dr_win;
                }
                if (!t.add_f(st_, -win * rate) ||
                    !stamp_df(t, s_sp_, -win * drate_dv) || !stamp_df(t, s_sn_, win * drate_dv) ||
                    !stamp_df(t, s_ss_, -dwin_dr * rate)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "memristor state stamp failed");
                }
            }
        } else {
            if (!t.add_f(st_, r_raw - rinit_) || !stamp_df(t, s_ss_, 1.0)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "memristor OP stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> p_, n_;
    UnknownId st_;
    double rmin_, rmax_, rinit_, alpha_, beta_, vt_;
    std::optional<SlotId> s_pp_, s_pn_, s_ps_, s_np_, s_nn_, s_ns_, s_sp_, s_sn_, s_ss_;
};

/* 13. Delay (in, out, cntl; 1 branch unknown with linear history interpolation and exp(-j*w*tau) AC) */
class DelayDevice final : public XspiceAcOverridableDevice {
public:
    DelayDevice(std::span<const std::optional<UnknownId>> p, UnknownId br, const XspiceAnalogSpec& spec, CoordList& coords)
        : in_(p[0]), out_(p[1]), cntl_(p.size() > 2u && !spec.port_is_null[2] ? p[2] : std::nullopt), br_(br),
          has_cnt_(get_bool(spec, "has_delay_cnt", false)),
          delay_(std::max(0.0, get_num(spec, "delay", 0.0))),
          delmin_(std::max(0.0, get_num(spec, "delmin", 0.0))),
          delmax_(std::max(delmin_, get_num(spec, "delmax", delay_))) {
        add_coord(coords, out_, br_);
        add_coord(coords, br_, out_);
        add_coord(coords, br_, in_);
        add_coord(coords, br_, cntl_);
        desc_.kind_id = "xspice.delay";
        desc_.display_name = "XSPICE Analog Delay";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return (bind_opt(pat, out_, br_, s_out_br_) && bind_opt(pat, br_, out_, s_br_out_) &&
                bind_opt(pat, br_, in_, s_br_in_) && bind_opt(pat, br_, cntl_, s_br_cntl_))
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::InvalidArgument, "missing delay slot");
    }
    double active_delay(double v_cntl) const noexcept {
        return has_cnt_ ? std::clamp(delmin_ + v_cntl * (delmax_ - delmin_), delmin_, delmax_) : delay_;
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double vin = node_v(ctx.x, in_);
        const double vout = node_v(ctx.x, out_);
        const double vcntl = node_v(ctx.x, cntl_);
        const double ibr = ctx.x[br_.value];
        const double tau = active_delay(vcntl);
        last_tau_ = tau;
        if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "delay KCL stamp failed");
        }
        if (ctx.mode == AnalysisMode::Transient) {
            double v_del = vin;
            double dv_dvin = 1.0;
            if (tau > 0.0 && !hist_.empty()) {
                const double t_src = ctx.time_s - tau;
                if (t_src < ctx.time_s - 1.0e-18) {
                    v_del = sample_history_linear<1>(hist_, t_src).front();
                    dv_dvin = 0.0;
                }
            }
            trial_ = TimeHistSample<1>{ctx.time_s, {vin}};
            has_trial_ = true;
            if (!t.add_f(br_, vout - v_del) || !stamp_df(t, s_br_out_, 1.0) || !stamp_df(t, s_br_in_, -dv_dvin)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "delay tran stamp failed");
            }
        } else {
            if (!t.add_f(br_, vout - vin) || !stamp_df(t, s_br_out_, 1.0) || !stamp_df(t, s_br_in_, -1.0)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "delay OP stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void overwrite_ac_matrix(
        double omega,
        std::span<std::complex<double>> a_vals,
        std::span<const std::size_t> slot_remap) const noexcept override {
        const double ang = -omega * last_tau_;
        write_ac_slot(a_vals, slot_remap, s_br_out_, {1.0, 0.0});
        write_ac_slot(a_vals, slot_remap, s_br_in_, {-std::cos(ang), -std::sin(ang)});
    }
    void commit_trial() noexcept override {
        if (!has_trial_) return;
        if (!hist_.empty() && std::abs(trial_.t - hist_.back().t) <= 1.0e-18) hist_.back() = trial_;
        else if (hist_.empty() || trial_.t > hist_.back().t) hist_.push_back(trial_);
        has_trial_ = false;
    }
    void rollback_trial() noexcept override { has_trial_ = false; }
    void reset_history() noexcept override { hist_.clear(); has_trial_ = false; }
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> in_, out_, cntl_;
    UnknownId br_;
    bool has_cnt_{false};
    double delay_{0.0}, delmin_{0.0}, delmax_{0.0}, last_tau_{0.0};
    std::optional<SlotId> s_out_br_, s_br_out_, s_br_in_, s_br_cntl_;
    std::vector<TimeHistSample<1>> hist_;
    TimeHistSample<1> trial_{};
    bool has_trial_{false};
};

/* 14. Tline (p1, n1, p2, n2; 2 branch unknowns, exact lossy/lossless ABCD in DC/AC, Bergeron in TRAN) */
class XspiceTlineDevice final : public XspiceAcOverridableDevice {
public:
    XspiceTlineDevice(
        std::span<const std::optional<UnknownId>> p,
        UnknownId br1,
        UnknownId br2,
        const XspiceAnalogSpec& spec,
        CoordList& coords)
        : p1_(p[0]), n1_(p[1]), p2_(p[2]), n2_(p[3]), br1_(br1), br2_(br2),
          z0_(std::max(1.0e-6, get_num(spec, "z", 50.0))) {
        const double len = std::max(0.0, get_num(spec, "l", 1.0));
        alpha_l_ = get_num(spec, "a", 0.0) * kDbToNeper * len;
        tau_ = len * std::sqrt(std::max(1.0, get_num(spec, "er", 1.0))) / kSpeedOfLightMps;
        k_att_ = std::exp(-alpha_l_);
        add_coord(coords, p1_, br1_); add_coord(coords, n1_, br1_);
        add_coord(coords, p2_, br2_); add_coord(coords, n2_, br2_);
        for (UnknownId r : {br1_, br2_}) {
            add_coord(coords, r, p1_); add_coord(coords, r, n1_);
            add_coord(coords, r, p2_); add_coord(coords, r, n2_);
            coords.emplace_back(r.value, r.value);
            coords.emplace_back(r.value, (r.value == br1_.value) ? br2_.value : br1_.value);
        }
        desc_.kind_id = "xspice.tline";
        desc_.display_name = "XSPICE Transmission Line";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        bool ok = bind_opt(pat, p1_, br1_, s_p1_b1_) && bind_opt(pat, n1_, br1_, s_n1_b1_) &&
                  bind_opt(pat, p2_, br2_, s_p2_b2_) && bind_opt(pat, n2_, br2_, s_n2_b2_) &&
                  bind_opt(pat, br1_, p1_, s_b1_p1_) && bind_opt(pat, br1_, n1_, s_b1_n1_) &&
                  bind_opt(pat, br1_, p2_, s_b1_p2_) && bind_opt(pat, br1_, n2_, s_b1_n2_) &&
                  bind_rc(pat, br1_, br1_, s_b1_b1_) && bind_rc(pat, br1_, br2_, s_b1_b2_) &&
                  bind_opt(pat, br2_, p1_, s_b2_p1_) && bind_opt(pat, br2_, n1_, s_b2_n1_) &&
                  bind_opt(pat, br2_, p2_, s_b2_p2_) && bind_opt(pat, br2_, n2_, s_b2_n2_) &&
                  bind_rc(pat, br2_, br1_, s_b2_b1_) && bind_rc(pat, br2_, br2_, s_b2_b2_);
        return ok ? Diagnostic::success() : Diagnostic::error(StatusCode::InvalidArgument, "missing xspice tline slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double v1 = node_v(ctx.x, p1_) - node_v(ctx.x, n1_);
        const double v2 = node_v(ctx.x, p2_) - node_v(ctx.x, n2_);
        const double i1 = ctx.x[br1_.value];
        const double i2 = ctx.x[br2_.value];
        if (!stamp_f(t, p1_, i1) || !stamp_f(t, n1_, -i1) ||
            !stamp_f(t, p2_, i2) || !stamp_f(t, n2_, -i2) ||
            !stamp_df(t, s_p1_b1_, 1.0) || !stamp_df(t, s_n1_b1_, -1.0) ||
            !stamp_df(t, s_p2_b2_, 1.0) || !stamp_df(t, s_n2_b2_, -1.0)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "xspice tline KCL stamp failed");
        }
        if (ctx.mode == AnalysisMode::Transient && tau_ > 0.0) {
            const auto d = sample_history_linear<4>(hist_, ctx.time_s - tau_);
            const double wave1_rhs = (ctx.time_s - tau_ >= 0.0) ? (k_att_ * (d[2] + z0_ * d[3])) : 0.0;
            const double wave2_rhs = (ctx.time_s - tau_ >= 0.0) ? (k_att_ * (d[0] + z0_ * d[1])) : 0.0;
            trial_ = TimeHistSample<4>{ctx.time_s, {v1, i1, v2, i2}};
            has_trial_ = true;
            if (!t.add_f(br1_, v1 - z0_ * i1 - wave1_rhs) || !t.add_f(br2_, v2 - z0_ * i2 - wave2_rhs) ||
                !stamp_df(t, s_b1_p1_, 1.0) || !stamp_df(t, s_b1_n1_, -1.0) || !stamp_df(t, s_b1_b1_, -z0_) ||
                !stamp_df(t, s_b2_p2_, 1.0) || !stamp_df(t, s_b2_n2_, -1.0) || !stamp_df(t, s_b2_b2_, -z0_)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "xspice tline tran stamp failed");
            }
        } else {
            const double ch = std::cosh(alpha_l_);
            const double sh = std::sinh(alpha_l_);
            /* Passive sign convention: I2 enters port 2, so leaving current is -I2. */
            if (!t.add_f(br1_, v1 - ch * v2 + z0_ * sh * i2) ||
                !t.add_f(br2_, z0_ * i1 - sh * v2 + z0_ * ch * i2) ||
                !stamp_df(t, s_b1_p1_, 1.0) || !stamp_df(t, s_b1_n1_, -1.0) ||
                !stamp_df(t, s_b1_p2_, -ch) || !stamp_df(t, s_b1_n2_, ch) ||
                !stamp_df(t, s_b1_b2_, z0_ * sh) ||
                !stamp_df(t, s_b2_b1_, z0_) ||
                !stamp_df(t, s_b2_p2_, -sh) || !stamp_df(t, s_b2_n2_, sh) ||
                !stamp_df(t, s_b2_b2_, z0_ * ch)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "xspice tline DC stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void overwrite_ac_matrix(
        double omega,
        std::span<std::complex<double>> a_vals,
        std::span<const std::size_t> slot_remap) const noexcept override {
        const std::complex<double> gl{alpha_l_, omega * tau_};
        const std::complex<double> ch = std::cosh(gl);
        const std::complex<double> sh = std::sinh(gl);
        write_ac_slot(a_vals, slot_remap, s_b1_p1_, {1.0, 0.0});
        write_ac_slot(a_vals, slot_remap, s_b1_n1_, {-1.0, 0.0});
        write_ac_slot(a_vals, slot_remap, s_b1_p2_, -ch);
        write_ac_slot(a_vals, slot_remap, s_b1_n2_, ch);
        write_ac_slot(a_vals, slot_remap, s_b1_b1_, {0.0, 0.0});
        write_ac_slot(a_vals, slot_remap, s_b1_b2_, z0_ * sh);
        write_ac_slot(a_vals, slot_remap, s_b2_p1_, {0.0, 0.0});
        write_ac_slot(a_vals, slot_remap, s_b2_n1_, {0.0, 0.0});
        write_ac_slot(a_vals, slot_remap, s_b2_p2_, -sh);
        write_ac_slot(a_vals, slot_remap, s_b2_n2_, sh);
        write_ac_slot(a_vals, slot_remap, s_b2_b1_, {z0_, 0.0});
        write_ac_slot(a_vals, slot_remap, s_b2_b2_, z0_ * ch);
    }
    void commit_trial() noexcept override {
        if (!has_trial_) return;
        if (!hist_.empty() && std::abs(trial_.t - hist_.back().t) <= 1.0e-18) hist_.back() = trial_;
        else if (hist_.empty() || trial_.t > hist_.back().t) hist_.push_back(trial_);
        has_trial_ = false;
    }
    void rollback_trial() noexcept override { has_trial_ = false; }
    void reset_history() noexcept override { hist_.clear(); has_trial_ = false; }
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> p1_, n1_, p2_, n2_;
    UnknownId br1_, br2_;
    double z0_, alpha_l_{0.0}, tau_{0.0}, k_att_{1.0};
    std::optional<SlotId> s_p1_b1_, s_n1_b1_, s_p2_b2_, s_n2_b2_;
    std::optional<SlotId> s_b1_p1_, s_b1_n1_, s_b1_p2_, s_b1_n2_, s_b1_b1_, s_b1_b2_;
    std::optional<SlotId> s_b2_p1_, s_b2_n1_, s_b2_p2_, s_b2_n2_, s_b2_b1_, s_b2_b2_;
    std::vector<TimeHistSample<4>> hist_;
    TimeHistSample<4> trial_{};
    bool has_trial_{false};
};

/* 15. Cpline (p1,n1,p2,n2,p3,n3,p4,n4; 4 branch unknowns, exact even/odd modal ABCD & Bergeron) */
class XspiceCplineDevice final : public XspiceAcOverridableDevice {
public:
    XspiceCplineDevice(
        std::span<const std::optional<UnknownId>> p,
        std::span<const UnknownId> brs,
        const XspiceAnalogSpec& spec,
        CoordList& coords)
        : u_{p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]},
          br_{brs[0], brs[1], brs[2], brs[3]},
          ze_(std::max(1.0e-6, get_num(spec, "ze", 60.0))),
          zo_(std::max(1.0e-6, get_num(spec, "zo", 40.0))) {
        const double len = std::max(0.0, get_num(spec, "l", 1.0));
        ae_ = get_num(spec, "ae", 0.0) * kDbToNeper * len;
        ao_ = get_num(spec, "ao", 0.0) * kDbToNeper * len;
        te_ = len * std::sqrt(std::max(1.0, get_num(spec, "ere", 1.0))) / kSpeedOfLightMps;
        to_ = len * std::sqrt(std::max(1.0, get_num(spec, "ero", 1.0))) / kSpeedOfLightMps;
        ke_ = std::exp(-ae_);
        ko_ = std::exp(-ao_);
        for (std::size_t k = 0; k < 4u; ++k) {
            add_coord(coords, u_[2u * k], br_[k]);
            add_coord(coords, u_[2u * k + 1u], br_[k]);
            for (std::size_t j = 0; j < 8u; ++j) add_coord(coords, br_[k], u_[j]);
            for (std::size_t j = 0; j < 4u; ++j) coords.emplace_back(br_[k].value, br_[j].value);
        }
        desc_.kind_id = "xspice.cpline";
        desc_.display_name = "XSPICE Coupled Line";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        bool ok = true;
        for (std::size_t k = 0; k < 4u; ++k) {
            ok = ok && bind_opt(pat, u_[2u * k], br_[k], s_p_br_[k]) &&
                 bind_opt(pat, u_[2u * k + 1u], br_[k], s_n_br_[k]);
            for (std::size_t j = 0; j < 8u; ++j) ok = ok && bind_opt(pat, br_[k], u_[j], s_br_u_[k][j]);
            for (std::size_t j = 0; j < 4u; ++j) ok = ok && bind_rc(pat, br_[k], br_[j], s_br_b_[k][j]);
        }
        return ok ? Diagnostic::success() : Diagnostic::error(StatusCode::InvalidArgument, "missing cpline slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        std::array<double, 4> v{};
        std::array<double, 4> i{};
        for (std::size_t k = 0; k < 4u; ++k) {
            v[k] = node_v(ctx.x, u_[2u * k]) - node_v(ctx.x, u_[2u * k + 1u]);
            i[k] = ctx.x[br_[k].value];
            if (!stamp_f(t, u_[2u * k], i[k]) || !stamp_f(t, u_[2u * k + 1u], -i[k]) ||
                !stamp_df(t, s_p_br_[k], 1.0) || !stamp_df(t, s_n_br_[k], -1.0)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "cpline KCL stamp failed");
            }
        }
        const double ve1 = 0.5 * (v[0] + v[3]), ve2 = 0.5 * (v[1] + v[2]);
        const double ie1 = 0.5 * (i[0] + i[3]), ie2 = 0.5 * (i[1] + i[2]);
        const double vo1 = 0.5 * (v[0] - v[3]), vo2 = 0.5 * (v[1] - v[2]);
        const double io1 = 0.5 * (i[0] - i[3]), io2 = 0.5 * (i[1] - i[2]);

        auto stamp_v = [&](std::size_t row, std::size_t port, double c) {
            return stamp_df(t, s_br_u_[row][2u * port], c) && stamp_df(t, s_br_u_[row][2u * port + 1u], -c);
        };
        if (ctx.mode == AnalysisMode::Transient && te_ > 0.0 && to_ > 0.0) {
            const auto de = sample_history_linear<8>(hist_, ctx.time_s - te_);
            const auto d_o = sample_history_linear<8>(hist_, ctx.time_s - to_);
            const double we1 = (ctx.time_s - te_ >= 0.0) ? (ke_ * (de[1] + ze_ * de[5])) : 0.0;
            const double we2 = (ctx.time_s - te_ >= 0.0) ? (ke_ * (de[0] + ze_ * de[4])) : 0.0;
            const double wo1 = (ctx.time_s - to_ >= 0.0) ? (ko_ * (d_o[3] + zo_ * d_o[7])) : 0.0;
            const double wo2 = (ctx.time_s - to_ >= 0.0) ? (ko_ * (d_o[2] + zo_ * d_o[6])) : 0.0;
            trial_ = TimeHistSample<8>{ctx.time_s, {ve1, ve2, vo1, vo2, ie1, ie2, io1, io2}};
            has_trial_ = true;
            if (!t.add_f(br_[0], ve1 - ze_ * ie1 - we1) || !t.add_f(br_[1], ve2 - ze_ * ie2 - we2) ||
                !t.add_f(br_[2], vo1 - zo_ * io1 - wo1) || !t.add_f(br_[3], vo2 - zo_ * io2 - wo2) ||
                !stamp_v(0, 0, 0.5) || !stamp_v(0, 3, 0.5) || !stamp_df(t, s_br_b_[0][0], -0.5 * ze_) || !stamp_df(t, s_br_b_[0][3], -0.5 * ze_) ||
                !stamp_v(1, 1, 0.5) || !stamp_v(1, 2, 0.5) || !stamp_df(t, s_br_b_[1][1], -0.5 * ze_) || !stamp_df(t, s_br_b_[1][2], -0.5 * ze_) ||
                !stamp_v(2, 0, 0.5) || !stamp_v(2, 3, -0.5) || !stamp_df(t, s_br_b_[2][0], -0.5 * zo_) || !stamp_df(t, s_br_b_[2][3], 0.5 * zo_) ||
                !stamp_v(3, 1, 0.5) || !stamp_v(3, 2, -0.5) || !stamp_df(t, s_br_b_[3][1], -0.5 * zo_) || !stamp_df(t, s_br_b_[3][2], 0.5 * zo_)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "cpline tran stamp failed");
            }
        } else {
            /* Match ngspice cpline DC/OP lossless through behavior; AC retains ae_/ao_. */
            const double che = 1.0, she = 0.0;
            const double cho = 1.0, sho = 0.0;
            if (!t.add_f(br_[0], ve1 - che * ve2 + ze_ * she * ie2) ||
                !t.add_f(br_[1], ze_ * ie1 - she * ve2 + ze_ * che * ie2) ||
                !t.add_f(br_[2], vo1 - cho * vo2 + zo_ * sho * io2) ||
                !t.add_f(br_[3], zo_ * io1 - sho * vo2 + zo_ * cho * io2) ||
                !stamp_v(0, 0, 0.5) || !stamp_v(0, 3, 0.5) || !stamp_v(0, 1, -0.5 * che) || !stamp_v(0, 2, -0.5 * che) ||
                !stamp_df(t, s_br_b_[0][1], 0.5 * ze_ * she) || !stamp_df(t, s_br_b_[0][2], 0.5 * ze_ * she) ||
                !stamp_v(1, 1, -0.5 * she) || !stamp_v(1, 2, -0.5 * she) ||
                !stamp_df(t, s_br_b_[1][0], 0.5 * ze_) || !stamp_df(t, s_br_b_[1][3], 0.5 * ze_) ||
                !stamp_df(t, s_br_b_[1][1], 0.5 * ze_ * che) || !stamp_df(t, s_br_b_[1][2], 0.5 * ze_ * che) ||
                !stamp_v(2, 0, 0.5) || !stamp_v(2, 3, -0.5) || !stamp_v(2, 1, -0.5 * cho) || !stamp_v(2, 2, 0.5 * cho) ||
                !stamp_df(t, s_br_b_[2][1], 0.5 * zo_ * sho) || !stamp_df(t, s_br_b_[2][2], -0.5 * zo_ * sho) ||
                !stamp_v(3, 1, -0.5 * sho) || !stamp_v(3, 2, 0.5 * sho) ||
                !stamp_df(t, s_br_b_[3][0], 0.5 * zo_) || !stamp_df(t, s_br_b_[3][3], -0.5 * zo_) ||
                !stamp_df(t, s_br_b_[3][1], 0.5 * zo_ * cho) || !stamp_df(t, s_br_b_[3][2], -0.5 * zo_ * cho)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "cpline DC stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void overwrite_ac_matrix(
        double omega,
        std::span<std::complex<double>> a_vals,
        std::span<const std::size_t> slot_remap) const noexcept override {
        for (std::size_t r = 0; r < 4u; ++r) {
            for (std::size_t j = 0; j < 8u; ++j) write_ac_slot(a_vals, slot_remap, s_br_u_[r][j], {0.0, 0.0});
            for (std::size_t j = 0; j < 4u; ++j) write_ac_slot(a_vals, slot_remap, s_br_b_[r][j], {0.0, 0.0});
        }
        auto set_v = [&](std::size_t row, std::size_t port, std::complex<double> c) {
            write_ac_slot(a_vals, slot_remap, s_br_u_[row][2u * port], c);
            write_ac_slot(a_vals, slot_remap, s_br_u_[row][2u * port + 1u], -c);
        };
        const std::complex<double> gle{ae_, omega * te_};
        const std::complex<double> che = std::cosh(gle), she = std::sinh(gle);
        const std::complex<double> glo{ao_, omega * to_};
        const std::complex<double> cho = std::cosh(glo), sho = std::sinh(glo);
        set_v(0, 0, 0.5); set_v(0, 3, 0.5); set_v(0, 1, -0.5 * che); set_v(0, 2, -0.5 * che);
        write_ac_slot(a_vals, slot_remap, s_br_b_[0][1], 0.5 * ze_ * she);
        write_ac_slot(a_vals, slot_remap, s_br_b_[0][2], 0.5 * ze_ * she);
        set_v(1, 1, -0.5 * she); set_v(1, 2, -0.5 * she);
        write_ac_slot(a_vals, slot_remap, s_br_b_[1][0], 0.5 * ze_);
        write_ac_slot(a_vals, slot_remap, s_br_b_[1][3], 0.5 * ze_);
        write_ac_slot(a_vals, slot_remap, s_br_b_[1][1], 0.5 * ze_ * che);
        write_ac_slot(a_vals, slot_remap, s_br_b_[1][2], 0.5 * ze_ * che);
        set_v(2, 0, 0.5); set_v(2, 3, -0.5); set_v(2, 1, -0.5 * cho); set_v(2, 2, 0.5 * cho);
        write_ac_slot(a_vals, slot_remap, s_br_b_[2][1], 0.5 * zo_ * sho);
        write_ac_slot(a_vals, slot_remap, s_br_b_[2][2], -0.5 * zo_ * sho);
        set_v(3, 1, -0.5 * sho); set_v(3, 2, 0.5 * sho);
        write_ac_slot(a_vals, slot_remap, s_br_b_[3][0], 0.5 * zo_);
        write_ac_slot(a_vals, slot_remap, s_br_b_[3][3], -0.5 * zo_);
        write_ac_slot(a_vals, slot_remap, s_br_b_[3][1], 0.5 * zo_ * cho);
        write_ac_slot(a_vals, slot_remap, s_br_b_[3][2], -0.5 * zo_ * cho);
    }
    void commit_trial() noexcept override {
        if (!has_trial_) return;
        if (!hist_.empty() && std::abs(trial_.t - hist_.back().t) <= 1.0e-18) hist_.back() = trial_;
        else if (hist_.empty() || trial_.t > hist_.back().t) hist_.push_back(trial_);
        has_trial_ = false;
    }
    void rollback_trial() noexcept override { has_trial_ = false; }
    void reset_history() noexcept override { hist_.clear(); has_trial_ = false; }
private:
    DeviceDescriptor desc_;
    std::array<std::optional<UnknownId>, 8> u_;
    std::array<UnknownId, 4> br_;
    double ze_, zo_, ae_{0.0}, ao_{0.0}, te_{0.0}, to_{0.0}, ke_{1.0}, ko_{1.0};
    std::array<std::optional<SlotId>, 4> s_p_br_{}, s_n_br_{};
    std::array<std::array<std::optional<SlotId>, 8>, 4> s_br_u_{};
    std::array<std::array<std::optional<SlotId>, 4>, 4> s_br_b_{};
    std::vector<TimeHistSample<8>> hist_;
    TimeHistSample<8> trial_{};
    bool has_trial_{false};
};

/* 16. Xfer (in, out; 1 branch unknown with inline or Touchstone .s1p complex interpolation) */
class XferDevice final : public XspiceAcOverridableDevice {
public:
    XferDevice(std::span<const std::optional<UnknownId>> p, UnknownId br, const XspiceAnalogSpec& spec, CoordList& coords)
        : in_(p[0]), out_(p[1]), br_(br), pts_(spec.xfer_points) {
        add_coord(coords, out_, br_);
        add_coord(coords, br_, out_);
        add_coord(coords, br_, in_);
        desc_.kind_id = "xspice.xfer";
        desc_.display_name = "XSPICE Transfer Table";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return (bind_opt(pat, out_, br_, s_out_br_) && bind_opt(pat, br_, out_, s_br_out_) &&
                bind_opt(pat, br_, in_, s_br_in_))
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::InvalidArgument, "missing xfer slot");
    }
    std::complex<double> eval_h(double freq_hz) const noexcept {
        if (pts_.empty()) return {1.0, 0.0};
        if (freq_hz <= pts_.front()[0]) return {pts_.front()[1], pts_.front()[2]};
        if (freq_hz >= pts_.back()[0]) return {pts_.back()[1], pts_.back()[2]};
        for (std::size_t k = 0; k + 1u < pts_.size(); ++k) {
            if (freq_hz >= pts_[k][0] && freq_hz <= pts_[k + 1u][0]) {
                const double df = pts_[k + 1u][0] - pts_[k][0];
                const double a = (df > 0.0) ? ((freq_hz - pts_[k][0]) / df) : 0.0;
                return {pts_[k][1] + a * (pts_[k + 1u][1] - pts_[k][1]),
                        pts_[k][2] + a * (pts_[k + 1u][2] - pts_[k][2])};
            }
        }
        return {pts_.back()[1], pts_.back()[2]};
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double h0 = pts_.empty() ? 1.0 : pts_.front()[1];
        const double vin = node_v(ctx.x, in_);
        const double vout = node_v(ctx.x, out_);
        const double ibr = ctx.x[br_.value];
        if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0) ||
            !t.add_f(br_, vout - h0 * vin) ||
            !stamp_df(t, s_br_out_, 1.0) || !stamp_df(t, s_br_in_, -h0)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "xfer stamp failed");
        }
        return Diagnostic::success();
    }
    void overwrite_ac_matrix(
        double omega,
        std::span<std::complex<double>> a_vals,
        std::span<const std::size_t> slot_remap) const noexcept override {
        const double f_hz = omega / (2.0 * std::numbers::pi);
        const std::complex<double> h = eval_h(f_hz);
        write_ac_slot(a_vals, slot_remap, s_br_out_, {1.0, 0.0});
        write_ac_slot(a_vals, slot_remap, s_br_in_, -h);
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> in_, out_;
    UnknownId br_;
    std::vector<std::array<double, 3>> pts_;
    std::optional<SlotId> s_out_br_, s_br_out_, s_br_in_;
};

/* 17. Adc (in, clk, refp, refn, [b0..b_{N-1}], ...; N branch unknowns, MSB-first) */
class AdcDevice final : public Device {
public:
    AdcDevice(
        std::span<const std::optional<UnknownId>> p,
        std::span<const UnknownId> brs,
        const XspiceAnalogSpec& spec,
        CoordList& coords)
        : brs_(brs.begin(), brs.end()), quantize_(get_str(spec, "quantize", "floor")) {
        auto group_start = [&](std::size_t g) noexcept -> std::size_t {
            std::size_t off = 0u;
            for (std::size_t i = 0; i < g && i < spec.port_group_sizes.size(); ++i) off += spec.port_group_sizes[i];
            return off;
        };
        auto opt_port = [&](std::size_t g) noexcept -> std::optional<UnknownId> {
            if (g >= spec.port_group_sizes.size() || spec.port_group_sizes[g] == 0u) return std::nullopt;
            const std::size_t off = group_start(g);
            return (off < p.size() && !spec.port_is_null[off]) ? p[off] : std::nullopt;
        };
        in_ = opt_port(0);
        refp_ = opt_port(2);
        refn_ = opt_port(3);
        if (spec.port_group_sizes.size() > 4u) {
            const std::size_t b0 = group_start(4);
            const std::size_t nb = spec.port_group_sizes[4];
            for (std::size_t k = 0; k < nb && b0 + k < p.size(); ++k) {
                bits_.push_back(p[b0 + k]);
            }
        }
        for (std::size_t k = 0; k < bits_.size() && k < brs_.size(); ++k) {
            add_coord(coords, bits_[k], brs_[k]);
            add_coord(coords, brs_[k], bits_[k]);
        }
        desc_.kind_id = "xspice.adc";
        desc_.display_name = "XSPICE Behavioral ADC";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        const std::size_t n = std::min(bits_.size(), brs_.size());
        s_bit_br_.resize(n);
        s_br_bit_.resize(n);
        bool ok = true;
        for (std::size_t k = 0; k < n; ++k) {
            ok = ok && bind_opt(pat, bits_[k], brs_[k], s_bit_br_[k]) && bind_opt(pat, brs_[k], bits_[k], s_br_bit_[k]);
        }
        return ok ? Diagnostic::success() : Diagnostic::error(StatusCode::InvalidArgument, "missing adc slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const std::size_t n = std::min(bits_.size(), brs_.size());
        const double vin = node_v(ctx.x, in_);
        const double vp = refp_.has_value() ? node_v(ctx.x, refp_) : 1.0;
        const double vn = refn_.has_value() ? node_v(ctx.x, refn_) : 0.0;
        const double span = std::max(1.0e-12, vp - vn);
        const long long levels = 1LL << std::min<std::size_t>(n, 30u);
        const double scaled = ((vin - vn) / span) * static_cast<double>(levels);
        long long code = (quantize_ == "round") ? static_cast<long long>(std::llround(scaled))
                                                : static_cast<long long>(std::floor(scaled + 1.0e-12));
        code = std::clamp<long long>(code, 0LL, levels - 1LL);
        for (std::size_t k = 0; k < n; ++k) {
            const double bv = ((code >> (n - 1u - k)) & 1LL) ? 1.0 : 0.0;
            const double ibr = ctx.x[brs_[k].value];
            const double vb = node_v(ctx.x, bits_[k]);
            if (!stamp_f(t, bits_[k], ibr) || !stamp_df(t, s_bit_br_[k], 1.0) ||
                !t.add_f(brs_[k], vb - bv) || !stamp_df(t, s_br_bit_[k], 1.0)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "adc stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> in_, refp_, refn_;
    std::vector<std::optional<UnknownId>> bits_;
    std::vector<UnknownId> brs_;
    std::string quantize_;
    std::vector<std::optional<SlotId>> s_bit_br_, s_br_bit_;
};

/* 18. Dac ([b0..b_{N-1}], en, refp, refn, out; 1 branch unknown, MSB-first with exact refp/refn gain) */
class DacDevice final : public Device {
public:
    DacDevice(
        std::span<const std::optional<UnknownId>> p,
        UnknownId br,
        const XspiceAnalogSpec& spec,
        CoordList& coords)
        : br_(br) {
        auto group_start = [&](std::size_t g) noexcept -> std::size_t {
            std::size_t off = 0u;
            for (std::size_t i = 0; i < g && i < spec.port_group_sizes.size(); ++i) off += spec.port_group_sizes[i];
            return off;
        };
        auto opt_port = [&](std::size_t g) noexcept -> std::optional<UnknownId> {
            if (g >= spec.port_group_sizes.size() || spec.port_group_sizes[g] == 0u) return std::nullopt;
            const std::size_t off = group_start(g);
            return (off < p.size() && !spec.port_is_null[off]) ? p[off] : std::nullopt;
        };
        if (!spec.port_group_sizes.empty()) {
            const std::size_t nb = spec.port_group_sizes[0];
            for (std::size_t k = 0; k < nb && k < p.size(); ++k) bits_.push_back(p[k]);
        }
        en_ = opt_port(1);
        refp_ = opt_port(2);
        refn_ = opt_port(3);
        out_ = opt_port(4);
        add_coord(coords, out_, br_);
        add_coord(coords, br_, out_);
        add_coord(coords, br_, refp_);
        add_coord(coords, br_, refn_);
        desc_.kind_id = "xspice.dac";
        desc_.display_name = "XSPICE Behavioral DAC";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return (bind_opt(pat, out_, br_, s_out_br_) && bind_opt(pat, br_, out_, s_br_out_) &&
                bind_opt(pat, br_, refp_, s_br_rp_) && bind_opt(pat, br_, refn_, s_br_rn_))
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::InvalidArgument, "missing dac slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        double w = accepted_w_;
        const bool enabled = !en_.has_value() || (node_v(ctx.x, en_) >= 0.5);
        if (enabled || !initialized_) {
            w = 0.0;
            for (std::size_t k = 0; k < bits_.size(); ++k) {
                if (node_v(ctx.x, bits_[k]) >= 0.5) {
                    w += std::ldexp(1.0, -static_cast<int>(k + 1u));
                }
            }
        }
        trial_w_ = w;
        trial_init_ = true;
        const double vp = refp_.has_value() ? node_v(ctx.x, refp_) : 1.0;
        const double vn = refn_.has_value() ? node_v(ctx.x, refn_) : 0.0;
        const double v_target = vn + w * (vp - vn);
        const double v_out = node_v(ctx.x, out_);
        const double ibr = ctx.x[br_.value];
        if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0) ||
            !t.add_f(br_, v_out - v_target) ||
            !stamp_df(t, s_br_out_, 1.0) || !stamp_df(t, s_br_rp_, -w) || !stamp_df(t, s_br_rn_, -(1.0 - w))) {
            return Diagnostic::error(StatusCode::NumericalFailure, "dac stamp failed");
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override { accepted_w_ = trial_w_; initialized_ = trial_init_; }
    void rollback_trial() noexcept override { trial_w_ = accepted_w_; trial_init_ = initialized_; }
    void reset_history() noexcept override { accepted_w_ = 0.0; trial_w_ = 0.0; initialized_ = false; trial_init_ = false; }
private:
    DeviceDescriptor desc_;
    std::vector<std::optional<UnknownId>> bits_;
    std::optional<UnknownId> en_, refp_, refn_, out_;
    UnknownId br_;
    double accepted_w_{0.0}, trial_w_{0.0};
    bool initialized_{false}, trial_init_{false};
    std::optional<SlotId> s_out_br_, s_br_out_, s_br_rp_, s_br_rn_;
};

/* 19. Gain (in -> out, or %vd(in_p in_n) -> out) */
class GainDevice final : public Device {
public:
    GainDevice(std::span<const std::optional<UnknownId>> p, UnknownId br, const XspiceAnalogSpec& spec, CoordList& coords)
        : br_(br),
          in_offset_(get_num(spec, "in_offset", 0.0)),
          gain_(get_num(spec, "gain", 1.0)),
          out_offset_(get_num(spec, "out_offset", 0.0)) {
        const std::size_t g0 = (!spec.port_group_sizes.empty()) ? spec.port_group_sizes[0] : 1u;
        if (g0 >= 2u && p.size() >= 3u) {
            in_p_ = p[0];
            in_n_ = p[1];
            out_ = p[2];
        } else {
            in_p_ = p[0];
            out_ = p[1];
        }
        add_coord(coords, out_, br_);
        add_coord(coords, br_, out_);
        add_coord(coords, br_, in_p_);
        add_coord(coords, br_, in_n_);
        desc_.kind_id = "xspice.gain";
        desc_.display_name = "XSPICE Gain";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return (bind_opt(pat, out_, br_, s_out_br_) && bind_opt(pat, br_, out_, s_br_out_) &&
                bind_opt(pat, br_, in_p_, s_br_inp_) && bind_opt(pat, br_, in_n_, s_br_inn_))
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::InvalidArgument, "missing gain slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double vin = node_v(ctx.x, in_p_) - node_v(ctx.x, in_n_);
        const double vout = node_v(ctx.x, out_);
        const double ibr = ctx.x[br_.value];
        const double target = out_offset_ + gain_ * (vin + in_offset_);
        if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0) ||
            !t.add_f(br_, vout - target) ||
            !stamp_df(t, s_br_out_, 1.0) ||
            !stamp_df(t, s_br_inp_, -gain_) ||
            !stamp_df(t, s_br_inn_, gain_)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "gain stamp failed");
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> in_p_, in_n_, out_;
    UnknownId br_;
    double in_offset_{0.0}, gain_{1.0}, out_offset_{0.0};
    std::optional<SlotId> s_out_br_, s_br_out_, s_br_inp_, s_br_inn_;
};

/* 20. Summer ([in_0 .. in_{N-1}], out) */
class SummerDevice final : public Device {
public:
    SummerDevice(std::span<const std::optional<UnknownId>> p, UnknownId br, const XspiceAnalogSpec& spec, CoordList& coords)
        : out_(p.back()), br_(br),
          out_gain_(get_num(spec, "out_gain", 1.0)),
          out_offset_(get_num(spec, "out_offset", 0.0)) {
        const std::size_t nin = p.size() - 1u;
        ins_.assign(p.begin(), p.begin() + static_cast<std::ptrdiff_t>(nin));
        in_gains_.assign(nin, 1.0);
        in_offsets_.assign(nin, 0.0);
        if (const auto* ga = get_arr(spec, "in_gain")) {
            for (std::size_t k = 0; k < std::min(nin, ga->size()); ++k) in_gains_[k] = (*ga)[k];
        } else if (const auto it = spec.num_params.find("in_gain"); it != spec.num_params.end()) {
            std::fill(in_gains_.begin(), in_gains_.end(), it->second);
        }
        if (const auto* oa = get_arr(spec, "in_offset")) {
            for (std::size_t k = 0; k < std::min(nin, oa->size()); ++k) in_offsets_[k] = (*oa)[k];
        } else if (const auto it = spec.num_params.find("in_offset"); it != spec.num_params.end()) {
            std::fill(in_offsets_.begin(), in_offsets_.end(), it->second);
        }
        add_coord(coords, out_, br_);
        add_coord(coords, br_, out_);
        for (const auto& u : ins_) add_coord(coords, br_, u);
        s_br_in_.resize(nin);
        desc_.kind_id = "xspice.summer";
        desc_.display_name = "XSPICE Summer";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        if (!bind_opt(pat, out_, br_, s_out_br_) || !bind_opt(pat, br_, out_, s_br_out_)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "missing summer slot");
        }
        for (std::size_t k = 0; k < ins_.size(); ++k) {
            if (!bind_opt(pat, br_, ins_[k], s_br_in_[k])) {
                return Diagnostic::error(StatusCode::InvalidArgument, "missing summer input slot");
            }
        }
        return Diagnostic::success();
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        double sum = 0.0;
        for (std::size_t k = 0; k < ins_.size(); ++k) {
            sum += in_gains_[k] * (node_v(ctx.x, ins_[k]) + in_offsets_[k]);
        }
        const double target = out_offset_ + out_gain_ * sum;
        const double vout = node_v(ctx.x, out_);
        const double ibr = ctx.x[br_.value];
        if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0) ||
            !t.add_f(br_, vout - target) || !stamp_df(t, s_br_out_, 1.0)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "summer stamp failed");
        }
        for (std::size_t k = 0; k < ins_.size(); ++k) {
            if (!stamp_df(t, s_br_in_[k], -out_gain_ * in_gains_[k])) {
                return Diagnostic::error(StatusCode::NumericalFailure, "summer jacobian failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::vector<std::optional<UnknownId>> ins_;
    std::optional<UnknownId> out_;
    UnknownId br_;
    std::vector<double> in_gains_, in_offsets_;
    double out_gain_{1.0}, out_offset_{0.0};
    std::optional<SlotId> s_out_br_, s_br_out_;
    std::vector<std::optional<SlotId>> s_br_in_;
};

/* 21. Mult ([in_0 .. in_{N-1}], out) */
class MultDevice final : public Device {
public:
    MultDevice(std::span<const std::optional<UnknownId>> p, UnknownId br, const XspiceAnalogSpec& spec, CoordList& coords)
        : out_(p.back()), br_(br),
          out_gain_(get_num(spec, "out_gain", 1.0)),
          out_offset_(get_num(spec, "out_offset", 0.0)) {
        const std::size_t nin = p.size() - 1u;
        ins_.assign(p.begin(), p.begin() + static_cast<std::ptrdiff_t>(nin));
        in_gains_.assign(nin, 1.0);
        in_offsets_.assign(nin, 0.0);
        if (const auto* ga = get_arr(spec, "in_gain")) {
            for (std::size_t k = 0; k < std::min(nin, ga->size()); ++k) in_gains_[k] = (*ga)[k];
        } else if (const auto it = spec.num_params.find("in_gain"); it != spec.num_params.end()) {
            std::fill(in_gains_.begin(), in_gains_.end(), it->second);
        }
        if (const auto* oa = get_arr(spec, "in_offset")) {
            for (std::size_t k = 0; k < std::min(nin, oa->size()); ++k) in_offsets_[k] = (*oa)[k];
        } else if (const auto it = spec.num_params.find("in_offset"); it != spec.num_params.end()) {
            std::fill(in_offsets_.begin(), in_offsets_.end(), it->second);
        }
        add_coord(coords, out_, br_);
        add_coord(coords, br_, out_);
        for (const auto& u : ins_) add_coord(coords, br_, u);
        s_br_in_.resize(nin);
        desc_.kind_id = "xspice.mult";
        desc_.display_name = "XSPICE Multiplier";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        if (!bind_opt(pat, out_, br_, s_out_br_) || !bind_opt(pat, br_, out_, s_br_out_)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "missing mult slot");
        }
        for (std::size_t k = 0; k < ins_.size(); ++k) {
            if (!bind_opt(pat, br_, ins_[k], s_br_in_[k])) {
                return Diagnostic::error(StatusCode::InvalidArgument, "missing mult input slot");
            }
        }
        return Diagnostic::success();
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const std::size_t nin = ins_.size();
        std::vector<double> factors(nin, 1.0);
        double prod = 1.0;
        for (std::size_t k = 0; k < nin; ++k) {
            factors[k] = in_gains_[k] * (node_v(ctx.x, ins_[k]) + in_offsets_[k]);
            prod *= factors[k];
        }
        const double target = out_offset_ + out_gain_ * prod;
        const double vout = node_v(ctx.x, out_);
        const double ibr = ctx.x[br_.value];
        if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0) ||
            !t.add_f(br_, vout - target) || !stamp_df(t, s_br_out_, 1.0)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "mult stamp failed");
        }
        for (std::size_t k = 0; k < nin; ++k) {
            double other = 1.0;
            for (std::size_t j = 0; j < nin; ++j) {
                if (j != k) other *= factors[j];
            }
            if (!stamp_df(t, s_br_in_[k], -out_gain_ * in_gains_[k] * other)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "mult jacobian failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::vector<std::optional<UnknownId>> ins_;
    std::optional<UnknownId> out_;
    UnknownId br_;
    std::vector<double> in_gains_, in_offsets_;
    double out_gain_{1.0}, out_offset_{0.0};
    std::optional<SlotId> s_out_br_, s_br_out_;
    std::vector<std::optional<SlotId>> s_br_in_;
};

/* 22. Divide (num, den, out) with XSPICE smooth denominator lower-limit clamping */
class DivideDevice final : public Device {
public:
    DivideDevice(std::span<const std::optional<UnknownId>> p, UnknownId br, const XspiceAnalogSpec& spec, CoordList& coords)
        : num_(p[0]), den_(p[1]), out_(p[2]), br_(br),
          num_offset_(get_num(spec, "num_offset", 0.0)),
          num_gain_(get_num(spec, "num_gain", 1.0)),
          den_offset_(get_num(spec, "den_offset", 0.0)),
          den_gain_(get_num(spec, "den_gain", 1.0)),
          den_lower_limit_(std::max(1.0e-12, get_num(spec, "den_lower_limit", 1.0e-10))),
          den_domain_(std::max(0.0, get_num(spec, "den_domain", 1.0e-10))),
          fraction_(get_bool(spec, "fraction", false)),
          out_gain_(get_num(spec, "out_gain", 1.0)),
          out_offset_(get_num(spec, "out_offset", 0.0)) {
        add_coord(coords, out_, br_);
        add_coord(coords, br_, out_);
        add_coord(coords, br_, num_);
        add_coord(coords, br_, den_);
        desc_.kind_id = "xspice.divide";
        desc_.display_name = "XSPICE Divider";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return (bind_opt(pat, out_, br_, s_out_br_) && bind_opt(pat, br_, out_, s_br_out_) &&
                bind_opt(pat, br_, num_, s_br_num_) && bind_opt(pat, br_, den_, s_br_den_))
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::InvalidArgument, "missing divide slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double nval = num_gain_ * (node_v(ctx.x, num_) + num_offset_);
        const double draw = den_gain_ * (node_v(ctx.x, den_) + den_offset_);
        const double d_lim = den_lower_limit_;
        const double d_dom = fraction_ ? (den_domain_ * d_lim) : den_domain_;
        /* Smooth sign-preserving clamp: |d| >= d_lim with C^1 quadratic transition over d_dom. */
        const double sgn = (draw >= 0.0) ? 1.0 : -1.0;
        const double ad = std::abs(draw);
        double a_eff = d_lim;
        double da_dad = 0.0;
        double d_eff = sgn * d_lim;
        double ddeff_ddraw = 0.0;
        if (d_dom <= 0.0) {
            if (ad >= d_lim) {
                d_eff = draw;
                ddeff_ddraw = 1.0;
            } else {
                d_eff = sgn * d_lim;
                ddeff_ddraw = 0.0;
            }
        } else {
            double unused_dc = 0.0;
            smooth_lower_corner(ad, d_lim, d_dom, a_eff, da_dad, unused_dc);
            d_eff = sgn * a_eff;
            ddeff_ddraw = da_dad;
        }
        const double target = out_offset_ + out_gain_ * (nval / d_eff);
        const double dy_dnum = out_gain_ * num_gain_ / d_eff;
        const double dy_dden = -out_gain_ * nval * (den_gain_ * ddeff_ddraw) / (d_eff * d_eff);
        const double vout = node_v(ctx.x, out_);
        const double ibr = ctx.x[br_.value];
        if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0) ||
            !t.add_f(br_, vout - target) || !stamp_df(t, s_br_out_, 1.0) ||
            !stamp_df(t, s_br_num_, -dy_dnum) || !stamp_df(t, s_br_den_, -dy_dden)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "divide stamp failed");
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> num_, den_, out_;
    UnknownId br_;
    double num_offset_{0.0}, num_gain_{1.0};
    double den_offset_{0.0}, den_gain_{1.0}, den_lower_limit_{1.0e-10}, den_domain_{1.0e-10};
    bool fraction_{false};
    double out_gain_{1.0}, out_offset_{0.0};
    std::optional<SlotId> s_out_br_, s_br_out_, s_br_num_, s_br_den_;
};

/* 23. Limit (in or %vd(in_p in_n), out) with C^1 smooth upper/lower saturation */
class LimitDevice final : public Device {
public:
    LimitDevice(std::span<const std::optional<UnknownId>> p, UnknownId br, const XspiceAnalogSpec& spec, CoordList& coords)
        : br_(br),
          in_offset_(get_num(spec, "in_offset", 0.0)),
          gain_(get_num(spec, "gain", 1.0)),
          out_lo_(get_num(spec, "out_lower_limit", 0.0)),
          out_hi_(get_num(spec, "out_upper_limit", 1.0)),
          limit_range_(std::max(0.0, get_num(spec, "limit_range", 1.0e-6))),
          fraction_(get_bool(spec, "fraction", false)) {
        const std::size_t g0 = (!spec.port_group_sizes.empty()) ? spec.port_group_sizes[0] : 1u;
        if (g0 >= 2u && p.size() >= 3u) {
            in_p_ = p[0];
            in_n_ = p[1];
            out_ = p[2];
        } else {
            in_p_ = p[0];
            out_ = p[1];
        }
        add_coord(coords, out_, br_);
        add_coord(coords, br_, out_);
        add_coord(coords, br_, in_p_);
        add_coord(coords, br_, in_n_);
        desc_.kind_id = "xspice.limit";
        desc_.display_name = "XSPICE Limiter";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return (bind_opt(pat, out_, br_, s_out_br_) && bind_opt(pat, br_, out_, s_br_out_) &&
                bind_opt(pat, br_, in_p_, s_br_inp_) && bind_opt(pat, br_, in_n_, s_br_inn_))
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::InvalidArgument, "missing limit slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double vin = node_v(ctx.x, in_p_) - node_v(ctx.x, in_n_);
        const double u = gain_ * (vin + in_offset_);
        const double span = std::max(0.0, out_hi_ - out_lo_);
        const double d = fraction_ ? (limit_range_ * span) : limit_range_;
        const double d_eff = (span > 0.0) ? std::min(d, 0.5 * span) : 0.0;
        double y1 = u, dy1 = 1.0, dc1 = 0.0;
        smooth_lower_corner(u, out_lo_, d_eff, y1, dy1, dc1);
        double y2 = y1, dy2 = 1.0, dc2 = 0.0;
        smooth_upper_corner(y1, out_hi_, d_eff, y2, dy2, dc2);
        const double dy_dvin = gain_ * dy2 * dy1;
        const double vout = node_v(ctx.x, out_);
        const double ibr = ctx.x[br_.value];
        if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0) ||
            !t.add_f(br_, vout - y2) || !stamp_df(t, s_br_out_, 1.0) ||
            !stamp_df(t, s_br_inp_, -dy_dvin) || !stamp_df(t, s_br_inn_, dy_dvin)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "limit stamp failed");
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> in_p_, in_n_, out_;
    UnknownId br_;
    double in_offset_{0.0}, gain_{1.0}, out_lo_{0.0}, out_hi_{1.0}, limit_range_{1.0e-6};
    bool fraction_{false};
    std::optional<SlotId> s_out_br_, s_br_out_, s_br_inp_, s_br_inn_;
};

/* 24. Pwl (in, out) smooth piecewise-linear transfer reusing smooth_relu corners */
class PwlDevice final : public Device {
public:
    PwlDevice(std::span<const std::optional<UnknownId>> p, UnknownId br, const XspiceAnalogSpec& spec, CoordList& coords)
        : in_(p[0]), out_(p[1]), br_(br),
          domain_(std::max(0.0, get_num(spec, "input_domain", 0.0))),
          fraction_(get_bool(spec, "fraction", false)) {
        if (const auto* xa = get_arr(spec, "x_array")) x_ = *xa;
        if (const auto* ya = get_arr(spec, "y_array")) y_ = *ya;
        const std::size_t n = std::min(x_.size(), y_.size());
        slopes_.assign((n > 1u) ? (n - 1u) : 0u, 0.0);
        for (std::size_t k = 0; k + 1u < n; ++k) {
            const double dx = x_[k + 1u] - x_[k];
            slopes_[k] = (std::abs(dx) > 0.0) ? ((y_[k + 1u] - y_[k]) / dx) : 0.0;
        }
        add_coord(coords, out_, br_);
        add_coord(coords, br_, out_);
        add_coord(coords, br_, in_);
        desc_.kind_id = "xspice.pwl";
        desc_.display_name = "XSPICE PWL";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return (bind_opt(pat, out_, br_, s_out_br_) && bind_opt(pat, br_, out_, s_br_out_) &&
                bind_opt(pat, br_, in_, s_br_in_))
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::InvalidArgument, "missing pwl slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double xv = node_v(ctx.x, in_);
        const std::size_t n = std::min(x_.size(), y_.size());
        double val = 0.0;
        double slope = 0.0;
        if (n == 1u) {
            val = y_[0];
        } else if (n >= 2u) {
            auto knot_d = [&](std::size_t k) noexcept -> double {
                if (!fraction_) return domain_;
                const double dl = (k > 0u) ? (x_[k] - x_[k - 1u]) : (x_[1] - x_[0]);
                const double dr = (k + 1u < n) ? (x_[k + 1u] - x_[k]) : (x_[n - 1u] - x_[n - 2u]);
                return domain_ * std::min(dl, dr);
            };
            auto d_smooth_relu = [](double u, double d) noexcept -> double {
                if (d <= 0.0) return (u > 0.0) ? 1.0 : 0.0;
                if (u <= -d) return 0.0;
                if (u >= d) return 1.0;
                return (u + d) / (2.0 * d);
            };
            val = y_.front() + slopes_.front() * (xv - x_.front());
            slope = slopes_.front();
            for (std::size_t k = 1u; k + 1u < n; ++k) {
                const double ds = slopes_[k] - slopes_[k - 1u];
                const double kd = knot_d(k);
                val += ds * smooth_relu(xv - x_[k], kd);
                slope += ds * d_smooth_relu(xv - x_[k], kd);
            }
        }
        const double vout = node_v(ctx.x, out_);
        const double ibr = ctx.x[br_.value];
        if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0) ||
            !t.add_f(br_, vout - val) || !stamp_df(t, s_br_out_, 1.0) ||
            !stamp_df(t, s_br_in_, -slope)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "pwl stamp failed");
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> in_, out_;
    UnknownId br_;
    std::vector<double> x_, y_, slopes_;
    double domain_{0.0};
    bool fraction_{false};
    std::optional<SlotId> s_out_br_, s_br_out_, s_br_in_;
};

/* 25. DDff (d_dff: data clk set reset out nout; branch-free Norton output kGout = 1000 S) */
class DDffDevice final : public Device {
public:
    DDffDevice(std::span<const std::optional<UnknownId>> p,
               const XspiceAnalogSpec& spec,
               CoordList& coords)
        : data_(p.size() > 0u ? p[0] : std::nullopt),
          clk_(p.size() > 1u ? p[1] : std::nullopt),
          set_(p.size() > 2u ? p[2] : std::nullopt),
          reset_(p.size() > 3u ? p[3] : std::nullopt),
          out_(p.size() > 4u ? p[4] : std::nullopt),
          nout_(p.size() > 5u ? p[5] : std::nullopt),
          set_null_(spec.port_is_null.size() > 2u && spec.port_is_null[2]),
          reset_null_(spec.port_is_null.size() > 3u && spec.port_is_null[3]),
          out_null_(spec.port_is_null.size() > 4u && spec.port_is_null[4]),
          nout_null_(spec.port_is_null.size() > 5u && spec.port_is_null[5]),
          ic_q_((std::llround(get_num(spec, "ic", 0.0)) == 1LL) ? 1.0 : 0.0),
          set_delay_s_(get_num(spec, "set_delay", 0.0)),
          reset_delay_s_(get_num(spec, "reset_delay", 0.0)),
          accepted_q_(ic_q_),
          trial_q_(ic_q_) {
        if (!out_null_ && out_.has_value()) {
            add_coord(coords, out_, out_);
        }
        if (!nout_null_ && nout_.has_value()) {
            add_coord(coords, nout_, nout_);
        }
        add_coord(coords, data_, data_);
        add_coord(coords, clk_, clk_);
        if (!set_null_) add_coord(coords, set_, set_);
        if (!reset_null_) add_coord(coords, reset_, reset_);
        desc_.kind_id = "xspice.d_dff";
        desc_.display_name = "XSPICE D Flip-Flop";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        bool ok = true;
        if (!out_null_ && out_.has_value()) {
            ok = ok && bind_opt(pat, out_, out_, s_out_diag_);
        }
        if (!nout_null_ && nout_.has_value()) {
            ok = ok && bind_opt(pat, nout_, nout_, s_nout_diag_);
        }
        ok = ok && bind_opt(pat, data_, data_, s_data_diag_) && bind_opt(pat, clk_, clk_, s_clk_diag_);
        if (!set_null_) ok = ok && bind_opt(pat, set_, set_, s_set_diag_);
        if (!reset_null_) ok = ok && bind_opt(pat, reset_, reset_, s_rst_diag_);
        return ok ? Diagnostic::success()
                  : Diagnostic::error(StatusCode::InvalidArgument, "missing d_dff slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        constexpr double kGin = 1.0e-12;
        constexpr double kGout = 1000.0; /* Exact Norton equivalent of kRout = 1e-3 Ohm. */
        const double v_data = node_v(ctx.x, data_);
        const double v_clk = node_v(ctx.x, clk_);
        const double v_set = set_null_ ? 0.0 : node_v(ctx.x, set_);
        const double v_rst = reset_null_ ? 0.0 : node_v(ctx.x, reset_);
        if (!stamp_f(t, data_, kGin * v_data) || !stamp_df(t, s_data_diag_, kGin) ||
            !stamp_f(t, clk_, kGin * v_clk) || !stamp_df(t, s_clk_diag_, kGin) ||
            (!set_null_ && (!stamp_f(t, set_, kGin * v_set) || !stamp_df(t, s_set_diag_, kGin))) ||
            (!reset_null_ && (!stamp_f(t, reset_, kGin * v_rst) || !stamp_df(t, s_rst_diag_, kGin)))) {
            return Diagnostic::error(StatusCode::NumericalFailure, "d_dff input shunt stamp failed");
        }

        const bool use_prev_sr = (ctx.mode == AnalysisMode::Transient && !ctx.is_dc_op && clk_initialized_);
        const double eff_set = (use_prev_sr && set_delay_s_ > 0.0) ? accepted_set_ : v_set;
        const double eff_rst = (use_prev_sr && reset_delay_s_ > 0.0) ? accepted_rst_ : v_rst;
        double q = accepted_q_;
        if (!set_null_ && eff_set > 0.5) {
            q = 1.0;
        } else if (!reset_null_ && eff_rst > 0.5) {
            q = 0.0;
        } else if (use_prev_sr && v_clk > 0.5 && accepted_clk_ <= 0.5) {
            q = (accepted_data_ > 0.5) ? 1.0 : 0.0;
        }
        trial_q_ = q;
        trial_clk_ = v_clk;
        trial_data_ = v_data;
        trial_set_ = v_set;
        trial_rst_ = v_rst;
        trial_clk_init_ = true;

        if (!out_null_ && out_.has_value()) {
            const double vout = ctx.x[out_->value];
            if (!t.add_f(*out_, kGout * (vout - q)) || !stamp_df(t, s_out_diag_, kGout)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_dff out stamp failed");
            }
        }
        if (!nout_null_ && nout_.has_value()) {
            const double vnout = ctx.x[nout_->value];
            if (!t.add_f(*nout_, kGout * (vnout - (1.0 - q))) || !stamp_df(t, s_nout_diag_, kGout)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_dff nout stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {
        accepted_q_ = trial_q_;
        accepted_clk_ = trial_clk_;
        accepted_data_ = trial_data_;
        accepted_set_ = trial_set_;
        accepted_rst_ = trial_rst_;
        clk_initialized_ = trial_clk_init_;
    }
    void rollback_trial() noexcept override {
        trial_q_ = accepted_q_;
        trial_clk_ = accepted_clk_;
        trial_data_ = accepted_data_;
        trial_set_ = accepted_set_;
        trial_rst_ = accepted_rst_;
        trial_clk_init_ = clk_initialized_;
    }
    void reset_history() noexcept override {
        accepted_q_ = ic_q_;
        trial_q_ = ic_q_;
        accepted_clk_ = 0.0;
        trial_clk_ = 0.0;
        accepted_data_ = 0.0;
        trial_data_ = 0.0;
        accepted_set_ = 0.0;
        trial_set_ = 0.0;
        accepted_rst_ = 0.0;
        trial_rst_ = 0.0;
        clk_initialized_ = false;
        trial_clk_init_ = false;
    }
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> data_, clk_, set_, reset_, out_, nout_;
    bool set_null_, reset_null_, out_null_, nout_null_;
    double ic_q_;
    double set_delay_s_{0.0}, reset_delay_s_{0.0};
    double accepted_q_{0.0}, trial_q_{0.0};
    double accepted_clk_{0.0}, trial_clk_{0.0};
    double accepted_data_{0.0}, trial_data_{0.0};
    double accepted_set_{0.0}, trial_set_{0.0};
    double accepted_rst_{0.0}, trial_rst_{0.0};
    bool clk_initialized_{false}, trial_clk_init_{false};
    std::optional<SlotId> s_out_diag_, s_nout_diag_;
    std::optional<SlotId> s_data_diag_, s_clk_diag_, s_set_diag_, s_rst_diag_;
};

/* 26. DFdiv (d_fdiv: freq_in freq_out; 1 branch unknown) */
class DFdivDevice final : public Device {
public:
    DFdivDevice(std::span<const std::optional<UnknownId>> p,
                UnknownId br,
                const XspiceAnalogSpec& spec,
                CoordList& coords)
        : in_(p.size() > 0u ? p[0] : std::nullopt),
          out_(p.size() > 1u ? p[1] : std::nullopt),
          br_(br),
          div_factor_(std::max(1LL, std::llround(get_num(spec, "div_factor", 2.0)))),
          high_cycles_(std::clamp(std::llround(get_num(spec, "high_cycles", 1.0)), 1LL, div_factor_)),
          i_count_(((std::llround(get_num(spec, "i_count", 0.0)) % div_factor_) + div_factor_) % div_factor_),
          accepted_count_(i_count_),
          trial_count_(i_count_) {
        add_coord(coords, out_, br_);
        add_coord(coords, br_, out_);
        desc_.kind_id = "xspice.d_fdiv";
        desc_.display_name = "XSPICE Digital Frequency Divider";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return (bind_opt(pat, out_, br_, s_out_br_) && bind_opt(pat, br_, out_, s_br_out_))
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::InvalidArgument, "missing d_fdiv slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double vin = node_v(ctx.x, in_);
        const double vout = node_v(ctx.x, out_);
        const double ibr = ctx.x[br_.value];

        long long cnt = accepted_count_;
        if (ctx.mode == AnalysisMode::Transient && !ctx.is_dc_op && in_initialized_ && vin > 0.5 && accepted_in_ <= 0.5) {
            cnt = (accepted_count_ + 1LL) % div_factor_;
        }
        trial_count_ = cnt;
        trial_in_ = vin;
        trial_in_init_ = true;
        const double q = (cnt < high_cycles_) ? 1.0 : 0.0;

        if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0) ||
            !t.add_f(br_, vout - q) || !stamp_df(t, s_br_out_, 1.0)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "d_fdiv stamp failed");
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {
        accepted_count_ = trial_count_;
        accepted_in_ = trial_in_;
        in_initialized_ = trial_in_init_;
    }
    void rollback_trial() noexcept override {
        trial_count_ = accepted_count_;
        trial_in_ = accepted_in_;
        trial_in_init_ = in_initialized_;
    }
    void reset_history() noexcept override {
        accepted_count_ = i_count_;
        trial_count_ = i_count_;
        accepted_in_ = 0.0;
        trial_in_ = 0.0;
        in_initialized_ = false;
        trial_in_init_ = false;
    }
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> in_, out_;
    UnknownId br_;
    long long div_factor_, high_cycles_, i_count_;
    long long accepted_count_{0}, trial_count_{0};
    double accepted_in_{0.0}, trial_in_{0.0};
    bool in_initialized_{false}, trial_in_init_{false};
    std::optional<SlotId> s_out_br_, s_br_out_;
};

/* 27. DOsc (d_osc: cntl_in out; 1 branch unknown phase-integrating VCO) */
class DOscDevice final : public Device {
public:
    DOscDevice(std::span<const std::optional<UnknownId>> p,
               UnknownId br,
               const XspiceAnalogSpec& spec,
               CoordList& coords)
        : in_(p.size() > 0u ? p[0] : std::nullopt),
          out_(p.size() > 1u ? p[1] : std::nullopt),
          br_(br),
          duty_(std::clamp(get_num(spec, "duty_cycle", 0.5), 1.0e-4, 1.0 - 1.0e-4)),
          init_phase_(std::fmod(std::fmod(get_num(spec, "init_phase", 0.0) / 360.0, 1.0) + 1.0, 1.0)),
          accepted_phase_(init_phase_),
          trial_phase_(init_phase_) {
        if (const auto it = spec.arr_params.find("cntl_array"); it != spec.arr_params.end()) {
            cntl_ = it->second;
        }
        if (const auto it = spec.arr_params.find("freq_array"); it != spec.arr_params.end()) {
            freq_ = it->second;
        }
        add_coord(coords, out_, br_);
        add_coord(coords, br_, out_);
        desc_.kind_id = "xspice.d_osc";
        desc_.display_name = "XSPICE Controlled Digital Oscillator";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        return (bind_opt(pat, out_, br_, s_out_br_) && bind_opt(pat, br_, out_, s_br_out_))
                   ? Diagnostic::success()
                   : Diagnostic::error(StatusCode::InvalidArgument, "missing d_osc slot");
    }
    double eval_freq_hz(double vc) const noexcept {
        const std::size_t n = std::min(cntl_.size(), freq_.size());
        if (n == 0u) return 1.0e6;
        if (n == 1u) return std::max(0.0, freq_[0]);
        std::size_t seg = 0u;
        if (vc <= cntl_.front()) {
            seg = 0u;
        } else if (vc >= cntl_.back()) {
            seg = n - 2u;
        } else {
            for (std::size_t i = 0u; i + 1u < n; ++i) {
                if (vc <= cntl_[i + 1u]) {
                    seg = i;
                    break;
                }
            }
        }
        const double dx = cntl_[seg + 1u] - cntl_[seg];
        const double t = (std::abs(dx) > 1.0e-30) ? ((vc - cntl_[seg]) / dx) : 0.0;
        const double f = freq_[seg] + t * (freq_[seg + 1u] - freq_[seg]);
        return std::max(0.0, f);
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double vc = node_v(ctx.x, in_);
        const double vout = node_v(ctx.x, out_);
        const double ibr = ctx.x[br_.value];

        double phase = accepted_phase_;
        if (ctx.mode == AnalysisMode::Transient && !ctx.is_dc_op) {
            const double dt = std::max(0.0, ctx.time_s - accepted_time_);
            const double f_hz = eval_freq_hz(vc);
            phase = std::fmod(accepted_phase_ + f_hz * dt, 1.0);
            if (phase < 0.0) phase += 1.0;
            trial_time_ = ctx.time_s;
        } else {
            trial_time_ = 0.0;
        }
        trial_phase_ = phase;
        const double q = (phase < duty_) ? 1.0 : 0.0;

        if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0) ||
            !t.add_f(br_, vout - q) || !stamp_df(t, s_br_out_, 1.0)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "d_osc stamp failed");
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {
        accepted_phase_ = trial_phase_;
        accepted_time_ = trial_time_;
    }
    void rollback_trial() noexcept override {
        trial_phase_ = accepted_phase_;
        trial_time_ = accepted_time_;
    }
    void reset_history() noexcept override {
        accepted_phase_ = init_phase_;
        trial_phase_ = init_phase_;
        accepted_time_ = 0.0;
        trial_time_ = 0.0;
    }
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> in_, out_;
    UnknownId br_;
    std::vector<double> cntl_, freq_;
    double duty_, init_phase_;
    double accepted_phase_{0.0}, trial_phase_{0.0};
    double accepted_time_{0.0}, trial_time_{0.0};
    std::optional<SlotId> s_out_br_, s_br_out_;
};

/* 28. DJkff (d_jkff: j k clk set reset out nout; branch-free Norton output kGout = 1000 S) */
class DJkffDevice final : public Device {
public:
    DJkffDevice(std::span<const std::optional<UnknownId>> p,
                const XspiceAnalogSpec& spec,
                CoordList& coords)
        : j_(p.size() > 0u ? p[0] : std::nullopt),
          k_(p.size() > 1u ? p[1] : std::nullopt),
          clk_(p.size() > 2u ? p[2] : std::nullopt),
          set_(p.size() > 3u ? p[3] : std::nullopt),
          reset_(p.size() > 4u ? p[4] : std::nullopt),
          out_(p.size() > 5u ? p[5] : std::nullopt),
          nout_(p.size() > 6u ? p[6] : std::nullopt),
          set_null_(spec.port_is_null.size() > 3u && spec.port_is_null[3]),
          reset_null_(spec.port_is_null.size() > 4u && spec.port_is_null[4]),
          out_null_(spec.port_is_null.size() > 5u && spec.port_is_null[5]),
          nout_null_(spec.port_is_null.size() > 6u && spec.port_is_null[6]),
          ic_q_((std::llround(get_num(spec, "ic", 0.0)) == 1LL) ? 1.0 : 0.0),
          set_delay_s_(get_num(spec, "set_delay", 0.0)),
          reset_delay_s_(get_num(spec, "reset_delay", 0.0)),
          accepted_q_(ic_q_),
          trial_q_(ic_q_) {
        if (!out_null_ && out_.has_value()) {
            add_coord(coords, out_, out_);
        }
        if (!nout_null_ && nout_.has_value()) {
            add_coord(coords, nout_, nout_);
        }
        add_coord(coords, j_, j_);
        add_coord(coords, k_, k_);
        add_coord(coords, clk_, clk_);
        if (!set_null_) add_coord(coords, set_, set_);
        if (!reset_null_) add_coord(coords, reset_, reset_);
        desc_.kind_id = "xspice.d_jkff";
        desc_.display_name = "XSPICE JK Flip-Flop";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        bool ok = true;
        if (!out_null_ && out_.has_value()) {
            ok = ok && bind_opt(pat, out_, out_, s_out_diag_);
        }
        if (!nout_null_ && nout_.has_value()) {
            ok = ok && bind_opt(pat, nout_, nout_, s_nout_diag_);
        }
        ok = ok && bind_opt(pat, j_, j_, s_j_diag_) && bind_opt(pat, k_, k_, s_k_diag_) &&
             bind_opt(pat, clk_, clk_, s_clk_diag_);
        if (!set_null_) ok = ok && bind_opt(pat, set_, set_, s_set_diag_);
        if (!reset_null_) ok = ok && bind_opt(pat, reset_, reset_, s_rst_diag_);
        return ok ? Diagnostic::success()
                  : Diagnostic::error(StatusCode::InvalidArgument, "missing d_jkff slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        constexpr double kGin = 1.0e-12;
        constexpr double kGout = 1000.0; /* Exact Norton equivalent of kRout = 1e-3 Ohm. */
        const double v_j = node_v(ctx.x, j_);
        const double v_k = node_v(ctx.x, k_);
        const double v_clk = node_v(ctx.x, clk_);
        const double v_set = set_null_ ? 0.0 : node_v(ctx.x, set_);
        const double v_rst = reset_null_ ? 0.0 : node_v(ctx.x, reset_);
        if (!stamp_f(t, j_, kGin * v_j) || !stamp_df(t, s_j_diag_, kGin) ||
            !stamp_f(t, k_, kGin * v_k) || !stamp_df(t, s_k_diag_, kGin) ||
            !stamp_f(t, clk_, kGin * v_clk) || !stamp_df(t, s_clk_diag_, kGin) ||
            (!set_null_ && (!stamp_f(t, set_, kGin * v_set) || !stamp_df(t, s_set_diag_, kGin))) ||
            (!reset_null_ && (!stamp_f(t, reset_, kGin * v_rst) || !stamp_df(t, s_rst_diag_, kGin)))) {
            return Diagnostic::error(StatusCode::NumericalFailure, "d_jkff input shunt stamp failed");
        }

        const bool use_prev_sr = (ctx.mode == AnalysisMode::Transient && !ctx.is_dc_op && clk_initialized_);
        const double eff_set = (use_prev_sr && set_delay_s_ > 0.0) ? accepted_set_ : v_set;
        const double eff_rst = (use_prev_sr && reset_delay_s_ > 0.0) ? accepted_rst_ : v_rst;
        double q = accepted_q_;
        if (!set_null_ && eff_set > 0.5) {
            q = 1.0;
        } else if (!reset_null_ && eff_rst > 0.5) {
            q = 0.0;
        } else if (use_prev_sr && v_clk > 0.5 && accepted_clk_ <= 0.5) {
            const bool jh = (accepted_j_ > 0.5);
            const bool kh = (accepted_k_ > 0.5);
            if (jh && kh) q = 1.0 - accepted_q_;
            else if (jh) q = 1.0;
            else if (kh) q = 0.0;
        }
        trial_q_ = q;
        trial_j_ = v_j;
        trial_k_ = v_k;
        trial_clk_ = v_clk;
        trial_set_ = v_set;
        trial_rst_ = v_rst;
        trial_clk_init_ = true;

        if (!out_null_ && out_.has_value()) {
            const double vout = ctx.x[out_->value];
            if (!t.add_f(*out_, kGout * (vout - q)) || !stamp_df(t, s_out_diag_, kGout)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_jkff out stamp failed");
            }
        }
        if (!nout_null_ && nout_.has_value()) {
            const double vnout = ctx.x[nout_->value];
            if (!t.add_f(*nout_, kGout * (vnout - (1.0 - q))) || !stamp_df(t, s_nout_diag_, kGout)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_jkff nout stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {
        accepted_q_ = trial_q_;
        accepted_j_ = trial_j_;
        accepted_k_ = trial_k_;
        accepted_clk_ = trial_clk_;
        accepted_set_ = trial_set_;
        accepted_rst_ = trial_rst_;
        clk_initialized_ = trial_clk_init_;
    }
    void rollback_trial() noexcept override {
        trial_q_ = accepted_q_;
        trial_j_ = accepted_j_;
        trial_k_ = accepted_k_;
        trial_clk_ = accepted_clk_;
        trial_set_ = accepted_set_;
        trial_rst_ = accepted_rst_;
        trial_clk_init_ = clk_initialized_;
    }
    void reset_history() noexcept override {
        accepted_q_ = ic_q_;
        trial_q_ = ic_q_;
        accepted_j_ = 0.0;
        trial_j_ = 0.0;
        accepted_k_ = 0.0;
        trial_k_ = 0.0;
        accepted_clk_ = 0.0;
        trial_clk_ = 0.0;
        accepted_set_ = 0.0;
        trial_set_ = 0.0;
        accepted_rst_ = 0.0;
        trial_rst_ = 0.0;
        clk_initialized_ = false;
        trial_clk_init_ = false;
    }
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> j_, k_, clk_, set_, reset_, out_, nout_;
    bool set_null_, reset_null_, out_null_, nout_null_;
    double ic_q_;
    double set_delay_s_{0.0}, reset_delay_s_{0.0};
    double accepted_q_{0.0}, trial_q_{0.0};
    double accepted_j_{0.0}, trial_j_{0.0};
    double accepted_k_{0.0}, trial_k_{0.0};
    double accepted_clk_{0.0}, trial_clk_{0.0};
    double accepted_set_{0.0}, trial_set_{0.0};
    double accepted_rst_{0.0}, trial_rst_{0.0};
    bool clk_initialized_{false}, trial_clk_init_{false};
    std::optional<SlotId> s_out_diag_, s_nout_diag_;
    std::optional<SlotId> s_j_diag_, s_k_diag_, s_clk_diag_, s_set_diag_, s_rst_diag_;
};

/* 29. DDlatch (d_dlatch: data enable set reset out nout; 2 branch unknowns) */
class DDlatchDevice final : public Device {
public:
    DDlatchDevice(std::span<const std::optional<UnknownId>> p,
                  std::span<const UnknownId> brs,
                  const XspiceAnalogSpec& spec,
                  CoordList& coords)
        : data_(p.size() > 0u ? p[0] : std::nullopt),
          en_(p.size() > 1u ? p[1] : std::nullopt),
          set_(p.size() > 2u ? p[2] : std::nullopt),
          reset_(p.size() > 3u ? p[3] : std::nullopt),
          out_(p.size() > 4u ? p[4] : std::nullopt),
          nout_(p.size() > 5u ? p[5] : std::nullopt),
          br_out_(brs[0]),
          br_nout_(brs[1]),
          set_null_(spec.port_is_null.size() > 2u && spec.port_is_null[2]),
          reset_null_(spec.port_is_null.size() > 3u && spec.port_is_null[3]),
          out_null_(spec.port_is_null.size() > 4u && spec.port_is_null[4]),
          nout_null_(spec.port_is_null.size() > 5u && spec.port_is_null[5]),
          ic_q_((std::llround(get_num(spec, "ic", 0.0)) == 1LL) ? 1.0 : 0.0),
          accepted_q_(ic_q_),
          trial_q_(ic_q_) {
        if (!out_null_ && out_.has_value()) {
            add_coord(coords, out_, br_out_);
            add_coord(coords, br_out_, out_);
        }
        add_coord(coords, br_out_, br_out_);
        if (!nout_null_ && nout_.has_value()) {
            add_coord(coords, nout_, br_nout_);
            add_coord(coords, br_nout_, nout_);
        }
        add_coord(coords, br_nout_, br_nout_);
        add_coord(coords, data_, data_);
        add_coord(coords, en_, en_);
        if (!set_null_) add_coord(coords, set_, set_);
        if (!reset_null_) add_coord(coords, reset_, reset_);
        desc_.kind_id = "xspice.d_dlatch";
        desc_.display_name = "XSPICE D Latch";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        bool ok = true;
        if (!out_null_ && out_.has_value()) {
            ok = ok && bind_opt(pat, out_, br_out_, s_out_br_) && bind_opt(pat, br_out_, out_, s_br_out_) &&
                 bind_opt(pat, br_out_, br_out_, s_br_out_diag_);
        } else {
            ok = ok && bind_opt(pat, br_out_, br_out_, s_br_out_dummy_);
        }
        if (!nout_null_ && nout_.has_value()) {
            ok = ok && bind_opt(pat, nout_, br_nout_, s_nout_br_) && bind_opt(pat, br_nout_, nout_, s_br_nout_) &&
                 bind_opt(pat, br_nout_, br_nout_, s_br_nout_diag_);
        } else {
            ok = ok && bind_opt(pat, br_nout_, br_nout_, s_br_nout_dummy_);
        }
        ok = ok && bind_opt(pat, data_, data_, s_data_diag_) && bind_opt(pat, en_, en_, s_en_diag_);
        if (!set_null_) ok = ok && bind_opt(pat, set_, set_, s_set_diag_);
        if (!reset_null_) ok = ok && bind_opt(pat, reset_, reset_, s_rst_diag_);
        return ok ? Diagnostic::success()
                  : Diagnostic::error(StatusCode::InvalidArgument, "missing d_dlatch slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        constexpr double kGin = 1.0e-12;
        constexpr double kRout = 1.0e-3;
        const double v_data = node_v(ctx.x, data_);
        const double v_en = node_v(ctx.x, en_);
        const double v_set = set_null_ ? 0.0 : node_v(ctx.x, set_);
        const double v_rst = reset_null_ ? 0.0 : node_v(ctx.x, reset_);
        if (!stamp_f(t, data_, kGin * v_data) || !stamp_df(t, s_data_diag_, kGin) ||
            !stamp_f(t, en_, kGin * v_en) || !stamp_df(t, s_en_diag_, kGin) ||
            (!set_null_ && (!stamp_f(t, set_, kGin * v_set) || !stamp_df(t, s_set_diag_, kGin))) ||
            (!reset_null_ && (!stamp_f(t, reset_, kGin * v_rst) || !stamp_df(t, s_rst_diag_, kGin)))) {
            return Diagnostic::error(StatusCode::NumericalFailure, "d_dlatch input shunt stamp failed");
        }

        double q = accepted_q_;
        if (!set_null_ && v_set > 0.5) {
            q = 1.0;
        } else if (!reset_null_ && v_rst > 0.5) {
            q = 0.0;
        } else if (v_en > 0.5) {
            const double d_src = (ctx.mode == AnalysisMode::Transient && !ctx.is_dc_op && data_initialized_)
                                     ? accepted_data_
                                     : v_data;
            q = (d_src > 0.5) ? 1.0 : 0.0;
        }
        trial_q_ = q;
        trial_data_ = v_data;
        trial_data_init_ = true;

        if (!out_null_ && out_.has_value()) {
            const double vout = node_v(ctx.x, out_);
            const double ibr = ctx.x[br_out_.value];
            if (!stamp_f(t, out_, ibr) || !stamp_df(t, s_out_br_, 1.0) ||
                !t.add_f(br_out_, vout - q - kRout * ibr) || !stamp_df(t, s_br_out_, 1.0) ||
                !stamp_df(t, s_br_out_diag_, -kRout)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_dlatch out stamp failed");
            }
        } else {
            const double ibr = ctx.x[br_out_.value];
            if (!t.add_f(br_out_, ibr) || !stamp_df(t, s_br_out_dummy_, 1.0)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_dlatch dummy out stamp failed");
            }
        }
        if (!nout_null_ && nout_.has_value()) {
            const double vnout = node_v(ctx.x, nout_);
            const double ibr = ctx.x[br_nout_.value];
            if (!stamp_f(t, nout_, ibr) || !stamp_df(t, s_nout_br_, 1.0) ||
                !t.add_f(br_nout_, vnout - (1.0 - q) - kRout * ibr) || !stamp_df(t, s_br_nout_, 1.0) ||
                !stamp_df(t, s_br_nout_diag_, -kRout)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_dlatch nout stamp failed");
            }
        } else {
            const double ibr = ctx.x[br_nout_.value];
            if (!t.add_f(br_nout_, ibr) || !stamp_df(t, s_br_nout_dummy_, 1.0)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_dlatch dummy nout stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {
        accepted_q_ = trial_q_;
        accepted_data_ = trial_data_;
        data_initialized_ = trial_data_init_;
    }
    void rollback_trial() noexcept override {
        trial_q_ = accepted_q_;
        trial_data_ = accepted_data_;
        trial_data_init_ = data_initialized_;
    }
    void reset_history() noexcept override {
        accepted_q_ = ic_q_;
        trial_q_ = ic_q_;
        accepted_data_ = 0.0;
        trial_data_ = 0.0;
        data_initialized_ = false;
        trial_data_init_ = false;
    }
private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> data_, en_, set_, reset_, out_, nout_;
    UnknownId br_out_, br_nout_;
    bool set_null_, reset_null_, out_null_, nout_null_;
    double ic_q_;
    double accepted_q_{0.0}, trial_q_{0.0};
    double accepted_data_{0.0}, trial_data_{0.0};
    bool data_initialized_{false}, trial_data_init_{false};
    std::optional<SlotId> s_out_br_, s_br_out_, s_br_out_diag_, s_br_out_dummy_;
    std::optional<SlotId> s_nout_br_, s_br_nout_, s_br_nout_diag_, s_br_nout_dummy_;
    std::optional<SlotId> s_data_diag_, s_en_diag_, s_set_diag_, s_rst_diag_;
};

/* 30. FileSource (filesource: single-ended or %vd differential vector output from external file) */
class FileSourceDevice final : public Device {
public:
    FileSourceDevice(std::span<const std::optional<UnknownId>> p,
                     std::span<const UnknownId> brs,
                     const XspiceAnalogSpec& spec,
                     CoordList& coords)
        : diff_ports_(get_bool(spec, "__diff_ports", false)),
          time_offset_(get_num(spec, "timeoffset", 0.0)),
          time_scale_(get_num(spec, "timescale", 1.0)),
          ampl_step_(get_bool(spec, "amplstep", false)),
          brs_(brs.begin(), brs.end()),
          rows_(spec.table_rows) {
        if (const auto* ao = get_arr(spec, "amploffset")) ampl_offset_ = *ao;
        if (const auto* asc = get_arr(spec, "amplscale")) ampl_scale_ = *asc;
        if (get_bool(spec, "timerelative", false) && !rows_.empty()) {
            double t_acc = 0.0;
            for (auto& r : rows_) {
                if (!r.empty()) {
                    t_acc += r[0];
                    r[0] = t_acc;
                }
            }
        }
        const std::size_t n_ch = brs_.size();
        pos_.resize(n_ch);
        neg_.resize(n_ch);
        ch_null_.assign(n_ch, false);
        for (std::size_t ch = 0u; ch < n_ch; ++ch) {
            if (diff_ports_) {
                const std::size_t ip = 2u * ch;
                const std::size_t in = 2u * ch + 1u;
                pos_[ch] = (ip < p.size()) ? p[ip] : std::nullopt;
                neg_[ch] = (in < p.size()) ? p[in] : std::nullopt;
                const bool p_null = (ip < spec.port_is_null.size() && spec.port_is_null[ip]);
                const bool n_null = (in < spec.port_is_null.size() && spec.port_is_null[in]);
                ch_null_[ch] = (p_null && n_null) || (!pos_[ch].has_value() && !neg_[ch].has_value());
            } else {
                pos_[ch] = (ch < p.size()) ? p[ch] : std::nullopt;
                neg_[ch] = std::nullopt;
                const bool p_null = (ch < spec.port_is_null.size() && spec.port_is_null[ch]);
                ch_null_[ch] = p_null || !pos_[ch].has_value();
            }
            if (!ch_null_[ch]) {
                add_coord(coords, pos_[ch], brs_[ch]);
                add_coord(coords, neg_[ch], brs_[ch]);
                add_coord(coords, brs_[ch], pos_[ch]);
                add_coord(coords, brs_[ch], neg_[ch]);
            } else {
                add_coord(coords, brs_[ch], brs_[ch]);
            }
        }
        desc_.kind_id = "xspice.filesource";
        desc_.display_name = "XSPICE File Stimulus Source";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        const std::size_t n_ch = brs_.size();
        s_p_br_.resize(n_ch);
        s_n_br_.resize(n_ch);
        s_br_p_.resize(n_ch);
        s_br_n_.resize(n_ch);
        s_br_dummy_.resize(n_ch);
        bool ok = true;
        for (std::size_t ch = 0u; ch < n_ch; ++ch) {
            if (!ch_null_[ch]) {
                ok = ok && bind_opt(pat, pos_[ch], brs_[ch], s_p_br_[ch]) &&
                     bind_opt(pat, neg_[ch], brs_[ch], s_n_br_[ch]) &&
                     bind_opt(pat, brs_[ch], pos_[ch], s_br_p_[ch]) &&
                     bind_opt(pat, brs_[ch], neg_[ch], s_br_n_[ch]);
            } else {
                ok = ok && bind_opt(pat, brs_[ch], brs_[ch], s_br_dummy_[ch]);
            }
        }
        return ok ? Diagnostic::success()
                  : Diagnostic::error(StatusCode::InvalidArgument, "missing filesource slot");
    }
    double eval_channel(std::size_t ch, double sim_t) const noexcept {
        const double off = (ch < ampl_offset_.size())
                               ? ampl_offset_[ch]
                               : (ampl_offset_.empty() ? 0.0 : ampl_offset_.back());
        const double scl = (ch < ampl_scale_.size())
                               ? ampl_scale_[ch]
                               : (ampl_scale_.empty() ? 1.0 : ampl_scale_.back());
        if (rows_.empty()) return off;
        const double t_scaled = (std::abs(time_scale_) > 1.0e-30)
                                    ? ((sim_t - time_offset_) / time_scale_)
                                    : 0.0;
        const std::size_t col = ch + 1u;
        auto col_val = [&](std::size_t r) noexcept -> double {
            return (col < rows_[r].size()) ? rows_[r][col] : 0.0;
        };
        double raw = col_val(0u);
        if (t_scaled <= rows_.front()[0]) {
            raw = col_val(0u);
        } else if (t_scaled >= rows_.back()[0]) {
            raw = col_val(rows_.size() - 1u);
        } else {
            for (std::size_t r = 0u; r + 1u < rows_.size(); ++r) {
                const double t0 = rows_[r][0];
                const double t1 = rows_[r + 1u][0];
                if (t_scaled >= t0 && t_scaled <= t1) {
                    if (ampl_step_) {
                        raw = col_val(r);
                    } else {
                        const double dt = t1 - t0;
                        const double a = (dt > 0.0) ? ((t_scaled - t0) / dt) : 0.0;
                        raw = col_val(r) + a * (col_val(r + 1u) - col_val(r));
                    }
                    break;
                }
            }
        }
        return off + scl * raw;
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double sim_t = (ctx.mode == AnalysisMode::Transient && !ctx.is_dc_op) ? ctx.time_s : 0.0;
        for (std::size_t ch = 0u; ch < brs_.size(); ++ch) {
            const double ibr = ctx.x[brs_[ch].value];
            if (ch_null_[ch]) {
                if (!t.add_f(brs_[ch], ibr) || !stamp_df(t, s_br_dummy_[ch], 1.0)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "filesource dummy stamp failed");
                }
                continue;
            }
            const double v_target = eval_channel(ch, sim_t);
            const double vd = node_v(ctx.x, pos_[ch]) - node_v(ctx.x, neg_[ch]);
            if (!stamp_f(t, pos_[ch], ibr) || !stamp_f(t, neg_[ch], -ibr) ||
                !stamp_df(t, s_p_br_[ch], 1.0) || !stamp_df(t, s_n_br_[ch], -1.0) ||
                !t.add_f(brs_[ch], vd - v_target) ||
                !stamp_df(t, s_br_p_[ch], 1.0) || !stamp_df(t, s_br_n_[ch], -1.0)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "filesource stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    bool diff_ports_{false};
    double time_offset_{0.0}, time_scale_{1.0};
    bool ampl_step_{false};
    std::vector<double> ampl_offset_, ampl_scale_;
    std::vector<std::optional<UnknownId>> pos_, neg_;
    std::vector<bool> ch_null_;
    std::vector<UnknownId> brs_;
    std::vector<std::vector<double>> rows_;
    std::vector<std::optional<SlotId>> s_p_br_, s_n_br_, s_br_p_, s_br_n_, s_br_dummy_;
};

/* 31. DSource (d_source: vector digital stimulus output driven from external file) */
class DSourceDevice final : public Device {
public:
    DSourceDevice(std::span<const std::optional<UnknownId>> p,
                  std::span<const UnknownId> brs,
                  const XspiceAnalogSpec& spec,
                  CoordList& coords)
        : out_(p.begin(), p.end()),
          brs_(brs.begin(), brs.end()),
          rows_(spec.table_rows) {
        const std::size_t n_ch = std::min(out_.size(), brs_.size());
        ch_null_.assign(n_ch, false);
        for (std::size_t ch = 0u; ch < n_ch; ++ch) {
            const bool is_null = (ch < spec.port_is_null.size() && spec.port_is_null[ch]) || !out_[ch].has_value();
            ch_null_[ch] = is_null;
            if (!is_null) {
                add_coord(coords, out_[ch], brs_[ch]);
                add_coord(coords, brs_[ch], out_[ch]);
            } else {
                add_coord(coords, brs_[ch], brs_[ch]);
            }
        }
        desc_.kind_id = "xspice.d_source";
        desc_.display_name = "XSPICE Digital Vector Source";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        const std::size_t n_ch = ch_null_.size();
        s_out_br_.resize(n_ch);
        s_br_out_.resize(n_ch);
        s_br_dummy_.resize(n_ch);
        bool ok = true;
        for (std::size_t ch = 0u; ch < n_ch; ++ch) {
            if (!ch_null_[ch]) {
                ok = ok && bind_opt(pat, out_[ch], brs_[ch], s_out_br_[ch]) &&
                     bind_opt(pat, brs_[ch], out_[ch], s_br_out_[ch]);
            } else {
                ok = ok && bind_opt(pat, brs_[ch], brs_[ch], s_br_dummy_[ch]);
            }
        }
        return ok ? Diagnostic::success()
                  : Diagnostic::error(StatusCode::InvalidArgument, "missing d_source slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double sim_t = (ctx.mode == AnalysisMode::Transient && !ctx.is_dc_op) ? ctx.time_s : 0.0;
        std::size_t row_idx = 0u;
        if (!rows_.empty()) {
            for (std::size_t r = 0u; r < rows_.size(); ++r) {
                if (!rows_[r].empty() && rows_[r][0] <= sim_t + 1.0e-18) {
                    row_idx = r;
                } else {
                    break;
                }
            }
        }
        for (std::size_t ch = 0u; ch < ch_null_.size(); ++ch) {
            const double ibr = ctx.x[brs_[ch].value];
            if (ch_null_[ch]) {
                if (!t.add_f(brs_[ch], ibr) || !stamp_df(t, s_br_dummy_[ch], 1.0)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "d_source dummy stamp failed");
                }
                continue;
            }
            const double v_target = (!rows_.empty() && (ch + 1u) < rows_[row_idx].size())
                                        ? rows_[row_idx][ch + 1u]
                                        : 0.0;
            const double vo = node_v(ctx.x, out_[ch]);
            if (!stamp_f(t, out_[ch], ibr) || !stamp_df(t, s_out_br_[ch], 1.0) ||
                !t.add_f(brs_[ch], vo - v_target) || !stamp_df(t, s_br_out_[ch], 1.0)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_source stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::vector<std::optional<UnknownId>> out_;
    std::vector<UnknownId> brs_;
    std::vector<bool> ch_null_;
    std::vector<std::vector<double>> rows_;
    std::vector<std::optional<SlotId>> s_out_br_, s_br_out_, s_br_dummy_;
};

/* 32. DState (d_state: [in...] clk reset [out...]; clean-room FSM from state_file) */
class DStateDevice final : public Device {
public:
    struct Transition {
        std::vector<std::int8_t> in_mask; /* -1 wildcard, 0 low, 1 high */
        int next_state{0};
    };
    struct StateDef {
        std::vector<double> outputs;
        std::vector<Transition> trans;
    };

    DStateDevice(std::span<const std::optional<UnknownId>> p,
                 std::span<const UnknownId> brs,
                 const XspiceAnalogSpec& spec,
                 CoordList& coords)
        : brs_(brs.begin(), brs.end()),
          reset_state_(static_cast<int>(std::llround(get_num(spec, "reset_state", 0.0)))),
          accepted_state_(reset_state_),
          trial_state_(reset_state_) {
        auto group_start = [&](std::size_t g) noexcept -> std::size_t {
            std::size_t off = 0u;
            for (std::size_t i = 0u; i < g && i < spec.port_group_sizes.size(); ++i) off += spec.port_group_sizes[i];
            return off;
        };
        if (!spec.port_group_sizes.empty()) {
            const std::size_t nin = spec.port_group_sizes[0];
            for (std::size_t i = 0u; i < nin && i < p.size(); ++i) ins_.push_back(p[i]);
        }
        if (spec.port_group_sizes.size() > 1u && spec.port_group_sizes[1] > 0u) {
            const std::size_t off = group_start(1u);
            if (off < p.size() && (off >= spec.port_is_null.size() || !spec.port_is_null[off])) clk_ = p[off];
        }
        if (spec.port_group_sizes.size() > 2u && spec.port_group_sizes[2] > 0u) {
            const std::size_t off = group_start(2u);
            if (off < p.size() && (off >= spec.port_is_null.size() || !spec.port_is_null[off])) reset_ = p[off];
        }
        if (spec.port_group_sizes.size() > 3u) {
            const std::size_t off = group_start(3u);
            const std::size_t nout = spec.port_group_sizes[3];
            for (std::size_t i = 0u; i < nout && off + i < p.size(); ++i) {
                outs_.push_back(p[off + i]);
                const bool is_null = (off + i < spec.port_is_null.size() && spec.port_is_null[off + i]) || !p[off + i].has_value();
                out_null_.push_back(is_null);
            }
        }
        parse_state_table(spec.state_lines);
        accepted_in_.assign(ins_.size(), 0.0);
        trial_in_.assign(ins_.size(), 0.0);
        for (const auto& u : ins_) add_coord(coords, u, u);
        add_coord(coords, clk_, clk_);
        add_coord(coords, reset_, reset_);
        for (std::size_t k = 0u; k < outs_.size() && k < brs_.size(); ++k) {
            if (!out_null_[k]) {
                add_coord(coords, outs_[k], brs_[k]);
                add_coord(coords, brs_[k], outs_[k]);
            }
            add_coord(coords, brs_[k], brs_[k]);
        }
        desc_.kind_id = "xspice.d_state";
        desc_.display_name = "XSPICE Digital State Machine";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        bool ok = true;
        s_in_diag_.resize(ins_.size());
        for (std::size_t i = 0u; i < ins_.size(); ++i) ok = ok && bind_opt(pat, ins_[i], ins_[i], s_in_diag_[i]);
        ok = ok && bind_opt(pat, clk_, clk_, s_clk_diag_) && bind_opt(pat, reset_, reset_, s_rst_diag_);
        const std::size_t n = std::min(outs_.size(), brs_.size());
        s_out_br_.resize(n);
        s_br_out_.resize(n);
        s_br_diag_.resize(n);
        for (std::size_t k = 0u; k < n; ++k) {
            if (!out_null_[k]) {
                ok = ok && bind_opt(pat, outs_[k], brs_[k], s_out_br_[k]) &&
                     bind_opt(pat, brs_[k], outs_[k], s_br_out_[k]);
            }
            ok = ok && bind_opt(pat, brs_[k], brs_[k], s_br_diag_[k]);
        }
        return ok ? Diagnostic::success() : Diagnostic::error(StatusCode::InvalidArgument, "missing d_state slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        constexpr double kGin = 1.0e-12;
        constexpr double kRout = 1.0e-3;
        for (std::size_t i = 0u; i < ins_.size(); ++i) {
            const double vi = node_v(ctx.x, ins_[i]);
            trial_in_[i] = vi;
            if (!stamp_f(t, ins_[i], kGin * vi) || !stamp_df(t, s_in_diag_[i], kGin)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_state input stamp failed");
            }
        }
        const double v_clk = node_v(ctx.x, clk_);
        const double v_rst = node_v(ctx.x, reset_);
        if (!stamp_f(t, clk_, kGin * v_clk) || !stamp_df(t, s_clk_diag_, kGin) ||
            !stamp_f(t, reset_, kGin * v_rst) || !stamp_df(t, s_rst_diag_, kGin)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "d_state ctrl stamp failed");
        }

        int st = accepted_state_;
        if (reset_.has_value() && v_rst > 0.5) {
            st = reset_state_;
        } else if (ctx.mode == AnalysisMode::Transient && !ctx.is_dc_op &&
                   clk_initialized_ && v_clk > 0.5 && accepted_clk_ <= 0.5) {
            if (auto it = states_.find(accepted_state_); it != states_.end()) {
                for (const auto& tr : it->second.trans) {
                    bool match = true;
                    for (std::size_t i = 0u; i < tr.in_mask.size() && i < accepted_in_.size(); ++i) {
                        if (tr.in_mask[i] < 0) continue;
                        const int bit = (accepted_in_[i] > 0.5) ? 1 : 0;
                        if (bit != tr.in_mask[i]) { match = false; break; }
                    }
                    if (match) { st = tr.next_state; break; }
                }
            }
        }
        trial_state_ = st;
        trial_clk_ = v_clk;
        trial_clk_init_ = true;

        const auto sit = states_.find(st);
        const std::size_t n = std::min(outs_.size(), brs_.size());
        for (std::size_t k = 0u; k < n; ++k) {
            const double ibr = ctx.x[brs_[k].value];
            if (out_null_[k]) {
                if (!t.add_f(brs_[k], ibr) || !stamp_df(t, s_br_diag_[k], 1.0)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "d_state dummy stamp failed");
                }
                continue;
            }
            const double q = (sit != states_.end() && k < sit->second.outputs.size()) ? sit->second.outputs[k] : 0.0;
            const double vo = node_v(ctx.x, outs_[k]);
            if (!stamp_f(t, outs_[k], ibr) || !stamp_df(t, s_out_br_[k], 1.0) ||
                !t.add_f(brs_[k], vo - q - kRout * ibr) || !stamp_df(t, s_br_out_[k], 1.0) ||
                !stamp_df(t, s_br_diag_[k], -kRout)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_state out stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {
        accepted_state_ = trial_state_;
        accepted_clk_ = trial_clk_;
        accepted_in_ = trial_in_;
        clk_initialized_ = trial_clk_init_;
    }
    void rollback_trial() noexcept override {
        trial_state_ = accepted_state_;
        trial_clk_ = accepted_clk_;
        trial_in_ = accepted_in_;
        trial_clk_init_ = clk_initialized_;
    }
    void reset_history() noexcept override {
        accepted_state_ = reset_state_;
        trial_state_ = reset_state_;
        accepted_clk_ = 0.0;
        trial_clk_ = 0.0;
        std::fill(accepted_in_.begin(), accepted_in_.end(), 0.0);
        std::fill(trial_in_.begin(), trial_in_.end(), 0.0);
        clk_initialized_ = false;
        trial_clk_init_ = false;
    }
private:
    static std::vector<std::string> split_ws(const std::string& line) {
        std::vector<std::string> toks;
        std::size_t i = 0u;
        while (i < line.size()) {
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) ++i;
            if (i >= line.size()) break;
            if (line[i] == '-' && i + 1u < line.size() && line[i + 1u] == '>') {
                toks.emplace_back("->");
                i += 2u;
                continue;
            }
            const std::size_t s = i;
            while (i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '\r') {
                if (line[i] == '-' && i + 1u < line.size() && line[i + 1u] == '>') break;
                ++i;
            }
            toks.push_back(line.substr(s, i - s));
        }
        return toks;
    }
    void parse_state_table(const std::vector<std::string>& lines) {
        const std::size_t nin = ins_.size();
        const std::size_t nout = outs_.size();
        int cur_state = reset_state_;
        for (const auto& ln : lines) {
            const auto toks = split_ws(ln);
            if (toks.empty()) continue;
            std::size_t arrow = toks.size();
            for (std::size_t i = 0u; i < toks.size(); ++i) {
                if (toks[i] == "->") { arrow = i; break; }
            }
            if (arrow + 1u >= toks.size()) continue;
            const int next_st = std::atoi(toks[arrow + 1u].c_str());
            std::size_t in_start = 0u;
            if (arrow >= 1u + nout + nin) {
                cur_state = std::atoi(toks[0].c_str());
                auto& sd = states_[cur_state];
                if (sd.outputs.size() < nout) sd.outputs.resize(nout, 0.0);
                for (std::size_t k = 0u; k < nout; ++k) {
                    const char ch = toks[1u + k].empty() ? '0' : toks[1u + k][0];
                    sd.outputs[k] = (ch == '1') ? 1.0 : ((ch == '0') ? 0.0 : 0.5);
                }
                in_start = 1u + nout;
            } else if (arrow >= nin) {
                in_start = arrow - nin;
            } else {
                continue;
            }
            Transition tr{};
            tr.next_state = next_st;
            tr.in_mask.reserve(nin);
            for (std::size_t i = 0u; i < nin; ++i) {
                const char ch = (in_start + i < arrow && !toks[in_start + i].empty()) ? toks[in_start + i][0] : 'x';
                if (ch == '1') tr.in_mask.push_back(1);
                else if (ch == '0') tr.in_mask.push_back(0);
                else tr.in_mask.push_back(-1);
            }
            states_[cur_state].trans.push_back(std::move(tr));
        }
    }

    DeviceDescriptor desc_;
    std::vector<std::optional<UnknownId>> ins_, outs_;
    std::vector<bool> out_null_;
    std::optional<UnknownId> clk_, reset_;
    std::vector<UnknownId> brs_;
    std::unordered_map<int, StateDef> states_;
    int reset_state_{0}, accepted_state_{0}, trial_state_{0};
    double accepted_clk_{0.0}, trial_clk_{0.0};
    std::vector<double> accepted_in_, trial_in_;
    bool clk_initialized_{false}, trial_clk_init_{false};
    std::vector<std::optional<SlotId>> s_in_diag_, s_out_br_, s_br_out_, s_br_diag_;
    std::optional<SlotId> s_clk_diag_, s_rst_diag_;
};

/* 33. DRam (d_ram: [din...] [dout...] [addr...] we [cs...]; clean-room SRAM with transactional rollback) */
class DRamDevice final : public Device {
public:
    DRamDevice(std::span<const std::optional<UnknownId>> p,
               std::span<const UnknownId> brs,
               const XspiceAnalogSpec& spec,
               CoordList& coords)
        : brs_(brs.begin(), brs.end()),
          select_value_(static_cast<std::size_t>(std::max<long long>(0LL, std::llround(get_num(spec, "select_value", 1.0))))),
          ic_val_([] (double ic) noexcept -> double {
              const long long iv = std::llround(ic);
              if (iv == 0LL) return 0.0;
              if (iv == 1LL) return 1.0;
              return 0.5;
          }(get_num(spec, "ic", 2.0))) {
        auto group_start = [&](std::size_t g) noexcept -> std::size_t {
            std::size_t off = 0u;
            for (std::size_t i = 0u; i < g && i < spec.port_group_sizes.size(); ++i) off += spec.port_group_sizes[i];
            return off;
        };
        if (!spec.port_group_sizes.empty()) {
            const std::size_t w = spec.port_group_sizes[0];
            for (std::size_t i = 0u; i < w && i < p.size(); ++i) din_.push_back(p[i]);
        }
        if (spec.port_group_sizes.size() > 1u) {
            const std::size_t off = group_start(1u);
            const std::size_t w = spec.port_group_sizes[1];
            for (std::size_t i = 0u; i < w && off + i < p.size(); ++i) {
                dout_.push_back(p[off + i]);
                const bool is_null = (off + i < spec.port_is_null.size() && spec.port_is_null[off + i]) || !p[off + i].has_value();
                out_null_.push_back(is_null);
            }
        }
        if (spec.port_group_sizes.size() > 2u) {
            const std::size_t off = group_start(2u);
            const std::size_t a = spec.port_group_sizes[2];
            for (std::size_t i = 0u; i < a && off + i < p.size(); ++i) addr_.push_back(p[off + i]);
        }
        if (spec.port_group_sizes.size() > 3u && spec.port_group_sizes[3] > 0u) {
            const std::size_t off = group_start(3u);
            if (off < p.size() && (off >= spec.port_is_null.size() || !spec.port_is_null[off])) we_ = p[off];
        }
        if (spec.port_group_sizes.size() > 4u) {
            const std::size_t off = group_start(4u);
            const std::size_t c = spec.port_group_sizes[4];
            for (std::size_t i = 0u; i < c && off + i < p.size(); ++i) cs_.push_back(p[off + i]);
        }
        word_bits_ = std::max<std::size_t>(1u, dout_.size());
        const std::size_t n_words = std::size_t{1} << std::min<std::size_t>(addr_.size(), 14u);
        mem_.assign(n_words * word_bits_, ic_val_);
        trial_word_.assign(word_bits_, ic_val_);

        for (const auto& u : din_) add_coord(coords, u, u);
        for (const auto& u : addr_) add_coord(coords, u, u);
        for (const auto& u : cs_) add_coord(coords, u, u);
        add_coord(coords, we_, we_);
        for (std::size_t k = 0u; k < dout_.size() && k < brs_.size(); ++k) {
            if (!out_null_[k]) {
                add_coord(coords, dout_[k], brs_[k]);
                add_coord(coords, brs_[k], dout_[k]);
            }
            add_coord(coords, brs_[k], brs_[k]);
        }
        desc_.kind_id = "xspice.d_ram";
        desc_.display_name = "XSPICE Digital RAM";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        bool ok = true;
        s_din_diag_.resize(din_.size());
        for (std::size_t i = 0u; i < din_.size(); ++i) ok = ok && bind_opt(pat, din_[i], din_[i], s_din_diag_[i]);
        s_addr_diag_.resize(addr_.size());
        for (std::size_t i = 0u; i < addr_.size(); ++i) ok = ok && bind_opt(pat, addr_[i], addr_[i], s_addr_diag_[i]);
        s_cs_diag_.resize(cs_.size());
        for (std::size_t i = 0u; i < cs_.size(); ++i) ok = ok && bind_opt(pat, cs_[i], cs_[i], s_cs_diag_[i]);
        ok = ok && bind_opt(pat, we_, we_, s_we_diag_);
        const std::size_t n = std::min(dout_.size(), brs_.size());
        s_out_br_.resize(n);
        s_br_out_.resize(n);
        s_br_diag_.resize(n);
        for (std::size_t k = 0u; k < n; ++k) {
            if (!out_null_[k]) {
                ok = ok && bind_opt(pat, dout_[k], brs_[k], s_out_br_[k]) &&
                     bind_opt(pat, brs_[k], dout_[k], s_br_out_[k]);
            }
            ok = ok && bind_opt(pat, brs_[k], brs_[k], s_br_diag_[k]);
        }
        return ok ? Diagnostic::success() : Diagnostic::error(StatusCode::InvalidArgument, "missing d_ram slot");
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        constexpr double kGin = 1.0e-12;
        constexpr double kRout = 1.0e-3;
        std::size_t a_idx = 0u;
        for (std::size_t i = 0u; i < addr_.size(); ++i) {
            const double va = node_v(ctx.x, addr_[i]);
            if (i < 14u && va > 0.5) a_idx |= (std::size_t{1} << i);
            if (!stamp_f(t, addr_[i], kGin * va) || !stamp_df(t, s_addr_diag_[i], kGin)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_ram addr stamp failed");
            }
        }
        const std::size_t n_words = mem_.size() / word_bits_;
        if (n_words > 0u) a_idx %= n_words;
        std::size_t cs_val = cs_.empty() ? select_value_ : 0u;
        for (std::size_t i = 0u; i < cs_.size(); ++i) {
            const double vc = node_v(ctx.x, cs_[i]);
            if (i < 16u && vc > 0.5) cs_val |= (std::size_t{1} << i);
            if (!stamp_f(t, cs_[i], kGin * vc) || !stamp_df(t, s_cs_diag_[i], kGin)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_ram cs stamp failed");
            }
        }
        const double v_we = node_v(ctx.x, we_);
        if (!stamp_f(t, we_, kGin * v_we) || !stamp_df(t, s_we_diag_, kGin)) {
            return Diagnostic::error(StatusCode::NumericalFailure, "d_ram we stamp failed");
        }
        const bool selected = (cs_val == select_value_);
        const bool write_en = selected && we_.has_value() && v_we > 0.5;
        trial_dirty_ = false;
        trial_addr_ = a_idx;
        for (std::size_t i = 0u; i < din_.size(); ++i) {
            const double vd = node_v(ctx.x, din_[i]);
            if (!stamp_f(t, din_[i], kGin * vd) || !stamp_df(t, s_din_diag_[i], kGin)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_ram din stamp failed");
            }
            if (i < word_bits_) {
                trial_word_[i] = (vd > 0.5) ? 1.0 : 0.0;
            }
        }
        if (write_en && ctx.mode == AnalysisMode::Transient && !ctx.is_dc_op) {
            trial_dirty_ = true;
        }
        const std::size_t n = std::min(dout_.size(), brs_.size());
        for (std::size_t k = 0u; k < n; ++k) {
            const double ibr = ctx.x[brs_[k].value];
            if (out_null_[k]) {
                if (!t.add_f(brs_[k], ibr) || !stamp_df(t, s_br_diag_[k], 1.0)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "d_ram dummy stamp failed");
                }
                continue;
            }
            double q = 0.5;
            if (selected) {
                q = trial_dirty_ ? trial_word_[k] : mem_[a_idx * word_bits_ + k];
            }
            const double vo = node_v(ctx.x, dout_[k]);
            if (!stamp_f(t, dout_[k], ibr) || !stamp_df(t, s_out_br_[k], 1.0) ||
                !t.add_f(brs_[k], vo - q - kRout * ibr) || !stamp_df(t, s_br_out_[k], 1.0) ||
                !stamp_df(t, s_br_diag_[k], -kRout)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_ram out stamp failed");
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {
        if (!trial_dirty_) return;
        const std::size_t base = trial_addr_ * word_bits_;
        for (std::size_t k = 0u; k < word_bits_ && base + k < mem_.size(); ++k) {
            mem_[base + k] = trial_word_[k];
        }
        trial_dirty_ = false;
    }
    void rollback_trial() noexcept override { trial_dirty_ = false; }
    void reset_history() noexcept override {
        std::fill(mem_.begin(), mem_.end(), ic_val_);
        trial_dirty_ = false;
    }
private:
    DeviceDescriptor desc_;
    std::vector<std::optional<UnknownId>> din_, dout_, addr_, cs_;
    std::vector<bool> out_null_;
    std::optional<UnknownId> we_;
    std::vector<UnknownId> brs_;
    std::size_t select_value_{1u}, word_bits_{1u}, trial_addr_{0u};
    double ic_val_{0.5};
    std::vector<double> mem_, trial_word_;
    bool trial_dirty_{false};
    std::vector<std::optional<SlotId>> s_din_diag_, s_addr_diag_, s_cs_diag_, s_out_br_, s_br_out_, s_br_diag_;
    std::optional<SlotId> s_we_diag_;
};

/* 34. TableNd (table2d / table3d: bilinear/trilinear interpolation with analytical derivatives) */
class TableNdDevice final : public Device {
public:
    TableNdDevice(std::span<const std::optional<UnknownId>> p,
                  std::span<const UnknownId> brs,
                  const XspiceAnalogSpec& spec,
                  CoordList& coords)
        : ndims_(spec.kind == XspiceAnalogKind::Table3d ? 3u : 2u),
          out_is_current_(get_bool(spec, "__out_is_current", false)),
          offset_(get_num(spec, "offset", 0.0)),
          gain_(get_num(spec, "gain", 1.0)),
          axes_(spec.grid_axes),
          vals_(spec.grid_values) {
        std::size_t off = 0u;
        for (std::size_t d = 0u; d < ndims_; ++d) {
            const std::size_t gsz = (d < spec.port_group_sizes.size()) ? spec.port_group_sizes[d] : 1u;
            in_p_[d] = (off < p.size()) ? p[off] : std::nullopt;
            in_n_[d] = (gsz >= 2u && off + 1u < p.size()) ? p[off + 1u] : std::nullopt;
            off += gsz;
        }
        const std::size_t ogsz = (ndims_ < spec.port_group_sizes.size()) ? spec.port_group_sizes[ndims_] : 1u;
        out_p_ = (off < p.size()) ? p[off] : std::nullopt;
        out_n_ = (ogsz >= 2u && off + 1u < p.size()) ? p[off + 1u] : std::nullopt;
        if (!out_is_current_ && !brs.empty()) br_ = brs[0];

        for (std::size_t d = 0u; d < ndims_; ++d) {
            add_coord(coords, in_p_[d], in_p_[d]);
            add_coord(coords, in_n_[d], in_n_[d]);
        }
        if (out_is_current_) {
            add_coord(coords, out_p_, out_p_);
            add_coord(coords, out_n_, out_n_);
            for (std::size_t d = 0u; d < ndims_; ++d) {
                add_coord(coords, out_p_, in_p_[d]);
                add_coord(coords, out_p_, in_n_[d]);
                add_coord(coords, out_n_, in_p_[d]);
                add_coord(coords, out_n_, in_n_[d]);
            }
        } else if (br_.has_value()) {
            add_coord(coords, out_p_, *br_);
            add_coord(coords, out_n_, *br_);
            add_coord(coords, *br_, out_p_);
            add_coord(coords, *br_, out_n_);
            for (std::size_t d = 0u; d < ndims_; ++d) {
                add_coord(coords, *br_, in_p_[d]);
                add_coord(coords, *br_, in_n_[d]);
            }
        }
        desc_.kind_id = (ndims_ == 3u) ? "xspice.table3d" : "xspice.table2d";
        desc_.display_name = (ndims_ == 3u) ? "XSPICE 3D Table" : "XSPICE 2D Table";
    }
    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern& pat) override {
        bool ok = true;
        for (std::size_t d = 0u; d < ndims_; ++d) {
            ok = ok && bind_opt(pat, in_p_[d], in_p_[d], s_inp_diag_[d]) &&
                 bind_opt(pat, in_n_[d], in_n_[d], s_inn_diag_[d]);
        }
        if (out_is_current_) {
            ok = ok && bind_opt(pat, out_p_, out_p_, s_op_diag_) && bind_opt(pat, out_n_, out_n_, s_on_diag_);
            for (std::size_t d = 0u; d < ndims_; ++d) {
                ok = ok && bind_opt(pat, out_p_, in_p_[d], s_op_ip_[d]) &&
                     bind_opt(pat, out_p_, in_n_[d], s_op_in_[d]) &&
                     bind_opt(pat, out_n_, in_p_[d], s_on_ip_[d]) &&
                     bind_opt(pat, out_n_, in_n_[d], s_on_in_[d]);
            }
        } else if (br_.has_value()) {
            ok = ok && bind_opt(pat, out_p_, *br_, s_op_br_) && bind_opt(pat, out_n_, *br_, s_on_br_) &&
                 bind_opt(pat, *br_, out_p_, s_br_op_) && bind_opt(pat, *br_, out_n_, s_br_on_);
            for (std::size_t d = 0u; d < ndims_; ++d) {
                ok = ok && bind_opt(pat, *br_, in_p_[d], s_br_ip_[d]) &&
                     bind_opt(pat, *br_, in_n_[d], s_br_in_[d]);
            }
        }
        return ok ? Diagnostic::success() : Diagnostic::error(StatusCode::InvalidArgument, "missing table slot");
    }
    void eval_table(const std::array<double, 3>& x, double& out_y, std::array<double, 3>& grad) const noexcept {
        out_y = 0.0;
        grad = {0.0, 0.0, 0.0};
        if (axes_.size() < ndims_ || vals_.empty()) return;
        const std::size_t nx = axes_[0].size();
        const std::size_t ny = axes_[1].size();
        const std::size_t nz = (ndims_ == 3u) ? axes_[2].size() : 1u;
        if (nx == 0u || ny == 0u || nz == 0u || vals_.size() < nx * ny * nz) return;

        auto locate = [](const std::vector<double>& ax, double xv, std::size_t& i0, std::size_t& i1, double& t, double& dt_dx) noexcept {
            const std::size_t n = ax.size();
            if (n <= 1u || xv <= ax.front()) { i0 = i1 = 0u; t = 0.0; dt_dx = 0.0; return; }
            if (xv >= ax.back()) { i0 = i1 = n - 1u; t = 0.0; dt_dx = 0.0; return; }
            auto it = std::upper_bound(ax.begin(), ax.end(), xv);
            i1 = static_cast<std::size_t>(std::distance(ax.begin(), it));
            i0 = (i1 > 0u) ? (i1 - 1u) : 0u;
            const double span = ax[i1] - ax[i0];
            if (std::abs(span) <= 1.0e-30) { t = 0.0; dt_dx = 0.0; return; }
            t = (xv - ax[i0]) / span;
            dt_dx = 1.0 / span;
        };
        auto cell = [&](std::size_t ix, std::size_t iy, std::size_t iz) noexcept -> double {
            return vals_[(iz * ny + iy) * nx + ix];
        };

        std::size_t x0 = 0u, x1 = 0u, y0 = 0u, y1 = 0u, z0 = 0u, z1 = 0u;
        double tx = 0.0, dtx = 0.0, ty = 0.0, dty = 0.0, tz = 0.0, dtz = 0.0;
        locate(axes_[0], x[0], x0, x1, tx, dtx);
        locate(axes_[1], x[1], y0, y1, ty, dty);
        if (ndims_ == 3u) locate(axes_[2], x[2], z0, z1, tz, dtz);

        const double c000 = cell(x0, y0, z0), c100 = cell(x1, y0, z0);
        const double c010 = cell(x0, y1, z0), c110 = cell(x1, y1, z0);
        const double c00 = c000 + tx * (c100 - c000);
        const double c10 = c010 + tx * (c110 - c010);
        const double v0 = c00 + ty * (c10 - c00);
        const double dv0_dx = ((c100 - c000) + ty * ((c110 - c010) - (c100 - c000))) * dtx;
        const double dv0_dy = (c10 - c00) * dty;
        if (ndims_ == 2u) {
            out_y = v0;
            grad[0] = dv0_dx;
            grad[1] = dv0_dy;
            return;
        }
        const double c001 = cell(x0, y0, z1), c101 = cell(x1, y0, z1);
        const double c011 = cell(x0, y1, z1), c111 = cell(x1, y1, z1);
        const double c01 = c001 + tx * (c101 - c001);
        const double c11 = c011 + tx * (c111 - c011);
        const double v1 = c01 + ty * (c11 - c01);
        const double dv1_dx = ((c101 - c001) + ty * ((c111 - c011) - (c101 - c001))) * dtx;
        const double dv1_dy = (c11 - c01) * dty;
        out_y = v0 + tz * (v1 - v0);
        grad[0] = dv0_dx + tz * (dv1_dx - dv0_dx);
        grad[1] = dv0_dy + tz * (dv1_dy - dv0_dy);
        grad[2] = (v1 - v0) * dtz;
    }
    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        constexpr double kGin = 1.0e-12;
        std::array<double, 3> x{0.0, 0.0, 0.0};
        for (std::size_t d = 0u; d < ndims_; ++d) {
            const double vp = node_v(ctx.x, in_p_[d]);
            const double vn = node_v(ctx.x, in_n_[d]);
            x[d] = vp - vn;
            if (!stamp_f(t, in_p_[d], kGin * vp) || !stamp_df(t, s_inp_diag_[d], kGin) ||
                !stamp_f(t, in_n_[d], kGin * vn) || !stamp_df(t, s_inn_diag_[d], kGin)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "table input shunt stamp failed");
            }
        }
        double y_raw = 0.0;
        std::array<double, 3> grad{};
        eval_table(x, y_raw, grad);
        const double y = offset_ + gain_ * y_raw;
        if (out_is_current_) {
            const double vop = node_v(ctx.x, out_p_);
            const double von = node_v(ctx.x, out_n_);
            if (!stamp_f(t, out_p_, y + kGin * vop) || !stamp_df(t, s_op_diag_, kGin) ||
                !stamp_f(t, out_n_, -y + kGin * von) || !stamp_df(t, s_on_diag_, kGin)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "table current stamp failed");
            }
            for (std::size_t d = 0u; d < ndims_; ++d) {
                const double g = gain_ * grad[d];
                if (!stamp_df(t, s_op_ip_[d], g) || !stamp_df(t, s_op_in_[d], -g) ||
                    !stamp_df(t, s_on_ip_[d], -g) || !stamp_df(t, s_on_in_[d], g)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "table current jac stamp failed");
                }
            }
        } else if (br_.has_value()) {
            const double ibr = ctx.x[br_->value];
            const double vout = node_v(ctx.x, out_p_) - node_v(ctx.x, out_n_);
            if (!stamp_f(t, out_p_, ibr) || !stamp_f(t, out_n_, -ibr) ||
                !stamp_df(t, s_op_br_, 1.0) || !stamp_df(t, s_on_br_, -1.0) ||
                !t.add_f(*br_, vout - y) ||
                !stamp_df(t, s_br_op_, 1.0) || !stamp_df(t, s_br_on_, -1.0)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "table voltage stamp failed");
            }
            for (std::size_t d = 0u; d < ndims_; ++d) {
                const double g = gain_ * grad[d];
                if (!stamp_df(t, s_br_ip_[d], -g) || !stamp_df(t, s_br_in_[d], g)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "table voltage jac stamp failed");
                }
            }
        }
        return Diagnostic::success();
    }
    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}
private:
    DeviceDescriptor desc_;
    std::size_t ndims_{2u};
    bool out_is_current_{false};
    double offset_{0.0}, gain_{1.0};
    std::vector<std::vector<double>> axes_;
    std::vector<double> vals_;
    std::array<std::optional<UnknownId>, 3> in_p_{}, in_n_{};
    std::optional<UnknownId> out_p_, out_n_, br_;
    std::array<std::optional<SlotId>, 3> s_inp_diag_{}, s_inn_diag_{};
    std::optional<SlotId> s_op_diag_, s_on_diag_, s_op_br_, s_on_br_, s_br_op_, s_br_on_;
    std::array<std::optional<SlotId>, 3> s_op_ip_{}, s_op_in_{}, s_on_ip_{}, s_on_in_{}, s_br_ip_{}, s_br_in_{};
};

/*
 * Clean-room XSPICE real_delay clocked z^-1 sample-and-hold (zero branch unknowns).
 * Latches pre-edge committed input on rising edge of clk so transposed Direct Form II
 * IIR feedback loops (e.g. xspice_c3.cir dig_filter) stay nonsingular without algebraic loops.
 */
class RealDelayDevice final : public Device {
public:
    RealDelayDevice(
        std::span<const std::optional<UnknownId>> port_unks,
        const XspiceAnalogSpec& spec,
        CoordList& out_coords)
        : gain_(get_num(spec, "gain", 1.0)),
          ic_(get_num(spec, "ic", 0.0)),
          comm_held_(ic_),
          trial_held_(ic_) {
        desc_.kind_id = "spice.xspice.real_delay";
        desc_.display_name = "XSPICE real_delay";
        if (port_unks.size() >= 3u) {
            in_u_ = port_unks[0];
            clk_u_ = port_unks[1];
            out_u_ = port_unks[2];
        } else if (port_unks.size() == 2u) {
            in_u_ = port_unks[0];
            out_u_ = port_unks[1];
        }
        (void)out_coords;
    }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }
    Diagnostic bind_slots(const CscPattern&) override { return Diagnostic::success(); }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& target) override {
        const double v_in = node_v(ctx.x, in_u_);
        double held = ic_;
        if (ctx.mode == AnalysisMode::Transient) {
            if (clk_u_.has_value()) {
                const double v_clk = node_v(ctx.x, clk_u_);
                trial_clk_ = v_clk;
                trial_in_ = v_in;
                if (comm_clk_ < 0.5 && v_clk >= 0.5) {
                    trial_held_ = comm_in_;
                } else {
                    trial_held_ = comm_held_;
                }
                held = trial_held_;
            } else {
                trial_in_ = v_in;
                trial_held_ = comm_in_;
                held = trial_held_;
            }
        } else {
            trial_clk_ = node_v(ctx.x, clk_u_);
            trial_in_ = v_in;
            trial_held_ = ic_;
            held = ic_;
        }
        if (out_u_.has_value()) {
            if (!target.add_f(*out_u_, -gain_ * held)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "real_delay stamp failed");
            }
        }
        return Diagnostic::success();
    }

    void commit_trial() noexcept override {
        comm_clk_ = trial_clk_;
        comm_in_ = trial_in_;
        comm_held_ = trial_held_;
    }

    void rollback_trial() noexcept override {
        trial_clk_ = comm_clk_;
        trial_in_ = comm_in_;
        trial_held_ = comm_held_;
    }

    void reset_history() noexcept override {
        comm_clk_ = 0.0;
        comm_in_ = ic_;
        comm_held_ = ic_;
        trial_clk_ = 0.0;
        trial_in_ = ic_;
        trial_held_ = ic_;
    }

private:
    DeviceDescriptor desc_;
    std::optional<UnknownId> in_u_{};
    std::optional<UnknownId> clk_u_{};
    std::optional<UnknownId> out_u_{};
    double gain_{1.0};
    double ic_{0.0};
    double comm_clk_{0.0};
    double comm_in_{0.0};
    double comm_held_{0.0};
    double trial_clk_{0.0};
    double trial_in_{0.0};
    double trial_held_{0.0};
};

}  // namespace

std::size_t xspice_analog_branch_count(const core::XspiceAnalogSpec& spec) noexcept {
    switch (spec.kind) {
        case XspiceAnalogKind::Climit:
        case XspiceAnalogKind::Spice2Poly:
        case XspiceAnalogKind::MultiInputPwl:
        case XspiceAnalogKind::Hyst:
        case XspiceAnalogKind::Pwlts:
        case XspiceAnalogKind::InductorIc:
        case XspiceAnalogKind::Int:
        case XspiceAnalogKind::Delay:
        case XspiceAnalogKind::Xfer:
        case XspiceAnalogKind::Dac:
        case XspiceAnalogKind::Gain:
        case XspiceAnalogKind::Summer:
        case XspiceAnalogKind::Mult:
        case XspiceAnalogKind::Divide:
        case XspiceAnalogKind::Limit:
        case XspiceAnalogKind::Pwl:
        case XspiceAnalogKind::DFdiv:
        case XspiceAnalogKind::DOsc:
            return 1u;
        case XspiceAnalogKind::Tline:
        case XspiceAnalogKind::DDlatch:
            return 2u;
        case XspiceAnalogKind::Cpline:
            return 4u;
        case XspiceAnalogKind::Adc:
            return (spec.port_group_sizes.size() > 4u) ? spec.port_group_sizes[4] : 0u;
        case XspiceAnalogKind::FileSource: {
            const auto dit = spec.bool_params.find("__diff_ports");
            const bool is_diff = (dit != spec.bool_params.end()) && dit->second;
            return is_diff ? (spec.ports.size() / 2u) : spec.ports.size();
        }
        case XspiceAnalogKind::DSource:
        case XspiceAnalogKind::DVcd:
            return spec.ports.size();
        case XspiceAnalogKind::DState:
            return (spec.port_group_sizes.size() > 3u) ? spec.port_group_sizes[3] : 0u;
        case XspiceAnalogKind::DRam:
            return (spec.port_group_sizes.size() > 1u) ? spec.port_group_sizes[1] : 0u;
        case XspiceAnalogKind::Table2d:
        case XspiceAnalogKind::Table3d:
            return get_bool(spec, "__out_is_current", false) ? 0u : 1u;
        case XspiceAnalogKind::Potentiometer:
        case XspiceAnalogKind::Pswitch:
        case XspiceAnalogKind::Ilimit:
        case XspiceAnalogKind::Sidiode:
        case XspiceAnalogKind::Memristor:
        case XspiceAnalogKind::BidiBridge:
        case XspiceAnalogKind::DToReal:
        case XspiceAnalogKind::DigitalGate:
        case XspiceAnalogKind::DProcess:
        case XspiceAnalogKind::AdcBridge:
        case XspiceAnalogKind::DDff:
        case XspiceAnalogKind::DJkff:
        case XspiceAnalogKind::RealDelay:
            return 0u;
        case XspiceAnalogKind::DacBridge: {
            const double tau = get_num(spec, "tau", 0.0);
            return (tau <= 1.0e-15) ? static_cast<std::size_t>(std::max(0.0, get_num(spec, "n_ch", 0.0))) : 0u;
        }
    }
    return 0u;
}

std::size_t xspice_analog_internal_node_count(const core::XspiceAnalogSpec& spec) noexcept {
    return (spec.kind == XspiceAnalogKind::Int || spec.kind == XspiceAnalogKind::Memristor) ? 1u : 0u;
}

bool xspice_analog_has_ac_override(const core::XspiceAnalogSpec& spec) noexcept {
    return spec.kind == XspiceAnalogKind::InductorIc ||
           spec.kind == XspiceAnalogKind::Delay ||
           spec.kind == XspiceAnalogKind::Tline ||
           spec.kind == XspiceAnalogKind::Cpline ||
           spec.kind == XspiceAnalogKind::Xfer;
}

namespace {

/*
 * Clean-room fused digital gate bank (d_nand, d_and, d_or, d_nor, d_xor, d_xnor,
 * d_inverter, d_buffer, d_tristate).
 *
 * Uses Kahn's topological ordering over integer net indices and stamps only a single
 * 1x1 Norton diagonal entry (out, out) per gate output (g_out = 1.0 S active,
 * 1e-9 S Hi-Z for disabled d_tristate). Zero B-sources, zero tanh evaluations, and
 * zero heap allocations in evaluate().
 */
class XspiceDigitalGateBankDevice final : public Device {
public:
    enum class GateOp : std::uint8_t {
        And,
        Nand,
        Or,
        Nor,
        Xor,
        Xnor,
        Inv,
        Buf,
        Tristate,
    };

    struct GateRec {
        GateOp op{GateOp::Buf};
        std::uint32_t in_offset{0u};
        std::uint32_t in_count{0u};
        std::uint32_t out_net{kNoNet};
        std::optional<UnknownId> out_unk;
        std::optional<SlotId> out_diag;
        double rise_delay_s{0.0};
        double fall_delay_s{0.0};
        bool is_cyclic{false};
    };

    static constexpr std::uint32_t kNoNet = std::numeric_limits<std::uint32_t>::max();

    XspiceDigitalGateBankDevice(
        std::span<const DigitalGateBankEntry> entries,
        std::vector<std::pair<std::uint32_t, std::uint32_t>>& coords) {
        desc_.kind_id = "xspice.digital_gate_bank";
        desc_.display_name = "XSPICE Fused Digital Gate Bank";

        std::unordered_map<std::uint32_t, std::uint32_t> unk_to_net;
        auto intern_unk = [&](std::optional<UnknownId> u) -> std::uint32_t {
            if (!u.has_value()) return kNoNet;
            const auto [it, ins] = unk_to_net.emplace(u->value, static_cast<std::uint32_t>(net_unks_.size()));
            if (ins) net_unks_.push_back(u);
            return it->second;
        };

        auto parse_op = [](const std::string& s) -> GateOp {
            if (s == "d_and") return GateOp::And;
            if (s == "d_nand") return GateOp::Nand;
            if (s == "d_or") return GateOp::Or;
            if (s == "d_nor") return GateOp::Nor;
            if (s == "d_xor") return GateOp::Xor;
            if (s == "d_xnor") return GateOp::Xnor;
            if (s == "d_inverter") return GateOp::Inv;
            if (s == "d_tristate") return GateOp::Tristate;
            return GateOp::Buf;
        };

        gates_.reserve(entries.size());
        for (const auto& entry : entries) {
            if (!entry.spec || entry.port_unks.size() < 2u) continue;
            const auto op_it = entry.spec->str_params.find("gate_op");
            const GateOp op = (op_it != entry.spec->str_params.end()) ? parse_op(op_it->second) : GateOp::Buf;
            const std::size_t n_in = entry.port_unks.size() - 1u;
            GateRec g{};
            g.op = op;
            g.in_offset = static_cast<std::uint32_t>(in_nets_.size());
            g.in_count = static_cast<std::uint32_t>(n_in);
            for (std::size_t k = 0u; k < n_in; ++k) {
                in_nets_.push_back(intern_unk(entry.port_unks[k]));
            }
            g.out_unk = entry.port_unks.back();
            g.out_net = intern_unk(g.out_unk);
            g.rise_delay_s = std::max(0.0, get_num(*entry.spec, "rise_delay", 0.0));
            g.fall_delay_s = std::max(0.0, get_num(*entry.spec, "fall_delay", g.rise_delay_s));
            if (g.out_unk.has_value()) {
                coords.emplace_back(g.out_unk->value, g.out_unk->value);
            }
            gates_.push_back(g);
        }

        const std::size_t n_nets = net_unks_.size();
        const std::size_t n_gates = gates_.size();

        /* Build single-driver map for Kahn's topological sort; multi-driven nets stay external. */
        std::vector<std::uint32_t> driver_count(n_nets, 0u);
        std::vector<std::uint32_t> driver_gate(n_nets, kNoNet);
        for (std::size_t gi = 0u; gi < n_gates; ++gi) {
            const std::uint32_t out_n = gates_[gi].out_net;
            if (out_n != kNoNet) {
                ++driver_count[out_n];
                driver_gate[out_n] = static_cast<std::uint32_t>(gi);
            }
        }
        net_is_single_driven_.assign(n_nets, 0u);
        std::vector<std::vector<std::uint32_t>> fanout(n_nets);
        for (std::size_t ni = 0u; ni < n_nets; ++ni) {
            if (driver_count[ni] == 1u) net_is_single_driven_[ni] = 1u;
        }
        std::vector<std::uint32_t> in_deg(n_gates, 0u);
        for (std::size_t gi = 0u; gi < n_gates; ++gi) {
            const auto& g = gates_[gi];
            for (std::uint32_t k = 0u; k < g.in_count; ++k) {
                const std::uint32_t ni = in_nets_[g.in_offset + k];
                if (ni != kNoNet && net_is_single_driven_[ni] != 0u) {
                    const std::uint32_t dg = driver_gate[ni];
                    if (dg != static_cast<std::uint32_t>(gi)) {
                        ++in_deg[gi];
                        fanout[ni].push_back(static_cast<std::uint32_t>(gi));
                    }
                }
            }
        }
        std::queue<std::uint32_t> q;
        for (std::size_t gi = 0u; gi < n_gates; ++gi) {
            if (in_deg[gi] == 0u) q.push(static_cast<std::uint32_t>(gi));
        }
        topo_order_.reserve(n_gates);
        std::vector<std::uint8_t> placed(n_gates, 0u);
        while (!q.empty()) {
            const std::uint32_t gi = q.front();
            q.pop();
            topo_order_.push_back(gi);
            placed[gi] = 1u;
            const std::uint32_t out_n = gates_[gi].out_net;
            if (out_n != kNoNet) {
                for (std::uint32_t fg : fanout[out_n]) {
                    if (--in_deg[fg] == 0u) q.push(fg);
                }
            }
        }
        for (std::size_t gi = 0u; gi < n_gates; ++gi) {
            if (placed[gi] == 0u) {
                gates_[gi].is_cyclic = true;
                cyclic_gates_.push_back(static_cast<std::uint32_t>(gi));
                topo_order_.push_back(static_cast<std::uint32_t>(gi));
            }
        }

        comm_net_val_.assign(n_nets, 0u);
        comm_net_arr_.assign(n_nets, 0.0);
        trial_net_val_.assign(n_nets, 0u);
        trial_net_arr_.assign(n_nets, 0.0);

        comm_out_.assign(n_gates, 0u);
        trial_out_.assign(n_gates, 0u);
        comm_en_.assign(n_gates, 1u);
        trial_en_.assign(n_gates, 1u);
        comm_pend_.assign(n_gates, 0u);
        trial_pend_.assign(n_gates, 0u);
        comm_pend_val_.assign(n_gates, 0u);
        trial_pend_val_.assign(n_gates, 0u);
        comm_due_.assign(n_gates, std::numeric_limits<double>::infinity());
        trial_due_.assign(n_gates, std::numeric_limits<double>::infinity());
    }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }

    Diagnostic bind_slots(const CscPattern& pat) override {
        for (auto& g : gates_) {
            if (g.out_unk.has_value()) {
                SlotId s{};
                if (!pat.find_slot(g.out_unk->value, g.out_unk->value, s)) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "missing digital gate bank CSC slot");
                }
                g.out_diag = s;
            }
        }
        return Diagnostic::success();
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const bool is_tran = (ctx.mode == AnalysisMode::Transient && !ctx.is_dc_op);
        const std::size_t n_nets = net_unks_.size();
        for (std::size_t ni = 0u; ni < n_nets; ++ni) {
            if (net_is_single_driven_[ni] == 0u) {
                const auto& u = net_unks_[ni];
                const std::uint8_t bit = (u.has_value() && u->value < ctx.x.size() && ctx.x[u->value] >= 0.5) ? 1u : 0u;
                trial_net_val_[ni] = bit;
                if (is_tran && initialized_ && bit != comm_net_val_[ni]) {
                    trial_net_arr_[ni] = ctx.time_s;
                } else {
                    trial_net_arr_[ni] = comm_net_arr_[ni];
                }
            } else {
                trial_net_val_[ni] = comm_net_val_[ni];
                trial_net_arr_[ni] = comm_net_arr_[ni];
            }
        }

        auto eval_gate_logic = [&](const GateRec& g, std::uint8_t& out_en, double& max_arr) -> std::uint8_t {
            out_en = 1u;
            max_arr = 0.0;
            auto get_in = [&](std::uint32_t k) -> std::uint8_t {
                const std::uint32_t ni = in_nets_[g.in_offset + k];
                if (ni == kNoNet) return 0u;
                max_arr = std::max(max_arr, trial_net_arr_[ni]);
                return trial_net_val_[ni];
            };
            switch (g.op) {
                case GateOp::And: {
                    std::uint8_t v = 1u;
                    for (std::uint32_t k = 0u; k < g.in_count; ++k) v &= get_in(k);
                    return v;
                }
                case GateOp::Nand: {
                    std::uint8_t v = 1u;
                    for (std::uint32_t k = 0u; k < g.in_count; ++k) v &= get_in(k);
                    return static_cast<std::uint8_t>(v ^ 1u);
                }
                case GateOp::Or: {
                    std::uint8_t v = 0u;
                    for (std::uint32_t k = 0u; k < g.in_count; ++k) v |= get_in(k);
                    return v;
                }
                case GateOp::Nor: {
                    std::uint8_t v = 0u;
                    for (std::uint32_t k = 0u; k < g.in_count; ++k) v |= get_in(k);
                    return static_cast<std::uint8_t>(v ^ 1u);
                }
                case GateOp::Xor: {
                    std::uint8_t v = 0u;
                    for (std::uint32_t k = 0u; k < g.in_count; ++k) v ^= get_in(k);
                    return v;
                }
                case GateOp::Xnor: {
                    std::uint8_t v = 0u;
                    for (std::uint32_t k = 0u; k < g.in_count; ++k) v ^= get_in(k);
                    return static_cast<std::uint8_t>(v ^ 1u);
                }
                case GateOp::Inv:
                    return (g.in_count > 0u) ? static_cast<std::uint8_t>(get_in(0u) ^ 1u) : 1u;
                case GateOp::Buf:
                    return (g.in_count > 0u) ? get_in(0u) : 0u;
                case GateOp::Tristate: {
                    const std::uint8_t d = (g.in_count > 0u) ? get_in(0u) : 0u;
                    out_en = (g.in_count > 1u) ? get_in(1u) : 1u;
                    return d;
                }
            }
            return 0u;
        };

        auto step_gate = [&](std::uint32_t gi) {
            const auto& g = gates_[gi];
            std::uint8_t en = 1u;
            double t_in = 0.0;
            const std::uint8_t y = eval_gate_logic(g, en, t_in);
            trial_en_[gi] = en;
            if (!is_tran || !initialized_) {
                trial_out_[gi] = y;
                trial_pend_[gi] = 0u;
                trial_due_[gi] = std::numeric_limits<double>::infinity();
                if (g.out_net != kNoNet && net_is_single_driven_[g.out_net] != 0u) {
                    trial_net_val_[g.out_net] = en ? y : 0u;
                    trial_net_arr_[g.out_net] = 0.0;
                }
                return;
            }
            const std::uint8_t cur_out = comm_out_[gi];
            if (y == cur_out) {
                trial_out_[gi] = cur_out;
                trial_pend_[gi] = 0u;
                trial_due_[gi] = std::numeric_limits<double>::infinity();
                if (g.out_net != kNoNet && net_is_single_driven_[g.out_net] != 0u) {
                    trial_net_val_[g.out_net] = en ? cur_out : 0u;
                    trial_net_arr_[g.out_net] = comm_net_arr_[g.out_net];
                }
                return;
            }
            const double d_s = (y != 0u) ? g.rise_delay_s : g.fall_delay_s;
            if (comm_pend_[gi] != 0u && comm_pend_val_[gi] == y && comm_due_[gi] <= ctx.time_s + 1.0e-18) {
                trial_out_[gi] = y;
                trial_pend_[gi] = 0u;
                trial_due_[gi] = std::numeric_limits<double>::infinity();
                if (g.out_net != kNoNet && net_is_single_driven_[g.out_net] != 0u) {
                    trial_net_val_[g.out_net] = en ? y : 0u;
                    trial_net_arr_[g.out_net] = comm_due_[gi];
                }
            } else if (!g.is_cyclic && t_in + d_s <= ctx.time_s + 1.0e-18) {
                trial_out_[gi] = y;
                trial_pend_[gi] = 0u;
                trial_due_[gi] = std::numeric_limits<double>::infinity();
                if (g.out_net != kNoNet && net_is_single_driven_[g.out_net] != 0u) {
                    trial_net_val_[g.out_net] = en ? y : 0u;
                    trial_net_arr_[g.out_net] = t_in + d_s;
                }
            } else {
                trial_out_[gi] = cur_out;
                trial_pend_[gi] = 1u;
                trial_pend_val_[gi] = y;
                trial_due_[gi] = (comm_pend_[gi] != 0u && comm_pend_val_[gi] == y)
                                     ? comm_due_[gi]
                                     : (ctx.time_s + d_s);
                if (g.out_net != kNoNet && net_is_single_driven_[g.out_net] != 0u) {
                    trial_net_val_[g.out_net] = en ? cur_out : 0u;
                    trial_net_arr_[g.out_net] = comm_net_arr_[g.out_net];
                }
            }
        };

        for (std::uint32_t gi : topo_order_) {
            step_gate(gi);
        }
        if (!cyclic_gates_.empty()) {
            for (int iter = 0; iter < 3; ++iter) {
                for (std::uint32_t gi : cyclic_gates_) {
                    step_gate(gi);
                }
            }
        }
        trial_initialized_ = true;

        /* Stamp 1x1 Norton conductances at each gate output. */
        for (std::size_t gi = 0u; gi < gates_.size(); ++gi) {
            const auto& g = gates_[gi];
            if (!g.out_unk.has_value()) continue;
            const double v_out = (g.out_unk->value < ctx.x.size()) ? ctx.x[g.out_unk->value] : 0.0;
            const bool active = (g.op != GateOp::Tristate) || (trial_en_[gi] != 0u);
            const double g_out = active ? 1.0 : 1.0e-9;
            const double v_tgt = active ? static_cast<double>(trial_out_[gi]) : 0.0;
            if (!t.add_f(*g.out_unk, g_out * (v_out - v_tgt)) || !stamp_df(t, g.out_diag, g_out)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "digital gate bank stamp failed");
            }
        }
        return Diagnostic::success();
    }

    void commit_trial() noexcept override {
        comm_net_val_ = trial_net_val_;
        comm_net_arr_ = trial_net_arr_;
        comm_out_ = trial_out_;
        comm_en_ = trial_en_;
        comm_pend_ = trial_pend_;
        comm_pend_val_ = trial_pend_val_;
        comm_due_ = trial_due_;
        initialized_ = trial_initialized_;
    }

    void rollback_trial() noexcept override {
        trial_net_val_ = comm_net_val_;
        trial_net_arr_ = comm_net_arr_;
        trial_out_ = comm_out_;
        trial_en_ = comm_en_;
        trial_pend_ = comm_pend_;
        trial_pend_val_ = comm_pend_val_;
        trial_due_ = comm_due_;
        trial_initialized_ = initialized_;
    }

    void reset_history() noexcept override {
        std::fill(comm_net_val_.begin(), comm_net_val_.end(), 0u);
        std::fill(comm_net_arr_.begin(), comm_net_arr_.end(), 0.0);
        std::fill(comm_out_.begin(), comm_out_.end(), 0u);
        std::fill(comm_en_.begin(), comm_en_.end(), 1u);
        std::fill(comm_pend_.begin(), comm_pend_.end(), 0u);
        std::fill(comm_pend_val_.begin(), comm_pend_val_.end(), 0u);
        std::fill(comm_due_.begin(), comm_due_.end(), std::numeric_limits<double>::infinity());
        initialized_ = false;
        rollback_trial();
    }

private:
    DeviceDescriptor desc_;
    std::vector<std::optional<UnknownId>> net_unks_;
    std::vector<std::uint8_t> net_is_single_driven_;
    std::vector<std::uint32_t> in_nets_;
    std::vector<GateRec> gates_;
    std::vector<std::uint32_t> topo_order_;
    std::vector<std::uint32_t> cyclic_gates_;

    std::vector<std::uint8_t> comm_net_val_, trial_net_val_;
    std::vector<double> comm_net_arr_, trial_net_arr_;
    std::vector<std::uint8_t> comm_out_, trial_out_;
    std::vector<std::uint8_t> comm_en_, trial_en_;
    std::vector<std::uint8_t> comm_pend_, trial_pend_;
    std::vector<std::uint8_t> comm_pend_val_, trial_pend_val_;
    std::vector<double> comm_due_, trial_due_;
    bool initialized_{false}, trial_initialized_{false};
};

/*
 * Clean-room XSPICE d_process external peer device (POSIX pipe/fork/execvp).
 *
 * Ports: [in_0 .. in_{n_in-1}] clk rst [out_0 .. out_{n_out-1}]
 * On each rising clock edge in transient, writes one byte per input ('0'/'1') plus
 * newline and reads n_out bytes ('0'/'1') back from the peer's stdout. If the
 * configured process_file executable cannot be found on PATH, evaluate() returns
 * an explicit Unsupported diagnostic rather than fabricating output.
 */
class DProcessDevice final : public Device {
public:
    DProcessDevice(
        std::span<const std::optional<UnknownId>> p,
        const XspiceAnalogSpec& spec,
        std::vector<std::pair<std::uint32_t, std::uint32_t>>& coords) {
        desc_.kind_id = "xspice.d_process";
        desc_.display_name = "XSPICE External Digital Process";

        if (const auto it = spec.str_params.find("process_file"); it != spec.str_params.end()) {
            prog_ = it->second;
        }
        const auto cnt = static_cast<std::size_t>(std::max(0.0, get_num(spec, "process_params:count", 0.0)));
        for (std::size_t i = 0u; i < cnt; ++i) {
            if (const auto it = spec.str_params.find("process_params:" + std::to_string(i)); it != spec.str_params.end()) {
                args_.push_back(it->second);
            }
        }
        if (args_.empty()) {
            if (const auto it = spec.str_params.find("process_params"); it != spec.str_params.end() && !it->second.empty()) {
                args_.push_back(it->second);
            }
        }

        const std::size_t n_in = (spec.port_group_sizes.size() >= 1u) ? spec.port_group_sizes[0] : 0u;
        const std::size_t n_out = (spec.port_group_sizes.size() >= 4u) ? spec.port_group_sizes[3] : 0u;
        std::size_t off = 0u;
        for (std::size_t i = 0u; i < n_in && off < p.size(); ++i, ++off) in_unks_.push_back(p[off]);
        if (off < p.size()) clk_unk_ = p[off++];
        if (off < p.size()) rst_unk_ = p[off++];
        for (std::size_t i = 0u; i < n_out && off < p.size(); ++i, ++off) {
            out_unks_.push_back(p[off]);
            if (p[off].has_value()) coords.emplace_back(p[off]->value, p[off]->value);
        }
        out_diags_.assign(out_unks_.size(), std::nullopt);
        comm_out_.assign(out_unks_.size(), 0u);
        trial_out_.assign(out_unks_.size(), 0u);
    }

    ~DProcessDevice() override { stop_child(); }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }

    Diagnostic bind_slots(const CscPattern& pat) override {
        for (std::size_t i = 0u; i < out_unks_.size(); ++i) {
            if (out_unks_[i].has_value()) {
                SlotId s{};
                if (!pat.find_slot(out_unks_[i]->value, out_unks_[i]->value, s)) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "missing d_process CSC slot");
                }
                out_diags_[i] = s;
            }
        }
        return Diagnostic::success();
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        if (!ensure_spawned()) {
            return Diagnostic::error(StatusCode::Unsupported, init_error_);
        }
        const bool is_tran = (ctx.mode == AnalysisMode::Transient && !ctx.is_dc_op);
        const std::uint8_t clk_bit = (clk_unk_.has_value() && clk_unk_->value < ctx.x.size() && ctx.x[clk_unk_->value] >= 0.5) ? 1u : 0u;
        const std::uint8_t rst_bit = (rst_unk_.has_value() && rst_unk_->value < ctx.x.size() && ctx.x[rst_unk_->value] >= 0.5) ? 1u : 0u;

        trial_out_ = comm_out_;
        trial_clk_ = clk_bit;
        trial_init_ = true;
        if (is_tran && rst_bit != 0u) {
            std::fill(trial_out_.begin(), trial_out_.end(), 0u);
        } else if (is_tran && comm_init_ && clk_bit != 0u && comm_clk_ == 0u) {
            /* Exchange once per rising clock edge within this step (reused across Newton retries). */
            if (!step_exchanged_ || std::abs(ctx.time_s - exchanged_time_) > 1.0e-18) {
#if !defined(_WIN32)
                std::string req;
                req.reserve(in_unks_.size() + 1u);
                for (const auto& u : in_unks_) {
                    const bool b = (u.has_value() && u->value < ctx.x.size() && ctx.x[u->value] >= 0.5);
                    req.push_back(b ? '1' : '0');
                }
                req.push_back('\n');
                const ssize_t nw = ::write(fd_to_child_, req.data(), req.size());
                if (nw == static_cast<ssize_t>(req.size())) {
                    std::size_t got = 0u;
                    std::vector<char> buf(out_unks_.size() + 1u, '0');
                    while (got < out_unks_.size()) {
                        char ch = 0;
                        const ssize_t nr = ::read(fd_from_child_, &ch, 1u);
                        if (nr <= 0) break;
                        if (ch == '0' || ch == '1') buf[got++] = ch;
                    }
                    for (std::size_t i = 0u; i < got; ++i) {
                        trial_out_[i] = (buf[i] == '1') ? 1u : 0u;
                    }
                }
#endif
                step_exchanged_ = true;
                exchanged_time_ = ctx.time_s;
                exchanged_out_ = trial_out_;
            } else {
                trial_out_ = exchanged_out_;
            }
        }

        for (std::size_t i = 0u; i < out_unks_.size(); ++i) {
            if (!out_unks_[i].has_value()) continue;
            const double v_out = (out_unks_[i]->value < ctx.x.size()) ? ctx.x[out_unks_[i]->value] : 0.0;
            const double v_tgt = static_cast<double>(trial_out_[i]);
            if (!t.add_f(*out_unks_[i], v_out - v_tgt) || !stamp_df(t, out_diags_[i], 1.0)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "d_process stamp failed");
            }
        }
        return Diagnostic::success();
    }

    void commit_trial() noexcept override {
        comm_out_ = trial_out_;
        comm_clk_ = trial_clk_;
        comm_init_ = trial_init_;
    }

    void rollback_trial() noexcept override {
        trial_out_ = comm_out_;
        trial_clk_ = comm_clk_;
        trial_init_ = comm_init_;
    }

    void reset_history() noexcept override {
        std::fill(comm_out_.begin(), comm_out_.end(), 0u);
        comm_clk_ = 0u;
        comm_init_ = false;
        step_exchanged_ = false;
        exchanged_time_ = -1.0;
        rollback_trial();
    }

private:
    static bool executable_exists(const std::string& prog) {
#if defined(_WIN32)
        (void)prog;
        return false;
#else
        if (prog.empty()) return false;
        if (prog.find('/') != std::string::npos) {
            return ::access(prog.c_str(), X_OK) == 0;
        }
        const char* path_env = std::getenv("PATH");
        if (!path_env) return false;
        const std::string path_s(path_env);
        std::size_t start = 0u;
        while (start <= path_s.size()) {
            const std::size_t colon = path_s.find(':', start);
            const std::string dir = (colon == std::string::npos)
                                        ? path_s.substr(start)
                                        : path_s.substr(start, colon - start);
            if (!dir.empty()) {
                const std::string cand = dir + "/" + prog;
                if (::access(cand.c_str(), X_OK) == 0) return true;
            }
            if (colon == std::string::npos) break;
            start = colon + 1u;
        }
        return false;
#endif
    }

    bool ensure_spawned() {
        if (spawn_checked_) return init_error_.empty();
        spawn_checked_ = true;
#if defined(_WIN32)
        init_error_ = "d_process: POSIX process pipes unavailable on Windows";
        return false;
#else
        if (!executable_exists(prog_)) {
            init_error_ = "d_process: executable '" + prog_ + "' not found";
            return false;
        }
        int in_pipe[2]{-1, -1};
        int out_pipe[2]{-1, -1};
        if (::pipe(in_pipe) != 0 || ::pipe(out_pipe) != 0) {
            if (in_pipe[0] >= 0) { ::close(in_pipe[0]); ::close(in_pipe[1]); }
            init_error_ = "d_process: failed to create pipes";
            return false;
        }
        const pid_t pid = ::fork();
        if (pid < 0) {
            ::close(in_pipe[0]); ::close(in_pipe[1]);
            ::close(out_pipe[0]); ::close(out_pipe[1]);
            init_error_ = "d_process: fork failed";
            return false;
        }
        if (pid == 0) {
            ::dup2(in_pipe[0], STDIN_FILENO);
            ::dup2(out_pipe[1], STDOUT_FILENO);
            ::close(in_pipe[0]); ::close(in_pipe[1]);
            ::close(out_pipe[0]); ::close(out_pipe[1]);
            std::vector<char*> argv;
            argv.push_back(const_cast<char*>(prog_.c_str()));
            for (auto& a : args_) argv.push_back(const_cast<char*>(a.c_str()));
            argv.push_back(nullptr);
            ::execvp(prog_.c_str(), argv.data());
            ::_exit(127);
        }
        ::close(in_pipe[0]);
        ::close(out_pipe[1]);
        child_pid_ = static_cast<long>(pid);
        fd_to_child_ = in_pipe[1];
        fd_from_child_ = out_pipe[0];
        return true;
#endif
    }

    void stop_child() noexcept {
#if !defined(_WIN32)
        if (fd_to_child_ >= 0) { ::close(fd_to_child_); fd_to_child_ = -1; }
        if (fd_from_child_ >= 0) { ::close(fd_from_child_); fd_from_child_ = -1; }
        if (child_pid_ > 0) {
            int st = 0;
            const pid_t p = static_cast<pid_t>(child_pid_);
            ::kill(p, SIGTERM);
            ::waitpid(p, &st, 0);
            child_pid_ = -1;
        }
#endif
    }

    DeviceDescriptor desc_;
    std::string prog_;
    std::vector<std::string> args_;
    std::vector<std::optional<UnknownId>> in_unks_, out_unks_;
    std::optional<UnknownId> clk_unk_, rst_unk_;
    std::vector<std::optional<SlotId>> out_diags_;
    std::vector<std::uint8_t> comm_out_, trial_out_, exchanged_out_;
    std::uint8_t comm_clk_{0u}, trial_clk_{0u};
    bool comm_init_{false}, trial_init_{false};
    bool step_exchanged_{false};
    double exchanged_time_{-1.0};
    bool spawn_checked_{false};
    std::string init_error_;
    int fd_to_child_{-1};
    int fd_from_child_{-1};
    long child_pid_{-1};
};

/*
 * Native XSPICE adc_bridge device (N channels packed as [in_p0, in_n0, out0, ...]).
 * Stamps a branch-free 1x1 Norton smooth comparator (g_out = 1 S) using exact analytical
 * tanh derivative without bytecode VM overhead or extra driver nodes.
 */
class AdcBridgeDevice final : public Device {
public:
    AdcBridgeDevice(
        std::span<const std::optional<UnknownId>> p,
        const XspiceAnalogSpec& spec,
        CoordList& coords)
        : vmid_(get_num(spec, "vmid", 0.5)),
          slope_(std::max(1.0e-6, get_num(spec, "slope", 0.05))) {
        desc_.kind_id = "xspice.adc_bridge";
        desc_.display_name = "XSPICE Native ADC Bridge";
        const std::size_t n_ch = p.size() / 3u;
        ch_.reserve(n_ch);
        for (std::size_t k = 0u; k < n_ch; ++k) {
            Ch c{};
            c.in_p = p[3u * k];
            c.in_n = p[3u * k + 1u];
            c.out = p[3u * k + 2u];
            if (c.out.has_value()) {
                add_coord(coords, c.out, c.out);
                add_coord(coords, c.out, c.in_p);
                add_coord(coords, c.out, c.in_n);
            }
            ch_.push_back(c);
        }
    }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }

    Diagnostic bind_slots(const CscPattern& pat) override {
        for (auto& c : ch_) {
            if (!c.out.has_value()) continue;
            if (!bind_opt(pat, c.out, c.out, c.s_oo) ||
                !bind_opt(pat, c.out, c.in_p, c.s_op) ||
                !bind_opt(pat, c.out, c.in_n, c.s_on)) {
                return Diagnostic::error(StatusCode::InvalidArgument, "missing adc_bridge CSC slot");
            }
        }
        return Diagnostic::success();
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        const double inv_slope = 1.0 / slope_;
        for (auto& c : ch_) {
            if (!c.out.has_value()) continue;
            const double vin = node_v(ctx.x, c.in_p) - node_v(ctx.x, c.in_n);
            const double u = (vin - vmid_) * inv_slope;
            double sig = c.last_sig;
            double dsig = c.last_dsig;
            if (u != c.last_u) {
                if (u <= -12.0) {
                    sig = 0.0;
                    dsig = 0.0;
                } else if (u >= 12.0) {
                    sig = 1.0;
                    dsig = 0.0;
                } else {
                    const double th = std::tanh(u);
                    sig = 0.5 * (1.0 + th);
                    dsig = 0.5 * (1.0 - th * th) * inv_slope;
                }
                c.last_u = u;
                c.last_sig = sig;
                c.last_dsig = dsig;
            }
            const double vout = ctx.x[c.out->value];
            if (!t.add_f(*c.out, vout - sig) ||
                !stamp_df(t, c.s_oo, 1.0) ||
                !stamp_df(t, c.s_op, -dsig) ||
                !stamp_df(t, c.s_on, dsig)) {
                return Diagnostic::error(StatusCode::NumericalFailure, "adc_bridge stamp failed");
            }
        }
        return Diagnostic::success();
    }

    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}

private:
    struct Ch {
        std::optional<UnknownId> in_p, in_n, out;
        std::optional<SlotId> s_oo, s_op, s_on;
        double last_u{std::numeric_limits<double>::quiet_NaN()};
        double last_sig{0.0};
        double last_dsig{0.0};
    };
    DeviceDescriptor desc_;
    double vmid_{0.5};
    double slope_{0.05};
    std::vector<Ch> ch_;
};

/*
 * Native XSPICE dac_bridge device (N channels packed as [in0, out0, ...]).
 * When tau > 1e-15 s, stamps the exact branch-free Norton RC equivalent of V(tgt) -> 1 Ohm -> out || C(tau);
 * when tau <= 1e-15 s, stamps an ideal voltage branch per channel.
 */
class DacBridgeDevice final : public Device {
public:
    DacBridgeDevice(
        std::span<const std::optional<UnknownId>> p,
        std::span<const UnknownId> brs,
        const XspiceAnalogSpec& spec,
        CoordList& coords)
        : out_low_(get_num(spec, "out_low", 0.0)),
          out_span_(get_num(spec, "out_high", 1.0) - out_low_),
          tau_(get_num(spec, "tau", 0.0)),
          use_norton_(tau_ > 1.0e-15) {
        desc_.kind_id = "xspice.dac_bridge";
        desc_.display_name = "XSPICE Native DAC Bridge";
        const std::size_t n_ch = p.size() / 2u;
        ch_.reserve(n_ch);
        for (std::size_t k = 0u; k < n_ch; ++k) {
            Ch c{};
            c.in = p[2u * k];
            c.out = p[2u * k + 1u];
            if (use_norton_) {
                if (c.out.has_value()) {
                    add_coord(coords, c.out, c.out);
                    add_coord(coords, c.out, c.in);
                }
            } else {
                c.br = brs[k];
                add_coord(coords, c.out, c.br);
                add_coord(coords, c.br, c.out);
                add_coord(coords, c.br, c.in);
            }
            ch_.push_back(c);
        }
    }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }

    Diagnostic bind_slots(const CscPattern& pat) override {
        for (auto& c : ch_) {
            if (use_norton_) {
                if (!c.out.has_value()) continue;
                if (!bind_opt(pat, c.out, c.out, c.s_oo) ||
                    !bind_opt(pat, c.out, c.in, c.s_oi)) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "missing dac_bridge Norton CSC slot");
                }
            } else {
                if (!bind_opt(pat, c.out, c.br, c.s_ob) ||
                    !bind_opt(pat, c.br, c.out, c.s_bo) ||
                    !bind_opt(pat, c.br, c.in, c.s_bi)) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "missing dac_bridge branch CSC slot");
                }
            }
        }
        return Diagnostic::success();
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& t) override {
        for (auto& c : ch_) {
            const double vin = node_v(ctx.x, c.in);
            const double u = 10.0 * (vin - 0.5);
            double vtgt = c.last_vtgt;
            double dv = c.last_dv;
            if (u != c.last_u) {
                if (u <= -12.0) {
                    vtgt = out_low_;
                    dv = 0.0;
                } else if (u >= 12.0) {
                    vtgt = out_low_ + out_span_;
                    dv = 0.0;
                } else {
                    const double th = std::tanh(u);
                    vtgt = out_low_ + out_span_ * 0.5 * (1.0 + th);
                    dv = out_span_ * 5.0 * (1.0 - th * th);
                }
                c.last_u = u;
                c.last_vtgt = vtgt;
                c.last_dv = dv;
            }
            if (use_norton_) {
                if (!c.out.has_value()) continue;
                const double vout = ctx.x[c.out->value];
                if (!t.add_f(*c.out, vout - vtgt) ||
                    !t.add_q(*c.out, tau_ * vout) ||
                    !stamp_df(t, c.s_oo, 1.0) ||
                    !stamp_df(t, c.s_oi, -dv) ||
                    (c.s_oo.has_value() && !t.add_dq(*c.s_oo, tau_))) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "dac_bridge Norton stamp failed");
                }
            } else {
                const double vout = node_v(ctx.x, c.out);
                const double ibr = ctx.x[c.br->value];
                if (!stamp_f(t, c.out, ibr) ||
                    !t.add_f(*c.br, vout - vtgt) ||
                    !stamp_df(t, c.s_ob, 1.0) ||
                    !stamp_df(t, c.s_bo, 1.0) ||
                    !stamp_df(t, c.s_bi, -dv)) {
                    return Diagnostic::error(StatusCode::NumericalFailure, "dac_bridge branch stamp failed");
                }
            }
        }
        return Diagnostic::success();
    }

    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}

private:
    struct Ch {
        std::optional<UnknownId> in, out, br;
        std::optional<SlotId> s_oo, s_oi, s_ob, s_bo, s_bi;
        double last_u{std::numeric_limits<double>::quiet_NaN()};
        double last_vtgt{0.0};
        double last_dv{0.0};
    };
    DeviceDescriptor desc_;
    double out_low_{0.0};
    double out_span_{1.0};
    double tau_{0.0};
    bool use_norton_{false};
    std::vector<Ch> ch_;
};

}  // namespace

std::unique_ptr<dae::Device> create_xspice_analog_device(
    const core::XspiceAnalogSpec& spec,
    std::span<const std::optional<core::UnknownId>> port_unks,
    std::span<const core::UnknownId> branch_unks,
    std::span<const core::UnknownId> internal_unks,
    std::vector<std::pair<std::uint32_t, std::uint32_t>>& out_coords) {
    switch (spec.kind) {
        case XspiceAnalogKind::Potentiometer:
            return std::make_unique<PotentiometerDevice>(port_unks, spec, out_coords);
        case XspiceAnalogKind::Pswitch:
            return std::make_unique<PswitchDevice>(port_unks, spec, out_coords);
        case XspiceAnalogKind::Climit:
            return std::make_unique<ClimitDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::Ilimit:
            return std::make_unique<IlimitDevice>(port_unks, spec, out_coords);
        case XspiceAnalogKind::Sidiode:
            return std::make_unique<SidiodeDevice>(port_unks, spec, out_coords);
        case XspiceAnalogKind::Spice2Poly:
            return std::make_unique<Spice2PolyDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::MultiInputPwl:
            return std::make_unique<MultiInputPwlDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::Hyst:
            return std::make_unique<HystDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::Pwlts:
            return std::make_unique<PwltsDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::InductorIc:
            return std::make_unique<InductorIcDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::Int:
            return std::make_unique<IntDevice>(port_unks, branch_unks[0], internal_unks[0], spec, out_coords);
        case XspiceAnalogKind::Memristor:
            return std::make_unique<MemristorDevice>(port_unks, internal_unks[0], spec, out_coords);
        case XspiceAnalogKind::Delay:
            return std::make_unique<DelayDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::Tline:
            return std::make_unique<XspiceTlineDevice>(port_unks, branch_unks[0], branch_unks[1], spec, out_coords);
        case XspiceAnalogKind::Cpline:
            return std::make_unique<XspiceCplineDevice>(port_unks, branch_unks, spec, out_coords);
        case XspiceAnalogKind::Xfer:
            return std::make_unique<XferDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::Adc:
            return std::make_unique<AdcDevice>(port_unks, branch_unks, spec, out_coords);
        case XspiceAnalogKind::Dac:
            return std::make_unique<DacDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::Gain:
            return std::make_unique<GainDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::Summer:
            return std::make_unique<SummerDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::Mult:
            return std::make_unique<MultDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::Divide:
            return std::make_unique<DivideDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::Limit:
            return std::make_unique<LimitDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::Pwl:
            return std::make_unique<PwlDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::DDff:
            return std::make_unique<DDffDevice>(port_unks, spec, out_coords);
        case XspiceAnalogKind::DFdiv:
            return std::make_unique<DFdivDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::DOsc:
            return std::make_unique<DOscDevice>(port_unks, branch_unks[0], spec, out_coords);
        case XspiceAnalogKind::DJkff:
            return std::make_unique<DJkffDevice>(port_unks, spec, out_coords);
        case XspiceAnalogKind::DDlatch:
            return std::make_unique<DDlatchDevice>(port_unks, branch_unks, spec, out_coords);
        case XspiceAnalogKind::FileSource:
            return std::make_unique<FileSourceDevice>(port_unks, branch_unks, spec, out_coords);
        case XspiceAnalogKind::DSource:
        case XspiceAnalogKind::DVcd:
            return std::make_unique<DSourceDevice>(port_unks, branch_unks, spec, out_coords);
        case XspiceAnalogKind::DState:
            return std::make_unique<DStateDevice>(port_unks, branch_unks, spec, out_coords);
        case XspiceAnalogKind::DRam:
            return std::make_unique<DRamDevice>(port_unks, branch_unks, spec, out_coords);
        case XspiceAnalogKind::Table2d:
        case XspiceAnalogKind::Table3d:
            return std::make_unique<TableNdDevice>(port_unks, branch_unks, spec, out_coords);
        case XspiceAnalogKind::DProcess:
            return std::make_unique<DProcessDevice>(port_unks, spec, out_coords);
        case XspiceAnalogKind::AdcBridge:
            return std::make_unique<AdcBridgeDevice>(port_unks, spec, out_coords);
        case XspiceAnalogKind::DacBridge:
            return std::make_unique<DacBridgeDevice>(port_unks, branch_unks, spec, out_coords);
        case XspiceAnalogKind::RealDelay:
            return std::make_unique<RealDelayDevice>(port_unks, spec, out_coords);
        case XspiceAnalogKind::BidiBridge:
        case XspiceAnalogKind::DToReal:
        case XspiceAnalogKind::DigitalGate:
            return nullptr;
    }
    return nullptr;
}

std::unique_ptr<dae::Device> create_xspice_digital_gate_bank(
    std::span<const DigitalGateBankEntry> entries,
    std::vector<std::pair<std::uint32_t, std::uint32_t>>& out_coords) {
    return std::make_unique<XspiceDigitalGateBankDevice>(entries, out_coords);
}

void overwrite_xspice_analog_ac_matrix(
    const dae::Device& dev,
    double omega,
    std::span<std::complex<double>> a_vals,
    std::span<const std::size_t> slot_remap) noexcept {
    if (const auto* ac_dev = dynamic_cast<const XspiceAcOverridableDevice*>(&dev)) {
        ac_dev->overwrite_ac_matrix(omega, a_vals, slot_remap);
    }
}

}  // namespace spice::devices
