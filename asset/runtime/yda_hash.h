// Content digests for .yda payloads: BLAKE2b (RFC 7693) with a 16-byte output, the same as Python's
// hashlib.blake2b(data, digest_size=16) that asset/yda/export.py writes into the metadata's "content" object.
#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace yda {

using Digest = std::array<uint8_t, 16>;

class Blake2b {
public:
    explicit Blake2b(uint32_t out_bytes = 16);
    void update(std::span<const uint8_t> data);
    void update(const void* data, size_t size) { update({static_cast<const uint8_t*>(data), size}); }
    Digest digest16();                      // finishes; the first 16 bytes of the output
    std::array<uint8_t, 64> finish();       // finishes; out_bytes of it are the hash

private:
    void compress(const uint8_t block[128], bool last);
    uint64_t h_[8], t_[2] = {0, 0};
    uint8_t buf_[128] = {};
    size_t fill_ = 0;
    uint32_t out_;
};

Digest digest(std::span<const uint8_t> data);
std::string hex(const Digest& d);
std::optional<Digest> parse_hex(std::string_view s);   // 32 hex digits

}  // namespace yda
