// Checks of the .yda reader against an asset the Python tools built (asset/tests/fixture.json).
#include "yda.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

static int failed = 0;
static void check(bool ok, const char* what, double value = 0) {
    printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    failed += !ok;
}

// Everything a reader can be asked, on whatever opened: under the sanitizers (asset_damage) this must never read astray.
static void exercise(const yda::Asset& a) {
    (void)a.verify();
    (void)a.groups();
    for (uint32_t l = 0; l < a.header().lods; ++l)
        if (auto m = a.mesh(l)) {
            uint64_t sum = 0;
            for (uint32_t i = 0; i < m->index_count; ++i) sum += m->vertices[m->index(i)].position[0] != 0;
            for (const yda::Range& r : m->ranges) sum += r.count;
            (void)sum;
        }
    for (uint32_t s = 0; s < 3; ++s)
        for (int l = 0; l < 16; ++l)
            if (auto t = a.texture(s, uint32_t(l))) (void)t->blocks.back();
    if (auto sh = a.shapes())
        for (const auto& x : *sh) {
            for (float f : x.points) (void)f;
            for (uint32_t t : x.triangles) (void)x.points[t * 3];
        }
    (void)a.meta();
    (void)a.select_lod(3, 1, 1080);
}

static void put32(std::vector<uint8_t>& b, size_t at, uint32_t v) { memcpy(b.data() + at, &v, 4); }
static void put16(std::vector<uint8_t>& b, size_t at, uint16_t v) { memcpy(b.data() + at, &v, 2); }
static void put64(std::vector<uint8_t>& b, size_t at, uint64_t v) { memcpy(b.data() + at, &v, 8); }
static void putf(std::vector<uint8_t>& b, size_t at, float v) { memcpy(b.data() + at, &v, 4); }
static size_t entry(size_t k) { return sizeof(yda::Header) + k * sizeof(yda::Chunk); }

