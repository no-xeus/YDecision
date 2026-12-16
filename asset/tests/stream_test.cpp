// Checks of the streaming helpers (asset/runtime/yda_stream.h) alone: metadata, distance rules, reads, arena, budget.
#include "yda_stream.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <random>

static int failed = 0;
static void check(bool ok, const char* what, double value = 0) {
    printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    failed += !ok;
}

int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: stream_test FILE.yda\n"); return 2; }
    const std::string path = argv[1];
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
    auto a = yda::Asset::open(bytes);
    check(bool(a), "fixture opens");
    if (!a) return 1;

    // Metadata without a JSON library, also where it is odd.
    const std::string j = R"({"id":"x","lods":[{"error_m":0.0,"f":[1,{"a":"}"}]},{"error_m":2.5e-3}],"texture":{"density_stats":{"density":9},"density":512,"mode":"trim"},"n":-3})";
    check(yda::meta_string(j, "", "id") == "x" && yda::meta_string(j, "texture", "mode") == "trim", "strings found");
    check(yda::meta_number(j, "texture", "density").value_or(0) == 512, "a key is found at its own depth only");
    check(yda::meta_number(j, "", "n").value_or(0) == -3 && !yda::meta_number(j, "", "missing"), "numbers, and none where there is none");
    const auto e = yda::meta_numbers(j, "lods", "error_m");
    check(e.size() == 2 && e[1] == 2.5e-3, "a field of each object of an array", double(e.size()));
    check(!yda::meta_number("{\"a\":", "", "a") && yda::meta_numbers("[[[[", "lods", "x").empty() && yda::meta_string("{\"id\":\"x", "", "id").empty(), "broken JSON gives nothing");
    std::string deep(100000, '[');
    check(yda::meta_numbers("{\"lods\":" + deep, "lods", "e").empty(), "deep nesting does not overflow the stack");

    const yda::Facts f = yda::facts(*a);
    check(f.id == "test_fixture" && f.lods == 4 && f.groups == 4, "facts: id, LODs, groups");
    check(f.error_m.size() == 4 && f.error_m[0] == 0 && f.error_m[3] > f.error_m[1], "facts: LOD errors from the metadata, growing", f.error_m.back());
    uint64_t payload = 0;
    for (const auto& c : a->chunks())
        if (c.type == yda::MESH || c.type == yda::TEXM) payload += c.size;
    uint64_t sum = 0;
    for (uint64_t g : f.group_bytes) sum += g;
    check(sum == payload && f.group_bytes[0] > 0, "facts: group costs add up to the payloads", double(sum));
    check(f.density > 0 && f.mips[0] > 2, "facts: texel density and mip ladder", f.density);

    // Nearer never needs less; very near needs everything, far needs group 0 only.
    const double fov = 60 * M_PI / 180;
    uint32_t prev = 99;
    bool mono = true;
    for (double d = 0.05; d < 5000; d *= 1.2) {
        const uint32_t g = yda::groups_needed(f, d, fov, 1080);
        mono &= g <= prev && g >= 1 && g <= f.groups;
        prev = g;
    }
    check(mono && yda::groups_needed(f, 0.05, fov, 1080) == f.groups && prev == 1, "groups needed fall with distance", prev);
    check(yda::groups_needed(f, 2, fov, 2160) >= yda::groups_needed(f, 2, fov, 1080), "a taller screen needs as much or more");
    check(yda::lod_for(f, 0.1, fov, 1080, 2) == 2 && yda::lod_for(f, 1e4, fov, 1080, 0) == 3, "LOD choice keeps to what is resident");

    // Background reads: all come back, the same bytes, and a bad range says so.
    {
        yda::Reader r(3);
        const auto groups = a->groups();
        std::map<uint64_t, size_t> asked;
        for (int k = 0; k < 16; ++k)
            for (size_t g = 0; g < groups.size(); ++g) asked[r.read(path, groups[g].offset, groups[g].size, float(g))] = g;
        const uint64_t bad = r.read(path, bytes.size() - 4, 16);
        const uint64_t missing = r.read(path + ".none", 0, 16);
        std::vector<yda::Reader::Done> got;
        for (int spin = 0; spin < 2000 && got.size() < asked.size() + 2; ++spin) {
            auto d = r.take();
            for (auto& x : d) got.push_back(std::move(x));
            if (got.size() < asked.size() + 2) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        bool same = got.size() == asked.size() + 2, refused = false, absent = false;
        for (const auto& d : got) {
            if (d.ticket == bad) refused = !d.error.empty() && d.bytes.empty();
            else if (d.ticket == missing) absent = !d.error.empty();
            else {
                const auto& g = groups[asked[d.ticket]];
                same &= d.error.empty() && d.bytes.size() == g.size && memcmp(d.bytes.data(), bytes.data() + g.offset, g.size) == 0;
            }
        }
        check(same, "reads come back whole and unchanged", double(got.size()));
        check(refused && absent, "a range past the end or a missing file is an error, not a crash");
        check(r.waiting() == 0, "nothing left waiting");
    }

    // Arena: against a model of what is taken; aligned, never overlapping, back to one piece at the end.
    {
        yda::Arena ar(1 << 20);
        std::mt19937 rng(7);
        std::map<uint64_t, uint64_t> mine;
        bool apart = true, aligned = true;
        for (int i = 0; i < 20000; ++i) {
            if (mine.empty() || rng() % 3) {
                const uint64_t n = 1 + rng() % 9000, al = uint64_t(1) << (rng() % 9);
                if (auto o = ar.take(n, al)) {
                    aligned &= *o % al == 0 && *o + n <= ar.size();
                    auto next = mine.lower_bound(*o);
                    if (next != mine.end()) apart &= *o + n <= next->first;
                    if (next != mine.begin()) apart &= std::prev(next)->first + std::prev(next)->second <= *o;
                    mine[*o] = n;
                }
            } else {
                auto it = std::next(mine.begin(), long(rng() % mine.size()));
                ar.give(it->first, it->second);
                mine.erase(it);
            }
        }
        uint64_t total = 0;
        for (auto& [o, n] : mine) total += n;
        check(apart && aligned && ar.used() == total, "arena: aligned, apart, counted", double(ar.used()));
        auto first = *mine.begin();
        for (auto& [o, n] : mine) ar.give(o, n);
        ar.give(first.first, first.second);   // twice: ignored
        check(ar.used() == 0 && ar.pieces() == 1 && ar.largest_free() == ar.size(), "arena: whole again once all is given back", double(ar.pieces()));
        check(!ar.take(0) && !ar.take(16, 3) && !ar.take(ar.size() + 1), "arena: refuses nothing, odd alignment, too much");
    }

    // Budget: within it always; group 0 for all before any refinement; the bigger first; shrinking evicts.
    {
        const std::vector<uint64_t> cost{300, 1000, 4000, 16000};
        std::vector<yda::Want> w{{4, 10.f, cost}, {4, 1.f, cost}, {4, 5.f, cost}, {0, 99.f, cost}};
        auto k = yda::plan(w, 1u << 30);
        check(k[0] == 4 && k[1] == 4 && k[2] == 4 && k[3] == 0, "plenty: everything wanted, nothing unwanted");
        k = yda::plan(w, 900 + 1000);
        check(k[0] == 2 && k[1] == 1 && k[2] == 1, "tight: group 0 for all, then the most important refines", k[0]);
        k = yda::plan(w, 700);
        check(k[0] == 1 && k[2] == 1 && k[1] == 0, "too tight for all: the least important waits");
        std::mt19937 rng(3);
        bool within = true;
        for (int t = 0; t < 2000; ++t) {
            std::vector<std::vector<uint64_t>> costs(1 + rng() % 30);
            std::vector<yda::Want> ws;
            for (auto& c : costs) {
                c.resize(1 + rng() % 5);
                for (auto& x : c) x = 1 + rng() % 5000;
                ws.push_back({uint32_t(rng() % (c.size() + 1)), float(rng() % 100), c});
            }
            const uint64_t budget = rng() % 40000;
            const auto kept = yda::plan(ws, budget);
            uint64_t used = 0;
            for (size_t i = 0; i < ws.size(); ++i) {
                within &= kept[i] <= ws[i].want;
                for (uint32_t g = 0; g < kept[i]; ++g) used += ws[i].cost[g];
            }
            within &= used <= budget;
        }
        check(within, "random budgets: never over, never more than wanted");
    }
    printf("%s\n", failed ? "FAILED" : "all passed");
    return failed != 0;
}
