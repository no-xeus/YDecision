#include "stones.h"
#include "terrain.h"
#include "sites.h"
#include <algorithm>

using glm::dvec3;
using glm::vec3;

struct StoneData {   // as in shaders/common.glsl
    vec3 pos;
    float size;
    uint32_t seed;
};
static_assert(sizeof(StoneData) == 20);

Stones::Stones(Gpu& gpu, const World& world) : gpu_(gpu), world_(world), places_(ACROSS * ACROSS) {
    for (Buffer& b : buffer_)
        b = gpu.make_buffer(sizeof(StoneData) * places_.size(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
}
Stones::~Stones() {
    for (Buffer& b : buffer_) gpu_.drop(b);
}

static uint64_t mix(uint64_t h) {
    h ^= h >> 32;
    h *= 0xD6E8FEB86659FD93ull;
    h ^= h >> 32;
    h *= 0xD6E8FEB86659FD93ull;
    return h ^ h >> 32;
}

Stones::Seen Stones::update(const Camera& cam, const Site* site) {
    drawn_.clear();
    const Body& b = world_.nearest(cam.pos);
    const int index = int(&b - world_.bodies.data());
    const dvec3 off = cam.pos - b.pos, up = glm::normalize(off);
    if (glm::length(off) - b.radius - b.height(up) > 120) return {};

    // Places are the squares of a level of the terrain's quadtree, 1 to 2 m wide.
    const int level = int(std::ceil(std::log2(b.radius * 2 / 1.9)));
    const double wide = 2.0 / double(1ull << level);
    const terrain::Key key = terrain::under(index, up, level);
    if (index != body_ || key.face != face_ || scars_ != b.scars) {
        scars_ = b.scars;
        body_ = index, face_ = key.face;
        std::fill(places_.begin(), places_.end(), Place{});
    }
    auto dir = [&](double x, double y) { return terrain::direction(key.face, x * wide - 1, y * wide - 1); };
    const double ground = b.radius + b.height(up);
    const dvec3 corner = dir(key.x, key.y) * ground;
    const dvec3 ex = dir(key.x + 1.0, key.y) * ground - corner, ey = dir(key.x, key.y + 1.0) * ground - corner;
    // Vectors that turn metres into places, both level.
    const dvec3 n = glm::cross(ex, ey);
    const dvec3 across = glm::cross(ey, n) / glm::dot(n, n), along = glm::cross(n, ex) / glm::dot(n, n);
    const dvec3 in = up * ground - corner;
    const double fx = glm::dot(in, across), fy = glm::dot(in, along);
    const double range = (ACROSS / 2 - 2) * std::min(glm::length(ex), glm::length(ey));

    const dvec3 ahead = cam.rot * dvec3(0, 0, -1);
    auto* out = static_cast<StoneData*>(buffer_[gpu_.frame].mapped);
    int budget = 500;
    const int64_t x0 = int64_t(key.x) - ACROSS / 2, y0 = int64_t(key.y) - ACROSS / 2, most = int64_t(1) << level;
    for (int64_t y = y0; y < y0 + ACROSS; ++y)
        for (int64_t x = x0; x < x0 + ACROSS; ++x) {
            const uint32_t i = uint32_t(y & (ACROSS - 1)) * ACROSS + uint32_t(x & (ACROSS - 1));
            Place& p = places_[i];
            if ((p.x != x || p.y != y) && budget > 0) {
                p = {x, y, {}, 0, 0};
                const uint64_t h = mix(uint64_t(x) * 0x9E3779B97F4A7C15ull ^ uint64_t(y) * 0xC2B2AE3D27D4EB4Full ^ uint64_t(index * 6 + key.face) * 0x165667B19E3779F9ull);
                auto part = [&](int shift) { return double(h >> shift & 1023) / 1023; };
                // Many small ones, few large ones; they lie in fields with bare ground between.
                const uint64_t g = mix(uint64_t(x >> 3) * 0x9E3779B97F4A7C15ull ^ uint64_t(y >> 3) * 0xC2B2AE3D27D4EB4Full ^ 77);
                const double field = 0.15 + 0.6 * double(g & 1023) / 1023;
                if (x >= 0 && y >= 0 && x < most && y < most && part(0) < field) {
                    --budget;
                    p.seed = uint32_t(h >> 32);
                    p.size = float(0.04 + 0.28 * std::pow(part(10), 5));
                    const dvec3 d = glm::normalize(dir(double(x) + 0.25 + 0.5 * part(20), double(y) + 0.25 + 0.5 * part(40)));
                    p.pos = d * (b.radius + b.height(d) + p.size * 0.12);
                }
            }
            const bool good = p.x == x && p.y == y && p.size > 0;
            StoneData s{{}, 0, p.seed};
            if (good) {
                const dvec3 to = p.pos - off;
                const double away = glm::length(to);
                // They grow out of the ground at the edge, small ones closer, so none pops up.
                const double seen = std::min(range, 25 + 400.0 * p.size);
                s.pos = vec3(to);
                s.size = p.size * float(std::clamp((seen - away) / (seen * 0.2), 0.0, 1.0));
                if (site && s.size > 0) s.size *= float(site->stone_scale(b.pos + p.pos));
                if (s.size > 0.004f && glm::dot(to, ahead) > -0.5) drawn_.push_back({i, away < 60.0 * p.size + 2});
            }
            out[i] = s;
        }
    // Near ones first, they hide the others.
    std::stable_partition(drawn_.begin(), drawn_.end(), [](auto& d) { return d.second; });
    Seen seen;
    seen.at = buffer_[gpu_.frame].address;
    seen.across = vec3(across);
    seen.along = vec3(along);
    // Seen from the camera straight above its place on the ground; whole rounds do not matter.
    seen.zero = {float(double(key.x & (ACROSS - 1)) + fx), float(double(key.y & (ACROSS - 1)) + fy)};
    return seen;
}

void Stones::draw(VkCommandBuffer cmd) const {
    // The shader tells by the number of the first corner how round to make it.
    for (auto& [i, near] : drawn_) vkCmdDraw(cmd, near ? 20 * 12 * 6 : 8 * 5 * 6, 1, near ? 0 : 6000, i);
}
