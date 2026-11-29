#include "analysis/analyses.hpp"
#include "analysis/arrow_ipc.hpp"
#include "analysis/m2c_analyses.hpp"
#include "devices/linear_devices.hpp"
#include "parser/spice_parser.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace spice::core;
using namespace spice::devices;
using namespace spice::analysis;
using namespace spice::parser;

int g_failures = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        ++g_failures;
    }
}

std::size_t find_sig(const CompiledPlan& plan, const std::string& id) {
    for (std::size_t i = 0; i < plan.signals.size(); ++i) {
        if (plan.signals[i].id == id) return i;
    }
    return plan.signals.size();
}

void test_laplace_sources() {
    /* 1. First-order lowpass H(s) = 1 / (1 + s/1000) across OP, AC, PZ, and TRAN */
    const std::string lp_deck = R"(Laplace 1st-Order Lowpass
.PARAM wc=1000
V1 in 0 DC 1 AC 1 PULSE(0 1 0 1u 1u 10m 20m)
E1 out 0 LAPLACE {V(in)} = {1 / (1 + s/wc)}
Rload out 0 1k
.OP
.AC LIN 2 159.15494309189535 1591.5494309189535
.TRAN 20u 2m
.END
)";
    ParsedDeck deck{};
    check(parse_spice_deck(lp_deck, deck).ok(), "parse Laplace 1st-order deck");
    CompiledPlan plan{};
    check(compile_circuit(deck.circuit, plan).ok(), "compile Laplace 1st-order deck");

    const std::size_t idx_out = find_sig(plan, "v(out)");
    check(idx_out < plan.signals.size(), "Laplace v(out) signal present");

    OpResult op{};
    check(run_op(plan, {}, op).ok(), "Laplace 1st-order OP");
    check(std::abs(op.values[idx_out] - 1.0) < 1.0e-11, "Laplace DC gain H(0)=1.0");

    AcOptions ac_opts{};
    ac_opts.frequencies_hz = {1000.0 / (2.0 * std::numbers::pi), 10000.0 / (2.0 * std::numbers::pi)};
    AcResult ac{};
    check(run_ac(plan, ac_opts, ac).ok(), "Laplace 1st-order AC");
    const auto h1 = ac.points[0].values[idx_out];
    const auto h1_ref = std::complex<double>(0.5, -0.5); /* 1 / (1 + j) */
    check(std::abs(h1 - h1_ref) < 1.0e-10, "Laplace AC at w=wc matches 1/(1+j)");
    const auto h2 = ac.points[1].values[idx_out];
    const auto h2_ref = 1.0 / std::complex<double>(1.0, 10.0);
    check(std::abs(h2 - h2_ref) < 1.0e-10, "Laplace AC at w=10*wc matches 1/(1+10j)");

    /* Pole-zero verification: exact pole at s = -1000 rad/s */
    PzOptions pz_opts{};
    pz_opts.out_p = deck.circuit.get_or_add_node("out");
    pz_opts.out_n = NodeId{0};
    pz_opts.input_source_id = "V1";
    PzResult pz{};
    check(run_pz(plan, pz_opts, pz).ok(), "Laplace .PZ succeeded");
    bool found_pole = false;
    for (const auto& p : pz.poles_rad_per_s) {
        if (std::abs(p.real() + 1000.0) < 1.0e-6 && std::abs(p.imag()) < 1.0e-6) {
            found_pole = true;
        }
    }
    check(found_pole, "Laplace .PZ recovers exact pole s = -1000 rad/s");

    /* Transient step response: v(out, t=1ms) ~= 1 - exp(-1) = 0.6321205588 */
    TransientOptions tr_opts{};
    tr_opts.step_s = 10.0e-6;
    tr_opts.stop_s = 1.0e-3;
    tr_opts.method = IntegrationMethod::Trapezoidal;
    TransientResult tr{};
    check(run_transient(plan, tr_opts, tr).ok(), "Laplace TRAN step response");
    const double v_1ms = tr.samples.back().values[idx_out];
    const double v_ref = 1.0 - std::exp(-1.0);
    check(std::abs(v_1ms - v_ref) < 2.0e-3, "Laplace TRAN 1ms step matches 1 - exp(-1)");

    /* 2. 2nd-order notch filter with direct feedthrough D = 1: H(s) = (s^2 + 1e8) / (s^2 + 1000*s + 1e8) */
    const std::string notch_deck = R"(Laplace 2nd-Order Notch + G-source
