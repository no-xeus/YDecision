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
  void save(std::ostream &) const;
  bool load(std::istream &);
  static double stage(double discharge);

private:
  void integrate(int64_t at);
  static constexpr int N = 6, L = N * 2 + 1;
  struct Region {
    glm::dvec3 d;
    double area, temp, moist;
    bool sea;
    int outlet;
    std::vector<int> near;
  };
  void refresh();
  CloudMap coverage{};
  Body body;
  std::array<int, L * L * L> index{};
  int id(glm::dvec3 d) const;
  std::vector<Region> grid;
  std::vector<State> cells;
};
