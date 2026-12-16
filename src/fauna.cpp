#include "ecology.h"
#include <algorithm>
#include <cmath>
#include <istream>
#include <ostream>
#include <stdexcept>

namespace {
using R = Weather::Resource;
constexpr size_t grazer = size_t(R::Grazer), predator = size_t(R::Predator),
                 fish = size_t(R::Fish), plants = size_t(R::Vegetation);
constexpr double viable = .01; // minimum viable cohort, tonnes
double unit(double x) { return std::clamp(x, 0., 1.); }
double consume(Weather::Stock &s, double amount) {
  amount = std::min(amount, s.amount);
  s.amount -= amount;
  s.consumed += amount;
  return amount;
}
void produce(Weather::Stock &s, double amount) {
  s.amount += amount;
  s.produced += amount;
}
} // namespace

double Weather::marineHabitat(double oxygen, double depth, double toxin) {
  return unit(oxygen / 8) * unit(depth / 5) / (1 + toxin * .02);
}

void Weather::seedFauna() {
  histories = {};
  habitats.assign(grid.size(), {});
  for (size_t i = 0; i < grid.size(); ++i) {
    auto &g = grid[i];
    auto &h = habitats[i];
    if (g.sea)
      h.depth = std::max(0., body.sea - body.height(g.d));
    else {
      auto b = body.biomes(g.d);
      auto c = Ecology::community(unsigned(b.a) | (unsigned(b.b) << 4) |
                                  (unsigned(std::round(b.blend * 30)) << 8));
      h.cover = unit(.5 * c.grass + c.trees + c.shrubs);
      auto &ore = h.stocks[size_t(R::Ore)];
      ore.capacity = ore.amount = g.area * 1e-6 * (.1 + std::abs(g.d.y));
    }
    capacities(i);
    h.stocks[plants].amount = h.stocks[plants].capacity;
    capacities(i);
    h.stocks[grazer].amount = .7 * h.stocks[grazer].capacity;
    capacities(i);
    for (auto j : {predator, fish})
      h.stocks[j].amount = .7 * h.stocks[j].capacity;
    for (size_t j = 0; j < 3; j++)
      if (h.stocks[j].amount < viable)
        h.stocks[j].amount = 0;
  }
  census();
}

void Weather::capacities(size_t i) {
  auto &h = habitats[i];
  auto &s = h.stocks;
  auto &a = cells[i];
  auto &g = grid[i];
  double km2 = g.area * 1e-6;
  if (g.sea) {
    double oxygen = std::clamp(12 - .21 * a.sst - .03 * a.toxin, 0., 14.);
    s[fish].capacity =
        km2 * .2 * marineHabitat(oxygen, h.depth, a.toxin) * h.quality;
  } else {
    double moisture = .25 + .75 * unit((a.soil + .1 * a.aquifer) / 40);
    double warmth = unit((g.temp + a.anomaly + 15) / 25);
    s[plants].capacity = km2 * 2 * h.cover * h.quality * moisture * warmth /
                         (1 + a.toxin * .02 + a.snow * .005);
    s[grazer].capacity = .12 * std::min(s[plants].amount, s[plants].capacity);
    s[predator].capacity = .1 * std::min(s[grazer].amount, s[grazer].capacity);
  }
}

size_t Weather::region(glm::dvec3 d) const {
  double length = glm::length(d);
  if (!(length > 0 && std::isfinite(length)))
    throw std::invalid_argument("region direction");
  return id(d / length);
}

Weather::Stock Weather::stock(size_t i, R r) const {
  auto s = habitats.at(i).stocks.at(size_t(r));
  if (r == R::Freshwater)
    s.amount = cells[i].aquifer * grid[i].area * .001;
  return s;
}
void Weather::manage(size_t i, double quality) {
  if (!(quality >= 0 && quality <= 1))
    throw std::invalid_argument("habitat quality");
  habitats.at(i).quality = quality;
  capacities(i);
}

double Weather::extract(size_t i, R r, double demand) {
  if (!(demand > 0 && std::isfinite(demand)))
    return 0;
  auto available = stock(i, r).amount;
  double take = std::min(available, demand);
  if (!take)
    return 0;
  auto &s = habitats[i].stocks[size_t(r)];
  s.extracted += take;
  // Removing cover below a fifth of productive capacity damages habitat.
  // Charge only the part crossing or below the threshold, even for split
  // orders.
  if (r == R::Vegetation && s.capacity > 0) {
    double exposed = std::clamp(.2 * s.capacity - (available - take), 0., take);
    habitats[i].quality *= 1 - exposed / s.capacity;
  }
  if (r == R::Freshwater)
    cells[i].aquifer *= (available - take) / available;
  else
    s.amount -= take;
  if (size_t(r) < 3) {
    if (s.amount < viable) {
      consume(s, s.amount);
      ++s.extinctions;
    }
    census();
  }
  capacities(i);
  return take;
}
void Weather::census() {
  for (size_t j = 0; j < 3; j++) {
    auto &e = histories[j];
    double n = 0;
    for (auto &h : habitats)
      n += h.stocks[j].amount;
    if (e.total > 0 && !n) {
      ++e.extinctions;
      e.lastExtinction = hour;
    }
    e.total = n;
  }
}

