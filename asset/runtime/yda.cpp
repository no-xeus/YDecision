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
constexpr uint64_t pad16(uint64_t n) { return (n + 15) / 16 * 16; }
bool finite(float f) { return std::isfinite(f); }
bool aligned(const void* p, size_t n) { return reinterpret_cast<uintptr_t>(p) % n == 0; }
bool half_finite(uint16_t h) { return ((h >> 10) & 31) != 31; }
}  // namespace

float half_to_float(uint16_t h) {
    const uint32_t s = (h >> 15) & 1, e = (h >> 10) & 31, m = h & 1023;
    float v = e == 0 ? std::ldexp(float(m), -24) : e == 31 ? (m ? NAN : INFINITY) : std::ldexp(float(m | 1024), int(e) - 25);
    return s ? -v : v;
}

void unpack_normal(uint32_t p, float n[3]) {
    float x = float(int16_t(p & 0xffff)) / 32767.f, y = float(int16_t(p >> 16)) / 32767.f;
    x = std::max(x, -1.f), y = std::max(y, -1.f);
    const float z = 1 - std::fabs(x) - std::fabs(y);
    if (z < 0) {
        const float ox = x;
        x = (1 - std::fabs(y)) * (x >= 0 ? 1.f : -1.f);
        y = (1 - std::fabs(ox)) * (y >= 0 ? 1.f : -1.f);
    }
    const float l = std::max(std::sqrt(x * x + y * y + z * z), 1e-12f);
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

uint64_t texture_bytes(uint32_t width) {
    const uint64_t b = (uint64_t(width) + 3) / 4;
    return b * b * 16;
}

uint32_t count_materials(std::string_view m) {
    const size_t at = m.find("\"materials\":[");
    if (at == std::string_view::npos) return 0;
    uint32_t depth = 0, n = 0;
    bool text = false, escaped = false;
    for (size_t i = at + 13; i < m.size(); ++i) {
        const char c = m[i];
        if (text) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '"') text = false;
            continue;
        }
        if (c == '"') text = true;
        else if (c == '{' || c == '[') n += depth++ == 0 && c == '{';
        else if (c == '}' || c == ']') {
            if (depth == 0) return c == ']' ? n : 0;
            --depth;
        }
    }
    return 0;   // never closed
}

namespace {
// The head and sizes only: cheap, for payloads already checked in full.
std::optional<MeshView> parse_mesh(std::span<const uint8_t> p, const Chunk& c, std::string* e) {
    if (c.type != MESH) return fail(e, "not a mesh chunk"), std::nullopt;
    if (p.size() != c.size || p.size() < sizeof(MeshHead)) return fail(e, "mesh: payload shorter than its head"), std::nullopt;
    if (!aligned(p.data(), 4)) return fail(e, "mesh: payload misaligned"), std::nullopt;
    MeshHead m;
    std::memcpy(&m, p.data(), sizeof m);
    if (m.flags & ~1u || m.reserved[0] || m.reserved[1]) return fail(e, "mesh: unknown flags"), std::nullopt;
    if (m.vertices != c.p0 || m.indices != c.p1) return fail(e, "mesh: counts disagree with the chunk table"), std::nullopt;
    const bool small = m.flags & 1;
    if (m.vertices == 0 || m.vertices > (small ? 65536u : limit::VERTICES)) return fail(e, "mesh: vertex count out of range"), std::nullopt;
    if (m.indices == 0 || m.indices % 3 || m.indices > limit::INDICES) return fail(e, "mesh: index count not whole triangles"), std::nullopt;
    if (m.ranges == 0 || m.ranges > limit::RANGES) return fail(e, "mesh: material range count out of range"), std::nullopt;
    if (!finite(m.error_m) || !finite(m.distance_m) || m.error_m < 0 || m.distance_m < 0) return fail(e, "mesh: bad error or distance"), std::nullopt;
    // All in 64 bits: nothing here can wrap.
    const uint64_t ranges_at = sizeof m, verts_at = ranges_at + pad16(uint64_t(m.ranges) * sizeof(Range));
    const uint64_t index_at = verts_at + uint64_t(m.vertices) * sizeof(Vertex), end = index_at + uint64_t(m.indices) * (small ? 2 : 4);
    if (end > p.size() || pad16(end) < p.size()) return fail(e, "mesh: payload size disagrees with its counts"), std::nullopt;
    MeshView v;
    v.vertex_count = m.vertices, v.index_count = m.indices, v.index16 = small;
    v.error_m = m.error_m, v.distance_m = m.distance_m;
    v.ranges = {reinterpret_cast<const Range*>(p.data() + ranges_at), m.ranges};
    v.vertices = reinterpret_cast<const Vertex*>(p.data() + verts_at);
    v.indices = p.data() + index_at;
    return v;
}
}  // namespace

