#include "core/model_pack.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace spice::core {

namespace {

/* ==================== Clean-Room FIPS 180-4 SHA-256 ==================== */

constexpr std::array<std::uint32_t, 64> kSha256K = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

constexpr std::uint32_t rotr32(std::uint32_t x, unsigned n) noexcept {
    return (x >> n) | (x << (32u - n));
}

constexpr std::uint64_t rotr64(std::uint64_t x, unsigned n) noexcept {
    return (x >> n) | (x << (64u - n));
}

/* ==================== Clean-Room FIPS 180-4 SHA-512 ==================== */

constexpr std::array<std::uint64_t, 80> kSha512K = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
    0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL
};

/* ==================== Portable Clean-Room Ed25519 (RFC 8032) ==================== */
/* Radix-2^16 representation: 16 signed 64-bit limbs, fully ISO C++26 (no __int128). */
using Fe = std::array<std::int64_t, 16>;

constexpr std::array<std::uint8_t, 32> kEd25519OrderL = {
    0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58,
    0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10
};

Fe fe_zero() noexcept { return Fe{}; }
Fe fe_one() noexcept {
    Fe r{};
    r[0] = 1;
    return r;
}

void fe_carry(Fe& o) noexcept {
    for (std::size_t i = 0; i < 16u; ++i) {
        o[i] += (1LL << 16);
        const std::int64_t c = o[i] >> 16;
        if (i < 15u) {
            o[i + 1u] += c - 1;
        } else {
            o[0] += 38 * (c - 1);
        }
        o[i] -= c * (1LL << 16);
    }
}

