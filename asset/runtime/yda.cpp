#include "yda.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace yda {

namespace {
bool fail(std::string* e, const char* why) {
    if (e) *e = why;
    return false;
}
struct MeshHead { uint32_t vertices, indices, ranges, flags; float error_m, distance_m; uint32_t reserved[2]; };
static_assert(sizeof(MeshHead) == 32);
}  // namespace

float half_to_float(uint16_t h) {
    const uint32_t s = (h >> 15) & 1, e = (h >> 10) & 31, m = h & 1023;
    float v = e == 0 ? std::ldexp(float(m), -24) : e == 31 ? (m ? NAN : INFINITY) : std::ldexp(float(m | 1024), int(e) - 25);
    return s ? -v : v;
}

void unpack_normal(uint32_t p, float n[3]) {
    float x = float(int16_t(p & 0xffff)) / 32767.f, y = float(int16_t(p >> 16)) / 32767.f;
    const float z = 1 - std::fabs(x) - std::fabs(y);
    if (z < 0) {
        const float ox = x;
        x = (1 - std::fabs(y)) * (x >= 0 ? 1.f : -1.f);
        y = (1 - std::fabs(ox)) * (y >= 0 ? 1.f : -1.f);
    }
    const float l = std::sqrt(x * x + y * y + z * z);
    n[0] = x / l, n[1] = y / l, n[2] = z / l;
}

void unpack_tangent(uint32_t p, float t[4]) {
    auto f = [&](int shift, int bits) {
        int v = int((p >> shift) & ((1u << bits) - 1));
        if (v >= 1 << (bits - 1)) v -= 1 << bits;
        return std::max(float(v) / float((1 << (bits - 1)) - 1), -1.f);
    };
    t[0] = f(0, 10), t[1] = f(10, 10), t[2] = f(20, 10), t[3] = f(30, 2);
}

std::optional<Asset> Asset::open(std::span<const uint8_t> b, std::string* e) {
    Asset a;
    if (b.size() < sizeof(Header)) return fail(e, "shorter than the header"), std::nullopt;
    std::memcpy(&a.header_, b.data(), sizeof(Header));
    const Header& h = a.header_;
    if (h.magic != MAGIC) return fail(e, "not a .yda file"), std::nullopt;
    if (h.version != VERSION) return fail(e, "unsupported .yda version"), std::nullopt;
    if (h.chunks == 0 || h.chunks > 4096 || h.lods == 0 || h.lods > 16) return fail(e, "implausible chunk or LOD count"), std::nullopt;
    const size_t table = sizeof(Header) + size_t(h.chunks) * sizeof(Chunk);
    if (b.size() < table) return fail(e, "chunk table not loaded"), std::nullopt;
    a.chunks_.resize(h.chunks);
    std::memcpy(a.chunks_.data(), b.data() + sizeof(Header), h.chunks * sizeof(Chunk));
    uint32_t group = 0;
    for (const Chunk& c : a.chunks_) {
        if (c.offset % 16 || c.offset < table) return fail(e, "misplaced chunk"), std::nullopt;
        if (c.group < group || c.group >= h.groups) return fail(e, "chunks out of streaming order"), std::nullopt;
        group = c.group;
        if (c.type == MESH && c.index >= h.lods) return fail(e, "mesh LOD out of range"), std::nullopt;
    }
    a.bytes_ = b;
    return a;
}

std::vector<Group> Asset::groups() const {
    std::vector<Group> g(header_.groups, Group{0, 0});
    std::vector<bool> seen(header_.groups, false);
    for (const Chunk& c : chunks_) {
        Group& x = g[c.group];
        const uint64_t start = c.group == 0 ? 0 : c.offset;
        if (!seen[c.group]) x.offset = start, seen[c.group] = true;
        x.offset = std::min(x.offset, start);
        x.size = std::max(x.offset + x.size, c.offset + c.size) - x.offset;
    }
    return g;
}

uint64_t Asset::bytes_for(uint32_t group) const {
    uint64_t end = 0;
    for (const Chunk& c : chunks_)
        if (c.group <= group) end = std::max(end, c.offset + c.size);
    return end;
}

const Chunk* Asset::find(uint32_t type, uint32_t index, uint32_t level) const {
    for (const Chunk& c : chunks_)
        if (c.type == type && c.index == index && c.level == level) return &c;
    return nullptr;
}

std::optional<MeshView> Asset::mesh(uint32_t lod) const {
    const Chunk* c = find(MESH, lod, 0);
    if (!c || !loaded(*c) || c->size < sizeof(MeshHead)) return std::nullopt;
    const uint8_t* p = bytes_.data() + c->offset;
    MeshHead h;
    std::memcpy(&h, p, sizeof h);
    const size_t ranges = (size_t(h.ranges) * sizeof(Range) + 15) / 16 * 16;
    const size_t need = sizeof h + ranges + size_t(h.vertices) * sizeof(Vertex) + size_t(h.indices) * ((h.flags & 1) ? 2 : 4);
    if (need > c->size || h.vertices != c->p0 || h.indices != c->p1) return std::nullopt;
    MeshView v;
    v.vertex_count = h.vertices, v.index_count = h.indices, v.index16 = h.flags & 1;
    v.error_m = h.error_m, v.distance_m = h.distance_m;
    v.ranges = {reinterpret_cast<const Range*>(p + sizeof h), h.ranges};
    v.vertices = reinterpret_cast<const Vertex*>(p + sizeof h + ranges);
    v.indices = p + sizeof h + ranges + size_t(h.vertices) * sizeof(Vertex);
    return v;
}

std::optional<TextureView> Asset::texture(uint32_t slot, uint32_t level) const {
    const Chunk* c = find(TEXM, slot, level);
    if (!c || !loaded(*c)) return std::nullopt;
    return TextureView{slot, level, c->p0, c->p1, {bytes_.data() + c->offset, c->size}};
}

int Asset::finest_mip(uint32_t slot) const {
    int best = -1;
    for (const Chunk& c : chunks_)
        if (c.type == TEXM && c.index == slot && loaded(c) && (best < 0 || c.level < best)) best = c.level;
    return best;
}

int Asset::finest_lod() const {
    for (uint32_t l = 0; l < header_.lods; ++l)
        if (mesh(l)) return int(l);
    return -1;
}

std::string_view Asset::meta() const {
    const Chunk* c = find(META, 0, 0);
    if (!c || !loaded(*c)) return {};
    return {reinterpret_cast<const char*>(bytes_.data() + c->offset), c->size};
}

std::span<const uint8_t> Asset::collision() const {
    const Chunk* c = find(COLL, 0, 0);
    if (!c || !loaded(*c)) return {};
    return {bytes_.data() + c->offset, c->size};
}

uint32_t Asset::select_lod(double distance, double fov_y, double screen_h, double pixels) const {
    const int finest = finest_lod();
    if (finest < 0) return 0;
    const double px_per_m = screen_h / (2 * std::max(distance, 1e-6) * std::tan(fov_y / 2));
    uint32_t pick = uint32_t(finest);
    for (uint32_t l = uint32_t(finest) + 1; l < header_.lods; ++l) {
        const auto m = mesh(l);
        if (!m || m->error_m * px_per_m > pixels) break;
        pick = l;
    }
    return pick;
}

}  // namespace yda