std::optional<MeshView> read_mesh(std::span<const uint8_t> p, const Chunk& c, uint32_t materials, const Header& h, std::string* e) {
    const auto parsed = parse_mesh(p, c, e);
    if (!parsed) return std::nullopt;
    const MeshView& v = *parsed;
    const uint32_t vertex_count = v.vertex_count, index_count = v.index_count;
    // Ranges: in order, whole triangles, one after another, covering every index once.
    const uint32_t most = materials ? std::min(materials, limit::MATERIALS) : limit::MATERIALS;
    uint64_t next = 0;
    for (const Range& r : v.ranges) {
        if (r.material >= most) return fail(e, "mesh: material out of range"), std::nullopt;
        if (r.first != next || r.count == 0 || r.count % 3) return fail(e, "mesh: material ranges overlap, leave gaps or split triangles"), std::nullopt;
        next = uint64_t(r.first) + r.count;
        if (next > index_count) return fail(e, "mesh: material range past the indices"), std::nullopt;
    }
    if (next != index_count) return fail(e, "mesh: material ranges do not cover every index"), std::nullopt;
    for (uint32_t i = 0; i < index_count; ++i)
        if (v.index(i) >= vertex_count) return fail(e, "mesh: index past the vertices"), std::nullopt;
    // Positions near the bounds of the asset: coarser LODs may move a little outside them.
    const float slack = std::max(h.radius, 0.01f) * 0.25f + 0.01f;
    for (uint32_t i = 0; i < vertex_count; ++i) {
        const Vertex& x = v.vertices[i];
        for (int k = 0; k < 3; ++k)
            if (!finite(x.position[k]) || x.position[k] < h.bounds_min[k] - slack || x.position[k] > h.bounds_max[k] + slack)
                return fail(e, "mesh: vertex outside the asset's bounds"), std::nullopt;
        for (uint16_t u : {x.uv0[0], x.uv0[1], x.uv1[0], x.uv1[1]})
            if (!half_finite(u)) return fail(e, "mesh: UV not finite"), std::nullopt;
    }
    return v;
}

std::optional<TextureView> read_texture(std::span<const uint8_t> p, const Chunk& c, std::string* e) {
    if (c.type != TEXM || c.index >= SLOTS) return fail(e, "not a texture chunk"), std::nullopt;
    if (c.p0 != SLOT_FORMAT[c.index]) return fail(e, "texture: wrong format for its slot"), std::nullopt;
    if (c.p1 == 0 || c.p1 > limit::TEXTURE || p.size() != c.size || p.size() != texture_bytes(c.p1)) return fail(e, "texture: payload size disagrees with its width"), std::nullopt;
    return TextureView{c.index, c.level, c.p0, c.p1, p};
}

