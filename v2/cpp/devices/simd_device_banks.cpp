#include "devices/simd_device_banks.hpp"

#include "core/contracts.hpp"
#include "core/simd.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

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

constexpr std::uint32_t kNoUnk = std::numeric_limits<std::uint32_t>::max();
constexpr std::size_t kNoSlot = std::numeric_limits<std::size_t>::max();
constexpr double kBoltzQ = 8.617333262e-5;
constexpr double kEpsOx = 3.9 * 8.854187817e-12;

inline std::uint32_t to_unk(std::optional<UnknownId> u) noexcept {
    return u.has_value() ? u->value : kNoUnk;
}

inline bool bind_slot_idx(
    const CscPattern& pat,
    std::uint32_t r,
    std::uint32_t c,
    std::size_t& out_slot) noexcept {
    if (r == kNoUnk || c == kNoUnk) {
        out_slot = kNoSlot;
        return true;
    }
    SlotId slot{};
    if (!pat.find_slot(r, c, slot)) return false;
    out_slot = slot.value;
    return true;
}

inline double read_v(std::span<const double> x, std::uint32_t u) noexcept {
    return (u == kNoUnk) ? 0.0 : x[u];
}

inline void add_vec(std::span<double> v, std::uint32_t u, double val) noexcept {
    if (u != kNoUnk) v[u] += val;
}

inline void add_mat(std::span<double> m, std::size_t slot, double val) noexcept {
    if (slot != kNoSlot) m[slot] += val;
}

/* SPICE3f5 PN depletion charge and capacitance (matches semiconductor_devices.cpp). */
inline void pn_depletion_qc(double vj, double cj0, double pb, double mj, double& out_q, double& out_c) noexcept {
    if (cj0 <= 0.0) {
        out_q = 0.0;
        out_c = 0.0;
        return;
    }
    constexpr double fc = 0.5;
    const double fcpb = fc * pb;
    const double one_m_m = 1.0 - mj;
    if (vj < fcpb) {
        const double s = std::max(1.0 - vj / pb, 1.0e-6);
        out_c = cj0 * std::pow(s, -mj);
        out_q = cj0 * pb * (1.0 - std::pow(s, one_m_m)) / one_m_m;
    } else {
        const double f1 = pb * (1.0 - std::pow(1.0 - fc, one_m_m)) / one_m_m;
        const double f2 = std::pow(1.0 - fc, 1.0 + mj);
        const double f3 = 1.0 - fc * (1.0 + mj);
        const double dv = vj - fcpb;
        out_c = (cj0 / f2) * (f3 + (mj * vj) / pb);
        out_q = cj0 * f1 + (cj0 / f2) * (f3 * dv + (mj / (2.0 * pb)) * (vj * vj - fcpb * fcpb));
    }
}

