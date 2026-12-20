#pragma once
// T6 of Documentation/TerrainFormation.md: the capital region. Picks the capital's site on the shaped planet by the
// creator's rule (a stormy coast facing the westerlies, 45–60° latitude, the estuary of a long river from distant
// ranges, old worn land), then builds a square tile around it at tens of metres a cell: the planet's ground
// interpolated, detail added by rock, the main river carved in, and rivers and hillslopes worked over two million
// years. Then the last ice age: the sea 120 m lower for a hundred thousand years while the river cuts its valley
// across the exposed shelf, and the sea's return, which drowns that valley into the estuary.
#include "tectonics/plates.h"
#include <string>
#include <vector>

namespace tectonics {

struct Site {
    int cell = -1;                    // the planet cell of the river mouth
    double latitude = 0;              // degrees, signed
    double rainfall = 0;              // mm a year at the mouth
    double discharge = 0;             // m³/s of the main river at its mouth
    double river_km = 0;              // length of the main river, source to mouth
    double range_km = 0;              // from the mouth to the nearest young range upstream in its basin
    double range_height = 0;          // metres, highest ground of that range
    bool westerly = false, exposed = false, old_land = false;
    std::vector<std::string> relaxed; // parts of the rule no cell met, in the order they were given up
    std::vector<int> river;           // planet cells of the main river, mouth first, going upstream
};
// The best site by the rule; parts are given up one at a time, least important first, until a cell qualifies.
Site choose_site(const Tectonics& t);

struct RegionParams {
    int n = 1280;                     // cells along a side
    double cell = 50;                 // metres
    double years = 2e6, step = 4e4;   // long erosion at today's sea level
    double ice_years = 1e5, ice_step = 5e3, low_sea = -120;   // the last glacial lowstand
    double holocene_years = 8e3, holocene_step = 2e3;          // since the sea came back
    double k = 1.2e-6;                // stream power, m^(1-2m)/yr with discharge in m³/yr
    double diffusion = 5e-3;          // hillslope creep, m²/yr
    double uplift = 2e-5;             // m/yr: old land rises only slowly
    double critical_slope = 0.3;      // steepest a soil-covered hillslope stands, about 17°
};

struct Region {
    RegionParams params;
    uint64_t parent_id = 0; // zero for legacy or hand-built fixtures
    Site site;
    glm::dvec3 centre{}, east{}, north{};   // unit vectors in the body's frame at the tile's centre
    double radius = 0;                // m, of the body
    std::vector<float> ground;        // metres above today's sea, row by row from the south-west corner, x east
    std::vector<float> base;          // the planet's ground interpolated, before detail, for comparison
    std::vector<float> discharge;     // m³/s
    std::vector<float> sediment;      // m laid down
    std::vector<float> eroded;        // m removed
    std::vector<int32_t> receiver;    // cell index water flows to, -1 sea or the tile's edge
    std::vector<uint8_t> water;       // Water: sea, river, lake, land
    std::vector<uint8_t> rock;        // Rock at the surface
    std::vector<glm::vec2> main_river;   // metres in the tile, from where it enters to the sea
    double estuary_km = 0;            // how far the sea reaches up the main valley from the open coast
    glm::vec2 mouth{}, head{};        // metres: where the estuary opens to the sea, and its tidal limit upstream
    bool head_inside = false;         // the tidal limit lies in the tile, with river above it
    int attempts = 1;                 // tiles tried, each further up the river, to bring the tidal limit inside
    double eroded_volume = 0, deposited_volume = 0;   // km³
    double inflow = 0;                // m³/s of the main river entering the tile
    size_t at(int x, int y) const { return size_t(y) * params.n + x; }
    glm::dvec3 direction(double x, double y) const;   // metres in the tile to a unit direction
};

Region build_region(const Tectonics& t, const RegionParams& p = {});
std::vector<std::string> check_region(const Tectonics& t, const Region& r);   // G6
bool save_region(const Region& r, const std::string& path);   // .ydr, see regional.cpp
std::string region_json(const Region& r, double seconds);
std::vector<std::string> region_pictures(const Region& r, const std::string& folder);

}  // namespace tectonics
