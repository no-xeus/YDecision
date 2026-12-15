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
        const auto edge = site->centre + site->right * (n == 6 ? 47.5 : 12.0);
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
        if (n == 6) check(actors.pumpDelivered() && loaded.pumpDelivered(), "pump outcome persists");
        if (n == 6) check(actors.objective() && std::string(actors.objective()).find("receipt") != std::string::npos, "grower signs receipt");
        sim.surroundings({}, {});
        check(sim.ray(middle - direction, middle + direction) == 1, "unload resident colliders");
    }
    check(!actors.objective(), "complete the delivery");
    const Site& farm = *local_site(sites,spots[6].cam.pos);
    const auto& ground = world.nearest(farm.centre);
    const auto up = glm::normalize(farm.centre-ground.pos);
    const auto base = farm.centre-up*ground.altitude(farm.centre);
    printf("farm %zu solids, %zu crop patches\n",farm.parts.size(),farm.crops.size());
    check(farm.parts.size()+farm.crops.size()<1900 && !farm.crops.empty(), "farm leaves room for effects");
    auto walk = [&](double x,double start,double finish,double height) {
        const auto p = base+farm.right*x+farm.forward*start;
        sim.enter(p+up*(.15-ground.altitude(p)),farm.forward);
        sim.surroundings(farm.parts,{});
        sim.want({.move={0,1}});
        for (int i=0;i<1200 && farm.local(sim.person().feet).y<finish;++i) sim.advance(1./60);
        sim.want({});
        const auto feet=sim.person().feet;
        printf("walk %.1f reached %.2f at %.2f\n",x,farm.local(feet).y,glm::dot(feet-base,up));
        check(farm.local(feet).y>=finish && std::abs(glm::dot(feet-base,up)-height)<.12,
              "walk from soil up ramp onto floor");
    };
    walk(-20,-6,9,1.82);
    walk(20,-6,9,2.64);
    walk(-34,-31,5,6.5);
    walk(34,-31,5,6.5);
    call_at_site(sim,world,spots[6].cam,&farm);
    for (int i=0;i<180;++i) sim.advance(1./60);
    check(glm::length(farm.local(sim.ship_now().pos)-glm::dvec2(-9,32))<1 &&
          glm::length(sim.ship_now().vel)<.25, "ship settles on farm pad");
    fs::remove(dir / "dispatch.txt");
    fs::remove(dir);
}