/* ==================== 1. SOA SIMD-Batched Shockley Diode Bank ==================== */
class SimdDiodeBank final : public Device {
public:
    explicit SimdDiodeBank(std::vector<DiodeBankEntry> entries)
        : count_(entries.size()) {
        desc_.kind_id = "spice.diode.simd_bank";
        desc_.display_name = "SPICE Diode SIMD Bank";
        desc_.pins = {{"p", "anode"}, {"n", "cathode"}};

        p_unk_.resize(count_);
        n_unk_.resize(count_);
        slot_pp_.assign(count_, kNoSlot);
        slot_pn_.assign(count_, kNoSlot);
        slot_np_.assign(count_, kNoSlot);
        slot_nn_.assign(count_, kNoSlot);

        specs_.reserve(count_);
        gmin_.resize(count_);
        tt_s_.resize(count_);
        is_eff_.resize(count_);
        inv_nvt_.resize(count_);
        cjo_t_.resize(count_);
        vj_t_.resize(count_);
        m_grad_.resize(count_);
        fc_.resize(count_);

        vd_.resize(count_);
        i_out_.resize(count_);
        g_out_.resize(count_);
        q_out_.resize(count_);
        c_out_.resize(count_);

        for (std::size_t i = 0; i < count_; ++i) {
            p_unk_[i] = to_unk(entries[i].p);
            n_unk_[i] = to_unk(entries[i].n);
            const auto& sp = entries[i].spec;
            gmin_[i] = sp.gmin_siemens;
            tt_s_[i] = sp.tt_s;
            m_grad_[i] = sp.m_grading;
            fc_[i] = sp.fc;
            if (sp.cjo_farads > 0.0) has_any_cjo_ = true;
            specs_.push_back(std::move(entries[i].spec));
        }
    }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }

    Diagnostic bind_slots(const CscPattern& pat) override {
        for (std::size_t i = 0; i < count_; ++i) {
            if (!bind_slot_idx(pat, p_unk_[i], p_unk_[i], slot_pp_[i]) ||
                !bind_slot_idx(pat, p_unk_[i], n_unk_[i], slot_pn_[i]) ||
                !bind_slot_idx(pat, n_unk_[i], p_unk_[i], slot_np_[i]) ||
                !bind_slot_idx(pat, n_unk_[i], n_unk_[i], slot_nn_[i])) {
                return Diagnostic::error(StatusCode::InvalidArgument, "missing SimdDiodeBank CSC slot");
            }
        }
        return Diagnostic::success();
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& target) override {
        if (count_ == 0) return Diagnostic::success();
        const double t_k = std::max(50.0, ctx.temperature_k);
        if (std::abs(t_k - cached_temp_k_) > 1.0e-9) {
            update_temperature_cache(t_k);
        }

        /* 1. Gather junction voltages into contiguous SOA buffer. */
        for (std::size_t i = 0; i < count_; ++i) {
            const double vd = read_v(ctx.x, p_unk_[i]) - read_v(ctx.x, n_unk_[i]);
            if (!std::isfinite(vd)) [[unlikely]] {
                return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite diode voltage");
            }
            vd_[i] = vd;
        }

        /* 2. Vectorized AVX2+FMA / std::simd Shockley diode evaluation. */
        simd::shockley_diode_batch(
            vd_, is_eff_, inv_nvt_, gmin_, tt_s_, i_out_, g_out_, q_out_, c_out_);

        /* 3. Optional SPICE junction depletion charge/capacitance. */
        if (has_any_cjo_) {
            for (std::size_t i = 0; i < count_; ++i) {
                const double cjo = cjo_t_[i];
                if (cjo <= 0.0) continue;
                const double vd = vd_[i];
                const double vj = vj_t_[i];
                const double fc = fc_[i];
                const double mj = m_grad_[i];
                const double fcpb = fc * vj;
                const double one_m_m = 1.0 - mj;
                if (vd < fcpb) {
                    const double s = std::max(1.0 - vd / vj, 1.0e-6);
                    c_out_[i] += cjo * std::pow(s, -mj);
                    q_out_[i] += cjo * vj * (1.0 - std::pow(s, one_m_m)) / one_m_m;
                } else {
                    const double f1 = vj * (1.0 - std::pow(1.0 - fc, one_m_m)) / one_m_m;
                    const double f2 = std::pow(1.0 - fc, 1.0 + mj);
                    const double f3 = 1.0 - fc * (1.0 + mj);
                    const double dv = vd - fcpb;
                    c_out_[i] += (cjo / f2) * (f3 + (mj * vd) / vj);
                    q_out_[i] += cjo * f1 +
                                 (cjo / f2) * (f3 * dv + (mj / (2.0 * vj)) * (vd * vd - fcpb * fcpb));
                }
            }
        }

        /* 4. Direct scatter into pre-bound MNA vectors and CSC matrix slots. */
        for (std::size_t i = 0; i < count_; ++i) {
            const double iv = i_out_[i];
            const double gv = g_out_[i];
            const double qv = q_out_[i];
            const double cv = c_out_[i];
            if (!std::isfinite(iv) || !std::isfinite(gv) || !std::isfinite(qv) || !std::isfinite(cv)) [[unlikely]] {
                return Diagnostic::error(StatusCode::NumericalFailure, "nonfinite SimdDiodeBank stamp");
            }
            const std::uint32_t pu = p_unk_[i];
            const std::uint32_t nu = n_unk_[i];
            add_vec(target.f, pu, iv);
            add_vec(target.f, nu, -iv);
            add_vec(target.q, pu, qv);
            add_vec(target.q, nu, -qv);

            add_mat(target.df_dx, slot_pp_[i], gv);
            add_mat(target.df_dx, slot_pn_[i], -gv);
            add_mat(target.df_dx, slot_np_[i], -gv);
            add_mat(target.df_dx, slot_nn_[i], gv);

            add_mat(target.dq_dx, slot_pp_[i], cv);
            add_mat(target.dq_dx, slot_pn_[i], -cv);
            add_mat(target.dq_dx, slot_np_[i], -cv);
            add_mat(target.dq_dx, slot_nn_[i], cv);
        }
        return Diagnostic::success();
    }

    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}

