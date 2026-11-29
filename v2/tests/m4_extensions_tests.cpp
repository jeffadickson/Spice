#include "analysis/analyses.hpp"
#include "core/circuit.hpp"
#include "devices/linear_devices.hpp"
#include "mixed/mixed_parser.hpp"
#include "mixed/mixed_signal.hpp"
#include "osdi/model_pack.hpp"
#include "parser/spice_parser.hpp"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(SPICE_V2_USE_CATCH2)
#  include <catch2/catch_test_macros.hpp>
#else
namespace {
int g_failed_checks = 0;
std::vector<std::pair<std::string, void (*)()>>& test_registry() {
    static std::vector<std::pair<std::string, void (*)()>> tests;
    return tests;
}
struct TestRegistrar {
    TestRegistrar(const char* name, void (*fn)()) { test_registry().emplace_back(name, fn); }
};
}  // namespace

#  define SPICE_CAT_IMPL(a, b) a##b
#  define SPICE_CAT(a, b) SPICE_CAT_IMPL(a, b)
#  define TEST_CASE(name, tags)                                                         \
      static void SPICE_CAT(spice_m4e_fn_, __LINE__)();                                 \
      static const TestRegistrar SPICE_CAT(spice_m4e_reg_, __LINE__)(                   \
          name, &SPICE_CAT(spice_m4e_fn_, __LINE__));                                   \
      static void SPICE_CAT(spice_m4e_fn_, __LINE__)()
#  define REQUIRE(expr)                                                                 \
      do {                                                                              \
          if (!(expr)) {                                                                \
              std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " REQUIRE("        \
                        << #expr << ")\n";                                              \
              ++g_failed_checks;                                                        \
              return;                                                                   \
          }                                                                             \
      } while (false)
#endif

using namespace spice::core;
using namespace spice::devices;
using namespace spice::analysis;
using namespace spice::mixed;
using namespace spice::osdi;
using namespace spice::parser;

namespace {

std::string temp_file_path(const std::string& name) {
    return (std::filesystem::temp_directory_path() / name).string();
}

}  // namespace

/* ============================================================================
 * 1. FIPS 180-4 SHA-256 / SHA-512 & RFC 8032 Pure Ed25519 Official Test Vectors
 * ============================================================================ */

