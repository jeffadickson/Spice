#include "core/circuit.hpp"
#include "core/model_pack.hpp"
#include "devices/linear_devices.hpp"
#include "mixed/mixed_signal.hpp"
#include "spice/capi.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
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
      static void SPICE_CAT(spice_m4_fn_, __LINE__)();                                  \
      static const TestRegistrar SPICE_CAT(spice_m4_reg_, __LINE__)(                    \
          name, &SPICE_CAT(spice_m4_fn_, __LINE__));                                    \
      static void SPICE_CAT(spice_m4_fn_, __LINE__)()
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

namespace {

using namespace spice;
using namespace spice::mixed;

std::size_t find_signal(const devices::CompiledPlan& plan, const std::string& id) {
    for (std::size_t i = 0; i < plan.signals.size(); ++i) {
        if (plan.signals[i].id == id) return i;
    }
    return plan.signals.size();
}

}  // namespace

TEST_CASE("IEEE 1364 4-state Logic4 truth tables, combinational gates, and rising-edge DFF", "[m4][digital]") {
    REQUIRE(logic4_char(Logic4::L0) == '0');
    REQUIRE(logic4_char(Logic4::L1) == '1');
    REQUIRE(logic4_char(Logic4::X) == 'x');
    REQUIRE(logic4_char(Logic4::Z) == 'z');

    // Controlling-value semantics: 0 & X = 0, 1 | X = 1, 1 & X = X, 0 | X = X.
    REQUIRE(logic_and(Logic4::L0, Logic4::X) == Logic4::L0);
    REQUIRE(logic_and(Logic4::L1, Logic4::X) == Logic4::X);
    REQUIRE(logic_or(Logic4::L1, Logic4::Z) == Logic4::L1);
    REQUIRE(logic_or(Logic4::L0, Logic4::Z) == Logic4::X);
    REQUIRE(logic_nand(Logic4::L1, Logic4::L1) == Logic4::L0);
    REQUIRE(logic_nor(Logic4::L0, Logic4::L0) == Logic4::L1);
    REQUIRE(logic_xor(Logic4::L1, Logic4::L0) == Logic4::L1);
    REQUIRE(logic_xor(Logic4::L1, Logic4::L1) == Logic4::L0);
    REQUIRE(logic_not(Logic4::Z) == Logic4::X);

    // 2-stage toggle DFF divider (q_bar -> d) clocked at 1 MHz.
    DigitalEngine dig;
    const auto clk = dig.add_net("clk", Logic4::L0);
    const auto q = dig.add_net("q", Logic4::L0);
    const auto q_bar = dig.add_net("q_bar", Logic4::L1);
    dig.add_clock("CLK1", clk, 1.0e-6, 0.5e-6, Logic4::L0);
    dig.add_dff("U_DFF", clk, q_bar, q, q_bar, 5.0e-9);

    dig.initialize(3.0e-6);
    dig.advance_to(0.6e-6); /* After 1st rising edge at 0.5 us */
    REQUIRE(dig.net_value(q) == Logic4::L1);
    REQUIRE(dig.net_value(q_bar) == Logic4::L0);

    dig.advance_to(1.6e-6); /* After 2nd rising edge at 1.5 us */
    REQUIRE(dig.net_value(q) == Logic4::L0);
    REQUIRE(dig.net_value(q_bar) == Logic4::L1);

    dig.advance_to(2.6e-6); /* After 3rd rising edge at 2.5 us */
    REQUIRE(dig.net_value(q) == Logic4::L1);
}