private:
    void update_temperature_cache(double t_k) noexcept {
        cached_temp_k_ = t_k;
        for (std::size_t i = 0; i < count_; ++i) {
            const auto& sp = specs_[i];
            const double tnom_k = sp.tnom_c + 273.15;
            const double dt = t_k - tnom_k;
            const bool temp_changed = (std::abs(dt) > 1.0e-9);
            const double vt =
                (sp.vt_explicit || !temp_changed) ? sp.vt_volts : std::max(0.005, kBoltzQ * t_k);
            const double nvt = sp.n_emission * vt;
            const double scale = sp.area * sp.m_mult;

            double is_t = sp.is_amps;
            if (is_t > 0.0 && temp_changed) {
                const double ratio = t_k / tnom_k;
                const double vt_t = kBoltzQ * t_k;
                const double vt_nom = kBoltzQ * tnom_k;
                const double arg = std::clamp(
                    (sp.eg_ev / vt_nom - sp.eg_ev / vt_t) / std::max(0.1, sp.n_emission), -60.0, 60.0);
                is_t *= std::pow(ratio, sp.xti / std::max(0.1, sp.n_emission)) * std::exp(arg);
            }
            is_eff_[i] = scale * is_t;
            inv_nvt_[i] = 1.0 / nvt;

            double vj_t = sp.vj_volts;
            double cjo_t = scale * sp.cjo_farads;
            if (temp_changed && sp.cjo_farads > 0.0) {
                const double ratio = t_k / tnom_k;
                const double shift =
                    7.02e-4 * ((t_k * t_k) / (t_k + 1108.0) - (tnom_k * tnom_k) / (tnom_k + 1108.0));
                const double eg_t = std::max(0.1, sp.eg_ev - shift);
                const double vt_t = kBoltzQ * t_k;
                vj_t = std::max(0.05, ratio * sp.vj_volts - 3.0 * vt_t * std::log(ratio) - (ratio * sp.eg_ev - eg_t));
                const double c_fac = 1.0 + sp.m_grading * (4.0e-4 * dt + (1.0 - vj_t / sp.vj_volts));
                cjo_t = std::max(0.0, cjo_t * c_fac);
            }
            vj_t_[i] = vj_t;
            cjo_t_[i] = cjo_t;
        }
    }

    DeviceDescriptor desc_;
    std::size_t count_{0};
    double cached_temp_k_{-1.0};
    bool has_any_cjo_{false};

    std::vector<core::DiodeSpec> specs_;
    std::vector<std::uint32_t> p_unk_;
    std::vector<std::uint32_t> n_unk_;
    std::vector<std::size_t> slot_pp_;
    std::vector<std::size_t> slot_pn_;
    std::vector<std::size_t> slot_np_;
    std::vector<std::size_t> slot_nn_;

    std::vector<double> gmin_;
    std::vector<double> tt_s_;
    std::vector<double> is_eff_;
    std::vector<double> inv_nvt_;
    std::vector<double> cjo_t_;
    std::vector<double> vj_t_;
    std::vector<double> m_grad_;
    std::vector<double> fc_;

    std::vector<double> vd_;
    std::vector<double> i_out_;
    std::vector<double> g_out_;
    std::vector<double> q_out_;
    std::vector<double> c_out_;
};

