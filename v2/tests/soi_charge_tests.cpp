// Qualification-only centered differences at the actual DC solution.
// No iteration history from a perturbed bias may leak into another probe.
#include "analysis/analyses.hpp"
#include "analysis/soi_voltage_lte.hpp"
#include "analysis/gear3.hpp"
#include "osdi/osdi_loader.hpp"
#include "osdi/osdi_abi.h"
#include "../scripts/SoiStamp.h"
#include <bit>
#include "parser/spice_parser.hpp"
#include <algorithm>
#include <chrono>
#include <limits>
#include <string_view>
#include <cmath>
#include <fstream>
#include <random>
#include <iostream>
#include <iterator>
#include <numeric>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// ARCH-QUAL-081. Supplement elapsed time with scheduled thread cycles.
// Never convert cycles into seconds or treat a failed reading as zero cost.
static std::uint64_t thread_cycles()
{
#ifdef _WIN32
    ULONG64 value{};
    if (QueryThreadCycleTime(GetCurrentThread(), &value)) return value;
#endif
    return 0;
}

// ARCH-QUAL-049. Integrate KCL on the hidden body independently of the
// solver's companion current. P carries current but has no stored charge.
enum class Drive { Gate, Contact, Reversed, Mixed, Loaded };
static int check_dd_contact(spice::parser::ParseOptions opts, const std::string& corpus, Drive drive, bool check_refinement = false,
                            const char* reference_dir = nullptr)
{
    std::ifstream file(corpus + "/bsim3soidd/nmosdd.mod");
    std::string card{std::istreambuf_iterator<char>(file), {}};
    const std::string fields = "RBODY = 0.0      RBSH = 0.0";
    const auto pos = card.find(fields);
    if (pos == std::string::npos) return 52;
    card.replace(pos, fields.size(), "RBODY = 100 RBSH = 1000");
    const bool contact_only = drive == Drive::Contact || drive == Drive::Reversed;
    std::string input = "DD contact\nvd d 0 1.5\n";
    input += drive == Drive::Gate || drive == Drive::Mixed
        ? "vg g 0 pulse(1.2 1.201 20p 100p 100p 50p 400p)\n" : "vg g 0 1.2\n";
    input += "ve e 0 0\nvs s 0 0\n";
    if (drive == Drive::Gate) input += "vp p 0 0.3\n";
    else if (drive == Drive::Reversed) input += "vp 0 p pulse(-0.3 -0.1 20p 100p 100p 50p 400p)\n";
    else input += "vp p 0 pulse(0.3 0.1 20p 100p 100p 50p 400p)\n";
    if (drive == Drive::Loaded) input += "cp p 0 1f\n";
    input += "m1 d g s e p n1 w=10u l=0.25u\n" + card + "\n.option gmin=1e-20\n.tran 2p 300p\n.end\n";
    spice::parser::ParsedDeck deck{};
    spice::devices::CompiledPlan plan{};
    if (!spice::parser::parse_spice_deck(input, deck, opts).ok() ||
        !spice::devices::compile_circuit(deck.circuit, plan).ok()) return 53;
    auto node = [&](const char* id) {
        return static_cast<std::size_t>(std::find_if(plan.signals.begin(), plan.signals.end(),
            [&](const auto& signal) { return signal.id == id; }) - plan.signals.begin());
    };
    const auto b = node("v(m1:Body)"), p = node("v(p)");
    if (b >= plan.node_unknown_count || p >= plan.node_unknown_count || b == p) return 54;
    spice::analysis::TransientOptions tr{};
    tr.step_s = 2e-12;
    tr.stop_s = 300e-12;
    spice::analysis::TransientResult wave{};
    if (!spice::analysis::run_transient(plan, tr, wave).ok() || wave.samples.empty() ||
        wave.samples.back().time_s != tr.stop_s) return 55;
    // ARCH-QUAL-054. Exercise the same hidden-body conservation audit on
    // the refined trajectory, including a reversed source orientation.
    if (check_refinement) {
        tr.soi_contact_lte = true;
        spice::analysis::TransientResult refined{};
        if (spice::analysis::run_transient(plan, tr, refined).ok() != contact_only) return 68;
        if (contact_only) {
            if (refined.samples.size() <= wave.samples.size() || refined.rejected_steps == 0 ||
                refined.samples.back().time_s != tr.stop_s) return 69;
            // ARCH-QUAL-055. Frozen ngspice 47+ TMAX 0.0078125 ps
            // reference samples on the rising and falling contact ramps.
            const auto vp = node("i(vp)");
            if (vp >= plan.unknown_count()) return 71;
            auto matches = [&](double time, double amps) {
                const auto& rows = refined.samples;
                const auto it = std::lower_bound(rows.begin(), rows.end(), time,
                    [](const auto& row, double t) { return row.time_s < t; });
                if (it == rows.begin() || it == rows.end()) return false;
                const auto& prior = *(it - 1);
                const double u = (time - prior.time_s) / (it->time_s - prior.time_s);
                const double actual = std::lerp(prior.values[vp], it->values[vp], u);
                const double expected = drive == Drive::Reversed ? -amps : amps;
                return std::abs(actual - expected) <= 1e-9 + 1e-4 * amps;
            };
            if (!matches(5.95351562500073e-11, 4.92134077140852e-6) ||
                !matches(2.30433593750069e-10, 1.800230885788998e-6)) return 72;
            wave = std::move(refined);
            tr.lte_current_abstol = 0;
            if (spice::analysis::run_transient(plan, tr, refined).ok()) return 70;
        }
    }
    std::vector<double> f(plan.unknown_count()), q(f.size()), g(plan.pattern.nnz()), c(g.size());
    // ARCH-QUAL-081. A resistive contact gives a six-node device. Drive
    // the old provider with the same accepted states, including hidden B.
    spice::devices::CompiledPlan reference{};
    spice::parser::ParsedDeck reference_deck{};
    if (reference_dir) {
        opts.soi_provider_dir = reference_dir;
        if (!spice::parser::parse_spice_deck(input, reference_deck, opts).ok() ||
            !spice::devices::compile_circuit(reference_deck.circuit, reference).ok() ||
            reference.pattern.nnz() != g.size() || reference.unknown_count() != f.size() ||
            !std::equal(reference.signals.begin(), reference.signals.end(),
                        plan.signals.begin(), plan.signals.end(), [](const auto& x, const auto& y) {
                            return x.id == y.id && x.quantity == y.quantity && x.si_unit == y.si_unit;
                        })) return 104;
    }
    auto rf = f, rq = q, rg = g, rc = c;
    double last_t = 0, last_f = 0, last_q = 0, worst = 0, swing = 0;
    unsigned corners = 0;
    for (std::size_t k = 0; k < wave.samples.size(); ++k) {
        const auto& sample = wave.samples[k];
        spice::dae::StampTarget target{f, q, g, c};
        plan.rollback_all_trials();
        if (!plan.evaluate_all({sample.time_s, 300.15, spice::dae::AnalysisMode::Transient,
                                sample.values}, target).ok()) return 56;
        if (reference_dir) {
            reference.rollback_all_trials();
            spice::dae::StampTarget other{rf, rq, rg, rc};
            if (!reference.evaluate_all({sample.time_s, 300.15, spice::dae::AnalysisMode::Transient,
                                         sample.values}, other).ok() ||
                rf != f || rq != q || rg != g || rc != c) {
                std::cerr << "DD contact stamp disagreement at " << sample.time_s << " s\n";
                return 105;
            }
        }
        // All five pins have independent voltage sources, so no charge
        // disappears into the eliminated ground equation.
        // A grounded load stores its own charge on P, separate from Qb.
        const double load = drive == Drive::Loaded ? 1e-15 * sample.values[p] : 0;
        const double total = std::accumulate(q.begin(), q.end(), 0.0) - load;
        if (!(std::abs(total) < 1e-27 && q[p] == load && std::abs(q[b]) > 1e-18 &&
              ((drive != Drive::Gate && k != 0) || std::abs(sample.values[b] - sample.values[p]) > 1e-3))) return 57;
        if (k) {
            const double dt = sample.time_s - last_t;
            bool restart = k <= 2;
            for (double edge : {20e-12, 120e-12, 170e-12, 270e-12}) {
                if (std::abs(last_t - edge) < 1e-22) {
                    const double seed = tr.step_s / (contact_only ? 10 : 100);
                    if (!(std::abs(dt - seed) <= 1e-22)) return 58;
                    ++corners;
                    restart = true;
                }
            }
            const double balance = q[b] - last_q + dt * (restart ? f[b] : (last_f + f[b]) * 0.5);
            if (!std::isfinite(balance)) return 59;
            worst = std::max(worst, std::abs(balance));
            swing = std::max(swing, std::abs(q[b] - last_q));
        }
        last_t = sample.time_s;
        last_q = q[b];
        last_f = f[b];
    }
    std::cout << "DD body intervals " << wave.samples.size() - 1 << " peak dQ " << swing
              << " balance C " << worst << "\n";
    return corners == 4 && swing > 1e-21 && worst < 1e-22 ? 0 : 60;
}


