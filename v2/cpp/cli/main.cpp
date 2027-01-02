#include "analysis/analyses.hpp"
#include "analysis/output_segment.hpp"
#include <charconv>
#include "analysis/live_session.hpp"
#include "analysis/m2c_analyses.hpp"
#include "analysis/rf_steady_state.hpp"
#include "core/contracts.hpp"
#include "core/simd.hpp"
#include "devices/expr_vm.hpp"
#include "devices/linear_devices.hpp"
#include "osdi/osdi_loader.hpp"
#include "linalg/solver.hpp"
#include "parser/model_inventory.hpp"
#include "control_checks.hpp"
#include "arrow_sink.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cerrno>
#include <cstdlib>
#include <unordered_set>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

constexpr int kExitOk = 0;
constexpr int kExitVerifyFail = 1;
constexpr int kExitUsage = 2;
constexpr int kExitParseOrValidate = 3;
constexpr int kExitSolverError = 4;
constexpr int kExitAuditError = 5;

std::string to_lower_str(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8u);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

bool read_file(const std::string& path, std::string& out_content) {
    std::ifstream ifs(path);
    if (!ifs) return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    out_content = oss.str();
    return true;
}

std::optional<std::size_t> find_signal_index(
    const spice::devices::CompiledPlan& plan,
    const std::string& raw_sig) {
    const std::string want = to_lower_str(raw_sig);
    for (std::size_t i = 0; i < plan.signals.size(); ++i) {
        if (to_lower_str(plan.signals[i].id) == want) return i;
    }
    return std::nullopt;
}

std::string find_pz_input_source(
    const spice::core::Circuit& circuit,
    spice::core::NodeId in_p,
    spice::core::NodeId in_n) {
    for (const auto& elem : circuit.elements) {
        if (const auto* v = std::get_if<spice::core::VoltageSourceSpec>(&elem)) {
            if ((v->p == in_p && v->n == in_n) || (v->p == in_n && v->n == in_p)) return v->id;
        }
    }
    return {};
}

bool parse_csv_rows(const std::string& text, std::vector<std::string>& header, std::vector<std::vector<double>>& rows) {
    std::istringstream iss(text);
    std::string line;
    bool first = true;
    while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (line.empty()) continue;
        if (line.back() == ',') return false;
        std::vector<std::string> cols;
        std::stringstream ss(line);
        std::string cell;
        while (std::getline(ss, cell, ',')) cols.push_back(cell);
        if (first) {
            // Ordered, unique labels are the signal contract of this numeric CSV format.
            std::unordered_set<std::string> names;
            for (const auto& label : cols)
                if (label.find_first_not_of(" \t") == std::string::npos || !names.insert(label).second)
                    return false;
            header = std::move(cols);
            first = false;
            continue;
        }
        if (cols.size() != header.size()) return false;
        std::vector<double> vals;
        vals.reserve(cols.size());
        for (const auto& c : cols) {
            char* endp = nullptr;
            errno = 0;
            const double v = std::strtod(c.c_str(), &endp);
            if (endp != c.c_str() + c.size() || c.empty() || !std::isfinite(v) ||
                (errno == ERANGE && v == 0.0)) return false;
            vals.push_back(v);
        }
        rows.push_back(std::move(vals));
    }
    return !header.empty() && !rows.empty();
}

