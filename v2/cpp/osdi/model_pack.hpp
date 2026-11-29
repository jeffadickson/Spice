#pragma once

#include "core/types.hpp"
#include "osdi/osdi_loader.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace spice::osdi {

/*
 * Signed OSDI Model-Pack Manifest & Cryptographic Verifier (ARCH-MOD-002, ARCH-CAP-006, PLAN-V2-009).
 *
 * Implements self-contained, zero-external-dependency:
 *   - FIPS 180-4 SHA-256 and SHA-512
 *   - RFC 8032 Pure Ed25519 key derivation, signing, and verification
 *   - Fail-closed model-pack manifest verification (trusted publisher key check, Ed25519 signature
 *     verification over canonical metadata, constant-time SHA-256 binary integrity check, OSDI ABI
 *     match, and declared model symbol verification).
 */

using Sha256Digest = std::array<std::uint8_t, 32>;
using Sha512Digest = std::array<std::uint8_t, 64>;
using Ed25519Seed = std::array<std::uint8_t, 32>;
using Ed25519PublicKey = std::array<std::uint8_t, 32>;
using Ed25519Signature = std::array<std::uint8_t, 64>;

[[nodiscard]] Sha256Digest sha256_bytes(const std::uint8_t* data, std::size_t len) noexcept;
[[nodiscard]] Sha512Digest sha512_bytes(const std::uint8_t* data, std::size_t len) noexcept;
[[nodiscard]] core::Diagnostic sha256_file(const std::string& path, Sha256Digest& out_digest);

[[nodiscard]] std::string hex_encode(const std::uint8_t* data, std::size_t len);
[[nodiscard]] bool hex_decode(const std::string& hex, std::uint8_t* out, std::size_t expected_bytes) noexcept;

/* RFC 8032 Pure Ed25519 operations. */
[[nodiscard]] Ed25519PublicKey ed25519_public_key_from_seed(const Ed25519Seed& seed) noexcept;
[[nodiscard]] Ed25519Signature ed25519_sign(
    const Ed25519Seed& seed,
    const std::uint8_t* message,
    std::size_t message_len) noexcept;
[[nodiscard]] bool ed25519_verify(
    const Ed25519PublicKey& public_key,
    const std::uint8_t* message,
    std::size_t message_len,
    const Ed25519Signature& signature) noexcept;

/* Signed OSDI Model-Pack manifest metadata. */
struct ModelPackManifest {
    std::string pack_id;
    std::string version;
    std::string license;
    std::string osdi_abi;      /* Expected "<major>.<minor>", e.g. "0.3" or "0.4" */
    std::string binary_file;   /* Relative to manifest directory or absolute path */
    std::string binary_sha256; /* 64 lowercase hex chars */
    std::vector<std::string> models;
    std::string publisher_pubkey_hex; /* 64 hex chars (32-byte Ed25519 public key) */
    std::string signature_hex;        /* 128 hex chars (64-byte Ed25519 signature) */
};

struct VerifiedModelPack {
    ModelPackManifest manifest;
    std::string resolved_binary_path;
    std::shared_ptr<OsdiLibrary> library;
};

/* Deterministic canonical payload signed by Ed25519. */
[[nodiscard]] std::string canonical_model_pack_payload(const ModelPackManifest& manifest);

/* Parse and serialize manifest text (key = "value" lines). */
[[nodiscard]] core::Diagnostic parse_model_pack_manifest(
    const std::string& text,
    ModelPackManifest& out_manifest);
[[nodiscard]] std::string serialize_model_pack_manifest(const ModelPackManifest& manifest);

/*
 * Hash the binary on disk, compute publisher public key and Ed25519 signature over the canonical
 * manifest payload, and populate binary_sha256 / publisher_pubkey_hex / signature_hex.
 */
[[nodiscard]] core::Diagnostic sign_model_pack_manifest(
    ModelPackManifest& manifest,
    const std::string& binary_path_on_disk,
    const Ed25519Seed& publisher_seed);

/*
 * Verify a signed model-pack manifest and load its OSDI library (fail-closed):
 *   1. Parses manifest and checks all required fields.
 *   2. Enforces publisher public key is present in `trusted_pubkeys` (must be non-empty).
 *   3. Verifies Ed25519 signature over canonical payload.
 *   4. Computes SHA-256 of the binary file and compares constant-time against `binary_sha256`.
 *   5. Loads the OSDI shared library and confirms runtime ABI version and declared models match.
 */
[[nodiscard]] core::Diagnostic verify_and_load_model_pack(
    const std::string& manifest_path,
    const std::vector<Ed25519PublicKey>& trusted_pubkeys,
    VerifiedModelPack& out_pack);

}  // namespace spice::osdi