void fe_sel(Fe& p, Fe& q, std::int64_t b) noexcept {
    const std::int64_t c = ~(b - 1);
    for (std::size_t i = 0; i < 16u; ++i) {
        const std::int64_t t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

Fe fe_add(const Fe& a, const Fe& b) noexcept {
    Fe o{};
    for (std::size_t i = 0; i < 16u; ++i) o[i] = a[i] + b[i];
    return o;
}

Fe fe_sub(const Fe& a, const Fe& b) noexcept {
    Fe o{};
    for (std::size_t i = 0; i < 16u; ++i) o[i] = a[i] - b[i];
    return o;
}

Fe fe_mul(const Fe& a, const Fe& b) noexcept {
    std::array<std::int64_t, 31> t{};
    for (std::size_t i = 0; i < 16u; ++i) {
        for (std::size_t j = 0; j < 16u; ++j) {
            t[i + j] += a[i] * b[j];
        }
    }
    for (std::size_t i = 0; i < 15u; ++i) {
        t[i] += 38 * t[i + 16u];
    }
    Fe o{};
    for (std::size_t i = 0; i < 16u; ++i) o[i] = t[i];
    fe_carry(o);
    fe_carry(o);
    return o;
}

Fe fe_sq(const Fe& a) noexcept { return fe_mul(a, a); }

Fe fe_inv(const Fe& in) noexcept {
    Fe c = in;
    for (int i = 253; i >= 0; --i) {
        c = fe_sq(c);
        if (i != 2 && i != 4) c = fe_mul(c, in);
    }
    return c;
}

Fe fe_pow2523(const Fe& in) noexcept {
    Fe c = in;
    for (int i = 250; i >= 0; --i) {
        c = fe_sq(c);
        if (i != 1) c = fe_mul(c, in);
    }
    return c;
}

void fe_pack(std::uint8_t out[32], const Fe& n) noexcept {
    Fe t = n;
    fe_carry(t);
    fe_carry(t);
    fe_carry(t);
    Fe m{};
    for (int j = 0; j < 2; ++j) {
        m[0] = t[0] - 0xffed;
        for (std::size_t i = 1; i < 15u; ++i) {
            m[i] = t[i] - 0xffff - ((m[i - 1u] >> 16) & 1);
            m[i - 1u] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        const std::int64_t b = (m[15] >> 16) & 1;
        m[14] &= 0xffff;
        fe_sel(t, m, 1 - b);
    }
    for (std::size_t i = 0; i < 16u; ++i) {
        out[2u * i] = static_cast<std::uint8_t>(t[i] & 0xff);
        out[2u * i + 1u] = static_cast<std::uint8_t>((t[i] >> 8) & 0xff);
    }
}

Fe fe_unpack(const std::uint8_t in[32]) noexcept {
    Fe o{};
    for (std::size_t i = 0; i < 16u; ++i) {
        o[i] = static_cast<std::int64_t>(in[2u * i]) + (static_cast<std::int64_t>(in[2u * i + 1u]) << 8);
    }
    o[15] &= 0x7fff;
    return o;
}

std::uint8_t fe_parity(const Fe& a) noexcept {
    std::uint8_t d[32]{};
    fe_pack(d, a);
    return static_cast<std::uint8_t>(d[0] & 1u);
}

bool fe_equal(const Fe& a, const Fe& b) noexcept {
    std::uint8_t x[32]{}, y[32]{};
    fe_pack(x, a);
    fe_pack(y, b);
    std::uint8_t diff = 0u;
    for (std::size_t i = 0; i < 32u; ++i) diff |= static_cast<std::uint8_t>(x[i] ^ y[i]);
    return diff == 0u;
}

struct ExtPoint {
    Fe x{};
    Fe y{};
    Fe z{};
    Fe t{};
};

struct CurveConstants {
    Fe d{};
    Fe d2{};
    Fe sqrt_m1{};
    ExtPoint base{};
};

const CurveConstants& ed25519_constants() noexcept {
    static const CurveConstants kC = []() {
        CurveConstants c{};
        Fe f_121665 = fe_zero();
        f_121665[0] = static_cast<std::int64_t>(121665 & 0xffff);
        f_121665[1] = static_cast<std::int64_t>(121665 >> 16);
        Fe f_121666 = fe_zero();
        f_121666[0] = static_cast<std::int64_t>(121666 & 0xffff);
        f_121666[1] = static_cast<std::int64_t>(121666 >> 16);
        c.d = fe_sub(fe_zero(), fe_mul(f_121665, fe_inv(f_121666)));
        c.d2 = fe_add(c.d, c.d);

        /* sqrt(-1) = 2^((p-1)/4) mod p, where (p-1)/4 = 2^253 - 5. */
        Fe two = fe_zero();
        two[0] = 2;
        Fe s = two;
        for (int i = 251; i >= 0; --i) {
            s = fe_sq(s);
            if (i != 2) s = fe_mul(s, two);
        }
        /* Verify s^2 == -1; fallback to exact binary exponentiation of (p-1)/4 just in case. */
        const Fe neg1 = fe_sub(fe_zero(), fe_one());
        if (!fe_equal(fe_sq(s), neg1)) {
            /* Compute (p-1)/4 bit-by-bit: p = 2^255 - 19 => (p-1)/4 = 2^253 - 5 */
            std::array<std::uint8_t, 32> e{};
            e.fill(0xff);
            e[0] = 0xfb; /* ...11111011 = 2^253 - 5 */
            e[31] = 0x1f;
            Fe res = fe_one();
            for (int bit = 255; bit >= 0; --bit) {
                res = fe_sq(res);
                if (((e[static_cast<std::size_t>(bit / 8)] >> (bit % 8)) & 1u) != 0u) {
                    res = fe_mul(res, two);
                }
            }
            s = res;
        }
        c.sqrt_m1 = s;

        /* Basepoint B: y = 4/5 mod p, x = even square root of (y^2 - 1)/(d*y^2 + 1). */
        Fe four = fe_zero();
        four[0] = 4;
        Fe five = fe_zero();
        five[0] = 5;
        const Fe by = fe_mul(four, fe_inv(five));
        const Fe by2 = fe_sq(by);
        const Fe num = fe_sub(by2, fe_one());
        const Fe den = fe_add(fe_mul(c.d, by2), fe_one());
        const Fe u = fe_mul(num, fe_inv(den));
        const Fe u3 = fe_mul(fe_sq(u), u);
        Fe bx = fe_mul(num, fe_mul(fe_sq(den), den)); /* num * den^3 */
        const Fe den7 = fe_mul(fe_sq(fe_sq(den)), fe_mul(fe_sq(den), den));
        bx = fe_mul(bx, fe_pow2523(fe_mul(num, den7)));
        (void)u3;
        if (!fe_equal(fe_mul(fe_sq(bx), den), num)) {
            bx = fe_mul(bx, c.sqrt_m1);
        }
        if (fe_parity(bx) != 0u) {
            bx = fe_sub(fe_zero(), bx);
        }
        c.base = ExtPoint{bx, by, fe_one(), fe_mul(bx, by)};
        return c;
    }();
    return kC;
}

ExtPoint point_neutral() noexcept {
    return ExtPoint{fe_zero(), fe_one(), fe_one(), fe_zero()};
}

ExtPoint point_add(const ExtPoint& p, const ExtPoint& q) noexcept {
    const auto& kC = ed25519_constants();
    const Fe a = fe_mul(fe_sub(p.y, p.x), fe_sub(q.y, q.x));
    const Fe b = fe_mul(fe_add(p.y, p.x), fe_add(q.y, q.x));
    const Fe c = fe_mul(fe_mul(p.t, q.t), kC.d2);
    const Fe d = fe_mul(fe_add(p.z, p.z), q.z);
    const Fe e = fe_sub(b, a);
    const Fe f = fe_sub(d, c);
    const Fe g = fe_add(d, c);
    const Fe h = fe_add(b, a);
    return ExtPoint{fe_mul(e, f), fe_mul(g, h), fe_mul(f, g), fe_mul(e, h)};
}

void point_cswap(ExtPoint& p, ExtPoint& q, std::int64_t b) noexcept {
    fe_sel(p.x, q.x, b);
    fe_sel(p.y, q.y, b);
    fe_sel(p.z, q.z, b);
    fe_sel(p.t, q.t, b);
}

ExtPoint point_scalar_mul(const ExtPoint& base, const std::uint8_t s[32]) noexcept {
    ExtPoint p = point_neutral();
    ExtPoint q = base;
    for (int i = 255; i >= 0; --i) {
        const std::int64_t b = (s[static_cast<std::size_t>(i >> 3)] >> (i & 7)) & 1;
        point_cswap(p, q, b);
        q = point_add(q, p);
        p = point_add(p, p);
        point_cswap(p, q, b);
    }
    return p;
}

void point_pack(std::uint8_t out[32], const ExtPoint& p) noexcept {
    const Fe zi = fe_inv(p.z);
    const Fe tx = fe_mul(p.x, zi);
    const Fe ty = fe_mul(p.y, zi);
    fe_pack(out, ty);
    out[31] ^= static_cast<std::uint8_t>(fe_parity(tx) << 7u);
}

bool point_unpack_canonical(const std::uint8_t in[32], ExtPoint& out_p) noexcept {
    const auto& kC = ed25519_constants();
    const Fe y = fe_unpack(in);
    /* Enforce strict canonical encoding: y < 2^255 - 19. */
    std::uint8_t canon[32]{};
    fe_pack(canon, y);
    for (std::size_t i = 0; i < 31u; ++i) {
        if (canon[i] != in[i]) return false;
    }
    if (canon[31] != (in[31] & 0x7fu)) return false;

    const Fe y2 = fe_sq(y);
    const Fe num = fe_sub(y2, fe_one());
    const Fe den = fe_add(fe_mul(y2, kC.d), fe_one());
    const Fe den2 = fe_sq(den);
    const Fe den3 = fe_mul(den2, den);
    const Fe den7 = fe_mul(fe_sq(den3), den);
    Fe x = fe_mul(fe_mul(num, den3), fe_pow2523(fe_mul(num, den7)));
    const Fe chk = fe_mul(fe_sq(x), den);
    if (!fe_equal(chk, num)) {
        x = fe_mul(x, kC.sqrt_m1);
    }
    if (!fe_equal(fe_mul(fe_sq(x), den), num)) {
        return false;
    }
    const std::uint8_t want_sign = static_cast<std::uint8_t>((in[31] >> 7u) & 1u);
    /* Per RFC 8032 §5.1.3: if x == 0 and sign bit is 1, reject decoding. */
    if (fe_equal(x, fe_zero()) && want_sign != 0u) return false;
    if (fe_parity(x) != want_sign) {
        x = fe_sub(fe_zero(), x);
    }
    out_p = ExtPoint{x, y, fe_one(), fe_mul(x, y)};
    return true;
}

bool is_canonical_scalar(const std::uint8_t s[32]) noexcept {
    for (std::size_t i = 32u; i-- > 0u;) {
        if (s[i] < kEd25519OrderL[i]) return true;
        if (s[i] > kEd25519OrderL[i]) return false;
    }
    return false; /* s == L is non-canonical */
}

void mod_l(std::uint8_t out[32], std::int64_t x[64]) noexcept {
    for (std::size_t i = 63u; i >= 32u; --i) {
        std::int64_t carry = 0;
        for (std::size_t j = i - 32u; j < i - 12u; ++j) {
            x[j] += carry - 16 * x[i] * static_cast<std::int64_t>(kEd25519OrderL[j - (i - 32u)]);
            carry = (x[j] + 128) >> 8;
            x[j] -= carry * 256;
        }
        x[i - 12u] += carry;
        x[i] = 0;
    }
    std::int64_t carry = 0;
    for (std::size_t j = 0; j < 32u; ++j) {
        x[j] += carry - (x[31] >> 4) * static_cast<std::int64_t>(kEd25519OrderL[j]);
        carry = x[j] >> 8;
        x[j] &= 255;
    }
    for (std::size_t j = 0; j < 32u; ++j) {
        x[j] -= carry * static_cast<std::int64_t>(kEd25519OrderL[j]);
    }
    for (std::size_t i = 0; i < 32u; ++i) {
        x[i + 1u] += x[i] >> 8;
        out[i] = static_cast<std::uint8_t>(x[i] & 255);
    }
    while (!is_canonical_scalar(out)) {
        std::int64_t borrow = 0;
        for (std::size_t i = 0; i < 32u; ++i) {
            const std::int64_t diff =
                static_cast<std::int64_t>(out[i]) - static_cast<std::int64_t>(kEd25519OrderL[i]) - borrow;
            if (diff < 0) {
                out[i] = static_cast<std::uint8_t>(diff + 256);
                borrow = 1;
            } else {
                out[i] = static_cast<std::uint8_t>(diff);
                borrow = 0;
            }
        }
    }
}

void reduce_sha512_mod_l(std::uint8_t out[32], const Sha512Digest& h) noexcept {
    std::int64_t x[64]{};
    for (std::size_t i = 0; i < 64u; ++i) x[i] = static_cast<std::int64_t>(h[i]);
    mod_l(out, x);
}

/* ==================== Minimal Strict JSON Parser for manifest.json ==================== */

struct JsonReader {
    std::string_view src;
    std::size_t pos{0};

    void skip_ws() noexcept {
        while (pos < src.size() && std::isspace(static_cast<unsigned char>(src[pos]))) ++pos;
    }
    bool consume(char ch) noexcept {
        skip_ws();
        if (pos < src.size() && src[pos] == ch) {
            ++pos;
            return true;
        }
        return false;
    }
    bool parse_string(std::string& out) {
        skip_ws();
        if (pos >= src.size() || src[pos] != '"') return false;
        ++pos;
        out.clear();
        while (pos < src.size()) {
            const char ch = src[pos++];
            if (ch == '"') return true;
            if (ch == '\\') {
                if (pos >= src.size()) return false;
                const char esc = src[pos++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    default: return false;
                }
            } else if (static_cast<unsigned char>(ch) < 0x20u) {
                return false;
            } else {
                out.push_back(ch);
            }
        }
        return false;
    }
};

struct ManifestEntry {
    std::string path;
    std::string sha256_hex;
};

struct ParsedManifest {
    std::string pack_id;
    std::string version;
    std::string signer_key_id;
    std::vector<ManifestEntry> files;
};

bool parse_manifest_json(std::string_view text, ParsedManifest& out, std::string& out_err) {
    JsonReader r{text, 0u};
    if (!r.consume('{')) {
        out_err = "manifest.json must start with '{'";
        return false;
    }
    std::set<std::string> seen_top;
    bool saw_files = false;
    r.skip_ws();
    if (r.pos < r.src.size() && r.src[r.pos] == '}') {
        out_err = "manifest.json is empty";
        return false;
    }
    while (true) {
        std::string key;
        if (!r.parse_string(key)) {
            out_err = "expected string key in manifest.json";
            return false;
        }
        if (!seen_top.insert(key).second) {
            out_err = "duplicate key '" + key + "' in manifest.json";
            return false;
        }
        if (!r.consume(':')) {
            out_err = "expected ':' after key '" + key + "'";
            return false;
        }
        if (key == "pack_id" || key == "version" || key == "signer_key_id") {
            std::string val;
            if (!r.parse_string(val)) {
                out_err = "expected string value for '" + key + "'";
                return false;
            }
            if (key == "pack_id") out.pack_id = std::move(val);
            else if (key == "version") out.version = std::move(val);
            else out.signer_key_id = std::move(val);
        } else if (key == "files") {
            saw_files = true;
            if (!r.consume('[')) {
                out_err = "manifest.json 'files' must be an array";
                return false;
            }
            r.skip_ws();
            if (!r.consume(']')) {
                while (true) {
                    if (!r.consume('{')) {
                        out_err = "expected object inside 'files'";
                        return false;
                    }
                    ManifestEntry ent{};
                    std::set<std::string> seen_f;
                    while (true) {
                        std::string fk;
                        if (!r.parse_string(fk) || !seen_f.insert(fk).second || !r.consume(':')) {
                            out_err = "malformed file entry key in manifest.json";
                            return false;
                        }
                        std::string fv;
                        if (!r.parse_string(fv)) {
                            out_err = "expected string value in file entry";
                            return false;
                        }
                        if (fk == "path") ent.path = std::move(fv);
                        else if (fk == "sha256") ent.sha256_hex = std::move(fv);
                        else {
                            out_err = "unexpected key '" + fk + "' in file entry";
                            return false;
                        }
                        if (r.consume(',')) continue;
                        if (r.consume('}')) break;
                        out_err = "expected ',' or '}' in file entry";
                        return false;
                    }
                    if (ent.path.empty() || ent.sha256_hex.size() != 64u) {
                        out_err = "file entry requires non-empty path and 64-hex sha256";
                        return false;
                    }
                    out.files.push_back(std::move(ent));
                    if (r.consume(',')) continue;
                    if (r.consume(']')) break;
                    out_err = "expected ',' or ']' in files array";
                    return false;
                }
            }
        } else {
            out_err = "unexpected top-level key '" + key + "' in manifest.json";
            return false;
        }
        if (r.consume(',')) continue;
        if (r.consume('}')) break;
        out_err = "expected ',' or '}' in manifest.json";
        return false;
    }
    r.skip_ws();
    if (r.pos != r.src.size()) {
        out_err = "trailing content in manifest.json";
        return false;
    }
    if (out.pack_id.empty() || out.version.empty() || !saw_files) {
        out_err = "manifest.json requires pack_id, version, and files";
        return false;
    }
    return true;
}

bool read_file_bytes(const std::filesystem::path& p, std::vector<std::uint8_t>& out) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) return false;
    const auto sz = ifs.tellg();
    if (sz < 0) return false;
    out.resize(static_cast<std::size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    if (sz > 0) {
        ifs.read(reinterpret_cast<char*>(out.data()), sz);
        if (!ifs) return false;
    }
    return true;
}

bool is_safe_relative_posix_path(std::string_view p) noexcept {
    if (p.empty() || p.front() == '/' || p.front() == '\\') return false;
    if (p.size() >= 2u && std::isalpha(static_cast<unsigned char>(p[0])) && p[1] == ':') return false;
    if (p.find('\\') != std::string_view::npos || p.find('\0') != std::string_view::npos) return false;
    std::size_t start = 0u;
    while (start < p.size()) {
        const std::size_t slash = p.find('/', start);
        const std::size_t len = (slash == std::string_view::npos) ? (p.size() - start) : (slash - start);
        const std::string_view seg = p.substr(start, len);
        if (seg.empty() || seg == "." || seg == "..") return false;
        if (slash == std::string_view::npos) break;
        start = slash + 1u;
    }
    return true;
}

std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back(ch); break;
        }
    }
    return out;
}

}  // namespace

