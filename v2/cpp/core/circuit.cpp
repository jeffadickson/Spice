#include "core/circuit.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

namespace spice::core {

namespace {

constexpr std::size_t kMaxBreakpointsPerSource = 100'000u;

template <class... Ts>
struct Overloaded : Ts... {
    using Ts::operator()...;
};
template <class... Ts>
Overloaded(Ts...) -> Overloaded<Ts...>;

bool is_finite_complex(std::complex<double> z) noexcept {
    return std::isfinite(z.real()) && std::isfinite(z.imag());
}

std::uint64_t splitmix64(std::uint64_t x) noexcept {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30u)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27u)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31u);
}

/* Deterministic zero-mean unit-variance Gaussian sample for (seed, sample_index). */
double trnoise_sample(std::uint64_t seed, std::uint64_t index) noexcept {
    const std::uint64_t h1 = splitmix64(seed ^ (index * 0x9e3779b97f4a7c15ULL + 0x243f6a8885a308d3ULL));
    const std::uint64_t h2 = splitmix64(h1 ^ 0x13198a2e03707344ULL);
    constexpr double kInv53 = 1.0 / 9007199254740992.0; /* 2^-53 */
    const double u1 = std::max(1.0e-15, (static_cast<double>(h1 >> 11u) + 0.5) * kInv53);
    const double u2 = (static_cast<double>(h2 >> 11u) + 0.5) * kInv53;
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * std::numbers::pi * u2);
}

}  // namespace

Diagnostic validate_waveform(const Waveform& wf, const std::string& subject) {
    return std::visit(
        Overloaded{
            [&](const DcWaveform& w) -> Diagnostic {
                if (!std::isfinite(w.value)) {
                    return Diagnostic::error(StatusCode::InvalidArgument, "nonfinite DC value", subject);
                }
                return Diagnostic::success();
            },
            [&](const PulseWaveform& w) -> Diagnostic {
                if (!std::isfinite(w.v1) || !std::isfinite(w.v2) || !std::isfinite(w.delay_s) ||
                    !std::isfinite(w.rise_s) || !std::isfinite(w.fall_s) || !std::isfinite(w.width_s) ||
                    !std::isfinite(w.period_s) || w.delay_s < 0.0 || w.rise_s < 0.0 ||
                    w.fall_s < 0.0 || w.width_s < 0.0 || w.period_s < 0.0) {
                    return Diagnostic::error(
                        StatusCode::InvalidArgument, "invalid PULSE waveform parameters", subject);
                }
                /* Match SPICE3f5/ngspice vsrcload.c semantics: rise + width + fall may exceed period
                 * (common in single-shot startup pulses like PULSE(0.5 0 0.1n 5n 1 1 1)); evaluation
                 * safely wraps t modulo period and evaluates piecewise segments in order. */
                return Diagnostic::success();
            },
            [&](const SineWaveform& w) -> Diagnostic {
                if (!std::isfinite(w.offset) || !std::isfinite(w.amplitude) || !std::isfinite(w.freq_hz) ||
                    !std::isfinite(w.delay_s) || !std::isfinite(w.damping_per_s) ||
                    !std::isfinite(w.phase_deg) || w.freq_hz < 0.0) {
                    return Diagnostic::error(
                        StatusCode::InvalidArgument, "invalid SIN waveform parameters", subject);
                }
                return Diagnostic::success();
            },
            [&](const PwlWaveform& w) -> Diagnostic {
                if (w.points.empty()) {
                    return Diagnostic::error(
                        StatusCode::InvalidArgument, "PWL waveform must have at least one point", subject);
                }
                if (!std::isfinite(w.delay_s) || w.delay_s < 0.0) {
                    return Diagnostic::error(
                        StatusCode::InvalidArgument, "invalid PWL TD delay", subject);
                }
                for (std::size_t i = 0; i < w.points.size(); ++i) {
                    if (!std::isfinite(w.points[i].time_s) || !std::isfinite(w.points[i].value)) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "nonfinite PWL point", subject);
                    }
                    if (i > 0 && w.points[i].time_s < w.points[i - 1].time_s) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "PWL times must be non-decreasing", subject);
                    }
                }
                if (w.repeat_from_s.has_value()) {
                    const double r = *w.repeat_from_s;
                    if (!std::isfinite(r) || r < w.points.front().time_s || r >= w.points.back().time_s) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid PWL repeat time R", subject);
                    }
                }
                return Diagnostic::success();
            },
            [&](const ExpWaveform& w) -> Diagnostic {
                if (!std::isfinite(w.v1) || !std::isfinite(w.v2) || !std::isfinite(w.td1_s) ||
                    !std::isfinite(w.tau1_s) || !std::isfinite(w.td2_s) || !std::isfinite(w.tau2_s) ||
                    w.td1_s < 0.0 || w.tau1_s <= 0.0 || w.td2_s < w.td1_s || w.tau2_s <= 0.0) {
                    return Diagnostic::error(
                        StatusCode::InvalidArgument, "invalid EXP waveform parameters", subject);
                }
                return Diagnostic::success();
            },
            [&](const SffmWaveform& w) -> Diagnostic {
                if (!std::isfinite(w.offset) || !std::isfinite(w.amplitude) || !std::isfinite(w.carrier_hz) ||
                    !std::isfinite(w.mod_index) || !std::isfinite(w.signal_hz) ||
                    w.carrier_hz < 0.0 || w.signal_hz < 0.0) {
                    return Diagnostic::error(
                        StatusCode::InvalidArgument, "invalid SFFM waveform parameters", subject);
                }
                return Diagnostic::success();
            },
            [&](const AmWaveform& w) -> Diagnostic {
                if (!std::isfinite(w.sa) || !std::isfinite(w.oc) || !std::isfinite(w.fm_hz) ||
                    !std::isfinite(w.fc_hz) || !std::isfinite(w.delay_s) ||
                    w.fm_hz < 0.0 || w.fc_hz < 0.0 || w.delay_s < 0.0) {
                    return Diagnostic::error(
                        StatusCode::InvalidArgument, "invalid AM waveform parameters", subject);
                }
                return Diagnostic::success();
            },
            [&](const TrNoiseWaveform& w) -> Diagnostic {
                if (!std::isfinite(w.na_rms) || !std::isfinite(w.nt_s) || !std::isfinite(w.nalpha) ||
                    !std::isfinite(w.namp) || w.na_rms < 0.0 || w.nt_s < 0.0 || w.nalpha < 0.0 || w.namp < 0.0) {
                    return Diagnostic::error(
                        StatusCode::InvalidArgument, "invalid TRNOISE waveform parameters", subject);
                }
                return Diagnostic::success();
            },
            [&](const PatWaveform& w) -> Diagnostic {
                if (!std::isfinite(w.v_hi) || !std::isfinite(w.v_lo) || !std::isfinite(w.delay_s) ||
                    !std::isfinite(w.rise_s) || !std::isfinite(w.fall_s) || !std::isfinite(w.bit_period_s) ||
                    w.delay_s < 0.0 || w.rise_s < 0.0 || w.fall_s < 0.0 || w.bit_period_s <= 0.0 ||
                    w.bits.empty()) {
                    return Diagnostic::error(
                        StatusCode::InvalidArgument, "invalid PAT waveform parameters", subject);
                }
                for (char c : w.bits) {
                    if (c != '0' && c != '1') {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "PAT bit string must contain only '0' and '1'", subject);
                    }
                }
                return Diagnostic::success();
            }},
        wf);
}