/* ==================== 2. SOA SIMD-Batched Level-1 MOSFET Bank ==================== */
class SimdMosfetL1Bank final : public Device {
public:
    explicit SimdMosfetL1Bank(std::vector<MosfetL1BankEntry> entries)
        : count_(entries.size()) {
        desc_.kind_id = "spice.mosfet.level1.simd_bank";
        desc_.display_name = "SPICE MOSFET Level-1 SIMD Bank";
        desc_.pins = {{"d", "drain"}, {"g", "gate"}, {"s", "source"}, {"b", "bulk"}};

        terms_.resize(count_);
        slots_.resize(count_);
        sgn_.resize(count_);
        vth0_mag_.resize(count_);
        gamma_.resize(count_);
        phi_.resize(count_);
        sqrt_phi_.resize(count_);
        beta_.resize(count_);
        lambda_.resize(count_);
        c_ox_tot_.resize(count_);
        cgso_.resize(count_);
        cgdo_.resize(count_);
        cgbo_.resize(count_);
        js_eff_.resize(count_);
        cbs_eff_.resize(count_);
        cbd_eff_.resize(count_);

        reversed_.resize(count_);
        vgs_.resize(count_);
        vds_.resize(count_);
        vbs_.resize(count_);
        vbd_.resize(count_);
        vgb_.resize(count_);
        ids_.resize(count_);
        gm_.resize(count_);
        gds_.resize(count_);
        gmb_.resize(count_);
        qd_int_.resize(count_);
        qs_int_.resize(count_);
        dqd_dvgs_.resize(count_);
        dqd_dvds_.resize(count_);
        dqd_dvbs_.resize(count_);
        dqs_dvgs_.resize(count_);
        dqs_dvds_.resize(count_);
        dqs_dvbs_.resize(count_);

        inv_vt_.resize(count_);
        bulk_gmin_.resize(count_);
        zero_tt_.assign(count_, 0.0);
        ibs_.resize(count_);
        gbs_.resize(count_);
        ibd_.resize(count_);
        gbd_.resize(count_);
        q_dummy_.resize(count_);
        c_dummy_.resize(count_);

        for (std::size_t i = 0; i < count_; ++i) {
            const auto& e = entries[i];
            terms_[i] = {to_unk(e.d), to_unk(e.g), to_unk(e.s), to_unk(e.b)};
            slots_[i].fill(kNoSlot);
            const auto& sp = e.spec;
            bulk_gmin_[i] = sp.junction_gmin_siemens;
            const double mult = sp.m_mult;
            const double w = std::max(1.0e-9, sp.w_m - 2.0 * sp.wd_m);
            const double l = std::max(1.0e-9, sp.l_m - 2.0 * sp.ld_m);
            const double cox = kEpsOx / sp.tox_m;

            sgn_[i] = sp.is_pmos ? -1.0 : 1.0;
            vth0_mag_[i] = std::abs(sp.vth0_volts);
            gamma_[i] = sp.gamma_v12;
            phi_[i] = sp.phi_volts;
            sqrt_phi_[i] = std::sqrt(sp.phi_volts);
            beta_[i] = mult * sp.kp_a_per_v2 * (w / l);
            lambda_[i] = sp.lambda_per_v;
            c_ox_tot_[i] = mult * cox * w * l;
            cgso_[i] = mult * sp.cgso_f_per_m * w;
            cgdo_[i] = mult * sp.cgdo_f_per_m * w;
            cgbo_[i] = mult * sp.cgbo_f_per_m * l;
            js_eff_[i] = mult * sp.js_amps;
            cbs_eff_[i] = mult * sp.cbs_farads;
            cbd_eff_[i] = mult * sp.cbd_farads;
            if (js_eff_[i] > 0.0) has_any_bulk_diode_ = true;
            if (cbs_eff_[i] > 0.0 || cbd_eff_[i] > 0.0) has_any_bulk_cap_ = true;
        }
    }

