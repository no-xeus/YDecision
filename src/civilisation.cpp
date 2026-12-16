#include "civilisation.h"
#include <algorithm>
#include <cmath>
#include <istream>
#include <ostream>
#include <stdexcept>

namespace {
using R = Weather::Resource;
constexpr double ration = .001, drinking = .1; // per person per rotation
double unit(double x) { return std::clamp(x, 0., 1.); }
bool valid(double x) { return x >= 0 && x <= 1; }
void evacuate(Civilisation::Settlement &t, double fraction) {
  double moved = t.people * fraction;
  t.people -= moved;
  t.displaced += moved;
}
} // namespace

size_t Weather::landRegion(glm::dvec3 d) const {
  auto local = region(d);
  if (!grid[local].sea) return local;
  double best = -2;
  d = glm::normalize(d);
  for (size_t i = 0; i < grid.size(); ++i) {
    double score = glm::dot(d,grid[i].d);
    if (!grid[i].sea && score > best) {
      best = score;
      local = i;
    }
  }
  return local;
}

void Civilisation::found(const Weather &w, glm::dvec3 railDirection) {
  if (active())
    return;
  hub = w.landRegion(railDirection);
  towns.resize(w.regions());

  for (size_t i = 0; i < towns.size(); ++i) {
    const auto &g = w.grid[i];
    if (g.sea)
      continue;
    auto &t = towns[i];
    t.influence = .5 + .4 * g.d.x;
    t.people = 2000 + std::min(18000., w.stock(i, R::Vegetation).capacity);
    t.food = 3 * ration * t.people;
  }
  if (w.grid[hub].sea)
    throw std::logic_error("No settlement land");
  evacuate(towns[hub], .1);
}

bool Civilisation::dispatch(bool success, uint64_t hour) {
  if (!active() || outcome || hour == UINT64_MAX)
    return false;
  outcome = success ? 1 : 2;
  due = hour + 1;
  return true;
}
bool Civilisation::destroy(size_t i, double fraction, double flight) {
  if (i >= towns.size() || !valid(fraction) || !valid(flight) || !fraction)
    return false;
  auto &t = towns[i];
  if (t.people + t.displaced == 0)
    return false;
  evacuate(t, flight);
  t.peakDamage = t.damage = unit(t.damage + fraction);
  t.safe = false;
  return true;
}
bool Civilisation::impact(size_t region, Weather &w, glm::dvec3 d, bool crash) {
  if (!destroy(region, crash ? .25 : .45, crash ? .12 : .3))
    return false;
  w.manage(region, w.quality(region) * (crash ? .94 : .8));
  w.extract(region, Weather::Resource::Vegetation, crash ? 2 : 5);
  double spill = crash ? 350 : 150;
  w.pollute(d, spill);
  towns[region].emitted += spill;
  return true;
}

bool Civilisation::secure(size_t i, const Weather &w) {
  if (i >= towns.size() || towns[i].safe)
    return false;
  towns[i].safe = true;
  towns[i].secureSince = w.hour;
  return true;
}

