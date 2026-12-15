// Checks of the .yda reader against an asset the Python tools built (asset/tests/fixture.json).
#include "yda.h"
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

static int failed = 0;
static void check(bool ok, const char* what, double value = 0) {
    printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    failed += !ok;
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
    check(h.textures == 3, "three texture slots", h.textures);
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
    bool mips = s && s->finest_mip(yda::ALBEDO) > 0 && s->finest_mip(yda::NORMAL) > 0 && s->finest_mip(yda::ORM) > 0;
    check(mips && !s->texture(yda::ALBEDO, 0), "group 0: small mips only", s ? s->finest_mip(yda::ALBEDO) : -1);
    check(s && s->select_lod(0.5, fov, 1080) == h.lods - 1, "close up, only what is loaded is chosen");
    s->extend(std::span<const uint8_t>(bytes.data(), a->bytes_for(1)));
    check(s->finest_lod() == int(h.lods) - 2, "group 1 adds the next LOD", s->finest_lod());
    s->extend(bytes);
    check(s->finest_lod() == 0 && s->finest_mip(yda::ALBEDO) == 0, "all groups: everything");

    // Damage is refused, not read.
    auto bad = bytes;
    bad[0] ^= 1;
    check(!yda::Asset::open(bad), "wrong magic refused");
    check(!yda::Asset::open(std::span<const uint8_t>(bytes.data(), 100)), "truncated table refused");
    printf("%s\n", failed ? "FAILED" : "all passed");
    return failed != 0;
}
