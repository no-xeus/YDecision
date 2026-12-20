// G1 of Documentation/TerrainFormation.md, shared by yd-terrain and tests/tectonics_test.cpp.
#include "tectonics/plates.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <numeric>
#include <queue>
#include <sstream>

namespace tectonics {

std::vector<std::string> check(const Tectonics& t) {
    std::vector<std::string> fail;
    auto say = [&](auto... parts) {
        std::ostringstream o;
        (o << ... << parts);
        fail.push_back(o.str());
    };
    const Grid& g = t.grid;
    const size_t n = g.size();
    const Params& p = t.params;

    const int large = t.count(p.large_share, 2), medium = t.count(p.medium_share, p.large_share);
    if (large != p.large) say("PLATES_LARGE ", large, " large plates, expected ", p.large);
    if (medium != p.medium) say("PLATES_MEDIUM ", medium, " medium plates, expected ", p.medium);

    const double ocean = t.ocean_share();
    if (std::abs(ocean - p.ocean) > 0.01) say("OCEAN_SHARE ", ocean, " not within 0.01 of ", p.ocean);
    // The water needed for that share must not be far from what Earth-like crust implies.
    if (std::abs(t.sea_level) > 800) say("SEA_LEVEL ", t.sea_level, " m from the crust's reference, more than 800");
    double continent = 0;
    for (size_t c = 0; c < n; ++c) continent += t.continental[c] > 0.5f ? g.area[c] : 0;
    if (continent < 0.3 || continent > 0.5) say("CONTINENT ", continent, " of the sphere is continental crust, outside 0.3..0.5");

    size_t unclassified = 0, unowned = 0;
    for (size_t c = 0; c < n; ++c) {
        if (t.plate[c] < 0 || !t.plates[t.plate[c]].alive) ++unowned;
        const int32_t* nb = g.neighbours(int(c));
        bool edge = false;
        for (int i = 0; i < 8; ++i) edge |= nb[i] >= 0 && t.plate[nb[i]] != t.plate[c];
        if (edge && t.boundary[c] == uint8_t(Boundary::None)) ++unclassified;
    }
    if (unowned) say("CELLS_UNOWNED ", unowned, " cells belong to no living plate");
    if (unclassified) say("BOUNDARY_UNCLASSIFIED ", unclassified, " boundary cells without a type");

    // Each plate is one connected piece.
    std::vector<int> seen(n, 0), pieces(t.plates.size(), 0);
    for (size_t s = 0; s < n; ++s) {
        if (seen[s]) continue;
        ++pieces[t.plate[s]];
        std::vector<size_t> stack{s};
        seen[s] = 1;
        while (!stack.empty()) {
            const size_t c = stack.back();
            stack.pop_back();
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i)
                if (nb[i] >= 0 && !seen[nb[i]] && t.plate[nb[i]] == t.plate[s]) seen[nb[i]] = 1, stack.push_back(nb[i]);
        }
    }
    for (int k = 0; k < int(t.plates.size()); ++k)
        if (pieces[k] > 1) say("PLATE_SPLIT plate ", k, " is in ", pieces[k], " pieces");

    // Ranges stand on convergent boundaries: most of the highest land lies near one.
    std::vector<int> ring(n, 1 << 20);
    std::queue<size_t> q;
    for (size_t c = 0; c < n; ++c) {
        const auto b = Boundary(t.boundary[c]);
        if (b == Boundary::Collision || b == Boundary::Subduction || b == Boundary::IslandArc) ring[c] = 0, q.push(c);
    }
    const int near = std::max(1, int(600 / (g.spacing * p.radius())));
    while (!q.empty()) {
        const size_t c = q.front();
        q.pop();
        if (ring[c] >= near) continue;
        const int32_t* nb = g.neighbours(int(c));
        for (int i = 0; i < 8; ++i)
            if (nb[i] >= 0 && ring[nb[i]] > ring[c] + 1) ring[nb[i]] = ring[c] + 1, q.push(nb[i]);
    }
    // Ocean floor is young: it sinks back under continents within a couple of hundred million years.
    std::vector<std::pair<float, double>> floor;
    double floor_area = 0;
    for (size_t c = 0; c < n; ++c)
        if (t.continental[c] <= 0.5f) floor.push_back({t.crust_age[c], g.area[c]}), floor_area += g.area[c];
    std::sort(floor.begin(), floor.end());
    double run = 0;
    float p90 = 0;
    for (auto& [age, a] : floor)
        if ((run += a) >= 0.9 * floor_area) { p90 = age; break; }
    if (p90 > 220) say("OCEAN_FLOOR_AGE ", p90, " Myr at the 90th percentile, older than 220");