double evaluate_waveform(const Waveform& wf, double time_s) noexcept {
    return std::visit(
        Overloaded{
            [](const DcWaveform& w) noexcept -> double { return w.value; },
            [time_s](const PulseWaveform& w) noexcept -> double {
                if (time_s <= w.delay_s) return w.v1;
                double t = time_s - w.delay_s;
                if (w.period_s > 0.0) {
                    if (w.ncycles.has_value()) {
                        if (*w.ncycles == 0u || t >= static_cast<double>(*w.ncycles) * w.period_s) {
                            return w.v1;
                        }
                    }
                    t = std::fmod(t, w.period_s);
                    if (t < 0.0) t += w.period_s;
                }
                if (w.rise_s > 0.0 && t < w.rise_s) {
                    return w.v1 + (w.v2 - w.v1) * (t / w.rise_s);
                }
                if (t < w.rise_s + w.width_s) {
                    return w.v2;
                }
                const double fall_start = w.rise_s + w.width_s;
                if (w.fall_s > 0.0 && t < fall_start + w.fall_s) {
                    return w.v2 + (w.v1 - w.v2) * ((t - fall_start) / w.fall_s);
                }
                return w.v1;
            },
            [time_s](const SineWaveform& w) noexcept -> double {
                const double phase_rad = w.phase_deg * (std::numbers::pi / 180.0);
                if (time_s < w.delay_s) {
                    return w.offset + w.amplitude * std::sin(phase_rad);
                }
                double dt = time_s - w.delay_s;
                if (w.ncycles.has_value() && w.freq_hz > 0.0) {
                    const double max_dt = static_cast<double>(*w.ncycles) / w.freq_hz;
                    if (dt >= max_dt) dt = max_dt;
                }
                return w.offset + w.amplitude * std::exp(-w.damping_per_s * dt) *
                                      std::sin(2.0 * std::numbers::pi * w.freq_hz * dt + phase_rad);
            },
            [time_s](const PwlWaveform& w) noexcept -> double {
                if (w.points.empty()) return 0.0;
                double t = time_s - w.delay_s;
                if (t <= w.points.front().time_s) return w.points.front().value;
                if (t > w.points.back().time_s) {
                    if (w.repeat_from_s.has_value()) {
                        const double r = *w.repeat_from_s;
                        const double period = w.points.back().time_s - r;
                        if (period > 0.0) {
                            t = r + std::fmod(t - r, period);
                        } else {
                            return w.points.back().value;
                        }
                    } else {
                        return w.points.back().value;
                    }
                }
                if (w.points.size() == 1u) return w.points.front().value;
                const auto it = std::lower_bound(
                    w.points.begin() + 1, w.points.end(), t,
                    [](const PwlPoint& pt, double tv) noexcept { return pt.time_s < tv; });
                if (it == w.points.end()) return w.points.back().value;
                const auto& a = *(it - 1);
                const auto& b = *it;
                const double dt = b.time_s - a.time_s;
                if (dt <= 0.0) return b.value;
                return a.value + (b.value - a.value) * ((t - a.time_s) / dt);
            },
            [time_s](const ExpWaveform& w) noexcept -> double {
                if (time_s <= w.td1_s) return w.v1;
                const double rise = (w.v2 - w.v1) * (1.0 - std::exp(-(time_s - w.td1_s) / w.tau1_s));
                if (time_s <= w.td2_s) return w.v1 + rise;
                const double fall = (w.v1 - w.v2) * (1.0 - std::exp(-(time_s - w.td2_s) / w.tau2_s));
                return w.v1 + rise + fall;
            },
            [time_s](const SffmWaveform& w) noexcept -> double {
                const double twopi = 2.0 * std::numbers::pi;
                return w.offset +
                       w.amplitude * std::sin(twopi * w.carrier_hz * time_s +
                                              w.mod_index * std::sin(twopi * w.signal_hz * time_s));
            },
            [time_s](const AmWaveform& w) noexcept -> double {
                if (time_s < w.delay_s) return 0.0;
                const double dt = time_s - w.delay_s;
                const double twopi = 2.0 * std::numbers::pi;
                return w.sa * (w.oc + std::sin(twopi * w.fm_hz * dt)) * std::sin(twopi * w.fc_hz * dt);
            },
            [time_s](const TrNoiseWaveform& w) noexcept -> double {
                if (time_s <= 0.0 || w.nt_s <= 0.0 || (w.na_rms == 0.0 && w.namp == 0.0)) {
                    return 0.0;
                }
                const double pos = time_s / w.nt_s;
                const auto idx = static_cast<std::uint64_t>(std::floor(pos));
                const double frac = pos - static_cast<double>(idx);
                const double g0 = w.na_rms * trnoise_sample(w.seed, idx);
                const double g1 = w.na_rms * trnoise_sample(w.seed, idx + 1u);
                double val = g0 + (g1 - g0) * frac;
                if (w.namp > 0.0) {
                    /* Low-frequency colored noise component via multi-octave random walk sum. */
                    double pink = 0.0;
                    double weight = 1.0;
                    const double decay = std::pow(2.0, -0.5 * std::max(0.0, w.nalpha));
                    for (std::uint64_t oct = 0; oct < 6u; ++oct) {
                        const std::uint64_t stride = 1ULL << oct;
                        const std::uint64_t oi = idx / stride;
                        const double ofrac = (pos / static_cast<double>(stride)) - static_cast<double>(oi);
                        const double p0 = trnoise_sample(w.seed ^ (0x517cc1b727220a95ULL * (oct + 1u)), oi);
                        const double p1 = trnoise_sample(w.seed ^ (0x517cc1b727220a95ULL * (oct + 1u)), oi + 1u);
                        pink += weight * (p0 + (p1 - p0) * ofrac);
                        weight *= decay;
                    }
                    val += w.namp * (pink / 2.449489742783178); /* / sqrt(6) normalization */
                }
                return val;
            },
            [time_s](const PatWaveform& w) noexcept -> double {
                if (w.bits.empty() || w.bit_period_s <= 0.0) return w.v_lo;
                if (time_s <= w.delay_s) return w.v_lo;
                const double t = time_s - w.delay_s;
                const std::size_t n_bits = w.bits.size();
                const auto raw_idx = static_cast<std::uint64_t>(std::floor(t / w.bit_period_s));
                const double local_t = t - static_cast<double>(raw_idx) * w.bit_period_s;
                if (w.repeat_count >= 0) {
                    const std::uint64_t total_bits =
                        static_cast<std::uint64_t>(n_bits) * static_cast<std::uint64_t>(1 + w.repeat_count);
                    if (raw_idx >= total_bits) {
                        return (w.bits.back() == '1') ? w.v_hi : w.v_lo;
                    }
                }
                const char cur_bit = w.bits[static_cast<std::size_t>(raw_idx % n_bits)];
                const char prev_bit = (raw_idx == 0u)
                                          ? '0'
                                          : w.bits[static_cast<std::size_t>((raw_idx - 1u) % n_bits)];
                const double v_cur = (cur_bit == '1') ? w.v_hi : w.v_lo;
                const double v_prev = (prev_bit == '1') ? w.v_hi : w.v_lo;
                if (cur_bit == prev_bit) return v_cur;
                const double ramp = (cur_bit == '1') ? w.rise_s : w.fall_s;
                if (ramp <= 0.0 || local_t >= ramp) return v_cur;
                return v_prev + (v_cur - v_prev) * (local_t / ramp);
            }},
        wf);
}

