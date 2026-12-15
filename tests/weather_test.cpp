#include "ecology.h"
#include <chrono>
#include <iostream>
#include <sstream>
#include <stdexcept>
#define CHECK(x)                                                               \
  if (!(x))                                                                    \
  throw std::runtime_error(#x)
int main() {
  World w;
  auto &b = w.bodies.front();
  Ecology a(b.radius);
  a.weather.emplace(b);
  auto &model = *a.weather;
  using glm::dvec3;
  auto d = glm::normalize(dvec3(-.436, .2535, -.86351));
  model.pollute(d, 1000);
  auto initial = model.inventory();
  Ecology other = a;
  constexpr uint64_t hour = 3600000000;
  for (int i = 0; i < 60; i++) {
    a.advance(hour / 60, 4);
    (void)model.sample(d);
  }
  other.advance(hour, 4);
  std::stringstream x, y;
  a.save(x);
  other.save(y);
  CHECK(x.str() == y.str());
  auto bank =
      glm::normalize(dvec3(-.441464646465, .712806132119, -.544992095296));
  double high = 0, low = 1e9;
  int overcast = 0, clear = 0;
  auto start = std::chrono::steady_clock::now();
  double north = 0, south = 0, peak = 0;
  CHECK(Weather::stage(0) == 0);
  for (int i = 1; i <= 3200; i++) {
    a.advance(hour, 4);
    auto s = model.sample(d);
    if (s.cloud > .7)
      ++overcast;
    if (s.cloud < .25)
      ++clear;
    auto river = model.water(bank, 3600. * i);
    low = std::min(low, river.depth);
    if (river.depth > high) {
      high = river.depth;
      CHECK(std::abs(model.water(bank + dvec3(1e-10, 0, 0), 3600. * i).surface -
                     river.surface) < .01);
      CHECK(std::abs(river.surface - b.height(bank) - river.depth) < 1e-7);
    }
    peak = std::max(peak, s.discharge);
    CHECK(std::isfinite(s.anomaly) && s.humidity <= 1 && s.cloud <= 1 &&
          s.snow >= 0);
    if (i > 700 && i < 900) {
      north += model.sample({0, 1, 0}).anomaly;
      south += model.sample({0, -1, 0}).anomaly;
    }
  }
  std::cout << "bank " << low << ".." << high << " overcast " << overcast
            << " clear " << clear << std::endl;
  CHECK(low == 0 && high > .25 && overcast > clear);
  CHECK(north > south && peak > 0);
  auto final = model.inventory();
  std::cout << "us/hour "
            << std::chrono::duration<double, std::micro>(
                   std::chrono::steady_clock::now() - start)
                       .count() /
                   3200
            << " water relative " << final.x / initial.x - 1 << " toxin mg "
            << final.y << " marine " << final.z << " peak " << peak
            << " archive " << x.str().size() << std::endl;
  CHECK(std::abs(final.x / initial.x - 1) < 1e-11 &&
        std::abs(final.y - initial.y) < .01 && final.z > initial.z);
  CHECK(std::abs(model.sample({1, 1, .2}).cloud -
                 model.sample({1, 1 + 1e-9, .2}).cloud) < 1e-6);
  std::stringstream data;
  a.save(data);
  CHECK(other.load(data));
  other.advance(hour, 4);
  a.advance(hour, 4);
  std::stringstream u, v;
  a.save(u);
  other.save(v);
  CHECK(u.str() == v.str());
  std::stringstream broken(u.str().substr(0, u.str().size() / 2));
  CHECK(!other.load(broken));
  std::stringstream preserved;
  other.save(preserved);
  CHECK(preserved.str() == u.str());
  std::stringstream legacy("YDREG 3 1000000 7200000000 1 0 0 END");
  CHECK(other.load(legacy) && other.weather->hour == 2);
  other.advance(100 * hour, 128);
  CHECK(other.weather->hour == 6);
  // Survey skiff: steer east with drift, maintain draft and reject grounding.
  d = {1, 0, 0};
  for (int i = 0; i < 1000 && b.height(d) > -50; i++)
    d = glm::normalize(d + dvec3(0, .01, .03));
  for (int i = 0; i < 2400; i++) {
    auto water = model.water(d, i / 120.);
    CHECK(water.depth > 1 && water.habitat >= 0);
    auto hull = d * (b.radius + water.surface - .5);
    CHECK(b.altitude(b.pos + hull) > 0);
    auto next = glm::normalize(
        hull + (glm::cross(dvec3(0, 1, 0), d) * 8. + water.velocity) / 120.);
    CHECK(std::abs(model.water(next, (i + 1) / 120.).surface - water.surface) <
          .2);
    d = next;
  }
}
