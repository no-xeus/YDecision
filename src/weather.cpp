#include "weather.h"
#include "rivers.h"
#include <algorithm>
#include <cmath>
#include <istream>
#include <ostream>
#include <stdexcept>
using glm::dvec3;
using std::max;
using std::min;
namespace {
constexpr double tau = 6.283185307179586;
double unit(double x) { return std::clamp(x, 0., 1.); }
dvec3 cube(dvec3 d) {
  auto a = glm::abs(d);
  return d * (6. / max({a.x, a.y, a.z}));
}
dvec3 tangent(dvec3 v, dvec3 d) { return v - d * glm::dot(v, d); }
} // namespace
int Weather::id(dvec3 d) const {
  auto p = glm::ivec3(glm::round(cube(d))) + N;
  return index[(p.x * L + p.y) * L + p.z];
}
Weather::Weather(const Body &b) : body(b) {
  if (!b.rivers)
    throw std::invalid_argument("weather requires planetary drainage");
  double sum = 0;
  for (int x = -N; x <= N; x++)
    for (int y = -N; y <= N; y++)
      for (int z = -N; z <= N; z++) {
        if (max({std::abs(x), std::abs(y), std::abs(z)}) != N)
          continue;
        dvec3 p(x, y, z), d = glm::normalize(p);
        auto c = b.climate(d);
        double a = 1 / pow(glm::length(p), 3);
        sum += a;
        index[((x + N) * L + y + N) * L + z + N] = int(grid.size());
        grid.push_back({d, a, c.temperature, c.moisture, c.height < 0, 0, {}});
        State s;
        s.vapour = 10 + 12 * c.moisture;
        s.soil = c.height < 0 ? 0 : 80 * c.moisture;
        s.ocean = c.height < 0 ? 1e6 : 0;
        s.sst = max(-2., c.temperature);
        s.cloud = .72;
        cells.push_back(s);
      }
  const auto &r = *b.rivers;
  for (auto &g : grid)
    g.area *= 2 * tau * b.radius * b.radius / sum;
  for (auto &g : grid) {
    auto p = glm::round(cube(g.d));
    for (int j = 0; j < 3; j++)
      for (int k : {-1, 1}) {
        auto q = p;
        q[j] += k;
        if (glm::length(glm::round(cube(q)) - q) < .1) {
          int j = id(q);
          g.near.push_back({j, glm::normalize(grid[j].d - g.d), g.area / grid[j].area});
        }
      }
    int c = r.cell(g.d);
    while (r.down[c] >= 0)
      c = r.down[c];
    auto end = r.centre(c);
    g.outlet = id(end);
    // A narrow estuary can lie between coarse marine samples.
    if (!grid[g.outlet].sea) {
      double best = -2;
      for (size_t j = 0; j < grid.size(); j++)
        if (grid[j].sea && glm::dot(grid[j].d, end) > best) {
          best = glm::dot(grid[j].d, end);
          g.outlet = int(j);
        }
    }
  }
  // Aggregate fine reaches into a directed network. Only cross into
  // downstream regions with shorter paths, avoiding coarse routing cycles.
  std::vector<int> length(grid.size());
  for (size_t i = 0; i < grid.size(); ++i)
    for (int c = r.cell(grid[i].d); r.down[c] >= 0; c = r.down[c])
      ++length[i];
  for (size_t i = 0; i < grid.size(); ++i) {
    auto &g = grid[i];
    for (int c = r.cell(g.d); r.down[c] >= 0; c = r.down[c]) {
      int j = id(r.centre(r.down[c]));
      if (length[j] < length[i] && (grid[j].sea || length[j] > 0)) {
        g.outlet = j;
        break;
      }
    }
  }
  // Spin up the initial fields without advancing the player's clock.
  for (int h = -19; h <= 0; ++h)
    integrate(h);
  seedFauna();
}
void Weather::step() {
  integrate(++hour);
  if (hour % 20 == 0) updateFauna();
}
void Weather::integrate(int64_t at) {
  auto next = cells;
  double season = sin(tau * at / (20 * profile.year_days));
  double angle = tau * (at % 20) / 20;
  dvec3 sun = glm::normalize(
      dvec3(-cos(angle), tan(profile.tilt * season), -sin(angle)));
  for (size_t i = 0; i < grid.size(); i++) {
    auto &g = grid[i];
    auto &a = cells[i];
    auto &s = next[i];
    double front =
        sin(.108 * at + glm::dot(g.d, dvec3(7, 3, 5)) + profile.seed) +
        .7 * cos(.049 * at - 9 * g.d.z + 4 * g.d.y);
    double solar = max(0., glm::dot(g.d, sun));
    // Suspended contaminants reduce shortwave heating.
    double heating = solar * (1 - .8 * a.cloud) / (1 + a.toxin * .002);
    double target =
        45 * profile.tilt * season * g.d.y + 5 * front + 9 * heating - 2;
    if (g.sea) {
      s.sst += .008 * (max(-2., g.temp + target) - a.sst);
      target = .65 * (s.sst - g.temp) + .35 * target;
    }
    s.anomaly += .16 * (target - a.anomaly);
    double t = g.temp + s.anomaly;
    s.pressure = 1013 - 7 * front - .45 * s.anomaly;
    dvec3 gradient(0);
    for (auto &edge : g.near)
      gradient += (a.pressure - cells[edge.to].pressure) * (grid[edge.to].d - g.d);
    s.wind = .72 * a.wind +
             .28 * tangent(gradient * 4. + glm::cross(dvec3(0, 1, 0), g.d) *
                                               (5. + 3 * front),
                           g.d);
    for (auto &edge : g.near) {
      int j = edge.to;
      double speed = glm::dot(s.wind, edge.unit);
      double f = .004 + min(.18, max(0., speed) * 3600 / sqrt(g.area));
      double ratio = edge.areaRatio;
      s.vapour -= a.vapour * f;
      next[j].vapour += a.vapour * f * ratio;
      if (g.sea && grid[j].sea) {
        auto current = s.wind * .025 + glm::cross(dvec3(0, 1, 0), g.d) * .23;
        double drift = glm::dot(current, edge.unit);
        double m =
            a.toxin * (.0001 + min(.18, max(0., drift) * 3600 / sqrt(g.area)));
        s.toxin -= m;
        next[j].toxin += m * ratio;
      }
    }
    double capacity = std::clamp(15 * exp(.035 * t), 6., 55.);
    s.humidity = unit(a.vapour / capacity);
    s.cloud +=
        .19 *
        (unit(.39 + s.humidity * .68 + .23 * front + .16 * g.moist) - a.cloud);
    s.storm = unit((s.cloud - .76) * 4) * unit(front);
    s.rain = min(a.vapour * .2,
                 max(0., a.vapour - .74 * capacity) * (.07 + .38 * s.storm) +
                     .12 * s.storm);
    double evap = min(g.sea ? a.ocean : a.soil,
                      (.09 + .35 * heating + .012 * glm::length(s.wind)) *
                          (1.15 - s.humidity) *
                          (g.sea ? max(.25, 1 + s.sst * .025) : 1.));
    s.vapour += evap - s.rain;
    if (g.sea) {
      s.ocean += s.rain - evap;
      continue;
    }
    double melt = min(a.snow, max(0., t) * .18);
    s.snow += (t < 0 ? s.rain : 0) - melt;
    double input = melt + (t >= 0 ? s.rain : 0);
    double infiltration = min(input, max(0., (100 - a.soil) * .12));
    double recharge = max(0., a.soil - 35) * .035;
    s.soil += infiltration - evap - recharge;
    double base = a.aquifer * .015;
    s.aquifer += recharge - base;
    if (at > 0) {
      auto &flow = habitats[i].stocks[size_t(Resource::Freshwater)];
      flow.produced += recharge * g.area * .001;
      flow.consumed += base * g.area * .001;
    }
    double runoff = input - infiltration + base;
    double out = a.channel * .18;
    s.channel += runoff - out;
    s.discharge = out * g.area / 3.6e6;
    double wash = a.toxin * out / (20 + a.channel);
    s.toxin -= wash;
    auto j = g.outlet;
    (grid[j].sea ? next[j].ocean : next[j].channel) +=
        out * g.area / grid[j].area;
    next[j].toxin += wash * g.area / grid[j].area;
  }
  cells.swap(next);
  refresh();
}
void Weather::refresh() {
  for (size_t i = 0; i < index.size(); ++i)
    coverage[i] = float(cells[index[i]].cloud);
}
Weather::State Weather::sample(dvec3 d) const {
  auto p = cube(d), b = glm::floor(p), f = p - b;
  State s;
  for (int i = 0; i < 8; i++) {
    auto q = b;
    double w = 1;
    for (int j = 0; j < 3; j++) {
      bool hi = i & (1 << j);
      q[j] += hi ? 1 : 0;
      w *= hi ? f[j] : 1 - f[j];
    }
    if (w < 1e-14)
      continue;
    auto &a = cells[id(q)];
#define MIX(x) s.x += w * a.x
    MIX(vapour);
    MIX(soil);
    MIX(aquifer);
    MIX(channel);
    MIX(snow);
    MIX(ocean);
    MIX(toxin);
    MIX(anomaly);
    MIX(cloud);
    MIX(rain);
    MIX(storm);
    MIX(pressure);
    MIX(humidity);
    MIX(discharge);
    MIX(sst);
    MIX(wind);
#undef MIX
  }
  s.wind = tangent(s.wind, glm::normalize(d));
  return s;
}
double Weather::stage(double q) { return min(5., .16 * sqrt(max(0., q - .1))); }
Weather::Water Weather::water(dvec3 d, double seconds) const {
  d = glm::normalize(d);
  auto s = sample(d);
  auto &r = *body.rivers;
  int c = r.cell(d);
  double h = body.height(d), level = stage(s.discharge);
  double bank = r.distance(d);
  double river = level * unit((level * 3 - bank) / 6);
  double tide = profile.tide_m * sin(tau * seconds / 36000);
  double wave =
      min(.85, .035 * glm::length(s.wind)) *
      sin(glm::dot(d * body.radius, dvec3(.31, .17, .23)) - 1.4 * seconds);
  double sea = body.sea + tide + wave;
  double top = max(sea, h + river);
  bool marine = sea >= h + river;
  auto v = s.wind * .025 + glm::cross(dvec3(0, 1, 0), d) * .23;
  if (!marine) {
    v = dvec3(0);
    if (r.down[c] >= 0 && river > 0)
      v = glm::normalize(r.centre(r.down[c]) - r.centre(c)) * sqrt(river);
  }
  double temp = marine ? s.sst : body.climate(d).temperature + s.anomaly;
  double oxygen = std::clamp(12 - .21 * temp - .03 * s.toxin, 0., 14.);
  return {top,
          top - h,
          marine ? 35 * unit((sea - h) / 4) : 0,
          temp,
          oxygen,
          marine ? marineHabitat(oxygen, top - h, s.toxin)
                 : 0,
          tangent(v, d)};
}
void Weather::pollute(dvec3 d, double kg) {
  int i = id(d);
  if (kg >= 0 && std::isfinite(kg))
    cells[i].toxin += kg * 1e6 / grid[i].area;
}
dvec3 Weather::inventory() const {
  dvec3 total(0);
  for (size_t i = 0; i < grid.size(); i++) {
    auto &s = cells[i];
    total +=
        grid[i].area *
        dvec3((s.vapour + s.soil + s.channel + s.snow + s.aquifer + s.ocean) *
                  .001,
              s.toxin, grid[i].sea ? s.toxin : 0);
  }
  return total;
}
#define FIELDS(op)                                                             \
  op vapour op soil op aquifer op channel op snow op ocean op toxin op anomaly \
      op cloud op rain op storm op pressure op humidity op discharge op sst op \
          wind.x op wind.y op wind.z