bool Weather::restore(size_t i, R species) {
  size_t j = size_t(species);
  if (j >= 3 || i >= regions())
    return false;
  auto &e = histories[j];
  capacities(i);
  auto &s = habitats[i].stocks[j];
  // External founders only after global loss and recovery of a viable refuge.
  if (e.total || !e.extinctions || habitats[i].quality < .5 ||
      s.capacity < 100 * viable)
    return false;
  s.amount = .02 * s.capacity;
  s.arrived += s.amount;
  ++e.restorations;
  e.lastRestoration = hour;
  e.refuge = i;
  census();
  return true;
}

void Weather::updateFauna() {
  // Compute destinations from the same pre-migration snapshot everywhere.
  for (size_t i = 0; i < regions(); i++)
    capacities(i);
  std::vector<std::array<double, 3>> delta(regions());
  for (size_t i = 0; i < regions(); i++) {
    auto &s = habitats[i].stocks;
    for (size_t j = 0; j < 3; j++) {
      auto &a = s[j];
      if (!a.amount)
        continue;
      size_t best = i;
      double vacancy = 0;
      double density = a.capacity > 0 ? a.amount / a.capacity : 2.;
      for (auto &edge : grid[i].near) {
        int k = edge.to;
        auto &b = habitats[k].stocks[j];
        if (b.capacity > b.amount && b.amount / b.capacity < density) {
          density = b.amount / b.capacity;
          best = k;
          vacancy = b.capacity - b.amount;
        }
      }
      // At most four incoming edges. Do not scatter sub-viable founders.
      double move = std::min(.025 * a.amount, .25 * vacancy);
      if (best != i && move >= viable) {
        delta[i][j] -= move;
        delta[best][j] += move;
        a.departed += move;
        habitats[best].stocks[j].arrived += move;
      }
    }
  }
  for (size_t i = 0; i < regions(); i++) {
    auto &s = habitats[i].stocks;
    for (size_t j = 0; j < 3; j++)
      s[j].amount += delta[i][j];
    std::array<double, 3> before{s[0].amount, s[1].amount, s[2].amount};
    // Seed bank persists after cutting. Grazing and predation debit prey.
    auto &v = s[plants];
    if (v.amount < v.capacity)
      produce(v, .09 * (v.capacity - v.amount));
    else
      consume(v, .08 * (v.amount - v.capacity));
    // At most a quarter of food intake becomes new animal biomass.
    // Marine production is external (untracked plankton).
    double grazed = consume(v, .18 * s[grazer].amount);
    double hunted = consume(s[grazer], .16 * s[predator].amount);
    double growthLimit[] = {.25 * grazed, .25 * hunted, s[fish].amount};
    capacities(i);
    for (size_t j = 0; j < 3; j++) {
      auto &a = s[j];
      if (a.amount < a.capacity)
        produce(a, std::min(growthLimit[j],
                            .05 * a.amount * (1 - a.amount / a.capacity)));
      else
        consume(a, .12 * (a.amount - a.capacity));
      if (a.amount < viable) {
        if (before[j] > 0)
          ++a.extinctions;
        consume(a, a.amount);
      }
    }
  }
  census();
}

void Weather::saveFauna(std::ostream &out) const {
  out << "FAUNA " << regions() << '\n';
  for (auto &e : histories)
    out << e.extinctions << ' ' << e.restorations << ' ' << e.lastExtinction
        << ' ' << e.lastRestoration << ' ' << e.refuge << '\n';
  for (auto &h : habitats) {
    out << h.quality;
    for (auto &s : h.stocks)
      out << ' ' << s.amount << ' ' << s.capacity << ' ' << s.produced << ' '
          << s.consumed << ' ' << s.extracted << ' ' << s.arrived << ' '
          << s.departed << ' ' << s.extinctions;
    out << '\n';
  }
}
bool Weather::loadFauna(std::istream &in) {
  std::string tag;
  size_t n;
  if (!(in >> tag >> n) || tag != "FAUNA" || n != regions())
    return false;
  for (auto &e : histories) {
    e.total = 0;
    if (!(in >> e.extinctions >> e.restorations >> e.lastExtinction >>
          e.lastRestoration >> e.refuge) ||
        e.refuge >= n || e.lastExtinction > hour || e.lastRestoration > hour ||
        e.restorations > e.extinctions || e.extinctions - e.restorations > 1)
      return false;
  }
  for (size_t i = 0; i < n; i++) {
    auto &h = habitats[i];
    if (!(in >> h.quality) || !(h.quality >= 0 && h.quality <= 1))
      return false;
    for (size_t j = 0; j < h.stocks.size(); j++) {
      auto &s = h.stocks[j];
      for (double *x : {&s.amount, &s.capacity, &s.produced, &s.consumed,
                        &s.extracted, &s.arrived, &s.departed})
        if (!(in >> *x) || !(*x >= 0 && *x <= 1e30))
          return false;
      if (!(in >> s.extinctions))
        return false;
      if (j < 3 && s.amount &&
          (s.amount < viable || grid[i].sea != (j == fish)))
        return false;
      if (j == size_t(R::Ore) && s.amount > s.capacity)
        return false;
      if (j == size_t(R::Freshwater) && s.amount)
        return false;
    }
  }
  census();
  for (auto &e : histories)
    if (e.total && e.extinctions != e.restorations)
      return false;
  return true;
}
