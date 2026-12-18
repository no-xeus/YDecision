#pragma once
#include "geometry_recipe.h"

// Terminal descent runs the existing seated flight controller at 120 Hz.
// The approach starts above the recipe's camera point, in the same frame.
struct LandingTrial {
    Sim sim;
    ShipState start;
    unsigned steps=0;
    int first_contact=-1;
    bool impact=false;

    LandingTrial(const World& world,const survey::Region& region,const std::string& assets)
        :sim(world) {
        const auto& b=world.bodies.front();
        std::vector<Fixed> solid;
        for (const auto& rock:region.formations) {
            auto proxy=load_proxy(assets+"/"+rock.mesh+".yda");
            if (!proxy || proxy->movable) throw std::runtime_error("missing fixed formation "+rock.mesh);
            solid.push_back({proxy,rock.position(b),rock.rotation()});
        }
        sim.fixed(solid);
        sim.put_ship(b.pos+region.camera.up*b.radius,region.camera.forward,24.);
        sim.board();
        start=sim.ship_now();
    }

    void step() {
        sim.fly({.move={0,-1,0}});
        sim.step();
        ++steps;
        if (sim.ship_now().legs>0 && first_contact<0) first_contact=int(steps);
        if (sim.take_crash()) impact=true;
    }
    bool landed() {
        return first_contact>0 && sim.ship_now().legs>=3 && sim.computer().resting && !impact && !sim.stats.rescued;
    }
};
