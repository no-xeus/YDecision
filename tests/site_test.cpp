#include "residents.h"
#include "sites.h"
#include <cstdio>
#include <filesystem>
#include <chrono>
#include <stdexcept>

using glm::dvec3;
static void check(bool passed, const char* message) {
    if (!passed) throw std::runtime_error(message);
    printf("ok  %s\n", message);
}

int main() {
    World world;
    const auto spots = places(world);
    const auto sites = build_sites(world, spots);
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() / ("yd-dispatch-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(dir)) return 1;
    Residents actors(world, spots, dir.string());
    Sim sim(world);
    check(sites.size() == 4 && !local_site(sites, spots.front().cam.pos), "four local sites, empty orbit");
    for (size_t n : {3u, 5u, 7u, 6u, 3u}) {
        const Camera& cam = spots[n].cam;
        const auto* site = local_site(sites, cam.pos);
        check(site && !site->parts.empty(), "approach a populated site");
        const auto up = glm::normalize(cam.pos - world.nearest(cam.pos).pos);
        // Surface coordinates must survive camera motion even at planetary distances.
        const auto target = site->centre + site->right * 2.82 + site->forward * 6.4;
        const auto shifted = cam.pos + up * 5.3 - site->forward * 37.2;
        const glm::vec3 relative(target - shifted);
        const glm::vec2 uv = glm::vec2(site->local(shifted)) +
            glm::vec2(glm::dot(relative, glm::vec3(site->right)), glm::dot(relative, glm::vec3(site->forward)));
        check(glm::length(uv - glm::vec2(2.82f, 6.4f)) < .0001f, "paving stays fixed in camera space");
        const auto edge = site->centre + site->right * 12.0;
        check(site->stone_scale(target) == 0 && std::abs(site->stone_scale(edge) - .5) < .001 &&
              site->stone_scale(edge + site->right * 2.0) == 1, "stone clearance fades across apron edge");
        sim.enter(cam.pos - up * Sim::EYES, cam.forward());
        for (int frame = 0; frame < 60; ++frame) {
            actors.update(cam.pos, frame / 60., 1 / 60.);
            sim.surroundings(site->parts, actors.bodies());
            sim.advance(1 / 60.);
        }
        const auto& wall = site->parts.front();
        const auto direction = wall.rot * dvec3(1,0,0);
        check(sim.ray(wall.pos - direction*3., wall.pos + direction*3.) < .4, "visible wall blocks movement");
        check(actors.bodies().size() == 2, "one pair at the current site");
        const auto& worker = actors.bodies().front();
        const auto middle = worker.feet + worker.up * .9;
        check(sim.ray(middle - direction, middle + direction) < .5, "resident capsule in world coordinates");
        Person visitor = worker;
        const auto along = glm::normalize(glm::cross(up, direction));
        visitor.eyes += along * 1.5;
        visitor.rot = glm::quatLookAt(-along, up);
        const auto* who = actors.facing(visitor);
        check(who != nullptr, "talk in reach");
        visitor.rot = glm::quatLookAt(along, up);
        check(!actors.facing(visitor), "turning away clears prompt");
        const std::string answer = actors.talk(*who);
        check(!answer.empty(), "resident replies");
        Residents loaded(world, spots, dir.string());
        check((!actors.objective() && !loaded.objective()) ||
              (actors.objective() && loaded.objective() && std::string(loaded.objective()) == actors.objective()),
              "dispatch stage survives relaunch");
        if (n == 6) check(actors.objective() && std::string(actors.objective()).find("receipt") != std::string::npos, "grower signs receipt");
        sim.surroundings({}, {});
        check(sim.ray(middle - direction, middle + direction) == 1, "unload resident colliders");
    }
    check(!actors.objective(), "complete the delivery");
    fs::remove(dir / "dispatch.txt");
    fs::remove(dir);
}