TEST_CASE("Mixed-signal Schmitt-trigger RC relaxation oscillator co-simulation and unified VCD export", "[m4][mixed][vcd]") {
    const core::NodeId gnd{0};

    // Analog RC network: Vdrv (driven by D2A) -> R1 (1k) -> cap (1 nF to gnd), tau = 1 us.
    core::Circuit c;
    c.name = "mixed_relaxation_osc";
    const auto n_drv = c.get_or_add_node("drv");
    const auto n_cap = c.get_or_add_node("cap");
    c.elements.push_back(core::VoltageSourceSpec{"Vdrv", n_drv, gnd, 0.0, {0.0, 0.0}, std::nullopt});
    c.elements.push_back(core::ResistorSpec{"R1", n_drv, n_cap, 1000.0});
    c.elements.push_back(core::CapacitorSpec{"C1", n_cap, gnd, 1.0e-9, std::nullopt});

    devices::CompiledPlan plan;
    REQUIRE(devices::compile_circuit(c, plan).ok());

    // Digital feedback loop: A2D Schmitt trigger (0.8V..2.5V) -> NOT gate (10 ns) -> D2A (0V..3.3V, 5 ns ramp).
    DigitalEngine dig;
    const auto n_cmp = dig.add_net("cmp", Logic4::L0);
    const auto n_out = dig.add_net("drv_dig", Logic4::L1);
    dig.add_gate("U_INV", GateKind::Not, {n_cmp}, n_out, 10.0e-9);

    const std::vector<A2DConnect> a2d = {
        A2DConnect{"A2D_SCHMITT", n_cap, gnd, n_cmp, 0.8, 2.5, 0.0},
    };
    const std::vector<D2AConnect> d2a = {
        D2AConnect{"D2A_DRV", n_out, std::nullopt, "Vdrv", 0.0, 3.3, 1.65, 5.0e-9, 5.0e-9},
    };

    MixedTransientOptions opts{};
    opts.t_stop_s = 12.0e-6;
    opts.max_step_s = 50.0e-9;
    opts.method = analysis::IntegrationMethod::Trapezoidal;

    MixedTransientResult res;
    REQUIRE(run_mixed_transient(plan, dig, a2d, d2a, opts, res).ok());

    // Genuine self-oscillating mixed-signal loop: multiple A2D crossings and D2A transitions!
    REQUIRE(res.a2d_crossings >= 6u);
    REQUIRE(res.d2a_transitions >= 6u);
    REQUIRE(res.digital_events >= 12u);

    const std::size_t idx_cap = find_signal(plan, "v(cap)");
    double v_min = 1e9, v_max = -1e9;
    for (const auto& s : res.analog.samples) {
        v_min = std::min(v_min, s.values[idx_cap]);
        v_max = std::max(v_max, s.values[idx_cap]);
    }
    REQUIRE(v_max > 2.45 && v_max < 3.35);
    REQUIRE(v_min < 0.85 && v_min > -0.05);

    // Unified IEEE 1364 VCD output includes both analog real signals and digital wire signals.
    const std::string vcd = format_mixed_vcd(plan, dig, res);
    REQUIRE(vcd.find("$var real 64") != std::string::npos);
    REQUIRE(vcd.find("v(cap)") != std::string::npos);
    REQUIRE(vcd.find("$var wire 1") != std::string::npos);
    REQUIRE(vcd.find("drv_dig") != std::string::npos);
    REQUIRE(vcd.find("$enddefinitions $end") != std::string::npos);
}