    std::vector<size_t> land;
    for (size_t c = 0; c < n; ++c)
        if (t.elevation[c] > 0) land.push_back(c);
    std::sort(land.begin(), land.end(), [&](size_t a, size_t b) { return t.elevation[a] > t.elevation[b]; });
    const size_t top = std::max<size_t>(1, land.size() / 100);
    size_t close = 0;
    for (size_t i = 0; i < top && i < land.size(); ++i) close += ring[land[i]] <= near;
    const double share = land.empty() ? 0 : double(close) / double(std::min(top, land.size()));
    if (share < 0.6) say("RANGES_OFF_BOUNDARIES ", share, " of the highest 1% of land within 600 km of a convergent boundary");
    const float highest = land.empty() ? 0 : t.elevation[land[0]];
    if (highest < 5000 || highest > 10000) say("RELIEF ", highest, " m highest point outside 5000..10000 before erosion");
    return fail;
}

}  // namespace tectonics

namespace tectonics {

// G2 of Documentation/TerrainFormation.md: climate and erosion.
std::vector<std::string> check_shaping(const Tectonics& t) {
    std::vector<std::string> fail;
    auto say = [&](auto... parts) {
        std::ostringstream o;
        (o << ... << parts);
        fail.push_back(o.str());
    };
    const Grid& g = t.grid;
    const size_t n = g.size();
    const double R = t.params.radius();

    // Every cubic metre cut is laid down somewhere.
    const double balance = std::abs(t.eroded_volume - t.deposited_volume) / std::max(t.eroded_volume, 1e-9);
    if (balance > 1e-3) say("MASS_BALANCE eroded ", t.eroded_volume, " km3, deposited ", t.deposited_volume, " km3");
    if (t.eroded_volume <= 0) say("NO_EROSION");

    // Every land cell drains to the sea, without loops; water never climbs.
    size_t stuck = 0, uphill = 0;
    for (size_t c = 0; c < n; ++c) {
        if (t.elevation[c] < 0) continue;
        size_t at = c;
        int hops = 0;
        while (t.receiver[at] >= 0 && hops < int(n)) {
            const size_t next = size_t(t.receiver[at]);
            // Routing adds up to 3 m of fixed roughness and ponds under 8 m are not stored as lakes, so allow that.
            if (t.elevation[next] + t.lake[next] > t.elevation[at] + t.lake[at] + 14.5) ++uphill;
            at = next, ++hops;
        }
        if (t.receiver[at] >= 0 || hops >= int(n)) ++stuck;
    }
    if (stuck) say("DRAINAGE ", stuck, " land cells do not reach the sea");
    if (uphill) say("UPHILL ", uphill, " steps where water surface rises downstream");

    // Hack's law: main stream length grows with basin area to a power near 0.6 in small real basins, falling
    // towards 0.5 for very large ones (Mueller 1973). Basins here are over 100,000 km², so 0.40..0.70.
    {
        std::vector<double> basin(n, 0), longest(n, 0);
        std::vector<int32_t> order;
        order.reserve(n);
        std::vector<int> donors(n, 0);
        for (size_t c = 0; c < n; ++c)
            if (t.receiver[c] >= 0) ++donors[t.receiver[c]];
        for (size_t c = 0; c < n; ++c)
            if (t.elevation[c] >= 0 && donors[c] == 0) order.push_back(int32_t(c));
        for (size_t c = 0; c < n; ++c) basin[c] = t.elevation[c] >= 0 ? g.area[c] : 0;
        for (size_t i = 0; i < order.size(); ++i) {
            const int c = order[i], r = t.receiver[c];
            if (r < 0) continue;
            basin[r] += basin[c];
            longest[r] = std::max(longest[r], longest[c] + angle(g.dir[c], g.dir[r]) * R);
            if (--donors[r] == 0 && t.elevation[r] >= 0) order.push_back(r);
        }
        // Mouths: land cells draining straight into the sea.
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        int k = 0;
        const double cell = g.area[0];
        for (size_t c = 0; c < n; ++c) {
            if (t.elevation[c] < 0 || t.receiver[c] < 0 || t.elevation[t.receiver[c]] >= 0) continue;
            if (basin[c] < 30 * cell || longest[c] <= 0) continue;
            const double x = std::log(basin[c] * 4 * 3.141592653589793 * R * R), y = std::log(longest[c]);
            sx += x, sy += y, sxx += x * x, sxy += x * y, ++k;
        }
        const double hack = k > 5 ? (k * sxy - sx * sy) / (k * sxx - sx * sx) : 0;
        if (k <= 5) say("HACK too few large basins: ", k);
        else if (hack < 0.40 || hack > 0.70) say("HACK exponent ", hack, " outside 0.40..0.70 over ", k, " basins");
        if (std::getenv("YD_TERRAIN_TRACE")) std::fprintf(stderr, "hack %.3f over %d basins\n", hack, k);
    }

    // Rain shadows: across high ridges the windward side is wetter than the lee.
    {
        double wet = 0, dry = 0;
        int ridges = 0;
        for (size_t c = 0; c < n; ++c) {
            if (t.elevation[c] < 2000) continue;
            const glm::dvec3 d = g.dir[c];
            glm::dvec3 east = glm::cross(d, glm::dvec3(0, 1, 0));
            if (glm::length(east) < 1e-6) continue;
            east = glm::normalize(east);
            const glm::dvec3 north = glm::cross(east, d);
            const glm::dvec3 w = east * double(t.wind_east[c]) + north * double(t.wind_north[c]);
            const int up = g.cell(d - w * 3.0 * g.spacing), down = g.cell(d + w * 3.0 * g.spacing);
            // A shadow needs moisture to cast: ridges with dry air on both sides (polar and desert ranges) say nothing.
            if (t.elevation[up] < 0 || t.elevation[down] < 0 || t.precipitation[up] < 300) continue;
            wet += t.precipitation[up], dry += t.precipitation[down], ++ridges;
        }
        if (ridges < 10) say("RAIN_SHADOW too few ridges: ", ridges);
        else if (wet < 1.3 * dry) say("RAIN_SHADOW windward ", wet / ridges, " mm, lee ", dry / ridges, " mm");
    }

    // Glacial erosion only where ice was: cells cut under ice are all in the ice mask by construction, so check the
    // mask itself is plausible: some ice, and none in the warm tropics at low altitude.
    size_t ice = 0, warm_ice = 0;
    for (size_t c = 0; c < n; ++c) {
        if (!t.ice[c]) continue;
        ++ice;
        const double latitude = std::abs(std::asin(std::clamp(g.dir[c].y, -1.0, 1.0))) * 57.29577951308232;
        if (latitude < 25 && t.elevation_tectonic[c] < 2500) ++warm_ice;
    }
    if (!ice) say("ICE none at the last glacial maximum");
    if (warm_ice) say("ICE ", warm_ice, " cells of lowland tropical ice");

    double top = -1e9;
    for (size_t c = 0; c < n; ++c) top = std::max(top, double(t.elevation[c]));
    if (top < 4000 || top > 9500) say("RELIEF ", top, " m highest point after erosion outside 4000..9500");
    const double ocean = t.ocean_share();
    if (std::abs(ocean - t.params.ocean) > 0.01) say("OCEAN_SHARE ", ocean, " after erosion, more than 0.01 from ", t.params.ocean);
    if (std::abs(t.sea_rise) > 600) say("SEA_RISE ", t.sea_rise, " m during erosion, more than 600");
    return fail;
}

}  // namespace tectonics