// Malformed and truncated files: each is refused where it is wrong, and nothing reads past what is there.
static void damage(const std::vector<uint8_t>& good, const yda::Asset& a) {
    const auto& chunks = a.chunks();
    auto index_of = [&](uint32_t type, uint32_t idx, uint32_t lvl) { return size_t(a.find(type, idx, lvl) - chunks.data()); };
    const size_t meta = index_of(yda::META, 0, 0), coll = index_of(yda::COLL, 0, 0), coarse = index_of(yda::MESH, a.header().lods - 1, 0);
    const size_t fine = index_of(yda::MESH, 0, 0), tex = index_of(yda::TEXM, yda::NORMAL, 0);
    auto refused = [&](const char* what, auto&& edit) {
        auto b = good;
        edit(b);
        std::string e;
        auto x = yda::Asset::open(b, &e);
        check(!x, what);
        if (x) exercise(*x);
    };
    // Opens, but the damaged payload is never handed out.
    auto contained = [&](const char* what, auto&& edit, auto&& still_bad) {
        auto b = good;
        edit(b);
        auto x = yda::Asset::open(b);
        bool ok = x && !x->verify() && still_bad(*x);
        check(ok, what);
        if (x) exercise(*x);
    };

    // Header.
    refused("wrong magic", [](auto& b) { b[0] ^= 1; });
    refused("newer version", [](auto& b) { put32(b, 4, 2); });
    refused("no chunks", [](auto& b) { put32(b, 8, 0); });
    refused("chunk count past the table", [](auto& b) { put32(b, 8, 4096); });
    refused("chunk count absurd", [](auto& b) { put32(b, 8, 0xffffffffu); });
    refused("unknown header flags", [](auto& b) { put32(b, 12, 1); });
    refused("NaN bounds", [](auto& b) { putf(b, 16, NAN); });
    refused("inverted bounds", [](auto& b) { putf(b, 16, 1e3f); });
    refused("negative radius", [](auto& b) { putf(b, 40, -1); });
    refused("no LODs", [](auto& b) { put32(b, 44, 0); });
    refused("LOD count absurd", [](auto& b) { put32(b, 44, 99); });
    refused("five texture slots", [](auto& b) { put32(b, 48, 5); });
    refused("group count differs", [](auto& b) { put32(b, 52, 7); });
    refused("header reserved set", [](auto& b) { put32(b, 56, 1); });

    // Chunk table: bounds, overflow, overlap, order, duplicates, groups.
    refused("chunk misaligned", [&](auto& b) { put64(b, entry(coll) + 24, chunks[coll].offset + 4); });
    refused("chunks overlap", [&](auto& b) { put64(b, entry(coll) + 24, chunks[meta].offset); });
    refused("chunk inside the table", [&](auto& b) { put64(b, entry(meta) + 24, 64); });
    refused("offset wraps around", [&](auto& b) { put64(b, entry(fine) + 24, ~uint64_t(15)); });
    refused("size wraps around", [&](auto& b) { put32(b, entry(fine) + 20, 0xfffffff0u); put64(b, entry(fine) + 24, ~uint64_t(0) - 0xfff); });
    refused("chunk past any file", [&](auto& b) { put64(b, entry(fine) + 24, uint64_t(1) << 40); });
    refused("unknown chunk type", [&](auto& b) { put32(b, entry(coll), yda::fourcc("JUNK")); });
    refused("chunk reserved set", [&](auto& b) { put16(b, entry(coll) + 10, 1); });
    refused("group out of order", [&](auto& b) { put16(b, entry(fine) + 4, 0); });
    refused("group past the count", [&](auto& b) { put16(b, entry(fine) + 4, 9); });
    refused("metadata not first", [&](auto& b) { std::swap_ranges(b.begin() + entry(0), b.begin() + entry(1), b.begin() + entry(1)); });
    refused("duplicate metadata", [&](auto& b) { put32(b, entry(coll), yda::META); });
    refused("duplicate collision", [&](auto& b) { put32(b, entry(coarse), yda::COLL); put16(b, entry(coarse) + 6, 0); });
    refused("duplicate LOD", [&](auto& b) { put16(b, entry(fine) + 6, uint16_t(a.header().lods - 1)); });
    refused("LOD past the count", [&](auto& b) { put16(b, entry(fine) + 6, 40); });
    refused("mesh with a level", [&](auto& b) { put16(b, entry(fine) + 8, 1); });
    refused("duplicate texture level", [&](auto& b) { put16(b, entry(tex) + 8, 1); });
    refused("texture slot past the count", [&](auto& b) { put16(b, entry(tex) + 6, 3); });
    refused("texture in the wrong format", [&](auto& b) { put32(b, entry(tex) + 12, 146); });
    refused("texture width wrong", [&](auto& b) { put32(b, entry(tex) + 16, chunks[tex].p1 * 2); });
    refused("texture payload size wrong", [&](auto& b) { put32(b, entry(tex) + 20, chunks[tex].size - 16); });
    refused("coarsest LOD not in group 0", [&](auto& b) { put16(b, entry(coarse) + 6, 0); put16(b, entry(fine) + 6, uint16_t(a.header().lods - 1)); });

    // Payloads: mesh indices, ranges, vertices; collision. The file opens; the damaged part is refused when read.
    const yda::Chunk& m = chunks[coarse];
    const auto mv = a.mesh(a.header().lods - 1);
    const size_t verts = m.offset + 32 + (mv->ranges.size() * 12 + 15) / 16 * 16, idx = verts + size_t(mv->vertex_count) * 32;
    const uint32_t last = a.header().lods - 1;
    auto no_coarse = [&](const yda::Asset& x) { return !x.mesh(last) && x.finest_lod() == 0; };
    contained("index past the vertices", [&](auto& b) { mv->index16 ? put16(b, idx, 0xffff) : put32(b, idx, 0xffffffffu); }, no_coarse);
    contained("material past the list", [&](auto& b) { put32(b, m.offset + 32, 2); }, no_coarse);
    contained("material ranges leave a gap", [&](auto& b) { put32(b, m.offset + 32 + 12 + 4, mv->ranges[1].first + 3); }, no_coarse);
    contained("material range count wrong", [&](auto& b) { put32(b, m.offset + 8, 5); }, no_coarse);
    contained("mesh counts disagree with the table", [&](auto& b) { put32(b, m.offset, mv->vertex_count - 1); }, no_coarse);
    contained("mesh flags unknown", [&](auto& b) { put32(b, m.offset + 12, 3); }, no_coarse);
    contained("vertex NaN", [&](auto& b) { putf(b, verts, NAN); }, no_coarse);
    contained("vertex far outside the bounds", [&](auto& b) { putf(b, verts + 4, 150); }, no_coarse);
    contained("UV infinite", [&](auto& b) { put16(b, verts + 20, 0x7c00); }, no_coarse);
    contained("LOD error negative", [&](auto& b) { putf(b, m.offset + 16, -1); }, no_coarse);
    auto no_shapes = [&](const yda::Asset& x) { return !x.shapes() && x.collision().empty(); };
    const yda::Chunk& c = chunks[coll];
    contained("collision count disagrees", [&](auto& b) { put32(b, c.offset, c.p0 + 1); }, no_shapes);
    contained("collision type unknown", [&](auto& b) { put32(b, c.offset + 16, 7); }, no_shapes);
    contained("collision box negative", [&](auto& b) { putf(b, c.offset + 32 + 12, -0.1f); }, no_shapes);
    contained("collision rotation not unit", [&](auto& b) { putf(b, c.offset + 32 + 24, 3); }, no_shapes);
    contained("collision table count disagrees", [&](auto& b) { put32(b, entry(coll) + 12, c.p0 + 1); }, no_shapes);

    // Hulls and meshes, made here because the fixture only has boxes.
    auto coll_payload = [](uint32_t type, std::vector<float> P, std::vector<uint32_t> T, size_t trim = 0) {
        std::vector<uint8_t> b(16 + 16 + P.size() * 4 + T.size() * 4);
        put32(b, 0, 1);
        put32(b, 16, type), put32(b, 20, uint32_t(P.size() / 3)), put32(b, 24, uint32_t(T.size() / 3));
        memcpy(b.data() + 32, P.data(), P.size() * 4);
        memcpy(b.data() + 32 + P.size() * 4, T.data(), T.size() * 4);
        b.resize(b.size() - trim);
        return b;
    };
    const std::vector<float> tet{0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1};
    const std::vector<uint32_t> faces{0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3};
    auto hull = coll_payload(1, tet, faces);
    auto parsed = yda::read_collision(hull);
    check(parsed && parsed->size() == 1 && (*parsed)[0].type == yda::Shape::Hull && (*parsed)[0].triangles.size() == 12, "hull parses");
    check(!yda::read_collision(coll_payload(1, tet, {0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 9})), "hull index past its points refused");
    check(!yda::read_collision(coll_payload(1, tet, {0, 0, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3})), "degenerate hull triangle refused");
    check(!yda::read_collision(coll_payload(1, {0, 0, 0, 1, 0, 0, 0, 1, 0}, {0, 1, 2, 0, 2, 1, 1, 2, 0, 2, 0, 1})), "hull of three points refused");
    check(!yda::read_collision(coll_payload(2, tet, faces, 4)), "truncated mesh refused");
    check(!yda::read_collision(coll_payload(2, {0, 0, 0, 1, 0, 0, 0, 1e30f, 0}, {0, 1, 2})), "collision point too far refused");
    auto longer = hull;
    longer.resize(longer.size() + 16);
    check(!yda::read_collision(longer), "collision with trailing bytes refused");
    {
        std::vector<uint8_t> many(16);
        put32(many, 0, 0x7fffffff);
        check(!yda::read_collision(many), "absurd shape count refused without allocating");
    }
    check(yda::count_materials(R"({"materials":[{"name":"a"},{"name":"}"}],"x":1})") == 2, "material count ignores braces in strings");
    check(yda::count_materials(R"({"materials":[{"name":"a"})") == 0, "material count of an unclosed list is unknown");

    // Every prefix of group 0 and beyond, and a few thousand random flips: open refuses or works, never reads astray.
    const size_t g0 = size_t(a.bytes_for(0));
    int opened = 0;
    for (size_t n = 0; n <= std::min(good.size(), g0 + 8192); n += n < 4096 ? 1 : 61) {
        std::vector<uint8_t> b(good.begin(), good.begin() + long(n));
        if (auto x = yda::Asset::open(b)) {
            ++opened;
            exercise(*x);
        }
    }
    check(opened > 0, "prefixes past the metadata open", opened);
    {
        auto x = yda::Asset::open(std::vector<uint8_t>(good.begin(), good.begin() + long(chunks[meta].offset + chunks[meta].size - 1)));
        check(!x, "metadata cut short refused");
    }
    uint64_t seed = 0x9e3779b97f4a7c15ull;
    auto rnd = [&] { seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17; return seed; };
    int survived = 0;
    for (int t = 0; t < 3000; ++t) {
        auto b = good;
        b.resize(g0);
        const int flips = 1 + int(rnd() % 4);
        for (int f = 0; f < flips; ++f) {
            // Mostly the header and table, where one bad number would send a reader furthest.
            const size_t at = rnd() % 3 ? size_t(rnd() % entry(chunks.size())) : size_t(rnd() % b.size());
            b[at] ^= uint8_t(1u << (rnd() % 8));
        }
        if (auto x = yda::Asset::open(b)) {
            ++survived;
            exercise(*x);
        }
    }
    check(true, "random damage read without fault", survived);
}

