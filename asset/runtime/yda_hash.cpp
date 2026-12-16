#include "yda_hash.h"
#include <algorithm>
#include <cstring>

namespace yda {

namespace {
constexpr uint64_t IV[8] = {0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull, 0xa54ff53a5f1d36f1ull,
                            0x510e527fade682d1ull, 0x9b05688c2b3e6c1full, 0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull};
constexpr uint8_t SIGMA[12][16] = {
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}, {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
    {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4}, {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
    {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13}, {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
    {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11}, {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
    {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5}, {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0},
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}, {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3}};
inline uint64_t rotr(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }
inline uint64_t load64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = v << 8 | p[i];
    return v;
}
}  // namespace

Blake2b::Blake2b(uint32_t out_bytes) : out_(out_bytes < 1 ? 1 : out_bytes > 64 ? 64 : out_bytes) {
    for (int i = 0; i < 8; ++i) h_[i] = IV[i];
    h_[0] ^= 0x01010000ull ^ out_;   // parameter block: digest length, no key, fanout 1, depth 1
}

void Blake2b::compress(const uint8_t block[128], bool last) {
    uint64_t m[16], v[16];
    for (int i = 0; i < 16; ++i) m[i] = load64(block + 8 * i);
    for (int i = 0; i < 8; ++i) v[i] = h_[i], v[i + 8] = IV[i];
    v[12] ^= t_[0], v[13] ^= t_[1];
    if (last) v[14] = ~v[14];
    auto g = [&](int a, int b, int c, int d, uint64_t x, uint64_t y) {
        v[a] = v[a] + v[b] + x, v[d] = rotr(v[d] ^ v[a], 32);
        v[c] = v[c] + v[d], v[b] = rotr(v[b] ^ v[c], 24);
        v[a] = v[a] + v[b] + y, v[d] = rotr(v[d] ^ v[a], 16);
        v[c] = v[c] + v[d], v[b] = rotr(v[b] ^ v[c], 63);
    };
    for (int r = 0; r < 12; ++r) {
        const uint8_t* s = SIGMA[r];
        g(0, 4, 8, 12, m[s[0]], m[s[1]]), g(1, 5, 9, 13, m[s[2]], m[s[3]]);
        g(2, 6, 10, 14, m[s[4]], m[s[5]]), g(3, 7, 11, 15, m[s[6]], m[s[7]]);
        g(0, 5, 10, 15, m[s[8]], m[s[9]]), g(1, 6, 11, 12, m[s[10]], m[s[11]]);
        g(2, 7, 8, 13, m[s[12]], m[s[13]]), g(3, 4, 9, 14, m[s[14]], m[s[15]]);
    }
    for (int i = 0; i < 8; ++i) h_[i] ^= v[i] ^ v[i + 8];
}

void Blake2b::update(std::span<const uint8_t> data) {
    const uint8_t* p = data.data();
    size_t n = data.size();
    while (n > 0) {
        // The last block is compressed only in finish(), with the final flag, so a full buffer waits for more.
        if (fill_ == 128) {
            t_[0] += 128;
            if (t_[0] < 128) ++t_[1];
            compress(buf_, false);
            fill_ = 0;
        }
        const size_t take = std::min(n, size_t(128) - fill_);
        memcpy(buf_ + fill_, p, take);
        fill_ += take, p += take, n -= take;
    }
}

std::array<uint8_t, 64> Blake2b::finish() {
    t_[0] += fill_;
    if (t_[0] < fill_) ++t_[1];
    memset(buf_ + fill_, 0, 128 - fill_);
    compress(buf_, true);
    std::array<uint8_t, 64> out{};
    for (int i = 0; i < 8; ++i)
        for (int b = 0; b < 8; ++b) out[size_t(8 * i + b)] = uint8_t(h_[i] >> (8 * b));
    return out;
}

Digest Blake2b::digest16() {
    const auto full = finish();
    Digest d;
    memcpy(d.data(), full.data(), 16);
    return d;
}

Digest digest(std::span<const uint8_t> data) {
    Blake2b b(16);
    b.update(data);
    return b.digest16();
}

std::string hex(const Digest& d) {
    static const char* X = "0123456789abcdef";
    std::string s(32, '0');
    for (size_t i = 0; i < 16; ++i) s[2 * i] = X[d[i] >> 4], s[2 * i + 1] = X[d[i] & 15];
    return s;
}

std::optional<Digest> parse_hex(std::string_view s) {
    if (s.size() != 32) return std::nullopt;
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    Digest d;
    for (size_t i = 0; i < 16; ++i) {
        const int a = nib(s[2 * i]), b = nib(s[2 * i + 1]);
        if (a < 0 || b < 0) return std::nullopt;
        d[i] = uint8_t(a << 4 | b);
    }
    return d;
}

}  // namespace yda
