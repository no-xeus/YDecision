#include "ecology.h"
#include "vegetation.h"
#include "landing_trial.h"
#include <sstream>
#include <cstdio>

int main(int argc,char** argv) {
    if (argc!=3) return 1;
    auto text=craft::json::read_file(argv[1]);
    if (!text) return 2;
    World world;
    auto& b=world.bodies.front();
    auto places0=places(world);
    auto settings=survey::recipe(b,{},*text);
    if (!settings.region) return 3;
    auto& area=*settings.region;
    auto d=area.camera.up;
    if (std::abs(b.geology->offset(d*b.radius)-1.25)>.10) return 4;
    Ecology state(b.radius);
    state.weather.emplace(b);
    if (state.weather->water(d,0).depth>0) return 5;
    state.civilisation.found(*state.weather,places0[6].cam.pos-b.pos);
    {
        LandingTrial flight(world,area,argv[2]);
        for (int i=0;i<120*40 && !flight.landed();++i) flight.step();
        for (int i=0;i<360;++i) flight.step();
        auto ship=flight.sim.ship_now();
        auto& stats=flight.sim.stats;
        printf("contact at step %d, %d legs, speed %.6f m/s, %d rescues, %zu tiles in %.3f ms, waits %d\n",
               flight.first_contact,ship.legs,glm::length(ship.vel),stats.rescued,stats.built,stats.collision_ms,stats.waited);
        if (!flight.landed() || glm::length(ship.vel)>.1) return 6;
    }
    Vegetation forest(world,&state);
    auto atGrade=b.pos+d*(b.radius+b.height(d));
    if (!forest.near(atGrade,16).empty()) return 12;
    auto outside=forest.near(atGrade,50);
    if (outside.empty() || !state.edits().empty()) return 13;
    for (auto& tree:outside)
        if (b.geology->clearings.back().contains(tree.root+.15*tree.up-b.pos)) return 14;
    auto ground=b.height(d);
    if (!state.apply({1,0,Ecology::Action::Crash,d})) return 7;
    b.scars=state.scars();
    double depth=ground-b.height(d);
    std::stringstream save;
    state.save(save);
    World fresh;
    auto& other=fresh.bodies.front();
    survey::recipe(other,{},*text);
    Ecology restored(other.radius);
    restored.weather.emplace(other);
    restored.civilisation.found(*restored.weather,places0[6].cam.pos-other.pos);
    if (!restored.load(save)) return 8;
    other.scars=restored.scars();
    if (depth<=0 || other.height(d)!=b.height(d)) return 9;
    Sim walker(fresh);
    auto at=other.pos+d*(other.radius+other.height(d));
    for (auto p:{at,places0[8].cam.pos,at}) {
        walker.enter(p,area.camera.forward);
        for (int i=0;i<120;++i) walker.step();
        if (!walker.person_now().on_ground || walker.stats.rescued) return 10;
    }
    double miss=other.altitude(walker.person_now().feet);
    printf("reloaded crash depth %.4f m, contact after return %.5f m above continuous grade\n",depth,miss);
    return std::abs(miss)<.10 ? 0 : 11;
}