V1 in 0 DC 2 AC 1
E1 out 0 in 0 LAPLACE {(s^2 + 1e8) / (s^2 + 1000*s + 1e8)}
G1 g_out 0 LAPLACE {V(in)} = {1e-3 / (1 + s/1e4)}
Rg g_out 0 2k
.OP
.END
)";
    ParsedDeck ndeck{};
    check(parse_spice_deck(notch_deck, ndeck).ok(), "parse 2nd-order notch & G LAPLACE");
    CompiledPlan nplan{};
    check(compile_circuit(ndeck.circuit, nplan).ok(), "compile 2nd-order notch & G LAPLACE");
    const std::size_t n_out = find_sig(nplan, "v(out)");
    const std::size_t g_out = find_sig(nplan, "v(g_out)");

    AcOptions nac_opts{};
    nac_opts.frequencies_hz = {1.0, 10000.0 / (2.0 * std::numbers::pi), 1.0e6};
    AcResult nac{};
    check(run_ac(nplan, nac_opts, nac).ok(), "notch AC");
    check(std::abs(std::abs(nac.points[0].values[n_out]) - 1.0) < 1.0e-4, "notch low-freq gain = 1");
    check(std::abs(nac.points[1].values[n_out]) < 1.0e-10, "notch exact zero at w0=1e4 rad/s");
    check(std::abs(std::abs(nac.points[2].values[n_out]) - 1.0) < 1.0e-3, "notch high-freq feedthrough gain = 1");
    /* G-source: passive current p->n => v(g_out) = -G(s)*Rg*V(in), at w=1e4 |v(g_out)| = 2 / sqrt(2) */
    check(std::abs(std::abs(nac.points[1].values[g_out]) - std::sqrt(2.0)) < 1.0e-6, "G LAPLACE VCCS AC gain");

    /* 3. Fail-closed negative tests: improper H(s)=s and div-by-zero */
    ParsedDeck bad1{};
    check(!parse_spice_deck("Bad\nV1 in 0 1\nE1 out 0 LAPLACE {V(in)} = {s}\n.OP\n.END\n", bad1).ok(),
          "improper Laplace H(s)=s fails closed");
    ParsedDeck bad2{};
    check(!parse_spice_deck("Bad2\nV1 in 0 1\nE1 out 0 LAPLACE {V(in)} = {1 / (s - s)}\n.OP\n.END\n", bad2).ok(),
          "Laplace zero denominator fails closed");
}

void test_data_and_alter() {
    const std::string data_deck = R"(Data Table AC and STEP
.PARAM rtop=1k rbot=1k
.DATA freq_tbl freq
100
1k
10k
.ENDDATA
.DATA corner_tbl rtop rbot
1k 1k
3k 1k
1k 3k
.ENDDATA
V1 in 0 DC 10 AC 1
R1 in out {rtop}
R2 out 0 {rbot}
C1 out 0 100n
.AC DATA=freq_tbl
.STEP DATA=corner_tbl
.END
)";
    ParsedDeck deck{};
    check(parse_spice_deck(data_deck, deck).ok(), "parse .DATA + .AC DATA= + .STEP DATA=");
    check(deck.data_tables.size() == 2u, "parsed 2 .DATA tables");
    check(deck.analyses.size() == 1u, "1 AC analysis from .AC DATA=");
    const auto* ac_cmd = std::get_if<AcCommand>(&deck.analyses[0]);
    check(ac_cmd != nullptr && ac_cmd->frequencies_hz.size() == 3u &&
              std::abs(ac_cmd->frequencies_hz[1] - 1000.0) < 1.0e-9,
          ".AC DATA= populated exact 3 frequencies");
    check(deck.steps.size() == 1u && deck.steps[0].kind == StepKind::Data &&
              deck.steps[0].target_name == "corner_tbl",
          ".STEP DATA= parsed");

    /* Fail-closed unknown .DATA table */
    ParsedDeck bad_dt{};
    check(!parse_spice_deck("Bad\nV1 in 0 1\nR1 in 0 1k\n.AC DATA=missing\n.END\n", bad_dt).ok(),
          "unknown .AC DATA table fails closed");

    /* .ALTER multi-variant deck */
    const std::string alter_deck = R"(Base Divider
