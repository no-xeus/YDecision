// C1 of Documentation/CityBenchmark.md: the city generator on a small made-up estuary. CPU only, a few seconds.
#include "city/city.h"
#include <cmath>
#include <cstdio>
#include <iostream>
#include <stdexcept>
#define CHECK(x)                                                               \
  if (!(x))                                                                    \
  throw std::runtime_error(#x)

// A 12.8 km square at 100 m: sea in the south, an estuary up the middle, a river above its head, ground rising north.
static city::Region estuary() {
    city::Region r;
    r.n = 128;
    r.cell = 100;
    const size_t N = size_t(r.n) * r.n;
    r.ground.resize(N);
    r.discharge.assign(N, 1);
    r.water.assign(N, 0);
    r.receiver.assign(N, -1);
    for (int y = 0; y < r.n; ++y)
        for (int x = 0; x < r.n; ++x) {
            const size_t i = size_t(y) * r.n + x;
            const double bend = 4 * std::sin(y * 0.09);
            const double from_river = std::abs(x - 64 - bend);
            r.ground[i] = float(-8 + y * 0.6 + from_river * 0.8 + 3 * std::sin(x * 0.31) * std::cos(y * 0.23));
            if (y < 30 || (y < 62 && from_river < 3 + (62 - y) * 0.1)) r.water[i] = 1, r.ground[i] = std::min(r.ground[i], -4.f);
            else if (from_river < 1) {
                r.water[i] = 5;
                r.discharge[i] = 2500;
                const int down = y - 1;
                r.receiver[i] = int(size_t(down) * r.n + size_t(64 + std::lround(4 * std::sin(down * 0.09))));
            }
        }
    r.head = glm::vec2(64 * 100.f, 62 * 100.f);
    r.mouth = glm::vec2(64 * 100.f, 20 * 100.f);
    return r;
}

int main() {
    try {
        const city::Region r = estuary();
        city::Params p;
        p.seed = 3;
        p.size = 4096;
        p.cell = 4;
        const city::City a = city::build(r, p);
        const auto failures = city::check(a);
        for (auto& f : failures) std::cerr << f << "\n";
        CHECK(failures.empty());
        // Every era that founds plots did, and the city's ground only ever rose.
        for (int e : {1, 2, 3, 4, 6}) CHECK(a.era_plots[e] > 0);
        for (size_t i = 0; i < a.ground.size(); ++i) CHECK(a.ground[i] >= a.natural[i] - 1e-3f);
        // The same seed makes the same city; another makes another.
        CHECK(city::build(r, p).digest() == a.digest());
        p.seed = 4;
        CHECK(city::build(r, p).digest() != a.digest());
    } catch (const std::exception& e) {
        std::cerr << "FAILED " << e.what() << "\n";
        return 1;
    }
    std::puts("city ok");
    return 0;
}
