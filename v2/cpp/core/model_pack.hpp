#pragma once

#include "core/types.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace spice::core {

using Sha256Digest = std::array<std::uint8_t, 32>;
using Sha512Digest = std::array<std::uint8_t, 64>;
using Ed25519PublicKey = std::array<std::uint8_t, 32>;
using Ed25519Seed = std::array<std::uint8_t, 32>;
using Ed25519Signature = std::array<std::uint8_t, 64>;

/* Clean-room FIPS 180-4 SHA-256 and SHA-512 digests (zero external crypto dependencies). */
[[nodiscard]] Sha256Digest sha256(std::span<const std::uint8_t> data);
[[nodiscard]] Sha512Digest sha512(std::span<const std::uint8_t> data);

/* Lowercase hexadecimal encoding/decoding helpers. */
[[nodiscard]] std::string bytes_to_hex(std::span<const std::uint8_t> bytes);
[[nodiscard]] bool hex_to_bytes(std::string_view hex, std::span<std::uint8_t> out_bytes) noexcept;

/*
 * Clean-room RFC 8032 Ed25519 signing and strict verification.
 * - ed25519_verify enforces canonical public-key y-coordinate (< 2^255-19)
 *   and canonical signature scalar S (< L), rejecting malleable signatures.
 */
void ed25519_derive_public_key(const Ed25519Seed& seed, Ed25519PublicKey& out_pubkey);
void ed25519_sign(
    const Ed25519Seed& seed,
    std::span<const std::uint8_t> message,
    Ed25519PublicKey& out_pubkey,
    Ed25519Signature& out_signature);
[[nodiscard]] bool ed25519_verify(
    const Ed25519PublicKey& pubkey,
    std::span<const std::uint8_t> message,
    const Ed25519Signature& signature);

struct ModelPackFileReport {
    std::string path;
    std::string expected_sha256;
    std::string actual_sha256;
    std::uint64_t size_bytes{0};
    bool ok{false};
    std::string error;
};

struct ModelPackVerificationResult {
    bool valid{false};
    std::string pack_id;
    std::string version;
    std::string signer_key_id;
    std::string matched_pubkey_hex;
    std::string manifest_sha256;
    std::string error;
    std::vector<ModelPackFileReport> files;
};

/*
 * Verify an immutable Ed25519-signed model pack directory containing:
 *   - manifest.json: {"pack_id":"...","version":"...","signer_key_id":"...","files":[{"path":"...","sha256":"..."}]}
 *   - manifest.sig:  64 raw bytes or 128 hex characters (Ed25519 signature over exact manifest.json bytes)
 *
 * Security invariants enforced (fail-closed):
 *   - Signature must verify against at least one trusted public key in trusted_pubkeys_hex.
 *   - Manifest file paths must be relative POSIX paths with no '.', '..', '\\', or drive prefix.
 *   - Symlinks and canonical paths escaping pack_dir are rejected.
 *   - Every listed file must exist as a regular file and match its SHA-256 digest exactly.
 */
[[nodiscard]] ModelPackVerificationResult verify_model_pack(
    const std::string& pack_dir,
    const std::vector<std::string>& trusted_pubkeys_hex);

/* Serialize ModelPackVerificationResult to RFC 8259 JSON. */
[[nodiscard]] std::string model_pack_result_to_json(const ModelPackVerificationResult& result);

}  // namespace spice::core
