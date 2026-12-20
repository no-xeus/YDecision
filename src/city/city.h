#pragma once
// C1 of Documentation/CityBenchmark.md: the city generator. Grows the capital's Old Town on the refined capital
// region (Documentation/TerrainFormation.md, T6) through eight eras, so the plan reads as centuries of decisions,
// not placed blocks: a crossing and a harbour, streets that follow the ground, narrow deep plots along them, a
// walled merchant town, baroque rebuilding, industrial boulevards cut through, war, mass housing on the ruins,
// decline, and the upper city on its own grid of pylons. The ground rises era by era with floods and war rubble.
// Offline and deterministic for a seed; a raster of 2 m cells plus plot and network records.
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace city {

constexpr int ERAS = 8;
// Proposed eras (CityBenchmark.md); names and order wait for the creator's approval of the war and its date.
const char* era_name(int era);   // 1..8
enum class Street : uint8_t { None, Lane, Street, Main, Quay, Boulevard, Avenue, Rail, Bridge, Count };
enum class Style : uint8_t { None, Timber, Merchant, Warehouse, Baroque, Tenement, Panel, Infill, Industrial, Count };
const char* street_name(Street s);
const char* style_name(Style s);
double street_width(Street s);   // metres

struct Region {                   // what the generator reads of capital_region.ydr
    int n = 0;
    double cell = 0;
    glm::vec2 mouth{}, head{};
    std::vector<float> ground, discharge;
    std::vector<uint8_t> water;   // tectonics::Water
    std::vector<int32_t> receiver;   // region cell each drains to
    double at(const std::vector<float>& f, double x, double y) const;   // bilinear, metres in the region
};
bool load_region(const std::string& path, Region& r, std::string& error);

struct Params {
    uint64_t seed = 1;
    double size = 4096;           // metres along a side of the city square, centred on the estuary's tidal head
    double cell = 2;              // metres
};

struct Plot {
    int id = 0;
    int era = 0;                  // founded
    Style style = Style::None;
    int storeys = 0;
    std::vector<std::pair<int, Style>> rebuilt;   // era and new style of each rebuilding
    float ground_founded = 0, ground_now = 0;     // metres above the sea at the street front
    float frontage = 0, area = 0;                 // m, m²
    Street faces = Street::None;
    glm::vec2 front{};            // metres in the city: middle of the street front
    bool sunken = false;          // the street before it is now well above its old ground floor
    bool destroyed = false, ruined = false, abandoned = false;   // in the war; still a ruin; empty after decline
    bool under_deck = false, pylon = false, courtyard_roof = false;
    int passages = 0;             // covered passages through it
};
struct Passage { std::vector<glm::vec2> path; int era; };   // through ground floors, street to street
struct Bridge { glm::vec2 a, b; int plot_a, plot_b, era; };  // enclosed, across a narrow street at upper floors
struct Well { glm::vec2 centre; float radius; };             // a light well left open in the upper city's deck
struct Stair { glm::vec2 at; float drop; };                  // from raised streets down to a sunken lane

struct City {
    Params params;
    int n = 0;                    // cells along a side
    glm::vec2 origin{};           // region metres of the city's south-west corner
    glm::vec2 founding{}, harbour{};
    double deck_angle = 0;        // radians: the upper city's grid, its own logic
    std::vector<float> ground;    // metres above the sea now, after every raising
    std::vector<float> natural;   // the ground before the city
    std::vector<int32_t> plot;    // plot id, -1 none
    std::vector<uint8_t> street;  // Street
    std::vector<uint8_t> street_era;
    std::vector<uint8_t> water;   // 1 sea or estuary, 2 river, 0 land
    std::vector<uint8_t> deck;    // 0 open sky, 1 under the deck, 2 pylon, 3 light well
    std::vector<uint8_t> indoor;  // 1 covered passage, 2 roofed courtyard
    std::vector<uint8_t> sunken;  // 1 a lane left at an older, lower level
    std::vector<uint8_t> built_era;   // era of what stands on each cell, 0 nothing
    std::vector<Plot> plots;
    std::vector<Passage> passages;
    std::vector<Bridge> bridges;
    std::vector<Well> wells;
    std::vector<Stair> stairs;
    std::vector<glm::vec2> pylons;
    std::vector<glm::vec2> blasts;   // centres of war damage
    int era_plots[ERAS + 1] = {};
    size_t at(int x, int y) const { return size_t(y) * n + x; }
    uint64_t digest() const;
};

City build(const Region& region, const Params& p);
std::vector<std::string> check(const City& c);   // C1
bool save(const City& c, const std::string& path);   // .ydcity
std::string json(const City& c, double seconds);
std::vector<std::string> pictures(const City& c, const std::string& folder, int width);

}  // namespace city
