#include "analysis/analyses.hpp"
#include "analysis/live_session.hpp"
#include "analysis/m2c_analyses.hpp"
#include "analysis/rf_steady_state.hpp"
#include "core/contracts.hpp"
#include "core/model_pack.hpp"
#include "core/simd.hpp"
#include "devices/expr_vm.hpp"
#include "devices/linear_devices.hpp"
#include "linalg/solver.hpp"
#include "parser/spice_parser.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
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

std::string json_number(double v) {
    if (!std::isfinite(v)) return "null";
    std::ostringstream os;
    os << std::setprecision(15) << v;
    return os.str();
}

bool parse_spice_double(const std::string& raw, double& out_val) {
    if (raw.empty()) return false;
    char* endp = nullptr;
    const double base = std::strtod(raw.c_str(), &endp);
    if (endp == raw.c_str() || !std::isfinite(base)) return false;
    std::string suffix = to_lower_str(endp);
    double mult = 1.0;
    if (suffix.empty()) mult = 1.0;
    else if (suffix == "f") mult = 1.0e-15;
    else if (suffix == "p") mult = 1.0e-12;
    else if (suffix == "n") mult = 1.0e-9;
    else if (suffix == "u") mult = 1.0e-6;
    else if (suffix == "m") mult = 1.0e-3;
    else if (suffix == "k") mult = 1.0e3;
    else if (suffix == "meg") mult = 1.0e6;
    else if (suffix == "g") mult = 1.0e9;
    else if (suffix == "t") mult = 1.0e12;
    else if (suffix == "s") mult = 1.0;
    else if (suffix == "ms") mult = 1.0e-3;
    else if (suffix == "us") mult = 1.0e-6;
    else if (suffix == "ns") mult = 1.0e-9;
    else if (suffix == "ps") mult = 1.0e-12;
    else if (suffix == "fs") mult = 1.0e-15;
    else return false;
    out_val = base * mult;
    return std::isfinite(out_val);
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
        } else if (const auto* i = std::get_if<spice::core::CurrentSourceSpec>(&elem)) {
            if ((i->p == in_p && i->n == in_n) || (i->p == in_n && i->n == in_p)) return i->id;
        }
    }
    for (const auto& elem : circuit.elements) {
        if (const auto* v = std::get_if<spice::core::VoltageSourceSpec>(&elem)) return v->id;
        if (const auto* i = std::get_if<spice::core::CurrentSourceSpec>(&elem)) return i->id;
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
        std::vector<std::string> cols;
        std::stringstream ss(line);
        std::string cell;
        while (std::getline(ss, cell, ',')) cols.push_back(cell);
        if (first) {
            header = std::move(cols);
            first = false;
            continue;
        }
        std::vector<double> vals;
        vals.reserve(cols.size());
        for (const auto& c : cols) {
            char* endp = nullptr;
            const double v = std::strtod(c.c_str(), &endp);
            if (endp == c.c_str() || !std::isfinite(v)) return false;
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
        << "  spice_v2_cli compare <a.csv> <b.csv> [--rtol 1e-3] [--atol 1e-6]\n"
        << "  spice_v2_cli verify-pack <pack_dir> --pubkey <64-hex> [--pubkey <64-hex> ...]\n"
        << "  spice_v2_cli check <deck.cir> [--dialect auto|ngspice|xyce|best|spectre] [--spef <file.spef>]\n"
        << "  spice_v2_cli run <deck.cir> [--dialect auto|ngspice|xyce|best|spectre] [--spef <file.spef>] "
           "[--json <out.json>] [--csv <out.csv>] [--raw <out.raw>] [--vcd <out.vcd>] [--touchstone <out.sNp>] "
           "[--checkpoint <out.ckpt.json>] [--resume <in.ckpt.json>] [--tran-stop <time>] "
           "[--no-audit] [--method trap|be|bdf2] [--adaptive]\n";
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
                  << "  \"analyses\": [\"op\",\"dc\",\"ac\",\"tran\",\"tf\",\"noise\",\"sens\",\"dcmatch\",\"sp\",\"stb\",\"pz\",\"four\",\"disto\",\"fft\",\"mc\",\"hb\",\"pss\",\"pac\",\"pxf\",\"pnoise\",\"pstb\",\"envelope\",\"qpss\",\"qpac\",\"qpxf\",\"qpnoise\"],\n"
                  << "  \"models\": [\"diode\",\"tunnel_diode\",\"bjt\",\"mosfet_l1\",\"mosfet_l2\",\"mosfet_l3\",\"bsim3\",\"bsim4\",\"vdmos\",\"jfet\",\"mesfet\",\"igbt\",\"scr\",\"triac\",\"saturable_core\",\"ltra\",\"cpl\",\"urc\",\"osdi\"],\n"
                  << "  \"waveforms\": [\"dc\",\"pulse\",\"sin\",\"pwl\",\"pwl_file\",\"pwl_repeat\",\"pwl_relative\",\"exp\",\"sffm\",\"am\",\"trnoise\"],\n"
                  << "  \"behavioral\": [\"B\",\"DDT\",\"IDT\",\"SDT\",\"TEMP\",\"FUNC_IN_B\",\"E_VALUE\",\"G_VALUE\",\"E_TABLE\",\"G_TABLE\",\"E_POLY\",\"G_POLY\",\"F_POLY\",\"H_POLY\",\"E_LAPLACE\",\"G_LAPLACE\",\"E_FREQ\",\"G_FREQ\",\"R_EXPR\",\"C_EXPR\",\"Q_EXPR\",\"L_EXPR\",\"FLUX_EXPR\",\"IF\",\"LIMIT\",\"TABLE\"],\n"
                  << "  \"measurements\": [\"max\",\"min\",\"avg\",\"rms\",\"integ\",\"pp\",\"find\",\"deriv\",\"when\",\"trig_targ\",\"param\"],\n"
                  << "  \"dialects\": [\"auto\",\"ngspice\",\"xyce\",\"best\",\"spectre\"],\n"
                  << "  \"deck_features\": [\"include\",\"lib\",\"subckt\",\"param\",\"csparam\",\"global_param\",\"func\",\"if_else\",\"step\",\"alter\",\"spef\",\"pre_osdi\",\"ic_v\",\"ic_i\",\"options_tolerances\",\"parasitic_rser_rpar_cpar_lser\",\"noiseless_resistor\"],\n"
                  << "  \"exports\": [\"json\",\"csv\",\"raw_ascii\",\"vcd\",\"touchstone\"]\n"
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
            if (a == "--rtol" && i + 1 < argc) rtol = std::stod(argv[++i]);
            else if (a == "--atol" && i + 1 < argc) atol = std::stod(argv[++i]);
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
        if (ha.size() != hb.size() || ra.size() != rb.size()) {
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
            << "Analyses: .OP, .DC (1D/2D), .AC, .TRAN, .TF, .NOISE, .SENS, .DCMATCH, .SP, .STB, .PZ, .FOUR, .DISTO, .FFT, .MC, .HB, .PSS, .PAC, .PXF, .PNOISE, .PSTB, .ENVELOPE, .QPSS, .QPAC, .QPXF, .QPNOISE\n";
        return kExitOk;
    }
    if (cmd == "verify-pack") {
        if (argc < 3) {
            std::cerr << "error: verify-pack requires <pack_dir> --pubkey <64-hex>\n";
            return kExitUsage;
        }
        const std::string pack_dir = argv[2];
        std::vector<std::string> pubkeys;
        for (int i = 3; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--pubkey" && i + 1 < argc) {
                pubkeys.push_back(argv[++i]);
            } else {
                std::cerr << "error: unrecognized verify-pack option '" << arg << "'\n";
                return kExitUsage;
            }
        }
        if (pubkeys.empty()) {
            std::cerr << "error: verify-pack requires at least one --pubkey <64-hex>\n";
            return kExitUsage;
        }
        const auto res = spice::core::verify_model_pack(pack_dir, pubkeys);
        std::cout << spice::core::model_pack_result_to_json(res) << "\n";
        return res.valid ? kExitOk : kExitParseOrValidate;
    }

    if (cmd != "check" && cmd != "run") {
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
    std::string csv_out_path;
    std::string raw_out_path;
    std::string vcd_out_path;
    std::string touchstone_out_path;
    std::string spef_in_path;
    std::string checkpoint_out_path;
    std::string resume_in_path;
    std::optional<double> tran_stop_override;
    bool enable_audits = true;
    bool adaptive = false;
    std::string method_override;
    spice::parser::Dialect dialect = spice::parser::Dialect::Auto;

    for (int i = 3; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--no-audit") {
            enable_audits = false;
        } else if (arg == "--adaptive") {
            adaptive = true;
        } else if (arg == "--json" && i + 1 < argc) {
            json_out_path = argv[++i];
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
        } else if (arg == "--tran-stop" && i + 1 < argc) {
            double stop_val = 0.0;
            if (!parse_spice_double(argv[++i], stop_val) || stop_val <= 0.0) {
                std::cerr << "error: invalid --tran-stop value\n";
                return kExitUsage;
            }
            tran_stop_override = stop_val;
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

    spice::parser::ParsedDeck deck;
    if (const auto d = spice::parser::parse_spice_deck(text, deck, parse_opts); !d.ok()) {
        std::cerr << "parse error: " << d.message << "\n";
        return kExitParseOrValidate;
    }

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
    if (analyses.empty()) {
        analyses.emplace_back(std::in_place_type<spice::parser::OpCommand>);
    }

    spice::analysis::AnalysisCommonOptions common{};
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
    if (deck.options.itl1.has_value()) {
        common.newton_options.max_iterations = *deck.options.itl1;
    }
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
    bool csv_written = false;

    std::optional<spice::analysis::OpResult> last_op;
    std::optional<spice::analysis::DcSweepResult> last_dc;
    std::optional<spice::analysis::AcResult> last_ac;
    std::optional<spice::analysis::TransientResult> last_tran;
    std::optional<spice::analysis::HbResult> last_hb;
    std::optional<spice::analysis::PssResult> last_pss;
    std::optional<spice::analysis::QpssResult> last_qpss;
    std::optional<spice::analysis::FftResult> last_fft;
    double last_fft_f0_hz = 0.0;
    bool last_tran_complete_history = true;

    /* Run post-processing directives (.FOUR/.FFT/.PAC/.PXF/.PNOISE/.QPAC/.QPNOISE) after primary analyses regardless of line order. */
    std::stable_partition(analyses.begin(), analyses.end(), [](const spice::parser::AnalysisCommand& c) {
        return !std::holds_alternative<spice::parser::FourCommand>(c) &&
               !std::holds_alternative<spice::parser::FftCommand>(c) &&
               !std::holds_alternative<spice::parser::PacCommand>(c) &&
               !std::holds_alternative<spice::parser::PxfCommand>(c) &&
               !std::holds_alternative<spice::parser::PnoiseCommand>(c) &&
               !std::holds_alternative<spice::parser::QpacCommand>(c) &&
               !std::holds_alternative<spice::parser::QpnoiseCommand>(c);
    });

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
                std::vector<double> outer_vals;
                if (!dc->sweep_values2.empty()) {
                    outer_vals = dc->sweep_values2;
                } else {
                    const double dir2 = (dc->stop2 >= dc->start2) ? 1.0 : -1.0;
                    const double s2 = std::abs(dc->step2) * dir2;
                    if (s2 == 0.0) {
                        std::cerr << "DC error: secondary sweep step cannot be zero\n";
                        return kExitParseOrValidate;
                    }
                    for (double v2 = dc->start2; (dir2 > 0.0 ? v2 <= dc->stop2 + 1e-12 : v2 >= dc->stop2 - 1e-12); v2 += s2) {
                        outer_vals.push_back(v2);
                    }
                }
                spice::analysis::DcSweepResult combined{};
                for (double v2 : outer_vals) {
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
                    combined.backend_name = res.backend_name;
                    combined.worst_backward_error = std::max(combined.worst_backward_error, res.worst_backward_error);
                    for (auto& pt : res.points) {
                        combined.points.push_back(std::move(pt));
                    }
                }
                (void)plan.set_dc_source_override(*dc->source2_id, std::nullopt);
                total_points = combined.points.size();
                if (!csv_written && !csv_out_path.empty()) {
                    csv << "sweep";
                    for (const auto& sig : plan.signals) csv << "," << sig.id;
                    csv << "\n";
                    for (const auto& pt : combined.points) {
                        csv << pt.sweep_value;
                        for (double v : pt.values) csv << "," << v;
                        csv << "\n";
                    }
                    csv_written = true;
                }
                last_dc = std::move(combined);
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
            const double effective_stop = tran_stop_override.value_or(tr->stop_s);
            spice::analysis::TransientResult res;
            last_tran_complete_history = true;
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
                const double dt = (tr->step_s > 0.0) ? tr->step_s : std::max(1.0e-9, effective_stop / 100.0);
                const double remaining = effective_stop - sess.current_time_s();
                const std::size_t n_steps = (remaining > 1.0e-15)
                    ? std::max<std::size_t>(1u, static_cast<std::size_t>(std::llround(remaining / dt)))
                    : 0u;
                last_tran_complete_history = sess.has_complete_history();
                if (sess.has_complete_history()) {
                    res.samples = sess.history();
                } else {
                    res.samples.push_back(spice::analysis::TransientSample{sess.current_time_s(), sess.current_state()});
                }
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
                opts.step_s = tr->step_s;
                opts.stop_s = effective_stop;
                opts.max_step_s = tr->max_step_s;
                opts.method = integration_method;
                opts.startup = tr->uic ? spice::analysis::StartupMode::Uic
                                       : spice::analysis::StartupMode::OperatingPoint;
                opts.adaptive = adaptive;
                if (adaptive) {
                    if (deck.options.reltol.has_value()) opts.lte_reltol = *deck.options.reltol;
                    if (deck.options.vntol.has_value()) opts.lte_abstol = *deck.options.vntol;
                }
                const bool has_tran_postproc = std::any_of(analyses.begin(), analyses.end(), [](const auto& c) {
                    return std::holds_alternative<spice::parser::FourCommand>(c) ||
                           std::holds_alternative<spice::parser::FftCommand>(c);
                });
                opts.store_samples = !csv_out_path.empty() || !raw_out_path.empty() || !vcd_out_path.empty() ||
                                     !deck.measurements.empty() || has_tran_postproc;
                opts.common = common;
                last_tran_complete_history = opts.store_samples;
                const auto d = spice::analysis::run_transient(plan, opts, res);
                if (!d.ok()) {
                    std::cerr << "TRAN error: " << d.message << "\n";
                    return (d.message.find("audit") != std::string::npos) ? kExitAuditError : kExitSolverError;
                }
            }
            const std::size_t reported_samples = res.samples.empty() ? (res.accepted_steps + 1u) : res.samples.size();
            json << "    {\"kind\": \"tran\", \"samples\": " << reported_samples
                 << ", \"accepted_steps\": " << res.accepted_steps
                 << ", \"rejected_steps\": " << res.rejected_steps << "}";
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
                csv << "time_s";
                for (const auto& sig : plan.signals) csv << "," << sig.id;
                csv << "\n";
                for (const auto& s : res.samples) {
                    csv << s.time_s;
                    for (double v : s.values) csv << "," << v;
                    csv << "\n";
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
            json << "    {\"kind\": \"tf\", \"gain\": " << json_number(res.transfer_gain)
                 << ", \"rin\": " << json_number(res.input_resistance)
                 << ", \"rout\": " << json_number(res.output_resistance) << "}";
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
                 << ", \"inoise_rms\": " << res.integrated_inoise_vrms << "}";
        } else if (const auto* sn = std::get_if<spice::parser::SensCommand>(&acmd)) {
            if (!sn->ac_frequencies_hz.empty()) {
                spice::analysis::AcSensOptions opts{};
                opts.out_p = sn->out_p;
                opts.out_n = sn->out_n;
                opts.target_element = sn->target_element;
                opts.frequencies_hz = sn->ac_frequencies_hz;
                opts.common = common;
                spice::analysis::AcSensResult res;
                if (auto d = spice::analysis::run_ac_sens(plan, opts, res); !d.ok()) {
                    std::cerr << "AC SENS error: " << d.message << "\n";
                    return kExitSolverError;
                }
                json << "    {\"kind\": \"ac_sens\", \"points\": " << res.points.size()
                     << ", \"target\": \"" << json_escape(sn->target_element) << "\", \"values\": [";
                for (std::size_t pi = 0; pi < res.points.size(); ++pi) {
                    if (pi > 0u) json << ", ";
                    const auto& pt = res.points[pi];
                    const std::complex<double> val = pt.entries.empty() ? std::complex<double>{0.0, 0.0} : pt.entries.front().d_out_d_param;
                    json << "{\"freq_hz\": " << pt.frequency_hz
                         << ", \"re\": " << json_number(val.real())
                         << ", \"im\": " << json_number(val.imag()) << "}";
                }
                json << "]}";
            } else {
                spice::analysis::SensOptions opts{};
                opts.out_p = sn->out_p;
                opts.out_n = sn->out_n;
                opts.common = common;
                spice::analysis::SensResult res;
                if (auto d = spice::analysis::run_sens(plan, opts, res); !d.ok()) {
                    std::cerr << "SENS error: " << d.message << "\n";
                    return kExitSolverError;
                }
                json << "    {\"kind\": \"sens\", \"nominal_v\": " << json_number(res.nominal_output_volts)
                     << ", \"entries\": " << res.entries.size() << "}";
            }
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
            opts.in_p = pz->in_p;
            opts.in_n = pz->in_n;
            opts.input_is_voltage = pz->input_is_voltage;
            opts.input_source_id = find_pz_input_source(deck.circuit, pz->in_p, pz->in_n);
            opts.common = common;
            spice::analysis::PzResult res;
            if (auto d = spice::analysis::run_pz(plan, opts, res); !d.ok()) {
                std::cerr << "PZ error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"pz\", \"poles\": " << res.poles_rad_per_s.size()
                 << ", \"zeros\": " << res.zeros_rad_per_s.size() << "}";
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
            json << "    {\"kind\": \"four\", \"dc\": " << json_number(res.dc_component)
                 << ", \"thd_defined\": " << (res.thd_defined ? "true" : "false")
                 << ", \"thd_percent\": " << (res.thd_defined ? json_number(res.thd_percent) : std::string("null")) << "}";
        } else if (const auto* disto = std::get_if<spice::parser::DistoCommand>(&acmd)) {
            spice::analysis::DistoOptions opts{};
            opts.frequencies_hz = disto->frequencies_hz;
            opts.f2_over_f1 = disto->f2_over_f1;
            opts.common = common;
            spice::analysis::DistoResult res;
            if (auto d = spice::analysis::run_disto(plan, opts, res); !d.ok()) {
                std::cerr << "DISTO error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"disto\", \"points\": " << res.points.size()
                 << ", \"two_tone\": " << (disto->f2_over_f1.has_value() ? "true" : "false")
                 << ", \"input_source\": \"" << json_escape(res.input_source_id) << "\"";
            if (!res.points.empty()) {
                const auto& p0 = res.points.front();
                json << ", \"hd2_db\": " << json_number(p0.hd2_db)
                     << ", \"hd3_db\": " << json_number(p0.hd3_db)
                     << ", \"hd2_ratio\": " << json_number(p0.hd2_ratio)
                     << ", \"hd3_ratio\": " << json_number(p0.hd3_ratio);
                if (p0.has_two_tone) {
                    json << ", \"im2_db\": " << json_number(p0.im2_db)
                         << ", \"im3_db\": " << json_number(p0.im3_db)
                         << ", \"iip2_v\": " << json_number(p0.iip2_v)
                         << ", \"iip3_v\": " << json_number(p0.iip3_v);
                }
            }
            json << "}";
        } else if (const auto* fft = std::get_if<spice::parser::FftCommand>(&acmd)) {
            if (!last_tran.has_value()) {
                std::cerr << "FFT error: .FFT requires a .TRAN analysis in the deck\n";
                return kExitParseOrValidate;
            }
            if (!last_tran_complete_history) {
                json << "    {\"kind\": \"fft\", \"status\": \"incomplete-history\", \"bins\": 0}";
                last_fft.reset();
                continue;
            }
            std::string sig_expr = fft->signal_id;
            while (sig_expr.size() >= 2u && sig_expr.front() == '{' && sig_expr.back() == '}') {
                sig_expr = sig_expr.substr(1u, sig_expr.size() - 2u);
            }
            std::size_t fft_n = fft->n_points;
            if (fft_n < 2u) {
                std::cerr << "FFT error: .FFT size must be >= 2\n";
                return kExitParseOrValidate;
            }
            if ((fft_n & (fft_n - 1u)) != 0u) {
                std::size_t p2 = 2u;
                while (p2 < fft_n && p2 < (1u << 20u)) p2 <<= 1u;
                fft_n = p2;
            }
            spice::analysis::TransientResult tran_slice;
            const spice::analysis::TransientResult* tran_src = &(*last_tran);
            if (!last_tran->samples.empty() && (fft->start_s.has_value() || fft->stop_s.has_value())) {
                const double t_min = last_tran->samples.front().time_s;
                const double t_max = last_tran->samples.back().time_s;
                const double lo = fft->start_s.has_value() ? std::max(t_min, *fft->start_s) : t_min;
                const double hi = fft->stop_s.has_value() ? std::min(t_max, *fft->stop_s) : t_max;
                tran_slice.backend_name = last_tran->backend_name;
                for (const auto& s : last_tran->samples) {
                    if (s.time_s < lo || s.time_s > hi) continue;
                    tran_slice.samples.push_back(s);
                }
                if (tran_slice.samples.size() >= 2u) tran_src = &tran_slice;
            }
            std::size_t use_sig_idx = 0u;
            spice::analysis::TransientResult synth_tran;
            if (const auto sig_idx = find_signal_index(plan, sig_expr); sig_idx.has_value()) {
                use_sig_idx = *sig_idx;
            } else if (sig_expr.size() > 4u && sig_expr.rfind("v(", 0) == 0 && sig_expr.back() == ')') {
                const std::string inner = sig_expr.substr(2u, sig_expr.size() - 3u);
                const std::size_t comma = inner.find(',');
                if (comma == std::string::npos) {
                    std::cerr << "FFT error: unknown signal '" << fft->signal_id << "'\n";
                    return kExitParseOrValidate;
                }
                const std::string na = inner.substr(0, comma);
                const std::string nb = inner.substr(comma + 1u);
                const bool a_gnd = (na == "0" || na == "gnd");
                const bool b_gnd = (nb == "0" || nb == "gnd");
                const auto idx_a = a_gnd ? std::nullopt : find_signal_index(plan, "v(" + na + ")");
                const auto idx_b = b_gnd ? std::nullopt : find_signal_index(plan, "v(" + nb + ")");
                if ((!a_gnd && !idx_a.has_value()) || (!b_gnd && !idx_b.has_value())) {
                    std::cerr << "FFT error: unknown signal '" << fft->signal_id << "'\n";
                    return kExitParseOrValidate;
                }
                synth_tran = *tran_src;
                for (auto& pt : synth_tran.samples) {
                    const double va = idx_a.has_value() ? pt.values[*idx_a] : 0.0;
                    const double vb = idx_b.has_value() ? pt.values[*idx_b] : 0.0;
                    pt.values[0] = va - vb;
                }
                tran_src = &synth_tran;
                use_sig_idx = 0u;
            } else if (sig_expr.size() > 3u && sig_expr.rfind("i(", 0) == 0 && sig_expr.back() == ')') {
                const std::string want_r = to_lower_str(sig_expr.substr(2u, sig_expr.size() - 3u));
                const spice::core::ResistorSpec* found_r = nullptr;
                for (const auto& elem : deck.circuit.elements) {
                    if (const auto* r = std::get_if<spice::core::ResistorSpec>(&elem)) {
                        if (to_lower_str(r->id) == want_r && r->ohms != 0.0) {
                            found_r = r;
                            break;
                        }
                    }
                }
                if (found_r == nullptr) {
                    std::cerr << "FFT error: unknown signal '" << fft->signal_id << "'\n";
                    return kExitParseOrValidate;
                }
                const auto idx_p = (found_r->p.value == 0u)
                                       ? std::nullopt
                                       : find_signal_index(plan, "v(" + deck.circuit.nodes[found_r->p.value] + ")");
                const auto idx_n = (found_r->n.value == 0u)
                                       ? std::nullopt
                                       : find_signal_index(plan, "v(" + deck.circuit.nodes[found_r->n.value] + ")");
                const double inv_r = 1.0 / found_r->ohms;
                synth_tran = *tran_src;
                for (auto& pt : synth_tran.samples) {
                    const double vp = idx_p.has_value() ? pt.values[*idx_p] : 0.0;
                    const double vn = idx_n.has_value() ? pt.values[*idx_n] : 0.0;
                    pt.values[0] = (vp - vn) * inv_r;
                }
                tran_src = &synth_tran;
                use_sig_idx = 0u;
            } else {
                std::cerr << "FFT error: unknown signal '" << fft->signal_id << "'\n";
                return kExitParseOrValidate;
            }
            const bool use_hann = (fft->window != "rect" && fft->window != "rectangular");
            spice::analysis::FftResult res;
            if (auto d = spice::analysis::compute_fft(*tran_src, use_sig_idx, fft_n, use_hann, res); !d.ok()) {
                std::cerr << "FFT error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"fft\", \"bins\": " << res.frequencies_hz.size() << "}";
            last_fft_f0_hz = fft->fundamental_hz;
            last_fft = std::move(res);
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
            opts.tstab_s = pss->tstab_s;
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
            last_pss = std::move(res);
        } else if (const auto* pac = std::get_if<spice::parser::PacCommand>(&acmd)) {
            auto pss_to_hb_result = [](const spice::analysis::PssResult& pss_res) -> spice::analysis::HbResult {
                const std::size_t n_unk = pss_res.waveform.empty() ? 0u : pss_res.waveform.front().values.size();
                const std::size_t max_h_budget =
                    (n_unk > 0u) ? ((1400u / n_unk > 1u) ? ((1400u / n_unk - 1u) / 2u) : 1u) : 1u;
                const std::size_t raw_h =
                    (pss_res.waveform.size() >= 3u) ? ((pss_res.waveform.size() - 1u) / 2u) : 1u;
                const std::size_t h_use =
                    std::max<std::size_t>(1u, std::min<std::size_t>({7u, raw_h, max_h_budget}));
                const std::size_t s_cnt = 2u * h_use + 1u;
                spice::analysis::HbResult hb_op{};
                hb_op.converged = pss_res.converged;
                hb_op.fundamental_hz = pss_res.fundamental_hz;
                hb_op.harmonics = h_use;
                hb_op.waveform.reserve(s_cnt);
                const double period_s = (pss_res.fundamental_hz > 0.0) ? (1.0 / pss_res.fundamental_hz) : 0.0;
                for (std::size_t m = 0; m < s_cnt; ++m) {
                    const double t_m = period_s * static_cast<double>(m) / static_cast<double>(s_cnt);
                    spice::analysis::TransientSample samp{};
                    samp.time_s = t_m;
                    samp.values.assign(n_unk, 0.0);
                    if (!pss_res.waveform.empty()) {
                        auto it = std::lower_bound(
                            pss_res.waveform.begin(), pss_res.waveform.end(), t_m,
                            [](const spice::analysis::TransientSample& a, double v) { return a.time_s < v; });
                        if (it == pss_res.waveform.begin()) {
                            samp.values = pss_res.waveform.front().values;
                        } else if (it == pss_res.waveform.end()) {
                            samp.values = pss_res.waveform.back().values;
                        } else {
                            const auto& s1 = *it;
                            const auto& s0 = *(it - 1);
                            const double dt = s1.time_s - s0.time_s;
                            const double alpha = (dt > 0.0) ? std::clamp((t_m - s0.time_s) / dt, 0.0, 1.0) : 0.0;
                            for (std::size_t k = 0; k < n_unk; ++k) {
                                samp.values[k] = s0.values[k] + alpha * (s1.values[k] - s0.values[k]);
                            }
                        }
                    }
                    hb_op.waveform.push_back(std::move(samp));
                }
                return hb_op;
            };
            spice::analysis::HbResult pss_hb_storage{};
            const spice::analysis::HbResult* hb_op = nullptr;
            if (pac->from_analysis == "pss") {
                if (last_pss.has_value()) {
                    pss_hb_storage = pss_to_hb_result(*last_pss);
                    hb_op = &pss_hb_storage;
                }
            } else if (last_hb.has_value()) {
                hb_op = &(*last_hb);
            } else if (last_pss.has_value()) {
                pss_hb_storage = pss_to_hb_result(*last_pss);
                hb_op = &pss_hb_storage;
            }
            if (hb_op == nullptr) {
                std::cerr << "PAC error: .PAC requires a preceding .HB or .PSS analysis in the deck\n";
                return kExitParseOrValidate;
            }
            std::vector<double> freqs = pac->frequencies_hz;
            if (freqs.empty()) freqs.push_back(pac->small_signal_freq_hz);
            std::optional<std::size_t> out_sig_idx;
            if (!pac->output_signal.empty()) {
                out_sig_idx = find_signal_index(plan, pac->output_signal);
            }
            std::size_t last_sb_count = 0u;
            std::complex<double> first_bb{0.0, 0.0};
            for (std::size_t fi = 0; fi < freqs.size(); ++fi) {
                spice::analysis::PacOptions opts{};
                opts.small_signal_freq_hz = freqs[fi];
                opts.input_source_id = pac->input_source_id;
                opts.common = common;
                spice::analysis::PacResult res;
                if (auto d = spice::analysis::run_pac(plan, *hb_op, opts, res); !d.ok()) {
                    std::cerr << "PAC error: " << d.message << "\n";
                    return kExitSolverError;
                }
                last_sb_count = res.sidebands.size();
                if (fi == 0u && out_sig_idx.has_value()) {
                    const std::size_t target_idx = out_sig_idx.value_or(0u);
                    for (const auto& sb : res.sidebands) {
                        if (sb.sideband_index == 0 && target_idx < sb.values.size()) {
                            first_bb = sb.values[target_idx];
                            break;
                        }
                    }
                }
            }
            json << "    {\"kind\": \"pac\", \"sidebands\": " << last_sb_count
                 << ", \"points\": " << freqs.size();
            if (out_sig_idx.has_value()) {
                json << ", \"baseband_re\": " << first_bb.real()
                     << ", \"baseband_im\": " << first_bb.imag();
            }
            json << "}";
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
            auto pss_to_hb_result = [](const spice::analysis::PssResult& pss_res) -> spice::analysis::HbResult {
                const std::size_t n_unk = pss_res.waveform.empty() ? 0u : pss_res.waveform.front().values.size();
                const std::size_t max_h_budget =
                    (n_unk > 0u) ? ((1400u / n_unk > 1u) ? ((1400u / n_unk - 1u) / 2u) : 1u) : 1u;
                const std::size_t raw_h =
                    (pss_res.waveform.size() >= 3u) ? ((pss_res.waveform.size() - 1u) / 2u) : 1u;
                const std::size_t h_use =
                    std::max<std::size_t>(1u, std::min<std::size_t>({7u, raw_h, max_h_budget}));
                const std::size_t s_cnt = 2u * h_use + 1u;
                spice::analysis::HbResult hb_op{};
                hb_op.converged = pss_res.converged;
                hb_op.fundamental_hz = pss_res.fundamental_hz;
                hb_op.harmonics = h_use;
                hb_op.waveform.reserve(s_cnt);
                const double period_s = (pss_res.fundamental_hz > 0.0) ? (1.0 / pss_res.fundamental_hz) : 0.0;
                for (std::size_t m = 0; m < s_cnt; ++m) {
                    const double t_m = period_s * static_cast<double>(m) / static_cast<double>(s_cnt);
                    spice::analysis::TransientSample samp{};
                    samp.time_s = t_m;
                    samp.values.assign(n_unk, 0.0);
                    if (!pss_res.waveform.empty()) {
                        auto it = std::lower_bound(
                            pss_res.waveform.begin(), pss_res.waveform.end(), t_m,
                            [](const spice::analysis::TransientSample& a, double v) { return a.time_s < v; });
                        if (it == pss_res.waveform.begin()) {
                            samp.values = pss_res.waveform.front().values;
                        } else if (it == pss_res.waveform.end()) {
                            samp.values = pss_res.waveform.back().values;
                        } else {
                            const auto& s1 = *it;
                            const auto& s0 = *(it - 1);
                            const double dt = s1.time_s - s0.time_s;
                            const double alpha = (dt > 0.0) ? std::clamp((t_m - s0.time_s) / dt, 0.0, 1.0) : 0.0;
                            for (std::size_t k = 0; k < n_unk; ++k) {
                                samp.values[k] = s0.values[k] + alpha * (s1.values[k] - s0.values[k]);
                            }
                        }
                    }
                    hb_op.waveform.push_back(std::move(samp));
                }
                return hb_op;
            };
            spice::analysis::HbResult pss_hb_storage{};
            const spice::analysis::HbResult* hb_op = nullptr;
            if (pn->from_analysis == "pss") {
                if (last_pss.has_value()) {
                    pss_hb_storage = pss_to_hb_result(*last_pss);
                    hb_op = &pss_hb_storage;
                }
            } else if (last_hb.has_value()) {
                hb_op = &(*last_hb);
            } else if (last_pss.has_value()) {
                pss_hb_storage = pss_to_hb_result(*last_pss);
                hb_op = &pss_hb_storage;
            }
            if (hb_op == nullptr) {
                std::cerr << "PNOISE error: .PNOISE requires a preceding .HB or .PSS analysis in the deck\n";
                return kExitParseOrValidate;
            }
            std::vector<double> freqs = pn->frequencies_hz;
            if (freqs.empty()) freqs.push_back(pn->small_signal_freq_hz);
            spice::analysis::PnoiseResult last_res{};
            for (double f_hz : freqs) {
                spice::analysis::PnoiseOptions opts{};
                opts.small_signal_freq_hz = f_hz;
                opts.out_p = pn->out_p;
                opts.out_n = pn->out_n;
                opts.output_sideband = pn->output_sideband;
                opts.temperature_k = temp_k;
                opts.common = common;
                spice::analysis::PnoiseResult res;
                if (auto d = spice::analysis::run_pnoise(plan, *hb_op, opts, res); !d.ok()) {
                    std::cerr << "PNOISE error: " << d.message << "\n";
                    return kExitSolverError;
                }
                last_res = res;
            }
            json << "    {\"kind\": \"pnoise\", \"onoise_v_per_sqrt_hz\": " << last_res.onoise_v_per_sqrt_hz
                 << ", \"total_psd_v2_per_hz\": " << last_res.total_psd_v2_per_hz
                 << ", \"points\": " << freqs.size() << "}";
        } else if (const auto* qp = std::get_if<spice::parser::QpssCommand>(&acmd)) {
            spice::analysis::QpssOptions opts{};
            opts.f1_hz = qp->f1_hz;
            opts.f2_hz = qp->f2_hz;
            opts.harms1 = qp->harms1;
            opts.harms2 = qp->harms2;
            opts.common = common;
            spice::analysis::QpssResult res;
            if (auto d = spice::analysis::run_qpss(plan, opts, res); !d.ok()) {
                std::cerr << "QPSS error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"qpss\", \"f1_hz\": " << res.f1_hz
                 << ", \"f2_hz\": " << res.f2_hz
                 << ", \"harms1\": " << res.harms1
                 << ", \"harms2\": " << res.harms2
                 << ", \"lattice_size\": " << res.lattice.size()
                 << ", \"iterations\": " << res.iterations << "}";
            if (!csv_written && !csv_out_path.empty()) {
                csv << "k1,k2,freq_hz";
                for (const auto& sig : plan.signals) csv << "," << sig.id << "_re," << sig.id << "_im";
                csv << "\n";
                for (std::size_t li = 0; li < res.lattice.size(); ++li) {
                    const int k1 = res.lattice[li].k1;
                    const int k2 = res.lattice[li].k2;
                    const double f = static_cast<double>(k1) * res.f1_hz + static_cast<double>(k2) * res.f2_hz;
                    csv << k1 << "," << k2 << "," << f;
                    for (std::size_t u = 0; u < plan.signals.size(); ++u) {
                        const auto val = (u < res.spectrum.size() && li < res.spectrum[u].size())
                                             ? res.spectrum[u][li]
                                             : std::complex<double>{0.0, 0.0};
                        csv << "," << val.real() << "," << val.imag();
                    }
                    csv << "\n";
                }
                csv_written = true;
            }
            last_qpss = std::move(res);
        } else if (const auto* qpac = std::get_if<spice::parser::QpacCommand>(&acmd)) {
            if (!last_qpss.has_value()) {
                std::cerr << "QPAC error: .QPAC requires a preceding .QPSS analysis in the deck\n";
                return kExitParseOrValidate;
            }
            std::vector<double> freqs = qpac->frequencies_hz;
            if (freqs.empty()) freqs.push_back(0.0);
            std::optional<std::size_t> out_sig_idx;
            if (!qpac->output_signal.empty()) out_sig_idx = find_signal_index(plan, qpac->output_signal);
            std::size_t last_sb = 0u;
            std::complex<double> first_val{0.0, 0.0};
            for (std::size_t fi = 0; fi < freqs.size(); ++fi) {
                spice::analysis::QpacOptions opts{};
                opts.small_signal_freq_hz = freqs[fi];
                opts.input_source_id = qpac->input_source_id;
                opts.common = common;
                spice::analysis::QpacResult res;
                if (auto d = spice::analysis::run_qpac(plan, *last_qpss, opts, res); !d.ok()) {
                    std::cerr << "QPAC error: " << d.message << "\n";
                    return kExitSolverError;
                }
                last_sb = res.sidebands.size();
                if (fi == 0u && out_sig_idx.has_value()) {
                    for (const auto& sb : res.sidebands) {
                        if (sb.k1 == qpac->out_k1 && sb.k2 == qpac->out_k2 && *out_sig_idx < sb.values.size()) {
                            first_val = sb.values[*out_sig_idx];
                            break;
                        }
                    }
                }
            }
            json << "    {\"kind\": \"qpac\", \"sidebands\": " << last_sb << ", \"points\": " << freqs.size();
            if (out_sig_idx.has_value()) {
                json << ", \"out_re\": " << json_number(first_val.real())
                     << ", \"out_im\": " << json_number(first_val.imag());
            }
            json << "}";
        } else if (const auto* qpn = std::get_if<spice::parser::QpnoiseCommand>(&acmd)) {
            if (!last_qpss.has_value()) {
                std::cerr << "QPNOISE error: .QPNOISE requires a preceding .QPSS analysis in the deck\n";
                return kExitParseOrValidate;
            }
            std::vector<double> freqs = qpn->frequencies_hz;
            if (freqs.empty()) freqs.push_back(0.0);
            spice::analysis::QpnoiseResult last_res{};
            for (double f_hz : freqs) {
                spice::analysis::QpnoiseOptions opts{};
                opts.small_signal_freq_hz = f_hz;
                opts.out_p = qpn->out_p;
                opts.out_n = qpn->out_n;
                opts.out_k1 = qpn->out_k1;
                opts.out_k2 = qpn->out_k2;
                opts.temperature_k = temp_k;
                opts.common = common;
                spice::analysis::QpnoiseResult res;
                if (auto d = spice::analysis::run_qpnoise(plan, *last_qpss, opts, res); !d.ok()) {
                    std::cerr << "QPNOISE error: " << d.message << "\n";
                    return kExitSolverError;
                }
                last_res = res;
            }
            json << "    {\"kind\": \"qpnoise\", \"onoise_v_per_sqrt_hz\": " << json_number(last_res.onoise_v_per_sqrt_hz)
                 << ", \"total_psd_v2_per_hz\": " << json_number(last_res.total_psd_v2_per_hz)
                 << ", \"points\": " << freqs.size() << "}";
        } else if (const auto* pstb = std::get_if<spice::parser::PstbCommand>(&acmd)) {
            if (!last_hb.has_value()) {
                std::cerr << "PSTB error: .PSTB requires a preceding .HB analysis in the deck\n";
                return kExitParseOrValidate;
            }
            spice::analysis::PstbOptions opts{};
            opts.probe_source_id = pstb->probe_source_id;
            opts.frequencies_hz = pstb->frequencies_hz;
            opts.sideband_index = pstb->sideband_index;
            opts.common = common;
            spice::analysis::PstbResult res;
            if (auto d = spice::analysis::run_pstb(plan, *last_hb, opts, res); !d.ok()) {
                std::cerr << "PSTB error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"pstb\", \"points\": " << res.points.size()
                 << ", \"sideband\": " << res.sideband_index;
            if (res.unity_gain_freq_hz.has_value()) {
                json << ", \"ugf_hz\": " << json_number(*res.unity_gain_freq_hz);
            }
            if (res.phase_margin_deg.has_value()) {
                json << ", \"phase_margin_deg\": " << json_number(*res.phase_margin_deg);
            }
            if (res.gain_margin_db.has_value()) {
                json << ", \"gain_margin_db\": " << json_number(*res.gain_margin_db);
            }
            json << "}";
        } else if (const auto* env = std::get_if<spice::parser::EnvelopeCommand>(&acmd)) {
            spice::analysis::EnvelopeOptions opts{};
            opts.carrier_hz = env->carrier_hz;
            opts.harmonics = env->harmonics;
            opts.step_s = env->step_s;
            opts.t_stop_s = env->t_stop_s;
            opts.common = common;
            spice::analysis::EnvelopeResult res;
            if (auto d = spice::analysis::run_envelope(plan, opts, res); !d.ok()) {
                std::cerr << "ENVELOPE error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"envelope\", \"carrier_hz\": " << json_number(res.carrier_hz)
                 << ", \"harmonics\": " << res.harmonics
                 << ", \"samples\": " << res.samples.size() << "}";
        } else if (const auto* qpxf = std::get_if<spice::parser::QpxfCommand>(&acmd)) {
            if (!last_qpss.has_value()) {
                std::cerr << "QPXF error: .QPXF requires a preceding .QPSS analysis in the deck\n";
                return kExitParseOrValidate;
            }
            spice::analysis::QpxfOptions opts{};
            opts.small_signal_freq_hz = qpxf->small_signal_freq_hz;
            opts.out_p = qpxf->out_p;
            opts.out_n = qpxf->out_n;
            opts.out_k1 = qpxf->out_k1;
            opts.out_k2 = qpxf->out_k2;
            opts.common = common;
            spice::analysis::QpxfResult res;
            if (auto d = spice::analysis::run_qpxf(plan, *last_qpss, opts, res); !d.ok()) {
                std::cerr << "QPXF error: " << d.message << "\n";
                return kExitSolverError;
            }
            json << "    {\"kind\": \"qpxf\", \"output_freq_hz\": " << json_number(res.output_frequency_hz)
                 << ", \"transfers\": " << res.transfers.size() << "}";
        }
    }

    json << "\n  ]";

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
            if (!direct_idx.has_value()) {
                const std::string slow = to_lower_str(sig_name);
                if (slow.size() > 3u && slow.rfind("i(", 0) == 0 && slow.back() == ')') {
                    const std::string target_id = slow.substr(2u, slow.size() - 3u);
                    auto node_val_at = [&](const std::vector<double>& vals, spice::core::NodeId nid) -> double {
                        if (nid.is_ground()) return 0.0;
                        const std::size_t u = static_cast<std::size_t>(nid.value - 1u);
                        return (u < vals.size()) ? vals[u] : 0.0;
                    };
                    for (const auto& elem : plan.circuit.elements) {
                        if (const auto* r = std::get_if<spice::core::ResistorSpec>(&elem);
                            r != nullptr && to_lower_str(r->id) == target_id && r->ohms != 0.0) {
                            if (domain == "tran" && last_tran.has_value()) {
                                xs.reserve(last_tran->samples.size());
                                ys.reserve(last_tran->samples.size());
                                for (const auto& s : last_tran->samples) {
                                    xs.push_back(s.time_s);
                                    ys.push_back((node_val_at(s.values, r->p) - node_val_at(s.values, r->n)) / r->ohms);
                                }
                                return !xs.empty();
                            }
                            if (domain == "dc" && last_dc.has_value()) {
                                xs.reserve(last_dc->points.size());
                                ys.reserve(last_dc->points.size());
                                for (const auto& p : last_dc->points) {
                                    xs.push_back(p.sweep_value);
                                    ys.push_back((node_val_at(p.values, r->p) - node_val_at(p.values, r->n)) / r->ohms);
                                }
                                return !xs.empty();
                            }
                        } else if (const auto* c = std::get_if<spice::core::CapacitorSpec>(&elem);
                                   c != nullptr && to_lower_str(c->id) == target_id) {
                            if (domain == "tran" && last_tran.has_value() && !last_tran->samples.empty()) {
                                const std::size_t m = last_tran->samples.size();
                                xs.resize(m);
                                ys.assign(m, 0.0);
                                std::vector<double> vc(m, 0.0);
                                for (std::size_t k = 0; k < m; ++k) {
                                    xs[k] = last_tran->samples[k].time_s;
                                    vc[k] = node_val_at(last_tran->samples[k].values, c->p) -
                                            node_val_at(last_tran->samples[k].values, c->n);
                                }
                                /* Charge-conserving nodal derivative: trapezoidal integral equals C*(v_end - v_start) exactly. */
                                if (m >= 2u) {
                                    const double dt0 = xs[1] - xs[0];
                                    ys[0] = (dt0 > 0.0) ? (c->farads * (vc[1] - vc[0]) / dt0) : 0.0;
                                    for (std::size_t k = 1u; k + 1u < m; ++k) {
                                        const double span = xs[k + 1u] - xs[k - 1u];
                                        ys[k] = (span > 0.0) ? (c->farads * (vc[k + 1u] - vc[k - 1u]) / span) : 0.0;
                                    }
                                    const double dte = xs[m - 1u] - xs[m - 2u];
                                    ys[m - 1u] = (dte > 0.0) ? (c->farads * (vc[m - 1u] - vc[m - 2u]) / dte) : 0.0;
                                }
                                return !xs.empty();
                            }
                        }
                    }
                }
            }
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
            } else if (m.domain == "fft" && last_fft.has_value() && last_fft->magnitude.size() > 1u) {
                const auto& mag = last_fft->magnitude;
                const auto& freqs = last_fft->frequencies_hz;
                const std::size_t n_bins = mag.size();
                std::size_t k_fund = 1u;
                if (last_fft_f0_hz > 0.0) {
                    double best_df = std::abs(freqs[1] - last_fft_f0_hz);
                    for (std::size_t k = 2u; k < n_bins; ++k) {
                        const double df = std::abs(freqs[k] - last_fft_f0_hz);
                        if (df < best_df) {
                            best_df = df;
                            k_fund = k;
                        }
                    }
                } else {
                    for (std::size_t k = 2u; k < n_bins; ++k) {
                        if (mag[k] > mag[k_fund]) k_fund = k;
                    }
                }
                const double p_fund = mag[k_fund] * mag[k_fund];
                if (p_fund >= 1.0e-30) {
                    double p_harm = 0.0;
                    double p_noise = 0.0;
                    double max_spur = 0.0;
                    std::vector<bool> is_harm(n_bins, false);
                    for (std::size_t h = 2u; h <= 10u; ++h) {
                        const std::size_t kh = h * k_fund;
                        if (kh >= n_bins) break;
                        is_harm[kh] = true;
                        p_harm += mag[kh] * mag[kh];
                    }
                    for (std::size_t k = 1u; k < n_bins; ++k) {
                        if (k == k_fund) continue;
                        max_spur = std::max(max_spur, mag[k]);
                        if (!is_harm[k]) p_noise += mag[k] * mag[k];
                    }
                    const double p_dist_noise = p_harm + p_noise;
                    const double sndr = 10.0 * std::log10(p_fund / std::max(p_dist_noise, 1.0e-300));
                    if (m.func == "thd") {
                        val = 10.0 * std::log10(std::max(p_harm, 1.0e-300) / p_fund);
                    } else if (m.func == "sndr") {
                        val = sndr;
                    } else if (m.func == "enob") {
                        val = (sndr - 1.76) / 6.02;
                    } else if (m.func == "sfdr") {
                        val = 20.0 * std::log10(mag[k_fund] / std::max(max_spur, 1.0e-150));
                    } else if (m.func == "snr") {
                        val = 10.0 * std::log10(p_fund / std::max(p_noise, 1.0e-300));
                    }
                }
            } else if (m.func == "trig_targ") {
                std::vector<double> xs1, ys1, xs2, ys2;
                if (m.targ_val.has_value() && extract_series(m.domain, m.targ_signal, xs2, ys2)) {
                    std::optional<double> t1 = m.trig_at_x;
                    if (!t1.has_value() && m.target_val.has_value() && extract_series(m.domain, m.signal, xs1, ys1)) {
                        t1 = find_crossing(
                            xs1, ys1, *m.target_val, m.edge_mode, m.edge_occurrence,
                            merge_min_x(m.from_x, m.td_x), m.to_x);
                    }
                    const auto t2 = find_crossing(
                        xs2, ys2, *m.targ_val, m.targ_edge_mode, m.targ_edge_occurrence,
                        merge_min_x(m.from_x, m.targ_td_x), m.to_x);
                    if (t1.has_value() && t2.has_value()) val = *t2 - *t1;
                }
            } else if ((m.func == "find_when" || m.func == "deriv_when") && (m.target_val.has_value() || m.when_has_rhs_expr)) {
                std::vector<double> c_xs, c_ys, t_xs, t_ys;
                const std::string cond_expr = m.when_has_rhs_expr
                                                  ? ("(" + m.when_signal + ")-(" + m.targ_signal + ")")
                                                  : m.when_signal;
                const double target = m.when_has_rhs_expr ? 0.0 : *m.target_val;
                if (extract_series(m.domain, cond_expr, c_xs, c_ys) &&
                    extract_series(m.domain, m.signal, t_xs, t_ys)) {
                    const auto x_cross = find_crossing(
                        c_xs, c_ys, target, m.edge_mode, m.edge_occurrence, merge_min_x(m.from_x, m.td_x), m.to_x);
                    if (x_cross.has_value()) {
                        val = interp_or_deriv(t_xs, t_ys, *x_cross, m.func == "deriv_when");
                    }
                }
            } else if (m.domain == "op" && last_op.has_value()) {
                double op_v = 0.0;
                if (eval_real_expr_at(m.signal, last_op->values, 0.0, op_v)) val = op_v;
            } else if (m.domain != "fft") {
                std::vector<double> raw_xs, raw_ys;
                const std::string eval_sig = (m.func == "when" && m.when_has_rhs_expr)
                                                 ? ("(" + m.signal + ")-(" + m.targ_signal + ")")
                                                 : m.signal;
                if (extract_series(m.domain, eval_sig, raw_xs, raw_ys)) {
                    if (m.func == "when" && (m.target_val.has_value() || m.when_has_rhs_expr)) {
                        const double target = m.when_has_rhs_expr ? 0.0 : *m.target_val;
                        val = find_crossing(
                            raw_xs, raw_ys, target, m.edge_mode, m.edge_occurrence,
                            merge_min_x(m.from_x, m.td_x), m.to_x);
                    } else if ((m.func == "find" || m.func == "deriv") && m.at_x.has_value()) {
                        val = interp_or_deriv(raw_xs, raw_ys, *m.at_x, m.func == "deriv");
                    } else {
                        /* Apply optional [FROM, TO] windowing with exact linear endpoint clipping
                         * and signed direction (supporting descending DC sweeps like 1 -> -1). */
                        std::vector<double> xs, ys;
                        if (raw_xs.size() == 1u) {
                            xs = raw_xs;
                            ys = raw_ys;
                        } else if (raw_xs.size() >= 2u) {
                            const bool asc_data = (raw_xs.back() >= raw_xs.front());
                            const double data_lo = asc_data ? raw_xs.front() : raw_xs.back();
                            const double data_hi = asc_data ? raw_xs.back() : raw_xs.front();
                            double x0 = m.from_x.value_or(raw_xs.front());
                            double x1 = m.to_x.value_or(raw_xs.back());
                            x0 = std::clamp(x0, data_lo, data_hi);
                            x1 = std::clamp(x1, data_lo, data_hi);
                            auto interp_y = [&](double xq) -> double {
                                for (std::size_t i = 1u; i < raw_xs.size(); ++i) {
                                    const double xa = raw_xs[i - 1u];
                                    const double xb = raw_xs[i];
                                    const double seg_lo = std::min(xa, xb);
                                    const double seg_hi = std::max(xa, xb);
                                    if (xq >= seg_lo && xq <= seg_hi) {
                                        const double dx = xb - xa;
                                        const double t = (std::abs(dx) > 0.0) ? ((xq - xa) / dx) : 0.0;
                                        return raw_ys[i - 1u] + t * (raw_ys[i] - raw_ys[i - 1u]);
                                    }
                                }
                                return raw_ys.back();
                            };
                            if (!m.from_x.has_value() && !m.to_x.has_value()) {
                                xs = raw_xs;
                                ys = raw_ys;
                            } else {
                                const bool forward = (x1 >= x0);
                                xs.push_back(x0);
                                ys.push_back(interp_y(x0));
                                std::vector<std::pair<double, double>> mid;
                                const double win_lo = std::min(x0, x1);
                                const double win_hi = std::max(x0, x1);
                                for (std::size_t i = 0; i < raw_xs.size(); ++i) {
                                    if (raw_xs[i] > win_lo && raw_xs[i] < win_hi) {
                                        mid.emplace_back(raw_xs[i], raw_ys[i]);
                                    }
                                }
                                std::sort(mid.begin(), mid.end(), [forward](const auto& a, const auto& b) {
                                    return forward ? (a.first < b.first) : (a.first > b.first);
                                });
                                for (const auto& [mx, my] : mid) {
                                    if (std::abs(mx - xs.back()) > 0.0) {
                                        xs.push_back(mx);
                                        ys.push_back(my);
                                    }
                                }
                                if (std::abs(x1 - xs.back()) > 0.0) {
                                    xs.push_back(x1);
                                    ys.push_back(interp_y(x1));
                                }
                            }
                        }
                        if (!ys.empty()) {
                            if (m.func == "max") {
                                val = *std::max_element(ys.begin(), ys.end());
                            } else if (m.func == "max_at") {
                                const auto it = std::max_element(ys.begin(), ys.end());
                                val = xs[static_cast<std::size_t>(it - ys.begin())];
                            } else if (m.func == "min") {
                                val = *std::min_element(ys.begin(), ys.end());
                            } else if (m.func == "min_at") {
                                const auto it = std::min_element(ys.begin(), ys.end());
                                val = xs[static_cast<std::size_t>(it - ys.begin())];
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
                                    if (std::abs(span) > 0.0) {
                                        val = integ / span;
                                    } else {
                                        double sum = 0.0;
                                        for (double y : ys) sum += y;
                                        val = sum / static_cast<double>(ys.size());
                                    }
                                } else if (m.func == "rms") {
                                    if (std::abs(span) > 0.0) {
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
    json << "\n}\n";

    if (!json_out_path.empty()) {
        std::ofstream ofs(json_out_path);
        if (!ofs) {
            std::cerr << "error: failed to write JSON output '" << json_out_path << "'\n";
            return kExitUsage;
        }
        ofs << json.str();
    } else {
        std::cout << json.str();
    }

    if (!csv_out_path.empty() && csv_written) {
        std::ofstream ofs(csv_out_path);
        if (!ofs) {
            std::cerr << "error: failed to write CSV output '" << csv_out_path << "'\n";
            return kExitUsage;
        }
        ofs << csv.str();
    }

    return kExitOk;
}
