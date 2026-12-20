#include <algorithm>
// T2: rock from plate history. Each cell gets a top rock, the base rock under it and the thickness of the top layer.
// These are classes for erosion and art, not a mineral map: erodibility, scree angle and strata come from rock_info.
#include "tectonics/plates.h"
#include "noise.h"
#include <cmath>

namespace tectonics {
using glm::dvec3;

void assign_rock(Tectonics& t) {
    const Grid& g = t.grid;
    const size_t n = g.size();
    t.rock_top.assign(n, uint8_t(Rock::OceanBasalt));
    t.rock_base.assign(n, uint8_t(Rock::OceanBasalt));
    t.cover.assign(n, 0);
    const uint32_t seed = uint32_t(t.params.seed * 40503u + 17);
    // Distance to the sea in cells, for coastal plains.
    std::vector<int> to_sea(n, 1 << 20);
    std::vector<size_t> front;
    for (size_t c = 0; c < n; ++c)
        if (t.elevation[c] < 0) to_sea[c] = 0, front.push_back(c);
    for (int ring = 1; ring <= 3 && !front.empty(); ++ring) {
        std::vector<size_t> next;
        for (size_t c : front) {
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i)
                if (nb[i] >= 0 && to_sea[nb[i]] > ring) to_sea[nb[i]] = ring, next.push_back(nb[i]);
        }
        front.swap(next);
    }
    const double spacing_km = g.spacing * t.params.radius();
    for (size_t c = 0; c < n; ++c) {
        const dvec3 d = g.dir[c];
        const double patch = 0.5 + 0.5 * fbm(d * 9.0, 3, seed);      // 0..1, which of two rocks a region shows
        const double latitude = std::abs(std::asin(std::clamp(d.y, -1.0, 1.0))) * 57.29577951308232;
        const float mountain = t.orogen[c], age = t.orogen_age[c];
        auto set = [&](Rock top, Rock base, double cover) {
            t.rock_top[c] = uint8_t(top);
            t.rock_base[c] = uint8_t(base);
            t.cover[c] = float(cover);
        };
        if (t.continental[c] <= 0.5f) {
            // Ocean floor collects sediment as it ages; volcanoes and arcs stand on it.
            const double sediment = std::min(1500.0, 6.0 * t.crust_age[c]);
            if (t.volcanic[c] > 300 || (mountain > 800 && age < 60)) set(Rock::Volcanic, Rock::OceanBasalt, 2000);
            else set(Rock::OceanBasalt, Rock::OceanBasalt, sediment);
            continue;
        }
        const bool craton = t.crust_age[c] > 2400;
        const bool young = age < 80 && mountain > 300;
        if (t.volcanic[c] > 300) set(Rock::Volcanic, Rock::Granite, 1500);
        else if (young && mountain > 2200)
            // Cores of young ranges: rock pushed up from depth, folded marine layers on the flanks.
            set(patch > 0.35 ? Rock::Metamorphic : Rock::Limestone, Rock::Granite, patch > 0.35 ? 0 : 800);
        else if (young)
            set(patch > 0.45 ? Rock::Sedimentary : Rock::Limestone, Rock::Metamorphic, 1200 + 1500 * patch);
        else if (mountain > 500)
            // Old ranges worn to their roots.
            set(patch > 0.3 ? Rock::Metamorphic : Rock::Granite, Rock::Granite, 0);
        else if (craton && patch > 0.4)
            set(Rock::Granite, Rock::Granite, 0);   // ancient shield laid bare
        else if (to_sea[c] <= std::max(1, int(std::lround(120 / spacing_km))) && t.elevation[c] < 150)
            set(Rock::Sediment, Rock::Sedimentary, 60 + 200 * patch);   // coastal plain
        else {
            // Basins and platforms: layers over a granite basement. Warm shallow seas left limestone.
            const bool lime = latitude < 40 && patch < 0.45;
            const double basin = std::clamp(1.0 - t.elevation[c] / 800.0, 0.2, 1.0);
            set(lime ? Rock::Limestone : Rock::Sedimentary, Rock::Granite, 500 + 3500 * basin * patch);
        }
    }
}

}  // namespace tectonics
