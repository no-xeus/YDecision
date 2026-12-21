// T5 of Documentation/TerrainFormation.md: water on the eroded ground. Erosion filled every hollow to its spill
// point and sent all water to the sea; here dry climates take some of it back. A lake keeps its outlet only where
// what flows in beats what evaporates from its surface; otherwise it shrinks to the size the inflow can keep, or to
// a dry bed, and the river below it loses that water. Then rivers become polylines and coasts get classes.
#include "tectonics/plates.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <queue>

namespace tectonics {
using glm::dvec3;

namespace {
constexpr double SECONDS_PER_YEAR = 3.15576e7;
// Potential evaporation from open water, mm a year, from the mean temperature: about 300 mm near 0 °C, 850 mm near
// 10 °C, 1,400 mm near 20 °C, about 1,800 mm in the hottest lowlands. Coarse on purpose; a cloudy planet errs low.
double evaporation(double celsius) { return std::clamp(300 + 55 * celsius, 120.0, 2200.0); }
}  // namespace

const char* water_name(Water w) {
    static const char* names[] = {"land", "sea", "lake", "closed lake", "dry bed", "river"};
    return names[int(w)];
}
const char* coast_name(Coast c) {
    static const char* names[] = {"none", "cliff", "rocky", "beach", "marsh", "delta", "estuary", "fjord"};
    return names[int(c)];
}
// Hydraulic geometry of alluvial rivers (Leopold and Maddock 1953, typical coefficients).
double river_width(double q) { return 4.5 * std::pow(std::max(q, 0.0), 0.5); }
double river_depth(double q) { return 0.27 * std::pow(std::max(q, 0.0), 0.39); }

void water(Tectonics& t) {
    const Grid& g = t.grid;
    const size_t n = g.size();
    const double R = t.params.radius() * 1000;
    std::vector<double> area(n);
    for (size_t c = 0; c < n; ++c) area[c] = g.area[c] * 4 * 3.141592653589793 * R * R;
    t.water_kind.assign(n, uint8_t(Water::Land));
    t.water_level.assign(t.elevation.begin(), t.elevation.end());
    t.coast.assign(n, uint8_t(Coast::None));
    t.aridity.assign(n, 0);
    t.rivers.clear();
    t.lakes.clear();
    std::vector<char> sea(n, 0);
    for (size_t c = 0; c < n; ++c) {
        sea[c] = t.receiver[c] < 0 && t.elevation[c] < 0;
        t.aridity[c] = float(t.precipitation[c] / evaporation(t.temperature[c]));
        if (sea[c]) t.water_kind[c] = uint8_t(Water::Sea), t.water_level[c] = 0;
    }

    // --- lakes: connected cells with standing water at one level; neighbouring hollows that fill to different
    // levels are different lakes ---
    auto surface = [&](size_t c) { return t.elevation[c] + t.lake[c]; };
    std::vector<int> lake_of(n, -1);
    for (size_t s = 0; s < n; ++s) {
        if (sea[s] || t.lake[s] <= 0 || lake_of[s] >= 0) continue;
        Lake lk;
        std::vector<size_t> todo{s};
        lake_of[s] = int(t.lakes.size());
        while (!todo.empty()) {
            const size_t c = todo.back();
            todo.pop_back();
            lk.cells.push_back(int32_t(c));
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i)
                if (nb[i] >= 0 && !sea[nb[i]] && t.lake[nb[i]] > 0 && lake_of[nb[i]] < 0 && std::abs(surface(nb[i]) - surface(c)) < 1)
                    lake_of[nb[i]] = int(t.lakes.size()), todo.push_back(size_t(nb[i]));
        }
        std::sort(lk.cells.begin(), lk.cells.end());
        t.lakes.push_back(std::move(lk));
    }
    std::vector<double> q(t.discharge.begin(), t.discharge.end());
    // Upstream lakes first: higher surfaces drain into lower ones, never the other way.
    for (auto& lk : t.lakes) {
        float top = -1e9f;
        for (int c : lk.cells) top = std::max(top, t.elevation[c] + t.lake[c]);
        lk.surface = top;
    }
    std::vector<int> order(t.lakes.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return t.lakes[a].surface > t.lakes[b].surface || (t.lakes[a].surface == t.lakes[b].surface && a < b); });
    auto take_downstream = [&](int from, double loss) {
        for (int at = from; at >= 0 && loss > 0; at = t.receiver[at]) q[at] = std::max(0.0, q[at] - loss);
    };
    for (int id : order) {
        Lake& lk = t.lakes[id];
        // The outlet: the lake cell whose water leaves the lake, carrying the most.
        for (int c : lk.cells) {
            const int r = t.receiver[c];
            if (r >= 0 && lake_of[r] == id) continue;
            if (lk.outlet < 0 || q[c] > q[lk.outlet]) lk.outlet = c;
        }
        double a = 0, rain = 0, evap = 0;
        for (int c : lk.cells) {
            a += area[c];
            rain += t.precipitation[c] * 1e-3 * area[c] / SECONDS_PER_YEAR;
            evap += evaporation(t.temperature[c]) * 1e-3 * area[c] / SECONDS_PER_YEAR;
        }
        lk.area = a * 1e-6;
        const double through = lk.outlet >= 0 ? q[lk.outlet] : 0;   // all that reaches the lake, its own rain included
        const double loss = std::max(0.0, evap - rain);
        lk.inflow = float(through);
        if (through > loss) {
            lk.evaporation = float(loss);
            lk.outflow = float(through - loss);
            take_downstream(lk.outlet, loss);
            continue;
        }
        // Closed: the lake shrinks to the share of its basin the inflow can keep wet, the deepest part; the rest is a
        // dry bed. Nothing leaves it.
        lk.closed = true;
        lk.evaporation = float(through);
        lk.outflow = 0;
        const double keep = loss > 0 ? through / loss : 0;
        std::vector<int> deepest = lk.cells;
        std::sort(deepest.begin(), deepest.end(), [&](int x, int y) { return t.elevation[x] < t.elevation[y] || (t.elevation[x] == t.elevation[y] && x < y); });
        double wet = 0;
        size_t kept = 0;
        while (kept < deepest.size() && wet + area[deepest[kept]] <= keep * a + 1e-9) wet += area[deepest[kept++]];
        const float level = kept < deepest.size() ? t.elevation[deepest[kept]] : lk.surface;
        for (size_t i = 0; i < deepest.size(); ++i) {
            const int c = deepest[i];
            if (i < kept) t.lake[c] = std::max(0.f, level - t.elevation[c]);
            else t.lake[c] = 0;
        }
        lk.surface = kept ? level : float(t.elevation[deepest[0]]);
        lk.area = wet * 1e-6;
        take_downstream(lk.outlet, through);
        std::vector<int32_t> wet_cells(deepest.begin(), deepest.begin() + long(kept));
        std::sort(wet_cells.begin(), wet_cells.end());
        for (int c : deepest)
            t.water_kind[c] = uint8_t(std::binary_search(wet_cells.begin(), wet_cells.end(), c) ? Water::ClosedLake : Water::DryBed);
        lk.outlet = -1;
    }
    for (auto& lk : t.lakes) {
        if (lk.closed) continue;
        for (int c : lk.cells) t.water_kind[c] = uint8_t(Water::Lake), t.water_level[c] = lk.surface;
    }
    for (auto& lk : t.lakes)
        if (lk.closed)
            for (int c : lk.cells)
                if (t.water_kind[c] == uint8_t(Water::ClosedLake)) t.water_level[c] = lk.surface;
    for (size_t c = 0; c < n; ++c) t.discharge[c] = float(q[c]);

    // --- rivers: cells carrying at least a minimum flow and draining enough ground, as polylines ---
    const double min_flow = 150, min_area = 20000e6;   // m³/s, m²
    std::vector<double> drained(n, 0);
    {
        std::vector<int> donors(n, 0);
        for (size_t c = 0; c < n; ++c)
            if (t.receiver[c] >= 0) ++donors[t.receiver[c]];
        std::vector<int> ready;
        for (size_t c = 0; c < n; ++c) {
            drained[c] = sea[c] ? 0 : area[c];
            if (!donors[c]) ready.push_back(int(c));
        }
        while (!ready.empty()) {
            const int c = ready.back();
            ready.pop_back();
            const int r = t.receiver[c];
            if (r < 0) continue;
            if (!sea[r]) drained[r] += drained[c];
            if (--donors[r] == 0) ready.push_back(r);
        }
    }
    auto is_river = [&](int c) {
        const auto k = Water(t.water_kind[c]);
        return (k == Water::Land || k == Water::River) && q[c] >= min_flow && drained[c] >= min_area;
    };
    std::vector<char> upstream_river(n, 0), visited(n, 0);
    for (size_t c = 0; c < n; ++c)
        if (is_river(int(c)) && t.receiver[c] >= 0) upstream_river[t.receiver[c]] = 1;
    for (size_t head = 0; head < n; ++head) {
        if (!is_river(int(head)) || upstream_river[head]) continue;
        River rv;
        int at = int(head);
        while (true) {
            rv.cells.push_back(at);
            rv.discharge.push_back(float(q[at]));
            if (visited[at]) { rv.ends = "river"; break; }
            visited[at] = 1;
            t.water_kind[at] = uint8_t(Water::River);
            const int r = t.receiver[at];
            if (r < 0 || sea[r]) {
                if (r >= 0) rv.cells.push_back(r), rv.discharge.push_back(float(q[at]));
                rv.ends = "sea";
                break;
            }
            const auto k = Water(t.water_kind[r]);
            if (k == Water::Lake) { rv.cells.push_back(r), rv.discharge.push_back(float(q[at])), rv.ends = "lake"; break; }
            if (k == Water::ClosedLake || k == Water::DryBed) { rv.cells.push_back(r), rv.discharge.push_back(float(q[at])), rv.ends = "basin"; break; }
            if (!is_river(r)) { rv.ends = "basin"; break; }   // the water was taken by a closed lake upstream of here
            at = r;
        }
        if (rv.cells.size() >= 2) t.rivers.push_back(std::move(rv));
    }
    // Rivers that start below a lake's outlet are heads too: the lake feeds them.
    for (auto& lk : t.lakes) {
        if (lk.closed || lk.outlet < 0) continue;
        const int r = t.receiver[lk.outlet];
        if (r < 0 || visited[r] || !is_river(r)) continue;
        River rv;
        rv.cells.push_back(lk.outlet);
        rv.discharge.push_back(float(q[lk.outlet]));
        int at = r;
        while (true) {
            rv.cells.push_back(at);
            rv.discharge.push_back(float(q[at]));
            if (visited[at]) { rv.ends = "river"; break; }
            visited[at] = 1;
            t.water_kind[at] = uint8_t(Water::River);
            const int nx = t.receiver[at];
            if (nx < 0 || sea[nx]) { if (nx >= 0) rv.cells.push_back(nx), rv.discharge.push_back(float(q[at])); rv.ends = "sea"; break; }
            const auto k = Water(t.water_kind[nx]);
            if (k == Water::Lake) { rv.cells.push_back(nx), rv.discharge.push_back(float(q[at])), rv.ends = "lake"; break; }
            if (k == Water::ClosedLake || k == Water::DryBed || !is_river(nx)) { rv.cells.push_back(nx), rv.discharge.push_back(float(q[at])), rv.ends = "basin"; break; }
            at = nx;
        }
        t.rivers.push_back(std::move(rv));
    }
    // At this cell size a river cell's ground is its valley floor, so the water stands at that level; the channel's
    // own depth (river_depth) is cut into it when the ground is refined.

    // --- coasts: land beside the sea, by what the sea meets ---
    for (size_t c = 0; c < n; ++c) {
        if (sea[c]) continue;
        const int32_t* nb = g.neighbours(int(c));
        bool shore = false;
        float high = t.elevation[c], offshore = 0;
        int open = 0, around = 0;
        for (int i = 0; i < 8; ++i) {
            if (nb[i] < 0) continue;
            shore |= bool(sea[nb[i]]);
            high = std::max(high, t.elevation[nb[i]]);
            if (sea[nb[i]]) offshore = std::max(offshore, t.sediment[nb[i]]);
        }
        if (!shore) continue;
        // Exposure: how much open sea lies upwind, where storms and swell come from.
        const dvec3 d = g.dir[c];
        dvec3 east = glm::cross(d, dvec3(0, 1, 0));
        east = glm::length(east) > 1e-9 ? glm::normalize(east) : dvec3(1, 0, 0);
        const dvec3 wind = east * double(t.wind_east[c]) + glm::cross(east, d) * double(t.wind_north[c]);
        // Six looks upwind about 63 km apart (a 128-cell spacing), so exposure means the same at any resolution.
        const double step = g.spacing * g.n / 128.0;
        for (int k = 1; k <= 6; ++k) {
            const int up = g.cell(d - wind * (k * step));
            open += sea[up], ++around;
        }
        const bool exposed = open * 2 >= around;
        // Hard rock meets the sea unless thick fresh sediment covers it.
        const bool hard = rock_info(Rock(t.rock_top[c])).erodibility <= 0.7 ||
                          (t.sediment[c] < 150 && rock_info(Rock(t.rock_base[c])).erodibility <= 0.7);
        const double latitude = std::abs(std::asin(std::clamp(d.y, -1.0, 1.0))) * 57.29577951308232;
        Coast k;
        if (t.receiver[c] >= 0 && sea[t.receiver[c]] && q[c] >= min_flow && drained[c] >= min_area)
            k = offshore > 250 ? Coast::Delta : Coast::Estuary;
        else if (t.ice[c] && latitude > 40 && high > 700) k = Coast::Fjord;
        else if (hard || t.elevation[c] > 200 || high > 600) k = (high > 150 || exposed) ? Coast::Cliff : Coast::Rocky;   // steep ground ends in rock
        else k = (t.elevation[c] < 30 && !exposed) ? Coast::Marsh : Coast::Beach;
        t.coast[c] = uint8_t(k);
    }
}