    const DeviceDescriptor& descriptor() const noexcept override { return desc_; }

    Diagnostic bind_slots(const CscPattern& pat) override {
        for (std::size_t i = 0; i < count_; ++i) {
            for (std::size_t r = 0; r < 4u; ++r) {
                for (std::size_t c = 0; c < 4u; ++c) {
                    if (!bind_slot_idx(pat, terms_[i][r], terms_[i][c], slots_[i][r * 4u + c])) {
                        return Diagnostic::error(StatusCode::InvalidArgument, "missing SimdMosfetL1Bank CSC slot");
                    }
                }
            }
        }
        return Diagnostic::success();
    }

    Diagnostic evaluate(const EvalContext& ctx, StampTarget& target) override {
        if (count_ == 0) return Diagnostic::success();
        const double vt = std::max(0.01, kBoltzQ * ctx.temperature_k);

        /* 1. Gather polarity-normalized terminal voltages & handle symmetric Vds < 0 swap. */
        for (std::size_t i = 0; i < count_; ++i) {
            const double sgn = sgn_[i];
            const double vd_raw = sgn * read_v(ctx.x, terms_[i][0]);
            const double vg = sgn * read_v(ctx.x, terms_[i][1]);
            const double vs_raw = sgn * read_v(ctx.x, terms_[i][2]);
            const double vb = sgn * read_v(ctx.x, terms_[i][3]);
            const bool rev = (vd_raw < vs_raw);
            reversed_[i] = rev ? 1u : 0u;
            const double vd = rev ? vs_raw : vd_raw;
            const double vs = rev ? vd_raw : vs_raw;
            vgs_[i] = vg - vs;
            vds_[i] = vd - vs;
            vbs_[i] = vb - vs;
            vbd_[i] = vb - vd;
            vgb_[i] = vg - vb;
        }

        /* 2. Vectorized AVX2+FMA / std::simd Level-1 channel + exact Ward-Dutton charges & derivatives. */
        simd::mosfet_l1_channel_batch(
            vgs_, vds_, vbs_, vth0_mag_, gamma_, phi_, sqrt_phi_, beta_, lambda_, c_ox_tot_,
            ids_, gm_, gds_, gmb_,
            qd_int_, qs_int_,
            dqd_dvgs_, dqd_dvds_, dqd_dvbs_,
            dqs_dvgs_, dqs_dvds_, dqs_dvbs_);

        /* 3. Vectorized bulk PN junction diodes (exact match to pn_junction_current in MosfetDevice). */
        if (has_any_bulk_diode_) {
            std::fill(inv_vt_.begin(), inv_vt_.end(), 1.0 / vt);
            simd::shockley_diode_batch(
                vbs_, js_eff_, inv_vt_, bulk_gmin_, zero_tt_, ibs_, gbs_, q_dummy_, c_dummy_);
            simd::shockley_diode_batch(
                vbd_, js_eff_, inv_vt_, bulk_gmin_, zero_tt_, ibd_, gbd_, q_dummy_, c_dummy_);
        } else {
            for (std::size_t i = 0; i < count_; ++i) {
                ibs_[i] = bulk_gmin_[i] * vbs_[i];
                gbs_[i] = bulk_gmin_[i];
                ibd_[i] = bulk_gmin_[i] * vbd_[i];
                gbd_[i] = bulk_gmin_[i];
            }
        }

        /* 4. Direct 4x4 scatter into pre-bound MNA vectors and CSC matrix slots. */
        for (std::size_t i = 0; i < count_; ++i) {
            const double sgn = sgn_[i];
            const std::size_t id = reversed_[i] ? 2u : 0u;  /* effective drain slot index (0=d, 2=s) */
            const std::size_t ig = 1u;
            const std::size_t is = reversed_[i] ? 0u : 2u;  /* effective source slot index */
            const std::size_t ib = 3u;

            const double i_d_eff = ids_[i] - ibd_[i];
            const double i_s_eff = -ids_[i] - ibs_[i];
            const double i_b_eff = ibs_[i] + ibd_[i];

            const double cgso = cgso_[i];
            const double cgdo = cgdo_[i];
            const double cgb_tot = cgbo_[i] + 0.15 * c_ox_tot_[i];
            const double vgd = vgs_[i] - vds_[i];

            double q_bs = 0.0, c_bs = 0.0, q_bd = 0.0, c_bd = 0.0;
            if (has_any_bulk_cap_) {
                pn_depletion_qc(vbs_[i], cbs_eff_[i], 0.8, 0.5, q_bs, c_bs);
                pn_depletion_qc(vbd_[i], cbd_eff_[i], 0.8, 0.5, q_bd, c_bd);
            }

            const double q_g_chan = -(qd_int_[i] + qs_int_[i]);
            const double q_g = q_g_chan + cgso * vgs_[i] + cgdo * vgd + cgb_tot * vgb_[i];
            const double q_d = qd_int_[i] - cgdo * vgd - q_bd;
            const double q_s = qs_int_[i] - cgso * vgs_[i] - q_bs;
            const double q_b = -cgb_tot * vgb_[i] + q_bs + q_bd;

            const auto& u = terms_[i];
            add_vec(target.f, u[id], sgn * i_d_eff);
            add_vec(target.f, u[is], sgn * i_s_eff);
            add_vec(target.f, u[ib], sgn * i_b_eff);

            add_vec(target.q, u[ig], sgn * q_g);
            add_vec(target.q, u[id], sgn * q_d);
            add_vec(target.q, u[is], sgn * q_s);
            add_vec(target.q, u[ib], sgn * q_b);

            const auto& sl = slots_[i];
            auto stamp_g = [&](std::size_t r, std::size_t c, double val) noexcept {
                add_mat(target.df_dx, sl[r * 4u + c], val);
            };
            auto stamp_c = [&](std::size_t r, std::size_t c, double val) noexcept {
                add_mat(target.dq_dx, sl[r * 4u + c], val);
            };
            auto stamp_c_2term = [&](std::size_t a, std::size_t b, double cval) noexcept {
                if (cval == 0.0) return;
                add_mat(target.dq_dx, sl[a * 4u + a], cval);
                add_mat(target.dq_dx, sl[b * 4u + b], cval);
                add_mat(target.dq_dx, sl[a * 4u + b], -cval);
                add_mat(target.dq_dx, sl[b * 4u + a], -cval);
            };

            const double gm = gm_[i];
            const double gds = gds_[i];
            const double gmb = gmb_[i];
            const double g_sum = gm + gds + gmb;
            const double gbs = gbs_[i];
            const double gbd = gbd_[i];

            /* Drain row (id): d(ids - ibd)/d(d, g, s, b) */
            stamp_g(id, id, gds + gbd);
            stamp_g(id, ig, gm);
            stamp_g(id, is, -g_sum);
            stamp_g(id, ib, gmb - gbd);

            /* Source row (is): d(-ids - ibs)/d(d, g, s, b) */
            stamp_g(is, id, -gds);
            stamp_g(is, ig, -gm);
            stamp_g(is, is, g_sum + gbs);
            stamp_g(is, ib, -gmb - gbs);

            /* Bulk row (ib): d(ibs + ibd)/d(d, g, s, b) */
            stamp_g(ib, id, -gbd);
            stamp_g(ib, is, -gbs);
            stamp_g(ib, ib, gbs + gbd);

            /* Exact Ward-Dutton channel capacitance stamps: d(qd_int, qs_int, qg_chan)/d(d, g, s, b). */
            const double dqd_g = dqd_dvgs_[i];
            const double dqd_d = dqd_dvds_[i];
            const double dqd_b = dqd_dvbs_[i];
            const double dqs_g = dqs_dvgs_[i];
            const double dqs_d = dqs_dvds_[i];
            const double dqs_b = dqs_dvbs_[i];
            const double dqg_g = -(dqd_g + dqs_g);
            const double dqg_d = -(dqd_d + dqs_d);
            const double dqg_b = -(dqd_b + dqs_b);

            stamp_c(id, id, dqd_d);
            stamp_c(id, ig, dqd_g);
            stamp_c(id, is, -(dqd_d + dqd_g + dqd_b));
            stamp_c(id, ib, dqd_b);

            stamp_c(is, id, dqs_d);
            stamp_c(is, ig, dqs_g);
            stamp_c(is, is, -(dqs_d + dqs_g + dqs_b));
            stamp_c(is, ib, dqs_b);

            stamp_c(ig, id, dqg_d);
            stamp_c(ig, ig, dqg_g);
            stamp_c(ig, is, -(dqg_d + dqg_g + dqg_b));
            stamp_c(ig, ib, dqg_b);

            /* Symmetric overlap, bulk depletion, and junction capacitive stamps. */
            stamp_c_2term(ig, is, cgso);
            stamp_c_2term(ig, id, cgdo);
            stamp_c_2term(ig, ib, cgb_tot);
            stamp_c_2term(ib, is, c_bs);
            stamp_c_2term(ib, id, c_bd);
        }
        return Diagnostic::success();
    }