void print_usage() {
    std::cerr
        << "Usage:\n"
        << "  spice_v2_cli version\n"
        << "  spice_v2_cli info\n"
        << "  spice_v2_cli capabilities\n"
        << "  spice_v2_cli health\n"
        << "  spice_v2_cli models\n"
        << "  spice_v2_cli inventory <deck.cir> [--dialect name] [--json report.json]\n"
        << "  spice_v2_cli compare <a.csv> <b.csv> [--rtol 1e-3] [--atol 1e-6]\n"
        << "  spice_v2_cli check <deck.cir> [--dialect auto|ngspice|xyce|best|spectre] [--spef <file.spef>]\n"
        << "  spice_v2_cli run <deck.cir> [--dialect auto|ngspice|xyce|best|spectre] [--spef <file.spef>] "
           "[--json <out.json>] [--waveform <stem> | --csv <out.csv> | --arrow <new.arrow> | --no-waveform] [--profile-transient] [--csv-subdivide 2..32] [--raw <out.raw>] [--vcd <out.vcd>] [--touchstone <out.sNp>] "
           "[--checkpoint <out.ckpt.json>] [--resume <in.ckpt.json>] "
           "[--no-audit] [--max-transient-steps N] [--method trap|be|bdf2] [--adaptive | --limit-soi-growth | --soi-pi | --soi-retry-growth | --soi-recovery | --soi-filter] [--soi-contact-lte | --soi-charge-lte] [--degree-order | --amd-order | --btf-amd-order] [--reuse-soi-stamps] [--autonomous-soi] [--soi-warm-start] [--soi-certify] [--soi-local-bypass] [--soi-step-control [--soi-forecast | --soi-body-forecast] [--soi-gear3]] [--parallel-soi] [--bypass-soi-devices] [--predict-soi-devices]\n";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage();
        return kExitUsage;
    }

    const std::string cmd = argv[1];
    if (cmd == "version") {
        std::cout << "spice_v2_cli 0.2.2 (C++20 DAE + SparseLu + BSIM3/4 + BJT + JFET + LTRA/TXL/CPL + AM/PWL-FILE/TRNOISE + E/G/F/H VALUE/TABLE/POLY + Spectre/SPEF + OSDI 0.3/0.4 + M2c/M3 RF)\n";
        return kExitOk;
    }
    if (cmd == "info") {
        const bool klu_ok = spice::linalg::klu_is_linked();
        std::cout << "{\n"
                  << "  \"tool\": \"spice_v2_cli\",\n"
                  << "  \"version\": \"0.2.2\",\n"
                  << "  \"abi\": \"2.1\",\n"
                  << "  \"cpp_standard\": \"" << spice::core::kCppStandardLabel << "\",\n"
                  << "  \"contracts_backend\": \"" << spice::core::contracts::kContractsBackendName << "\",\n"
                  << "  \"simd_backend\": \"" << spice::simd::kSimdBackendName << "\",\n"
                  << "  \"simd_double_lanes\": " << spice::simd::kDoubleLanes << ",\n"
                  << "  \"simd_runtime_isa\": \"" << spice::simd::runtime_isa_name() << "\",\n"
                  << "  \"simd_active_double_lanes\": " << spice::simd::runtime_double_lanes() << ",\n"
                  << "  \"klu_available\": " << (klu_ok ? "true" : "false") << ",\n"
                  << "  \"osdi_available\": true,\n"
                  << "  \"audits_available\": true\n"
                  << "}\n";
        return kExitOk;
    }
    if (cmd == "capabilities") {
        std::cout << "{\n"
                  << "  \"analyses\": [\"op\",\"dc\",\"ac\",\"tran\",\"tf\",\"noise\",\"sens\",\"dcmatch\",\"sp\",\"stb\",\"pz\",\"four\",\"fft\",\"mc\",\"hb\",\"pss\",\"pac\",\"pxf\",\"pnoise\"],\n"
                  << "  \"models\": [\"diode\",\"tunnel_diode\",\"bjt\",\"mosfet_l1\",\"mosfet_l2\",\"mosfet_l3\",\"bsim3\",\"bsim4\",\"vdmos\",\"jfet\",\"mesfet\",\"igbt\",\"scr\",\"triac\",\"saturable_core\",\"ltra\",\"cpl\",\"urc\",\"osdi\"],\n"
                  << "  \"waveforms\": [\"dc\",\"pulse\",\"sin\",\"pwl\",\"pwl_file\",\"pwl_repeat\",\"pwl_relative\",\"exp\",\"sffm\",\"am\",\"trnoise\"],\n"
                  << "  \"behavioral\": [\"B\",\"DDT\",\"IDT\",\"SDT\",\"TEMP\",\"FUNC_IN_B\",\"E_VALUE\",\"G_VALUE\",\"E_TABLE\",\"G_TABLE\",\"E_POLY\",\"G_POLY\",\"F_POLY\",\"H_POLY\",\"E_LAPLACE\",\"G_LAPLACE\",\"E_FREQ\",\"G_FREQ\",\"R_EXPR\",\"C_EXPR\",\"Q_EXPR\",\"L_EXPR\",\"FLUX_EXPR\",\"IF\",\"LIMIT\",\"TABLE\"],\n"
                  << "  \"measurements\": [\"max\",\"min\",\"avg\",\"rms\",\"integ\",\"pp\",\"find\",\"deriv\",\"when\",\"trig_targ\",\"param\"],\n"
                  << "  \"dialects\": [\"auto\",\"ngspice\",\"xyce\",\"best\",\"spectre\"],\n"
                  << "  \"deck_features\": [\"include\",\"lib\",\"subckt\",\"param\",\"csparam\",\"global_param\",\"func\",\"if_else\",\"step\",\"alter\",\"spef\",\"pre_osdi\",\"ic_v\",\"ic_i\",\"options_tolerances\",\"parasitic_rser_rpar_cpar_lser\",\"noiseless_resistor\"],\n"
                  << "  \"exports\": [\"json\",\"csv\",\"raw_ascii\",\"vcd\",\"touchstone\"],\n  \"optional_exports\": {\"arrow\":\"SPICE_WAVEFORMIO\"}\n"
                  << "}\n";
        return kExitOk;
    }
    if (cmd == "health") {
        const std::string probe = "health\nV1 in 0 10\nR1 in out 1k\nR2 out 0 1k\n.OP\n.END\n";
        spice::parser::ParsedDeck d;
        spice::devices::CompiledPlan p;
        spice::analysis::OpResult r;
        if (!spice::parser::parse_spice_deck(probe, d).ok() ||
            !spice::devices::compile_circuit(d.circuit, p).ok() ||
            !spice::analysis::run_op(p, {}, r).ok()) {
            std::cout << "{\"healthy\": false}\n";
            return kExitSolverError;
        }
        const auto idx = find_signal_index(p, "v(out)");
        const bool ok = idx.has_value() && std::abs(r.values[*idx] - 5.0) < 1e-9;
        std::cout << "{\"healthy\": " << (ok ? "true" : "false") << ", \"probe_v_out\": " << (idx ? r.values[*idx] : 0.0) << "}\n";
        return ok ? kExitOk : kExitVerifyFail;
    }
    if (cmd == "compare") {
        if (argc < 4) {
            std::cerr << "error: compare requires <a.csv> <b.csv> [--rtol <r>] [--atol <a>]\n";
            return kExitUsage;
        }
        const std::string path_a = argv[2];
        const std::string path_b = argv[3];
        double rtol = 1e-3, atol = 1e-6;
        for (int i = 4; i < argc; ++i) {
            const std::string a = argv[i];
            if ((a == "--rtol" || a == "--atol") && i + 1 < argc) {
                const char* token = argv[++i];
                char* end = nullptr;
                errno = 0;
                const double limit = std::strtod(token, &end);
                if (end == token || *end || errno == ERANGE || !std::isfinite(limit) || limit < 0) {
                    std::cerr << "error: expected a finite nonnegative tolerance\n";
                    return kExitUsage;
                }
                (a == "--rtol" ? rtol : atol) = limit;
            }
            else {
                std::cerr << "error: unrecognized compare option '" << a << "'\n";
                return kExitUsage;
            }
        }
        std::string txt_a, txt_b;
        if (!read_file(path_a, txt_a) || !read_file(path_b, txt_b)) {
            std::cerr << "error: failed to read CSV file(s) for compare\n";
            return kExitParseOrValidate;
        }
        std::vector<std::string> ha, hb;
        std::vector<std::vector<double>> ra, rb;
        if (!parse_csv_rows(txt_a, ha, ra) || !parse_csv_rows(txt_b, hb, rb)) {
            std::cerr << "error: malformed CSV input\n";
            return kExitParseOrValidate;
        }
        if (ha != hb || ra.size() != rb.size()) {
            std::cout << "{\"passed\": false, \"reason\": \"shape_mismatch\"}\n";
            return kExitVerifyFail;
        }
        double max_abs_err = 0.0;
        double max_rel_err = 0.0;
        bool passed = true;
        for (std::size_t r = 0; r < ra.size(); ++r) {
            if (ra[r].size() != rb[r].size()) {
                passed = false;
                break;
            }
            for (std::size_t c = 0; c < ra[r].size(); ++c) {
                const double diff = std::abs(ra[r][c] - rb[r][c]);
                const double scale = std::max(std::abs(ra[r][c]), std::abs(rb[r][c]));
                const double tol = atol + rtol * scale;
                if (!std::isfinite(diff) || !std::isfinite(tol)) {
                    std::cerr << "error: comparison overflow\n";
                    return kExitVerifyFail;
                }
                max_abs_err = std::max(max_abs_err, diff);
                if (scale > 0.0) max_rel_err = std::max(max_rel_err, diff / scale);
                if (diff > tol) passed = false;
            }
        }
        std::cout << std::setprecision(12)
                  << "{\"passed\": " << (passed ? "true" : "false")
                  << ", \"rows\": " << ra.size()
                  << ", \"max_abs_err\": " << max_abs_err
                  << ", \"max_rel_err\": " << max_rel_err << "}\n";
        return passed ? kExitOk : kExitVerifyFail;
    }
    if (cmd == "models") {
        std::cout
            << "Built-in Primitives: R (TC1/TC2/M/MODEL/R={expr}), C (IC/TC1/TC2/M/MODEL), L (IC/TC1/TC2/M/MODEL), K, V, I (DC/AC/PULSE/SIN/PWL/PWL-FILE/PWL-R/EXP/SFFM/AM/TRNOISE), E/G (gain/VALUE/TABLE/POLY), F/H (gain/POLY), B (autodiff IF/LIMIT/TABLE), S (SW/VSWITCH w/ hysteresis), W (CSW/ISWITCH), T (lossless), O/Y (LTRA/TXL lossy), P (CPL coupled), L+CORE (Jiles-Atherton saturable core)\n"
            << "Built-in Semiconductors:\n"
            << "  D  - Diode (Shockley + Zener BV/IBV + Rs + ISR/IKF + depletion/transit charge + temp scaling)\n"
            << "  M  - MOSFET LEVEL=1 (Shichman-Hodges), LEVEL=49 (BSIM3v3 core), LEVEL=54 (BSIM4 core), VDMOS (Power MOSFET w/ nonlinear Miller Cgd & body diode)\n"
            << "  Q  - BJT Gummel-Poon (NPN/PNP w/ RC/RB/RBM/IRB/RE parasitics, Early/IKF, XCJC/CJS/XTF, temp scaling)\n"
            << "  J  - JFET Shichman-Hodges (NJF/PJF)\n"
            << "  Z  - MESFET Statz LEVEL=1 / Curtice LEVEL=2 (NMF/PMF w/ RD/RS & Schottky gate)\n"
            << "External Compiled Verilog-A:\n"
            << "  .OSDI + .MODEL <name> OSDI(lib=... model=...) -> usable from X, M, Q, J cards (OSDI 0.3/0.4 ABI)\n"
            << "Dialects & Scripting: SPICE3f5/ngspice/Xyce/Spectre subset, .PARAM/.CSPARAM, .FUNC, .IF/.ELSEIF/.ELSE/.ENDIF, .STEP, multi-.TEMP, full .MEAS, IEEE 1481 SPEF\n"
            << "Analyses: .OP, .DC (1D/2D), .AC, .TRAN, .TF, .NOISE, .SENS, .DCMATCH, .SP, .STB, .PZ, .FOUR, .FFT, .MC, .HB, .PSS, .PAC, .PXF, .PNOISE\n";
        return kExitOk;
    }

    if (cmd != "check" && cmd != "run" && cmd != "inventory") {
        std::cerr << "error: unknown subcommand '" << cmd << "'\n";
        print_usage();
        return kExitUsage;
    }

    if (argc < 3) {
        std::cerr << "error: missing deck path\n";
        print_usage();
        return kExitUsage;
    }

    const std::string deck_path = argv[2];
    std::string json_out_path;
    std::string csv_out_path, arrow_path, waveform_stem;
    bool no_waveform = false, profile_transient = false;
    std::string raw_out_path;
    std::string vcd_out_path;
    std::string touchstone_out_path;
    std::string spef_in_path;
    std::string checkpoint_out_path;
    std::string resume_in_path;
    bool enable_audits = true;
    bool adaptive = false;
    std::size_t max_steps = spice::analysis::TransientOptions{}.max_steps;
    unsigned subdivisions = 1;
    bool soi_contact_lte = false;
    bool soi_retry_growth = false, soi_recovery = false, soi_filter = false;
    bool soi_step_control = false, soi_charge_lte = false, soi_forecast = false, soi_body_forecast = false, soi_gear3 = false;
    bool soi_pi = false;
    bool limit_soi_growth = false;
    bool degree_order = false;
    bool amd_order = false;
    bool btf_order = false;
    bool local_bypass = false;
    bool predict_soi_devices = false;
    bool bypass_soi_devices = false;
    bool soi_warm_start = false;
    bool soi_certify = false;
    bool reuse_soi_stamps = false, autonomous_soi = false, parallel_soi = false;
    std::string method_override;
    spice::parser::Dialect dialect = spice::parser::Dialect::Auto;

    for (int i = 3; i < argc; ++i) {
        const std::string arg = argv[i];
        if (cmd == "inventory" && arg != "--json" && arg != "--dialect") {
            std::cerr << "error: inventory accepts only --json and --dialect\n";
            return kExitUsage;
        }
        if (arg == "--no-audit") {
            enable_audits = false;
        } else if (cmd == "run" && arg == "--max-transient-steps" && i + 1 < argc) {
            // Resource policy only. Never enlarge h or discard accepted samples.
            const std::string_view field(argv[++i]);
            const auto* end = field.data() + field.size();
            const auto parsed = std::from_chars(field.data(), end, max_steps);
            if (parsed.ec != std::errc{} || parsed.ptr != end || max_steps == 0 || max_steps > 20000000) {
                std::cerr << "error: transient step budget must be 1..20000000\n";
                return kExitUsage;
            }
        } else if (arg == "--adaptive") {
            adaptive = true;
        } else if (arg == "--csv-subdivide" && i + 1 < argc) {
            const std::string_view field(argv[++i]);
            const auto* end = field.data() + field.size();
            const auto parsed = std::from_chars(field.data(), end, subdivisions);
            if (parsed.ec != std::errc{} || parsed.ptr != end || subdivisions < 2 || subdivisions > 32) {
                std::cerr << "error: CSV subdivision must be an integer from 2 to 32\n";
                return kExitUsage;
            }
        } else if (arg == "--soi-charge-lte") {
            soi_charge_lte = true;
        } else if (arg == "--soi-filter") {
            soi_filter = true;
        } else if (arg == "--soi-recovery") {
            soi_recovery = true;
        } else if (arg == "--soi-retry-growth") {
            soi_retry_growth = true;
        } else if (arg == "--soi-contact-lte") {
            soi_contact_lte = true;
        } else if (arg == "--soi-pi") {
            soi_pi = true;
        } else if (arg == "--limit-soi-growth") {
            limit_soi_growth = true;
        } else if (arg == "--degree-order") {
            degree_order = true;
        } else if (arg == "--btf-amd-order") {
            btf_order = true;
        } else if (arg == "--predict-soi-devices") {
            predict_soi_devices = bypass_soi_devices = true;
        } else if (arg == "--amd-order") {
            amd_order = true;
        } else if (arg == "--bypass-soi-devices") {
            bypass_soi_devices = true;
        } else if (arg == "--parallel-soi") {
            parallel_soi = true;
        } else if (arg == "--soi-gear3") {
            soi_gear3 = true;
        } else if (arg == "--soi-body-forecast") {
            soi_body_forecast = true;
        } else if (arg == "--soi-forecast") {
            soi_forecast = true;
        } else if (arg == "--soi-step-control") {
            soi_step_control = true;
        } else if (arg == "--soi-local-bypass") {
            local_bypass = autonomous_soi = reuse_soi_stamps = bypass_soi_devices = true;
        } else if (arg == "--soi-certify") {
            soi_certify = autonomous_soi = reuse_soi_stamps = bypass_soi_devices = true;
        } else if (arg == "--soi-warm-start") {
            soi_warm_start = autonomous_soi = reuse_soi_stamps = bypass_soi_devices = true;
        } else if (arg == "--autonomous-soi") {
            autonomous_soi = reuse_soi_stamps = bypass_soi_devices = true;
        } else if (arg == "--reuse-soi-stamps") {
            reuse_soi_stamps = true;
        } else if (arg == "--json" && i + 1 < argc) {
            json_out_path = argv[++i];
        } else if (arg == "--waveform" && cmd == "run" && i + 1 < argc) {
            waveform_stem = argv[++i];
            if (waveform_stem.empty()) return kExitUsage;
        } else if (arg == "--no-waveform" && cmd == "run") {
            no_waveform = true;
        } else if (arg == "--profile-transient" && cmd == "run") {
            profile_transient = true;
        } else if (arg == "--arrow" && cmd == "run" && i + 1 < argc) {
            arrow_path = argv[++i];
            if (arrow_path.empty()) return kExitUsage;
        } else if (arg == "--csv" && i + 1 < argc) {
            csv_out_path = argv[++i];
        } else if (arg == "--raw" && i + 1 < argc) {
            raw_out_path = argv[++i];
        } else if (arg == "--vcd" && i + 1 < argc) {
            vcd_out_path = argv[++i];
        } else if (arg == "--touchstone" && i + 1 < argc) {
            touchstone_out_path = argv[++i];
        } else if (arg == "--spef" && i + 1 < argc) {
            spef_in_path = argv[++i];
        } else if (arg == "--checkpoint" && i + 1 < argc) {
            checkpoint_out_path = argv[++i];
        } else if (arg == "--resume" && i + 1 < argc) {
            resume_in_path = argv[++i];
        } else if (arg == "--dialect" && i + 1 < argc) {
            const std::string dstr = to_lower_str(argv[++i]);
            if (dstr == "auto") dialect = spice::parser::Dialect::Auto;
            else if (dstr == "ngspice") dialect = spice::parser::Dialect::Ngspice;
            else if (dstr == "xyce") dialect = spice::parser::Dialect::Xyce;
            else if (dstr == "best") dialect = spice::parser::Dialect::Best;
            else if (dstr == "spectre") dialect = spice::parser::Dialect::Spectre;
            else {
                std::cerr << "error: unsupported --dialect '" << dstr << "'\n";
                return kExitUsage;
            }
        } else if (arg == "--method" && i + 1 < argc) {
            method_override = argv[++i];
            if (method_override != "trap" && method_override != "be" && method_override != "bdf2") {
                std::cerr << "error: unsupported --method '" << method_override << "'\n";
                return kExitUsage;
            }
        } else {
            std::cerr << "error: unrecognized option '" << arg << "'\n";
            print_usage();
            return kExitUsage;
        }
    }

    std::string text;
    if (!read_file(deck_path, text)) {
        std::cerr << "error: failed to read deck '" << deck_path << "'\n";
        return kExitParseOrValidate;
    }

    spice::parser::ParseOptions parse_opts{};
    parse_opts.base_dir = std::filesystem::path(deck_path).parent_path().string();
    parse_opts.dialect = dialect;
    if (const char* dir = std::getenv("SPICE_V2_SOI_OSDI_DIR"); dir && *dir)
        parse_opts.soi_provider_dir = dir;
    parse_opts.collect_control_checks = cmd == "run";
    if (cmd == "inventory") {
        std::string report;
        const auto d = spice::parser::inspect_models(text, parse_opts, report);
        if (json_out_path.empty()) {
            std::cout << report << '\n';
        } else {
            std::ofstream file(json_out_path);
            if (!(file << report << '\n').flush()) return kExitParseOrValidate;
        }
        return d.ok() ? kExitOk : kExitParseOrValidate;
    }

    spice::parser::ParsedDeck deck;
    if (const auto d = spice::parser::parse_spice_deck(text, deck, parse_opts); !d.ok()) {
        std::cerr << "parse error: " << d.message << "\n";
        return kExitParseOrValidate;
    }

    for (const auto& warning : deck.warnings) std::cerr << "warning: " << warning << "\n";
    if (!spef_in_path.empty()) {
        std::string spef_text;
        if (!read_file(spef_in_path, spef_text)) {
            std::cerr << "error: failed to read SPEF '" << spef_in_path << "'\n";
            return kExitParseOrValidate;
        }
        if (const auto d = spice::parser::parse_spef_and_annotate(spef_text, deck.circuit, deck.spef_summary); !d.ok()) {
            std::cerr << "SPEF error: " << d.message << "\n";
            return kExitParseOrValidate;
        }
    }

    spice::devices::CompiledPlan plan;
    if (const auto d = spice::devices::compile_circuit(deck.circuit, plan); !d.ok()) {
        std::cerr << "compile error: " << d.message << "\n";
        return kExitParseOrValidate;
    }

    if (cmd == "check") {
        std::cout << "OK: title=\"" << deck.title << "\" nodes=" << deck.circuit.nodes.size()
                  << " elements=" << deck.circuit.elements.size()
                  << " unknowns=" << plan.unknown_count()
                  << " nnz=" << plan.pattern.nnz()
                  << " analyses=" << deck.analyses.size()
                  << " steps=" << deck.steps.size() << "\n";
        return kExitOk;
    }

    std::vector<spice::parser::AnalysisCommand> analyses = deck.analyses;
    std::optional<spice::cli::ControlChecks> checks;
    if (!deck.control_lines.empty()) {
        if (!deck.steps.empty() || !deck.alter_decks.empty() ||
            !deck.active_data_table.empty()) {
            std::cerr << "control checks cannot use .STEP, .ALTER or DATA\n";
            return kExitParseOrValidate;
        }
        try { checks.emplace(deck.control_lines, analyses.size(), deck.control_parameters); }
        catch (const std::exception& e) {
            std::cerr << "control error: " << e.what() << "\n";
            return kExitParseOrValidate;
        }
    }
    if (analyses.empty()) {
        analyses.emplace_back(std::in_place_type<spice::parser::OpCommand>);
    }

    // Explicit Arrow may record a final transient after a source sweep.
    // DC still executes first and reports its own count. Keep automatic
    // file selection limited to standalone transients (mixed CSV remains invalid).
    const auto* prefix_dc = analyses.size() == 2
        ? std::get_if<spice::parser::DcCommand>(&analyses.front()) : nullptr;
    const bool dc_then_tran = prefix_dc && prefix_dc->kind == spice::parser::DcSweepKind::Source &&
        !prefix_dc->source2_id;
    const bool streamable = (analyses.size() == 1 || dc_then_tran) &&
        std::holds_alternative<spice::parser::TranCommand>(analyses.back()) &&
        deck.steps.empty() && deck.alter_decks.empty() && deck.active_data_table.empty() &&
        deck.measurements.empty() && !checks && checkpoint_out_path.empty() &&
        resume_in_path.empty() && subdivisions == 1;
    if (soi_gear3 && (!soi_step_control || soi_charge_lte)) {
        std::cerr << "error: --soi-gear3 requires --soi-step-control with voltage checks\n";
        return kExitUsage;
    }
    if (soi_body_forecast && (!soi_step_control || soi_charge_lte || soi_forecast)) {
        std::cerr << "error: --soi-body-forecast requires exclusive guarded --soi-step-control\n";
        return kExitUsage;
    }
    if (soi_forecast && (!soi_step_control || soi_charge_lte)) {
        std::cerr << "error: --soi-forecast requires --soi-step-control with voltage checks\n";
        return kExitUsage;
    }
    if (soi_step_control && !streamable) {
        std::cerr << "error: --soi-step-control requires one streamable transient\n";
        return 2;
    }
    if (soi_filter && !streamable) {
        std::cerr << "error: --soi-filter requires one streamable transient\n";
        return kExitUsage;
    }
    if (soi_recovery && !streamable) {
        std::cerr << "error: --soi-recovery requires one streamable transient\n";
        return kExitUsage;
    }
    if (local_bypass && (!streamable || predict_soi_devices)) {
        std::cerr << "error: --soi-local-bypass requires a streamable transient without --predict-soi-devices\n";
        return 2;
    }
    if (soi_certify && !streamable) {
        std::cerr << "error: --soi-certify requires one streamable transient\n";
        return 2;
    }
    if (soi_warm_start && !streamable) {
        std::cerr << "error: --soi-warm-start requires one streamable transient\n";
        return kExitUsage;
    }
    if (profile_transient && !streamable) {
        std::cerr << "error: --profile-transient requires one streamable transient\n";
        return kExitUsage;
    }
    const bool explicit_export = !csv_out_path.empty() || !raw_out_path.empty() ||
        !touchstone_out_path.empty() || !vcd_out_path.empty() || !arrow_path.empty();
    if ((no_waveform && (!waveform_stem.empty() || explicit_export)) ||
        (!waveform_stem.empty() && explicit_export)) {
        std::cerr << "error: conflicting waveform options\n";
        return kExitUsage;
    }
    if (!waveform_stem.empty()) {
        if (streamable && !dc_then_tran) arrow_path = waveform_stem + ".arrow";
        else csv_out_path = waveform_stem + ".csv";
    } else if (streamable && !dc_then_tran && !explicit_export && !no_waveform && std::getenv("SPICE_WAVEFORMIO")) {
        // Never create output beside a source deck implicitly.
        auto dest = json_out_path.empty() ? std::filesystem::path(deck_path).filename()
                                          : std::filesystem::path(json_out_path);
        arrow_path = dest.replace_extension(".arrow").string();
    }

    std::optional<spice::cli::ArrowSink> arrow;
    if (!arrow_path.empty()) {
        if (!streamable || !csv_out_path.empty() || !raw_out_path.empty() ||
            !touchstone_out_path.empty() || !vcd_out_path.empty() ||
            (!json_out_path.empty() && std::filesystem::absolute(arrow_path).lexically_normal() ==
                                       std::filesystem::absolute(json_out_path).lexically_normal())) {
            std::cerr << "error: --arrow requires one final transient, optionally after one source sweep, and separate output paths\n";
            return kExitUsage;
        }
        try { arrow.emplace(arrow_path, plan.signals); }
        catch (const std::exception& e) {
            std::cerr << "Arrow open error: " << e.what() << "\n";
            return kExitUsage;
        }
    }

    // A flat CSV represents a single grid. Reject a lossy projection up front.
    if (!csv_out_path.empty() && (analyses.size() != 1 || !deck.steps.empty() ||
        !deck.alter_decks.empty() || !deck.active_data_table.empty())) {
        std::cerr << "error: CSV requires one analysis without .STEP, DATA or .ALTER\n";
        return kExitParseOrValidate;
    }
    if (subdivisions > 1 && (csv_out_path.empty() || analyses.size() != 1 ||
        !std::holds_alternative<spice::parser::TranCommand>(analyses.front()) ||
        !checkpoint_out_path.empty() || !resume_in_path.empty())) {
        std::cerr << "error: CSV subdivision requires a single uncheckpointed transient and --csv\n";
        return kExitUsage;
    }
    spice::analysis::AnalysisCommonOptions common{};
    if (amd_order + degree_order + btf_order > 1) {
        std::cerr << "error: select only one matrix ordering\n";
        return 2;
    }
    if (amd_order) common.backend = spice::linalg::BackendPreference::SparseAmd;
    if (btf_order) common.backend = spice::linalg::BackendPreference::SparseBtfAmd;
    if ((soi_contact_lte || soi_retry_growth) && (analyses.size() != 1 ||
        !std::holds_alternative<spice::parser::TranCommand>(analyses.front()))) {
        std::cerr << "error: SOI step control requires a single transient\n";
        return kExitUsage;
    }
    // A DC sweep may accompany the transient. Never silently accept a DC-only request.
    if (soi_charge_lte && std::count_if(analyses.begin(), analyses.end(), [](const auto& cmd) {
            return std::holds_alternative<spice::parser::TranCommand>(cmd);
        }) != 1) {
        std::cerr << "error: SOI charge LTE requires exactly one transient\n";
        return kExitUsage;
    }
    if (parallel_soi && (local_bypass || predict_soi_devices ||
        std::count_if(analyses.begin(), analyses.end(), [](const auto& cmd) {
            return std::holds_alternative<spice::parser::TranCommand>(cmd);
        }) != 1 || !plan.enable_parallel_soi())) {
        std::cerr << "error: --parallel-soi requires one transient and at least two parallel-capable SOI instances without prediction\n";
        return kExitUsage;
    }
    if ((parallel_soi || soi_step_control || soi_charge_lte || soi_contact_lte || soi_retry_growth || soi_pi || btf_order || degree_order || amd_order || reuse_soi_stamps || bypass_soi_devices) && (!checkpoint_out_path.empty() || !resume_in_path.empty())) {
        std::cerr << "error: ordering, bypass and SOI step controls are unavailable for checkpoint sessions\n";
        return 2;
    }
    if (degree_order) common.backend = spice::linalg::BackendPreference::SparseDegree;
    common.enable_audits = enable_audits;
    if (deck.options.reltol.has_value()) {
        common.newton_options.reltol = *deck.options.reltol;
    }
    if (deck.options.abstol.has_value()) {
        common.newton_options.iabstol = *deck.options.abstol;
    }
    if (deck.options.vntol.has_value()) {
        common.newton_options.vabstol = *deck.options.vntol;
    }
    common.set_deck_limits(deck.options.itl1, deck.options.itl4);
    const double temp_k = deck.options.temperature_c + 273.15;
    common.temperature_k = temp_k;

    const std::string effective_method =
        !method_override.empty() ? method_override : deck.options.method;
    auto integration_method = spice::analysis::IntegrationMethod::Trapezoidal;
    if (effective_method == "be") {
        integration_method = spice::analysis::IntegrationMethod::BackwardEuler;
    } else if (effective_method == "bdf2") {
        integration_method = spice::analysis::IntegrationMethod::Bdf2;
    }

    std::ostringstream json;
    json << std::setprecision(15);
    json << "{\n"
         << "  \"title\": \"" << json_escape(deck.title) << "\",\n"
         << "  \"unknowns\": " << plan.unknown_count() << ",\n"
         << "  \"signals\": [";
    for (std::size_t i = 0; i < plan.signals.size(); ++i) {
        if (i > 0u) json << ", ";
        json << "\"" << json_escape(plan.signals[i].id) << "\"";
    }
    json << "],\n"
         << "  \"analyses\": [\n";

    std::ostringstream csv;
    csv << std::setprecision(15);
    // Large transient exports use explicit native line endings and a binary
    // write to avoid thousands of Windows CRT text translation flushes.
    bool binary_csv = false;
    bool csv_written = false;

    std::optional<spice::analysis::OpResult> last_op;
    std::optional<spice::analysis::DcSweepResult> last_dc;
    std::optional<spice::analysis::AcResult> last_ac;
    std::optional<spice::analysis::TransientResult> last_tran;
    std::optional<spice::analysis::HbResult> last_hb;

    /* Run post-processing directives (.FOUR/.FFT/.PAC/.PXF/.PNOISE) after primary analyses regardless of line order. */
    std::stable_partition(analyses.begin(), analyses.end(), [](const spice::parser::AnalysisCommand& c) {
        return !std::holds_alternative<spice::parser::FourCommand>(c) &&
               !std::holds_alternative<spice::parser::FftCommand>(c) &&
               !std::holds_alternative<spice::parser::PacCommand>(c) &&
               !std::holds_alternative<spice::parser::PxfCommand>(c) &&
               !std::holds_alternative<spice::parser::PnoiseCommand>(c);
    });

    std::ostringstream plot_json;
    plot_json << std::setprecision(17);
    for (std::size_t aidx = 0; aidx < analyses.size(); ++aidx) {
        if (aidx > 0u) json << ",\n";
        const auto& acmd = analyses[aidx];

        if (std::holds_alternative<spice::parser::OpCommand>(acmd)) {
            spice::analysis::OpResult res;
            const auto d = spice::analysis::run_op(plan, common, res);
            if (!d.ok()) {
                std::cerr << "OP error: " << d.message << "\n";
                return (d.message.find("audit") != std::string::npos) ? kExitAuditError : kExitSolverError;
            }
            json << "    {\"kind\": \"op\", \"backend\": \"" << json_escape(res.backend_name)
                 << "\", \"values\": [";
            for (std::size_t i = 0; i < res.values.size(); ++i) {
                if (i > 0u) json << ", ";
                json << res.values[i];
            }
            json << "]}";
            if (!csv_written && !csv_out_path.empty()) {
                csv << "signal,value\n";
                for (std::size_t i = 0; i < plan.signals.size(); ++i) {
                    csv << plan.signals[i].id << "," << res.values[i] << "\n";
                }
                csv_written = true;
            }
            last_op = std::move(res);
        } else if (const auto* dc = std::get_if<spice::parser::DcCommand>(&acmd)) {
            std::size_t total_points = 0;
            if (dc->kind == spice::parser::DcSweepKind::Temp || dc->kind == spice::parser::DcSweepKind::Param) {
                std::vector<double> sw_vals = dc->sweep_values;
                if (sw_vals.empty()) {
                    spice::parser::StepSpec st{};
                    st.sweep_type = spice::parser::StepSweepType::Linear;
                    st.start = dc->start;
                    st.stop = dc->stop;
                    st.step_or_points = dc->step;
                    if (auto d = spice::parser::expand_step_values(st, sw_vals); !d.ok()) {
                        std::cerr << "DC error: " << d.message << "\n";
                        return kExitParseOrValidate;
                    }
                }
                spice::analysis::DcSweepResult res{};
                res.backend_name = "re-elaborated-op";
                res.points.reserve(sw_vals.size());
                for (double sv : sw_vals) {
                    spice::parser::ParseOptions dc_opts = parse_opts;
                    if (dc->kind == spice::parser::DcSweepKind::Temp) {
                        dc_opts.temp_override_c = sv;
                    } else {
                        dc_opts.param_overrides[dc->source_id] = sv;
                    }
                    spice::parser::ParsedDeck ddeck;
                    if (auto d = spice::parser::parse_spice_deck(text, ddeck, dc_opts); !d.ok()) {
                        std::cerr << "DC sweep parse error: " << d.message << "\n";
                        return kExitParseOrValidate;
                    }
                    spice::devices::CompiledPlan dplan;
                    if (auto d = spice::devices::compile_circuit(ddeck.circuit, dplan); !d.ok()) {
                        std::cerr << "DC sweep compile error: " << d.message << "\n";
                        return kExitParseOrValidate;
                    }
                    spice::analysis::AnalysisCommonOptions dcommon = common;
                    dcommon.temperature_k = ddeck.options.temperature_c + 273.15;
                    spice::analysis::OpResult dop;
                    if (auto d = spice::analysis::run_op(dplan, dcommon, dop); !d.ok()) {
                        std::cerr << "DC sweep OP error: " << d.message << "\n";
                        return kExitSolverError;
                    }
                    res.worst_backward_error = std::max(res.worst_backward_error, dop.backward_error);
                    res.points.push_back(spice::analysis::DcSweepPoint{sv, std::move(dop.values)});
                }
                total_points = res.points.size();
                if (!csv_written && !csv_out_path.empty()) {
                    csv << "sweep";
                    for (const auto& sig : plan.signals) csv << "," << sig.id;
                    csv << "\n";
                    for (const auto& pt : res.points) {
                        csv << pt.sweep_value;
                        for (double v : pt.values) csv << "," << v;
                        csv << "\n";
                    }
                    csv_written = true;
                }
                last_dc = std::move(res);
            } else if (dc->source2_id.has_value()) {
                const double dir2 = (dc->stop2 >= dc->start2) ? 1.0 : -1.0;
                const double s2 = std::abs(dc->step2) * dir2;
                if (s2 == 0.0) {
                    std::cerr << "DC error: secondary sweep step cannot be zero\n";
                    return kExitParseOrValidate;
                }
                for (double v2 = dc->start2; (dir2 > 0.0 ? v2 <= dc->stop2 + 1e-12 : v2 >= dc->stop2 - 1e-12); v2 += s2) {
                    if (auto d = plan.set_dc_source_override(*dc->source2_id, v2); !d.ok()) {
                        std::cerr << "DC error: " << d.message << "\n";
                        return kExitSolverError;
                    }
                    spice::analysis::DcSweepOptions opts{};
                    opts.source_id = dc->source_id;
                    opts.start = dc->start;
                    opts.stop = dc->stop;
                    opts.step = dc->step;
                    opts.explicit_values = dc->sweep_values;
                    opts.common = common;
                    spice::analysis::DcSweepResult res;
                    if (auto d = spice::analysis::run_dc_sweep(plan, opts, res); !d.ok()) {
                        (void)plan.set_dc_source_override(*dc->source2_id, std::nullopt);
                        std::cerr << "DC error: " << d.message << "\n";
                        return kExitSolverError;
                    }
                    if (!csv_out_path.empty()) {
                        if (!csv_written) {
                            csv << "sweep,outer";
                            for (const auto& sig : plan.signals) csv << "," << sig.id;
                            csv << "\n";
                            csv_written = true;
                        }
                        for (const auto& pt : res.points) {
                            csv << pt.sweep_value << "," << v2;
                            for (double value : pt.values) csv << "," << value;
                            csv << "\n";
                        }
                    }
                    total_points += res.points.size();
                    last_dc = std::move(res);
                }
                (void)plan.set_dc_source_override(*dc->source2_id, std::nullopt);
            } else {
                spice::analysis::DcSweepOptions opts{};
                opts.source_id = dc->source_id;
                opts.start = dc->start;
                opts.stop = dc->stop;
                opts.step = dc->step;
                opts.explicit_values = dc->sweep_values;
                opts.common = common;
                spice::analysis::DcSweepResult res;
                if (auto d = spice::analysis::run_dc_sweep(plan, opts, res); !d.ok()) {
                    std::cerr << "DC error: " << d.message << "\n";
                    return kExitSolverError;
                }
                total_points = res.points.size();
                if (!csv_written && !csv_out_path.empty()) {
                    csv << "sweep";
                    for (const auto& sig : plan.signals) csv << "," << sig.id;
                    csv << "\n";
                    for (const auto& pt : res.points) {
                        csv << pt.sweep_value;
                        for (double v : pt.values) csv << "," << v;
                        csv << "\n";
                    }
                    csv_written = true;
                }
                last_dc = std::move(res);
            }
            json << "    {\"kind\": \"dc\", \"source\": \"" << json_escape(dc->source_id)
                 << "\", \"points\": " << total_points << "}";
        } else if (const auto* ac = std::get_if<spice::parser::AcCommand>(&acmd)) {
            spice::analysis::AcOptions opts{};
            opts.frequencies_hz = ac->frequencies_hz;
            opts.common = common;
            spice::analysis::AcResult res;
            const auto d = spice::analysis::run_ac(plan, opts, res);
            if (!d.ok()) {
                std::cerr << "AC error: " << d.message << "\n";
                return (d.message.find("audit") != std::string::npos) ? kExitAuditError : kExitSolverError;
            }
            json << "    {\"kind\": \"ac\", \"points\": " << res.points.size() << "}";
            if (!csv_written && !csv_out_path.empty()) {
                csv << "freq_hz";
                for (const auto& sig : plan.signals) csv << "," << sig.id << "_re," << sig.id << "_im";
                csv << "\n";
                for (const auto& pt : res.points) {
                    csv << pt.frequency_hz;
                    for (const auto& v : pt.values) csv << "," << v.real() << "," << v.imag();
                    csv << "\n";
                }
                csv_written = true;
            }
            last_ac = std::move(res);
        } else if (const auto* tr = std::get_if<spice::parser::TranCommand>(&acmd)) {
            spice::analysis::TransientResult res;
            spice::solver::TransientProfile profile;
            // Keep the integration history, discard the output trajectory only
            // when no subsequent operation needs random access to samples.
            struct Discard final : spice::analysis::TransientSink {
                spice::core::Diagnostic accept(double, std::span<const double>) override {
                    return spice::core::Diagnostic::success();
                }
            } discard;
            const bool disabled = no_waveform && streamable;
            if (!checkpoint_out_path.empty() || !resume_in_path.empty()) {
                spice::analysis::LiveSessionOptions lopts{};
                lopts.method = integration_method;
                lopts.startup = tr->uic ? spice::analysis::StartupMode::Uic
                                        : spice::analysis::StartupMode::OperatingPoint;
                lopts.common = common;
                spice::analysis::LiveSession sess;
                if (const auto d = sess.initialize(plan.circuit, lopts); !d.ok()) {
                    std::cerr << "TRAN init error: " << d.message << "\n";
                    return kExitSolverError;
                }
                if (!resume_in_path.empty()) {
                    std::string ckpt_text;
                    if (!read_file(resume_in_path, ckpt_text)) {
                        std::cerr << "error: failed to read checkpoint '" << resume_in_path << "'\n";
                        return kExitUsage;
                    }
                    if (const auto d = sess.load_checkpoint_json(ckpt_text); !d.ok()) {
                        std::cerr << "resume checkpoint error: " << d.message << "\n";
                        return kExitParseOrValidate;
                    }
                }
                const double dt = (tr->step_s > 0.0) ? tr->step_s : std::max(1.0e-9, tr->stop_s / 100.0);
                const double remaining = tr->stop_s - sess.current_time_s();
                const std::size_t n_steps = (remaining > 1.0e-15)
                    ? std::max<std::size_t>(1u, static_cast<std::size_t>(std::llround(remaining / dt)))
                    : 0u;
                res.samples.push_back(spice::analysis::TransientSample{sess.current_time_s(), sess.current_state()});
                if (n_steps > 0u) {
                    spice::analysis::LiveChunkResult chunk{};
                    if (const auto d = sess.step_chunk(remaining / static_cast<double>(n_steps), n_steps, chunk); !d.ok()) {
                        std::cerr << "TRAN live error: " << d.message << "\n";
                        return kExitSolverError;
                    }
                    res.backend_name = chunk.backend_name;
                    res.accepted_steps = n_steps;
                    res.total_newton_iterations = chunk.total_newton_iterations;
                    for (auto& smp : chunk.samples) {
                        res.samples.push_back(std::move(smp));
                    }
                }
                if (!checkpoint_out_path.empty()) {
                    std::string ckpt_json;
                    if (const auto d = sess.save_checkpoint_json(ckpt_json); !d.ok()) {
                        std::cerr << "checkpoint save error: " << d.message << "\n";
                        return kExitSolverError;
                    }
                    std::ofstream cofs(checkpoint_out_path);
                    if (!cofs) {
                        std::cerr << "error: failed to write checkpoint '" << checkpoint_out_path << "'\n";
                        return kExitUsage;
                    }
                    cofs << ckpt_json;
                }
            } else {
                spice::analysis::TransientOptions opts{};
                opts.max_steps = max_steps;
                opts.step_s = tr->step_s;
                opts.stop_s = tr->stop_s;
                opts.max_step_s = tr->max_step_s;
                opts.method = integration_method;
                opts.startup = tr->uic ? spice::analysis::StartupMode::Uic
                                       : spice::analysis::StartupMode::OperatingPoint;
                opts.adaptive = adaptive;
                opts.soi_contact_lte = soi_contact_lte;
                opts.soi_retry_growth = soi_retry_growth;
                opts.soi_step_control = soi_step_control;
                opts.soi_body_forecast = soi_body_forecast;
                opts.soi_forecast = soi_forecast;
                opts.soi_gear3 = soi_gear3;
                opts.soi_filter = soi_filter;
                opts.soi_recovery = soi_recovery;
                opts.soi_charge_lte = soi_charge_lte;
                opts.soi_pi = soi_pi;
                opts.limit_soi_growth = limit_soi_growth;
                opts.autonomous_soi = autonomous_soi;
                opts.soi_warm_start = soi_warm_start;
                opts.soi_certify = soi_certify;
                opts.reuse_soi_stamps = reuse_soi_stamps;
                opts.bypass_soi_devices = bypass_soi_devices;
                opts.predict_soi_devices = predict_soi_devices;
                opts.soi_local_bypass = local_bypass;
                opts.common = common;
                opts.profile = profile_transient ? &profile : nullptr;
                spice::analysis::TransientSink* sink = arrow ? &*arrow : nullptr;
                if (disabled) sink = &discard;
                const auto d = spice::analysis::run_transient(plan, opts, res, sink);
                if (!d.ok()) {
                    std::cerr << "TRAN error: " << d.message << "\n";
                    return (d.message.find("audit") != std::string::npos) ? kExitAuditError : kExitSolverError;
                }
            }
            json << "    {\"kind\": \"tran\", \"samples\": " << (arrow || disabled ? 1 + res.accepted_steps : res.samples.size())
                 << ", \"accepted_steps\": " << res.accepted_steps
                 << ", \"rejected_steps\": " << res.rejected_steps;
            if (disabled) json << ", \"recording_disabled\": true";
            if (profile_transient) {
                json << ", \"profile\": {\"attempts\":" << profile.attempts
                     << ", \"sampled\":" << profile.sampled << ", \"iterations\":" << res.total_newton_iterations
                     << ", \"charge_retries\":" << res.charge_retries
                     << ", \"voltage_only_retries\":" << res.voltage_only_retries
                     << ", \"osdi_calls\":" << res.osdi_calls
                     << ", \"factorizations\":" << res.solver_stats.numeric_factorizations
                     << ", \"factor_reuses\":" << res.solver_stats.factor_reuses
                     << ", \"final_stamps\":" << res.stamp_reuses
                     << ", \"step_ns\":" << profile.step_ns << ", \"newton_ns\":" << profile.newton_ns
                     << ", \"device_ns\":" << profile.device_ns << ", \"linear_ns\":" << profile.linear_ns
                     << ", \"error_ns\":" << profile.error_ns << ", \"record_ns\":" << profile.record_ns;
                json << ", \"voltage_limits\":[";
                bool comma = false;
                for (std::size_t i = 0; i < res.voltage_limits.size(); ++i) {
                    const auto& row = res.voltage_limits[i];
                    if (!row.kept && !row.retry) continue;
                    if (comma) json << ',';
                    comma = true;
                    json << "{\"index\":" << i << ",\"signal\":\"" << json_escape(plan.signals.at(i).id)
                         << "\",\"kept\":" << row.kept << ",\"retry\":" << row.retry
                         << ",\"close_second\":" << row.close_second << '}';
                }
                json << "]}";
            }
            if (soi_certify) json << ", \"certified_iterates\": " << res.certified_iterates;
            if (soi_warm_start) json << ", \"warm_starts\": " << res.warm_starts
                                     << ", \"warm_fallbacks\": " << res.warm_fallbacks;
            if (arrow) json << ", \"arrow_delivery\": \"" << (arrow->uses_buffers() ? "leased" : "append") << "\"";
            if (btf_order) json << ", \"structural_blocks\": " << res.solver_stats.structural_blocks;
            if (predict_soi_devices || local_bypass) json << ", \"predicted_devices\": " << res.predicted_devices;
            if (bypass_soi_devices) json << ", \"device_bypasses\": " << res.device_bypasses;
            if (soi_contact_lte) json << ", \"soi_contact_lte\": true";
            if (parallel_soi) {
                const auto& batch = plan.parallel_batch->profile();
                json << ", \"parallel_soi_passes\": " << plan.parallel_passes()
                     << ", \"soi_initial_passes\": " << batch.initial_passes
                     << ", \"soi_initial_hits\": " << batch.initial_hits
                     << ", \"soi_split_samples\": " << batch.samples
                     << ", \"soi_split_ns\": " << batch.split_ns
                     << ", \"soi_join_ns\": " << batch.join_ns;
            }
            if (soi_gear3) json << ", \"soi_gear3_steps\": " << res.gear3_steps;
            if (soi_body_forecast) json << ", \"soi_body_forecast\": true";
            if (soi_forecast) json << ", \"soi_forecast\": true";
            if (soi_step_control) json << ", \"soi_step_control\": true";
            if (soi_charge_lte) json << ", \"soi_charge_lte\": true";
            if (soi_filter) json << ", \"soi_filtered_steps\": " << res.filtered_steps;
            if (soi_recovery) json << ", \"soi_recovery_caps\": " << res.recovery_caps;
            if (soi_retry_growth) json << ", \"soi_retry_growth\": true";
            if (subdivisions > 1) json << ", \"csv_subdivisions\": " << subdivisions;
            if (reuse_soi_stamps) json << ", \"stamp_reuses\": " << res.stamp_reuses;
            json << "}";
            if (!raw_out_path.empty()) {
                std::ofstream rofs(raw_out_path);
                if (!rofs) {
                    std::cerr << "error: failed to write RAW output '" << raw_out_path << "'\n";
                    return kExitUsage;
                }
                rofs << spice::analysis::format_spice_raw_ascii(plan, res);
            }
            if (!vcd_out_path.empty()) {
                std::ofstream vofs(vcd_out_path);
                if (!vofs) {
                    std::cerr << "error: failed to write VCD output '" << vcd_out_path << "'\n";
                    return kExitUsage;
                }
                vofs << spice::analysis::format_vcd(plan, res);
            }
            if (!csv_written && !csv_out_path.empty()) {
                binary_csv = subdivisions == 1;
#ifdef _WIN32
                const char* row_end = binary_csv ? "\r\n" : "\n";
#else
                const char* row_end = "\n";
#endif
                csv << "time_s";
                for (const auto& sig : plan.signals) csv << "," << sig.id;
                csv << row_end;
                if (subdivisions > 1) {
                    // The CSV stream is buffered until success. Bound the extra
                    // rows and use round-trip times for closely spaced knots.
                    constexpr std::size_t max_cells = 10'000'000;
                    if (res.samples.size() > max_cells / subdivisions / (1 + plan.signals.size())) {
                        std::cerr << "error: subdivided CSV exceeds output budget\n";
                        return kExitUsage;
                    }
                    csv << std::setprecision(17);
                }
                const auto corners = subdivisions > 1 ? plan.collect_breakpoints(0, tr->stop_s) : std::vector<double>{};
                auto corner = [&](double t) {
                    const auto eps = tr->stop_s * 1e-12;
                    const auto it = std::lower_bound(corners.begin(), corners.end(), t - eps);
                    return it != corners.end() && *it <= t + eps;
                };
                std::vector<spice::analysis::OutputSegment> segments;
                for (std::size_t i = 0; i < res.samples.size(); ++i) {
                    const auto& s = res.samples[i];
                    if (binary_csv) {
                        // General format preserves the 15 significant digit contract.
                        auto number = [&](double value) {
                            char buf[64];
                            const auto result = std::to_chars(buf, buf + sizeof buf, value,
                                                              std::chars_format::general, 15);
                            if (result.ec != std::errc{}) return false;
                            csv.write(buf, result.ptr - buf);
                            return true;
                        };
                        if (!number(s.time_s)) return kExitUsage;
                        for (double v : s.values) {
                            csv.put(',');
                            if (!number(v)) return kExitUsage;
                        }
                        csv << row_end;
                        continue;
                    }
                    csv << s.time_s;
                    for (double v : s.values) csv << "," << v;
                    csv << "\n";
                    if (i + 1 == res.samples.size()) continue;
                    const double end = res.samples[i + 1].time_s;
                    const bool left = corner(s.time_s), right = corner(end);
                    segments.clear();
                    for (std::size_t col = 0; col < s.values.size(); ++col)
                        segments.push_back(spice::analysis::output_segment(res, i, col, left, right));
                    double prior = s.time_s;
                    for (unsigned part = 1; part < subdivisions; ++part) {
                        const double u = static_cast<double>(part) / subdivisions;
                        const double t = std::lerp(s.time_s, end, u);
                        if (!(prior < t && t < end)) {
                            std::cerr << "error: insufficient time resolution for CSV subdivision\n";
                            return kExitUsage;
                        }
                        csv << t;
                        for (const auto& segment : segments) csv << "," << segment.at(u);
                        csv << "\n";
                        prior = t;
                    }
                }
                csv_written = true;
            }
            last_tran = std::move(res);
        } else if (const auto* tf = std::get_if<spice::parser::TfCommand>(&acmd)) {
            spice::analysis::TfOptions opts{};
            opts.out_p = tf->out_p;
            opts.out_n = tf->out_n;
            opts.input_source_id = tf->input_source_id;
            opts.common = common;
            spice::analysis::TfResult res;
            if (auto d = spice::analysis::run_tf(plan, opts, res); !d.ok()) {
                std::cerr << "TF error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"tf\", \"gain\": " << res.transfer_gain
                 << ", \"rin\": " << res.input_resistance
                 << ", \"rout\": " << res.output_resistance << "}";
        } else if (const auto* ns = std::get_if<spice::parser::NoiseCommand>(&acmd)) {
            spice::analysis::NoiseOptions opts{};
            opts.out_p = ns->out_p;
            opts.out_n = ns->out_n;
            opts.input_source_id = ns->input_source_id;
            opts.frequencies_hz = ns->frequencies_hz;
            opts.temperature_k = temp_k;
            opts.common = common;
            spice::analysis::NoiseResult res;
            if (auto d = spice::analysis::run_noise(plan, opts, res); !d.ok()) {
                std::cerr << "NOISE error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"noise\", \"points\": " << res.points.size()
                 << ", \"onoise_rms\": " << res.integrated_onoise_vrms
                 << ", \"inoise_rms\": " << res.integrated_inoise_vrms
                 << ", \"input_unit\": \"" << (res.voltage_input ? "V" : "A")
                 << "\", \"spectrum\": [";
            const bool write_csv = !csv_written && !csv_out_path.empty();
            if (write_csv) {
                csv << "freq_hz,onoise_v_per_sqrt_hz," << res.input_column() << ",transfer_gain_mag\n";
                csv_written = true;
            }
            for (const auto& pt : res.points) {
                if (write_csv) {
                    csv << pt.frequency_hz << ',' << pt.onoise_v_per_sqrt_hz << ','
                        << pt.inoise_v_per_sqrt_hz << ',' << pt.transfer_gain_mag << '\n';
                }
                if (&pt != &res.points.front()) json << ',';
                json << "{\"freq_hz\":" << pt.frequency_hz
                     << ",\"onoise_v_per_sqrt_hz\":" << pt.onoise_v_per_sqrt_hz
                     << ",\"" << res.input_column() << "\":" << pt.inoise_v_per_sqrt_hz
                     << ",\"transfer_gain_mag\":" << pt.transfer_gain_mag << ",\"contributions\":[";
                for (const auto& src : pt.contributions) {
                    if (&src != &pt.contributions.front()) json << ',';
                    json << "{\"element\":\"" << json_escape(src.element_id)
                         << "\",\"mechanism\":\"" << json_escape(src.mechanism)
                         << "\",\"output_psd_v2_per_hz\":" << src.output_psd_v2_per_hz << '}';
                }
                json << "]}";
            }
            json << "]}";
        } else if (const auto* sn = std::get_if<spice::parser::SensCommand>(&acmd)) {
            spice::analysis::SensOptions opts{};
            opts.out_p = sn->out_p;
            opts.out_n = sn->out_n;
            opts.common = common;
            spice::analysis::SensResult res;
            if (auto d = spice::analysis::run_sens(plan, opts, res); !d.ok()) {
                std::cerr << "SENS error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"sens\", \"nominal_v\": " << res.nominal_output_volts
                 << ", \"entries\": " << res.entries.size() << "}";
        } else if (const auto* dm = std::get_if<spice::parser::DcMatchCommand>(&acmd)) {
            spice::analysis::DcMatchOptions opts{};
            opts.out_p = dm->out_p;
            opts.out_n = dm->out_n;
            opts.common = common;
            for (const auto& elem : deck.circuit.elements) {
                if (const auto* r = std::get_if<spice::core::ResistorSpec>(&elem)) {
                    opts.mismatches.push_back(spice::analysis::ElementTolerance{
                        r->id, dm->resistor_rel_sigma, spice::analysis::ToleranceDistribution::Gaussian});
                }
            }
            spice::analysis::DcMatchResult res;
            if (auto d = spice::analysis::run_dcmatch(plan, opts, res); !d.ok()) {
                std::cerr << "DCMATCH error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"dcmatch\", \"nominal_v\": " << res.nominal_output_volts
                 << ", \"sigma_v\": " << res.total_sigma_volts << "}";
        } else if (const auto* sp = std::get_if<spice::parser::SpCommand>(&acmd)) {
            spice::analysis::SpOptions opts{};
            opts.frequencies_hz = sp->frequencies_hz;
            opts.common = common;
            for (const auto& pt : sp->ports) {
                opts.ports.push_back(spice::analysis::PortSpec{pt.p, pt.n, pt.z0_ohms});
            }
            spice::analysis::SpResult res;
            if (auto d = spice::analysis::run_sp(plan, opts, res); !d.ok()) {
                std::cerr << "SP error: " << d.message << "\n";
                return kExitSolverError;
            }
            if (!touchstone_out_path.empty()) {
                std::ofstream tofs(touchstone_out_path);
                if (!tofs) {
                    std::cerr << "error: failed to write Touchstone output '" << touchstone_out_path << "'\n";
                    return kExitUsage;
                }
                tofs << spice::analysis::format_touchstone(res);
            }
            json << "    {\"kind\": \"sp\", \"ports\": " << res.port_count
                 << ", \"points\": " << res.points.size() << "}";
        } else if (const auto* stb = std::get_if<spice::parser::StbCommand>(&acmd)) {
            spice::analysis::StbOptions opts{};
            opts.probe_source_id = stb->probe_source_id;
            opts.frequencies_hz = stb->frequencies_hz;
            opts.common = common;
            spice::analysis::StbResult res;
            if (auto d = spice::analysis::run_stb(plan, opts, res); !d.ok()) {
                std::cerr << "STB error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"stb\", \"points\": " << res.points.size();
            if (res.phase_margin_deg.has_value()) json << ", \"phase_margin_deg\": " << *res.phase_margin_deg;
            if (res.gain_margin_db.has_value()) json << ", \"gain_margin_db\": " << *res.gain_margin_db;
            json << "}";
        } else if (const auto* pz = std::get_if<spice::parser::PzCommand>(&acmd)) {
            spice::analysis::PzOptions opts{};
            opts.out_p = pz->out_p;
            opts.out_n = pz->out_n;
            if (pz->current_input) {
                opts.current_port.emplace(pz->in_p, pz->in_n);
            } else {
                opts.input_source_id = find_pz_input_source(plan.circuit, pz->in_p, pz->in_n);
                if (opts.input_source_id.empty()) {
                    std::cerr << "PZ error: voltage input requires a matching voltage source\n";
                    return kExitSolverError;
                }
            }
            opts.common = common;
            spice::analysis::PzResult res;
            if (auto d = spice::analysis::run_pz(plan, opts, res); !d.ok()) {
                std::cerr << "PZ error: " << d.message << "\n";
                return kExitSolverError;
            }
            if (!pz->compute_poles) res.poles_rad_per_s.clear();
            if (!pz->compute_zeros) res.zeros_rad_per_s.clear();
            json << "    {\"kind\": \"pz\", \"poles\": " << res.poles_rad_per_s.size()
                 << ", \"zeros\": " << res.zeros_rad_per_s.size();
            // Preserve the count fields. Each ordered pair is [real, imaginary] in rad/s.
            const auto roots = [&](const char* key, const auto& values) {
                json << ", \"" << key << "\": [";
                for (std::size_t i = 0; i < values.size(); ++i) {
                    if (i) json << ", ";
                    json << "[" << values[i].real() << "," << values[i].imag() << "]";
                }
                json << "]";
            };
            roots("poles_rad_per_s", res.poles_rad_per_s);
            roots("zeros_rad_per_s", res.zeros_rad_per_s);
            json << "}";
        } else if (const auto* four = std::get_if<spice::parser::FourCommand>(&acmd)) {
            if (!last_tran.has_value()) {
                std::cerr << "FOUR error: .FOUR requires a .TRAN analysis in the deck\n";
                return kExitParseOrValidate;
            }
            auto run_four_sig = [&](const std::string& sig_expr, spice::analysis::FourierResult& out_res) -> spice::core::Diagnostic {
                if (const auto sig_idx = find_signal_index(plan, sig_expr); sig_idx.has_value()) {
                    return spice::analysis::compute_fourier(*last_tran, *sig_idx, four->fundamental_hz, four->harmonics, out_res);
                }
                /* Support differential voltage v(a,b) by synthesizing a temporary single-signal transient series */
                if (sig_expr.size() > 4u && sig_expr.rfind("v(", 0) == 0 && sig_expr.back() == ')') {
                    const std::string inner = sig_expr.substr(2u, sig_expr.size() - 3u);
                    const std::size_t comma = inner.find(',');
                    if (comma != std::string::npos) {
                        const auto idx_a = find_signal_index(plan, "v(" + inner.substr(0, comma) + ")");
                        const auto idx_b = find_signal_index(plan, "v(" + inner.substr(comma + 1u) + ")");
                        if (idx_a.has_value() || idx_b.has_value()) {
                            spice::analysis::TransientResult synth = *last_tran;
                            for (auto& pt : synth.samples) {
                                const double va = idx_a.has_value() ? pt.values[*idx_a] : 0.0;
                                const double vb = idx_b.has_value() ? pt.values[*idx_b] : 0.0;
                                pt.values[0] = va - vb;
                            }
                            return spice::analysis::compute_fourier(synth, 0u, four->fundamental_hz, four->harmonics, out_res);
                        }
                    }
                }
                return spice::core::Diagnostic::error(
                    spice::core::StatusCode::InvalidArgument, "unknown signal '" + sig_expr + "'");
            };
            spice::analysis::FourierResult res;
            if (auto d = run_four_sig(four->signal_id, res); !d.ok()) {
                std::cerr << "FOUR error: " << d.message << "\n";
                return kExitParseOrValidate;
            }
            for (const auto& extra_sig : four->extra_signals) {
                spice::analysis::FourierResult extra_res;
                if (auto d = run_four_sig(extra_sig, extra_res); !d.ok()) {
                    std::cerr << "FOUR error: " << d.message << "\n";
                    return kExitParseOrValidate;
                }
            }
            json << "    {\"kind\": \"four\", \"dc\": " << res.dc_component
                 << ", \"thd_percent\": " << res.thd_percent << "}";
        } else if (const auto* disto = std::get_if<spice::parser::DistoCommand>(&acmd)) {
            spice::analysis::AcOptions opts{};
            opts.frequencies_hz = disto->frequencies_hz;
            opts.common = common;
            spice::analysis::AcResult res;
            if (auto d = spice::analysis::run_ac(plan, opts, res); !d.ok()) {
                std::cerr << "DISTO error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"disto\", \"points\": " << res.points.size()
                 << ", \"two_tone\": " << (disto->f2_over_f1.has_value() ? "true" : "false") << "}";
        } else if (const auto* fft = std::get_if<spice::parser::FftCommand>(&acmd)) {
            if (!last_tran.has_value()) {
                std::cerr << "FFT error: .FFT requires a .TRAN analysis in the deck\n";
                return kExitParseOrValidate;
            }
            const auto sig_idx = find_signal_index(plan, fft->signal_id);
            if (!sig_idx.has_value()) {
                std::cerr << "FFT error: unknown signal '" << fft->signal_id << "'\n";
                return kExitParseOrValidate;
            }
            spice::analysis::FftResult res;
            if (auto d = spice::analysis::compute_fft(*last_tran, *sig_idx, fft->n_points, true, res); !d.ok()) {
                std::cerr << "FFT error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"fft\", \"bins\": " << res.frequencies_hz.size() << "}";
        } else if (const auto* mc = std::get_if<spice::parser::McCommand>(&acmd)) {
            spice::analysis::MonteCarloOptions opts{};
            opts.trials = mc->runs;
            opts.seed = mc->seed;
            opts.common = common;
            for (const auto& elem : deck.circuit.elements) {
                if (const auto* r = std::get_if<spice::core::ResistorSpec>(&elem)) {
                    opts.tolerances.push_back(spice::analysis::ElementTolerance{
                        r->id, mc->resistor_rel_sigma, spice::analysis::ToleranceDistribution::Gaussian});
                }
            }
            spice::analysis::MonteCarloResult res;
            if (auto d = spice::analysis::run_monte_carlo_op(deck.circuit, opts, res); !d.ok()) {
                std::cerr << "MC error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"mc\", \"trials\": " << res.completed_trials
                 << ", \"seed\": " << res.seed << "}";
        } else if (const auto* hb = std::get_if<spice::parser::HbCommand>(&acmd)) {
            spice::analysis::HbOptions opts{};
            opts.fundamental_hz = hb->fundamental_hz;
            opts.harmonics = hb->harmonics;
            opts.common = common;
            spice::analysis::HbResult res;
            if (auto d = spice::analysis::run_hb(plan, opts, res); !d.ok()) {
                std::cerr << "HB error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"hb\", \"fundamental_hz\": " << res.fundamental_hz
                 << ", \"harmonics\": " << res.harmonics
                 << ", \"iterations\": " << res.iterations << "}";
            last_hb = std::move(res);
        } else if (const auto* pss = std::get_if<spice::parser::PssCommand>(&acmd)) {
            spice::analysis::PssOptions opts{};
            opts.fundamental_hz = pss->fundamental_hz;
            opts.steps_per_period = pss->steps_per_period;
            opts.method = integration_method;
            opts.common = common;
            spice::analysis::PssResult res;
            if (auto d = spice::analysis::run_pss(plan, opts, res); !d.ok()) {
                std::cerr << "PSS error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"pss\", \"fundamental_hz\": " << res.fundamental_hz
                 << ", \"iterations\": " << res.shooting_iterations
                 << ", \"periodicity_error\": " << res.periodicity_error << "}";
        } else if (const auto* pac = std::get_if<spice::parser::PacCommand>(&acmd)) {
            if (!last_hb.has_value()) {
                std::cerr << "PAC error: .PAC requires a preceding .HB analysis in the deck\n";
                return kExitParseOrValidate;
            }
            spice::analysis::PacOptions opts{};
            opts.small_signal_freq_hz = pac->small_signal_freq_hz;
            opts.input_source_id = pac->input_source_id;
            opts.common = common;
            spice::analysis::PacResult res;
            if (auto d = spice::analysis::run_pac(plan, *last_hb, opts, res); !d.ok()) {
                std::cerr << "PAC error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"pac\", \"sidebands\": " << res.sidebands.size() << "}";
        } else if (const auto* pxf = std::get_if<spice::parser::PxfCommand>(&acmd)) {
            if (!last_hb.has_value()) {
                std::cerr << "PXF error: .PXF requires a preceding .HB analysis in the deck\n";
                return kExitParseOrValidate;
            }
            spice::analysis::PxfOptions opts{};
            opts.small_signal_freq_hz = pxf->small_signal_freq_hz;
            opts.out_p = pxf->out_p;
            opts.out_n = pxf->out_n;
            opts.output_sideband = pxf->output_sideband;
            opts.common = common;
            spice::analysis::PxfResult res;
            if (auto d = spice::analysis::run_pxf(plan, *last_hb, opts, res); !d.ok()) {
                std::cerr << "PXF error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"pxf\", \"output_freq_hz\": " << res.output_frequency_hz
                 << ", \"transfers\": " << res.transfers.size() << "}";
        } else if (const auto* pn = std::get_if<spice::parser::PnoiseCommand>(&acmd)) {
            if (!last_hb.has_value()) {
                std::cerr << "PNOISE error: .PNOISE requires a preceding .HB analysis in the deck\n";
                return kExitParseOrValidate;
            }
            spice::analysis::PnoiseOptions opts{};
            opts.small_signal_freq_hz = pn->small_signal_freq_hz;
            opts.out_p = pn->out_p;
            opts.out_n = pn->out_n;
            opts.output_sideband = pn->output_sideband;
            opts.temperature_k = temp_k;
            opts.common = common;
            spice::analysis::PnoiseResult res;
            if (auto d = spice::analysis::run_pnoise(plan, *last_hb, opts, res); !d.ok()) {
                std::cerr << "PNOISE error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"pnoise\", \"onoise_v_per_sqrt_hz\": " << res.onoise_v_per_sqrt_hz << "}";
        }
        if (checks) {
            try {
                // Bind only the just-completed analysis. A prior OP is not
                // a substitute for missing DC points or an imaginary component.
                std::unordered_map<std::string, std::vector<double>> columns;
                auto append = [&](const auto& row) {
                    if (row.size() != plan.signals.size()) throw std::runtime_error("plot shape mismatch");
                    for (std::size_t i = 0; i < row.size(); ++i) {
                        if (std::imag(row[i]) != 0 || !std::isfinite(std::real(row[i])))
                            throw std::runtime_error("control checks require real finite signals");
                        columns[to_lower_str(plan.signals[i].id)].push_back(std::real(row[i]));
                    }
                };
                if (std::holds_alternative<spice::parser::OpCommand>(acmd)) append(last_op->values);
                else if (std::holds_alternative<spice::parser::AcCommand>(acmd)) {
                    for (const auto& point : last_ac->points) {
                        columns["frequency"].push_back(point.frequency_hz);
                        append(point.values);
                        // The control dialect rejects complex plots. Still retain the
                        // measured quadrature for every AC probe in exported evidence.
                        for (std::size_t i = 0; i < point.values.size(); ++i)
                            columns[to_lower_str(plan.signals[i].id) + "_im"].push_back(point.values[i].imag());
                    }
                } else if (const auto* sweep = std::get_if<spice::parser::DcCommand>(&acmd)) {
                    if (sweep->source2_id) throw std::runtime_error("nested control sweep unsupported");
                    const auto axis = sweep->kind == spice::parser::DcSweepKind::Temp ? "temp-sweep" : "sweep";
                    for (const auto& point : last_dc->points) {
                        columns[axis].push_back(point.sweep_value);
                        append(point.values);
                    }
                } else throw std::runtime_error("unsupported control plot");
                if (aidx) plot_json << ", ";
                plot_json << "{";
                bool first_column = true;
                for (const auto& [key, samples] : columns) {
                    if (!first_column) plot_json << ", ";
                    first_column = false;
                    plot_json << "\"" << json_escape(key) << "\":[";
                    for (std::size_t k = 0; k < samples.size(); ++k) {
                        if (k) plot_json << ",";
                        plot_json << samples[k];
                    }
                    plot_json << "]";
                }
                plot_json << "}";
                // A TEMP/PARAM sweep elaborates a different circuit at each point.
                // Never report the unswept parameter as a constant across it.
                const auto* dc = std::get_if<spice::parser::DcCommand>(&acmd);
                checks->consume(aidx, std::move(columns), !dc ||
                    (dc->kind != spice::parser::DcSweepKind::Temp && dc->kind != spice::parser::DcSweepKind::Param));
            } catch (const std::exception& e) {
                std::cerr << "control error: " << e.what() << "\n";
                return kExitVerifyFail;
            }
        }
    }

    json << "\n  ]";
    if (checks) {
        json << ",\n  \"control_plots\": [" << plot_json.str() << "]";
        checks->publish(json);
    }

    /* Evaluate .MEAS declarative measurements if present (full RSpice parity). */
    if (!deck.measurements.empty()) {
        json << ",\n  \"measurements\": {";
        bool first_m = true;
        std::unordered_map<std::string, double> meas_results;

        auto make_node_resolver = [&]() {
            return [&](const std::string& nm, std::int32_t& out_u) -> bool {
                const std::string low = to_lower_str(nm);
                if (low == "0" || low == "gnd") {
                    out_u = -1;
                    return true;
                }
                const auto idx = find_signal_index(plan, "v(" + low + ")");
                if (!idx.has_value()) return false;
                out_u = static_cast<std::int32_t>(*idx);
                return true;
            };
        };
        auto make_branch_resolver = [&]() {
            return [&](const std::string& br, std::uint32_t& out_u) -> bool {
                const auto idx = find_signal_index(plan, "i(" + to_lower_str(br) + ")");
                if (!idx.has_value()) return false;
                out_u = static_cast<std::uint32_t>(*idx);
                return true;
            };
        };

        auto eval_real_expr_at = [&](const std::string& expr_str, const std::vector<double>& vals, double t_s,
                                     double& out_val) -> bool {
            if (const auto idx = find_signal_index(plan, expr_str); idx.has_value()) {
                out_val = vals[*idx];
                return true;
            }
            spice::devices::CompiledExpr ce;
            if (!spice::devices::CompiledExpr::compile(expr_str, make_node_resolver(), make_branch_resolver(), ce).ok()) {
                return false;
            }
            spice::devices::ExprEvalResult er;
            if (!ce.evaluate(vals, t_s, er, deck.options.temperature_c).ok()) return false;
            out_val = er.value;
            return true;
        };

        auto parse_ac_accessor = [&](const std::string& raw, std::string& mode, std::size_t& sig_idx) -> bool {
            const std::string s = to_lower_str(raw);
            auto try_prefix = [&](const std::string& pfx, const std::string& m, bool bare_node) -> bool {
                if (s.size() > pfx.size() + 2u && s.rfind(pfx + "(", 0) == 0 && s.back() == ')') {
                    const std::string inner = s.substr(pfx.size() + 1u, s.size() - pfx.size() - 2u);
                    const std::string lookup = bare_node ? ("v(" + inner + ")") : inner;
                    if (const auto idx = find_signal_index(plan, lookup); idx.has_value()) {
                        mode = m;
                        sig_idx = *idx;
                        return true;
                    }
                }
                return false;
            };
            if (try_prefix("vdb", "db", true) || try_prefix("db", "db", false)) return true;
            if (try_prefix("vm", "mag", true) || try_prefix("mag", "mag", false)) return true;
            if (try_prefix("vp", "ph", true) || try_prefix("ph", "ph", false) || try_prefix("phase", "ph", false)) return true;
            if (try_prefix("vr", "re", true) || try_prefix("re", "re", false) || try_prefix("real", "re", false)) return true;
            if (try_prefix("vi", "im", true) || try_prefix("im", "im", false) || try_prefix("imag", "im", false)) return true;
            if (const auto idx = find_signal_index(plan, s); idx.has_value()) {
                mode = "mag";
                sig_idx = *idx;
                return true;
            }
            return false;
        };

        auto extract_series = [&](const std::string& domain, const std::string& sig_name,
                                  std::vector<double>& xs, std::vector<double>& ys) -> bool {
            xs.clear();
            ys.clear();
            if (domain == "ac" && last_ac.has_value()) {
                std::string ac_mode;
                std::size_t sig_idx = 0u;
                if (!parse_ac_accessor(sig_name, ac_mode, sig_idx)) return false;
                xs.reserve(last_ac->points.size());
                ys.reserve(last_ac->points.size());
                constexpr double kRadToDeg = 180.0 / 3.14159265358979323846;
                for (const auto& p : last_ac->points) {
                    const auto z = p.values[sig_idx];
                    xs.push_back(p.frequency_hz);
                    if (ac_mode == "db") {
                        ys.push_back(20.0 * std::log10(std::max(1.0e-30, std::abs(z))));
                    } else if (ac_mode == "ph") {
                        ys.push_back(std::atan2(z.imag(), z.real()) * kRadToDeg);
                    } else if (ac_mode == "re") {
                        ys.push_back(z.real());
                    } else if (ac_mode == "im") {
                        ys.push_back(z.imag());
                    } else {
                        ys.push_back(std::abs(z));
                    }
                }
                return !xs.empty();
            }

            const auto direct_idx = find_signal_index(plan, sig_name);
            spice::devices::CompiledExpr ce;
            const bool use_expr = !direct_idx.has_value();
            if (use_expr) {
                if (!spice::devices::CompiledExpr::compile(sig_name, make_node_resolver(), make_branch_resolver(), ce).ok()) {
                    return false;
                }
            }
            if (domain == "tran" && last_tran.has_value()) {
                xs.reserve(last_tran->samples.size());
                ys.reserve(last_tran->samples.size());
                spice::devices::ExprEvalResult er;
                for (const auto& s : last_tran->samples) {
                    xs.push_back(s.time_s);
                    if (!use_expr) {
                        ys.push_back(s.values[*direct_idx]);
                    } else {
                        if (!ce.evaluate(s.values, s.time_s, er, deck.options.temperature_c).ok()) return false;
                        ys.push_back(er.value);
                    }
                }
                return !xs.empty();
            }
            if (domain == "dc" && last_dc.has_value()) {
                xs.reserve(last_dc->points.size());
                ys.reserve(last_dc->points.size());
                spice::devices::ExprEvalResult er;
                for (const auto& p : last_dc->points) {
                    xs.push_back(p.sweep_value);
                    if (!use_expr) {
                        ys.push_back(p.values[*direct_idx]);
                    } else {
                        if (!ce.evaluate(p.values, 0.0, er, deck.options.temperature_c).ok()) return false;
                        ys.push_back(er.value);
                    }
                }
                return !xs.empty();
            }
            return false;
        };

        auto interp_or_deriv = [](const std::vector<double>& xs, const std::vector<double>& ys,
                                  double target_x, bool is_deriv) -> double {
            if (xs.size() == 1u) return is_deriv ? 0.0 : ys.front();
            std::size_t idx = 1u;
            while (idx + 1u < xs.size() && xs[idx] < target_x) ++idx;
            const double dx = xs[idx] - xs[idx - 1u];
            const double dy = ys[idx] - ys[idx - 1u];
            if (is_deriv) return (std::abs(dx) > 0.0) ? (dy / dx) : 0.0;
            const double frac = (std::abs(dx) > 0.0) ? std::clamp((target_x - xs[idx - 1u]) / dx, 0.0, 1.0) : 0.0;
            return ys[idx - 1u] + frac * dy;
        };

        auto merge_min_x = [](std::optional<double> a, std::optional<double> b) -> std::optional<double> {
            if (a.has_value() && b.has_value()) return std::max(*a, *b);
            return a.has_value() ? a : b;
        };

        auto find_crossing = [](const std::vector<double>& xs, const std::vector<double>& ys,
                                double target, const std::string& edge_mode, int occ,
                                std::optional<double> from_x, std::optional<double> to_x) -> std::optional<double> {
            std::optional<double> last_hit;
            int count = 0;
            for (std::size_t i = 1; i < xs.size(); ++i) {
                if (from_x.has_value() && xs[i] < *from_x) continue;
                if (to_x.has_value() && xs[i - 1] > *to_x) break;
                const double y0 = ys[i - 1] - target;
                const double y1 = ys[i] - target;
                const bool rising = (y0 <= 0.0 && y1 > 0.0) || (y0 < 0.0 && y1 >= 0.0);
                const bool falling = (y0 >= 0.0 && y1 < 0.0) || (y0 > 0.0 && y1 <= 0.0);
                const bool matched = (edge_mode == "rise") ? rising
                                   : (edge_mode == "fall") ? falling
                                                           : (rising || falling);
                if (!matched) continue;
                const double dy = ys[i] - ys[i - 1];
                const double frac = (std::abs(dy) > 0.0) ? ((target - ys[i - 1]) / dy) : 0.0;
                const double x_cross = xs[i - 1] + std::clamp(frac, 0.0, 1.0) * (xs[i] - xs[i - 1]);
                if (from_x.has_value() && x_cross < *from_x) continue;
                if (to_x.has_value() && x_cross > *to_x) continue;
                ++count;
                last_hit = x_cross;
                if (occ > 0 && count == occ) return x_cross;
            }
            return (occ < 0) ? last_hit : std::nullopt;
        };

        auto eval_param_expr = [&](const std::string& raw_expr) -> std::optional<double> {
            /* Substitute previously computed .MEAS names (case-insensitive) and evaluate via CompiledExpr. */
            std::string expr;
            expr.reserve(raw_expr.size() + 32u);
            for (std::size_t i = 0; i < raw_expr.size();) {
                const bool prev_id = (i > 0u) && (std::isalnum(static_cast<unsigned char>(raw_expr[i - 1u])) ||
                                                  raw_expr[i - 1u] == '_' || raw_expr[i - 1u] == '.');
                if (!prev_id && (std::isalpha(static_cast<unsigned char>(raw_expr[i])) || raw_expr[i] == '_')) {
                    std::size_t j = i + 1u;
                    while (j < raw_expr.size() &&
                           (std::isalnum(static_cast<unsigned char>(raw_expr[j])) || raw_expr[j] == '_')) {
                        ++j;
                    }
                    const std::string ident = raw_expr.substr(i, j - i);
                    const auto it = meas_results.find(to_lower_str(ident));
                    if (it != meas_results.end()) {
                        std::ostringstream oss;
                        oss << std::setprecision(17) << "(" << it->second << ")";
                        expr += oss.str();
                        i = j;
                        continue;
                    }
                    expr += ident;
                    i = j;
                    continue;
                }
                expr.push_back(raw_expr[i++]);
            }
            spice::devices::CompiledExpr ce;
            const auto no_node = [](const std::string&, std::int32_t&) { return false; };
            const auto no_br = [](const std::string&, std::uint32_t&) { return false; };
            if (!spice::devices::CompiledExpr::compile(expr, no_node, no_br, ce).ok()) return std::nullopt;
            spice::devices::ExprEvalResult er;
            if (!ce.evaluate({}, 0.0, er).ok()) return std::nullopt;
            return er.value;
        };

        for (const auto& m : deck.measurements) {
            std::optional<double> val;

            if (m.func == "param") {
                val = eval_param_expr(m.signal);
            } else if (m.func == "trig_targ") {
                std::vector<double> xs1, ys1, xs2, ys2;
                if (m.target_val.has_value() && m.targ_val.has_value() &&
                    extract_series(m.domain, m.signal, xs1, ys1) &&
                    extract_series(m.domain, m.targ_signal, xs2, ys2)) {
                    const auto t1 = find_crossing(
                        xs1, ys1, *m.target_val, m.edge_mode, m.edge_occurrence, merge_min_x(m.from_x, m.td_x), m.to_x);
                    const auto t2 = find_crossing(
                        xs2, ys2, *m.targ_val, m.targ_edge_mode, m.targ_edge_occurrence,
                        merge_min_x(m.from_x, m.targ_td_x), m.to_x);
                    if (t1.has_value() && t2.has_value()) val = *t2 - *t1;
                }
            } else if ((m.func == "find_when" || m.func == "deriv_when") && m.target_val.has_value()) {
                std::vector<double> c_xs, c_ys, t_xs, t_ys;
                if (extract_series(m.domain, m.when_signal, c_xs, c_ys) &&
                    extract_series(m.domain, m.signal, t_xs, t_ys)) {
                    const auto x_cross = find_crossing(
                        c_xs, c_ys, *m.target_val, m.edge_mode, m.edge_occurrence, merge_min_x(m.from_x, m.td_x), m.to_x);
                    if (x_cross.has_value()) {
                        val = interp_or_deriv(t_xs, t_ys, *x_cross, m.func == "deriv_when");
                    }
                }
            } else if (m.domain == "op" && last_op.has_value()) {
                double op_v = 0.0;
                if (eval_real_expr_at(m.signal, last_op->values, 0.0, op_v)) val = op_v;
            } else {
                std::vector<double> raw_xs, raw_ys;
                if (extract_series(m.domain, m.signal, raw_xs, raw_ys)) {
                    if (m.func == "when" && m.target_val.has_value()) {
                        val = find_crossing(
                            raw_xs, raw_ys, *m.target_val, m.edge_mode, m.edge_occurrence,
                            merge_min_x(m.from_x, m.td_x), m.to_x);
                    } else if ((m.func == "find" || m.func == "deriv") && m.at_x.has_value()) {
                        val = interp_or_deriv(raw_xs, raw_ys, *m.at_x, m.func == "deriv");
                    } else {
                        /* Apply optional [FROM, TO] windowing. */
                        std::vector<double> xs, ys;
                        for (std::size_t i = 0; i < raw_xs.size(); ++i) {
                            if (m.from_x.has_value() && raw_xs[i] < *m.from_x) continue;
                            if (m.to_x.has_value() && raw_xs[i] > *m.to_x) continue;
                            xs.push_back(raw_xs[i]);
                            ys.push_back(raw_ys[i]);
                        }
                        if (!ys.empty()) {
                            if (m.func == "max") {
                                val = *std::max_element(ys.begin(), ys.end());
                            } else if (m.func == "min") {
                                val = *std::min_element(ys.begin(), ys.end());
                            } else if (m.func == "pp") {
                                const auto [mn, mx] = std::minmax_element(ys.begin(), ys.end());
                                val = *mx - *mn;
                            } else if (m.func == "integ" || m.func == "avg" || m.func == "rms") {
                                double integ = 0.0;
                                double integ_sq = 0.0;
                                for (std::size_t i = 1; i < xs.size(); ++i) {
                                    const double dt = xs[i] - xs[i - 1u];
                                    integ += 0.5 * (ys[i - 1u] + ys[i]) * dt;
                                    integ_sq += 0.5 * (ys[i - 1u] * ys[i - 1u] + ys[i] * ys[i]) * dt;
                                }
                                const double span = xs.back() - xs.front();
                                if (m.func == "integ") {
                                    val = integ;
                                } else if (m.func == "avg") {
                                    if (span > 0.0) {
                                        val = integ / span;
                                    } else {
                                        double sum = 0.0;
                                        for (double y : ys) sum += y;
                                        val = sum / static_cast<double>(ys.size());
                                    }
                                } else if (m.func == "rms") {
                                    if (span > 0.0) {
                                        val = std::sqrt(std::max(0.0, integ_sq / span));
                                    } else {
                                        double sum2 = 0.0;
                                        for (double y : ys) sum2 += y * y;
                                        val = std::sqrt(sum2 / static_cast<double>(ys.size()));
                                    }
                                }
                            }
                        }
                    }
                }
            }

            if (val.has_value()) {
                meas_results[to_lower_str(m.name)] = *val;
                if (!first_m) json << ", ";
                json << "\"" << json_escape(m.name) << "\": " << *val;
                first_m = false;
            }
        }
        json << "}";
    }
    if (!deck.steps.empty()) {
        const auto& st = deck.steps.front();
        std::vector<double> step_vals;
        if (auto d = spice::parser::expand_step_values(st, step_vals); !d.ok()) {
            std::cerr << "STEP error: " << d.message << "\n";
            return kExitParseOrValidate;
        }
        json << ",\n  \"step_target\": \"" << json_escape(st.target_name) << "\",\n"
             << "  \"steps\": [\n";
        for (std::size_t si = 0; si < step_vals.size(); ++si) {
            if (si > 0u) json << ",\n";
            spice::parser::ParseOptions step_opts = parse_opts;
            if (st.kind == spice::parser::StepKind::Temp) {
                step_opts.temp_override_c = step_vals[si];
            } else {
                step_opts.param_overrides[st.target_name] = step_vals[si];
            }
            spice::parser::ParsedDeck sdeck;
            if (auto d = spice::parser::parse_spice_deck(text, sdeck, step_opts); !d.ok()) {
                std::cerr << "STEP parse error: " << d.message << "\n";
                return kExitParseOrValidate;
            }
            spice::devices::CompiledPlan splan;
            if (auto d = spice::devices::compile_circuit(sdeck.circuit, splan); !d.ok()) {
                std::cerr << "STEP compile error: " << d.message << "\n";
                return kExitParseOrValidate;
            }
            spice::analysis::AnalysisCommonOptions scommon = common;
            scommon.temperature_k = sdeck.options.temperature_c + 273.15;
            spice::analysis::OpResult sop;
            if (auto d = spice::analysis::run_op(splan, scommon, sop); !d.ok()) {
                std::cerr << "STEP OP error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"value\": " << step_vals[si] << ", \"op_values\": [";
            for (std::size_t k = 0; k < sop.values.size(); ++k) {
                if (k > 0u) json << ", ";
                json << sop.values[k];
            }
            json << "]}";
        }
        json << "\n  ]";
    }
    if (!deck.alter_decks.empty()) {
        json << ",\n  \"alter_scenarios\": [\n";
        for (std::size_t ai = 0; ai < deck.alter_decks.size(); ++ai) {
            if (ai > 0u) json << ",\n";
            const auto& ad = deck.alter_decks[ai];
            spice::devices::CompiledPlan aplan;
            if (auto d = spice::devices::compile_circuit(ad.circuit, aplan); !d.ok()) {
                std::cerr << "ALTER '" << ad.title << "' compile error: " << d.message << "\n";
                return kExitParseOrValidate;
            }
            spice::analysis::AnalysisCommonOptions acommon = common;
            acommon.temperature_k = ad.options.temperature_c + 273.15;
            spice::analysis::OpResult aop;
            if (auto d = spice::analysis::run_op(aplan, acommon, aop); !d.ok()) {
                std::cerr << "ALTER '" << ad.title << "' OP error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"title\": \"" << json_escape(ad.title)
                 << "\", \"temperature_c\": " << ad.options.temperature_c
                 << ", \"signals\": [";
            for (std::size_t k = 0; k < aplan.signals.size(); ++k) {
                if (k > 0u) json << ", ";
                json << "\"" << json_escape(aplan.signals[k].id) << "\"";
            }
            json << "], \"op_values\": [";
            for (std::size_t k = 0; k < aop.values.size(); ++k) {
                if (k > 0u) json << ", ";
                json << aop.values[k];
            }
            json << "]";
            if (!ad.measurements.empty()) {
                json << ", \"measurements\": {";
                bool first_m = true;
                for (const auto& m : ad.measurements) {
                    if (m.domain != "op") continue;
                    const auto sig_idx = find_signal_index(aplan, m.signal);
                    if (!sig_idx.has_value()) continue;
                    if (!first_m) json << ", ";
                    first_m = false;
                    json << "\"" << json_escape(m.name) << "\": " << aop.values[*sig_idx];
                }
                json << "}";
            }
            json << "}";
        }
        json << "\n  ]";
    }
    if (!deck.data_tables.empty()) {
        const spice::parser::DataTableSpec* dt = &deck.data_tables.front();
        if (!deck.active_data_table.empty()) {
            for (const auto& cand : deck.data_tables) {
                if (cand.name == deck.active_data_table) {
                    dt = &cand;
                    break;
                }
            }
        }
        json << ",\n  \"data_table\": \"" << json_escape(dt->name) << "\",\n"
             << "  \"data_rows\": [\n";
        for (std::size_t ri = 0; ri < dt->rows.size(); ++ri) {
            if (ri > 0u) json << ",\n";
            spice::parser::ParseOptions row_opts = parse_opts;
            for (std::size_t ci = 0; ci < dt->param_names.size(); ++ci) {
                const std::string& pn = dt->param_names[ci];
                const double pv = dt->rows[ri][ci];
                if (pn == "temp") {
                    row_opts.temp_override_c = pv;
                } else {
                    row_opts.param_overrides[pn] = pv;
                }
            }
            spice::parser::ParsedDeck rdeck;
            if (auto d = spice::parser::parse_spice_deck(text, rdeck, row_opts); !d.ok()) {
                std::cerr << "DATA row " << ri << " parse error: " << d.message << "\n";
                return kExitParseOrValidate;
            }
            spice::devices::CompiledPlan rplan;
            if (auto d = spice::devices::compile_circuit(rdeck.circuit, rplan); !d.ok()) {
                std::cerr << "DATA row " << ri << " compile error: " << d.message << "\n";
                return kExitParseOrValidate;
            }
            spice::analysis::AnalysisCommonOptions rcommon = common;
            rcommon.temperature_k = rdeck.options.temperature_c + 273.15;
            spice::analysis::OpResult rop;
            if (auto d = spice::analysis::run_op(rplan, rcommon, rop); !d.ok()) {
                std::cerr << "DATA row " << ri << " OP error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"row\": " << ri << ", \"params\": {";
            for (std::size_t ci = 0; ci < dt->param_names.size(); ++ci) {
                if (ci > 0u) json << ", ";
                json << "\"" << json_escape(dt->param_names[ci]) << "\": " << dt->rows[ri][ci];
            }
            json << "}, \"signals\": [";
            for (std::size_t k = 0; k < rplan.signals.size(); ++k) {
                if (k > 0u) json << ", ";
                json << "\"" << json_escape(rplan.signals[k].id) << "\"";
            }
            json << "], \"op_values\": [";
            for (std::size_t k = 0; k < rop.values.size(); ++k) {
                if (k > 0u) json << ", ";
                json << rop.values[k];
            }
            json << "]}";
        }
        json << "\n  ]";
    }


    if (!csv_out_path.empty() && !csv_written) {
        std::cerr << "error: selected analysis has no CSV representation\n";
        return kExitParseOrValidate;
    }
    std::ofstream report_file;
    if (!json_out_path.empty()) {
        report_file.open(json_out_path);
        if (!report_file) {
            std::cerr << "error: failed to write JSON output '" << json_out_path << "'\n";
            return kExitUsage;
        }
    }
    // Do not emit a successful analysis summary before worker validation.
    if (arrow) {
        try { arrow->finish(json); }
        catch (const std::exception& e) {
            std::cerr << "Arrow finish error: " << e.what() << "\n";
            return kExitUsage;
        }
    }
    json << "\n}\n";
    if (!json_out_path.empty()) {
        if (!(report_file << json.str()).flush()) return kExitUsage;
    } else {
        std::cout << json.str();
    }

    if (!csv_out_path.empty() && csv_written) {
        std::ofstream ofs(csv_out_path, binary_csv ? std::ios::binary : std::ios::out);
        if (!ofs) {
            std::cerr << "error: failed to write CSV output '" << csv_out_path << "'\n";
            return kExitUsage;
        }
        const auto bytes = csv.view();
        ofs.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        ofs.close();
        if (!csv || !ofs) {
            std::cerr << "error: incomplete CSV output\n";
            return kExitUsage;
        }
    }

    return kExitOk;
}