.PARAM rval=1k
V1 in 0 DC 12
R1 in out {rval}
R2 out 0 1k
.OP
.ALTER Doubled R1
R1 in out 3k
.ALTER Param Override
.PARAM rval=5k
.END
)";
    std::vector<AlterVariant> variants;
    check(parse_spice_deck_with_alters(alter_deck, variants).ok(), "parse_spice_deck_with_alters");
    check(variants.size() == 3u, "base + 2 .ALTER variants");

    const double expected_vout[3] = {6.0, 3.0, 2.0};
    for (std::size_t i = 0; i < 3u; ++i) {
        CompiledPlan p{};
        check(compile_circuit(variants[i].deck.circuit, p).ok(), "compile .ALTER variant");
        OpResult op{};
        check(run_op(p, {}, op).ok(), "OP on .ALTER variant");
        const std::size_t idx = find_sig(p, "v(out)");
        check(std::abs(op.values[idx] - expected_vout[i]) < 1.0e-9, ".ALTER variant OP matches exact divider");
    }
}

void test_checkpoint_resume_and_arrow_ipc() {
    namespace fs = std::filesystem;
    const fs::path tmp_dir = fs::temp_directory_path() / "spice_v2_m2c_completion_test";
    fs::create_directories(tmp_dir);

    /* Nonlinear diode + RC + hysteretic switch transient: uninterrupted vs checkpoint/resume split */
    const std::string deck_txt = R"(Checkpoint Hysteretic Switch + Diode RC
.MODEL D1N D(IS=1e-14 N=1.0 CJO=5p)
.MODEL SHYST SW(VT=2.5 VH=0.5 RON=10 ROFF=1Meg)
V1 in 0 PULSE(0 5 0 0.4m 0.4m 0.6m 2m)
R1 in mid 1k
D1 mid cap D1N
C1 cap 0 100n
S1 cap swout in 0 SHYST
Rload swout 0 1k
.TRAN 20u 1.2m
.END
)";
    ParsedDeck deck{};
    check(parse_spice_deck(deck_txt, deck).ok(), "parse checkpoint deck");

    CompiledPlan plan_full{};
    check(compile_circuit(deck.circuit, plan_full).ok(), "compile full checkpoint plan");
    TransientOptions full_opts{};
    full_opts.step_s = 20.0e-6;
    full_opts.stop_s = 1.2e-3;
    full_opts.method = IntegrationMethod::Bdf2;
    TransientResult full_res{};
    check(run_transient(plan_full, full_opts, full_res).ok(), "run uninterrupted BDF2 transient");

    /* Part 1: [0, 0.6ms] + save checkpoint to disk */
    CompiledPlan plan_part1{};
    check(compile_circuit(deck.circuit, plan_part1).ok(), "compile part1 plan");
    TransientCheckpoint cp_saved{};
    TransientOptions part1_opts = full_opts;
    part1_opts.stop_s = 0.6e-3;
    part1_opts.save_to = &cp_saved;
    TransientResult part1_res{};
    check(run_transient(plan_part1, part1_opts, part1_res).ok(), "run part1 transient");

    const fs::path cp_path = tmp_dir / "tran.spck";
    check(save_transient_checkpoint(cp_saved, cp_path.string()).ok(), "save checkpoint to disk");

    /* Part 2: load checkpoint from disk into fresh CompiledPlan and resume [0.6ms, 1.2ms] */
    TransientCheckpoint cp_loaded{};
    check(load_transient_checkpoint(cp_path.string(), cp_loaded).ok(), "load checkpoint from disk");

    CompiledPlan plan_part2{};
    check(compile_circuit(deck.circuit, plan_part2).ok(), "compile part2 plan");
    TransientOptions part2_opts = full_opts;
    part2_opts.resume_from = &cp_loaded;
    TransientResult part2_res{};
    check(run_transient(plan_part2, part2_opts, part2_res).ok(), "resume part2 transient");

    check(std::abs(part2_res.samples.back().time_s - full_res.samples.back().time_s) < 1.0e-12,
          "resumed final time matches uninterrupted run");
    double max_diff = 0.0;
    for (std::size_t i = 0; i < full_res.samples.back().values.size(); ++i) {
        max_diff = std::max(max_diff, std::abs(part2_res.samples.back().values[i] - full_res.samples.back().values[i]));
    }
    check(max_diff < 1.0e-10, "resumed BDF2 + hysteretic switch final state matches uninterrupted run (<1e-10)");

    /* Negative checkpoint checks: corrupt byte fails checksum; mismatched circuit fails hash */
    {
        std::ifstream ifs(cp_path, std::ios::binary);
        std::vector<std::uint8_t> raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        raw[raw.size() / 2u] ^= 0xFFu;
        const fs::path bad_cp_path = tmp_dir / "corrupt.spck";
        std::ofstream ofs(bad_cp_path, std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
        ofs.close();
        TransientCheckpoint tmp_cp{};
        check(!load_transient_checkpoint(bad_cp_path.string(), tmp_cp).ok(),
              "corrupted checkpoint file fails closed on checksum");
    }
    {
        ParsedDeck other{};
        check(parse_spice_deck("Other\nV1 a 0 5\nR1 a 0 1k\n.OP\n.END\n", other).ok(), "parse mismatched deck");
        CompiledPlan other_plan{};
        check(compile_circuit(other.circuit, other_plan).ok(), "compile mismatched plan");
        TransientResult dummy{};
        check(!run_transient(other_plan, part2_opts, dummy).ok(),
              "resuming checkpoint on mismatched circuit topology fails closed");
    }

    /* Apache Arrow IPC V5 File round-trip on transient waveform */
    const fs::path arrow_path = tmp_dir / "tran.arrow";
    const ArrowTable tbl = transient_to_arrow_table(plan_full, full_res);
    check(write_arrow_ipc_file(arrow_path.string(), tbl).ok(), "write Arrow IPC V5 file");

    ArrowTable decoded{};
    check(read_arrow_ipc_file(arrow_path.string(), decoded).ok(), "read Arrow IPC V5 file");
    check(decoded.columns.size() == tbl.columns.size(), "Arrow IPC column count preserved");
    check(decoded.num_rows() == tbl.num_rows(), "Arrow IPC row count preserved");
    for (std::size_t c = 0; c < tbl.columns.size(); ++c) {
        check(decoded.columns[c].name == tbl.columns[c].name, "Arrow IPC column name preserved");
        for (std::size_t r = 0; r < tbl.num_rows(); ++r) {
            if (decoded.columns[c].values[r] != tbl.columns[c].values[r]) {
                check(false, "Arrow IPC float64 bit-exact value mismatch");
                break;
            }
        }
    }

    /* Negative Arrow IPC check: truncated/invalid magic fails closed */
    ArrowTable bad_tbl{};
    check(!decode_arrow_ipc_file({'N', 'O', 'T', 'A', 'R', 'R', 'O', 'W'}, bad_tbl).ok(),
          "malformed Arrow IPC bytes fail closed");

    /* CLI end-to-end: --arrow, --checkpoint-save, --checkpoint-load, and .ALTER/.DATA */
#ifdef SPICE_V2_CLI_PATH
    auto run_shell_cmd = [](const std::string& cmd) -> int {
#ifdef _WIN32
        const std::string wrapped = "\"" + cmd + "\"";
        return std::system(wrapped.c_str());
#else
        return std::system(cmd.c_str());
#endif
    };
    const fs::path cli_deck = tmp_dir / "cli_laplace.cir";
    {
        std::ofstream ofs(cli_deck);
        ofs << "CLI Laplace Arrow Checkpoint\n"
            << "V1 in 0 PULSE(0 1 0 1u 1u 1m 2m)\n"
            << "E1 out 0 LAPLACE {V(in)} = {1 / (1 + s/2000)}\n"
            << "R1 out 0 1k\n"
            << ".TRAN 50u 0.5m\n"
            << ".END\n";
    }
    const fs::path cli_arrow = tmp_dir / "cli_out.arrow";
    const fs::path cli_cp = tmp_dir / "cli_cp.spck";
    const fs::path cli_json = tmp_dir / "cli_out.json";
    const std::string cmd1 = std::string("\"") + SPICE_V2_CLI_PATH + "\" run \"" + cli_deck.string() +
                             "\" --arrow \"" + cli_arrow.string() +
                             "\" --checkpoint-save \"" + cli_cp.string() +
                             "\" --json \"" + cli_json.string() + "\"";
    check(run_shell_cmd(cmd1) == 0, "CLI run --arrow --checkpoint-save succeeded");
    ArrowTable cli_decoded{};
    check(read_arrow_ipc_file(cli_arrow.string(), cli_decoded).ok() && cli_decoded.num_rows() >= 10u,
          "CLI --arrow output readable and populated");

    const fs::path cli_deck2 = tmp_dir / "cli_laplace_resume.cir";
    {
        std::ofstream ofs(cli_deck2);
        ofs << "CLI Laplace Arrow Checkpoint\n"
            << "V1 in 0 PULSE(0 1 0 1u 1u 1m 2m)\n"
            << "E1 out 0 LAPLACE {V(in)} = {1 / (1 + s/2000)}\n"
            << "R1 out 0 1k\n"
            << ".TRAN 50u 1.0m\n"
            << ".END\n";
    }
    const fs::path cli_arrow2 = tmp_dir / "cli_out2.arrow";
    const std::string cmd2 = std::string("\"") + SPICE_V2_CLI_PATH + "\" run \"" + cli_deck2.string() +
                             "\" --checkpoint-load \"" + cli_cp.string() +
                             "\" --arrow \"" + cli_arrow2.string() +
                             "\" --json \"" + cli_json.string() + "\"";
    check(run_shell_cmd(cmd2) == 0, "CLI run --checkpoint-load resumed cleanly");
    ArrowTable cli_decoded2{};
    check(read_arrow_ipc_file(cli_arrow2.string(), cli_decoded2).ok() &&
              std::abs(cli_decoded2.columns[0].values.front() - 0.5e-3) < 1.0e-9 &&
              std::abs(cli_decoded2.columns[0].values.back() - 1.0e-3) < 1.0e-9,
          "CLI resumed run spans [0.5ms, 1.0ms]");
#endif

    std::error_code ec;
    fs::remove_all(tmp_dir, ec);
}

}  // namespace

int main() {
    test_laplace_sources();
    test_data_and_alter();
    test_checkpoint_resume_and_arrow_ipc();
    if (g_failures == 0) {
        std::cout << "ALL M2c completion tests (Laplace, .DATA/.ALTER, Checkpoint/Resume, Arrow IPC) PASSED!\n";
        return 0;
    }
    std::cerr << g_failures << " M2c completion test failure(s).\n";
    return 1;
}
