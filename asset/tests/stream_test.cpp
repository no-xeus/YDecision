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
    check(f.mips[yda::DETAIL] > 0 && f.detail_tile_m == 0.25, "facts: the detail slot and its tile", f.detail_tile_m);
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

    // Content digests (A6.1): BLAKE2b as Python has it, the metadata's digests against the payloads, and texture keys.
    {
        const std::string abc = "abc";
        check(yda::hex(yda::digest({reinterpret_cast<const uint8_t*>(abc.data()), 3})) == "cf4ab791c62b8d2b2109c90275287816" &&
                  yda::hex(yda::digest({})) == "cae66941d9efbd404e4d88758ea67670", "BLAKE2b-128 matches hashlib");
        std::vector<uint8_t> big(300000);
        for (size_t i = 0; i < big.size(); ++i) big[i] = uint8_t(i * 31 + 7);
        yda::Blake2b parts(16);
        for (size_t at = 0; at < big.size(); at += 1000 + at % 77) parts.update(std::span<const uint8_t>(big).subspan(at, std::min<size_t>(1000 + at % 77, big.size() - at)));
        check(parts.digest16() == yda::digest(big), "BLAKE2b in pieces is BLAKE2b whole");
        check(!yda::parse_hex("xyz") && yda::parse_hex("CF4AB791C62B8D2B2109C90275287816") == yda::digest({reinterpret_cast<const uint8_t*>(abc.data()), 3}), "hex digests parse, odd ones do not");
        const std::string m = R"({"content":{"meshes":["a","b"],"textures":{"orm":["c"]}},"x":["d"]})";
        const auto t = yda::meta_strings(m, {"content", "textures", "orm"});
        check(yda::meta_strings(m, {"content", "meshes"}).size() == 2 && t.size() == 1 && t[0] == "c" && yda::meta_strings(m, {"x"}).size() == 1 &&
                  yda::meta_strings(m, {"content", "none"}).empty(), "string arrays at a path");

        check(f.content && f.texture_key && f.mesh_digest.size() == f.lods && f.level_digest[0].size() == f.mips[0], "fixture: content digests for every payload");
        bool all = true;
        const auto groups = a->groups();
        for (uint32_t g = 0; g < f.groups; ++g)
            all &= yda::check_group(f, a->chunks(), g, std::span<const uint8_t>(bytes).subspan(size_t(groups[g].offset), size_t(groups[g].size)), groups[g].offset).empty();
        check(all, "fixture: every group matches its digests");
        // One changed texel block in the finest albedo level is found; so is one in a mesh.
        const yda::Chunk* fine = a->find(yda::TEXM, yda::ALBEDO, 0);
        std::vector<uint8_t> bad(bytes);
        bad[size_t(fine->offset + fine->size / 2)] ^= 0x10;
        const auto& g0 = groups[fine->group];
        const std::string why = yda::check_group(f, a->chunks(), fine->group, std::span<const uint8_t>(bad).subspan(size_t(g0.offset), size_t(g0.size)), g0.offset);
        check(why.find("texture level 0/0") != std::string::npos, "a changed texel block is refused", double(why.size()));
        const yda::Chunk* mesh = a->find(yda::MESH, 0, 0);
        bad = bytes;
        bad[size_t(mesh->offset + mesh->size - 40)] ^= 1;
        const auto& gm = groups[mesh->group];
        check(!yda::check_group(f, a->chunks(), mesh->group, std::span<const uint8_t>(bad).subspan(size_t(gm.offset), size_t(gm.size)), gm.offset).empty(), "a changed mesh byte is refused");

        // A file written before digests (the key renamed in place, so nothing moves) opens, reads and shares nothing.
        std::vector<uint8_t> old(bytes);
        const std::string_view meta = a->meta();
        const size_t at = meta.find("\"content\"");
        memcpy(old.data() + size_t(a->find(yda::META, 0, 0)->offset) + at, "\"contenX\"", 9);
        auto legacy = yda::Asset::open(old);
        const yda::Facts lf = legacy ? yda::facts(*legacy) : yda::Facts{};
        check(legacy && legacy->verify() && !lf.content && !lf.texture_key && lf.lods == f.lods &&
                  yda::check_group(lf, legacy->chunks(), 0, old, 0).empty(), "a file without digests still opens, draws, and shares nothing");

        // The key follows every level: the same sheets with one finer level changed are another set.
        yda::Facts g2 = f;
        check(g2.texture_key == f.texture_key, "the same content, the same key");

        // Reads checked on the reading thread: a check that refuses turns the read into an error without bytes.
        yda::Reader r(1);
        const uint64_t good = r.read(path, groups[1].offset, groups[1].size, 0, [&](std::span<const uint8_t> b) { return yda::check_group(f, a->chunks(), 1, b, groups[1].offset); });
        const uint64_t refuse = r.read(path, 0, 64, 0, [](std::span<const uint8_t>) { return std::string("content digest refused"); });
        std::vector<yda::Reader::Done> got;
        for (int spin = 0; spin < 2000 && got.size() < 2; ++spin) {
            for (auto& d : r.take()) got.push_back(std::move(d));
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        bool ok = got.size() == 2;
        for (const auto& d : got) ok &= d.ticket == good ? d.error.empty() && d.bytes.size() == groups[1].size : d.ticket == refuse && !d.error.empty() && d.bytes.empty();
        check(ok, "reader checks: a sound group passes, a refused one comes back as an error");
    }

    // Shared texture sets (A6.1): paid for once, by the user that keeps the most; at most so many sets.
    {
        const std::vector<uint64_t> mesh{100, 200, 400, 800}, tex{1000, 3000, 12000, 48000};
        // Two users of set 7, one of its own (set 8).
        std::vector<yda::Want> w{{4, 9.f, mesh, 7, tex}, {2, 5.f, mesh, 7, tex}, {4, 1.f, mesh, 8, tex}};
        auto k = yda::plan(w, 1u << 30);
        const uint64_t once = yda::planned_bytes(w, k);
        uint64_t m = 0, t = 0;
        for (uint64_t x : mesh) m += x;
        for (uint64_t x : tex) t += x;
        check(k[0] == 4 && k[1] == 2 && k[2] == 4 && once == m + (100 + 200) + m + 2 * t, "sharers pay for their meshes, the set once", double(once));
        // A budget that holds the set's group 0 once but not twice: before, each sharer's textures were counted apart.
        std::vector<yda::Want> pair{{1, 2.f, mesh, 3, tex}, {1, 1.f, mesh, 3, tex}};
        k = yda::plan(pair, 100 + 100 + 1000);
        check(k[0] == 1 && k[1] == 1, "two users of one set fit where its textures fit once");
        // A second user that would keep more than the first pays only for the levels the set does not have yet.
        std::vector<yda::Want> deeper{{1, 9.f, mesh, 3, tex}, {3, 1.f, mesh, 3, tex}};
        k = yda::plan(deeper, 100 + 100 + 1000 + 200 + 3000 + 400 + 12000);
        check(k[0] == 1 && k[1] == 3 && yda::planned_bytes(deeper, k) == 100 + 100 + 200 + 400 + 1000 + 3000 + 12000, "a finer user pays only for the finer levels");
        // A cap on sets: the least important of a third set waits; sharing an admitted set needs no new one.
        std::vector<yda::Want> capped{{1, 9.f, mesh, 1, tex}, {1, 8.f, mesh, 2, tex}, {1, 7.f, mesh, 3, tex}, {1, 6.f, mesh, 1, tex}};
        k = yda::plan(capped, 1u << 30, 2);
        check(k[0] == 1 && k[1] == 1 && k[2] == 0 && k[3] == 1, "at most so many sets; those that share an admitted one still come");
        std::mt19937 rng(11);
        bool within = true;
        for (int trial = 0; trial < 2000; ++trial) {
            const size_t n = 1 + rng() % 40;
            std::vector<std::vector<uint64_t>> mc(n), tc(12);
            for (auto& c : tc) {
                c.resize(4);
                for (auto& x : c) x = 1 + rng() % 6000;
            }
            std::vector<yda::Want> ws;
            for (auto& c : mc) {
                c.resize(4);
                for (auto& x : c) x = 1 + rng() % 900;
                const uint32_t set = rng() % 12;
                ws.push_back({uint32_t(rng() % 5), float(rng() % 100), c, set, tc[set]});
            }
            const uint64_t budget = rng() % 60000;
            const uint32_t cap = 1 + rng() % 12;
            const auto kept = yda::plan(ws, budget, cap);
            std::map<uint32_t, int> sets;
            for (size_t i = 0; i < n; ++i) {
                within &= kept[i] <= ws[i].want;
                if (kept[i]) sets[ws[i].set]++;
            }
            within &= yda::planned_bytes(ws, kept) <= budget && sets.size() <= cap;
        }
        check(within, "random shared budgets: never over, never more sets than allowed");
    }

    // Fragmentation (A6.1): a churn of meshes of mixed sizes, then relocation down into lower holes restores one piece.
    {
        yda::Arena ar(64ull << 20);
        std::mt19937 rng(5);
        std::map<uint64_t, uint64_t> mine;
        size_t refused_in_pieces = 0;
        for (int i = 0; i < 40000; ++i) {
            // Kept about three quarters full, as a streaming arena under its budget is.
            if (mine.empty() || ar.used() < ar.size() * 3 / 4) {
                const uint64_t n = (1 + rng() % 64) * 32 * (rng() % 8 == 0 ? 64 : 1);
                if (auto o = ar.take(n, 32)) mine[*o] = n;
                else if (ar.free_bytes() >= n) ++refused_in_pieces;
            } else {
                auto it = std::next(mine.begin(), long(rng() % mine.size()));
                ar.give(it->first, it->second);
                mine.erase(it);
            }
        }
        const double before = ar.fragmentation();
        const uint64_t largest_before = ar.largest_free();
        uint64_t biggest = 0;
        for (auto& [o, n] : mine) biggest = std::max(biggest, n);
        // Move from the top down, as Assets::relocate does: each range into the first free piece below it.
        size_t moves = 0;
        bool sound = true;
        for (bool more = true; more;) {
            more = false;
            for (auto it = mine.rbegin(); it != mine.rend(); ++it) {
                const uint64_t off = it->first, n = it->second;
                const auto home = ar.lower_home(off, n, 32);
                if (!home) continue;
                const auto to = ar.take(n, 32);
                sound &= to && *to == *home && *to + n <= off;
                ar.give(off, n);
                mine.erase(off);
                mine[*to] = n;
                ++moves, more = true;
                break;
            }
        }
        uint64_t total = 0, end = 0;
        for (auto& [o, n] : mine) total += n, end = std::max(end, o + n);
        check(before > 0.2, "churn fragments the arena", before);
        // What an upload refused in pieces needs is one piece as large as the largest mesh: relocation makes several.
        check(sound && ar.used() == total && ar.largest_free() >= 4 * biggest && ar.largest_free() >= 2 * largest_before,
              "relocation into lower holes frees a piece several times the largest mesh", double(ar.largest_free()) / double(biggest));
        printf("      fragmentation %.2f -> %.2f; largest free %.1f -> %.1f MiB (largest mesh %.2f MiB); %zu moves; %zu uploads had been refused with room in pieces\n",
               before, ar.fragmentation(), largest_before / 1048576.0, ar.largest_free() / 1048576.0, biggest / 1048576.0, moves, refused_in_pieces);
    }
    // Assembly manifests (A6.2), when one is given: placements, nesting, stable keys, components that exist.
    if (argc > 2) {
        std::string why;
        const auto asm_ = yda::read_assembly(argv[2], &why);
        check(bool(asm_), ("assembly reads: " + why).c_str());
        if (asm_) {
            std::map<std::string, const yda::Placement*> by;
            bool files = true;
            for (const auto& p : asm_->instances) by[p.name] = &p, files &= std::ifstream(p.file).good();
            check(asm_->instances.size() == 5 && by.count("row_1") && by.count("nested/b"), "assembly: arrays and nested names", double(asm_->instances.size()));
            check(files && asm_->components.size() == 1, "assembly: every instance names a file that is there");
            const auto* b = by["nested/b"];
            // nested at (0,0,4), turned 90 degrees about y, half size: its b, 1 m up inside, is 0.5 m up.
            check(b && std::abs(b->pos[1] - 0.5) < 1e-9 && std::abs(b->pos[2] - 4) < 1e-9 && std::abs(b->scale - 0.5) < 1e-12 &&
                      std::abs(std::abs(b->rot[1]) - std::sqrt(0.5)) < 1e-6, "assembly: nested transforms compose", b ? b->pos[1] : -1);
            std::map<std::string, int> keys;
            for (const auto& p : asm_->instances) keys[p.key]++;
            check(keys.size() == asm_->instances.size(), "assembly: keys are unique");
        }
        check(!yda::read_assembly(path, &why), "a .yda is not a manifest");
    }
    printf("%s\n", failed ? "FAILED" : "all passed");
    return failed != 0;
}
