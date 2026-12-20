#pragma once
#include <bit>
#include <cstdint>
#include <span>

namespace yd::terrain {
// Non-security identity for accidentally mixed bakes. Mirrors the generator's byte-wise digest convention.
inline uint64_t ground_id(uint64_t seed, std::span<const float> heights) {
    uint64_t id=1469598103934665603ull;
    auto add=[&](uint64_t v,int bytes){
        for(int i=0;i<bytes;++i) { id=(id^(v&255))*1099511628211ull; v>>=8; }
    };
    add(seed,8);
    add(heights.size(),8);
    for(float h:heights) add(std::bit_cast<uint32_t>(h),4);
    return id;
}
}