int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: asset_test FILE.yda\n"); return 2; }
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    check(!bytes.empty(), "fixture read", double(bytes.size()));
    std::string err;
    auto a = yda::Asset::open(bytes, &err);
    check(bool(a), err.empty() ? "opens" : err.c_str());
    if (!a) return 1;
    const yda::Header& h = a->header();
    check(h.lods == 4, "four LODs", h.lods);
    check(h.textures == 4, "four texture slots: the fixture has a detail map", h.textures);
    check(a->finest_lod() == 0, "whole file: LOD 0 available", a->finest_lod());
    check(a->meta().find("\"id\":\"test_fixture\"") != std::string_view::npos, "metadata names the asset");
    check(!a->collision().empty(), "collision present", double(a->collision().size()));

    auto groups = a->groups();
    check(groups.size() == h.groups && groups[0].offset == 0, "group 0 starts the file", double(groups.size()));
    bool aligned = true;
    for (size_t g = 1; g < groups.size(); ++g) aligned &= groups[g].offset % 4096 == 0 && groups[g].offset >= groups[g - 1].offset + groups[g - 1].size;
    check(aligned, "later groups 4 KiB aligned and in order");

    // Geometry: indices in range, unit normals, tangents across them, finite UVs, LODs coarser each step.
    uint32_t prev = UINT32_MAX;
    for (uint32_t l = 0; l < h.lods; ++l) {
        auto m = a->mesh(l);
        if (!m) { check(false, "mesh LOD present", l); continue; }
        uint32_t worst = 0;
        double nerr = 0, dot = 0;
        for (uint32_t i = 0; i < m->index_count; ++i) worst = std::max(worst, m->index(i));
        for (uint32_t i = 0; i < m->vertex_count; ++i) {
            float n[3], t[4];
            yda::unpack_normal(m->vertices[i].normal, n);
            yda::unpack_tangent(m->vertices[i].tangent, t);
            nerr = std::max(nerr, std::fabs(std::sqrt(double(n[0] * n[0] + n[1] * n[1] + n[2] * n[2])) - 1));
            dot = std::max(dot, std::fabs(double(n[0] * t[0] + n[1] * t[1] + n[2] * t[2])));
            for (float u : {yda::half_to_float(m->vertices[i].uv0[0]), yda::half_to_float(m->vertices[i].uv0[1])})
                if (!std::isfinite(u)) nerr = 1;
        }
        check(worst < m->vertex_count && m->index_count % 3 == 0, "indices in range", worst);
        check(nerr < 1e-3 && dot < 0.1, "normals unit, tangents across", dot);
        check(m->index_count / 3 < prev, "fewer triangles than the finer LOD", m->index_count / 3);
        uint32_t covered = 0;
        for (const yda::Range& r : m->ranges) covered += r.count;
        check(covered == m->index_count, "material ranges cover every index", covered);
        prev = m->index_count / 3;
    }
    auto top = a->texture(yda::ALBEDO, 0);
    check(top && top->format == 146 && top->blocks.size() == size_t(top->width) * top->width, "albedo BC7 sRGB, 1 byte per texel", top ? top->width : 0);

    // LOD choice: finer up close, coarser far away, never finer further out.
    const double fov = 60 * M_PI / 180;
    uint32_t last = 0;
    bool mono = true;
    for (double d = 0.5; d < 500; d *= 1.3) {
        uint32_t l = a->select_lod(d, fov, 1080);
        mono &= l >= last;
        last = l;
    }
    check(a->select_lod(0.5, fov, 1080) == 0 && last == h.lods - 1 && mono, "LOD selection follows distance", last);

    // Streaming: group 0 alone gives the coarsest LOD and small mips of every texture; then the rest arrives.
    std::span<const uint8_t> part(bytes.data(), a->bytes_for(0));
    auto s = yda::Asset::open(part, &err);
    check(bool(s) && s->finest_lod() == int(h.lods) - 1, "group 0: coarsest LOD drawable", s ? s->finest_lod() : -9);
    bool mips = s && s->finest_mip(yda::ALBEDO) > 0 && s->finest_mip(yda::NORMAL) > 0 && s->finest_mip(yda::ORM) > 0 && s->finest_mip(yda::DETAIL) > 0;
    check(mips && !s->texture(yda::ALBEDO, 0), "group 0: small mips only", s ? s->finest_mip(yda::ALBEDO) : -1);
    check(s && s->select_lod(0.5, fov, 1080) == h.lods - 1, "close up, only what is loaded is chosen");
    s->extend(std::span<const uint8_t>(bytes.data(), a->bytes_for(1)));
    check(s->finest_lod() == int(h.lods) - 2, "group 1 adds the next LOD", s->finest_lod());
    s->extend(bytes);
    check(s->finest_lod() == 0 && s->finest_mip(yda::ALBEDO) == 0, "all groups: everything");

    std::string why;
    check(a->verify(&why), why.empty() ? "whole file verifies" : why.c_str());
    check(a->materials() == 2, "metadata lists two materials", a->materials());
    auto shapes = a->shapes();
    check(shapes && shapes->size() == a->find(yda::COLL, 0, 0)->p0, "collision shapes parse", shapes ? double(shapes->size()) : -1);

    damage(bytes, *a);
    printf("%s\n", failed ? "FAILED" : "all passed");
    return failed != 0;
}