void Weather::save(std::ostream &out) const {
  out << hour << ' ' << profile.seed << ' ' << profile.year_days << ' '
      << profile.tilt << ' ' << profile.tide_m << '\n';
  for (auto &s : cells) {
#define PUT << ' ' << s.
    out FIELDS(PUT) << '\n';
  }
  saveFauna(out);
}
bool Weather::load(std::istream &in, bool legacy) {
  if (!(in >> hour >> profile.seed >> profile.year_days >> profile.tilt >>
        profile.tide_m) ||
      profile.year_days < 1 || std::abs(profile.tilt) > 1 ||
      std::abs(profile.tide_m) > 20)
    return false;
  for (auto &s : cells) {
#define GET >> s.
    if (!(in FIELDS(GET)) ||
        min({s.vapour, s.soil, s.aquifer, s.channel, s.snow, s.ocean, s.toxin,
             s.rain, s.cloud, s.storm, s.discharge}) < 0 ||
        s.cloud > 1 || s.storm > 1 || s.humidity < 0 || s.humidity > 1 ||
        max({s.vapour, s.soil, s.aquifer, s.channel, s.snow, s.ocean, s.toxin,
             s.rain, s.discharge}) > 1e18 ||
        std::abs(s.anomaly) > 500 || std::abs(s.sst) > 500 ||
        std::abs(s.pressure) > 5000 || glm::length(s.wind) > 500)
      return false;
  }
  refresh();
  if (legacy) seedFauna();
  return legacy || loadFauna(in);
}