std::optional<std::vector<Shape>> read_collision(std::span<const uint8_t> p, std::string* e) {
    if (!aligned(p.data(), 4)) return fail(e, "collision: payload misaligned"), std::nullopt;
    auto u32 = [&](uint64_t at) {
        uint32_t x;
        std::memcpy(&x, p.data() + at, 4);
        return x;
    };
    if (p.size() < 16) return fail(e, "collision: shorter than its head"), std::nullopt;
    const uint32_t count = u32(0);
    if (count > limit::SHAPES || u32(4) || u32(8) || u32(12)) return fail(e, "collision: bad shape count"), std::nullopt;
    std::vector<Shape> out;
    out.reserve(count);
    uint64_t at = 16;
    for (uint32_t s = 0; s < count; ++s) {
        if (at + 16 > p.size()) return fail(e, "collision: truncated shape"), std::nullopt;
        const uint32_t type = u32(at), points = u32(at + 4), tris = u32(at + 8);
        if (u32(at + 12)) return fail(e, "collision: reserved field set"), std::nullopt;
        at += 16;
        Shape x{};
        if (type == Shape::Box) {
            if (points || tris || at + 40 > p.size()) return fail(e, "collision: truncated box"), std::nullopt;
            float f[10];
            std::memcpy(f, p.data() + at, sizeof f);
            at += 40;
            x.type = Shape::Box;
            double q = 0;
            for (int k = 0; k < 10; ++k)
                if (!finite(f[k])) return fail(e, "collision: box not finite"), std::nullopt;
            for (int k = 0; k < 3; ++k) {
                x.centre[k] = f[k], x.half[k] = f[3 + k];
                if (f[3 + k] <= 0 || f[3 + k] > limit::EXTENT || std::fabs(f[k]) > limit::EXTENT) return fail(e, "collision: box size out of range"), std::nullopt;
            }
            for (int k = 0; k < 4; ++k) x.rot[k] = f[6 + k], q += double(f[6 + k]) * f[6 + k];
            if (std::fabs(q - 1) > 1e-3) return fail(e, "collision: box rotation not a unit quaternion"), std::nullopt;
        } else if (type == Shape::Hull || type == Shape::Mesh) {
            x.type = Shape::Type(type);
            if (points > limit::POINTS || tris > limit::TRIANGLES) return fail(e, "collision: too many points or triangles"), std::nullopt;
            if (type == Shape::Hull ? points < 4 || tris < 4 : points < 3 || tris < 1) return fail(e, "collision: too few points or triangles"), std::nullopt;
            const uint64_t pb = uint64_t(points) * 12, tb = uint64_t(tris) * 12;
            if (at + pb + tb > p.size()) return fail(e, "collision: truncated points or triangles"), std::nullopt;
            x.points = {reinterpret_cast<const float*>(p.data() + at), size_t(points) * 3};
            x.triangles = {reinterpret_cast<const uint32_t*>(p.data() + at + pb), size_t(tris) * 3};
            at += pb + tb;
            for (float f : x.points)
                if (!finite(f) || std::fabs(f) > limit::EXTENT) return fail(e, "collision: point not finite or too far"), std::nullopt;
            for (size_t t = 0; t < x.triangles.size(); t += 3) {
                const uint32_t a = x.triangles[t], b = x.triangles[t + 1], c = x.triangles[t + 2];
                if (a >= points || b >= points || c >= points) return fail(e, "collision: triangle index past the points"), std::nullopt;
                if (a == b || b == c || a == c) return fail(e, "collision: degenerate triangle"), std::nullopt;
            }
        } else {
            return fail(e, "collision: unknown shape type"), std::nullopt;
        }
        out.push_back(x);
    }
    if (at != p.size()) return fail(e, "collision: payload longer than its shapes"), std::nullopt;
    return out;
}

