#pragma once
// T1 and T2 of Documentation/TerrainFormation.md: plates moving through the last few hundred million years, and the
// rock they leave. Offline and deterministic for a seed; no graphics, no Jolt, no threads that change the result.
//
// The run starts from an assembled supercontinent whose older history is seeded (ancient cratons, worn sutures between
// them), then simulates its breakup in fixed steps: plates turn about their own poles, crust is carried along, plates
// that meet subduct or collide and raise mountains, gaps fill with new ocean floor, ended collisions weld plates
// together, hotspots leave island chains. A last pass sets the present-day plate count the creator asked for.
#include "tectonics/grid.h"
#include <cstdint>
#include <string>
#include <vector>

namespace tectonics {

struct Params {
    uint64_t seed = 1;
    int n = 128;                      // cells along a face side; 128 is about 63 km at 32,500 km circumference
    double circumference = 32500;     // km, within the confirmed 30,000–35,000 km
    double start = -300;              // Myr; the supercontinent is assembled at this time
    double step = 5;                  // Myr
    double continent = 0.46;          // share of the sphere under continental crust at the start
    double ocean = 0.59;              // share the oceans cover: fixes how much water the planet holds
    int large = 6, medium = 8;        // plates at the present day (creator decision, 18 Dec)
    double large_share = 0.05;        // a plate with at least this share of the sphere is large
    double medium_share = 0.005;      // below large and at least this, medium; smaller ones are small
    double radius() const { return circumference / 6.283185307179586; }   // km
};

enum class Boundary : uint8_t { None, Collision, Subduction, IslandArc, Ridge, Rift, Transform, Count };
enum class Rock : uint8_t { OceanBasalt, Granite, Metamorphic, Volcanic, Sedimentary, Limestone, Sediment, Count };
struct RockInfo {
    const char* name;
    double erodibility;   // relative to sandstone and shale, for the stream power law of T4
    double talus;         // degrees, steepest stable slope of its scree
    double strata;        // metres between layers that show as terraces, 0 for massive rock
};
const RockInfo& rock_info(Rock r);
const char* boundary_name(Boundary b);

struct Plate {
    glm::dvec3 spin{};    // angular velocity, radians per Myr, about the body's centre
    bool alive = false;
    double area = 0;      // share of the sphere
    double continental = 0;   // share of the plate under continental crust
    double born = 0;      // Myr, when the plate appeared (start, a rift or the present-day pass)
};

struct Event {
    double time;          // Myr
    std::string kind;     // "rift", "split", "merge", "carve"
    int a, b;             // plates; for a merge b joined a
};

// T5, filled by water(): what the water does on the eroded ground.
enum class Water : uint8_t { Land, Sea, Lake, ClosedLake, DryBed, River, Count };
enum class Coast : uint8_t { None, Cliff, Rocky, Beach, Marsh, Delta, Estuary, Fjord, Count };
const char* water_name(Water w);
const char* coast_name(Coast c);
struct River {
    std::vector<int32_t> cells;       // source to end, following the flow
    std::vector<float> discharge;     // m³/s at each cell
    std::string ends;                 // "sea", "lake", "basin" (a closed lake or dry bed) or "river" (a confluence)
};
struct Lake {
    std::vector<int32_t> cells;
    float surface = 0;                // metres
    float inflow = 0, evaporation = 0, outflow = 0;   // m³/s
    int32_t outlet = -1;              // last lake cell the water leaves from; -1 for a closed lake
    bool closed = false;              // evaporation takes all the water: no outlet, smaller than its basin
    double area = 0;                  // km²
};

struct Tectonics {
    Params params;
    Grid grid;
    std::vector<Plate> plates;
    std::vector<Event> events;

    // The present day, per cell.
    std::vector<int16_t> plate;
    std::vector<float> continental;   // 0 ocean floor .. 1 continent
    std::vector<float> elevation;     // metres above the sea, before erosion
    std::vector<float> thickness;     // km of crust
    std::vector<float> crust_age;     // Myr since the crust formed
    std::vector<float> orogen_age;    // Myr since the ground was last raised; the crust's age where it never was
    std::vector<float> orogen;        // metres of mountain left from collisions and arcs
    std::vector<float> volcanic;      // metres of volcano left
    std::vector<float> uplift;        // m/Myr from present convergent boundaries, the input of T4
    std::vector<uint8_t> boundary;    // Boundary, on cells that touch another plate
    std::vector<uint8_t> rock_top, rock_base;
    std::vector<float> cover;         // metres of the top rock over the base rock
    float sea_level = 0;              // metres the sea stands above the crust's own reference level