Sha256Digest sha256(std::span<const std::uint8_t> data) {
    std::array<std::uint32_t, 8> h = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    const std::uint64_t bit_len = static_cast<std::uint64_t>(data.size()) * 8ULL;
    const std::size_t rem = (data.size() + 9u) % 64u;
    const std::size_t pad = (rem == 0u) ? 0u : (64u - rem);
    std::vector<std::uint8_t> msg;
    msg.reserve(data.size() + 9u + pad);
    msg.insert(msg.end(), data.begin(), data.end());
    msg.push_back(0x80u);
    msg.insert(msg.end(), pad, 0x00u);
    for (int s = 56; s >= 0; s -= 8) {
        msg.push_back(static_cast<std::uint8_t>((bit_len >> s) & 0xffu));
    }
    std::array<std::uint32_t, 64> w{};
    for (std::size_t off = 0; off < msg.size(); off += 64u) {
        for (std::size_t i = 0; i < 16u; ++i) {
            const std::size_t idx = off + 4u * i;
            w[i] = (static_cast<std::uint32_t>(msg[idx]) << 24u) |
                   (static_cast<std::uint32_t>(msg[idx + 1u]) << 16u) |
                   (static_cast<std::uint32_t>(msg[idx + 2u]) << 8u) |
                   static_cast<std::uint32_t>(msg[idx + 3u]);
        }
        for (std::size_t i = 16u; i < 64u; ++i) {
            const std::uint32_t s0 = rotr32(w[i - 15u], 7u) ^ rotr32(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
            const std::uint32_t s1 = rotr32(w[i - 2u], 17u) ^ rotr32(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
            w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        std::uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (std::size_t i = 0; i < 64u; ++i) {
            const std::uint32_t s1 = rotr32(e, 6u) ^ rotr32(e, 11u) ^ rotr32(e, 25u);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t t1 = hh + s1 + ch + kSha256K[i] + w[i];
            const std::uint32_t s0 = rotr32(a, 2u) ^ rotr32(a, 13u) ^ rotr32(a, 22u);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2 = s0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    Sha256Digest out{};
    for (std::size_t i = 0; i < 8u; ++i) {
        out[4u * i] = static_cast<std::uint8_t>((h[i] >> 24u) & 0xffu);
        out[4u * i + 1u] = static_cast<std::uint8_t>((h[i] >> 16u) & 0xffu);
        out[4u * i + 2u] = static_cast<std::uint8_t>((h[i] >> 8u) & 0xffu);
        out[4u * i + 3u] = static_cast<std::uint8_t>(h[i] & 0xffu);
    }
    return out;
}

Sha512Digest sha512(std::span<const std::uint8_t> data) {
    std::array<std::uint64_t, 8> h = {
        0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
        0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL
    };
    const std::uint64_t bit_len_lo = static_cast<std::uint64_t>(data.size()) * 8ULL;
    const std::uint64_t bit_len_hi = static_cast<std::uint64_t>(data.size()) >> 61u;
    const std::size_t rem = (data.size() + 17u) % 128u;
    const std::size_t pad = (rem == 0u) ? 0u : (128u - rem);
    std::vector<std::uint8_t> msg;
    msg.reserve(data.size() + 17u + pad);
    msg.insert(msg.end(), data.begin(), data.end());
    msg.push_back(0x80u);
    msg.insert(msg.end(), pad, 0x00u);
    for (int s = 56; s >= 0; s -= 8) msg.push_back(static_cast<std::uint8_t>((bit_len_hi >> s) & 0xffu));
    for (int s = 56; s >= 0; s -= 8) msg.push_back(static_cast<std::uint8_t>((bit_len_lo >> s) & 0xffu));

    std::array<std::uint64_t, 80> w{};
    for (std::size_t off = 0; off < msg.size(); off += 128u) {
        for (std::size_t i = 0; i < 16u; ++i) {
            std::uint64_t v = 0u;
            for (std::size_t k = 0; k < 8u; ++k) v = (v << 8u) | msg[off + 8u * i + k];
            w[i] = v;
        }
        for (std::size_t i = 16u; i < 80u; ++i) {
            const std::uint64_t s0 = rotr64(w[i - 15u], 1u) ^ rotr64(w[i - 15u], 8u) ^ (w[i - 15u] >> 7u);
            const std::uint64_t s1 = rotr64(w[i - 2u], 19u) ^ rotr64(w[i - 2u], 61u) ^ (w[i - 2u] >> 6u);
            w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
        }
        std::uint64_t a = h[0], b = h[1], c = h[2], d = h[3];
        std::uint64_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (std::size_t i = 0; i < 80u; ++i) {
            const std::uint64_t s1 = rotr64(e, 14u) ^ rotr64(e, 18u) ^ rotr64(e, 41u);
            const std::uint64_t ch = (e & f) ^ ((~e) & g);
            const std::uint64_t t1 = hh + s1 + ch + kSha512K[i] + w[i];
            const std::uint64_t s0 = rotr64(a, 28u) ^ rotr64(a, 34u) ^ rotr64(a, 39u);
            const std::uint64_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint64_t t2 = s0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    Sha512Digest out{};
    for (std::size_t i = 0; i < 8u; ++i) {
        for (std::size_t k = 0; k < 8u; ++k) {
            out[8u * i + k] = static_cast<std::uint8_t>((h[i] >> (56u - 8u * k)) & 0xffu);
        }
    }
    return out;
}

std::string bytes_to_hex(std::span<const std::uint8_t> bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2u);
    for (std::uint8_t b : bytes) {
        out.push_back(kHex[b >> 4u]);
        out.push_back(kHex[b & 0x0fu]);
    }
    return out;
}

bool hex_to_bytes(std::string_view hex, std::span<std::uint8_t> out_bytes) noexcept {
    if (hex.size() != out_bytes.size() * 2u) return false;
    auto nib = [](char ch) noexcept -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    for (std::size_t i = 0; i < out_bytes.size(); ++i) {
        const int hi = nib(hex[2u * i]);
        const int lo = nib(hex[2u * i + 1u]);
        if (hi < 0 || lo < 0) return false;
        out_bytes[i] = static_cast<std::uint8_t>((hi << 4) | lo);
    }
    return true;
}

void ed25519_derive_public_key(const Ed25519Seed& seed, Ed25519PublicKey& out_pubkey) {
    Sha512Digest az = sha512(seed);
    az[0] &= 248u;
    az[31] &= 127u;
    az[31] |= 64u;
    const ExtPoint a = point_scalar_mul(ed25519_constants().base, az.data());
    point_pack(out_pubkey.data(), a);
}

void ed25519_sign(
    const Ed25519Seed& seed,
    std::span<const std::uint8_t> message,
    Ed25519PublicKey& out_pubkey,
    Ed25519Signature& out_signature) {
    Sha512Digest az = sha512(seed);
    az[0] &= 248u;
    az[31] &= 127u;
    az[31] |= 64u;
    const ExtPoint a = point_scalar_mul(ed25519_constants().base, az.data());
    point_pack(out_pubkey.data(), a);

    std::vector<std::uint8_t> buf;
    buf.reserve(64u + message.size());
    buf.insert(buf.end(), az.begin() + 32, az.end());
    buf.insert(buf.end(), message.begin(), message.end());
    std::uint8_t r_scalar[32]{};
    reduce_sha512_mod_l(r_scalar, sha512(buf));

    const ExtPoint r_pt = point_scalar_mul(ed25519_constants().base, r_scalar);
    point_pack(out_signature.data(), r_pt);

    buf.clear();
    buf.insert(buf.end(), out_signature.begin(), out_signature.begin() + 32);
    buf.insert(buf.end(), out_pubkey.begin(), out_pubkey.end());
    buf.insert(buf.end(), message.begin(), message.end());
    std::uint8_t k_scalar[32]{};
    reduce_sha512_mod_l(k_scalar, sha512(buf));

    std::int64_t s_acc[64]{};
    for (std::size_t i = 0; i < 32u; ++i) s_acc[i] = static_cast<std::int64_t>(r_scalar[i]);
    for (std::size_t i = 0; i < 32u; ++i) {
        for (std::size_t j = 0; j < 32u; ++j) {
            s_acc[i + j] += static_cast<std::int64_t>(k_scalar[i]) * static_cast<std::int64_t>(az[j]);
        }
    }
    mod_l(out_signature.data() + 32, s_acc);
}

bool ed25519_verify(
    const Ed25519PublicKey& pubkey,
    std::span<const std::uint8_t> message,
    const Ed25519Signature& signature) {
    if (!is_canonical_scalar(signature.data() + 32)) return false;

    ExtPoint a_pt{};
    if (!point_unpack_canonical(pubkey.data(), a_pt)) return false;
    /* Negate A to compute [S]B + [k](-A) == R. */
    const ExtPoint neg_a{fe_sub(fe_zero(), a_pt.x), a_pt.y, a_pt.z, fe_sub(fe_zero(), a_pt.t)};

    std::vector<std::uint8_t> buf;
    buf.reserve(64u + message.size());
    buf.insert(buf.end(), signature.begin(), signature.begin() + 32);
    buf.insert(buf.end(), pubkey.begin(), pubkey.end());
    buf.insert(buf.end(), message.begin(), message.end());
    std::uint8_t k_scalar[32]{};
    reduce_sha512_mod_l(k_scalar, sha512(buf));

    const ExtPoint lhs = point_scalar_mul(ed25519_constants().base, signature.data() + 32);
    const ExtPoint k_neg_a = point_scalar_mul(neg_a, k_scalar);
    const ExtPoint r_chk = point_add(lhs, k_neg_a);
    std::uint8_t r_bytes[32]{};
    point_pack(r_bytes, r_chk);

    std::uint8_t diff = 0u;
    for (std::size_t i = 0; i < 32u; ++i) {
        diff |= static_cast<std::uint8_t>(r_bytes[i] ^ signature[i]);
    }
    return diff == 0u;
}

ModelPackVerificationResult verify_model_pack(
    const std::string& pack_dir,
    const std::vector<std::string>& trusted_pubkeys_hex) {
    namespace fs = std::filesystem;
    ModelPackVerificationResult res{};
    std::error_code ec;
    const fs::path root_raw(pack_dir);
    if (!fs::is_directory(root_raw, ec)) {
        res.error = "model pack directory does not exist: " + pack_dir;
        return res;
    }
    const fs::path root_canon = fs::canonical(root_raw, ec);
    if (ec) {
        res.error = "failed to canonicalize model pack directory: " + pack_dir;
        return res;
    }
    const fs::path manifest_path = root_canon / "manifest.json";
    const fs::path sig_path = root_canon / "manifest.sig";
    if (fs::is_symlink(manifest_path, ec) || fs::is_symlink(sig_path, ec)) {
        res.error = "manifest.json and manifest.sig must not be symlinks";
        return res;
    }
    std::vector<std::uint8_t> manifest_bytes;
    if (!read_file_bytes(manifest_path, manifest_bytes)) {
        res.error = "missing or unreadable manifest.json";
        return res;
    }
    res.manifest_sha256 = bytes_to_hex(sha256(manifest_bytes));

    std::vector<std::uint8_t> sig_bytes;
    if (!read_file_bytes(sig_path, sig_bytes)) {
        res.error = "missing or unreadable manifest.sig";
        return res;
    }
    Ed25519Signature sig{};
    if (sig_bytes.size() == 64u) {
        std::copy(sig_bytes.begin(), sig_bytes.end(), sig.begin());
    } else {
        std::string sig_str(sig_bytes.begin(), sig_bytes.end());
        while (!sig_str.empty() && std::isspace(static_cast<unsigned char>(sig_str.back()))) sig_str.pop_back();
        std::size_t lead = 0u;
        while (lead < sig_str.size() && std::isspace(static_cast<unsigned char>(sig_str[lead]))) ++lead;
        if (!hex_to_bytes(std::string_view(sig_str).substr(lead), sig)) {
            res.error = "manifest.sig must be 64 raw bytes or 128 hex characters";
            return res;
        }
    }

    if (trusted_pubkeys_hex.empty()) {
        res.error = "no trusted Ed25519 public keys provided";
        return res;
    }
    bool sig_ok = false;
    for (const auto& pk_hex : trusted_pubkeys_hex) {
        Ed25519PublicKey pk{};
        if (!hex_to_bytes(pk_hex, pk)) continue;
        if (ed25519_verify(pk, manifest_bytes, sig)) {
            sig_ok = true;
            res.matched_pubkey_hex = bytes_to_hex(pk);
            break;
        }
    }
    if (!sig_ok) {
        res.error = "Ed25519 signature verification failed (untrusted key or tampered manifest)";
        return res;
    }

    ParsedManifest mf{};
    const std::string_view mf_view(reinterpret_cast<const char*>(manifest_bytes.data()), manifest_bytes.size());
    if (!parse_manifest_json(mf_view, mf, res.error)) {
        return res;
    }
    res.pack_id = mf.pack_id;
    res.version = mf.version;
    res.signer_key_id = mf.signer_key_id;

    bool all_ok = true;
    for (const auto& entry : mf.files) {
        ModelPackFileReport fr{};
        fr.path = entry.path;
        fr.expected_sha256 = entry.sha256_hex;
        std::transform(fr.expected_sha256.begin(), fr.expected_sha256.end(), fr.expected_sha256.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (!is_safe_relative_posix_path(entry.path)) {
            fr.error = "unsafe manifest path rejected (traversal, absolute, or backslash)";
            all_ok = false;
            res.files.push_back(std::move(fr));
            continue;
        }
        /* Walk segments from root_canon to reject intermediate or leaf symlinks before reading. */
        fs::path cur = root_canon;
        bool symlink_found = false;
        std::size_t s0 = 0u;
        while (s0 < entry.path.size()) {
            const std::size_t sl = entry.path.find('/', s0);
            const std::string seg = entry.path.substr(s0, sl == std::string::npos ? std::string::npos : (sl - s0));
            cur /= seg;
            if (fs::is_symlink(cur, ec)) {
                symlink_found = true;
                break;
            }
            if (sl == std::string::npos) break;
            s0 = sl + 1u;
        }
        if (symlink_found) {
            fr.error = "symlink rejected inside model pack";
            all_ok = false;
            res.files.push_back(std::move(fr));
            continue;
        }
        const fs::path target_canon = fs::weakly_canonical(cur, ec);
        const std::string root_str = root_canon.string();
        const std::string targ_str = target_canon.string();
        if (ec || targ_str.size() <= root_str.size() || targ_str.compare(0, root_str.size(), root_str) != 0 ||
            targ_str[root_str.size()] != fs::path::preferred_separator) {
            fr.error = "manifest path escapes model pack root";
            all_ok = false;
            res.files.push_back(std::move(fr));
            continue;
        }
        if (!fs::is_regular_file(target_canon, ec)) {
            fr.error = "missing or non-regular file";
            all_ok = false;
            res.files.push_back(std::move(fr));
            continue;
        }
        std::vector<std::uint8_t> fbytes;
        if (!read_file_bytes(target_canon, fbytes)) {
            fr.error = "unreadable file";
            all_ok = false;
            res.files.push_back(std::move(fr));
            continue;
        }
        fr.size_bytes = static_cast<std::uint64_t>(fbytes.size());
        fr.actual_sha256 = bytes_to_hex(sha256(fbytes));
        if (fr.actual_sha256 != fr.expected_sha256) {
            fr.error = "SHA-256 digest mismatch";
            all_ok = false;
        } else {
            fr.ok = true;
        }
        res.files.push_back(std::move(fr));
    }

    if (!all_ok && res.error.empty()) {
        res.error = "one or more model pack files failed integrity or path-safety verification";
    }
    res.valid = all_ok;
    return res;
}

std::string model_pack_result_to_json(const ModelPackVerificationResult& result) {
    std::ostringstream os;
    os << "{\"valid\":" << (result.valid ? "true" : "false")
       << ",\"pack_id\":\"" << json_escape(result.pack_id)
       << "\",\"version\":\"" << json_escape(result.version)
       << "\",\"signer_key_id\":\"" << json_escape(result.signer_key_id)
       << "\",\"matched_pubkey\":\"" << json_escape(result.matched_pubkey_hex)
       << "\",\"manifest_sha256\":\"" << json_escape(result.manifest_sha256)
       << "\",\"error\":\"" << json_escape(result.error)
       << "\",\"files\":[";
    for (std::size_t i = 0; i < result.files.size(); ++i) {
        const auto& f = result.files[i];
        if (i > 0u) os << ',';
        os << "{\"path\":\"" << json_escape(f.path)
           << "\",\"ok\":" << (f.ok ? "true" : "false")
           << ",\"size_bytes\":" << f.size_bytes
           << ",\"expected_sha256\":\"" << json_escape(f.expected_sha256)
           << "\",\"actual_sha256\":\"" << json_escape(f.actual_sha256)
           << "\",\"error\":\"" << json_escape(f.error) << "\"}";
    }
    os << "]}";
    return os.str();
}

}  // namespace spice::core
