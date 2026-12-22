#pragma once

#include "core/circuit.hpp"
#include "core/types.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace spice::parser {

/*
 * Native C++20 SPICE3f5 / RSpice-Compatible Netlist Parser & Hierarchical Elaborator.
 *
 * Supports:
 *   - Elements: R, C, L, K, V, I (DC/AC/PULSE/SIN/PWL/EXP/SFFM), E, F, G, H, D, B, S, T,
 *               M (Level 1 + BSIM3v3 LEVEL=49 + BSIM4 LEVEL=54 + OSDI dispatch),
 *               Q (Gummel-Poon NPN/PNP + OSDI dispatch),
 *               J (Shichman-Hodges NJF/PJF + OSDI dispatch),
 *               X (.SUBCKT flattening + .OSDI model dispatch).
 *   - Directives: .SUBCKT/.ENDS, .PARAM, .INCLUDE, .LIB, .GLOBAL, .MODEL (D/SW/NMOS/PMOS/
 *                 NPN/PNP/NJF/PJF/OSDI), .OSDI, .TEMP, .IC, .NODESET, .OPTIONS,
 *                 .PRINT/.PLOT/.SAVE/.PROBE, .MEAS, .END.
 *   - Analyses: .OP, .DC (single & nested 2-source), .AC, .TRAN, .TF, .NOISE, .SENS,
 *               .DCMATCH, .SP, .STB, .PZ, .FOUR, .FFT, .MC, .HB, .PSS, .PAC, .PXF, .PNOISE.
 *
 * Strictly fail-closed: unknown directives, unlisted MOSFET levels, unknown model parameters,
 * unresolved subcircuits, cyclic includes/subckts, and malformed expressions return
 * Diagnostic errors with 1-based source line numbers.
 */

struct OpCommand {
    int reserved{0};
};

enum class DcSweepKind : std::uint8_t {
    Source = 0,
    Temp = 1,
    Param = 2,
};

struct DcCommand {
    DcSweepKind kind{DcSweepKind::Source};
    std::string source_id; /* Source ID, "temp", or lowercase parameter name */
    double start{0.0};
    double stop{0.0};
    double step{0.0};
    std::vector<double> sweep_values; /* Non-empty for DEC/OCT/LIST sweeps */
    /* Optional nested second sweep source (SPICE3f5 .DC src1 start1 stop1 step1 src2 start2 stop2 step2). */
    std::optional<std::string> source2_id;
    double start2{0.0};
    double stop2{0.0};
    double step2{0.0};
    std::vector<double> sweep_values2; /* Non-empty for secondary LIST sweeps */
};

struct AcCommand {
    std::vector<double> frequencies_hz;
};

struct TranCommand {
    double step_s{0.0};
    double stop_s{0.0};
    double max_step_s{0.0};
    bool uic{false};
};

struct TfCommand {
    core::NodeId out_p{0};
    core::NodeId out_n{0};
    std::string input_source_id;
};

struct NoiseCommand {
    core::NodeId out_p{0};
    core::NodeId out_n{0};
    std::string input_source_id;
    std::vector<double> frequencies_hz;
};

struct SensCommand {
    core::NodeId out_p{0};
    core::NodeId out_n{0};
    std::string target_element;
    std::vector<double> ac_frequencies_hz;
};

struct DcMatchCommand {
    core::NodeId out_p{0};
    core::NodeId out_n{0};
    double resistor_rel_sigma{0.01};
};

struct SpPortDecl {
    core::NodeId p{0};
    core::NodeId n{0};
    double z0_ohms{50.0};
};

struct SpCommand {
    std::vector<SpPortDecl> ports;
    std::vector<double> frequencies_hz;
};

struct StbCommand {
    std::string probe_source_id;
    std::vector<double> frequencies_hz;
};

struct PzCommand {
    core::NodeId in_p{0};
    core::NodeId in_n{0};
    core::NodeId out_p{0};
    core::NodeId out_n{0};
    bool compute_poles{true};
    bool compute_zeros{true};
    bool input_is_voltage{false};
};

struct FourCommand {
    double fundamental_hz{0.0};
    std::string signal_id;
    std::vector<std::string> extra_signals;
    std::size_t harmonics{9};
};

struct DistoCommand {
    std::vector<double> frequencies_hz;
    std::optional<double> f2_over_f1;
};

struct FftCommand {
    std::string signal_id;
    std::size_t n_points{1024};
    std::string format{"norm"};
    std::string window{"hann"};
    double fundamental_hz{0.0};
    std::optional<double> start_s;
    std::optional<double> stop_s;
};

struct McCommand {
    std::size_t runs{16};
    std::uint64_t seed{42};
    double resistor_rel_sigma{0.05};
};