void collect_waveform_breakpoints(
    const Waveform& wf,
    double t_start,
    double t_stop,
    std::vector<double>& out_breakpoints) {
    auto push_if_in_range = [&](double t) {
        if (t > t_start && t < t_stop && std::isfinite(t)) {
            out_breakpoints.push_back(t);
        }
    };
    std::visit(
        Overloaded{
            [](const DcWaveform&) {},
            [&](const PulseWaveform& w) {
                const double offsets[4] = {
                    0.0,
                    w.rise_s,
                    w.rise_s + w.width_s,
                    w.rise_s + w.width_s + w.fall_s};
                if (w.period_s <= 0.0) {
                    for (double off : offsets) push_if_in_range(w.delay_s + off);
                    return;
                }
                std::size_t added = 0;
                const std::size_t max_k = w.ncycles.value_or(kMaxBreakpointsPerSource);
                for (std::size_t k = 0; k < max_k && added < kMaxBreakpointsPerSource; ++k) {
                    const double base = w.delay_s + static_cast<double>(k) * w.period_s;
                    if (base >= t_stop) break;
                    for (double off : offsets) {
                        push_if_in_range(base + off);
                        ++added;
                    }
                }
                if (w.ncycles.has_value()) {
                    push_if_in_range(w.delay_s + static_cast<double>(*w.ncycles) * w.period_s);
                }
            },
            [&](const SineWaveform& w) {
                if (w.delay_s > 0.0) push_if_in_range(w.delay_s);
                if (w.ncycles.has_value() && w.freq_hz > 0.0) {
                    push_if_in_range(w.delay_s + static_cast<double>(*w.ncycles) / w.freq_hz);
                }
            },
            [&](const PwlWaveform& w) {
                for (const auto& pt : w.points) push_if_in_range(w.delay_s + pt.time_s);
                if (w.repeat_from_s.has_value() && !w.points.empty()) {
                    const double r = *w.repeat_from_s;
                    const double period = w.points.back().time_s - r;
                    if (period > 0.0) {
                        std::size_t added = 0;
                        for (std::size_t rep = 1; added < kMaxBreakpointsPerSource; ++rep) {
                            const double base = w.delay_s + r + static_cast<double>(rep) * period;
                            if (base >= t_stop) break;
                            for (const auto& pt : w.points) {
                                if (pt.time_s >= r) {
                                    push_if_in_range(base + (pt.time_s - r));
                                    ++added;
                                }
                            }
                        }
                    }
                }
            },
            [&](const ExpWaveform& w) {
                if (w.td1_s > 0.0) push_if_in_range(w.td1_s);
                if (w.td2_s > w.td1_s) push_if_in_range(w.td2_s);
            },
            [](const SffmWaveform&) {},
            [&](const AmWaveform& w) {
                if (w.delay_s > 0.0) push_if_in_range(w.delay_s);
            },
            [&](const TrNoiseWaveform& w) {
                if (w.nt_s <= 0.0) return;
                std::size_t added = 0;
                const std::size_t k_start = (t_start > 0.0)
                                                ? static_cast<std::size_t>(std::floor(t_start / w.nt_s)) + 1u
                                                : 1u;
                for (std::size_t k = k_start; added < kMaxBreakpointsPerSource; ++k) {
                    const double t = static_cast<double>(k) * w.nt_s;
                    if (t >= t_stop) break;
                    push_if_in_range(t);
                    ++added;
                }
            },
            [&](const PatWaveform& w) {
                if (w.bits.empty() || w.bit_period_s <= 0.0) return;
                const std::size_t n_bits = w.bits.size();
                const std::uint64_t total_bits =
                    (w.repeat_count < 0)
                        ? static_cast<std::uint64_t>(kMaxBreakpointsPerSource)
                        : static_cast<std::uint64_t>(n_bits) * static_cast<std::uint64_t>(1 + w.repeat_count);
                std::size_t added = 0;
                char prev = '0';
                for (std::uint64_t idx = 0; idx < total_bits && added < kMaxBreakpointsPerSource; ++idx) {
                    const double t_edge = w.delay_s + static_cast<double>(idx) * w.bit_period_s;
                    if (t_edge >= t_stop) break;
                    const char cur = w.bits[static_cast<std::size_t>(idx % n_bits)];
                    if (cur != prev) {
                        const double ramp = (cur == '1') ? w.rise_s : w.fall_s;
                        push_if_in_range(t_edge);
                        ++added;
                        if (ramp > 0.0) {
                            push_if_in_range(t_edge + ramp);
                            ++added;
                        }
                    }
                    prev = cur;
                }
            }},
        wf);
}

NodeId Circuit::get_or_add_node(const std::string& node_name) {
    if (node_index_.size() != nodes.size()) {
        node_index_.clear();
        node_index_.reserve(nodes.size() * 2u + 16u);
        for (std::uint32_t i = 0; i < nodes.size(); ++i) {
            node_index_.emplace(nodes[i], NodeId{i});
        }
    }
    const auto it = node_index_.find(node_name);
    if (it != node_index_.end()) return it->second;
    const auto id = static_cast<std::uint32_t>(nodes.size());
    nodes.push_back(node_name);
    node_index_.emplace(nodes.back(), NodeId{id});
    return NodeId{id};
}

const std::string& element_id(const ElementSpec& e) noexcept {
    return std::visit([](const auto& spec) -> const std::string& { return spec.id; }, e);
}

double source_value_at(const VoltageSourceSpec& s, double time_s, bool is_transient) noexcept {
    if (!is_transient) return s.dc_volts;
    double val = s.transient_waveform.has_value()
                     ? evaluate_waveform(*s.transient_waveform, time_s)
                     : s.dc_volts;
    for (const auto& tone : s.extra_tones) {
        const double ph = tone.phase_deg * std::numbers::pi / 180.0;
        val += tone.amp * std::sin(2.0 * std::numbers::pi * tone.freq_hz * time_s + ph);
    }
    return val;
}

double source_value_at(const CurrentSourceSpec& s, double time_s, bool is_transient) noexcept {
    if (!is_transient) return s.m_mult * s.dc_amps;
    double base = s.transient_waveform.has_value()
                      ? evaluate_waveform(*s.transient_waveform, time_s)
                      : s.dc_amps;
    for (const auto& tone : s.extra_tones) {
        const double ph = tone.phase_deg * std::numbers::pi / 180.0;
        base += tone.amp * std::sin(2.0 * std::numbers::pi * tone.freq_hz * time_s + ph);
    }
    return s.m_mult * base;
}

