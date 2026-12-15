#include "ecology.h"
#include <chrono>
#include <iostream>
#include <sstream>
#include <stdexcept>
#define CHECK(x)                                                               \
  if (!(x))                                                                    \
  throw std::runtime_error(#x)
using R = Weather::Resource;
using Timer = std::chrono::steady_clock;
constexpr uint64_t hour = 3600000000;
std::string archive(const Ecology &a) {
  std::ostringstream s;
  a.save(s);
  return s.str();
}
void closeEnough(double a, double b) {
  CHECK(std::abs(a - b) < 1e-8 * std::max(1., std::abs(a)));
}
size_t richest(const Weather &w, R r) {
  size_t k = 0;
  for (size_t i = 1; i < w.regions(); i++)
    if (w.stock(i, r).amount > w.stock(k, r).amount)
      k = i;
  CHECK(w.stock(k, r).amount > 0);
  return k;
}
void run(Ecology &a, int hours) {
  for (int i = 0; i < hours; i++)
    a.advance(hour, 4);
}
int main() {
  World world;
  auto &b = world.bodies.front();
  Ecology a(b.radius);
  a.weather.emplace(b);
  auto &w = *a.weather;
  Ecology initial = a;
  auto sea = richest(w, R::Fish), land = richest(w, R::Grazer),
       well = richest(w, R::Freshwater);
  for (size_t i = 0; i < w.regions(); i++)
    CHECK(w.region(w.direction(i)) == i);
  auto water = w.water(w.direction(sea), 0);
  CHECK(water.depth > 0 && water.habitat > 0);
  auto poisoned = w;
  poisoned.pollute(w.direction(sea), 1e12);
  for (int i = 0; i < 20; i++)
    poisoned.step();
  CHECK(poisoned.stock(sea, R::Fish).capacity == 0);
  // Eliminate prey across the grid. Predators decline without recruitment
  // even when unmanaged plant biomass is plentiful.
  auto cascade = a;
  auto &food = *cascade.weather;
  for (size_t i = 0; i < food.regions(); ++i)
    food.extract(i, R::Grazer, 1e30);
  run(cascade, 2400);
  CHECK(!food.history(R::Predator).total);
  CHECK(food.history(R::Predator).extinctions == 1);
  CHECK(!food.restore(land, R::Predator));
  std::istringstream lost(archive(cascade));
  CHECK(cascade.load(lost));
  run(cascade, 20);
  CHECK(!cascade.weather->history(R::Grazer).total);
  CHECK(!cascade.weather->history(R::Predator).total);
  auto legacy = archive(a);
  legacy.replace(6, 1, "4");
  legacy.resize(legacy.find("FAUNA"));
  std::istringstream v4(legacy + "END\n");
  Ecology restored = a;
  CHECK(restored.load(v4) && archive(restored) == archive(a));
  double before = w.inventory().x;
  double pumped = w.extract(well, R::Freshwater, 1e30);
  CHECK(pumped > 0 && !w.stock(well, R::Freshwater).amount);
  closeEnough(pumped, before - w.inventory().x);
  CHECK(!w.extract(land, R::Ore, -1) && !w.extract(land, R::Ore, NAN));
  CHECK(w.extract(land, R::Ore, 1e30) > 0 && !w.extract(land, R::Ore, 1));
  CHECK(w.extract(land, R::Vegetation, 1e30) > 0);
  CHECK(!w.stock(land, R::Grazer).capacity &&
        !w.stock(land, R::Predator).capacity);
  CHECK(w.quality(land) < 1);
  auto split = a;
  run(a, 40);
  split.advance(40 * hour, 1);
  while (split.weather->hour < 40)
    split.advance(0, 3);
  CHECK(archive(a) == archive(split));
  CHECK(w.stock(land, R::Vegetation).amount > 0);
  CHECK(w.stock(well, R::Freshwater).amount > 0);
  // Long-run closed simulation and regional balance, including migrations.
  auto start = Timer::now();
  run(a, 9600);
  std::cout << std::chrono::duration<double, std::micro>(Timer::now() - start)
                       .count() /
                   9600
            << " us/hour\n";
  CHECK(!w.stock(land, R::Ore).amount);
  for (size_t j = 0; j < size_t(R::Count); j++) {
    auto r = R(j);
    double in = 0, out = 0;
    for (size_t i = 0; i < w.regions(); i++) {
      auto s = w.stock(i, r);
      CHECK(s.amount >= 0);
      closeEnough(initial.weather->stock(i, r).amount + s.produced + s.arrived,
                  s.amount + s.extracted + s.consumed + s.departed);
      in += s.arrived;
      out += s.departed;
    }
    closeEnough(in, out);
    if (j < 3) {
      auto ratio = w.history(r).total / initial.weather->history(r).total;
      std::cout << j << " population ratio " << ratio << " migrated " << in
                << std::endl;
      CHECK(in > 0 && ratio > .05 && ratio < 4);
    }
  }
  sea = richest(w, R::Fish);
  auto amount = w.stock(sea, R::Fish).amount;
  CHECK(w.extract(sea, R::Fish, amount) == amount &&
        w.stock(sea, R::Fish).extinctions);
  CHECK(!w.restore(sea, R::Fish));
  run(a, 100);
  CHECK(w.stock(sea, R::Fish).amount > 0);
  for (size_t i = 0; i < w.regions(); i++)
    w.extract(i, R::Fish, 1e30);
  run(a, 80);
  CHECK(w.history(R::Fish).extinctions == 1 && !w.history(R::Fish).total);
  w.manage(sea, 0);
  CHECK(!w.restore(sea, R::Fish) && !w.restore(land, R::Fish));
  w.manage(sea, 1);
  CHECK(w.restore(sea, R::Fish) && !w.restore(sea, R::Fish));
  double founders = w.history(R::Fish).total;
  CHECK(founders > 0 && founders < w.stock(sea, R::Fish).capacity);
  start = Timer::now();
  auto data = archive(a);
  auto saved = Timer::now();
  std::istringstream input(data);
  CHECK(restored.load(input));
  auto loaded = Timer::now();
  std::cout << data.size() << " bytes, save "
            << std::chrono::duration<double, std::milli>(saved - start).count()
            << " ms load "
            << std::chrono::duration<double, std::milli>(loaded - saved).count()
            << " ms\n";
  CHECK(archive(restored) == data);
  std::istringstream truncated(data.substr(0, data.size() - 50));
  CHECK(!restored.load(truncated) && archive(restored) == data);
  run(a, 200);
  run(restored, 200);
  CHECK(archive(restored) == archive(a));
  CHECK(w.history(R::Fish).total > w.stock(sea, R::Fish).amount);
  CHECK(w.history(R::Fish).total > founders &&
        w.history(R::Fish).restorations == 1);
}