// G3 of Documentation/TerrainFormation.md.
std::vector<std::string> check_water(const Tectonics& t) {
    std::vector<std::string> fail;
    auto say = [&](const std::string& s) { fail.push_back(s); };
    const Grid& g = t.grid;
    const size_t n = g.size();
    auto sea = [&](int c) { return t.water_kind[c] == uint8_t(Water::Sea); };
    // Rivers end where they should and never climb.
    size_t uphill = 0, astray = 0;
    for (const River& rv : t.rivers) {
        for (size_t i = 1; i < rv.cells.size(); ++i)
            if (t.water_level[rv.cells[i]] > t.water_level[rv.cells[i - 1]] + 14.5 && !sea(rv.cells[i])) ++uphill;
        if (rv.ends != "sea" && rv.ends != "lake" && rv.ends != "basin" && rv.ends != "river") ++astray;
    }
    if (uphill) say("RIVER_UPHILL " + std::to_string(uphill) + " steps where a river's surface rises downstream");
    if (astray) say("RIVER_END " + std::to_string(astray) + " rivers end nowhere");
    // Every river joining another eventually reaches the sea, a lake or a basin: follow the receivers.
    for (const River& rv : t.rivers) {
        int at = rv.cells.back(), hops = 0;
        while (at >= 0 && !sea(at) && t.water_kind[at] != uint8_t(Water::Lake) && t.water_kind[at] != uint8_t(Water::ClosedLake) &&
               t.water_kind[at] != uint8_t(Water::DryBed) && hops++ < int(n))
            at = t.receiver[at];
        if (at < 0 || hops >= int(n)) { say("RIVER_LOST a river reaches neither sea, lake nor basin"); break; }
    }
    // Lakes: open ones have an outlet and outflow, and the river below sits no higher than the lake; closed ones
    // lie where the climate is dry.
    size_t no_outlet = 0, step = 0, wet_closed = 0;
    for (const Lake& lk : t.lakes) {
        if (!lk.closed) {
            if (lk.outlet < 0 || lk.outflow <= 0) ++no_outlet;
            else if (const int r = t.receiver[lk.outlet]; r >= 0 && t.water_level[r] > lk.surface + 14.5) ++step;
        } else {
            // Rain against evaporation over the whole basin, as the closing was decided.
            double rain = 0, evap = 0;
            for (int c : lk.cells) rain += t.precipitation[c] * g.area[c], evap += t.precipitation[c] / std::max(t.aridity[c], 1e-6f) * g.area[c];
            if (rain > evap) ++wet_closed;
        }
    }
    if (no_outlet) say("LAKE_OUTLET " + std::to_string(no_outlet) + " open lakes without an outlet");
    if (step) say("LAKE_STEP " + std::to_string(step) + " open lakes whose outlet river stands above the lake");
    if (wet_closed) say("CLOSED_WET " + std::to_string(wet_closed) + " closed lakes in a humid climate");
    // Coasts: every land cell beside the sea has a class, and the planet has a spread of them.
    size_t unclassed = 0;
    std::vector<size_t> count(size_t(Coast::Count), 0);
    for (size_t c = 0; c < n; ++c) {
        if (sea(int(c))) continue;
        const int32_t* nb = g.neighbours(int(c));
        bool shore = false;
        for (int i = 0; i < 8; ++i) shore |= nb[i] >= 0 && sea(nb[i]);
        if (shore && t.coast[c] == uint8_t(Coast::None)) ++unclassed;
        ++count[t.coast[c]];
    }
    if (unclassed) say("COAST_UNCLASSED " + std::to_string(unclassed) + " shore cells");
    for (Coast k : {Coast::Cliff, Coast::Estuary})
        if (!count[size_t(k)]) say(std::string("COAST_MISSING no ") + coast_name(k) + " anywhere");
    if (!count[size_t(Coast::Beach)] && !count[size_t(Coast::Marsh)]) say("COAST_MISSING no soft coast anywhere");
    if (t.rivers.size() < 10) say("RIVERS only " + std::to_string(t.rivers.size()));
    return fail;
}

}  // namespace tectonics