Diagnostic Circuit::validate(std::uint64_t max_unknowns) const {
    if (nodes.empty() || nodes.front() != "0") {
        return Diagnostic::error(
            StatusCode::InvalidArgument, "nodes[0] must be ground \"0\"", "Circuit.nodes");
    }
    std::set<std::string> seen_nodes;
    for (const auto& n : nodes) {
        if (n.empty() || !seen_nodes.insert(n).second) {
            return Diagnostic::error(
                StatusCode::InvalidArgument, "node names must be nonempty and unique", n);
        }
    }

    auto lower_ascii = [](std::string_view sv) {
        std::string out(sv);
        for (char& ch : out) {
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        }
        return out;
    };
    std::set<std::string> seen_ids;
    std::set<std::string> branch_source_ids;
    std::set<std::string> inductor_ids;
    std::uint64_t branch_count = 0;
    for (const auto& e : elements) {
        const auto& id = element_id(e);
        if (id.empty() || !seen_ids.insert(id).second) {
            return Diagnostic::error(
                StatusCode::InvalidArgument, "element IDs must be nonempty and unique", id);
        }
        const std::string id_low = lower_ascii(id);
        if (std::holds_alternative<InductorSpec>(e)) {
            inductor_ids.insert(id_low);
        }
        if (std::holds_alternative<VoltageSourceSpec>(e) ||
            std::holds_alternative<InductorSpec>(e) ||
            std::holds_alternative<SaturableCoreSpec>(e) ||
            std::holds_alternative<VcvsSpec>(e) ||
            std::holds_alternative<CcvsSpec>(e)) {
            ++branch_count;
            branch_source_ids.insert(id_low);
        } else if (const auto* b = std::get_if<BehavioralSourceSpec>(&e);
                   b != nullptr && (b->is_voltage || b->is_flux || b->is_inductance)) {
            ++branch_count;
            branch_source_ids.insert(id_low);
        } else if (const auto* ls = std::get_if<LaplaceSourceSpec>(&e); ls != nullptr && ls->is_voltage) {
            ++branch_count;
            branch_source_ids.insert(id_low);
        } else if (std::holds_alternative<TransmissionLineSpec>(e)) {
            branch_count += 2u;
        }
    }

    const std::uint64_t total_unknowns = (nodes.size() - 1u) + branch_count;
    if (total_unknowns == 0) {
        return Diagnostic::error(
            StatusCode::InvalidArgument, "circuit must have at least one unknown", name);
    }
    if (total_unknowns > max_unknowns) {
        return Diagnostic::error(
            StatusCode::ResourceExhausted, "circuit unknowns exceed caller budget", name);
    }

    const auto check_node = [&](NodeId id, const std::string& subj) -> Diagnostic {
        if (id.value >= nodes.size()) {
            return Diagnostic::error(StatusCode::InvalidArgument, "node index out of bounds", subj);
        }
        return Diagnostic::success();
    };

    for (const auto& e : elements) {
        Diagnostic d = std::visit(
            Overloaded{
                [&](const ResistorSpec& r) -> Diagnostic {
                    if (auto x = check_node(r.p, r.id); !x.ok()) return x;
                    if (auto x = check_node(r.n, r.id); !x.ok()) return x;
                    if (r.p == r.n || !std::isfinite(r.ohms) || r.ohms == 0.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid resistor terminals or ohms", r.id);
                    }
                    return Diagnostic::success();
                },
                [&](const CapacitorSpec& c) -> Diagnostic {
                    if (auto x = check_node(c.p, c.id); !x.ok()) return x;
                    if (auto x = check_node(c.n, c.id); !x.ok()) return x;
                    if (c.p == c.n || !std::isfinite(c.farads) || c.farads <= 0.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid capacitor terminals or farads", c.id);
                    }
                    if (c.ic_volts.has_value() && !std::isfinite(*c.ic_volts)) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "nonfinite capacitor IC", c.id);
                    }
                    return Diagnostic::success();
                },
                [&](const InductorSpec& l) -> Diagnostic {
                    if (auto x = check_node(l.p, l.id); !x.ok()) return x;
                    if (auto x = check_node(l.n, l.id); !x.ok()) return x;
                    if (l.p == l.n || !std::isfinite(l.henries) || l.henries <= 0.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid inductor terminals or henries", l.id);
                    }
                    if (l.ic_amps.has_value() && !std::isfinite(*l.ic_amps)) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "nonfinite inductor IC", l.id);
                    }
                    return Diagnostic::success();
                },
                [&](const VoltageSourceSpec& v) -> Diagnostic {
                    if (auto x = check_node(v.p, v.id); !x.ok()) return x;
                    if (auto x = check_node(v.n, v.id); !x.ok()) return x;
                    if (v.p == v.n || !std::isfinite(v.dc_volts) || !is_finite_complex(v.ac_phasor) ||
                        !std::isfinite(v.m_mult) || v.m_mult <= 0.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid voltage source", v.id);
                    }
                    if (v.transient_waveform.has_value()) {
                        return validate_waveform(*v.transient_waveform, v.id);
                    }
                    return Diagnostic::success();
                },
                [&](const CurrentSourceSpec& i) -> Diagnostic {
                    if (auto x = check_node(i.p, i.id); !x.ok()) return x;
                    if (auto x = check_node(i.n, i.id); !x.ok()) return x;
                    if (i.p == i.n || !std::isfinite(i.dc_amps) || !is_finite_complex(i.ac_phasor) ||
                        !std::isfinite(i.m_mult) || i.m_mult <= 0.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid current source", i.id);
                    }
                    if (i.transient_waveform.has_value()) {
                        return validate_waveform(*i.transient_waveform, i.id);
                    }
                    return Diagnostic::success();
                },
                [&](const VccsSpec& g) -> Diagnostic {
                    if (auto x = check_node(g.p, g.id); !x.ok()) return x;
                    if (auto x = check_node(g.n, g.id); !x.ok()) return x;
                    if (auto x = check_node(g.cp, g.id); !x.ok()) return x;
                    if (auto x = check_node(g.cn, g.id); !x.ok()) return x;
                    if (g.p == g.n || g.cp == g.cn || !std::isfinite(g.siemens)) {
                        return Diagnostic::error(StatusCode::InvalidArgument, "invalid VCCS", g.id);
                    }
                    return Diagnostic::success();
                },
                [&](const VcvsSpec& v) -> Diagnostic {
                    if (auto x = check_node(v.p, v.id); !x.ok()) return x;
                    if (auto x = check_node(v.n, v.id); !x.ok()) return x;
                    if (auto x = check_node(v.cp, v.id); !x.ok()) return x;
                    if (auto x = check_node(v.cn, v.id); !x.ok()) return x;
                    if (v.p == v.n || v.cp == v.cn || !std::isfinite(v.gain)) {
                        return Diagnostic::error(StatusCode::InvalidArgument, "invalid VCVS", v.id);
                    }
                    return Diagnostic::success();
                },
                [&](const CccsSpec& f) -> Diagnostic {
                    if (auto x = check_node(f.p, f.id); !x.ok()) return x;
                    if (auto x = check_node(f.n, f.id); !x.ok()) return x;
                    if (f.p == f.n || !std::isfinite(f.gain) ||
                        !branch_source_ids.contains(lower_ascii(f.control_source_id))) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid CCCS or unknown control branch", f.id);
                    }
                    return Diagnostic::success();
                },
                [&](const CcvsSpec& h) -> Diagnostic {
                    if (auto x = check_node(h.p, h.id); !x.ok()) return x;
                    if (auto x = check_node(h.n, h.id); !x.ok()) return x;
                    if (h.p == h.n || !std::isfinite(h.ohms) ||
                        !branch_source_ids.contains(lower_ascii(h.control_source_id))) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid CCVS or unknown control branch", h.id);
                    }
                    return Diagnostic::success();
                },
                [&](const MutualInductanceSpec& k) -> Diagnostic {
                    const std::string l1 = lower_ascii(k.inductor1_id);
                    const std::string l2 = lower_ascii(k.inductor2_id);
                    if (l1 == l2 ||
                        !inductor_ids.contains(l1) ||
                        !inductor_ids.contains(l2) ||
                        !std::isfinite(k.coupling_k) || std::abs(k.coupling_k) >= 1.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid mutual inductance K (|k| must be < 1)", k.id);
                    }
                    return Diagnostic::success();
                },
                [&](const DiodeSpec& d_spec) -> Diagnostic {
                    if (auto x = check_node(d_spec.p, d_spec.id); !x.ok()) return x;
                    if (auto x = check_node(d_spec.n, d_spec.id); !x.ok()) return x;
                    if (d_spec.p == d_spec.n || !std::isfinite(d_spec.is_amps) || d_spec.is_amps <= 0.0 ||
                        !std::isfinite(d_spec.n_emission) || d_spec.n_emission <= 0.0 ||
                        !std::isfinite(d_spec.vt_volts) || d_spec.vt_volts <= 0.0 ||
                        !std::isfinite(d_spec.cjo_farads) || d_spec.cjo_farads < 0.0 ||
                        !std::isfinite(d_spec.vj_volts) || d_spec.vj_volts <= 0.0 ||
                        !std::isfinite(d_spec.m_grading) || d_spec.m_grading < 0.0 || d_spec.m_grading >= 1.0 ||
                        !std::isfinite(d_spec.tt_s) || d_spec.tt_s < 0.0 ||
                        !std::isfinite(d_spec.gmin_siemens) || d_spec.gmin_siemens < 0.0 ||
                        !std::isfinite(d_spec.area) || d_spec.area <= 0.0 ||
                        !std::isfinite(d_spec.m_mult) || d_spec.m_mult <= 0.0 ||
                        !std::isfinite(d_spec.rs_ohms) || d_spec.rs_ohms < 0.0 ||
                        !std::isfinite(d_spec.bv_volts) || d_spec.bv_volts < 0.0 ||
                        !std::isfinite(d_spec.ibv_amps) || d_spec.ibv_amps <= 0.0 ||
                        !std::isfinite(d_spec.nbv) || d_spec.nbv <= 0.0 ||
                        !std::isfinite(d_spec.fc) || d_spec.fc <= 0.0 || d_spec.fc >= 1.0 ||
                        !std::isfinite(d_spec.isr_amps) || d_spec.isr_amps < 0.0 ||
                        !std::isfinite(d_spec.nr) || d_spec.nr <= 0.0 ||
                        !std::isfinite(d_spec.ikf_amps) || d_spec.ikf_amps < 0.0 ||
                        !std::isfinite(d_spec.eg_ev) || d_spec.eg_ev <= 0.0 ||
                        !std::isfinite(d_spec.xti) || !std::isfinite(d_spec.tnom_c) || d_spec.tnom_c <= -273.0 ||
                        !std::isfinite(d_spec.trs1) || !std::isfinite(d_spec.trs2) ||
                        !std::isfinite(d_spec.tbv1) || !std::isfinite(d_spec.tbv2) ||
                        !std::isfinite(d_spec.kf) || d_spec.kf < 0.0 || !std::isfinite(d_spec.af) ||
                        !std::isfinite(d_spec.ip_amps) || d_spec.ip_amps < 0.0 ||
                        !std::isfinite(d_spec.vp_volts) || d_spec.vp_volts <= 0.0 ||
                        !std::isfinite(d_spec.iv_amps) || d_spec.iv_amps < 0.0 ||
                        !std::isfinite(d_spec.vv_volts) || d_spec.vv_volts <= 0.0 ||
                        !std::isfinite(d_spec.vex_volts) || d_spec.vex_volts <= 0.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid diode parameters or terminals", d_spec.id);
                    }
                    return Diagnostic::success();
                },
                [&](const BehavioralSourceSpec& b) -> Diagnostic {
                    if (auto x = check_node(b.p, b.id); !x.ok()) return x;
                    if (auto x = check_node(b.n, b.id); !x.ok()) return x;
                    if (b.p == b.n || b.expression.empty()) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid behavioral source", b.id);
                    }
                    return Diagnostic::success();
                },
                [&](const LaplaceSourceSpec& ls) -> Diagnostic {
                    if (auto x = check_node(ls.p, ls.id); !x.ok()) return x;
                    if (auto x = check_node(ls.n, ls.id); !x.ok()) return x;
                    if (auto x = check_node(ls.cp, ls.id); !x.ok()) return x;
                    if (auto x = check_node(ls.cn, ls.id); !x.ok()) return x;
                    if (ls.p == ls.n) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid LAPLACE/FREQ output terminals", ls.id);
                    }
                    if (ls.ctrl_expression.empty() && ls.cp == ls.cn) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "LAPLACE/FREQ source requires controlling nodes or expression", ls.id);
                    }
                    if (ls.is_freq_table) {
                        if (ls.freq_points.empty()) {
                            return Diagnostic::error(
                                StatusCode::InvalidArgument, "FREQ table must have at least one point", ls.id);
                        }
                        for (std::size_t i = 0; i < ls.freq_points.size(); ++i) {
                            const auto& pt = ls.freq_points[i];
                            if (!std::isfinite(pt.freq_hz) || pt.freq_hz < 0.0 ||
                                !std::isfinite(pt.val1) || !std::isfinite(pt.val2)) {
                                return Diagnostic::error(
                                    StatusCode::InvalidArgument, "nonfinite or negative frequency in FREQ table", ls.id);
                            }
                            if (i > 0 && pt.freq_hz < ls.freq_points[i - 1].freq_hz) {
                                return Diagnostic::error(
                                    StatusCode::InvalidArgument, "FREQ table frequencies must be non-decreasing", ls.id);
                            }
                        }
                    } else if (ls.laplace_expression.empty()) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "LAPLACE source requires transfer expression", ls.id);
                    }
                    return Diagnostic::success();
                },
                [&](const SwitchSpec& s) -> Diagnostic {
                    if (auto x = check_node(s.p, s.id); !x.ok()) return x;
                    if (auto x = check_node(s.n, s.id); !x.ok()) return x;
                    if (auto x = check_node(s.cp, s.id); !x.ok()) return x;
                    if (auto x = check_node(s.cn, s.id); !x.ok()) return x;
                    if (s.p == s.n || !std::isfinite(s.vt_volts) ||
                        !std::isfinite(s.vh_volts) || s.vh_volts <= 0.0 ||
                        !std::isfinite(s.ron_ohms) || s.ron_ohms <= 0.0 ||
                        !std::isfinite(s.roff_ohms) || s.roff_ohms <= 0.0 ||
                        !std::isfinite(s.ilimit_amps) || s.ilimit_amps < 0.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid switch parameters or terminals", s.id);
                    }
                    return Diagnostic::success();
                },
                [&](const CurrentSwitchSpec& w) -> Diagnostic {
                    if (auto x = check_node(w.p, w.id); !x.ok()) return x;
                    if (auto x = check_node(w.n, w.id); !x.ok()) return x;
                    if (w.p == w.n || !branch_source_ids.contains(lower_ascii(w.control_source_id)) ||
                        !std::isfinite(w.it_amps) ||
                        !std::isfinite(w.ih_amps) || w.ih_amps <= 0.0 ||
                        !std::isfinite(w.ron_ohms) || w.ron_ohms <= 0.0 ||
                        !std::isfinite(w.roff_ohms) || w.roff_ohms <= 0.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid current-controlled switch W or unknown control source", w.id);
                    }
                    return Diagnostic::success();
                },
                [&](const TransmissionLineSpec& t) -> Diagnostic {
                    if (auto x = check_node(t.p1, t.id); !x.ok()) return x;
                    if (auto x = check_node(t.n1, t.id); !x.ok()) return x;
                    if (auto x = check_node(t.p2, t.id); !x.ok()) return x;
                    if (auto x = check_node(t.n2, t.id); !x.ok()) return x;
                    if (t.p1 == t.n1 || t.p2 == t.n2 ||
                        !std::isfinite(t.z0_ohms) || t.z0_ohms <= 0.0 ||
                        !std::isfinite(t.td_s) || t.td_s <= 0.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid transmission line parameters or terminals", t.id);
                    }
                    return Diagnostic::success();
                },
                [&](const MosfetSpec& m) -> Diagnostic {
                    if (auto x = check_node(m.d, m.id); !x.ok()) return x;
                    if (auto x = check_node(m.g, m.id); !x.ok()) return x;
                    if (auto x = check_node(m.s, m.id); !x.ok()) return x;
                    if (auto x = check_node(m.b, m.id); !x.ok()) return x;
                    if (m.level != 1 && m.level != 2 && m.level != 3 && m.level != 6 &&
                        m.level != 49 && m.level != 54) {
                        return Diagnostic::error(
                            StatusCode::Unsupported,
                            "unsupported native MOSFET LEVEL=" + std::to_string(m.level) +
                                " (supported built-in levels: 1, 2, 3, 6, 49/BSIM3v3, 54/BSIM4; or load via .OSDI)",
                            m.id);
                    }
                    if (!std::isfinite(m.w_m) || m.w_m <= 0.0 || !std::isfinite(m.l_m) || m.l_m <= 0.0 ||
                        !std::isfinite(m.m_mult) || m.m_mult <= 0.0 || !std::isfinite(m.tox_m) || m.tox_m <= 0.0 ||
                        !std::isfinite(m.kp_a_per_v2) || m.kp_a_per_v2 <= 0.0 ||
                        !std::isfinite(m.u0_m2_per_vs) || m.u0_m2_per_vs <= 0.0 ||
                        !std::isfinite(m.vsat_m_per_s) || m.vsat_m_per_s <= 0.0 ||
                        !std::isfinite(m.phi_volts) || m.phi_volts <= 0.0 ||
                        !std::isfinite(m.theta_per_v) || m.theta_per_v < 0.0 ||
                        !std::isfinite(m.vmax_m_per_s) || m.vmax_m_per_s < 0.0 ||
                        !std::isfinite(m.kappa) || m.kappa < 0.0 ||
                        !std::isfinite(m.eta_l3) || m.eta_l3 < 0.0 ||
                        !std::isfinite(m.ld_m) ||
                        !std::isfinite(m.wd_m) ||
                        !std::isfinite(m.rd_ohms) || m.rd_ohms < 0.0 ||
                        !std::isfinite(m.rs_ohms) || m.rs_ohms < 0.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid MOSFET physical parameters", m.id);
                    }
                    return Diagnostic::success();
                },
                [&](const VdmosSpec& m) -> Diagnostic {
                    if (auto x = check_node(m.d, m.id); !x.ok()) return x;
                    if (auto x = check_node(m.g, m.id); !x.ok()) return x;
                    if (auto x = check_node(m.s, m.id); !x.ok()) return x;
                    if (!std::isfinite(m.m_mult) || m.m_mult <= 0.0 ||
                        !std::isfinite(m.vto_volts) ||
                        !std::isfinite(m.kp_a_per_v2) || m.kp_a_per_v2 <= 0.0 ||
                        !std::isfinite(m.lambda_per_v) || m.lambda_per_v < 0.0 ||
                        !std::isfinite(m.theta_per_v) || m.theta_per_v < 0.0 ||
                        !std::isfinite(m.ksubthres_volts) || m.ksubthres_volts <= 0.0 ||
                        !std::isfinite(m.rd_ohms) || m.rd_ohms < 0.0 ||
                        !std::isfinite(m.rs_ohms) || m.rs_ohms < 0.0 ||
                        !std::isfinite(m.rg_ohms) || m.rg_ohms < 0.0 ||
                        !std::isfinite(m.rb_ohms) || m.rb_ohms < 0.0 ||
                        !std::isfinite(m.rq_ohms) || m.rq_ohms < 0.0 ||
                        !std::isfinite(m.vq_volts) || m.vq_volts < 0.0 ||
                        !std::isfinite(m.tox_m) || m.tox_m < 0.0 ||
                        !std::isfinite(m.cgs_farads) || m.cgs_farads < 0.0 ||
                        !std::isfinite(m.cgdmax_farads) || m.cgdmax_farads < 0.0 ||
                        !std::isfinite(m.cgdmin_farads) || m.cgdmin_farads < 0.0 ||
                        !std::isfinite(m.a_cgd) || m.a_cgd <= 0.0 ||
                        !std::isfinite(m.cjo_farads) || m.cjo_farads < 0.0 ||
                        !std::isfinite(m.vj_volts) || m.vj_volts <= 0.0 ||
                        !std::isfinite(m.m_grading) || m.m_grading <= 0.0 || m.m_grading >= 1.0 ||
                        !std::isfinite(m.fc) || m.fc <= 0.0 || m.fc >= 1.0 ||
                        !std::isfinite(m.is_amps) || m.is_amps < 0.0 ||
                        !std::isfinite(m.n_emission) || m.n_emission <= 0.0 ||
                        !std::isfinite(m.tt_s) || m.tt_s < 0.0 ||
                        !std::isfinite(m.bv_volts) || m.bv_volts < 0.0 ||
                        !std::isfinite(m.ibv_amps) || m.ibv_amps <= 0.0 ||
                        !std::isfinite(m.tnom_c) || m.tnom_c <= -273.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid VDMOS physical parameters", m.id);
                    }
                    return Diagnostic::success();
                },
                [&](const BjtSpec& q) -> Diagnostic {
                    if (auto x = check_node(q.c, q.id); !x.ok()) return x;
                    if (auto x = check_node(q.b, q.id); !x.ok()) return x;
                    if (auto x = check_node(q.e, q.id); !x.ok()) return x;
                    if (auto x = check_node(q.s, q.id); !x.ok()) return x;
                    if (!std::isfinite(q.area) || q.area <= 0.0 || !std::isfinite(q.m_mult) || q.m_mult <= 0.0 ||
                        !std::isfinite(q.is_amps) || q.is_amps <= 0.0 ||
                        !std::isfinite(q.bf) || q.bf <= 0.0 || !std::isfinite(q.br) || q.br <= 0.0 ||
                        !std::isfinite(q.nf) || q.nf <= 0.0 || !std::isfinite(q.nr) || q.nr <= 0.0 ||
                        !std::isfinite(q.rb_ohms) || q.rb_ohms < 0.0 ||
                        !std::isfinite(q.rbm_ohms) || q.rbm_ohms < 0.0 ||
                        !std::isfinite(q.irb_amps) || q.irb_amps < 0.0 ||
                        !std::isfinite(q.rc_ohms) || q.rc_ohms < 0.0 ||
                        !std::isfinite(q.re_ohms) || q.re_ohms < 0.0 ||
                        !std::isfinite(q.fc) || q.fc <= 0.0 || q.fc >= 1.0 ||
                        !std::isfinite(q.xcjc) || q.xcjc < 0.0 || q.xcjc > 1.0 ||
                        !std::isfinite(q.cjs_farads) || q.cjs_farads < 0.0 ||
                        !std::isfinite(q.vjs_volts) || q.vjs_volts <= 0.0 ||
                        !std::isfinite(q.mjs) || q.mjs < 0.0 || q.mjs >= 1.0 ||
                        !std::isfinite(q.xtf) || q.xtf < 0.0 ||
                        !std::isfinite(q.vtf_volts) || q.vtf_volts < 0.0 ||
                        !std::isfinite(q.itf_amps) || q.itf_amps < 0.0 ||
                        !std::isfinite(q.eg_ev) || q.eg_ev <= 0.0 ||
                        !std::isfinite(q.xti) || !std::isfinite(q.xtb) ||
                        !std::isfinite(q.tnom_c) || q.tnom_c <= -273.0 ||
                        !std::isfinite(q.kf) || q.kf < 0.0 || !std::isfinite(q.af)) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid BJT parameters", q.id);
                    }
                    return Diagnostic::success();
                },
                [&](const JfetSpec& j) -> Diagnostic {
                    if (auto x = check_node(j.d, j.id); !x.ok()) return x;
                    if (auto x = check_node(j.g, j.id); !x.ok()) return x;
                    if (auto x = check_node(j.s, j.id); !x.ok()) return x;
                    if (!std::isfinite(j.area) || j.area <= 0.0 || !std::isfinite(j.m_mult) || j.m_mult <= 0.0 ||
                        !std::isfinite(j.beta_a_per_v2) || j.beta_a_per_v2 <= 0.0 ||
                        !std::isfinite(j.rd_ohms) || j.rd_ohms < 0.0 ||
                        !std::isfinite(j.rs_ohms) || j.rs_ohms < 0.0 ||
                        !std::isfinite(j.is_amps) || j.is_amps < 0.0 ||
                        !std::isfinite(j.n_emission) || j.n_emission <= 0.0 ||
                        !std::isfinite(j.pb_volts) || j.pb_volts <= 0.0 ||
                        !std::isfinite(j.fc) || j.fc <= 0.0 || j.fc >= 1.0 ||
                        !std::isfinite(j.vtotc_v_per_k) || !std::isfinite(j.betatce_pct_per_k) ||
                        !std::isfinite(j.tnom_c) || j.tnom_c <= -273.0 ||
                        !std::isfinite(j.kf) || j.kf < 0.0 || !std::isfinite(j.af)) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid JFET parameters", j.id);
                    }
                    return Diagnostic::success();
                },
                [&](const IgbtSpec& g) -> Diagnostic {
                    if (auto x = check_node(g.c, g.id); !x.ok()) return x;
                    if (auto x = check_node(g.g, g.id); !x.ok()) return x;
                    if (auto x = check_node(g.e, g.id); !x.ok()) return x;
                    if (!std::isfinite(g.area) || g.area <= 0.0 || !std::isfinite(g.m_mult) || g.m_mult <= 0.0 ||
                        !std::isfinite(g.vt_volts) ||
                        !std::isfinite(g.kp_a_per_v2) || g.kp_a_per_v2 <= 0.0 ||
                        !std::isfinite(g.theta_per_v) || g.theta_per_v < 0.0 ||
                        !std::isfinite(g.lambda_per_v) || g.lambda_per_v < 0.0 ||
                        !std::isfinite(g.ksub_volts) || g.ksub_volts <= 0.0 ||
                        !std::isfinite(g.vce_knee_volts) || g.vce_knee_volts < 0.0 ||
                        !std::isfinite(g.rc_on_ohms) || g.rc_on_ohms < 0.0 ||
                        !std::isfinite(g.beta_pnp) || g.beta_pnp < 0.0 ||
                        !std::isfinite(g.tau_s) || g.tau_s < 0.0 ||
                        !std::isfinite(g.cgs_farads) || g.cgs_farads < 0.0 ||
                        !std::isfinite(g.cgd_farads) || g.cgd_farads < 0.0 ||
                        !std::isfinite(g.cce_farads) || g.cce_farads < 0.0 ||
                        !std::isfinite(g.bv_volts) || g.bv_volts < 0.0 ||
                        !std::isfinite(g.tnom_c) || g.tnom_c <= -273.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid IGBT parameters", g.id);
                    }
                    return Diagnostic::success();
                },
                [&](const ThyristorSpec& th) -> Diagnostic {
                    if (auto x = check_node(th.a, th.id); !x.ok()) return x;
                    if (auto x = check_node(th.g, th.id); !x.ok()) return x;
                    if (auto x = check_node(th.k, th.id); !x.ok()) return x;
                    if (!std::isfinite(th.area) || th.area <= 0.0 || !std::isfinite(th.m_mult) || th.m_mult <= 0.0 ||
                        !std::isfinite(th.vtm_volts) || th.vtm_volts < 0.0 ||
                        !std::isfinite(th.rtm_ohms) || th.rtm_ohms <= 0.0 ||
                        !std::isfinite(th.igt_amps) || th.igt_amps <= 0.0 ||
                        !std::isfinite(th.vgt_volts) || th.vgt_volts <= 0.0 ||
                        !std::isfinite(th.rgk_ohms) || th.rgk_ohms <= 0.0 ||
                        !std::isfinite(th.ih_amps) || th.ih_amps <= 0.0 ||
                        !std::isfinite(th.vbo_volts) || th.vbo_volts <= 0.0 ||
                        !std::isfinite(th.vbr_volts) || th.vbr_volts <= 0.0 ||
                        !std::isfinite(th.ton_s) || th.ton_s < 0.0 ||
                        !std::isfinite(th.toff_s) || th.toff_s < 0.0 ||
                        !std::isfinite(th.cak_farads) || th.cak_farads < 0.0 ||
                        !std::isfinite(th.tnom_c) || th.tnom_c <= -273.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid SCR/TRIAC parameters", th.id);
                    }
                    return Diagnostic::success();
                },
                [&](const MesfetSpec& z) -> Diagnostic {
                    if (auto x = check_node(z.d, z.id); !x.ok()) return x;
                    if (auto x = check_node(z.g, z.id); !x.ok()) return x;
                    if (auto x = check_node(z.s, z.id); !x.ok()) return x;
                    if (z.level != 1 && z.level != 2) {
                        return Diagnostic::error(
                            StatusCode::Unsupported,
                            "unsupported MESFET LEVEL=" + std::to_string(z.level) + " (supported: 1=Statz, 2=Curtice)",
                            z.id);
                    }
                    if (!std::isfinite(z.area) || z.area <= 0.0 || !std::isfinite(z.m_mult) || z.m_mult <= 0.0 ||
                        !std::isfinite(z.vto_volts) ||
                        !std::isfinite(z.beta_a_per_v2) || z.beta_a_per_v2 <= 0.0 ||
                        !std::isfinite(z.b_doping) || z.b_doping < 0.0 ||
                        !std::isfinite(z.alpha_per_v) || z.alpha_per_v <= 0.0 ||
                        !std::isfinite(z.lambda_per_v) || z.lambda_per_v < 0.0 ||
                        !std::isfinite(z.rd_ohms) || z.rd_ohms < 0.0 ||
                        !std::isfinite(z.rs_ohms) || z.rs_ohms < 0.0 ||
                        !std::isfinite(z.is_amps) || z.is_amps < 0.0 ||
                        !std::isfinite(z.n_emission) || z.n_emission <= 0.0 ||
                        !std::isfinite(z.cgs_farads) || z.cgs_farads < 0.0 ||
                        !std::isfinite(z.cgd_farads) || z.cgd_farads < 0.0 ||
                        !std::isfinite(z.pb_volts) || z.pb_volts <= 0.0 ||
                        !std::isfinite(z.fc) || z.fc <= 0.0 || z.fc >= 1.0 ||
                        !std::isfinite(z.tnom_c) || z.tnom_c <= -273.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid MESFET parameters", z.id);
                    }
                    return Diagnostic::success();
                },
                [&](const SaturableCoreSpec& c) -> Diagnostic {
                    if (auto x = check_node(c.p, c.id); !x.ok()) return x;
                    if (auto x = check_node(c.n, c.id); !x.ok()) return x;
                    if (c.p == c.n ||
                        !std::isfinite(c.turns) || c.turns <= 0.0 ||
                        !std::isfinite(c.area_m2) || c.area_m2 <= 0.0 ||
                        !std::isfinite(c.path_m) || c.path_m <= 0.0 ||
                        !std::isfinite(c.gap_m) || c.gap_m < 0.0 ||
                        !std::isfinite(c.ms_a_per_m) || c.ms_a_per_m <= 0.0 ||
                        !std::isfinite(c.a_a_per_m) || c.a_a_per_m <= 0.0 ||
                        !std::isfinite(c.k_a_per_m) || c.k_a_per_m < 0.0 ||
                        !std::isfinite(c.c_reversibility) || c.c_reversibility < 0.0 || c.c_reversibility > 1.0 ||
                        !std::isfinite(c.alpha_interdomain) || c.alpha_interdomain < 0.0 ||
                        !std::isfinite(c.r_winding_ohms) || c.r_winding_ohms < 0.0 ||
                        !std::isfinite(c.l_leak_henries) || c.l_leak_henries < 0.0 ||
                        (c.ic_amps.has_value() && !std::isfinite(*c.ic_amps))) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid saturable core parameters or terminals", c.id);
                    }
                    /* Ensure anhysteretic susceptibility remains strictly positive: alpha*Ms/(3*a) < 0.99. */
                    if (c.alpha_interdomain * c.ms_a_per_m >= 0.99 * 3.0 * c.a_a_per_m) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "saturable core alpha*Ms/(3*a) must be < 0.99", c.id);
                    }
                    return Diagnostic::success();
                },
                [&](const OsdiInstanceSpec& o) -> Diagnostic {
                    if (o.library_path.empty() || o.model_name.empty() || o.terminals.empty()) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "invalid OSDI instance specification", o.id);
                    }
                    for (NodeId t : o.terminals) {
                        if (auto x = check_node(t, o.id); !x.ok()) return x;
                    }
                    for (const auto& [pname, pval] : o.model_params) {
                        if (pname.empty() || !std::isfinite(pval)) {
                            return Diagnostic::error(
                                StatusCode::InvalidArgument, "invalid OSDI model param", o.id);
                        }
                    }
                    for (const auto& [pname, pval] : o.instance_params) {
                        if (pname.empty() || !std::isfinite(pval)) {
                            return Diagnostic::error(
                                StatusCode::InvalidArgument, "invalid OSDI instance param", o.id);
                        }
                    }
                    return Diagnostic::success();
                },
                [&](const XspiceAnalogSpec& xa) -> Diagnostic {
                    if (xa.ports.empty()) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "XSPICE analog instance requires at least one port", xa.id);
                    }
                    for (NodeId t : xa.ports) {
                        if (auto x = check_node(t, xa.id); !x.ok()) return x;
                    }
                    for (const auto& [pname, pval] : xa.num_params) {
                        if (pname.empty() || !std::isfinite(pval)) {
                            return Diagnostic::error(
                                StatusCode::InvalidArgument, "invalid XSPICE numeric param '" + pname + "'", xa.id);
                        }
                    }
                    for (const auto& [pname, arr] : xa.arr_params) {
                        if (pname.empty()) {
                            return Diagnostic::error(
                                StatusCode::InvalidArgument, "empty XSPICE array param name", xa.id);
                        }
                        for (double v : arr) {
                            if (!std::isfinite(v)) {
                                return Diagnostic::error(
                                    StatusCode::InvalidArgument, "nonfinite XSPICE array param '" + pname + "'", xa.id);
                            }
                        }
                    }
                    for (const auto& pt : xa.xfer_points) {
                        if (!std::isfinite(pt[0]) || !std::isfinite(pt[1]) || !std::isfinite(pt[2])) {
                            return Diagnostic::error(
                                StatusCode::InvalidArgument, "nonfinite XSPICE XFER table entry", xa.id);
                        }
                    }
                    if (xa.kind == XspiceAnalogKind::Gain || xa.kind == XspiceAnalogKind::Summer ||
                        xa.kind == XspiceAnalogKind::Mult || xa.kind == XspiceAnalogKind::Limit ||
                        xa.kind == XspiceAnalogKind::Pwl) {
                        if (xa.ports.size() < 2u) {
                            return Diagnostic::error(
                                StatusCode::InvalidArgument, "XSPICE analog block requires at least 2 ports", xa.id);
                        }
                    } else if (xa.kind == XspiceAnalogKind::Divide) {
                        if (xa.ports.size() < 3u) {
                            return Diagnostic::error(
                                StatusCode::InvalidArgument, "XSPICE divide block requires at least 3 ports", xa.id);
                        }
                    }
                    if (xa.kind == XspiceAnalogKind::Pwl) {
                        const auto xit = xa.arr_params.find("x_array");
                        const auto yit = xa.arr_params.find("y_array");
                        if (xit == xa.arr_params.end() || yit == xa.arr_params.end() ||
                            xit->second.size() < 2u || xit->second.size() != yit->second.size()) {
                            return Diagnostic::error(
                                StatusCode::InvalidArgument, "XSPICE pwl requires matching x_array/y_array (>=2)", xa.id);
                        }
                    }
                    return Diagnostic::success();
                },
                [&](const VamsInstanceSpec& va) -> Diagnostic {
                    if (va.file_path.empty() || va.module_name.empty()) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "VAMS instance requires non-empty file_path and module_name", va.id);
                    }
                    if (va.ports.empty()) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "VAMS instance requires at least one port", va.id);
                    }
                    for (NodeId t : va.ports) {
                        if (auto x = check_node(t, va.id); !x.ok()) return x;
                    }
                    for (const auto& [pname, pval] : va.num_params) {
                        if (pname.empty() || !std::isfinite(pval)) {
                            return Diagnostic::error(
                                StatusCode::InvalidArgument, "invalid VAMS numeric param '" + pname + "'", va.id);
                        }
                    }
                    if (!std::isfinite(va.vdd_volts) || va.vdd_volts <= 0.0) {
                        return Diagnostic::error(
                            StatusCode::InvalidArgument, "VAMS vdd_volts must be finite and positive", va.id);
                    }
                    return Diagnostic::success();
                }},
            e);
        if (!d.ok()) return d;
    }

    return Diagnostic::success();
}

}  // namespace spice::core
