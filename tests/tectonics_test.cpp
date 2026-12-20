// G1 and G2 of Documentation/TerrainFormation.md: plates and rock, climate and erosion. CPU only, a few seconds.
#include "tectonics/output.h"
#include "tectonics/plates.h"
#include "tectonics/regional.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#define CHECK(x)                                                               \
  if (!(x))                                                                    \
  throw std::runtime_error(#x)
using namespace tectonics;

static void grid() {
    const Grid g(32);
    double total = 0, smallest = 1, largest = 0;
    for (size_t c = 0; c < g.size(); ++c) {
        total += g.area[c];
        smallest = std::min(smallest, g.area[c]), largest = std::max(largest, g.area[c]);
        CHECK(g.cell(g.dir[c]) == int(c));
        CHECK(std::abs(glm::length(g.dir[c]) - 1) < 1e-12);
        int valid = 0;
        for (int i = 0; i < 8; ++i) {
            const int m = g.neighbours(int(c))[i];
            if (m < 0) continue;
            ++valid;
            CHECK(angle(g.dir[c], g.dir[m]) < 2.2 * g.spacing);
        }
        CHECK(valid >= 6);   // near the corners of the cube, six or seven
    }
    CHECK(std::abs(total - 1) < 1e-9);
    CHECK(largest / smallest < 1.5);   // the tan warp keeps cells nearly equal
}

static void plates() {
    for (uint64_t seed : {1, 2, 3}) {
        Params p;
        p.seed = seed;
        p.n = 64;
        const Tectonics t = simulate(p);
        const auto failures = check(t);
        for (auto& f : failures) std::cerr << "seed " << seed << ": " << f << "\n";
        CHECK(failures.empty());
        // Every land cell has a rock with sensible properties.
        for (size_t c = 0; c < t.grid.size(); ++c) {
            CHECK(t.rock_top[c] < uint8_t(Rock::Count) && t.rock_base[c] < uint8_t(Rock::Count));
            CHECK(std::isfinite(t.elevation[c]) && std::isfinite(t.uplift[c]) && t.uplift[c] >= 0);
        }
    }
}

static void shaping() {
    for (uint64_t seed : {1, 2}) {
        Params p;
        p.seed = seed;
        p.n = 64;
        Tectonics t = simulate(p);
        climate(t);
        erode(t);
        auto failures = check_shaping(t);
        water(t);
        for (auto& f : check_water(t)) failures.push_back(f);
        for (auto& f : failures) std::cerr << "seed " << seed << ": " << f << "\n";
        CHECK(failures.empty());
        // Closed lakes keep no outlet, and their water never reaches the river below.
        for (const Lake& lk : t.lakes) CHECK(lk.closed == (lk.outlet < 0) && (lk.closed ? lk.outflow == 0 : lk.outflow > 0));
        for (const River& rv : t.rivers) CHECK(rv.cells.size() == rv.discharge.size() && rv.cells.size() >= 2);
        double rain = 0;
        for (size_t c = 0; c < t.grid.size(); ++c) {
            CHECK(std::isfinite(t.elevation[c]) && std::isfinite(t.precipitation[c]) && t.precipitation[c] >= 0);
            CHECK(t.eroded[c] >= 0 && t.sediment[c] >= 0 && t.lake[c] >= 0);
            rain += t.precipitation[c] * t.grid.area[c];
        }
        CHECK(std::abs(rain - 1100) < 1);   // scaled to the planet's mean
    }
    Params p;
    p.n = 32;
    Tectonics a = simulate(p), b = simulate(p);
    erode(a);
    erode(b);
    CHECK(a.digest() == b.digest());
    CHECK(a.elevation != a.elevation_tectonic);
}

static void region() {
    // A coarse capital tile: it must drain, balance its sediment and stay close to the planet's ground.
    Params p;
    p.seed = 2;
    p.n = 64;
    Tectonics t = simulate(p);
    climate(t);
    erode(t);
    water(t);
    RegionParams rp;
    rp.n = 96;
    rp.cell = 650;
    const Region r = build_region(t, rp);
    CHECK(r.site.cell >= 0);
    Region broken=r;
    broken.water[0]=broken.water[1]=broken.water[2]=uint8_t(Water::Land);
    broken.receiver[0]=1; broken.receiver[1]=0;
    broken.receiver[2]=int32_t(r.ground.size());
    bool caught=false;
    for(const auto& msg:check_region(t,broken)) caught |= msg.rfind("DRAINAGE",0)==0;
    CHECK(caught);
    CHECK(r.ground.size() == size_t(rp.n) * rp.n);
    for (const auto& f : check_region(t, r)) {
        const bool essential = f.rfind("DRAINAGE", 0) == 0 || f.rfind("MASS_BALANCE", 0) == 0 || f.rfind("CONTINUITY", 0) == 0;
        if (essential) std::cerr << "region: " << f << "\n";
        CHECK(!essential);
    }
}

static void determinism() {
    Params p;
    p.n = 48;
    p.seed = 7;
    const uint64_t a = simulate(p).digest(), b = simulate(p).digest();
    CHECK(a == b);
    p.seed = 8;
    CHECK(simulate(p).digest() != a);
}

static void file() {
    Params p;
    p.n = 32;
    const Tectonics t = simulate(p);
    const auto folder = std::filesystem::temp_directory_path() / "yd_tectonics_test";
    std::filesystem::create_directories(folder);
    const std::string path = (folder / "t.ydt").string();
    CHECK(save_ydt(t, path));
    std::ifstream f(path, std::ios::binary);
    char magic[4];
    uint32_t version, n;
    uint64_t seed;
    f.read(magic, 4).read(reinterpret_cast<char*>(&version), 4).read(reinterpret_cast<char*>(&seed), 8).read(reinterpret_cast<char*>(&n), 4);
    CHECK(magic[0] == 'Y' && magic[1] == 'D' && magic[2] == 'T' && magic[3] == 0);
    CHECK(version == YDT_VERSION && seed == p.seed && n == 32u);
    std::vector<uint8_t> rgb(4 * 2 * 3, 128);
    CHECK(write_png((folder / "p.png").string(), 4, 2, rgb));
    std::filesystem::remove_all(folder);
}

int main() {
    try {
        grid();
        plates();
        shaping();
        region();
        determinism();
        file();
    } catch (const std::exception& e) {
        std::cerr << "FAILED " << e.what() << "\n";
        return 1;
    }
    std::puts("tectonics ok");
    return 0;
}
