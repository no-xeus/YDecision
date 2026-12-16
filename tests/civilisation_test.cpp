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
  std::ostringstream o;
  a.save(o);
  return o.str();
}
void near(double a, double b) {
  CHECK(std::abs(a - b) < 1e-8 * std::max(1., std::abs(a)));
}
void run(Ecology &a, int n) {
  a.advance(n * hour, 0);
  while (a.weather->hour < a.clock.elapsed_us / hour)
    a.advance(0, 4);
}
void accounting(const Ecology &base, const Ecology &a) {
  int growing = 0, shrinking = 0;
  double initial = 0, imports = 0, exports = 0, net = 0, total = 0;
  for (size_t i = 0; i < a.weather->regions(); ++i) {
    auto &b = base.civilisation.at(i);
    auto &t = a.civilisation.at(i);
    near(b.people + b.displaced + t.births, t.people + t.displaced + t.deaths);
    near(b.food + t.crops + t.imports,
         t.food + t.exports + t.eaten + t.spoiled);
    near(t.industry + t.works, a.weather->stock(i, R::Ore).extracted);
    near(t.water, t.stored + t.used);
    near(t.water, a.weather->stock(i, R::Freshwater).extracted);
    CHECK(t.food >= 0 && t.people >= 0 && t.displaced >= 0 &&
          t.influence >= 0 && t.influence <= 1);
    imports += t.imports;
    exports += t.exports;
    net += t.emitted - t.removed;
    total += t.people;
    initial += b.people;
    if (t.births > t.deaths)
      ++growing;
    else if (t.deaths > t.births)
      ++shrinking;
  }
  near(imports, exports);
  std::cout << "growing " << growing << " shrinking " << shrinking << std::endl;
  CHECK(growing > 0 && shrinking > 0);
  CHECK(imports > 0 && total > 0);
  near(base.weather->inventory().y / 1e6 + net, a.weather->inventory().y / 1e6);
  std::cout << "population " << initial << " to " << total << " trade "
            << imports << " net kg " << net << std::endl;
}
int main() {
  World world;
  auto &body = world.bodies.front();
  Ecology base(body.radius);
  base.weather.emplace(body);
  auto old = archive(base);
  std::istringstream v5(old);
  CHECK(base.load(v5));
  auto &w = *base.weather;
  size_t i = 0;
  for (size_t j = 0; j < w.regions(); ++j)
    if (w.stock(j, R::Vegetation).capacity > w.stock(i, R::Vegetation).capacity)
      i = j;
  base.civilisation.found(w, w.direction(i));
  CHECK(base.civilisation.rail() == i);
  auto start = archive(base);
  auto scarce = base;
  auto &sw = *scarce.weather;
  double ore = sw.stock(i, R::Ore).amount;
  sw.extract(i, R::Ore, ore - .01);
  sw.manage(i, .2);
  run(scarce, 20);
  auto &t = scarce.civilisation.at(i);
  near(t.industry + t.works, .01);
  CHECK(t.works > 0 && t.industry > 0 && sw.quality(i) > .2);
  double fertility = t.fertility;
  run(scarce, 100);
  CHECK(t.fertility < fertility);
  near(t.industry + t.works, .01);
  auto managed = base, bare = base;
  for (auto p : {&managed, &bare}) {
    p->weather->manage(i, .4);
    p->weather->pollute(w.direction(i), 100000);
  }
  bare.weather->extract(i, R::Ore, 1e30);
  run(managed, 600);
  run(bare, 600);
  auto &m = managed.civilisation.at(i);
  auto &b = bare.civilisation.at(i);
  CHECK(m.fertility > b.fertility && m.removed > 0 && m.capacity > b.capacity &&
        m.crops > b.crops);
  CHECK(managed.sample(w.direction(i)).nutrient_g_m2 >
        bare.sample(w.direction(i)).nutrient_g_m2);
  CHECK(bare.civilisation.destroy(i, .25, 0) &&
        bare.civilisation.secure(i, *bare.weather));
  run(bare, 1600);
  near(b.damage, .25);
  auto dry = base;
  for (int j = 0; j < 20; j++) {
    run(dry, 19);
    dry.weather->extract(i, R::Freshwater, 1e30);
    run(dry, 1);
  }
  auto &d = dry.civilisation.at(i);
  CHECK(d.deaths > d.births && d.capacity < base.civilisation.at(i).people);
  auto ruined = base;
  CHECK(ruined.civilisation.destroy(i, 1, .1));
  run(ruined, 120);
  CHECK(ruined.civilisation.at(i).capacity == 0);
  auto failed = base, normal = base, success = base;
  CHECK(failed.civilisation.dispatch(false, 0));
  CHECK(success.civilisation.dispatch(true, 0));
  CHECK(!success.civilisation.dispatch(true, 0));
  run(failed, 20);
  run(normal, 20);
  run(success, 20);
  auto &f = failed.civilisation.at(i);
  auto &n = normal.civilisation.at(i);
  auto &s = success.civilisation.at(i);
  CHECK(f.displaced > n.displaced && n.displaced > s.displaced && f.damage > 0);
  CHECK(s.water > n.water && s.emitted > n.emitted && s.industry > n.industry);
  CHECK(failed.weather->quality(i) < normal.weather->quality(i));
  run(failed, 100);
  near(f.damage, .25);
  std::istringstream damage(archive(failed));
  auto damaged = base;
  CHECK(damaged.load(damage) && archive(damaged) == archive(failed));
  CHECK(failed.civilisation.secure(i, *failed.weather));
  run(failed, 1580);
  CHECK(f.damage > 0);
  run(failed, 20);
  near(f.damage, 0);
  near(f.repaired, .25);
  CHECK(failed.civilisation.destroy(i, .3, .2));
  CHECK(failed.civilisation.secure(i, *failed.weather));
  run(failed, 200);
  CHECK(f.damage < .3 && failed.civilisation.destroy(i, .1, .1));
  double paused = f.damage;
  run(failed, 40);
  near(f.damage, paused);
  auto backlog = base;
  backlog.advance(99 * hour, 1);
  CHECK(backlog.civilisation.dispatch(true, 99));
  auto queued = archive(backlog);
  std::istringstream input(queued);
  Ecology replay = base;
  CHECK(replay.load(input));
  run(backlog, 0);
  CHECK(!backlog.civilisation.supplied());
  run(backlog, 101);
  for (int j = 0; j < 199; j++)
    replay.advance(j < 101 ? hour : 0, 1);
  CHECK(archive(backlog) == archive(replay) && replay.civilisation.supplied());
  auto a = base;
  run(a, 3200);
  std::cout << "year 1 bytes " << archive(a).size() << std::endl;
  accounting(base, a);
  a = base;
  auto tick = Timer::now();
  run(a, 32000);
  auto end = Timer::now();
  accounting(base, a);
  auto without = a;
  without.civilisation = {};
  std::cout << "matched v5 bytes " << archive(without).size() << std::endl;
  auto before = Timer::now();
  auto data = archive(a);
  auto saved = Timer::now();
  std::istringstream in(data);
  CHECK(replay.load(in));
  auto loaded = Timer::now();
  CHECK(archive(replay) == data);
  std::istringstream bad(data.substr(0, data.size() - 100));
  CHECK(!replay.load(bad) && archive(replay) == data);
  run(a, 401);
  run(replay, 401);
  CHECK(archive(a) == archive(replay));
  run(a, 63599);
  std::cout << "year 30 bytes " << archive(a).size() << std::endl;
  accounting(base, a);
  std::cout << std::chrono::duration<double, std::micro>(end - tick).count() /
                   32000
            << " us/hour, bytes v5 " << old.size() << " v6 " << start.size()
            << " 10y " << data.size() << " save/load ms "
            << std::chrono::duration<double, std::milli>(saved - before).count()
            << " "
            << std::chrono::duration<double, std::milli>(loaded - saved).count()
            << std::endl;
}
