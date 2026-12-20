// Exercise a benchmark replacement while workers are busy. No live world or gameplay.
#include "terrain.h"
#include "terrain_bake.h"
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <set>
using namespace std::chrono_literals;

int main(int argc, char** argv) try {
    using yd::terrain::Bake;
    if(argc!=3 && argc!=4) throw std::invalid_argument("expected terrain.ydt and capital_region.ydr [city.ydcity]");
    auto globe=std::make_shared<const Bake>(Bake::load(argv[1]));
    auto local=std::make_shared<const Bake>(argc==4?Bake::load_detailed(argv[1],argv[2],argv[3]):Bake::load_region(argv[1],argv[2]));
    World world(PlanetProfile::trial(globe->circumference_m()));
    world.bodies.resize(1);
    Body& b=world.bodies.front();
    b=b.with_benchmark_ground(globe);
    auto xyz=local->tile_direction(.5,.5);
    glm::dvec3 dir(xyz[0],xyz[1],xyz[2]);
    terrain::View v{b.pos+dir*(b.radius+local->height_m(dir.x,dir.y,dir.z)+2),{}};
    terrain::Streamer stream(world,terrain::SLOTS,4);
    size_t peak=0,checked=0,uploads=0;
    std::set<unsigned> old;
    auto advance=[&](bool keep,int frame) {
        auto batch=stream.collect(32);
        for (auto& [slot,m]:batch) {
            if(keep) old.insert(slot);
            else if(frame<5 && old.count(slot)) throw std::runtime_error("premature slot reuse");
            ++uploads;
            const int level=m.key.level;
            const double total=double(uint64_t(terrain::N)<<level);
            for(int j:{0,32,64}) for (int i:{0,32,64}) {
                double u=(2*(double(m.key.x)*terrain::N+i)-total)/total;
                double w=(2*(double(m.key.y)*terrain::N+j)-total)/total;
                double h=b.height(terrain::direction(m.key.face,u,w));
                if(float(h)!=m.verts[j*(terrain::N+1)+i].height) throw std::runtime_error("stale height");
                ++checked;
            }
        }
        auto draws=stream.select(v);
        if(!keep && frame==0 && !draws.empty()) throw std::runtime_error("stale resident mesh");
        size_t staged=stream.staging_count();
        if(staged>stream.staging_limit()) throw std::runtime_error("stage overflow");
        peak=std::max(peak,staged);
        return draws;
    };
    const auto start=std::chrono::steady_clock::now();
    auto deadline=[&](){if(std::chrono::steady_clock::now()-start>90s) throw std::runtime_error("stream timeout");};
    while(stream.resident()<48) {deadline();advance(true,0);std::this_thread::sleep_for(1ms);}
    std::this_thread::sleep_for(15ms);
    b=b.with_benchmark_ground(local);
    for(int frame=0;;++frame) {
        deadline();
        auto draws=advance(false,frame);
        if(!stream.missing()) {
            int finest=-1;
            for (auto& d:draws) finest=std::max(finest,int(d.key.level));
            if(finest!=terrain::max_level(b)) throw std::runtime_error("incomplete refinement");
            std::cout<<"finest "<<finest<<" resident "<<stream.resident()<<" uploads "<<uploads
                     <<" height checks "<<checked<<" peak staged "<<peak<<" limit "<<stream.staging_limit()<<"\n";
            break;
        }
        std::this_thread::sleep_for(1ms);
    }
} catch (const std::exception& e) { std::cerr<<e.what()<<"\n";return 1; }