// ARCH-QUAL-073. Exercise every matrix dimension, odd tails and unaligned
// starts. A rounded reciprocal or a missed scalar tail must change a bit.
static bool check_charge_batches()
{
    std::mt19937 rng(0xB3A073u);
    for (std::size_t n = 0; n <= 48; ++n) {
        const auto count = n * n;
        std::vector<double> total(count + 2, -987.5), g(count + 2, 123.0);
        for (std::size_t j = 1; j <= count; ++j) {
            total[j] = std::ldexp(static_cast<double>(rng()) - 2147483648.0, -42);
            g[j] = j % 7 ? std::ldexp(static_cast<double>(rng()), -43) : total[j];
        }
        if (count) {
            total[1] = -0.0;
            g[1] = 0.0;
        }
        const auto before = total;
        soi_extract_capacitance(total.data() + 1, g.data() + 1, count, 1e12);
        if (total.front() != before.front() || total.back() != before.back()) return false;
        for (std::size_t j = 1; j <= count; ++j) {
            const double expected = (before[j] - g[j]) / 1e12;
            if (std::bit_cast<std::uint64_t>(total[j]) != std::bit_cast<std::uint64_t>(expected))
                return false;
        }
    }
    return true;
}

// ARCH-QUAL-075. Every exported Jacobian destination must be aligned,
// distinct and within the declared allocation, even on diagnostic cards.
static int check_layout(const std::string& dir)
{
    for (const std::string family : {"dd", "fd", "pd"}) {
        const auto name = "b3soi" + family;
        std::shared_ptr<spice::osdi::OsdiLibrary> library;
        if (!spice::osdi::OsdiLibrary::load(dir + "/" + name + ".osdi", library).ok()) return 88;
        std::size_t compact = 0;
        for (const std::string suffix : {"", "_tied", "_resistive", "_diagnostic", "_tied_diagnostic"}) {
            if (suffix == "_resistive" && family != "dd") continue;
            const auto* d = static_cast<const SpiceOsdiDescriptor*>(library->find_descriptor(name + suffix));
            if (!d || d->num_jacobian_entries != d->num_nodes * d->num_nodes) return 89;
            const bool debug = suffix.ends_with("_diagnostic");
            if (debug != (d->num_nodes > 6)) return 90;
            if (suffix.empty()) compact = d->instance_size;
            if (debug ? d->instance_size <= compact : d->instance_size != compact) return 91;
            std::vector<bool> used(d->instance_size / sizeof(double*));
            const auto reserve = [&](std::size_t offset) {
                const auto slot = offset / sizeof(double*);
                if (offset % alignof(double*) || slot >= used.size() || used[slot]) return false;
                used[slot] = true;
                return true;
            };
            for (std::size_t j = 0; j < d->num_jacobian_entries; ++j)
                if (!reserve(d->jacobian_ptr_resist_offset + j * sizeof(double*)) ||
                    !reserve(d->jacobian_entries[j].react_ptr_off)) return 92;
            std::cout << name << suffix << " bytes " << d->instance_size << "\n";
        }
    }
    return 0;
}

// Integrate v' = t^2 by endpoint quadrature and compare the estimated
// voltage defect with the exact integral on the final interval.
// ARCH-QUAL-091. Check the DAE charge derivative, not just its
// coefficients. One ps times one mA is one fC. Quartic forcing gives
// an independent, signed predictor-corrector error with exact history.
static bool check_gear3() {
    using spice::analysis::detail::Gear3;
    using spice::analysis::detail::gear3_ready;
    if (!gear3_ready(3, false, false, 0.5, 1) ||
        gear3_ready(2, false, false, 0.5, 1) || gear3_ready(3, true, false, 0.5, 1) ||
        gear3_ready(3, false, true, 0.5, 1) || gear3_ready(3, false, false, 0, 1) ||
        gear3_ready(3, false, false, std::nextafter(0.5, 1.0), 1)) return false;
    const auto unit = Gear3::weights(1, 1, 1, 1);
    if (!unit.valid() || std::abs(unit.alpha - 11.0/6) > 1e-14 ||
        unit.current(7, 7, 7, 7) != 0 ||
        Gear3::weights(0, 1, 1, 1).valid() || Gear3::weights(1, -2, 1, 1).valid() ||
        Gear3::weights(1, 1, 0, 1).valid() ||
        Gear3::weights(1, 1, 1, std::numeric_limits<double>::infinity()).valid())
        return false;
    std::mt19937 rng(0xBDF391u);
    std::uniform_real_distribution<double> interval(0.5, 1.5);
    for (int i = 0; i < 1024; ++i) {
        const double h = interval(rng), k = interval(rng), l = interval(rng), m = interval(rng);
        const double a = h+k, b = a+l, c = b+m;
        const auto w = Gear3::weights(h*1e-12, k*1e-12, l*1e-12, m*1e-12);
        const auto q = [](double t) { return 1e-15 * (2 + t*(3 + t*(1 - t))); };
        if (!w.valid() || std::abs(w.current(q(0), q(-h), q(-a), q(-b)) - 0.003) > 1e-15 ||
            std::abs(w.predict(q(-h), q(-a), q(-b), q(-c)) - q(0)) > 1e-26)
            return false;
        const auto fourth = [](double x) { return x*x*x*x; };
        const double pred = w.predict(fourth(h), fourth(a), fourth(b), fourth(c));
        const double corrected = fourth(h) - w.previous(fourth(h), fourth(a), fourth(b))/w.alpha;
        if (!(corrected > 0 && std::abs((corrected-pred)*w.error_scale - corrected) < 1e-11))
            return false;
    }

    // Homogeneous RC decay in normalized time. Seed the first three
    // exact values to isolate BDF3 convergence from startup error.
    const auto decay_error = [](int n) {
        const double h = 1.0/n;
        const auto w = Gear3::weights(h,h,h,h);
        double x3 = 1, x2 = std::exp(-h), x1 = std::exp(-2*h);
        for (int i=3; i<=n; ++i) {
            const double x = (w.alpha*x1 - w.previous(x1,x2,x3))/(w.alpha+1);
            x3 = x2; x2 = x1; x1 = x;
        }
        return std::abs(x1-std::exp(-1.0));
    };
    const double ratio = decay_error(64)/decay_error(128);
    return ratio > 7.5 && ratio < 8.5;
}


