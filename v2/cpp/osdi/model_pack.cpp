#include "osdi/model_pack.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace spice::osdi {

namespace {

using core::Diagnostic;
using core::StatusCode;

/* ============================ FIPS 180-4 SHA-256 ============================ */

constexpr std::array<std::uint32_t, 64> kSha256K = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

inline std::uint32_t rotr32(std::uint32_t x, unsigned n) noexcept {
    return (x >> n) | (x << (32u - n));
}

struct Sha256Ctx {
    std::uint32_t h[8]{
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    std::uint8_t buf[64]{};
    std::size_t buf_len{0};
    std::uint64_t total_bytes{0};

    void compress(const std::uint8_t block[64]) noexcept {
        std::uint32_t w[64]{};
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24u) |
                   (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16u) |
                   (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8u) |
                   static_cast<std::uint32_t>(block[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr32(w[i - 15], 7u) ^ rotr32(w[i - 15], 18u) ^ (w[i - 15] >> 3u);
            const std::uint32_t s1 = rotr32(w[i - 2], 17u) ^ rotr32(w[i - 2], 19u) ^ (w[i - 2] >> 10u);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        std::uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t S1 = rotr32(e, 6u) ^ rotr32(e, 11u) ^ rotr32(e, 25u);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = hh + S1 + ch + kSha256K[static_cast<std::size_t>(i)] + w[i];
            const std::uint32_t S0 = rotr32(a, 2u) ^ rotr32(a, 13u) ^ rotr32(a, 22u);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = S0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    }

    void update(const std::uint8_t* data, std::size_t len) noexcept {
        total_bytes += static_cast<std::uint64_t>(len);
        std::size_t off = 0u;
        if (buf_len > 0u) {
            const std::size_t take = std::min(64u - buf_len, len);
            std::memcpy(buf + buf_len, data, take);
            buf_len += take;
            off += take;
            if (buf_len == 64u) {
                compress(buf);
                buf_len = 0u;
            }
        }
        while (off + 64u <= len) {
            compress(data + off);
            off += 64u;
        }
        if (off < len) {
            buf_len = len - off;
            std::memcpy(buf, data + off, buf_len);
        }
    }

    Sha256Digest finish() noexcept {
        const std::uint64_t bit_len = total_bytes * 8ull;
        buf[buf_len++] = 0x80u;
        if (buf_len > 56u) {
            std::memset(buf + buf_len, 0, 64u - buf_len);
            compress(buf);
            buf_len = 0u;
        }
        std::memset(buf + buf_len, 0, 56u - buf_len);
        for (int i = 0; i < 8; ++i) {
            buf[56 + i] = static_cast<std::uint8_t>((bit_len >> (56u - static_cast<unsigned>(i) * 8u)) & 0xffu);
        }
        compress(buf);
        Sha256Digest out{};
        for (int i = 0; i < 8; ++i) {
            out[static_cast<std::size_t>(i * 4)] = static_cast<std::uint8_t>((h[i] >> 24u) & 0xffu);
            out[static_cast<std::size_t>(i * 4 + 1)] = static_cast<std::uint8_t>((h[i] >> 16u) & 0xffu);
            out[static_cast<std::size_t>(i * 4 + 2)] = static_cast<std::uint8_t>((h[i] >> 8u) & 0xffu);
            out[static_cast<std::size_t>(i * 4 + 3)] = static_cast<std::uint8_t>(h[i] & 0xffu);
        }
        return out;
    }
};

/* ============================ FIPS 180-4 SHA-512 ============================ */

constexpr std::array<std::uint64_t, 80> kSha512K = {
    0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full, 0xe9b5dba58189dbbcull,
    0x3956c25bf348b538ull, 0x59f111f1b605d019ull, 0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull,
    0xd807aa98a3030242ull, 0x12835b0145706fbeull, 0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull,
    0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull, 0xc19bf174cf692694ull,
    0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull, 0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull,
    0x2de92c6f592b0275ull, 0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull,
    0x983e5152ee66dfabull, 0xa831c66d2db43210ull, 0xb00327c898fb213full, 0xbf597fc7beef0ee4ull,
    0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull, 0x06ca6351e003826full, 0x142929670a0e6e70ull,
    0x27b70a8546d22ffcull, 0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull, 0x53380d139d95b3dfull,
    0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull, 0x92722c851482353bull,
    0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull, 0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull,
    0xd192e819d6ef5218ull, 0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull,
    0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull, 0x2748774cdf8eeb99ull, 0x34b0bcb5e19b48a8ull,
    0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull, 0x5b9cca4f7763e373ull, 0x682e6ff3d6b2b8a3ull,
    0x748f82ee5defb2fcull, 0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
    0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull, 0xc67178f2e372532bull,
    0xca273eceea26619cull, 0xd186b8c721c0c207ull, 0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull,
    0x06f067aa72176fbaull, 0x0a637dc5a2c898a6ull, 0x113f9804bef90daeull, 0x1b710b35131c471bull,
    0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull, 0x431d67c49c100d4cull,
    0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull, 0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull};

inline std::uint64_t rotr64(std::uint64_t x, unsigned n) noexcept {
    return (x >> n) | (x << (64u - n));
}

struct Sha512Ctx {
    std::uint64_t h[8]{
        0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull, 0xa54ff53a5f1d36f1ull,
        0x510e527fade682d1ull, 0x9b05688c2b3e6c1full, 0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull};
    std::uint8_t buf[128]{};
    std::size_t buf_len{0};
    std::uint64_t total_bytes_lo{0};
    std::uint64_t total_bytes_hi{0};

    void compress(const std::uint8_t block[128]) noexcept {
        std::uint64_t w[80]{};
        for (int i = 0; i < 16; ++i) {
            std::uint64_t v = 0ull;
            for (int b = 0; b < 8; ++b) {
                v = (v << 8u) | static_cast<std::uint64_t>(block[i * 8 + b]);
            }
            w[i] = v;
        }
        for (int i = 16; i < 80; ++i) {
            const std::uint64_t s0 = rotr64(w[i - 15], 1u) ^ rotr64(w[i - 15], 8u) ^ (w[i - 15] >> 7u);
            const std::uint64_t s1 = rotr64(w[i - 2], 19u) ^ rotr64(w[i - 2], 61u) ^ (w[i - 2] >> 6u);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint64_t a = h[0], b = h[1], c = h[2], d = h[3];
        std::uint64_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 80; ++i) {
            const std::uint64_t S1 = rotr64(e, 14u) ^ rotr64(e, 18u) ^ rotr64(e, 41u);
            const std::uint64_t ch = (e & f) ^ ((~e) & g);
            const std::uint64_t temp1 = hh + S1 + ch + kSha512K[static_cast<std::size_t>(i)] + w[i];
            const std::uint64_t S0 = rotr64(a, 28u) ^ rotr64(a, 34u) ^ rotr64(a, 39u);
            const std::uint64_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint64_t temp2 = S0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    }

    void update(const std::uint8_t* data, std::size_t len) noexcept {
        const std::uint64_t prev = total_bytes_lo;
        total_bytes_lo += static_cast<std::uint64_t>(len);
        if (total_bytes_lo < prev) ++total_bytes_hi;
        std::size_t off = 0u;
        if (buf_len > 0u) {
            const std::size_t take = std::min(128u - buf_len, len);
            std::memcpy(buf + buf_len, data, take);
            buf_len += take;
            off += take;
            if (buf_len == 128u) {
                compress(buf);
                buf_len = 0u;
            }
        }
        while (off + 128u <= len) {
            compress(data + off);
            off += 128u;
        }
        if (off < len) {
            buf_len = len - off;
            std::memcpy(buf, data + off, buf_len);
        }
    }

    Sha512Digest finish() noexcept {
        const std::uint64_t bit_hi = (total_bytes_hi << 3u) | (total_bytes_lo >> 61u);
        const std::uint64_t bit_lo = total_bytes_lo << 3u;
        buf[buf_len++] = 0x80u;
        if (buf_len > 112u) {
            std::memset(buf + buf_len, 0, 128u - buf_len);
            compress(buf);
            buf_len = 0u;
        }
        std::memset(buf + buf_len, 0, 112u - buf_len);
        for (int i = 0; i < 8; ++i) {
            buf[112 + i] = static_cast<std::uint8_t>((bit_hi >> (56u - static_cast<unsigned>(i) * 8u)) & 0xffu);
            buf[120 + i] = static_cast<std::uint8_t>((bit_lo >> (56u - static_cast<unsigned>(i) * 8u)) & 0xffu);
        }
        compress(buf);
        Sha512Digest out{};
        for (int i = 0; i < 8; ++i) {
            for (int b = 0; b < 8; ++b) {
                out[static_cast<std::size_t>(i * 8 + b)] =
                    static_cast<std::uint8_t>((h[i] >> (56u - static_cast<unsigned>(b) * 8u)) & 0xffu);
            }
        }
        return out;
    }
};

/* ============================ RFC 8032 Pure Ed25519 ============================ */
/* Portable 16-limb radix-2^16 arithmetic over GF(2^255 - 19) (TweetNaCl formulation, zero __int128, zero UB). */

using Gf = std::array<std::int64_t, 16>;

constexpr Gf kGf0 = {0};
constexpr Gf kGf1 = {1};
constexpr Gf kD = {
    0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070,
    0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203};
constexpr Gf kD2 = {
    0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0,
    0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406};
constexpr Gf kBaseX = {
    0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c,
    0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169};
constexpr Gf kBaseY = {
    0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
    0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666};
constexpr Gf kSqrtM1 = {
    0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43,
    0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83};

constexpr std::array<std::uint8_t, 32> kOrderL = {
    0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10};

void gf_car(Gf& o) noexcept {
    for (int i = 0; i < 16; ++i) {
        o[static_cast<std::size_t>(i)] += 65536LL;
        const std::int64_t c = o[static_cast<std::size_t>(i)] >> 16;
        if (i < 15) {
            o[static_cast<std::size_t>(i + 1)] += c - 1LL;
        } else {
            o[0] += 38LL * (c - 1LL);
        }
        o[static_cast<std::size_t>(i)] -= c * 65536LL;
    }
}

void gf_sel(Gf& p, Gf& q, int b) noexcept {
    const std::int64_t c = ~(static_cast<std::int64_t>(b) - 1LL);
    for (std::size_t i = 0u; i < 16u; ++i) {
        const std::int64_t t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

void gf_add(Gf& o, const Gf& a, const Gf& b) noexcept {
    for (std::size_t i = 0u; i < 16u; ++i) o[i] = a[i] + b[i];
}

void gf_sub(Gf& o, const Gf& a, const Gf& b) noexcept {
    for (std::size_t i = 0u; i < 16u; ++i) o[i] = a[i] - b[i];
}

void gf_mul(Gf& o, const Gf& a, const Gf& b) noexcept {
    std::int64_t t[31]{};
    for (int i = 0; i < 16; ++i) {
        for (int j = 0; j < 16; ++j) {
            t[i + j] += a[static_cast<std::size_t>(i)] * b[static_cast<std::size_t>(j)];
        }
    }
    for (int i = 0; i < 15; ++i) t[i] += 38LL * t[i + 16];
    for (std::size_t i = 0u; i < 16u; ++i) o[i] = t[i];
    gf_car(o);
    gf_car(o);
}

void gf_sq(Gf& o, const Gf& a) noexcept {
    gf_mul(o, a, a);
}

void gf_inv(Gf& o, const Gf& i) noexcept {
    Gf c = i;
    for (int a = 253; a >= 0; --a) {
        gf_sq(c, c);
        if (a != 2 && a != 4) gf_mul(c, c, i);
    }
    o = c;
}

void gf_pow2523(Gf& o, const Gf& i) noexcept {
    Gf c = i;
    for (int a = 250; a >= 0; --a) {
        gf_sq(c, c);
        if (a != 1) gf_mul(c, c, i);
    }
    o = c;
}

void gf_pack(std::uint8_t o[32], const Gf& n) noexcept {
    Gf t = n;
    gf_car(t);
    gf_car(t);
    gf_car(t);
    Gf m{};
    for (int j = 0; j < 2; ++j) {
        m[0] = t[0] - 0xffed;
        for (std::size_t i = 1u; i < 15u; ++i) {
            m[i] = t[i] - 0xffff - ((m[i - 1u] >> 16) & 1);
            m[i - 1u] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        const int b = static_cast<int>((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        gf_sel(t, m, 1 - b);
    }
    for (std::size_t i = 0u; i < 16u; ++i) {
        o[2u * i] = static_cast<std::uint8_t>(t[i] & 0xff);
        o[2u * i + 1u] = static_cast<std::uint8_t>((t[i] >> 8) & 0xff);
    }
}

void gf_unpack(Gf& o, const std::uint8_t n[32]) noexcept {
    for (std::size_t i = 0u; i < 16u; ++i) {
        o[i] = static_cast<std::int64_t>(n[2u * i]) + (static_cast<std::int64_t>(n[2u * i + 1u]) << 8);
    }
    o[15] &= 0x7fff;
}

bool gf_is_canonical_y(const std::uint8_t n[32]) noexcept {
    /* Verify n (with top sign bit masked off) < 2^255 - 19. */
    std::uint8_t y[32];
    std::memcpy(y, n, 32u);
    y[31] &= 0x7fu;
    /* 2^255 - 19 in little-endian: ed ff ff ... ff 7f */
    if (y[31] != 0x7fu) return true;
    for (int i = 30; i >= 1; --i) {
        if (y[i] != 0xffu) return true;
    }
    return y[0] < 0xedu;
}

bool bytes_equal_const_time(const std::uint8_t* a, const std::uint8_t* b, std::size_t len) noexcept {
    std::uint8_t diff = 0u;
    for (std::size_t i = 0u; i < len; ++i) diff |= static_cast<std::uint8_t>(a[i] ^ b[i]);
    return diff == 0u;
}

int gf_neq(const Gf& a, const Gf& b) noexcept {
    std::uint8_t c[32]{}, d[32]{};
    gf_pack(c, a);
    gf_pack(d, b);
    return bytes_equal_const_time(c, d, 32u) ? 0 : 1;
}

std::uint8_t gf_par(const Gf& a) noexcept {
    std::uint8_t d[32]{};
    gf_pack(d, a);
    return static_cast<std::uint8_t>(d[0] & 1u);
}

using Point4 = std::array<Gf, 4>; /* Extended twisted Edwards coordinates (X, Y, Z, T) */

void point_add(Point4& p, const Point4& q) noexcept {
    Gf a{}, b{}, c{}, d{}, t{}, e{}, f{}, g{}, h{};
    gf_sub(a, p[1], p[0]);
    gf_sub(t, q[1], q[0]);
    gf_mul(a, a, t);
    gf_add(b, p[0], p[1]);
    gf_add(t, q[0], q[1]);
    gf_mul(b, b, t);
    gf_mul(c, p[3], q[3]);
    gf_mul(c, c, kD2);
    gf_mul(d, p[2], q[2]);
    gf_add(d, d, d);
    gf_sub(e, b, a);
    gf_sub(f, d, c);
    gf_add(g, d, c);
    gf_add(h, b, a);
    gf_mul(p[0], e, f);
    gf_mul(p[1], h, g);
    gf_mul(p[2], g, f);
    gf_mul(p[3], e, h);
}

void point_cswap(Point4& p, Point4& q, int b) noexcept {
    for (std::size_t i = 0u; i < 4u; ++i) gf_sel(p[i], q[i], b);
}

void point_pack(std::uint8_t r[32], const Point4& p) noexcept {
    Gf tx{}, ty{}, zi{};
    gf_inv(zi, p[2]);
    gf_mul(tx, p[0], zi);
    gf_mul(ty, p[1], zi);
    gf_pack(r, ty);
    r[31] ^= static_cast<std::uint8_t>(gf_par(tx) << 7u);
}

void point_scalarmult(Point4& p, const Point4& q_in, const std::uint8_t s[32]) noexcept {
    Point4 q = q_in;
    p[0] = kGf0;
    p[1] = kGf1;
    p[2] = kGf1;
    p[3] = kGf0;
    for (int i = 255; i >= 0; --i) {
        const int b = (s[i / 8] >> (i & 7)) & 1;
        point_cswap(p, q, b);
        point_add(q, p);
        point_add(p, p);
        point_cswap(p, q, b);
    }
}

void point_scalarbase(Point4& p, const std::uint8_t s[32]) noexcept {
    Point4 q{};
    q[0] = kBaseX;
    q[1] = kBaseY;
    q[2] = kGf1;
    gf_mul(q[3], kBaseX, kBaseY);
    point_scalarmult(p, q, s);
}

bool point_unpack_neg(Point4& r, const std::uint8_t p[32]) noexcept {
    if (!gf_is_canonical_y(p)) return false;
    Gf t{}, chk{}, num{}, den{}, den2{}, den4{}, den6{};
    r[2] = kGf1;
    gf_unpack(r[1], p);
    gf_sq(num, r[1]);
    gf_mul(den, num, kD);
    gf_sub(num, num, r[2]);
    gf_add(den, r[2], den);
    gf_sq(den2, den);
    gf_sq(den4, den2);
    gf_mul(den6, den4, den2);
    gf_mul(t, den6, num);
    gf_mul(t, t, den);
    gf_pow2523(t, t);
    gf_mul(t, t, num);
    gf_mul(t, t, den);
    gf_mul(t, t, den);
    gf_mul(r[0], t, den);
    gf_sq(chk, r[0]);
    gf_mul(chk, chk, den);
    if (gf_neq(chk, num) != 0) gf_mul(r[0], r[0], kSqrtM1);
    gf_sq(chk, r[0]);
    gf_mul(chk, chk, den);
    if (gf_neq(chk, num) != 0) return false;
    if (gf_par(r[0]) == static_cast<std::uint8_t>(p[31] >> 7u)) {
        gf_sub(r[0], kGf0, r[0]);
    }
    gf_mul(r[3], r[0], r[1]);
    return true;
}

void mod_l(std::uint8_t r[32], std::int64_t x[64]) noexcept {
    for (int i = 63; i >= 32; --i) {
        std::int64_t carry = 0;
        for (int j = i - 32; j < i - 12; ++j) {
            x[j] += carry - 16LL * x[i] * static_cast<std::int64_t>(kOrderL[static_cast<std::size_t>(j - (i - 32))]);
            carry = (x[j] + 128LL) >> 8;
            x[j] -= carry * 256LL;
        }
        x[i - 12] += carry;
        x[i] = 0;
    }
    std::int64_t carry = 0;
    for (int j = 0; j < 32; ++j) {
        x[j] += carry - (x[31] >> 4) * static_cast<std::int64_t>(kOrderL[static_cast<std::size_t>(j)]);
        carry = x[j] >> 8;
        x[j] &= 255LL;
    }
    for (int j = 0; j < 32; ++j) {
        x[j] -= carry * static_cast<std::int64_t>(kOrderL[static_cast<std::size_t>(j)]);
    }
    for (int i = 0; i < 32; ++i) {
        x[i + 1] += x[i] >> 8;
        r[i] = static_cast<std::uint8_t>(x[i] & 255LL);
    }
}

void reduce_64(std::uint8_t r[32], const std::uint8_t in[64]) noexcept {
    std::int64_t x[64]{};
    for (int i = 0; i < 64; ++i) x[i] = static_cast<std::int64_t>(in[i]);
    mod_l(r, x);
}

bool scalar_less_than_l(const std::uint8_t s[32]) noexcept {
    for (int i = 31; i >= 0; --i) {
        if (s[i] < kOrderL[static_cast<std::size_t>(i)]) return true;
        if (s[i] > kOrderL[static_cast<std::size_t>(i)]) return false;
    }
    return false;
}

std::string trim(std::string s) {
    auto not_space = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), not_space));
    s.erase(std::find_if(s.rbegin(), s.rend(), not_space).base(), s.end());
    return s;
}

std::string unquote(std::string s) {
    s = trim(std::move(s));
    if (s.size() >= 2u && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
        return s.substr(1u, s.size() - 2u);
    }
    return s;
}

}  // namespace

Sha256Digest sha256_bytes(const std::uint8_t* data, std::size_t len) noexcept {
    Sha256Ctx ctx;
    if (len > 0u && data != nullptr) ctx.update(data, len);
    return ctx.finish();
}

Sha512Digest sha512_bytes(const std::uint8_t* data, std::size_t len) noexcept {
    Sha512Ctx ctx;
    if (len > 0u && data != nullptr) ctx.update(data, len);
    return ctx.finish();
}

Diagnostic sha256_file(const std::string& path, Sha256Digest& out_digest) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        return Diagnostic::error(StatusCode::InvalidArgument, "model_pack: failed to open file for SHA-256: " + path);
    }
    Sha256Ctx ctx;
    std::array<std::uint8_t, 8192> buf{};
    while (ifs) {
        ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        const std::streamsize got = ifs.gcount();
        if (got > 0) ctx.update(buf.data(), static_cast<std::size_t>(got));
    }
    out_digest = ctx.finish();
    return Diagnostic::success();
}

std::string hex_encode(const std::uint8_t* data, std::size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2u);
    for (std::size_t i = 0u; i < len; ++i) {
        out.push_back(kHex[(data[i] >> 4u) & 0x0fu]);
        out.push_back(kHex[data[i] & 0x0fu]);
    }
    return out;
}

bool hex_decode(const std::string& hex, std::uint8_t* out, std::size_t expected_bytes) noexcept {
    if (hex.size() != expected_bytes * 2u) return false;
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    for (std::size_t i = 0u; i < expected_bytes; ++i) {
        const int hi = nibble(hex[2u * i]);
        const int lo = nibble(hex[2u * i + 1u]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<std::uint8_t>((hi << 4) | lo);
    }
    return true;
}

Ed25519PublicKey ed25519_public_key_from_seed(const Ed25519Seed& seed) noexcept {
    Sha512Digest az = sha512_bytes(seed.data(), seed.size());
    az[0] &= 248u;
    az[31] &= 127u;
    az[31] |= 64u;
    Point4 p{};
    point_scalarbase(p, az.data());
    Ed25519PublicKey pk{};
    point_pack(pk.data(), p);
    return pk;
}

Ed25519Signature ed25519_sign(
    const Ed25519Seed& seed,
    const std::uint8_t* message,
    std::size_t message_len) noexcept {
    Sha512Digest az = sha512_bytes(seed.data(), seed.size());
    az[0] &= 248u;
    az[31] &= 127u;
    az[31] |= 64u;

    Point4 pk_pt{};
    point_scalarbase(pk_pt, az.data());
    Ed25519PublicKey pk{};
    point_pack(pk.data(), pk_pt);

    /* r = SHA512(az[32..63] || M) mod L */
    Sha512Ctx r_ctx;
    r_ctx.update(az.data() + 32, 32u);
    if (message_len > 0u && message != nullptr) r_ctx.update(message, message_len);
    const Sha512Digest r_full = r_ctx.finish();
    std::uint8_t r_red[32]{};
    reduce_64(r_red, r_full.data());

    /* R = r * B */
    Point4 R_pt{};
    point_scalarbase(R_pt, r_red);
    Ed25519Signature sig{};
    point_pack(sig.data(), R_pt);

    /* h = SHA512(R || A || M) mod L */
    Sha512Ctx h_ctx;
    h_ctx.update(sig.data(), 32u);
    h_ctx.update(pk.data(), 32u);
    if (message_len > 0u && message != nullptr) h_ctx.update(message, message_len);
    const Sha512Digest h_full = h_ctx.finish();
    std::uint8_t h_red[32]{};
    reduce_64(h_red, h_full.data());

    /* S = (r + h * a) mod L */
    std::int64_t x[64]{};
    for (int i = 0; i < 32; ++i) x[i] = static_cast<std::int64_t>(r_red[i]);
    for (int i = 0; i < 32; ++i) {
        for (int j = 0; j < 32; ++j) {
            x[i + j] += static_cast<std::int64_t>(h_red[i]) * static_cast<std::int64_t>(az[static_cast<std::size_t>(j)]);
        }
    }
    mod_l(sig.data() + 32, x);
    return sig;
}

bool ed25519_verify(
    const Ed25519PublicKey& public_key,
    const std::uint8_t* message,
    std::size_t message_len,
    const Ed25519Signature& signature) noexcept {
    /* RFC 8032 strict canonicality checks: S < L and canonical R.y, A.y. */
    if (!scalar_less_than_l(signature.data() + 32)) return false;
    if (!gf_is_canonical_y(signature.data())) return false;

    Point4 A_neg{};
    if (!point_unpack_neg(A_neg, public_key.data())) return false;

    Sha512Ctx h_ctx;
    h_ctx.update(signature.data(), 32u);
    h_ctx.update(public_key.data(), 32u);
    if (message_len > 0u && message != nullptr) h_ctx.update(message, message_len);
    const Sha512Digest h_full = h_ctx.finish();
    std::uint8_t h_red[32]{};
    reduce_64(h_red, h_full.data());

    Point4 p{}, q{};
    point_scalarmult(p, A_neg, h_red);
    point_scalarbase(q, signature.data() + 32);
    point_add(p, q);
    std::uint8_t r_check[32]{};
    point_pack(r_check, p);
    return bytes_equal_const_time(r_check, signature.data(), 32u);
}

std::string canonical_model_pack_payload(const ModelPackManifest& manifest) {
    std::ostringstream oss;
    oss << "spice-v2-model-pack-v1\n"
        << "pack_id=" << manifest.pack_id << "\n"
        << "version=" << manifest.version << "\n"
        << "license=" << manifest.license << "\n"
        << "osdi_abi=" << manifest.osdi_abi << "\n"
        << "binary_file=" << manifest.binary_file << "\n"
        << "binary_sha256=" << manifest.binary_sha256 << "\n"
        << "models=";
    for (std::size_t i = 0u; i < manifest.models.size(); ++i) {
        if (i > 0u) oss << ",";
        oss << manifest.models[i];
    }
    oss << "\n";
    return oss.str();
}

Diagnostic parse_model_pack_manifest(
    const std::string& text,
    ModelPackManifest& out_manifest) {
    out_manifest = ModelPackManifest{};
    std::istringstream iss(text);
    std::string raw_line;
    std::size_t line_no = 0u;
    while (std::getline(iss, raw_line)) {
        ++line_no;
        if (!raw_line.empty() && raw_line.back() == '\r') raw_line.pop_back();
        const std::string line = trim(raw_line);
        if (line.empty() || line[0] == '#') continue;
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) {
            return Diagnostic::error(
                StatusCode::InvalidArgument,
                "model_pack manifest line " + std::to_string(line_no) + ": expected key = value");
        }
        std::string key = trim(line.substr(0u, eq));
        std::string val = unquote(line.substr(eq + 1u));
        for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

        if (key == "pack_id") out_manifest.pack_id = val;
        else if (key == "version") out_manifest.version = val;
        else if (key == "license") out_manifest.license = val;
        else if (key == "osdi_abi") out_manifest.osdi_abi = val;
        else if (key == "binary_file") out_manifest.binary_file = val;
        else if (key == "binary_sha256") out_manifest.binary_sha256 = val;
        else if (key == "publisher_pubkey") out_manifest.publisher_pubkey_hex = val;
        else if (key == "signature") out_manifest.signature_hex = val;
        else if (key == "models") {
            out_manifest.models.clear();
            std::stringstream ss(val);
            std::string item;
            while (std::getline(ss, item, ',')) {
                item = trim(item);
                if (!item.empty()) out_manifest.models.push_back(item);
            }
        }
    }

    if (out_manifest.pack_id.empty() || out_manifest.version.empty() || out_manifest.license.empty() ||
        out_manifest.osdi_abi.empty() || out_manifest.binary_file.empty() ||
        out_manifest.binary_sha256.empty() || out_manifest.publisher_pubkey_hex.empty() ||
        out_manifest.signature_hex.empty()) {
        return Diagnostic::error(
            StatusCode::InvalidArgument,
            "model_pack manifest is missing one or more required signed fields");
    }
    return Diagnostic::success();
}

std::string serialize_model_pack_manifest(const ModelPackManifest& manifest) {
    std::ostringstream oss;
    oss << "# Spice V2 Signed OSDI Model Pack Manifest\n"
        << "pack_id = \"" << manifest.pack_id << "\"\n"
        << "version = \"" << manifest.version << "\"\n"
        << "license = \"" << manifest.license << "\"\n"
        << "osdi_abi = \"" << manifest.osdi_abi << "\"\n"
        << "binary_file = \"" << manifest.binary_file << "\"\n"
        << "binary_sha256 = \"" << manifest.binary_sha256 << "\"\n"
        << "models = \"";
    for (std::size_t i = 0u; i < manifest.models.size(); ++i) {
        if (i > 0u) oss << ",";
        oss << manifest.models[i];
    }
    oss << "\"\n"
        << "publisher_pubkey = \"" << manifest.publisher_pubkey_hex << "\"\n"
        << "signature = \"" << manifest.signature_hex << "\"\n";
    return oss.str();
}

Diagnostic sign_model_pack_manifest(
    ModelPackManifest& manifest,
    const std::string& binary_path_on_disk,
    const Ed25519Seed& publisher_seed) {
    Sha256Digest digest{};
    if (auto d = sha256_file(binary_path_on_disk, digest); !d.ok()) return d;
    manifest.binary_sha256 = hex_encode(digest.data(), digest.size());

    const Ed25519PublicKey pk = ed25519_public_key_from_seed(publisher_seed);
    manifest.publisher_pubkey_hex = hex_encode(pk.data(), pk.size());

    const std::string payload = canonical_model_pack_payload(manifest);
    const Ed25519Signature sig = ed25519_sign(
        publisher_seed,
        reinterpret_cast<const std::uint8_t*>(payload.data()),
        payload.size());
    manifest.signature_hex = hex_encode(sig.data(), sig.size());
    return Diagnostic::success();
}

Diagnostic verify_and_load_model_pack(
    const std::string& manifest_path,
    const std::vector<Ed25519PublicKey>& trusted_pubkeys,
    VerifiedModelPack& out_pack) {
    out_pack = VerifiedModelPack{};
    if (trusted_pubkeys.empty()) {
        return Diagnostic::error(
            StatusCode::InvalidArgument,
            "model_pack verification requires at least one trusted publisher Ed25519 public key (fail-closed)");
    }

    std::ifstream ifs(manifest_path);
    if (!ifs) {
        return Diagnostic::error(StatusCode::InvalidArgument, "model_pack: failed to open manifest: " + manifest_path);
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    ModelPackManifest manifest{};
    if (auto d = parse_model_pack_manifest(oss.str(), manifest); !d.ok()) return d;

    Ed25519PublicKey pk{};
    if (!hex_decode(manifest.publisher_pubkey_hex, pk.data(), pk.size())) {
        return Diagnostic::error(StatusCode::InvalidArgument, "model_pack: malformed publisher_pubkey hex");
    }
    Ed25519Signature sig{};
    if (!hex_decode(manifest.signature_hex, sig.data(), sig.size())) {
        return Diagnostic::error(StatusCode::InvalidArgument, "model_pack: malformed Ed25519 signature hex");
    }
    Sha256Digest expected_sha{};
    if (!hex_decode(manifest.binary_sha256, expected_sha.data(), expected_sha.size())) {
        return Diagnostic::error(StatusCode::InvalidArgument, "model_pack: malformed binary_sha256 hex");
    }

    bool trusted = false;
    for (const auto& tk : trusted_pubkeys) {
        if (bytes_equal_const_time(tk.data(), pk.data(), pk.size())) {
            trusted = true;
            break;
        }
    }
    if (!trusted) {
        return Diagnostic::error(
            StatusCode::InvalidArgument,
            "model_pack: untrusted publisher Ed25519 public key (rejected fail-closed)");
    }

    const std::string payload = canonical_model_pack_payload(manifest);
    if (!ed25519_verify(
            pk,
            reinterpret_cast<const std::uint8_t*>(payload.data()),
            payload.size(),
            sig)) {
        return Diagnostic::error(
            StatusCode::InvalidArgument,
            "model_pack: Ed25519 signature verification failed (manifest tampered or invalid signature)");
    }

    std::filesystem::path bin_path(manifest.binary_file);
    if (bin_path.is_relative()) {
        bin_path = std::filesystem::path(manifest_path).parent_path() / bin_path;
    }
    const std::string resolved_bin = bin_path.string();

    Sha256Digest actual_sha{};
    if (auto d = sha256_file(resolved_bin, actual_sha); !d.ok()) return d;
    if (!bytes_equal_const_time(actual_sha.data(), expected_sha.data(), expected_sha.size())) {
        return Diagnostic::error(
            StatusCode::InvalidArgument,
            "model_pack: SHA-256 binary integrity mismatch for '" + resolved_bin + "'");
    }

    std::shared_ptr<OsdiLibrary> lib;
    if (auto d = OsdiLibrary::load(resolved_bin, lib); !d.ok()) return d;

    const std::string runtime_abi = std::to_string(lib->abi_major()) + "." + std::to_string(lib->abi_minor());
    if (runtime_abi != manifest.osdi_abi) {
        return Diagnostic::error(
            StatusCode::InvalidArgument,
            "model_pack: OSDI ABI mismatch (manifest=" + manifest.osdi_abi + ", binary=" + runtime_abi + ")");
    }

    const auto exported = lib->model_names();
    for (const auto& req_model : manifest.models) {
        if (std::find(exported.begin(), exported.end(), req_model) == exported.end()) {
            return Diagnostic::error(
                StatusCode::InvalidArgument,
                "model_pack: declared model '" + req_model + "' not exported by verified OSDI binary");
        }
    }

    out_pack.manifest = std::move(manifest);
    out_pack.resolved_binary_path = resolved_bin;
    out_pack.library = std::move(lib);
    return Diagnostic::success();
}

}  // namespace spice::osdi