namespace {

struct SarState {
    int current_bit{5};
    int code_acc{0};
    bool done{false};
};

bool run_sar_conversion_helper(double v_in, double v_ref_val, int n_bits, int& out_code) {
    const core::NodeId gnd{0};
    // Analog front-end: Vin (input), Vdac (Wreal D2A driver) -> Rdac (1k) -> Cdac (10pF, tau = 10 ns).
    core::Circuit c;
    c.name = "sar_adc_6bit";
    const auto n_vin = c.get_or_add_node("vin");
    const auto n_dac_src = c.get_or_add_node("dac_src");
    const auto n_dac = c.get_or_add_node("dac");
    c.elements.push_back(core::VoltageSourceSpec{"Vin", n_vin, gnd, v_in, {0.0, 0.0}, std::nullopt});
    c.elements.push_back(core::VoltageSourceSpec{"Vdac", n_dac_src, gnd, 0.5 * v_ref_val, {0.0, 0.0}, std::nullopt});
    c.elements.push_back(core::ResistorSpec{"Rdac", n_dac_src, n_dac, 1000.0});
    c.elements.push_back(core::CapacitorSpec{"Cdac", n_dac, gnd, 10.0e-12, std::nullopt});

    devices::CompiledPlan plan;
    if (!devices::compile_circuit(c, plan).ok()) return false;

    DigitalEngine dig;
    const auto clk = dig.add_net("clk", Logic4::L0);
    const auto cmp = dig.add_net("cmp", Logic4::L0);
    const auto dac_wreal = dig.add_wreal("dac_wreal", 0.5 * v_ref_val);
    std::vector<NetId> bits;
    for (int b = 0; b < n_bits; ++b) {
        bits.push_back(dig.add_net("bit" + std::to_string(b), Logic4::L0));
    }

    // 1 MHz SAR clock: rising edges at 0.5, 1.5, 2.5, 3.5, 4.5, 5.5 us (500 ns = 50*tau settling per bit).
    dig.add_clock("SAR_CLK", clk, 1.0e-6, 0.5e-6, Logic4::L0);

    auto st = std::make_shared<SarState>();
    st->current_bit = n_bits - 1;
    dig.add_callback("U_SAR_FSM", {clk}, {}, [st, clk, cmp, dac_wreal, bits, v_ref_val](DigitalEngine& eng, double now_s) {
        if (eng.net_value(clk) != Logic4::L1 || st->done) return;
        const int bit = st->current_bit;
        const bool keep = (eng.net_value(cmp) == Logic4::L1);
        if (keep) {
            st->code_acc |= (1 << bit);
            eng.schedule_net(bits[static_cast<std::size_t>(bit)], Logic4::L1, now_s + 2.0e-9);
        } else {
            eng.schedule_net(bits[static_cast<std::size_t>(bit)], Logic4::L0, now_s + 2.0e-9);
        }
        if (bit == 0) {
            st->done = true;
            const double final_dac = (static_cast<double>(st->code_acc) / 64.0) * v_ref_val;
            eng.schedule_wreal(dac_wreal, final_dac, now_s + 5.0e-9);
        } else {
            st->current_bit = bit - 1;
            const int trial_code = st->code_acc | (1 << st->current_bit);
            const double next_dac = (static_cast<double>(trial_code) / 64.0) * v_ref_val;
            eng.schedule_wreal(dac_wreal, next_dac, now_s + 5.0e-9);
        }
    });

    // Analog comparator A2D: v(vin) - v(dac) >= 0 -> cmp = '1', < 0 -> cmp = '0'.
    const std::vector<A2DConnect> a2d = {
        A2DConnect{"A2D_CMP", n_vin, n_dac, cmp, 0.0, 0.0, 1.0e-9},
    };
    // Wreal D2A DAC driver with 5 ns linear slew ramp.
    const std::vector<D2AConnect> d2a = {
        D2AConnect{"D2A_DAC", std::nullopt, dac_wreal, "Vdac", 0.0, v_ref_val, 0.5 * v_ref_val, 5.0e-9, 5.0e-9},
    };

    MixedTransientOptions opts{};
    opts.t_stop_s = 6.2e-6;
    opts.max_step_s = 25.0e-9;
    opts.method = analysis::IntegrationMethod::BackwardEuler;

    MixedTransientResult res;
    if (!run_mixed_transient(plan, dig, a2d, d2a, opts, res).ok()) return false;
    if (!st->done) return false;

    int decoded = 0;
    for (int b = 0; b < n_bits; ++b) {
        if (dig.net_value(bits[static_cast<std::size_t>(b)]) == Logic4::L1) {
            decoded |= (1 << b);
        }
    }
    out_code = decoded;
    return true;
}

}  // namespace

