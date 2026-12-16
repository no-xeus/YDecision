#pragma once
#include "world.h"
#include <array>
#include <iosfwd>

// Shared cubed-sphere nodes. Stores are mm water equivalent and mg/m².
class Weather {
public:
  struct Profile {
    unsigned seed = 73;
    double year_days = 160, tilt = 0.46, tide_m = 0.65;
  };
  // Rates in mm/h, discharge in m³/s, pressure in hPa, temperatures in °C.
  struct State {
    double vapour = 0, soil = 0, aquifer = 0, channel = 0, snow = 0, ocean = 0,
           toxin = 0;
    double anomaly = 0, cloud = 0, rain = 0, storm = 0, pressure = 0,
           humidity = 0, discharge = 0, sst = 0;
    glm::dvec3 wind{0};
  };
  // Surface above body radius and depth in m, PSU, °C, mg/L, relative habitat
  // suitability.
  struct Water {
    double surface, depth, salinity, temperature, oxygen, habitat;
    glm::dvec3 velocity;
  };
  explicit Weather(const Body &body);
  // Same cube layout as clouds.glsl. Interior entries are never sampled.
  using CloudMap = std::array<float, 13 * 13 * 13>;
  const CloudMap &clouds() const { return coverage; }
  Profile profile;
  uint64_t hour = 0;
  void step();
  State sample(glm::dvec3 direction) const;
  Water water(glm::dvec3 direction, double seconds) const;
  void pollute(glm::dvec3 direction, double kg);
  glm::dvec3 inventory() const; // m³, mg, marine mg
  // Stable weather-grid indices. Animals and vegetation in tonnes of
  // biomass, ore in tonnes, groundwater in m³. Only ore is nonrenewable.
  enum class Resource {
    Grazer,
    Predator,
    Fish,
    Vegetation,
    Ore,
    Freshwater,
    Count
  };
  struct Stock {
    double amount = 0, capacity = 0;
    double produced = 0, consumed = 0, extracted = 0, arrived = 0, departed = 0;
    uint64_t extinctions = 0;
  };
  struct History {
    double total = 0;
    uint64_t extinctions = 0, restorations = 0, lastExtinction = 0,
             lastRestoration = 0;
    size_t refuge = 0;
  };
  size_t regions() const { return grid.size(); }
  size_t landRegion(glm::dvec3 d) const;
  size_t region(glm::dvec3 d) const;
  glm::dvec3 direction(size_t i) const { return grid.at(i).d; }
  Stock stock(size_t i, Resource r) const;
  const History &history(Resource species) const {
    return histories.at(size_t(species));
  }
  double extract(size_t i, Resource r, double demand);
  bool restore(size_t i, Resource species);
  // Persistent target for P6 land management, 0 degraded .. 1 intact.
  double quality(size_t i) const { return habitats.at(i).quality; }
  void manage(size_t i, double quality);

  void save(std::ostream &) const;
  bool load(std::istream &, bool legacy = false);
  static double stage(double discharge);

private:
  friend class Ecology;
  friend class Civilisation;
  struct Habitat {
    std::array<Stock, size_t(Resource::Count)> stocks{};
    double cover = 0, depth = 0, quality = 1;
  };
  std::vector<Habitat> habitats;
  std::array<History, 3> histories{};
  void seedFauna();
  void updateFauna();
  void capacities(size_t i);
  void census();
  void saveFauna(std::ostream &) const;
  bool loadFauna(std::istream &);
  static double marineHabitat(double oxygen, double depth, double toxin);
  void integrate(int64_t at);
  static constexpr int N = 6, L = N * 2 + 1;
  struct Region {
    glm::dvec3 d;
    double area, temp, moist;
    bool sea;
    int outlet;
    struct Edge {
      int to;
      glm::dvec3 unit;
      double areaRatio;
    };
    std::vector<Edge> near;
  };
  void refresh();
  CloudMap coverage{};
  Body body;
  std::array<int, L * L * L> index{};
  int id(glm::dvec3 d) const;
  std::vector<Region> grid;
  std::vector<State> cells;
};
