#pragma once
// Gradient noise in doubles: at 1000 km from the centre it is still smooth below a millimetre.
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>

inline uint32_t hash3(int64_t x, int64_t y, int64_t z, uint32_t seed = 0) {
    uint64_t h = uint64_t(x) * 0x9E3779B97F4A7C15ull ^ uint64_t(y) * 0xC2B2AE3D27D4EB4Full ^
                 uint64_t(z) * 0x165667B19E3779F9ull ^ (uint64_t(seed) * 0xD6E8FEB86659FD93ull);
    h ^= h >> 32;
    h *= 0xD6E8FEB86659FD93ull;
    h ^= h >> 32;
    return uint32_t(h);
}

// About -1..1, features one unit wide.
inline double noise(const glm::dvec3& p, uint32_t seed = 0) {
    static constexpr double G[16][3] = {{1, 1, 0},  {-1, 1, 0},  {1, -1, 0}, {-1, -1, 0}, {1, 0, 1},  {-1, 0, 1},
                                        {1, 0, -1}, {-1, 0, -1}, {0, 1, 1},  {0, -1, 1},  {0, 1, -1}, {0, -1, -1},
                                        {1, 1, 0},  {-1, 1, 0},  {0, -1, 1}, {0, -1, -1}};
    const glm::dvec3 f0 = glm::floor(p), f = p - f0;
    const int64_t x = int64_t(f0.x), y = int64_t(f0.y), z = int64_t(f0.z);
    const glm::dvec3 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    auto corner = [&](int i, int j, int k) {
        const double* g = G[hash3(x + i, y + j, z + k, seed) & 15];
        return g[0] * (f.x - i) + g[1] * (f.y - j) + g[2] * (f.z - k);
    };
    auto mix = [](double a, double b, double t) { return a + (b - a) * t; };
    return mix(mix(mix(corner(0, 0, 0), corner(1, 0, 0), u.x), mix(corner(0, 1, 0), corner(1, 1, 0), u.x), u.y),
               mix(mix(corner(0, 0, 1), corner(1, 0, 1), u.x), mix(corner(0, 1, 1), corner(1, 1, 1), u.x), u.y), u.z);
}

// Layers of noise, each half as wide and half as high. About -1..1.
inline double fbm(glm::dvec3 p, int octaves, uint32_t seed) {
    double sum = 0, amp = 0.5;
    for (int i = 0; i < octaves; ++i, p *= 2.03, amp *= 0.5) sum += amp * noise(p, seed + i);
    return sum;
}

// Sharp crests, with detail gathered on the crests and smooth valleys. 0..1.
inline double ridged(glm::dvec3 p, int octaves, uint32_t seed) {
    double sum = 0, amp = 0.5, weight = 1;
    for (int i = 0; i < octaves; ++i, p *= 2.03, amp *= 0.5) {
        double n = 1.0 - std::abs(noise(p, seed + i));
        n = n * n * weight;
        weight = glm::clamp(n * 1.6, 0.0, 1.0);
        sum += n * amp;
    }
    return sum;
}