    void commit_trial() noexcept override {}
    void rollback_trial() noexcept override {}

private:
    DeviceDescriptor desc_;
    std::size_t count_{0};
    bool has_any_bulk_diode_{false};
    bool has_any_bulk_cap_{false};

    std::vector<std::array<std::uint32_t, 4>> terms_;
    std::vector<std::array<std::size_t, 16>> slots_;

    std::vector<double> sgn_;
    std::vector<double> vth0_mag_;
    std::vector<double> gamma_;
    std::vector<double> phi_;
    std::vector<double> sqrt_phi_;
    std::vector<double> beta_;
    std::vector<double> lambda_;
    std::vector<double> c_ox_tot_;
    std::vector<double> cgso_;
    std::vector<double> cgdo_;
    std::vector<double> cgbo_;
    std::vector<double> js_eff_;
    std::vector<double> cbs_eff_;
    std::vector<double> cbd_eff_;

    std::vector<std::uint8_t> reversed_;
    std::vector<double> vgs_;
    std::vector<double> vds_;
    std::vector<double> vbs_;
    std::vector<double> vbd_;
    std::vector<double> vgb_;
    std::vector<double> ids_;
    std::vector<double> gm_;
    std::vector<double> gds_;
    std::vector<double> gmb_;
    std::vector<double> qd_int_;
    std::vector<double> qs_int_;
    std::vector<double> dqd_dvgs_;
    std::vector<double> dqd_dvds_;
    std::vector<double> dqd_dvbs_;
    std::vector<double> dqs_dvgs_;
    std::vector<double> dqs_dvds_;
    std::vector<double> dqs_dvbs_;