TEST_CASE("M4a: FIPS 180-4 SHA-256 and SHA-512 known test vectors", "[m4a][crypto]") {
    const auto empty256 = sha256_bytes(nullptr, 0u);
    REQUIRE(hex_encode(empty256.data(), empty256.size()) ==
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

    const char* abc = "abc";
    const auto abc256 = sha256_bytes(reinterpret_cast<const std::uint8_t*>(abc), 3u);
    REQUIRE(hex_encode(abc256.data(), abc256.size()) ==
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    const auto abc512 = sha512_bytes(reinterpret_cast<const std::uint8_t*>(abc), 3u);
    REQUIRE(hex_encode(abc512.data(), abc512.size()) ==
            "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
            "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");
}

TEST_CASE("M4a: RFC 8032 Section 7.1 Ed25519 test vectors 1, 2, 3 and tamper rejection", "[m4a][crypto][ed25519]") {
    /* RFC 8032 Section 7.1 Test Vector 1 (empty message). */
    Ed25519Seed seed1{};
    REQUIRE(hex_decode("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60", seed1.data(), 32u));
    const Ed25519PublicKey pk1 = ed25519_public_key_from_seed(seed1);
    REQUIRE(hex_encode(pk1.data(), pk1.size()) ==
            "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    const Ed25519Signature sig1 = ed25519_sign(seed1, nullptr, 0u);
    REQUIRE(hex_encode(sig1.data(), sig1.size()) ==
            "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
            "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
    REQUIRE(ed25519_verify(pk1, nullptr, 0u, sig1));

    /* Flip 1 bit of signature -> must reject. */
    Ed25519Signature bad_sig = sig1;
    bad_sig[10] ^= 0x01u;
    REQUIRE(!ed25519_verify(pk1, nullptr, 0u, bad_sig));

    /* Non-canonical S >= L (malleability attack) -> must reject. */
    Ed25519Signature noncanon_sig = sig1;
    noncanon_sig[63] |= 0x20u;
    REQUIRE(!ed25519_verify(pk1, nullptr, 0u, noncanon_sig));

    /* RFC 8032 Section 7.1 Test Vector 2 (1-byte message 0x72). */
    Ed25519Seed seed2{};
    REQUIRE(hex_decode("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb", seed2.data(), 32u));
    const Ed25519PublicKey pk2 = ed25519_public_key_from_seed(seed2);
    REQUIRE(hex_encode(pk2.data(), pk2.size()) ==
            "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c");
    const std::uint8_t msg2[1] = {0x72u};
    const Ed25519Signature sig2 = ed25519_sign(seed2, msg2, 1u);
    REQUIRE(hex_encode(sig2.data(), sig2.size()) ==
            "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
            "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00");
    REQUIRE(ed25519_verify(pk2, msg2, 1u, sig2));
    const std::uint8_t wrong_msg[1] = {0x73u};
    REQUIRE(!ed25519_verify(pk2, wrong_msg, 1u, sig2));

    /* RFC 8032 Section 7.1 Test Vector 3 (2-byte message 0xaf 0x82). */
    Ed25519Seed seed3{};
    REQUIRE(hex_decode("c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7", seed3.data(), 32u));
    const Ed25519PublicKey pk3 = ed25519_public_key_from_seed(seed3);
    REQUIRE(hex_encode(pk3.data(), pk3.size()) ==
            "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025");
    const std::uint8_t msg3[2] = {0xafu, 0x82u};
    const Ed25519Signature sig3 = ed25519_sign(seed3, msg3, 2u);
    REQUIRE(hex_encode(sig3.data(), sig3.size()) ==
            "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac"
            "18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a");
    REQUIRE(ed25519_verify(pk3, msg3, 2u, sig3));
}

/* ============================================================================
 * 2. Fail-Closed Signed OSDI Model-Pack Manifest Verification (ARCH-MOD-002)
 * ============================================================================ */

TEST_CASE("M4a: Signed OSDI model-pack verification succeeds for valid pack and fails closed on tamper", "[m4a][osdi][pack]") {
    const std::string bin_path = SPICE_TEST_OSDI_V04_PATH;
    const std::string manifest_path = temp_file_path("spice_v2_valid_pack.spack");

    Ed25519Seed pub_seed{};
    REQUIRE(hex_decode("0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20", pub_seed.data(), 32u));
    const Ed25519PublicKey pub_key = ed25519_public_key_from_seed(pub_seed);

    Ed25519Seed untrusted_seed{};
    REQUIRE(hex_decode("ff02030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20", untrusted_seed.data(), 32u));
    const Ed25519PublicKey untrusted_key = ed25519_public_key_from_seed(untrusted_seed);

    ModelPackManifest manifest{};
    manifest.pack_id = "spice.test.osdi_v04_pack";
    manifest.version = "1.0.0";
    manifest.license = "Apache-2.0";
    manifest.osdi_abi = "0.4";
    manifest.binary_file = bin_path;
    manifest.models = {"osdi_v04_diode"};

    REQUIRE(sign_model_pack_manifest(manifest, bin_path, pub_seed).ok());
    {
        std::ofstream ofs(manifest_path);
        ofs << serialize_model_pack_manifest(manifest);
    }

    /* Positive: verified against trusted publisher key -> loads live OSDI 0.4 library. */
    VerifiedModelPack verified{};
    REQUIRE(verify_and_load_model_pack(manifest_path, {pub_key}, verified).ok());
    REQUIRE(verified.library != nullptr);
    REQUIRE(verified.library->abi_major() == 0u);
    REQUIRE(verified.library->abi_minor() == 4u);
    REQUIRE(verified.manifest.pack_id == "spice.test.osdi_v04_pack");

    /* Negative 1: empty trusted key list -> fail-closed. */
    VerifiedModelPack neg{};
    REQUIRE(!verify_and_load_model_pack(manifest_path, {}, neg).ok());

    /* Negative 2: untrusted publisher key -> fail-closed. */
    REQUIRE(!verify_and_load_model_pack(manifest_path, {untrusted_key}, neg).ok());

    /* Negative 3: tampered license field in manifest -> Ed25519 signature rejected. */
    const std::string tampered_manifest = temp_file_path("spice_v2_tampered_pack.spack");
    {
        ModelPackManifest bad = manifest;
        bad.license = "MIT";
        std::ofstream ofs(tampered_manifest);
        ofs << serialize_model_pack_manifest(bad);
    }
    REQUIRE(!verify_and_load_model_pack(tampered_manifest, {pub_key}, neg).ok());

    /* Negative 4: tampered binary bytes -> SHA-256 mismatch rejected. */
    const std::string tampered_bin = temp_file_path("spice_v2_tampered_osdi.bin");
    const std::string tampered_bin_manifest = temp_file_path("spice_v2_tampered_bin_pack.spack");
    {
        std::ifstream ifs(bin_path, std::ios::binary);
        std::vector<char> bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        REQUIRE(!bytes.empty());
        bytes[bytes.size() / 2u] ^= 0x55;
        std::ofstream ofs(tampered_bin, std::ios::binary);
        ofs.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    {
        /* Point valid signed manifest to tampered binary without re-signing -> fails signature;
         * also test swapping binary after signing -> fails SHA-256. */
        ModelPackManifest bin_swap = manifest;
        bin_swap.binary_file = tampered_bin;
        REQUIRE(sign_model_pack_manifest(bin_swap, bin_path, pub_seed).ok());
        /* Note: signed against original bin_path hash, while binary_file points to tampered_bin! */
        std::ofstream ofs(tampered_bin_manifest);
        ofs << serialize_model_pack_manifest(bin_swap);
    }
    REQUIRE(!verify_and_load_model_pack(tampered_bin_manifest, {pub_key}, neg).ok());

    /* Negative 5: signed manifest with wrong OSDI ABI ("0.3" vs actual "0.4") -> rejected. */
    const std::string bad_abi_manifest = temp_file_path("spice_v2_bad_abi_pack.spack");
    {
        ModelPackManifest bad_abi = manifest;
        bad_abi.osdi_abi = "0.3";
        REQUIRE(sign_model_pack_manifest(bad_abi, bin_path, pub_seed).ok());
        std::ofstream ofs(bad_abi_manifest);
        ofs << serialize_model_pack_manifest(bad_abi);
    }
    REQUIRE(!verify_and_load_model_pack(bad_abi_manifest, {pub_key}, neg).ok());

    /* Negative 6: signed manifest declaring nonexistent model -> rejected. */
    const std::string bad_model_manifest = temp_file_path("spice_v2_bad_model_pack.spack");
    {
        ModelPackManifest bad_mod = manifest;
        bad_mod.models = {"osdi_v04_diode", "nonexistent_bsim"};
        REQUIRE(sign_model_pack_manifest(bad_mod, bin_path, pub_seed).ok());
        std::ofstream ofs(bad_model_manifest);
        ofs << serialize_model_pack_manifest(bad_mod);
    }
    REQUIRE(!verify_and_load_model_pack(bad_model_manifest, {pub_key}, neg).ok());

    std::filesystem::remove(manifest_path);
    std::filesystem::remove(tampered_manifest);
    std::filesystem::remove(tampered_bin);
    std::filesystem::remove(tampered_bin_manifest);
    std::filesystem::remove(bad_abi_manifest);
    std::filesystem::remove(bad_model_manifest);
}

/* ============================================================================
 * 3. XSPICE-Style Code Models (`A` Elements) & Closed-Loop Mixed Co-Sim
 * ============================================================================ */

TEST_CASE("M4a: XSPICE code-model netlist (d_clock, d_dff, d_inv, adc_bridge, dac_bridge) co-sim", "[m4a][xspice]") {
    /* Analog RC filter driven by V_dac (controlled by XSPICE dac_bridge) and sensed at `vcap` by adc_bridge. */
    const std::string analog_deck =
        "XSPICE Mixed RC Loop\n"
        "V_dac drv 0 0\n"
        "R1 drv vcap 1k\n"
        "C1 vcap 0 1n\n"
        ".END\n";

    ParsedDeck deck;
    REQUIRE(parse_spice_deck(analog_deck, deck).ok());
    CompiledPlan plan;
    REQUIRE(compile_circuit(deck.circuit, plan).ok());

    /* Build lowercase analog node lookup table from parsed deck. */
    std::unordered_map<std::string, NodeId> node_lookup;
    for (std::uint32_t i = 0u; i < deck.circuit.nodes.size(); ++i) {
        std::string nm = deck.circuit.nodes[i];
        for (char& c : nm) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        node_lookup[nm] = NodeId{i};
    }

    /* XSPICE mixed-signal deck: divide-by-2 toggle DFF -> dac_bridge -> RC -> adc_bridge -> inv. */
    const std::string xspice_block =
        "* XSPICE code models\n"
        ".MODEL clk_mod d_clock(period=20u first_edge=2u)\n"
        ".MODEL dff_mod d_dff(clk_delay=1n)\n"
        ".MODEL inv_mod d_inv(rise_delay=1n fall_delay=1n)\n"
        ".MODEL dac_mod dac_bridge(out_low=0.0 out_high=3.3 t_rise=50n t_fall=50n)\n"
        ".MODEL adc_mod adc_bridge(in_low=0.8 in_high=2.0 rise_delay=1n)\n"
        "Aclk clk clk_mod\n"
        "Ainv q q_bar inv_mod\n"
        "Adff q_bar clk q null dff_mod\n"
        "Adac [q] [V_dac] dac_mod\n"
        "Aadc [vcap] [sensed] adc_mod\n"
        "Aout_inv sensed sensed_n inv_mod\n";

    DigitalEngine engine;
    ParsedMixedSystem sys;
    REQUIRE(parse_xspice_mixed_netlist(xspice_block, node_lookup, engine, sys).ok());
    REQUIRE(sys.a2d_connects.size() == 1u);
    REQUIRE(sys.d2a_connects.size() == 1u);

    MixedTransientOptions opts{};
    opts.t_stop_s = 35.0e-6;
    opts.max_step_s = 0.5e-6;
    opts.method = IntegrationMethod::BackwardEuler;

    MixedTransientResult res;
    REQUIRE(run_mixed_transient(plan, engine, sys.a2d_connects, sys.d2a_connects, opts, res).ok());

    /* Verify divide-by-2 toggled Q high at first rising clock edge (2 us), drove RC > 2.0 V,
     * tripped adc_bridge `sensed` high, and inverted `sensed_n` low! */
    REQUIRE(res.a2d_crossings >= 2u);
    REQUIRE(res.d2a_transitions >= 2u);
    const NetId q_id = sys.nets.at("q");
    const NetId sensed_id = sys.nets.at("sensed");
    const NetId sensed_n_id = sys.nets.at("sensed_n");
    REQUIRE(engine.net_history(q_id).size() >= 2u);
    REQUIRE(engine.net_history(sensed_id).size() >= 2u);
    /* At t = 35 us, clk edges were at 2u (rise->q=1), 12u (fall), 22u (rise->q=0), 32u (fall).
     * So by 35 us, q == L0, analog RC discharged < 0.8 V, sensed == L0, sensed_n == L1. */
    REQUIRE(engine.net_value(q_id) == Logic4::L0);
    REQUIRE(engine.net_value(sensed_id) == Logic4::L0);
    REQUIRE(engine.net_value(sensed_n_id) == Logic4::L1);

    /* Unified VCD export contains both analog and digital signals. */
    const std::string vcd = format_mixed_vcd(plan, engine, res);
    REQUIRE(vcd.find("v(vcap)") != std::string::npos);
    REQUIRE(vcd.find("sensed_n") != std::string::npos);
}

/* ============================================================================
 * 4. Verilog-AMS / SV-RNM Digital & `wreal` Module Parser & Co-Simulation
 * ============================================================================ */

TEST_CASE("M4a: Verilog-AMS / SV-RNM module parser with Logic4, posedge DFF, and wreal DAC co-sim", "[m4a][verilog][wreal]") {
    const std::string verilog_src = R"(
        // SystemVerilog-RNM clocked toggle controller + real-number DAC + gain stage
        module rnm_dac_ctrl (
            input logic clk,
            input logic en,
            output logic q,
            output wreal v_dac,
            output wreal v_scaled
        );
            logic d_next;
            assign d_next = (~q) & en;
            always @(posedge clk) begin
                q <= #1n d_next;
            end
            assign v_dac = q ? 3.3 : 0.0;
            assign v_scaled = 0.5 * v_dac + 0.25;
        endmodule
    )";

    DigitalEngine engine;
    ParsedMixedSystem mod;
    REQUIRE(parse_verilog_rnm_module(verilog_src, engine, mod).ok());
    REQUIRE(mod.name == "rnm_dac_ctrl");
    REQUIRE(mod.nets.count("clk") == 1u);
    REQUIRE(mod.nets.count("en") == 1u);
    REQUIRE(mod.nets.count("q") == 1u);
    REQUIRE(mod.wreals.count("v_dac") == 1u);
    REQUIRE(mod.wreals.count("v_scaled") == 1u);

    const NetId clk = mod.nets.at("clk");
    const NetId en = mod.nets.at("en");
    const NetId q = mod.nets.at("q");
    const WrealId v_dac = mod.wreals.at("v_dac");
    const WrealId v_scaled = mod.wreals.at("v_scaled");

    /* Clock period 10 us, first rising edge at 2 us; enable high at t = 0. */
    engine.add_clock("clk_gen", clk, 10.0e-6, 2.0e-6, Logic4::L0);
    engine.schedule_net(en, Logic4::L1, 0.0);

    /* Couple wreal `v_scaled` into an analog RC low-pass filter (tau = 0.2 us). */
    const std::string analog_deck =
        "RNM Wreal RC Filter\n"
        "V_rnm drv 0 0.25\n"
        "R1 drv out 1k\n"
        "C1 out 0 200p\n"
        ".END\n";
    ParsedDeck deck;
    REQUIRE(parse_spice_deck(analog_deck, deck).ok());
    CompiledPlan plan;
    REQUIRE(compile_circuit(deck.circuit, plan).ok());

    D2AConnect wreal_drv{};
    wreal_drv.id = "wreal_to_analog";
    wreal_drv.wreal_net = v_scaled;
    wreal_drv.analog_source_id = "V_rnm";
    wreal_drv.t_rise_s = 10.0e-9;
    wreal_drv.t_fall_s = 10.0e-9;

    MixedTransientOptions opts{};
    opts.t_stop_s = 8.0e-6; /* Captures rising edge at 2 us -> q = 1, v_dac = 3.3, v_scaled = 1.90 V. */
    opts.max_step_s = 0.25e-6;
    opts.method = IntegrationMethod::BackwardEuler;

    MixedTransientResult res;
    REQUIRE(run_mixed_transient(plan, engine, {}, {wreal_drv}, opts, res).ok());

    REQUIRE(engine.net_value(q) == Logic4::L1);
    REQUIRE(std::abs(engine.wreal_value(v_dac) - 3.3) < 1.0e-12);
    REQUIRE(std::abs(engine.wreal_value(v_scaled) - 1.90) < 1.0e-12);

    /* Find v(out) index and check analog RC settled to 1.90 V by t = 8 us (30 time constants after 2 us). */
    std::size_t out_idx = 0u;
    bool found_out = false;
    for (std::size_t i = 0u; i < plan.signals.size(); ++i) {
        if (plan.signals[i].id == "v(out)") {
            out_idx = i;
            found_out = true;
            break;
        }
    }
    REQUIRE(found_out);
    REQUIRE(!res.analog.samples.empty());
    const double v_out_final = res.analog.samples.back().values[out_idx];
    REQUIRE(std::abs(v_out_final - 1.90) < 1.0e-3);
}

#if !defined(SPICE_V2_USE_CATCH2)
int main() {
    for (const auto& [name, fn] : test_registry()) {
        const int before = g_failed_checks;
        fn();
        std::cout << (g_failed_checks == before ? "[PASS] " : "[FAIL] ") << name << "\n";
    }
    if (g_failed_checks != 0) {
        std::cerr << g_failed_checks << " check(s) failed.\n";
        return 1;
    }
    std::cout << "All " << test_registry().size() << " M4a extension tests passed.\n";
    return 0;
}
#endif
