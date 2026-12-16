#pragma once
#include "weather.h"

// One aggregate per land node. Fractional people represent cohort expectations.
// Stocks and cumulative flows use tonnes, m³ and kg of mobile pollutant.
class Civilisation {
public:
  struct Settlement {
    double people = 0, displaced = 0, births = 0, deaths = 0, capacity = 0;
    double food = 0, spoiled = 0, crops = 0, eaten = 0, imports = 0,
           exports = 0;
    double water = 0, stored = 0, used = 0, industry = 0, works = 0,
           emitted = 0, removed = 0;
    double influence = 0, fertility = 0, damage = 0, peakDamage = 0,
           repaired = 0;
    bool safe = true;
    uint64_t secureSince = 0;
  };
  void found(const Weather &, glm::dvec3 railDirection);
  bool active() const { return !towns.empty(); }
  size_t rail() const { return hub; }
  const Settlement &at(size_t i) const { return towns.at(i); }
  // One durable pump dispatch. Queue against the world clock even during
  // catch-up.
  bool dispatch(bool success, uint64_t hour);
  uint64_t pendingLoss() const { return outcome==2 ? due : 0; }
  bool supplied() const { return outcome == 1 && !due; }
  // P7 callers submit events at the simulated hour. Further damage restarts
  // work.
  bool destroy(size_t region, double fraction, double displacedFraction);
  bool impact(size_t region, Weather&, glm::dvec3 d, bool crash);
  bool secure(size_t region, const Weather &);
  static double recoveryHours(const Weather &w) {
    return w.profile.year_days * 20 / 2;
  }
  void step(Weather &);
  void save(std::ostream &, const Weather &) const;
  bool load(std::istream &, const Weather &, uint64_t clockHour);

private:
  std::vector<Settlement> towns;
  size_t hub = 0;
  int outcome = 0;
  uint64_t due = 0;
};