    // T3 climate for shaping, filled by climate(); long-term means, not weather.
    std::vector<float> temperature;   // °C, mean annual, at the surface
    std::vector<float> precipitation; // mm a year
    std::vector<float> wind_east, wind_north;   // unit direction the prevailing air moves
    std::vector<uint8_t> ice;         // 1 where ice covered the land at the last glacial maximum
    // T4 erosion, filled by erode(); `elevation` is then the eroded ground and `elevation_tectonic` the input.
    std::vector<float> elevation_tectonic;
    std::vector<int32_t> receiver;    // cell the water flows to, -1 for sea and lake floors that drain nowhere
    std::vector<float> discharge;     // m³/s of water leaving the cell
    std::vector<float> eroded;        // metres of rock removed
    std::vector<float> sediment;      // metres of sediment laid down
    std::vector<float> lake;          // metres of water standing over the ground where water ponds
    double eroded_volume = 0, deposited_volume = 0;   // km³, for the mass balance
    // T5, filled by water().
    std::vector<uint8_t> water_kind;  // Water
    std::vector<float> water_level;   // metres of the water surface where there is water, else the ground
    std::vector<uint8_t> coast;       // Coast, on land cells beside the sea
    std::vector<float> aridity;       // rainfall over potential evaporation: under 0.2 desert, over 1 humid
    std::vector<River> rivers;
    std::vector<Lake> lakes;
    float sea_rise = 0;               // metres the sea rose during erosion, as sediment and new land displaced it

    explicit Tectonics(const Params& p) : params(p), grid(p.n) {}
    double ocean_share() const;       // of the sphere below the sea
    int count(double low, double high) const;   // living plates with low <= share < high
    uint64_t digest() const;          // of every present-day field, for determinism tests
};

Tectonics simulate(const Params& p);

// T3: wind bands by latitude, moisture carried by the wind and rained out over high ground, temperature by latitude
// and height, ice where the last glacial maximum was cold enough.
void climate(Tectonics& t);

struct Erosion {
    double years = 20e6;              // time eroded, with present uplift
    double step = 0.5e6;              // years per implicit step
    double k = 8e-7;                  // stream power coefficient, m^(1-2m)/yr with discharge in m³/yr, before rock
    double m = 0.5;                   // discharge exponent; slope exponent is 1
    double rock_uplift = 4;           // rock uplift = this × the T1 mountain-building rate, which is net of wear
    double glacial = 2.5;             // erosion multiplier under ice
    double carry = 3e-3;              // sediment capacity coefficient: capacity = carry × discharge × slope, m³/yr
    double delta_top = -30;           // metres; river sediment builds sea floor up to here at river mouths
    double ceiling = 7500;            // metres; uplift fades towards this height
    double critical_slope = 0.06;     // steepest mean slope between neighbouring cells, about a range front's
    double marine = 2e3;              // m²/yr: waves and currents spread sediment laid down at sea
};
// T4: erosion with flow routing over filled depressions, sediment carried and deposited downstream and offshore.
void erode(Tectonics& t, const Erosion& e = {});
std::vector<std::string> check_shaping(const Tectonics& t);   // G2

// T5: lakes keep their water only where inflow beats evaporation, otherwise they shrink into closed lakes or dry
// beds and their rivers stop; rivers become polylines with width and depth; coasts are classed by rock, relief,
// exposure, ice and river mouths. Needs erode() first.
void water(Tectonics& t);
std::vector<std::string> check_water(const Tectonics& t);   // G3
double river_width(double discharge);   // metres, from hydraulic geometry
double river_depth(double discharge);   // metres
// The G1 checks of Documentation/TerrainFormation.md; one line per failure, empty when all pass.
std::vector<std::string> check(const Tectonics& t);
void assign_rock(Tectonics& t);       // T2, called by simulate

}  // namespace tectonics