std::optional<Asset> Asset::open(std::span<const uint8_t> b, std::string* e) {
    Asset a;
    if (!aligned(b.data(), 4)) return fail(e, "bytes not 4-byte aligned"), std::nullopt;
    if (b.size() < sizeof(Header)) return fail(e, "shorter than the header"), std::nullopt;
    std::memcpy(&a.header_, b.data(), sizeof(Header));
    const Header& h = a.header_;
    if (h.magic != MAGIC) return fail(e, "not a .yda file"), std::nullopt;
    if (h.version != VERSION) return fail(e, "unsupported .yda version"), std::nullopt;
    if (h.flags || h.reserved[0] || h.reserved[1]) return fail(e, "unknown header flags"), std::nullopt;
    if (h.chunks == 0 || h.chunks > limit::CHUNKS || h.lods == 0 || h.lods > limit::LODS) return fail(e, "implausible chunk or LOD count"), std::nullopt;
    if (h.groups != h.lods) return fail(e, "group count differs from LOD count"), std::nullopt;
    if (h.textures > SLOTS) return fail(e, "more texture slots than albedo, normal, ORM and detail"), std::nullopt;
    for (int k = 0; k < 3; ++k)
        if (!finite(h.bounds_min[k]) || !finite(h.bounds_max[k]) || h.bounds_min[k] > h.bounds_max[k] ||
            std::fabs(h.bounds_min[k]) > limit::EXTENT || std::fabs(h.bounds_max[k]) > limit::EXTENT)
            return fail(e, "bounds not finite, inverted or too large"), std::nullopt;
    if (!finite(h.radius) || h.radius < 0 || h.radius > 2 * limit::EXTENT) return fail(e, "bad radius"), std::nullopt;
    const uint64_t table = sizeof(Header) + uint64_t(h.chunks) * sizeof(Chunk);
    if (b.size() < table) return fail(e, "chunk table not loaded"), std::nullopt;
    a.chunks_.resize(h.chunks);
    std::memcpy(a.chunks_.data(), b.data() + sizeof(Header), h.chunks * sizeof(Chunk));

    // The table: in file order, aligned, apart, each group after the last, the later ones on 4 KiB.
    uint64_t end = table;
    uint32_t group = 0;
    std::vector<bool> lod_seen(h.lods, false), group_seen(h.groups, false);
    std::vector<int> lod_group(h.lods, -1);
    int metas = 0, colls = 0;
    for (size_t i = 0; i < a.chunks_.size(); ++i) {
        const Chunk& c = a.chunks_[i];
        if (c.reserved) return fail(e, "chunk reserved field set"), std::nullopt;
        if (c.offset % 16 || c.offset < end) return fail(e, "chunks misplaced or overlapping"), std::nullopt;
        if (c.offset > limit::FILE || c.size > limit::FILE - c.offset) return fail(e, "chunk past any plausible file size"), std::nullopt;
        if (c.group < group || c.group >= h.groups) return fail(e, "chunks out of streaming order"), std::nullopt;
        if (c.group != group && c.offset % 4096) return fail(e, "group does not start on a 4 KiB boundary"), std::nullopt;
        if (i == 0 && c.type != META) return fail(e, "metadata does not come first"), std::nullopt;
        group = c.group;
        group_seen[group] = true;
        end = c.offset + c.size;
        switch (c.type) {
        case META:
            if (++metas > 1 || c.index || c.level || c.group || c.size == 0) return fail(e, "metadata repeated or misplaced"), std::nullopt;
            break;
        case COLL:
            if (++colls > 1 || c.index || c.level || c.group) return fail(e, "collision repeated or misplaced"), std::nullopt;
            break;
        case MESH:
            if (c.index >= h.lods || c.level) return fail(e, "mesh LOD out of range"), std::nullopt;
            if (lod_seen[c.index]) return fail(e, "mesh LOD repeated"), std::nullopt;
            lod_seen[c.index] = true, lod_group[c.index] = c.group;
            break;
        case TEXM:
            if (c.index >= h.textures) return fail(e, "texture slot out of range"), std::nullopt;
            break;
        default: return fail(e, "unknown chunk type"), std::nullopt;
        }
    }
    if (metas != 1) return fail(e, "no metadata"), std::nullopt;
    for (uint32_t g = 0; g < h.groups; ++g)
        if (!group_seen[g]) return fail(e, "empty streaming group"), std::nullopt;
    for (uint32_t l = 0; l < h.lods; ++l)
        if (!lod_seen[l]) return fail(e, "a LOD has no mesh"), std::nullopt;
    // Coarse to fine: the coarsest mesh comes with group 0, and a finer one never earlier than a coarser.
    if (lod_group[h.lods - 1] != 0) return fail(e, "group 0 lacks the coarsest LOD"), std::nullopt;
    for (uint32_t l = 0; l + 1 < h.lods; ++l)
        if (lod_group[l] < lod_group[l + 1]) return fail(e, "a finer LOD streams before a coarser one"), std::nullopt;
    // Textures: each slot a full ladder of levels 0..n-1, halving, square, one format, its smallest level in group 0.
    for (uint32_t s = 0; s < h.textures; ++s) {
        std::vector<const Chunk*> lv;
        for (const Chunk& c : a.chunks_)
            if (c.type == TEXM && c.index == s) {
                if (c.level >= 16) return fail(e, "texture level out of range"), std::nullopt;
                if (lv.size() <= c.level) lv.resize(c.level + 1, nullptr);
                if (lv[c.level]) return fail(e, "texture level repeated"), std::nullopt;
                lv[c.level] = &c;
            }
        if (lv.empty()) return fail(e, "texture slot without levels"), std::nullopt;
        for (const Chunk* c : lv)
            if (!c) return fail(e, "texture level missing"), std::nullopt;
        const uint32_t top = lv[0] ? lv[0]->p1 : 0;
        if (top == 0 || top > limit::TEXTURE || (top & (top - 1))) return fail(e, "texture width not a power of two"), std::nullopt;
        for (size_t l = 0; l < lv.size(); ++l) {
            const Chunk* c = lv[l];
            if (c->p0 != SLOT_FORMAT[s]) return fail(e, "texture format wrong for its slot"), std::nullopt;
            if (c->p1 != std::max(top >> l, 1u) || c->size != texture_bytes(c->p1)) return fail(e, "texture level size wrong"), std::nullopt;
            if (l + 1 < lv.size() && c->group < lv[l + 1]->group) return fail(e, "a finer texture level streams before a coarser one"), std::nullopt;
        }
        if (lv.back()->group != 0) return fail(e, "group 0 lacks a texture's smallest level"), std::nullopt;
    }
    a.bytes_ = b;
    a.checked_.assign(a.chunks_.size(), 0);
    if (!a.loaded(a.chunks_[0])) return fail(e, "metadata not loaded"), std::nullopt;
    const std::string_view m = a.meta();
    if (m.front() != '{' || m.back() != '}' || m.find('\0') != std::string_view::npos) return fail(e, "metadata is not a JSON object"), std::nullopt;
    a.materials_ = count_materials(m);
    if (a.materials_ > limit::MATERIALS) return fail(e, "too many materials"), std::nullopt;
    return a;
}