static bool check_trap_estimator() {
    using namespace spice::analysis::detail;
    std::mt19937 rng(0xB3A079u);
    std::uniform_real_distribution<double> interval(0.25, 2.0);
    for (int k = 0; k < 1024; ++k) {
        const double b = interval(rng), a = interval(rng), h = interval(rng);
        // Order promotion is strict. Restart dominates any charge margin.
        const double boundary = 1.05 * h;
        if (promote_trap(false, true, boundary, h) ||
            !promote_trap(false, true, std::nextafter(boundary, 4.0), h) ||
            promote_trap(true, false, 2 * h, h) || !promote_trap(false, false, h, h) ||
            !split_event(1.25 * h, h, h / 2) || split_event(1.75 * h, h, h / 2) ||
            split_event(1.25 * h, h, h) || split_event(h, h, h / 2)) return false;
        const double x1 = b * ((a + b) * (a + b) + a * a) / 2;
        const double x2 = x1 + a * a * a / 2;
        const double x3 = x2 + h * h * h / 2;
        const double slope = (x2 - x1) / a;
        const double pred = x2 + h * (slope + (h + a) * (slope - x1 / b) / (a + b));
        const double measured = (x3 - pred) * trap_voltage_scale(h, h + a, b);
        const double exact = x3 - x2 - h * h * h / 3;
        if (!(std::abs(measured - exact) < 1e-12)) return false;
        // ARCH-QUAL-085. Physical time-unit changes must not alter the
        // filter decision. Preserve every cut, restart and tighter ceiling.
        const double selected = filtered_growth(h, a, b, 2 * h);
        if (!(selected >= std::min(h, a) && selected <= a) ||
            filtered_growth(h, a, 0, b) != a || filtered_growth(h, a, b, 0) != a ||
            std::abs(filtered_growth(h * 1e-12, a * 1e-12, b * 1e-12, 2e-12 * h)
                     - selected * 1e-12) > 1e-26) return false;
        // ARCH-QUAL-090. The slope estimate depends on interval ratios,
        // not time units or voltage polarity. It can only suppress growth.
        const double prediction = forecast_magnitude(h, a, b);
        const double limited = forecast_growth(h, a, 0.85, b, prediction);
        if (prediction < 0 || prediction > 2*h || forecast_magnitude(h, -a, b) != 0 ||
            std::abs(forecast_magnitude(-1000*h, -1000*a, b) - 1000*prediction) > 1e-11 ||
            limited < std::min(h, a) || limited > a ||
            (prediction <= b && limited != a) ||
            std::abs(forecast_growth(h*1e-12, a*1e-12, 0.85, b, prediction)
                     - limited*1e-12) > 1e-26) return false;
        const double reversed = reversal_magnitude(-h, a, b);
        // ARCH-QUAL-089. A change of voltage units or polarity must
        // preserve the discount. Tiny opposing history may cancel only
        // half its own extrapolated magnitude, even at unequal steps.
        if (std::abs(reversal_magnitude(1000*h, -1000*a, b) - 1000*reversed) > 1e-11 ||
            reversal_magnitude(-h, -a, b) != h ||
            std::abs(reversal_magnitude(h, -h/2, 0.5) - 0.96875*h) > 1e-14 ||
            reversal_magnitude(h, -2*h, 2) != h/2) return false;
        if (!(reversed >= h / 2 && reversed <= h) ||
            reversal_magnitude(h, a, b) != h || reversal_magnitude(h, 0, b) != h)
            return false;
    }
    return forecast_magnitude(1, 4, 0.5) == 1.5 &&
           forecast_magnitude(1, 3, 1) == 0 &&
           std::abs(forecast_growth(1, 2, 0.75, 0.1, 0.125) - 1.5) < 1e-14 &&
           forecast_growth(1, 2, 0.75, 0.1, 1) == 1 &&
           forecast_growth(1, 0.75, 0.75, 0.1, 1) == 0.75 &&
           !split_event(1.5, 1, 0.1) && !promote_trap(false, true, std::numeric_limits<double>::infinity(), 1) &&
           filtered_growth(1, 2, 0.25, 2) == 1 &&
           filtered_growth(1, 2, 1, 2) == std::sqrt(2.0) &&
           filtered_growth(1, 1.2, 1, 2) == 1.2 &&
           reversal_magnitude(1, -2, 0.5) == 0.875 &&
           reversal_magnitude(-1, 2, 1) == 0.5;
}