    std::vector<double> inv_vt_;
    std::vector<double> bulk_gmin_;
    std::vector<double> zero_tt_;
    std::vector<double> ibs_;
    std::vector<double> gbs_;
    std::vector<double> ibd_;
    std::vector<double> gbd_;
    std::vector<double> q_dummy_;
    std::vector<double> c_dummy_;
};

}  // namespace

bool is_simd_diode_eligible(const core::DiodeSpec& spec) noexcept {
    return spec.rs_ohms <= 0.0 &&
           spec.isr_amps <= 0.0 &&
           spec.bv_volts <= 0.0 &&
           spec.ikf_amps <= 0.0 &&
           spec.ip_amps <= 0.0;
}

bool is_simd_mosfet_l1_eligible(const core::MosfetSpec& spec) noexcept {
    return spec.level == 1 &&
           spec.rd_ohms <= 0.0 &&
           spec.rs_ohms <= 0.0;
}

std::unique_ptr<Device> create_simd_diode_bank(std::vector<DiodeBankEntry> entries) {
    return std::make_unique<SimdDiodeBank>(std::move(entries));
}

std::unique_ptr<Device> create_simd_mosfet_l1_bank(std::vector<MosfetL1BankEntry> entries) {
    return std::make_unique<SimdMosfetL1Bank>(std::move(entries));
}

}  // namespace spice::devices