void Civilisation::step(Weather &w) {
  if (due && w.hour >= due) {
    due = 0;
    auto &t = towns[hub];
    if (outcome == 1) {
      if (t.safe && !t.damage) {
        t.people += t.displaced;
        t.displaced = 0;
      }
    } else {
      destroy(hub, .25, .15);
      w.manage(hub, w.quality(hub) * .8);
    }
  }
  if (w.hour % 20)
    return;
  struct Limits {
    double housingAndWater = 0, food = 0, influence = 0;
  };
  std::vector<Limits> limits(towns.size());
  for (size_t i = 0; i < towns.size(); ++i) {
    auto &t = towns[i];
    limits[i].influence = t.influence;
    if (!t.people) {
      t.capacity = 0;
      continue;
    }
    auto &s = w.cells[i];
    double pump = i == hub && !supplied() ? .65 : 1;
    double labour = t.people * (1 - .9 * t.damage) * pump;
    // Both factions bid for the same finite reserve. Ration pro rata,
    // then settle in stable order. No unfilled order becomes output.
    double factory = .00012 * labour * t.influence;
    double project = t.safe ? .00008 * labour * (1 - t.influence) : 0;
    double share = (factory + project) > 0
                       ? unit(w.stock(i, R::Ore).amount / (factory + project))
                       : 0;
    double made = w.extract(i, R::Ore, factory * share);
    double built = w.extract(i, R::Ore, project * share);
    t.industry += made;
    t.works += built;
    double pollution = made * 12 + built * 2;
    w.pollute(w.direction(i), pollution);
    t.emitted += pollution;
    // Allocate civil works to reconstruction first, then land treatment.
    if (t.safe && t.damage > 0) {
      double repaired = std::min(
          {t.damage,
           t.peakDamage * std::min<uint64_t>(20, w.hour - t.secureSince) /
               recoveryHours(w),
           built / 10, labour / 1e5});
      t.damage -= repaired;
      if (t.damage < 1e-12)
        t.damage = 0;
      t.repaired += repaired;
      built -= 10 * repaired;
    }
    double treated =
        std::min(std::max(0., built) * 20, s.toxin * w.grid[i].area / 1e6);
    s.toxin = std::max(0., s.toxin - treated * 1e6 / w.grid[i].area);
    t.removed += treated;
    t.fertility = unit(t.fertility * .995 + built * .02);
    if (built > 0 && w.quality(i) < 1)
      w.manage(i, unit(w.quality(i) + built * .01));
    // Households have priority over irrigation. Crop biomass is primary
    // production limited by water, staffed land, soil, snow and contamination.
    double need = (t.people + t.displaced) * drinking;
    // Spare acreage allows smaller cohorts to irrigate more per worker.
    double land = 25000 * (1 - t.damage) * pump * (.6 + t.fertility);
    double irrigation = .3 * std::min(land, 1.35 * labour);
    // Fill a seasonal cistern from actual spare pumping capacity. Each
    // withdrawal leaves the aquifer once, including water held for later.
    double request = need + irrigation;
    double pumped = w.extract(
        i, R::Freshwater,
        std::min(labour * .75, std::max(0., request + 40 * need - t.stored)));
    t.water += pumped;
    t.stored += pumped;
    double water = std::min(t.stored, request);
    t.stored -= water;
    t.used += water;
    double yield = (.65 + unit(s.soil / 60) + t.fertility) * w.quality(i) /
                   (1 + s.toxin * .03 + s.snow * .005);
    double harvest = std::max(0., water - need) / .3 * ration * yield;
    t.food += harvest;
    t.crops += harvest;
    limits[i].housingAndWater = std::min(water / drinking, land);
    limits[i].food = harvest / ration;
  }
  // Only local surplus above two rotations can cross one shared edge.
  for (size_t i = 0; i < towns.size(); ++i) {
    auto &t = towns[i];
    double need = (t.people + t.displaced) * ration;
    for (auto &e : w.grid[i].near) {
      if (t.food >= need)
        break;
      auto &from = towns[e.to];
      double amount =
          std::min(need - t.food,
                   std::max(0., from.food - 2 * (from.people + from.displaced) *
                                                ration));
      t.imports += amount;
      from.exports += amount;
      t.food += amount;
      from.food -= amount;
      limits[i].food += amount / ration;
    }
  }
  for (size_t i = 0; i < towns.size(); ++i) {
    auto &t = towns[i];
    double total = t.people + t.displaced;
    if (!total)
      continue;
    double meal = std::min(t.food, total * ration);
    t.food -= meal;
    t.eaten += meal;
    double waste = std::max(0., t.food - 4 * total * ration);
    t.food -= waste;
    t.spoiled += waste;
    // A quarter of remaining reserves can bridge a poor harvest.
    t.capacity =
        std::min(limits[i].housingAndWater,
                 limits[i].food + .25 * std::min(total, t.food / ration));
    double stress =
        1 - std::min(meal / (total * ration), unit(t.capacity / total));
    double born = .0006 * t.people * unit(1 - total / std::max(1., t.capacity));
    double mortality = .0001 + .0015 * stress;
    t.births += born;
    t.deaths += total * mortality;
    t.people += born - t.people * mortality;
    t.displaced *= 1 - mortality;
    if (t.safe && !t.damage && (i != hub || supplied())) {
      double back =
          std::min(t.displaced, std::max(0., t.capacity - t.people) * .05);
      t.displaced -= back;
      t.people += back;
    }
    double spread = 0;
    for (auto &e : w.grid[i].near)
      if (towns[e.to].people)
        spread += limits[e.to].influence - limits[i].influence;
    t.influence =
        unit(t.influence + .01 * spread +
             .002 * (1 - 2 * stress) * t.influence * (1 - t.influence));
  }
}

#define FIELDS(X)                                                              \
  X people X displaced X births X deaths X capacity X food X spoiled X crops X \
      eaten X imports X exports X water X stored X used X industry X works X   \
          emitted X removed X influence X fertility X damage X peakDamage X    \
              repaired
void Civilisation::save(std::ostream &out, const Weather &w) const {
  out << hub << ' ' << outcome << ' ' << due << '\n';
  for (size_t i = 0; i < towns.size(); ++i) {
    if (w.grid[i].sea)
      continue;
    auto &t = towns[i];
#define PUT << ' ' << t.
    out << t.safe << ' ' << t.secureSince FIELDS(PUT) << '\n';
  }
}
bool Civilisation::load(std::istream &in, const Weather &w,
                        uint64_t clockHour) {
  if (!(in >> hub >> outcome >> due) || hub >= w.regions() || w.grid[hub].sea ||
      outcome < 0 || outcome > 2 ||
      (due && (!outcome || due <= w.hour || due > clockHour + 1)))
    return false;
  towns.resize(w.regions());
  for (size_t i = 0; i < towns.size(); ++i) {
    if (w.grid[i].sea)
      continue;
    auto &t = towns[i];
#define GET >> t.
    if (!(in >> t.safe >> t.secureSince FIELDS(GET)) || t.secureSince > w.hour)
      return false;
#define VALUE , t.
    for (double v : {0. FIELDS(VALUE)})
      if (!(v >= 0 && v <= 1e16))
        return false;
    if (std::abs(t.water - t.used - t.stored) > 1e-8 * std::max(1., t.water) ||
        !valid(t.influence) || !valid(t.fertility) || !valid(t.peakDamage) ||
        t.damage > t.peakDamage)
      return false;
  }
  return true;
}