struct HbCommand {
    double fundamental_hz{0.0};
    std::size_t harmonics{7};
};

struct PssCommand {
    double fundamental_hz{0.0};
    std::size_t steps_per_period{64};
    double tstab_s{0.0};
};

struct PacCommand {
    double small_signal_freq_hz{0.0};
    std::vector<double> frequencies_hz;
    std::string input_source_id;
    std::string output_signal;
    std::string from_analysis; /* "", "hb", or "pss" */
};

struct PxfCommand {
    double small_signal_freq_hz{0.0};
    core::NodeId out_p{0};
    core::NodeId out_n{0};
    int output_sideband{0};
};

struct PnoiseCommand {
    double small_signal_freq_hz{0.0};
    std::vector<double> frequencies_hz;
    core::NodeId out_p{0};
    core::NodeId out_n{0};
    std::string input_source_id;
    int output_sideband{0};
    int max_sideband{0};
    std::string from_analysis; /* "", "hb", or "pss" */
};

struct QpssCommand {
    double f1_hz{0.0};
    double f2_hz{0.0};
    std::size_t harms1{1};
    std::size_t harms2{1};
};

struct QpacCommand {
    std::vector<double> frequencies_hz;
    std::string input_source_id;
    std::string output_signal;
    int out_k1{0};
    int out_k2{0};
};

struct QpnoiseCommand {
    std::vector<double> frequencies_hz;
    core::NodeId out_p{0};
    core::NodeId out_n{0};
    std::string input_source_id;
    int out_k1{0};
    int out_k2{0};
    int in_k1{0};
    int in_k2{0};
};

struct PstbCommand {
    std::string probe_source_id;
    std::vector<double> frequencies_hz;
    int sideband_index{0};
};

struct EnvelopeCommand {
    double carrier_hz{0.0};
    std::size_t harmonics{3};
    double step_s{0.0};
    double t_stop_s{0.0};
};

struct QpxfCommand {
    double small_signal_freq_hz{0.0};
    core::NodeId out_p{0};
    core::NodeId out_n{0};
    int out_k1{0};
    int out_k2{0};
};

using AnalysisCommand = std::variant<
    OpCommand,
    DcCommand,
    AcCommand,
    TranCommand,
    TfCommand,
    NoiseCommand,
    SensCommand,
    DcMatchCommand,
    SpCommand,
    StbCommand,
    PzCommand,
    FourCommand,
    DistoCommand,
    FftCommand,
    McCommand,
    HbCommand,
    PssCommand,
    PacCommand,
    PxfCommand,
    PnoiseCommand,
    QpssCommand,
    QpacCommand,
    QpnoiseCommand,
    PstbCommand,
    EnvelopeCommand,
    QpxfCommand>;

/* Declarative post-processing measurement:
 *   .MEAS TRAN|DC|AC|OP <name> MAX|MIN|AVG|RMS|INTEG|PP <sig> [FROM=<x0>] [TO=<x1>]
 *   .MEAS TRAN|DC|AC|OP <name> FIND|DERIV <sig> AT=<x>
 *   .MEAS TRAN|DC|AC    <name> WHEN <sig>=<val> [RISE=<n>|FALL=<n>|CROSS=<n>|LAST]
 *   .MEAS TRAN|DC|AC    <name> TRIG <sig1> VAL=<v1> [RISE=|FALL=|CROSS=] TARG <sig2> VAL=<v2> [RISE=|FALL=|CROSS=]
 *   .MEAS TRAN|DC|AC|OP <name> PARAM='<expr>'
 *   .MEAS FFT           <name> THD|SNDR|ENOB|SFDR|SNR <sig>
 */
struct MeasCommand {
    std::string domain;   /* "tran", "dc", "ac", "op", "fft" */
    std::string name;     /* Measurement identifier */
    std::string func;     /* "max", "min", "avg", "rms", "integ", "pp", "find", "find_when", "deriv", "when", "trig_targ", "param", "thd", "sndr", "enob", "sfdr", "snr" */
    std::string signal;   /* Primary signal/expression e.g. "v(out)", "db(v(out))", "v(a)-v(b)", or param expr */
    std::optional<double> at_x;
    std::optional<double> from_x;
    std::optional<double> to_x;
    std::optional<double> td_x;      /* Optional TD=<delay> start threshold for WHEN/TRIG */
    std::optional<double> targ_td_x; /* Optional TD=<delay> start threshold for TARG */
    std::optional<double> trig_at_x; /* Optional TRIG AT=<x> explicit trigger coordinate */
    /* WHEN / TRIG crossing criteria */
    std::string when_signal;        /* For FIND <signal> WHEN <when_signal>=<target_val> */
    std::optional<double> target_val;
    bool when_has_rhs_expr{false};  /* True when WHEN RHS is a signal expression stored in targ_signal */
    std::string edge_mode{"cross"}; /* "cross", "rise", "fall" */
    int edge_occurrence{1};         /* 1-based; -1 = LAST */
    /* Optional TARG crossing criteria (for TRIG ... TARG ... delay/rise/fall time) */
    std::string targ_signal;
    std::optional<double> targ_val;
    std::string targ_edge_mode{"cross"};
    int targ_edge_occurrence{1};
};