bool Asset::extend(std::span<const uint8_t> b) {
    if (b.size() < bytes_.size() || !aligned(b.data(), 4)) return false;
    bytes_ = b;
    return true;
}

bool Asset::sound(size_t i, std::string* e) const {
    const Chunk& c = chunks_[i];
    if (!loaded(c)) return fail(e, "not loaded");
    if (checked_[i]) return checked_[i] > 0 || fail(e, "damaged payload");
    bool ok = true;
    if (c.type == MESH) ok = bool(read_mesh(payload(c), c, materials_, header_, e));
    else if (c.type == TEXM) ok = bool(read_texture(payload(c), c, e));
    else if (c.type == COLL) {
        const auto s = read_collision(payload(c), e);
        ok = s && s->size() == c.p0;
        if (s && !ok && e) *e = "collision: shape count disagrees with the chunk table";
    }
    checked_[i] = ok ? 1 : -1;
    return ok;
}

bool Asset::verify(std::string* e) const {
    for (size_t i = 0; i < chunks_.size(); ++i)
        if (loaded(chunks_[i]) && !sound(i, e)) return false;
    return true;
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
    if (!c || !sound(size_t(c - chunks_.data()))) return std::nullopt;
    return parse_mesh(payload(*c), *c, nullptr);
}

std::optional<TextureView> Asset::texture(uint32_t slot, uint32_t level) const {
    const Chunk* c = find(TEXM, slot, level);
    if (!c || !sound(size_t(c - chunks_.data()))) return std::nullopt;
    return TextureView{slot, level, c->p0, c->p1, payload(*c)};
}

int Asset::finest_mip(uint32_t slot) const {
    int best = -1;
    for (size_t i = 0; i < chunks_.size(); ++i) {
        const Chunk& c = chunks_[i];
        if (c.type == TEXM && c.index == slot && (best < 0 || c.level < best) && sound(i)) best = c.level;
    }
    return best;
}

int Asset::mips(uint32_t slot) const {
    int n = 0;
    for (const Chunk& c : chunks_)
        if (c.type == TEXM && c.index == slot) ++n;
    return n;
}

int Asset::finest_lod() const {
    for (uint32_t l = 0; l < header_.lods; ++l)
        if (const Chunk* c = find(MESH, l, 0); c && sound(size_t(c - chunks_.data()))) return int(l);
    return -1;
}

std::string_view Asset::meta() const {
    const Chunk& c = chunks_[0];   // open() put it first
    if (!loaded(c)) return {};
    return {reinterpret_cast<const char*>(bytes_.data() + c.offset), c.size};
}

std::span<const uint8_t> Asset::collision() const {
    const Chunk* c = find(COLL, 0, 0);
    if (!c || !sound(size_t(c - chunks_.data()))) return {};
    return payload(*c);
}

std::optional<std::vector<Shape>> Asset::shapes() const {
    const Chunk* c = find(COLL, 0, 0);
    if (!c) return std::vector<Shape>{};
    if (!sound(size_t(c - chunks_.data()))) return std::nullopt;
    return read_collision(payload(*c));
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