int main(int argc, char **argv)
{
    if (!check_gear3()) return 126;
    if (!check_trap_estimator()) return 98;
    if (!check_charge_batches()) return 86;
    if (argc == 3 && std::string_view(argv[2]) == "--layout") return check_layout(argv[1]);
    const bool benchmark = argc == 4 && std::string_view(argv[3]) == "--benchmark";
    const bool parallel = argc == 4 && std::string_view(argv[3]) == "--parallel";
    const bool paired_benchmark = argc == 5 && std::string_view(argv[3]) == "--benchmark-against";
    const bool compare = paired_benchmark || (argc == 5 && std::string_view(argv[3]) == "--against");
    if (argc != 3 && !benchmark && !parallel && !compare)
        return 2;
    spice::parser::ParseOptions opts{};
    opts.soi_provider_dir = argv[1];
    for (auto drive : {Drive::Gate, Drive::Contact, Drive::Reversed, Drive::Mixed, Drive::Loaded})
        if (const int error = check_dd_contact(opts, argv[2], drive, false, compare ? argv[4] : nullptr)) return error;
    for (auto drive : {Drive::Gate, Drive::Contact, Drive::Reversed, Drive::Mixed, Drive::Loaded})
        if (const int error = check_dd_contact(opts, argv[2], drive, true)) return error;
    int failures = 0;
    for (const std::string family : {"dd", "fd", "pd"})
    {
        std::shared_ptr<spice::osdi::OsdiLibrary> module;
        if (!spice::osdi::OsdiLibrary::load(std::string(argv[1]) + "/b3soi" + family + ".osdi", module).ok()) return 106;
        const bool retryable = module->replayable_scratch();
        for (double bias : {0.8, 1.0, 1.2, 1.4})
        {
            opts.base_dir = std::string(argv[2]) + "/bsim3soi" + family;
            spice::parser::ParsedDeck deck{};
            const auto input = "charge\nvd d 0 1.5\nvg g 0 " + std::to_string(bias) +
                               "\nvs s 0 0\nve e 0 0\n"
                               "m1 d g s e n1 w=10u l=0.25u\n.option gmin=1e-20\n.include nmos" +
                               family + ".mod\n.op\n.end\n";
            if (!spice::parser::parse_spice_deck(input, deck, opts).ok())
                return 3;
            spice::devices::CompiledPlan plan{};
            if (!spice::devices::compile_circuit(deck.circuit, plan).ok())
                return 4;
            spice::analysis::OpResult op{};
            if (!spice::analysis::run_op(plan, {}, op).ok())
                return 5;
            std::vector<double> f(op.values.size()), q(f.size()), g(plan.pattern.nnz()), c(g.size());
            auto eval = [&](const std::vector<double> &x) {
                spice::dae::StampTarget target{f, q, g, c};
                plan.rollback_all_trials();
                return plan.evaluate_all({1e-10, 300.15, spice::dae::AnalysisMode::Transient, x}, target).ok();
            };
            if (!eval(op.values))
                return 6;
            // ARCH-QUAL-088. Check the provider's local independent rows
            // before any circuit-wide cancellation or subsequent trial.
            bool found_storage = false;
            for (const auto& device : plan.devices) {
                const auto full = device->trial_charges();
                if (full.empty()) continue;
                const auto reduced = device->trial_charges(true);
                if (full.size() != (family == "fd" ? 4u : 5u) || reduced.size() != 3 ||
                    reduced[0] != full[0] || reduced[1] != full[1]) return 125;
                if (full.size() == 5 && reduced[2] != full[4]) return 126;
                if (std::abs(reduced[0] + reduced[1] + full[2] + full[3] + reduced[2]) > 1e-26) return 127;
                found_storage = true;
            }
            if (!found_storage) return 128;
            // ARCH-QUAL-080. Use separate libraries and plans. Never compare
            // two cached stamps at the OP or feed one kernel the other state.
            if (compare) {
                auto reference_options = opts;
                reference_options.soi_provider_dir = argv[4];
                if (reference_options.soi_provider_dir == opts.soi_provider_dir) return 99;
                spice::parser::ParsedDeck reference_deck{};
                spice::devices::CompiledPlan reference{};
                if (!spice::parser::parse_spice_deck(input, reference_deck, reference_options).ok() ||
                    !spice::devices::compile_circuit(reference_deck.circuit, reference).ok() ||
                    reference.pattern.nnz() != g.size() || plan.signals.size() < 2 ||
                    plan.signals[0].id != "v(d)" || plan.signals[1].id != "v(g)" ||
                    !std::equal(reference.signals.begin(), reference.signals.end(),
                                plan.signals.begin(), plan.signals.end(), [](const auto& a, const auto& b) {
                                    return a.id == b.id && a.quantity == b.quantity && a.si_unit == b.si_unit;
                                })) return 100;
                auto ref_f = f, ref_q = q, ref_g = g, ref_c = c;
                std::mt19937 generator(0xB3A080u);
                for (unsigned k = 0; k < 128; ++k) {
                    auto x = op.values;
                    // Vary drain and gate, including reverse and zero drain.
                    x[0] = k % 8 == 0 ? 0.0 : (static_cast<int>(generator() % 1801) - 200) * 1e-3;
                    x[1] = (generator() % 1801) * 1e-3;
                    reference.rollback_all_trials();
                    spice::dae::StampTarget target{ref_f, ref_q, ref_g, ref_c};
                    if (!eval(x) || !reference.evaluate_all(
                            {1e-10, 300.15, spice::dae::AnalysisMode::Transient, x}, target).ok() ||
                        f != ref_f || q != ref_q || g != ref_g || c != ref_c) {
                        std::cerr << "SOI stamp disagreement " << family << " " << bias << " sample " << k << "\n";
                        return 101;
                    }
                }
                if (paired_benchmark) {
                    // Interleave equal workloads on one thread to reduce clock
                    // and contention bias. Include rollback, exclude allocation.
                    auto x = op.values;
                    auto measure = [&](spice::devices::CompiledPlan& device, double& cycles) {
                        const auto before = thread_cycles();
                        const auto start = std::chrono::steady_clock::now();
                        for (int k = 0; k < 512; ++k) {
                            x[0] = op.values[0] + (k % 201 - 100) * 1e-3;
                            device.rollback_all_trials();
                            spice::dae::StampTarget target{f, q, g, c};
                            if (!device.evaluate_all(
                                    {1e-10, 300.15, spice::dae::AnalysisMode::Transient, x}, target).ok())
                                return -1.0;
                        }
                        const auto elapsed = std::chrono::steady_clock::now() - start;
                        const auto after = thread_cycles();
                        if (before && after > before) cycles = static_cast<double>(after - before);
                        return std::chrono::duration<double, std::nano>(elapsed).count() / 512;
                    };
                    std::vector<double> ratios, cycle_ratios;
                    for (int k = 0; k < 64; ++k) {
                        double a{}, b{};
                        const double first = measure(k % 2 ? reference : plan, a);
                        const double second = measure(k % 2 ? plan : reference, b);
                        if (a > 0 && b > 0) cycle_ratios.push_back(k % 2 ? b / a : a / b);
                        if (!(first > 0 && second > 0)) return 103;
                        ratios.push_back(k % 2 ? second / first : first / second);
                    }
                    if (cycle_ratios.size() == ratios.size()) {
                        std::sort(cycle_ratios.begin(), cycle_ratios.end());
                        std::cout << "cycles candidate/reference " << family << " " << bias
                                  << " median " << (cycle_ratios[31] + cycle_ratios[32]) / 2 << "\n";
                    }
                    std::sort(ratios.begin(), ratios.end());
                    std::cout << "paired candidate/reference " << family << " " << bias
                              << " median " << (ratios[31] + ratios[32]) / 2
                              << " quartiles " << ratios[16] << " " << ratios[48] << "\n";
                }
                if (!eval(op.values)) return 102;
                std::cout << "matched 128 stamps " << family << " " << bias << "\n";
            }
            // ARCH-QUAL-071. Time the same compiled one-transistor plan
            // without a linear solve, output recording or device bypass.
            // Include rollback and the source stamps in both measurements.
            if (benchmark) {
                const auto f0 = f, q0 = q, g0 = g, c0 = c;
                auto trial = op.values;
                constexpr int count = 50000;
                const auto start = std::chrono::steady_clock::now();
                for (int i = 0; i < count; ++i) {
                    trial[0] = op.values[0] + ((i % 201) - 100) * 1e-3;
                    if (!eval(trial)) return 76;
                }
                const auto elapsed = std::chrono::steady_clock::now() - start;
                if (!eval(op.values) || f != f0 || q != q0 || g != g0 || c != c0) return 77;
                std::cout << "stamp " << family << " " << bias << " "
                          << std::chrono::duration<double, std::nano>(elapsed).count() / count
                          << " ns/eval\n";
            }
            // A remote branch may move while all local voltages stay fixed.
            // Check the actual device counter as well as the complete stamps.
            auto local = op.values;
            std::size_t hits = 0, calls = 0;
            std::size_t predictions = 0;
            bool allow_prediction = false;
            auto probe = [&](std::size_t iteration, double t = 1e-10, bool autonomous = false) {
                spice::dae::StampTarget target{f, q, g, c};
                return plan.evaluate_all({t, 300.15, spice::dae::AnalysisMode::Transient, local,
                                          iteration, false, true, &hits, allow_prediction ? &predictions : nullptr, autonomous, &calls}, target).ok();
            };
            if (!probe(0) || hits != 0) return 33;
            const auto expected_f = f, expected_g = g, expected_q = q, expected_c = c;
            if (!probe(1) || hits != 1 || f != expected_f || g != expected_g || q != expected_q || c != expected_c)
                return 34;
            local.back() += 1e-9; // Voltage source current is outside the model input vector.
            if (!probe(2) || hits != 2 || calls != 1) return 35;
            local[0] = std::nextafter(local[0], 10.0);
            if (!probe(3) || hits != 2 || !probe(4, 2e-10) || hits != 2) return 36;
            plan.rollback_all_trials();
            if (!probe(5, 2e-10) || hits != 2 || calls != 4) return 37;
            plan.commit_all_trials();
            if (!probe(6, 2e-10) || hits != 2 || !eval(op.values)) return 38;
            allow_prediction = true;
            local = op.values;
            if (!probe(0)) return 40;
            local[0] = std::nextafter(local[0], 10.0);
            if (!probe(1) || predictions != 1) return 41;
            // A prediction cannot become the next linearization point.
            if (!probe(2) || predictions != 1 || hits != 2) return 42;
            local[0] += 1e-4;
            if (!probe(3) || predictions != 1 || !eval(op.values)) return 43;
            // Time may advance from a committed autonomous response only.
            local = op.values;
            allow_prediction = false;
            if (!probe(0, 3e-10, true)) return 44;
            plan.commit_all_trials();
            if (!probe(0, 4e-10, true) || hits != 3 || f != expected_f || g != expected_g ||
                q != expected_q || c != expected_c) return 45;
            plan.rollback_all_trials();
            // Rejected time must not become the lower bound for a retry.
            const auto before_retry = calls;
            if (!probe(0, 3.5e-10, true) || hits != 3u + retryable || calls != before_retry + !retryable ||
                f != expected_f || g != expected_g || q != expected_q || c != expected_c) return 46;
            plan.commit_all_trials();
            local[0] = std::nextafter(local[0], 10.0);
            if (!probe(0, 6e-10, true) || hits != 3u + retryable || !eval(op.values)) return 47;
            // A rejected trial may overwrite every provider work array. A
            // retry at the accepted bias must still reproduce all
            // four stamps exactly, even after crossing analysis modes.
            std::mt19937 rng(0xDDA067u);
            for (int trial = 0; trial < 16; ++trial) {
                local = op.values;
                local[0] += (static_cast<int>(rng() % 201u) - 100) * 1e-3;
                if (!probe(0, 7e-10, true)) return 48;
                plan.rollback_all_trials();
                local = op.values;
                const auto before_restore = calls;
                if (!probe(0, (6.5 + 0.01 * trial) * 1e-10, true) ||
                    (trial > 0 && calls != before_restore + !retryable) || f != expected_f || q != expected_q ||
                    g != expected_g || c != expected_c) return 49;
                plan.commit_all_trials();
            }
            // Neither an earlier physical time nor a changed voltage bit
            // may hit an accepted snapshot after rollback.
            plan.rollback_all_trials();
            const auto before_boundary = calls;
            if (!probe(0, 6e-10, true) || calls != before_boundary + 1) return 108;
            local[0] = 0.0;
            if (!probe(0, 7e-10, true)) return 109;
            plan.commit_all_trials();
            plan.rollback_all_trials();
            const auto before_sign = calls;
            local[0] = -0.0;
            if (!probe(0, 7.5e-10, true) || calls != before_sign + 1) return 110;
            plan.rollback_all_trials();
            local[0] = 0.0;
            // Reset must drop even the committed snapshot. Restoring
            // at the same bias after reset must call the provider.
            plan.reset_transient_history();
            plan.rollback_all_trials();
            const auto before_reset = calls;
            if (!probe(0, 8e-10, true) || calls != before_reset + 1) return 107;

            // ARCH-QUAL-087. A local tangent must consume its exact anchor.
            // Re-evaluate even the same candidate before accepting history.
            local = op.values;
            if (!probe(0, 9e-10, true)) return 112;
            const auto before_local = calls, before_predictions = predictions;
            allow_prediction = true;
            local[1] = std::nextafter(local[1], 10.0);
            if (!probe(1, 9e-10, true) || predictions != before_predictions + 1 ||
                calls != before_local) return 113;
            allow_prediction = false;
            if (!probe(2, 9e-10, true) || calls != before_local + 1) return 114;
            const auto exact_f = f, exact_g = g, exact_q = q, exact_c = c;
            plan.rollback_all_trials();
            if (!probe(0, 9e-10, true) || calls != before_local + 2 ||
                f != exact_f || g != exact_g || q != exact_q || c != exact_c) return 115;
            allow_prediction = true;
            local[1] += 0.1;
            if (!probe(1, 9e-10, true) || calls != before_local + 3 ||
                predictions != before_predictions + 1) return 116;
            allow_prediction = false;
            plan.reset_transient_history();
            local = op.values;
            if (!eval(op.values)) return 50;
            const auto stamp = c;
            const auto base = q;
            constexpr double h = 1e-5; // volts
            double worst = 0.0;
            int count = 0;
            for (std::size_t j = 0; j < plan.node_unknown_count; ++j)
            {
                auto x = op.values;
                x[j] += h;
                if (!eval(x))
                    return 7;
                const auto plus = q;
                x[j] -= 2 * h;
                if (!eval(x))
                    return 8;
                for (auto k = plan.pattern.col_ptr[j]; k < plan.pattern.col_ptr[j + 1]; ++k)
                {
                    const auto i = plan.pattern.row_idx[k];
                    if (i >= plan.node_unknown_count)
                        continue;
                    const double numerical = (plus[i] - q[i]) / (2 * h);
                    const double delta = std::abs(stamp[k] - numerical);
                    if (!std::isfinite(delta))
                        return 9;
                    worst = std::max(worst, delta);
                    if (delta > 1e-18)
                        std::cout << i << "," << j << " " << stamp[k] << " " << numerical << "\n";
                    ++count;
                }
            }
            if (!eval(op.values) || base != q || stamp != c)
                return 10;
            std::cout << family << " " << bias << " checked " << count << " worst F " << worst << "\n";
            if (worst > 1e-18 || count != (family == "fd" ? 16 : 25))
                ++failures;
        }
        // A coarse drive forces charge-error rejections. Replay on the
        // same plan to catch stale displacement current or trial history.
        spice::parser::ParsedDeck pulse{};
        const auto step = "switch\nvd d 0 1.5\nvg g 0 pulse(0 2 20p 100p 100p 50p 400p)\n"
                          "vs s 0 0\nve e 0 0\nm1 d g s e n1 w=10u l=0.25u\n"
                          ".option gmin=1e-20\n.include nmos" +
                          family + ".mod\n.tran 50p 300p\n.end\n";
        if (!spice::parser::parse_spice_deck(step, pulse, opts).ok())
            return 11;
        spice::devices::CompiledPlan plan{};
        if (!spice::devices::compile_circuit(pulse.circuit, plan).ok())
            return 12;
        spice::analysis::TransientOptions tr{};
        tr.step_s = 50e-12;
        tr.stop_s = 300e-12;
        spice::analysis::TransientResult first{}, second{};
        if (!spice::analysis::run_transient(plan, tr, first).ok() || first.rejected_steps == 0 ||
            first.samples.empty() || first.samples.back().time_s != tr.stop_s)
            return 13;
        if (!spice::analysis::run_transient(plan, tr, second).ok() || first.rejected_steps != second.rejected_steps ||
            first.samples.size() != second.samples.size())
            return 14;
        for (std::size_t k = 0; k < first.samples.size(); ++k)
        {
            if (first.samples[k].time_s != second.samples[k].time_s ||
                first.samples[k].values != second.samples[k].values)
                return 15;
        }
        // Check the public option boundary and deterministic replay after cuts.
        auto local_options = tr;
        local_options.soi_local_bypass = true;
        spice::analysis::TransientResult local_run{}, repeated{};
        if (spice::analysis::run_transient(plan, local_options, local_run).ok()) return 117;
        local_options.autonomous_soi = local_options.bypass_soi_devices = local_options.reuse_soi_stamps = true;
        local_options.soi_certify = local_options.soi_warm_start = true;
        if (!spice::analysis::run_transient(plan, local_options, local_run).ok() ||
            !spice::analysis::run_transient(plan, local_options, repeated).ok() ||
            !local_run.rejected_steps || local_run.samples.empty() ||
            local_run.samples.back().time_s != tr.stop_s ||
            local_run.samples.size() != repeated.samples.size() ||
            local_run.predicted_devices != repeated.predicted_devices) return 118;
        for (std::size_t i = 0; i < local_run.samples.size(); ++i)
            if (local_run.samples[i].time_s != repeated.samples[i].time_s ||
                local_run.samples[i].values != repeated.samples[i].values) return 119;
        local_options.predict_soi_devices = true;
        if (spice::analysis::run_transient(plan, local_options, repeated).ok()) return 120;

        // ARCH-QUAL-072. Three unequal devices share matrix entries.
        // Alternate accepted and rejected bias histories, then compare every
        // recorded knot and retry count against a serial solve.
        // Check both the original seed and the accepted-history seed.
        // ARCH-QUAL-084. Cover exact probe certification independently
        // of warm seeding, including rejected steps and ordered replay.
        for (const bool certify : {false, true})
        for (const bool warm : {false, true}) {
            if (!parallel) break;
            if (plan.enable_parallel_soi()) return 78; // only one device
            std::string shared = step;
            shared.insert(shared.find(".option"),
                          "m2 d g s e n1 w=7u l=0.25u\n"
                          "m3 d extra s e n1 w=3u l=0.25u\nvextra extra 0 0.9\n");
            spice::parser::ParsedDeck group{};
            spice::devices::CompiledPlan mixed{};
            if (!spice::parser::parse_spice_deck(shared, group, opts).ok() ||
                !spice::devices::compile_circuit(group.circuit, mixed).ok()) return 79;
            auto options = tr;
            spice::solver::TransientProfile stats_profile{};
            options.profile = &stats_profile;
            options.soi_warm_start = true;
            spice::analysis::TransientResult invalid{};
            if (spice::analysis::run_transient(mixed, options, invalid).ok()) return 93;
            options.soi_warm_start = false;
            options.soi_certify = true;
            if (spice::analysis::run_transient(mixed, options, invalid).ok()) return 111;
            options.soi_certify = certify;
            options.soi_warm_start = warm;
            options.autonomous_soi = options.reuse_soi_stamps = options.bypass_soi_devices = true;
            spice::analysis::TransientResult serial{}, paired{};
            if (!spice::analysis::run_transient(mixed, options, serial).ok() ||
                serial.rejected_steps == 0 || !mixed.enable_parallel_soi()) return 80;
            for (int repeat = 0; repeat != 2; ++repeat) {
                const auto before = mixed.parallel_passes();
                paired = {};
                if (!spice::analysis::run_transient(mixed, options, paired).ok() ||
                    mixed.parallel_passes() <= before || serial.samples.size() != paired.samples.size() ||
                    serial.rejected_steps != paired.rejected_steps ||
                    serial.certified_iterates != paired.certified_iterates ||
                    (serial.certified_iterates != 0) != certify ||
                    serial.certified_iterates > serial.accepted_steps + serial.rejected_steps ||
                    !serial.osdi_calls || serial.osdi_calls != paired.osdi_calls ||
                    (serial.warm_starts != 0) != warm || serial.warm_starts != paired.warm_starts ||
                    serial.total_newton_iterations != paired.total_newton_iterations ||
                    serial.device_bypasses != paired.device_bypasses) return 81;
                for (std::size_t i = 0; i < serial.samples.size(); ++i) {
                    if (serial.samples[i].time_s != paired.samples[i].time_s ||
                        serial.samples[i].values != paired.samples[i].values) return 82;
                }
            }
            const auto& stats = mixed.parallel_batch->profile();
            if (!stats.initial_passes || !stats.initial_hits ||
                stats.samples != (mixed.parallel_passes() + 255) / 256 ||
                stats.join_ns > stats.split_ns) return 87;
            // Only the helper sees this invalid gate. A rejected evaluation
            // must finish before rollback, and the next trial must be usable.
            auto x = serial.samples.back().values;
            const auto extra = mixed.circuit.node_index_.at("extra").value - 1u;
            std::vector<double> f(x.size()), q(x.size()), g(mixed.pattern.nnz()), c(g.size());
            auto load = [&] {
                spice::dae::StampTarget target{f, q, g, c};
                return mixed.evaluate_all({tr.stop_s, 300.15, spice::dae::AnalysisMode::Transient, x}, target);
            };
            if (!load().ok()) return 83;
            const auto f0 = f, q0 = q, g0 = g, c0 = c;
            x.at(extra) = std::numeric_limits<double>::quiet_NaN();
            const auto error = load();
            if (error.ok() || error.message != "nonfinite input to OSDI eval") return 84;
            mixed.rollback_all_trials();
            x = serial.samples.back().values;
            if (!load().ok() || f != f0 || q != q0 || g != g0 || c != c0) return 85;
            std::cout << family << " ordered passes " << mixed.parallel_passes() << "\n";
        }
        // ARCH-QUAL-070. A charge-controlled solve must still visit the
        // source corners, finish the interval and reject conflicting modes.
        auto charge_only = tr;
        charge_only.soi_charge_lte = true;
        spice::analysis::TransientResult coarse{};
        if (!spice::analysis::run_transient(plan, charge_only, coarse).ok() ||
            coarse.samples.empty() || coarse.samples.back().time_s != tr.stop_s)
            return 71;
        // On these floating DD and PD fixtures the voltage guard limits
        // extra steps. FD can be charge-limited in both modes.
        if (coarse.rejected_steps == 0 ||
            (family != "fd" && coarse.accepted_steps >= first.accepted_steps)) return 74;
        for (const double corner : {20e-12, 120e-12, 170e-12, 270e-12}) {
            if (std::none_of(coarse.samples.begin(), coarse.samples.end(), [corner](const auto& sample) {
                    return std::abs(sample.time_s - corner) < 1e-22;
                })) return 75;
        }
        std::cout << family << " charge LTE " << coarse.accepted_steps << " accepted "
                  << coarse.rejected_steps << " retries vs " << first.accepted_steps << " default\n";
        // ARCH-QUAL-094. The pulse has one model and no external body
        // contact. The FD model reconstructs body charge without a row.
        std::size_t bodies = 0;
        for (const auto& dev : plan.devices) {
            if (const auto row = dev->soi_body_voltage()) {
                if (row->value >= plan.node_unknown_count ||
                    !plan.signals.at(row->value).id.ends_with(":Body)")) return 144;
                ++bodies;
            }
        }
        if (bodies != (family == "fd" ? 0u : 1u)) return 145;
        // ARCH-QUAL-088. Verify rollback, order restarts and exact landing
        // with and without the additional voltage error guard.
        // ARCH-QUAL-089. Replay after rejected trials under the actual
        // local-bypass controller as well as the independent charge path.
        for (bool local : {false, true})
        for (bool gear : {false, true})
        for (int prediction : {0, 1, 2, 3})
        for (bool charge_mode : {false, true}) {
            auto control = local ? local_options : charge_only;
            control.predict_soi_devices = false;
            control.soi_charge_lte = charge_mode;
            control.soi_step_control = true;
            const bool forecast = (prediction & 1) != 0;
            control.soi_forecast = forecast;
            control.soi_body_forecast = (prediction & 2) != 0;
            control.soi_gear3 = gear;
            spice::analysis::TransientResult a{}, b{};
            if ((control.soi_body_forecast && (forecast || charge_mode)) ||
                (gear && charge_mode) || (forecast && (charge_mode || (local && family == "fd")))) {
                if (spice::analysis::run_transient(plan, control, a).ok()) return 125;
                continue;
            }
            if (!spice::analysis::run_transient(plan, control, a).ok() ||
                !spice::analysis::run_transient(plan, control, b).ok() ||
                a.samples.empty() || a.samples.back().time_s != tr.stop_s ||
                a.samples.size() != b.samples.size() || a.rejected_steps != b.rejected_steps) return 121;
            if (a.gear3_steps != b.gear3_steps || (!gear && a.gear3_steps != 0) ||
                a.gear3_steps > a.accepted_steps) return 127;
            for (std::size_t i = 0; i < a.samples.size(); ++i)
                if (a.samples[i].time_s != b.samples[i].time_s || a.samples[i].values != b.samples[i].values)
                    return 122;
            for (double corner : {20e-12, 120e-12, 170e-12, 270e-12})
                if (std::none_of(a.samples.begin(), a.samples.end(), [corner](const auto& point) {
                    return std::abs(point.time_s - corner) < 1e-22;
                })) return 123;
            control.soi_filter = true;
            if (spice::analysis::run_transient(plan, control, b).ok()) return 124;
        }
        charge_only.soi_pi = true;
        if (spice::analysis::run_transient(plan, charge_only, coarse).ok()) return 72;
        charge_only.soi_pi = false;
        charge_only.adaptive = true;
        if (spice::analysis::run_transient(plan, charge_only, coarse).ok()) return 73;
        // ARCH-QUAL-053. Retry growth is local to one solve. Check the
        // complete accepted grid and reject competing controllers.
        auto retry = tr;
        retry.soi_retry_growth = true;
        spice::analysis::TransientResult limited_wave{}, repeat_wave{};
        if (!spice::analysis::run_transient(plan, retry, limited_wave).ok() ||
            !spice::analysis::run_transient(plan, retry, repeat_wave).ok() ||
            limited_wave.samples.empty() || limited_wave.samples.back().time_s != retry.stop_s ||
            limited_wave.rejected_steps == 0 || limited_wave.rejected_steps != repeat_wave.rejected_steps ||
            limited_wave.samples.size() != repeat_wave.samples.size()) return 64;
        for (std::size_t i = 0; i < limited_wave.samples.size(); ++i) {
            if (limited_wave.samples[i].time_s != repeat_wave.samples[i].time_s ||
                limited_wave.samples[i].values != repeat_wave.samples[i].values) return 65;
        }
        std::cout << family << " retry growth " << limited_wave.accepted_steps
                  << " accepted " << limited_wave.rejected_steps << " retries\n";
        retry.soi_pi = true;
        if (spice::analysis::run_transient(plan, retry, repeat_wave).ok()) return 66;
        retry.soi_pi = false;
        retry.limit_soi_growth = true;
        if (spice::analysis::run_transient(plan, retry, repeat_wave).ok()) return 67;
        // A rejected estimate cannot poison a later replay of the plan.
        auto filter = tr;
        filter.soi_filter = true;
        spice::analysis::TransientResult filtered{}, replayed{};
        if (!spice::analysis::run_transient(plan, filter, filtered).ok() ||
            !spice::analysis::run_transient(plan, filter, replayed).ok() ||
            filtered.filtered_steps == 0 || filtered.filtered_steps > filtered.accepted_steps ||
            filtered.filtered_steps != replayed.filtered_steps ||
            filtered.rejected_steps != replayed.rejected_steps ||
            filtered.samples.size() != replayed.samples.size() ||
            filtered.samples.empty() || filtered.samples.back().time_s != tr.stop_s)
            return 112;
        for (std::size_t k = 0; k < filtered.samples.size(); ++k)
            if (filtered.samples[k].time_s != replayed.samples[k].time_s ||
                filtered.samples[k].values != replayed.samples[k].values) return 113;
        for (const double corner : {20e-12, 120e-12, 170e-12, 270e-12})
            if (std::none_of(filtered.samples.begin(), filtered.samples.end(), [corner](const auto& sample) {
                return std::abs(sample.time_s - corner) < 1e-22;
            })) return 114;
        filter.soi_pi = true;
        if (spice::analysis::run_transient(plan, filter, replayed).ok()) return 115;
        // ARCH-QUAL-078. Recovery may change future knots, never drop a
        // source corner or carry proposal memory into the next run.
        auto recovery = tr;
        recovery.soi_recovery = true;
        spice::analysis::TransientResult settled{}, again{};
        spice::solver::TransientProfile guard_stats{};
        auto profiled = recovery;
        recovery.profile = nullptr;
        profiled.profile = &guard_stats;
        if (!spice::analysis::run_transient(plan, recovery, settled).ok() ||
            !spice::analysis::run_transient(plan, profiled, again).ok() ||
            settled.samples.empty() || settled.samples.back().time_s != recovery.stop_s ||
            settled.samples.size() != again.samples.size() ||
            settled.recovery_caps != again.recovery_caps ||
            settled.recovery_caps > settled.accepted_steps || settled.recovery_caps == 0 ||
            std::equal(settled.samples.begin(), settled.samples.end(),
                       first.samples.begin(), first.samples.end(),
                       [](const auto& a, const auto& b) { return a.time_s == b.time_s; }) ||
            settled.voltage_only_retries + settled.charge_retries != settled.rejected_steps)
            return 94;
        // ARCH-QUAL-093. Profiling cannot alter knots or solutions. Each
        // voltage-only rejection in this unforecasted mode has one winner.
        if (!settled.voltage_limits.empty() || again.voltage_limits.size() != plan.node_unknown_count)
            return 141;
        std::size_t attributed = 0, kept = 0;
        for (const auto& row : again.voltage_limits) {
            if (row.close_second > row.retry + row.kept) return 142;
            attributed += row.retry;
            kept += row.kept;
        }
        // In the isolated FD pulse fixture every terminal is driven.
        // DD and PD also expose an evolving internal body voltage.
        if (attributed != settled.voltage_only_retries || kept > settled.accepted_steps ||
            (family == "fd" ? (kept || attributed) : (!kept || !attributed)))
            return 143;
        for (std::size_t i = 0; i < settled.samples.size(); ++i)
            if (settled.samples[i].time_s != again.samples[i].time_s ||
                settled.samples[i].values != again.samples[i].values) return 95;
        for (const double corner : {20e-12, 120e-12, 170e-12, 270e-12})
            if (std::none_of(settled.samples.begin(), settled.samples.end(), [corner](const auto& sample) {
                return std::abs(sample.time_s - corner) < 1e-22;
            })) return 96;
        std::cout << family << " recovery caps " << settled.recovery_caps << " retries "
                  << settled.charge_retries << " charge " << settled.voltage_only_retries << " voltage\n";
        recovery.soi_charge_lte = true;
        if (spice::analysis::run_transient(plan, recovery, again).ok()) return 97;
        // Reject stale trial stamps by comparing every sample on the same
        // plan, including all retries and a return to ordinary evaluation.
        if (first.stamp_reuses != 0) return 29;
        spice::analysis::TransientResult predicted{};
        for (const unsigned mode : {1u, 2u, 3u, 4u, 5u, 0u}) {
            const bool reuse = (mode & 1u) != 0;
            tr.predict_soi_devices = (mode & 4u) != 0;
            tr.bypass_soi_devices = (mode & 2u) != 0;
            tr.reuse_soi_stamps = reuse;
            spice::analysis::TransientResult replay{};
            if (!spice::analysis::run_transient(plan, tr, replay).ok() ||
                (replay.stamp_reuses > 0) != reuse || replay.rejected_steps != first.rejected_steps ||
                replay.samples.size() != first.samples.size())
                return 30;
            // Tangent trials can change Newton iterates and the accepted
            // grid. Check all voltages and branch currents against exact
            // evaluation, then require bitwise replay within each policy.
            if (mode == 4u) {
                predicted = replay;
                for (std::size_t k = 0; k < first.samples.size(); ++k) {
                    const auto& actual = predicted.samples[k];
                    const auto& expected = first.samples[k];
                    if (!(std::abs(actual.time_s - expected.time_s) <= 1e-20) ||
                        actual.values.size() != expected.values.size()) return 44;
                    for (std::size_t j = 0; j < actual.values.size(); ++j) {
                        const double limit = j < plan.node_unknown_count ? 1e-10 : 1e-12;
                        if (!(std::abs(actual.values[j] - expected.values[j]) <= limit)) return 45;
                    }
                }
            }
            const auto& reference = tr.predict_soi_devices ? predicted : first;
            for (std::size_t k = 0; k < reference.samples.size(); ++k)
                if (replay.samples[k].time_s != reference.samples[k].time_s ||
                    replay.samples[k].values != reference.samples[k].values)
                    return 31;
        }
        tr.bypass_soi_devices = true;
        tr.adaptive = true;
        if (spice::analysis::run_transient(plan, tr, second).ok()) return 39;
        tr.bypass_soi_devices = false;
        tr.reuse_soi_stamps = true;
        if (spice::analysis::run_transient(plan, tr, second).ok()) return 32;
        tr.adaptive = false;
        tr.reuse_soi_stamps = false;
        // Independently integrate the gate KCL residual over each accepted
        // interval. Rejected steps must contribute no extra charge. At
        // corners and the two startup intervals BE uses the right endpoint.
        const auto gate = std::find_if(plan.signals.begin(), plan.signals.end(),
                                      [](const auto &s) { return s.id == "v(g)"; });
        if (gate == plan.signals.end())
            return 16;
        const auto row = static_cast<std::size_t>(gate - plan.signals.begin());
        std::vector<double> f(plan.unknown_count()), q(f.size()), g(plan.pattern.nnz()), c(g.size());
        // The large DD pulse also exercises floating-body rollback after LTE
        // rejections. Its body must balance even without a contact source.
        const auto body = std::find_if(plan.signals.begin(), plan.signals.end(),
                                      [](const auto& s) { return s.id == "v(m1:Body)"; });
        const auto body_row = static_cast<std::size_t>(body - plan.signals.begin());
        if (family == "dd" && body_row >= plan.node_unknown_count) return 61;
        double prior_bq = 0, prior_bf = 0, body_balance = 0;
        double prior_q = 0, prior_f = 0, prior_t = 0, worst_balance = 0;
        for (std::size_t k = 0; k < first.samples.size(); ++k)
        {
            const auto &sample = first.samples[k];
            spice::dae::StampTarget target{f, q, g, c};
            plan.rollback_all_trials();
            if (!plan.evaluate_all({sample.time_s, 300.15, spice::dae::AnalysisMode::Transient, sample.values},
                                   target).ok())
                return 17;
            if (k > 0)
            {
                const bool restart = k <= 2 || std::abs(prior_t - 20e-12) < 1e-22 ||
                                     std::abs(prior_t - 120e-12) < 1e-22 || std::abs(prior_t - 170e-12) < 1e-22 ||
                                     std::abs(prior_t - 270e-12) < 1e-22;
                const double average = restart ? f[row] : (prior_f + f[row]) * 0.5;
                const double imbalance = q[row] - prior_q + (sample.time_s - prior_t) * average;
                if (!std::isfinite(imbalance))
                    return 18;
                worst_balance = std::max(worst_balance, std::abs(imbalance));
                if (family == "dd") {
                    const double current = restart ? f[body_row] : (f[body_row] + prior_bf) * 0.5;
                    const double residual = q[body_row] - prior_bq + (sample.time_s - prior_t) * current;
                    if (!std::isfinite(residual)) return 62;
                    body_balance = std::max(body_balance, std::abs(residual));
                }
            }
            if (family == "dd") {
                prior_bq = q[body_row];
                prior_bf = f[body_row];
            }
            prior_q = q[row];
            prior_f = f[row];
            prior_t = sample.time_s;
        }
        if (family == "dd") {
            std::cout << "DD floating body balance C " << body_balance << "\n";
            if (body_balance > 1e-22) return 63;
        }
        // With displacement disabled this circuit is algebraic. Changes
        // in diagnostic outputs must not trigger integration retries.
        if (family != "pd")
        {
            auto diagnostic = step;
            diagnostic.insert(diagnostic.find("0.25u") + 5, " debug=-1");
            spice::parser::ParsedDeck static_deck{};
            spice::devices::CompiledPlan static_plan{};
            spice::analysis::TransientResult trace{};
            if (!spice::parser::parse_spice_deck(diagnostic, static_deck, opts).ok() ||
                !spice::devices::compile_circuit(static_deck.circuit, static_plan).ok() ||
                !spice::analysis::run_transient(static_plan, tr, trace).ok() ||
                trace.samples.empty() || trace.samples.back().time_s != tr.stop_s || trace.rejected_steps != 0)
                return 28;
        }
        // ARCH-QUAL-041. A declared ceiling must survive retries and
        // PULSE breakpoints without changing the nominal drive timing.
        spice::analysis::TransientResult bounded{};
        // Both proposal policies must preserve the source edges and TMAX.
        for (bool pi : {true, false})
        {
            tr.soi_pi = pi;
            for (double limit : {4e-12, 1.25e-12})
            {
                tr.max_step_s = limit;
                if (!spice::analysis::run_transient(plan, tr, bounded).ok() ||
                    bounded.samples.empty() || bounded.samples.back().time_s != tr.stop_s ||
                    bounded.max_step_used_s > limit * (1 + 1e-10))
                    return 19;
                for (std::size_t k = 1; k < bounded.samples.size(); ++k)
                {
                    const auto dt = bounded.samples[k].time_s - bounded.samples[k - 1].time_s;
                    if (!(dt > 0 && dt <= limit * (1 + 1e-10)))
                        return 20;
                }
            }
        }
        tr.max_step_s = -1e-12;
        if (spice::analysis::run_transient(plan, tr, bounded).ok())
            return 21;
        // ARCH-QUAL-042. A 1 fF load on the SOI gate drive stays below
        // the charge floor. Compare its voltage with the exact sum of
        // delayed unit-ramp responses of a 10 ps first-order network.
        spice::parser::ParsedDeck loaded{};
        auto loaded_step = step;
        loaded_step.insert(loaded_step.find(".option"), "r1 g y 10k\nc1 y 0 1f\n");
        if (!spice::parser::parse_spice_deck(loaded_step, loaded, opts).ok())
            return 22;
        spice::devices::CompiledPlan load_plan{};
        if (!spice::devices::compile_circuit(loaded.circuit, load_plan).ok())
            return 23;
        const auto out = std::find_if(load_plan.signals.begin(), load_plan.signals.end(),
                                      [](const auto &s) { return s.id == "v(y)"; });
        if (out == load_plan.signals.end())
            return 24;
        const auto y = static_cast<std::size_t>(out - load_plan.signals.begin());
        tr.max_step_s = 0;
        double tight_reference_error = 0;
        std::size_t default_retries = 0;
        for (int policy : {0, 1, 2})
        {
            const bool limited = policy == 1;
            tr.limit_soi_growth = limited;
            tr.soi_pi = policy == 2;
            double coarse_error = 0;
            for (double tolerance : {1e-3, 1e-5})
            {
                tr.lte_reltol = tolerance;
                spice::analysis::TransientResult waveform{};
                if (!spice::analysis::run_transient(load_plan, tr, waveform).ok() ||
                    waveform.samples.empty() || waveform.samples.back().time_s != tr.stop_s)
                    return 25;
                double peak_error = 0;
                for (const auto &sample : waveform.samples)
                {
                    auto ramp = [&](double start_ps) {
                        const double t = std::max(0.0, sample.time_s * 1e12 - start_ps);
                        return 0.02 * (t + 10 * std::expm1(-t / 10));
                    };
                    const double exact = ramp(20) - ramp(120) - ramp(170) + ramp(270);
                    const double error = std::abs(sample.values[y] - exact);
                    if (!std::isfinite(error))
                        return 26;
                    peak_error = std::max(peak_error, error);
                }
                std::cout << family << " policy " << policy << " retries " << waveform.rejected_steps
                          << " RC tolerance " << tolerance << " peak V " << peak_error << "\n";
                if (tolerance == 1e-3)
                    coarse_error = peak_error;
                else
                {
                    if (peak_error >= coarse_error || peak_error > 1e-3)
                        ++failures;
                    // At tight tolerance the FD and DD ramps exercise
                    // overshoot. PD can trade more retries for lower error.
                    if (tr.soi_pi)
                    {
                        if (peak_error >= tight_reference_error || waveform.rejected_steps >= default_retries)
                            return 51;
                        // The 10 ps RC ramp crosses 1 V between 79.97 and
                        // 79.98 ps by substitution in the closed form above.
                        // Detect the first rising edge without shifting time.
                        double crossing_ps = -1.0;
                        for (std::size_t k = 1; k < waveform.samples.size(); ++k) {
                            const auto& a = waveform.samples[k - 1];
                            const auto& b = waveform.samples[k];
                            if (a.values[y] < 1.0 && b.values[y] >= 1.0) {
                                crossing_ps = 1e12 * (a.time_s + (b.time_s - a.time_s) *
                                    (1.0 - a.values[y]) / (b.values[y] - a.values[y]));
                                break;
                            }
                        }
                        if (!(std::abs(crossing_ps - 79.975) < 0.05)) return 46;
                        std::cout << family << " PI rising edge ps " << crossing_ps << "\n";
                        spice::analysis::TransientResult repeat{};
                        if (!spice::analysis::run_transient(load_plan, tr, repeat).ok() ||
                            repeat.samples.size() != waveform.samples.size() ||
                            repeat.rejected_steps != waveform.rejected_steps) return 47;
                        for (std::size_t k = 0; k < repeat.samples.size(); ++k)
                            if (repeat.samples[k].time_s != waveform.samples[k].time_s ||
                                repeat.samples[k].values != waveform.samples[k].values) return 48;
                    }
                    else if (!limited)
                    {
                        default_retries = waveform.rejected_steps;
                        tight_reference_error = peak_error;
                    }
                    else if (peak_error > tight_reference_error ||
                             (family != "pd" && waveform.rejected_steps >= default_retries))
                        ++failures;
                }
            }
        }
        tr.limit_soi_growth = true;
        if (spice::analysis::run_transient(load_plan, tr, bounded).ok()) return 49;
        tr.limit_soi_growth = false;
        tr.adaptive = true;
        if (spice::analysis::run_transient(load_plan, tr, bounded).ok()) return 50;
        tr.soi_pi = false;
        tr.limit_soi_growth = true;
        if (spice::analysis::run_transient(load_plan, tr, bounded).ok())
            return 28;
        tr.adaptive = false;
        tr.limit_soi_growth = false;
        tr.lte_reltol = 0;
        if (spice::analysis::run_transient(load_plan, tr, bounded).ok())
            return 27;
        std::cout << family << " gate balance C " << worst_balance << "\n";
        if (worst_balance > 1e-22)
            ++failures;
        std::cout << family << " replayed " << first.accepted_steps << " steps after " << first.rejected_steps
                  << " retries\n";
    }
    return failures;
}
