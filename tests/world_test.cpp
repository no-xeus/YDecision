#include "travel.h"
#include <algorithm>
#include "rivers.h"
#include "../shaders/flora_hash.h"
// Checks of the world without a graphics card.
#include "camera.h"
#include "terrain.h"
#include <chrono>
#include <cstdio>
#include <random>

using glm::dvec3;
static int failed = 0;
static void check(bool ok, const char* what, double value) {
    printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    failed += !ok;
}

int main() {
    const World world;
    const auto& earth = world.bodies.front();
    int count[14]{}, ocean = 0;
    bool valid = true;
    for (int i = 0; i < 200000; ++i) {
        const double y = (i + .5) / 1e5 - 1, t = i * 2.39996323, r = sqrt(1-y*y);
        const dvec3 d(r*cos(t), y, r*sin(t));
        const Climate c = earth.climate(d);
        ocean += c.height <= 0;
        const double dry = planet::coarse(d * earth.radius).dry;
        double w[14];
        planet::weights(c, dry, w);
        const auto b = planet::classify(c, dry);
        ++count[int(b.a)];
        for (double v : w) valid &= std::isfinite(v) && v >= 0 && v <= w[int(b.a)];
        valid &= b.blend >= 0 && b.blend <= .5;
    }
    check(valid && std::abs(ocean / 2e5 - .59) < .02, "valid weights and ocean fraction", ocean / 2e5);
    for (int i = 0; i < 14; ++i) check(count[i] > 0, biome_name(Biome(i)), count[i]);
    const auto& net = *earth.rivers;
    auto ocean_dir = net.centre(int(std::min_element(net.ground.begin(), net.ground.end())-net.ground.begin()));
    auto dry_land = level(earth,ocean_dir,2000);
    check(earth.height(ocean_dir)<earth.sea && earth.height(dry_land)>earth.sea, "offshore map pick finds land", earth.height(dry_land));
    bool drains = !net.segments().empty();
    for (size_t i = 0; i < net.down.size(); ++i) if (net.river[i]) {
        size_t k = i;
        for (size_t j = 0; j < net.down.size() && k < net.down.size() && !net.sea[k]; ++j)
            k = size_t(net.down[k]);
        drains &= k < net.down.size() && net.sea[k];
    }
    check(drains, "river terminals reach sea", net.segments().size());
    const auto views = places(world);
    int expected[] = {5,6,8,11,1,13};
    check(views.size() >= 14, "review locations", views.size());
    for (int i = 0; i < 6; ++i) {
        auto d = glm::normalize(views.at(8+i).cam.pos - earth.pos);
        check(earth.height(d) > earth.sea && int(earth.biomes(d).a) == expected[i], views[8+i].name, earth.height(d));
    }
    const int level = terrain::max_level(earth);
    check(level <= int(FLORA_TREE_LEVEL) && level+7 >= int(FLORA_GRASS_LEVEL)
          && flora_hash(3,123,456,1) == 0xa323a674u, "flora levels and shared hash", level);
    for (int i = 0; i < 4; ++i)
        check(FLORA_BASE[i]+FLORA_CAP[i] == (i==3 ? FLORA_PLANTS : FLORA_BASE[i+1]), "flora partition", i);
    std::mt19937_64 rng(1);
    std::normal_distribution<double> g;
    auto any = [&] { return glm::normalize(dvec3(g(rng), g(rng), g(rng))); };

    for (const Body& b : world.bodies) {
        printf("-- %s\n", b.name);
        double lo = 1e9, hi = -1e9, step = 0;
        for (int i = 0; i < 200000; ++i) {
            const dvec3 d = any();
            const double h = b.height(d);
            lo = std::min(lo, h), hi = std::max(hi, h);
            if (i < 20000) step = std::max(step, std::abs(h - b.height(glm::normalize(d + any() * (0.001 / b.radius)))));
        }
        check(lo > b.low, "lowest ground within bounds", lo);
        check(hi < b.high, "highest ground within bounds", hi);
        check(step < 0.01, "ground is smooth over a millimetre", step);

        // Where a camera at world coordinates sees a point, after everything became floats.
        double worst = 0;
        for (int i = 0; i < 30; ++i) {
            const dvec3 d = any();
            const int level = terrain::max_level(b);
            // the patch under d: search its face
            int face = 0;
            double best = -2;
            for (int f = 0; f < 6; ++f) {
                const double c = glm::dot(terrain::direction(f, 0, 0), d);
                if (c > best) best = c, face = f;
            }
            const uint32_t n = 1u << level;
            const terrain::Key k{0, uint8_t(face), uint8_t(level), uint32_t(rng() % n), uint32_t(rng() % n)};
            const auto m = terrain::build(b, k);
            const dvec3 eye = b.pos + m.centre + any() * 10.0;
            const double total = double(n) * terrain::N;
            for (int j = 0; j <= terrain::N; j += 16) {
                const double u = (2 * (double(k.x) * terrain::N + j) - total) / total, v = (2 * double(k.y) * terrain::N - total) / total;
                const dvec3 dir = terrain::direction(face, u, v), truth = dir * (b.radius + b.height(dir)) - (eye - b.pos);
                const glm::vec3 shown = glm::vec3(m.centre - (eye - b.pos)) + m.verts[j].pos;
                worst = std::max(worst, glm::length(dvec3(shown) - truth));
            }
        }
        check(worst < 2e-5, "a point seen from near is in its place, metres", worst);

        // A patch fully changed over must lie on its parent, or patches would gap and jump.
        double gap = 0;
        for (int level : {1, 5, 10}) {
            const terrain::Key p{0, 2, uint8_t(level), (1u << level) / 3, (1u << level) / 5};
            const auto parent = terrain::build(b, p), kid = terrain::build(b, p.child(3));
            const double size = b.radius * 1.5708 / (1 << level);
            for (int j = 0; j <= terrain::N; j += 2)
                for (int i = 0; i <= terrain::N; i += 2) {
                    const auto& a = kid.verts[j * (terrain::N + 1) + i];
                    const auto& c = parent.verts[(j / 2 + terrain::N / 2) * (terrain::N + 1) + i / 2 + terrain::N / 2];
                    gap = std::max(gap, glm::length(kid.centre + dvec3(a.pos + a.morph) - parent.centre - dvec3(c.pos)) / size);
                    if (a.parent_normal != c.normal) {
                        const int dx = int16_t(a.parent_normal) - int16_t(c.normal);
                        if (std::abs(dx) > 2) gap = 1;
                    }
                }
        }
        check(gap < 1e-6, "patch meets its parent, share of its size", gap);

        // The same corner of the cube from three faces.
        double seam = 0;
        for (int f = 0; f < 6; ++f)
            for (int t = 0; t <= 64; ++t) {
                const dvec3 d = terrain::direction(f, 1, t / 32.0 - 1);
                double near = 1;
                for (int o = 0; o < 6; ++o)
                    for (int s = 0; s < 4 && o != f; ++s)
                        for (int q = 0; q <= 64; ++q) {
                            const double e = q / 32.0 - 1, one = s & 1 ? 1 : -1;
                            near = std::min(near, glm::length(d - terrain::direction(o, s < 2 ? one : e, s < 2 ? e : one)));
                        }
                seam = std::max(seam, near * b.radius);
            }
        check(seam < 1e-6, "faces meet, metres", seam);

        const auto t0 = std::chrono::steady_clock::now();
        for (uint32_t i = 0; i < 50; ++i) terrain::build(b, {0, 1, 8, i, 7});
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 50;
        printf("      one patch takes %.2f ms\n", ms);
    }

    printf("-- Streaming\n");
    {
        terrain::Streamer s(world, terrain::SLOTS);
        const Body& b = world.bodies[0];
        const Camera c = camera_at(b, dvec3(0.3, 0.8, 0.5), 1.7, dvec3(1, 0, 0), 0);
        terrain::View v{c.pos, {}};   // looks everywhere at once
        for (auto& p : v.planes) p = dvec3(0);
        std::vector<terrain::Draw> draws;
        const auto t0 = std::chrono::steady_clock::now();
        double secs = 0;
        for (int i = 0; i < 20000; ++i) {
            s.collect(64);
            draws = s.select(v);
            secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (!s.missing() || secs > 30) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        check(s.missing() == 0, "ground loads completely, seconds", secs);
        int finest = 0;
        for (auto& d : draws) finest = std::max(finest, int(d.key.level));
        check(finest == terrain::max_level(b), "finest level under the feet", finest);
        printf("      %zu patches drawn all round, %zu kept\n", draws.size(), s.resident());
        check(draws.size() > 50 && s.resident() < terrain::SLOTS * 0.7, "patches fit in memory", double(s.resident()));
    }

    printf("-- Camera\n");
    {
        Camera pole;
        const dvec3 up(0, 1, 0);
        pole.look_along(up, up);
        pole.look_along(dvec3(0), up);
        check(glm::length(pole.forward() - up) < 1e-10, "vertical view survives an empty target", 0);
        pole = camera_at(world.bodies.front(), up, 2, up, 0);
        check(std::abs(glm::dot(pole.forward(), up)) < 1e-10, "radial heading falls back to horizon", 0);
        check(Camera::boom_fraction(.03) == 0 && Camera::boom_fraction(.1) < .1 &&
              Camera::boom_fraction(1) == 1, "close walls limit the camera boom", 0);
        // Full speed straight down from space must end standing on the ground.
        const Body& b = world.bodies[0];
        Camera c = camera_at(b, dvec3(0.2, 0.3, 0.9), 4e6, dvec3(1, 0, 0), 0);
        c.look_along(b.pos - c.pos, dvec3(0, 1, 0));
        Camera::Input in;
        in.move.z = -1;
        in.fast = true;
        double lowest = 1e9, t = 0;
        for (; t < 60; t += 1 / 60.0) {
            c.step(world, in, 1 / 60.0);
            lowest = std::min(lowest, b.altitude(c.pos));
        }
        check(lowest > 1.69, "never below the ground", lowest);
        check(b.altitude(c.pos) < 5, "arrives from space within a minute", b.altitude(c.pos));
    }
    printf(failed ? "%d FAILED\n" : "all good\n", failed);
    return failed != 0;
}