TEST_CASE("Full 6-bit mixed-signal SAR ADC recovers exact quantized digital codes across input range", "[m4][mixed][sar_adc]") {
    constexpr double v_ref = 3.2; /* 6-bit LSB = 3.2 / 64 = 0.05 V */
    constexpr int n_bits = 6;

    // Verify 3 distinct input voltages across the 0..3.2 V range (LSB = 0.05 V).
    const std::vector<std::pair<double, int>> cases = {
        {0.425, 8},   /* 8 * 0.05 = 0.400 V <= 0.425 V < 0.450 V */
        {1.625, 32},  /* 32 * 0.05 = 1.600 V <= 1.625 V < 1.650 V */
        {2.875, 57},  /* 57 * 0.05 = 2.850 V <= 2.875 V < 2.900 V */
    };
    for (const auto& [vin, expected_code] : cases) {
        int actual_code = -1;
        REQUIRE(run_sar_conversion_helper(vin, v_ref, n_bits, actual_code));
        REQUIRE(actual_code == expected_code);
    }
}

TEST_CASE("Wave 11: M4a FIPS 180-4 SHA-256/512 and RFC 8032 Ed25519 vectors 1-3 with strict canonical verification", "[m4][crypto][ed25519]") {
    using namespace spice::core;
    auto sha256_str = [](std::string_view s) {
        std::span<const std::uint8_t> sp(reinterpret_cast<const std::uint8_t*>(s.data()), s.size());
        return bytes_to_hex(sha256(sp));
    };
    auto sha512_str = [](std::string_view s) {
        std::span<const std::uint8_t> sp(reinterpret_cast<const std::uint8_t*>(s.data()), s.size());
        return bytes_to_hex(sha512(sp));
    };

    /* NIST FIPS 180-4 SHA-256 vectors */
    REQUIRE(sha256_str("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    REQUIRE(sha256_str("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    REQUIRE(sha256_str("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    /* NIST FIPS 180-4 SHA-512 vectors */
    REQUIRE(sha512_str("") ==
            "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce"
            "47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e");
    REQUIRE(sha512_str("abc") ==
            "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
            "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f");

    /* RFC 8032 Section 7.1 Ed25519 Test Vectors 1, 2, and 3 */
    struct Rfc8032Vector {
        const char* seed_hex;
        const char* pub_hex;
        const char* msg_hex;
        const char* sig_hex;
    };
    const Rfc8032Vector vectors[] = {
        {
            "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60",
            "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a",
            "",
            "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
            "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b",
        },
        {
            "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb",
            "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c",
            "72",
            "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
            "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00",
        },
        {
            "c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7",
            "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025",
            "af82",
            "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac"
            "18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a",
        },
    };

    for (const auto& v : vectors) {
        Ed25519Seed seed{};
        Ed25519PublicKey exp_pub{}, got_pub{}, derived_pub{};
        Ed25519Signature exp_sig{}, got_sig{};
        REQUIRE(hex_to_bytes(v.seed_hex, seed));
        REQUIRE(hex_to_bytes(v.pub_hex, exp_pub));
        REQUIRE(hex_to_bytes(v.sig_hex, exp_sig));

        const std::string_view mh(v.msg_hex);
        std::vector<std::uint8_t> msg(mh.size() / 2u);
        if (!msg.empty()) REQUIRE(hex_to_bytes(mh, msg));

        ed25519_derive_public_key(seed, derived_pub);
        REQUIRE(bytes_to_hex(derived_pub) == v.pub_hex);

        ed25519_sign(seed, msg, got_pub, got_sig);
        REQUIRE(bytes_to_hex(got_pub) == v.pub_hex);
        REQUIRE(bytes_to_hex(got_sig) == v.sig_hex);
        REQUIRE(ed25519_verify(exp_pub, msg, exp_sig));

        /* Single-bit tamper rejection on signature */
        Ed25519Signature bad_sig = exp_sig;
        bad_sig[0] ^= 0x01u;
        REQUIRE(!ed25519_verify(exp_pub, msg, bad_sig));

        /* Single-bit tamper rejection on public key */
        Ed25519PublicKey bad_pub = exp_pub;
        bad_pub[0] ^= 0x01u;
        REQUIRE(!ed25519_verify(bad_pub, msg, exp_sig));

        /* Single-bit tamper rejection on message */
        std::vector<std::uint8_t> bad_msg = msg;
        if (bad_msg.empty()) bad_msg.push_back(0x01u);
        else bad_msg[0] ^= 0x01u;
        REQUIRE(!ed25519_verify(exp_pub, bad_msg, exp_sig));

        /* Non-canonical scalar S = L must be rejected (malleability guard). */
        Ed25519Signature noncanon_sig = exp_sig;
        const std::array<std::uint8_t, 32> order_l = {
            0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58,
            0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10
        };
        std::uint32_t carry = 0u;
        for (std::size_t i = 0; i < 32u; ++i) {
            const std::uint32_t sum = static_cast<std::uint32_t>(noncanon_sig[32u + i]) +
                                      static_cast<std::uint32_t>(order_l[i]) + carry;
            noncanon_sig[32u + i] = static_cast<std::uint8_t>(sum & 0xffu);
            carry = sum >> 8u;
        }
        REQUIRE(!ed25519_verify(exp_pub, msg, noncanon_sig));
    }
}

TEST_CASE("Wave 11: M4a signed model pack verification rejects tamper, traversal, symlink, missing, and untrusted keys", "[m4][model_pack][capi]") {
    namespace fs = std::filesystem;
    using namespace spice::core;

    const fs::path base = fs::temp_directory_path() / "spice_v2_m4_pack_test";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(base / "models", ec);
    const fs::path outside_file = base / "outside.va";
    const fs::path pack_dir = base / "pack";
    fs::create_directories(pack_dir / "models", ec);

    auto write_str = [](const fs::path& p, const std::string& content) {
        std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
        ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    };
    auto sha_str = [](const std::string& content) {
        return bytes_to_hex(sha256(std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(content.data()), content.size())));
    };

    const std::string diode_va = "module diode_stub(a,c); endmodule\n";
    const std::string params_lib = ".PARAM RS=1.2\n";
    write_str(outside_file, "secret\n");
    write_str(pack_dir / "models" / "diode.va", diode_va);
    write_str(pack_dir / "models" / "params.lib", params_lib);

    Ed25519Seed seed{};
    Ed25519Seed untrusted_seed{};
    REQUIRE(hex_to_bytes("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60", seed));
    REQUIRE(hex_to_bytes("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb", untrusted_seed));

    Ed25519PublicKey pub{}, untrusted_pub{};
    ed25519_derive_public_key(seed, pub);
    ed25519_derive_public_key(untrusted_seed, untrusted_pub);
    const std::string pub_hex = bytes_to_hex(pub);
    const std::string untrusted_hex = bytes_to_hex(untrusted_pub);

    auto sign_manifest = [&](const fs::path& dir, const std::string& manifest_json) {
        write_str(dir / "manifest.json", manifest_json);
        Ed25519PublicKey tmp_pub{};
        Ed25519Signature sig{};
        ed25519_sign(
            seed,
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(manifest_json.data()), manifest_json.size()),
            tmp_pub,
            sig);
        write_str(dir / "manifest.sig", bytes_to_hex(sig));
    };

    const std::string valid_manifest =
        "{\"pack_id\":\"cleanroom-diode\",\"version\":\"1.0.0\",\"signer_key_id\":\"k1\",\"files\":["
        "{\"path\":\"models/diode.va\",\"sha256\":\"" + sha_str(diode_va) + "\"},"
        "{\"path\":\"models/params.lib\",\"sha256\":\"" + sha_str(params_lib) + "\"}"
        "]}";
    sign_manifest(pack_dir, valid_manifest);

    /* 1. Valid pack via C++ API and C-API */
    {
        const auto ok_res = verify_model_pack(pack_dir.string(), {pub_hex});
        REQUIRE(ok_res.valid);
        REQUIRE(ok_res.pack_id == "cleanroom-diode");
        REQUIRE(ok_res.files.size() == 2u);
        REQUIRE(ok_res.files[0].ok && ok_res.files[1].ok);

        char json_buf[4096]{};
        const spice_status_t st = spice_verify_model_pack_json(
            pack_dir.string().c_str(), pub_hex.c_str(), json_buf, sizeof(json_buf));
        REQUIRE(st == SPICE_STATUS_OK);
        const std::string j(json_buf);
        REQUIRE(j.find("\"valid\":true") != std::string::npos);
        REQUIRE(j.find("\"pack_id\":\"cleanroom-diode\"") != std::string::npos);
    }

    /* 2. Untrusted pubkey */
    {
        const auto bad = verify_model_pack(pack_dir.string(), {untrusted_hex});
        REQUIRE(!bad.valid);
        char json_buf[4096]{};
        const spice_status_t st = spice_verify_model_pack_json(
            pack_dir.string().c_str(), untrusted_hex.c_str(), json_buf, sizeof(json_buf));
        REQUIRE(st == SPICE_STATUS_INVALID_ARGUMENT);
        REQUIRE(std::string(json_buf).find("\"valid\":false") != std::string::npos);
    }

    /* 3. Tampered file */
    {
        write_str(pack_dir / "models" / "diode.va", diode_va + "// tampered\n");
        const auto bad = verify_model_pack(pack_dir.string(), {pub_hex});
        REQUIRE(!bad.valid);
        write_str(pack_dir / "models" / "diode.va", diode_va);
    }

    /* 4. Tampered manifest */
    {
        write_str(pack_dir / "manifest.json", valid_manifest + " ");
        const auto bad = verify_model_pack(pack_dir.string(), {pub_hex});
        REQUIRE(!bad.valid);
        sign_manifest(pack_dir, valid_manifest);
    }

    /* 5. Missing file */
    {
        fs::remove(pack_dir / "models" / "params.lib", ec);
        const auto bad = verify_model_pack(pack_dir.string(), {pub_hex});
        REQUIRE(!bad.valid);
        write_str(pack_dir / "models" / "params.lib", params_lib);
    }

    /* 6. Path traversal ../outside.va in signed manifest */
    {
        const std::string trav_manifest =
            "{\"pack_id\":\"trav\",\"version\":\"1.0.0\",\"signer_key_id\":\"k1\",\"files\":["
            "{\"path\":\"../outside.va\",\"sha256\":\"" + sha_str("secret\n") + "\"}"
            "]}";
        sign_manifest(pack_dir, trav_manifest);
        const auto bad = verify_model_pack(pack_dir.string(), {pub_hex});
        REQUIRE(!bad.valid);
    }

    /* 7. Symlink escape inside pack */
    {
        const fs::path sym_path = pack_dir / "models" / "escape.va";
        fs::remove(sym_path, ec);
        fs::create_symlink(outside_file, sym_path, ec);
        if (!ec) {
            const std::string sym_manifest =
                "{\"pack_id\":\"sym\",\"version\":\"1.0.0\",\"signer_key_id\":\"k1\",\"files\":["
                "{\"path\":\"models/escape.va\",\"sha256\":\"" + sha_str("secret\n") + "\"}"
                "]}";
            sign_manifest(pack_dir, sym_manifest);
            const auto bad = verify_model_pack(pack_dir.string(), {pub_hex});
            REQUIRE(!bad.valid);
        }
    }

    fs::remove_all(base, ec);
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
    std::cout << "All " << test_registry().size() << " M4a mixed-signal co-simulation tests passed.\n";
    return 0;
}
#endif