struct DeckOptions {
    std::string method; /* "", "trap", "be", "bdf2" */
    std::optional<double> reltol;
    std::optional<double> abstol;
    std::optional<double> vntol;
    std::optional<double> gmin;
    std::optional<std::size_t> itl1;
    std::optional<std::size_t> itl4;
    std::optional<double> defw;
    std::optional<double> defl;
    double temperature_c{27.0};
    double tnom_c{27.0}; /* Nominal model reference temperature (.OPTION TNOM=...) */
    double scale{1.0};   /* Global geometry scale factor (.OPTION SCALE=1e-6 for SKY130/GF180) */
    double zero_resistance_tol_ohms{0.0}; /* Branch-stamped resistor threshold (.OPTIONS device zeroresistancetol=...) */
    double gshunt_siemens{0.0};           /* Recorded .OPTION GSHUNT (not permanently stamped in converged KCL) */
    std::vector<std::pair<core::NodeId, double>> initial_conditions; /* .IC V(...) */
    std::vector<std::pair<std::string, double>> initial_currents;    /* .IC I(L...) */
    std::vector<std::pair<core::NodeId, double>> nodesets;           /* .NODESET */
    std::vector<std::string> saved_signals;                          /* .SAVE / .PROBE / .PRINT */
};

enum class Dialect : std::uint8_t {
    Auto = 0,
    Ngspice = 1,
    Xyce = 2,
    Best = 3,
    Spectre = 4,
};

enum class StepKind : std::uint8_t {
    Param = 0,
    Temp = 1,
};

enum class StepSweepType : std::uint8_t {
    Linear = 0,
    Decade = 1,
    Octave = 2,
    List = 3,
};

struct StepSpec {
    StepKind kind{StepKind::Param};
    std::string target_name; /* lowercase parameter name for Param, "temp" for Temp */
    StepSweepType sweep_type{StepSweepType::Linear};
    double start{0.0};
    double stop{0.0};
    double step_or_points{0.0};
    std::vector<double> list_values;
};

struct DataTableSpec {
    std::string name;
    std::vector<std::string> param_names;
    std::vector<std::vector<double>> rows;
};

struct SpefSummary {
    std::size_t nets_annotated{0};
    std::size_t resistors_added{0};
    std::size_t capacitors_added{0};
    double total_capacitance_f{0.0};
    double total_resistance_ohms{0.0};
};

struct AlterDeck {
    std::string title;
    core::Circuit circuit;
    std::vector<AnalysisCommand> analyses;
    std::vector<MeasCommand> measurements;
    std::vector<StepSpec> steps;
    DeckOptions options;
    std::vector<DataTableSpec> data_tables;
    std::string active_data_table;
};

struct ParsedDeck {
    std::string title;
    core::Circuit circuit;
    std::vector<AnalysisCommand> analyses;
    std::vector<MeasCommand> measurements;
    std::vector<StepSpec> steps;
    DeckOptions options;
    SpefSummary spef_summary;
    Dialect detected_dialect{Dialect::Best};
    std::vector<AlterDeck> alter_decks;
    std::vector<DataTableSpec> data_tables;
    std::string active_data_table;
};

struct ParseOptions {
    std::size_t max_subckt_depth{32};
    std::size_t max_include_depth{16};
    std::uint64_t max_unknowns{1'000'000};
    std::string base_dir; /* Optional directory for resolving relative .INCLUDE / .LIB / .SPEF paths */
    Dialect dialect{Dialect::Auto};
    std::unordered_map<std::string, double> param_overrides; /* Lowercase param overrides (e.g. from .STEP) */
    std::optional<double> temp_override_c;                   /* Optional .STEP TEMP override in Celsius */
};

[[nodiscard]] core::Diagnostic expand_step_values(
    const StepSpec& step,
    std::vector<double>& out_values);

[[nodiscard]] core::Diagnostic parse_spef_and_annotate(
    const std::string& spef_text,
    core::Circuit& circuit,
    SpefSummary& out_summary);

[[nodiscard]] core::Diagnostic parse_spice_deck(
    const std::string& netlist_text,
    ParsedDeck& out_deck,
    const ParseOptions& opts = {});

}  // namespace spice::parser
