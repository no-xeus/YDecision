#include "geology.h"
#include "terrain.h"
#include "travel.h"
#include <cstdio>

int main() {
    World world;
    auto& b=world.bodies.front();
    auto sites=places(world);
    auto field=std::make_shared<Geology>();
    for (int site:{8,9}) {
        auto c=sites[site].cam;
        field->add(b,{c.pos-b.pos,c.forward(),25,.15,Geology::Profile::Soil,83,12});
    }
    b.geology=field;
    Sim sim(world);
    double worst=0;
    int hits=0;
    for (int site:{8,9,8}) {
        auto c=sites[site].cam;
        auto up=glm::normalize(c.pos-b.pos);
        auto key=terrain::under(0,up,terrain::max_level(b));
        auto mesh=terrain::build(b,key);
        sim.enter(c.pos-b.altitude(c.pos)*up,c.forward());
        for(int i=0;i<30;++i) sim.step();
        constexpr int W=terrain::N+1;
        for (int j=1;j<W-1;j+=4) for (int i=1;i<W-1;i+=4) {
            int a=j*W+i;
            auto at=[&](int index){return glm::dvec3(mesh.verts[index].pos);};
            auto q=b.pos+(mesh.centre+(at(a)+at(a+1)+at(a+W+1))/3.);
            auto fraction=sim.ray(q+up*2.,q-up*2.);
            if (fraction>=1.) return 2;
            worst=std::max(worst,std::abs(4*fraction-2));
            ++hits;
        }
    }
    printf("{\"ray_hits\":%d,\"max_m\":%.9f,\"tiles\":%zu,\"mean_build_ms\":%.4f,\"waits\":%d}\n",
        hits,worst,sim.stats.built,sim.stats.collision_ms/std::max<size_t>(1,sim.stats.built),sim.stats.waited);
    return worst<.002 && hits==768 ? 0 : 1;
}
