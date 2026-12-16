#include "ecology.h"
#include "sites.h"
#include "terrain.h"
#include <chrono>
#include <iostream>
#include <sstream>
#include <stdexcept>
using namespace glm;
using Timer = std::chrono::steady_clock;
using A = Ecology::Action;
using R = Weather::Resource;
#define CHECK(x)                                                               \
  if (!(x))                                                                    \
  throw std::runtime_error(#x)
constexpr uint64_t hour = 3600000000ULL;
static void run(Ecology &e, int hours, size_t budget = 4) {
  e.advance(hour * hours, 0);
  while (e.weather->hour < e.clock.elapsed_us / hour)
    e.advance(0, budget);
}
static std::string save(const Ecology &e) {
  std::ostringstream s;
  e.save(s);
  return s.str();
}
static double ms(Timer::time_point t) {
  return std::chrono::duration<double, std::milli>(Timer::now() - t).count();
}
int main() {
  World world;
  Body &b = world.bodies[0];
  auto spots = places(world);
  auto sites = build_sites(world, spots);
  Ecology base(b.radius);
  base.weather.emplace(b);
  base.civilisation.found(*base.weather, spots[6].cam.pos - b.pos);
  auto d = normalize(spots[8].cam.pos - b.pos);
  auto centre = b.pos + d * (b.radius + b.height(d));
  auto e = base;
  auto i = e.weather->landRegion(d);
  auto hit = [&](A kind) {
    return e.apply({e.sequence() + 1, e.weather->hour, kind, d});
  };
  auto &t = e.civilisation.at(i);
  auto before = t;
  double plants = e.weather->stock(i, R::Vegetation).amount;
  CHECK(!e.apply({1, 1, A::Crash, d}) && !e.apply({1, 0, A::Crash, {}}));
  CHECK(hit(A::Crash));
  auto first = save(e);
  CHECK(!e.apply({1, 0, A::Conflict, d}) && first == save(e));
  CHECK(!t.safe && t.displaced > before.displaced &&
        abs(t.people + t.displaced - before.people - before.displaced) < 1e-8);
  CHECK(abs(e.weather->inventory().y - base.weather->inventory().y - 350e6) <
        1);
  CHECK(abs(e.weather->stock(i, R::Vegetation).amount -
            std::max(0., plants - 2)) < 1e-7);
  auto key = terrain::under(0, d, terrain::max_level(b));
  auto build = [&]() {
    auto t0 = Timer::now();
    for (int k = 0; k < 32; ++k)
      terrain::build(b, key);
    std::cout << "patch us " << ms(t0) * 1000 / 32 << std::endl;
    return terrain::build(b, key);
  };
  auto pristine = build();
  for (int stepsPerFrame : {1, 8}) {
    Sim sim(world);
    int crashes = 0;
    sim.put_ship(centre, cross(d, dvec3(1, 0, 0)));
    sim.move_ship(centre, cross(d, dvec3(1, 0, 0)), 8., -24. * d);
    for (int k = 0; k < 240; k += stepsPerFrame) {
      sim.advance(stepsPerFrame * Sim::STEP);
      if (auto point = sim.take_crash()) {
        CHECK(length(*point - centre) < 15);
        ++crashes;
      }
    }
    CHECK(crashes == 1);
  }
  {
    Sim sim(world);
    sim.enter(centre + d * .1, cross(d, dvec3(1, 0, 0)));
    for (int k = 0; k < 120; k++)
      sim.step();
    auto ray = [&]() {
      return sim.ray(centre + 4. * d, centre - 4. * d) * 8 - 4;
    };
    CHECK(abs(ray()) < .12);
    b.scars = e.scars();
    for (int k = 0; k < 200; k++)
      sim.step();
    CHECK(abs(ray() - 1.75) < .12 && sim.person_now().on_ground);
    Aftermath a;
    a.update(b, nullptr, centre);
    CHECK(a.parts.size() > 5);
    sim.surroundings(a.parts, {});
    CHECK(ray() < 1.);
  }
  auto damaged = build();
  // Stream the same close patch across impact, a camera jump and return.
  {
    terrain::Streamer stream(world, terrain::SLOTS, 4);
    terrain::View view{centre + d * 3., {}};
    auto settle = [&](const terrain::Mesh &expected) {
      bool seen = false;
      auto start = Timer::now();
      do {
        for (auto &[slot, m] : stream.collect(64)) {
          if (m.key.id() != key.id())
            continue;
          CHECK(m.centre == expected.centre);
          for (size_t j = 0; j < m.verts.size(); ++j)
            CHECK(m.verts[j].pos == expected.verts[j].pos &&
                  m.verts[j].parent_normal == expected.verts[j].parent_normal);
          seen = true;
        }
        stream.select(view);
        CHECK(ms(start) < 30000);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      } while (!seen);
    };
    b.scars.reset();
    settle(pristine);
    b.scars = e.scars();
    settle(damaged);
    auto far = view;
    far.pos = spots[6].cam.pos;
    stream.select(far);
    b.scars.reset();
    settle(pristine);
    b.scars = e.scars();
    settle(damaged);
  }
  bool marked = false;
  for (size_t j = 0; j < damaged.verts.size(); ++j) {
    auto &v = damaged.verts[j];
    if (v.height < pristine.verts[j].height - 1.6) {
      CHECK(((v.normal ^ v.parent_normal) & 15) == 15);
      marked = true;
    }
  }
  CHECK(marked);
  CHECK(hit(A::Secure));
  auto poor = e;
  poor.weather->extract(i, R::Ore, 1e30);
  run(poor, 1600);
  CHECK(poor.civilisation.at(i).damage == .25 && !poor.records()[0].stage);
  auto ore = e.weather->stock(i, R::Ore).amount;
  run(e, 800);
  CHECK(t.damage > 0 && t.damage < .25 && e.records()[0].stage > 0);
  CHECK(abs(ore - e.weather->stock(i, R::Ore).amount - t.industry - t.works) <
            1e-5 &&
        t.works >= 10 * t.repaired);
  auto mid = save(e);
  auto replay = base;
  std::istringstream input(mid);
  CHECK(replay.load(input) && save(replay) == mid);
  std::istringstream corrupt(mid.substr(0, mid.size() - 12));
  CHECK(!replay.load(corrupt) && save(replay) == mid);
  run(replay, 800, 1);
  run(e, 799);
  CHECK(t.damage > 0);
  run(e, 1);
  CHECK(save(replay) == save(e) && !t.damage && e.records()[0].stage == 8);
  b.scars = replay.scars();
  CHECK(abs(b.altitude(centre) - .49) < 1e-3);
  CHECK(hit(A::Conflict) && hit(A::Secure));
  run(e, 400);
  CHECK(hit(A::Crash));
  auto damage = t.damage;
  run(e, 1800);
  CHECK(!t.safe && t.damage == damage && !e.records()[0].stage &&
        e.records()[0].hits == 3);
  CHECK(hit(A::Secure));
  run(e, 1600);
  CHECK(!t.damage);
  CHECK(hit(A::Path));
  run(e, 400);
  CHECK(e.records().size() == 1);
  auto mission = base;
  auto railPoint = spots[6].cam.pos - b.pos;
  mission.advance(50 * hour, 1);
  CHECK(mission.apply({1, 50, A::PumpLost, railPoint}));
  std::istringstream pending(save(mission));
  auto resumed = base;
  CHECK(resumed.load(pending));
  run(resumed, 0);
  CHECK(!resumed.scars() &&
        !resumed.civilisation.at(resumed.civilisation.rail()).damage);
  run(resumed, 1);
  CHECK(resumed.scars() &&
        resumed.civilisation.at(resumed.civilisation.rail()).damage == .25);
  CHECK(!resumed.apply({2, 51, A::PumpDelivered, railPoint}));
  auto success = base;
  CHECK(success.apply({1, 0, A::PumpDelivered, railPoint}));
  run(success, 1);
  CHECK(success.civilisation.supplied() && !success.scars());
  auto traffic = replay;
  for (int j = 0; j < 320; ++j)
    CHECK(traffic.apply(
        {traffic.sequence() + 1, traffic.weather->hour, A::Path,
         d * b.radius + double(j) * 2. * normalize(cross(d, dvec3(1, 0, 0)))}));
  CHECK(traffic.records().size() == 257 && traffic.records()[0].crashes == 1);
  std::cout << "bounded traffic bytes "
            << save(traffic).size() - save(replay).size() << std::endl;
  auto full = base;
  auto east = normalize(cross(d, dvec3(1, 0, 0)));
  for (int k = 0; k < 1024; ++k)
    CHECK(full.apply({full.sequence() + 1, 0, A::Conflict,
                      d * b.radius + east * double(6 * k)}));
  auto atLimit = save(full);
  CHECK(!full.apply({1025, 0, A::Conflict, d * b.radius - east * 10.}) &&
        save(full) == atLimit);
  CHECK(full.apply({1025, 0, A::Crash, d}) && full.records().front().hits == 2);
  CHECK(full.apply({1026, 0, A::PumpLost, railPoint}));
  std::istringstream atCapacity(save(full));
  auto loadedFull = base;
  CHECK(loadedFull.load(atCapacity));
  std::cout << "full archive bytes " << atLimit.size() << std::endl;
  auto rail = base;
  auto &site = sites[2];
  CHECK(rail.apply({1, 0, A::Conflict, site.centre - b.pos}));
  b.scars = rail.scars();
  Aftermath a;
  a.update(b, &site, site.centre);
  CHECK(a.parts.size() < site.parts.size());
  CHECK(rail.apply({2, 0, A::Secure, site.centre - b.pos}));
  run(rail, 1600);
  b.scars = rail.scars();
  a.update(b, &site, site.centre);
  CHECK(a.parts.size() == site.parts.size());
  auto repeated = save(e).size();
  for (int k = 0; k < 1000; k++)
    CHECK(hit(A::Conflict));
  CHECK(e.records().size() == 1 && e.records()[0].hits == 1003 &&
        save(e).size() < repeated + 128);
  auto start = Timer::now();
  run(replay, 32000);
  std::cout << "us/hour " << ms(start) / 32 << std::endl;
  start = Timer::now();
  auto year = save(replay);
  std::cout << "bytes " << year.size() << " save ms " << ms(start) << std::endl;
  std::istringstream in(year);
  start = Timer::now();
  CHECK(base.load(in));
  std::cout << "load ms " << ms(start) << std::endl;
  run(replay, 64000);
  CHECK(replay.records().size() == 1 && replay.records()[0].stage == 8 &&
        save(replay).size() < year.size() + 20000);
  std::cout << "30 years bytes " << save(replay).size() << std::endl;
}
