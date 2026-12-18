#include "passage_trial.h"
#include "travel.h"
#include <cstdio>

int main(int argc,char** argv) {
    if (argc!=2) return 1;
    World w;
    auto& b=w.bodies[0];
    auto c=places(w)[9].cam;
    auto old=b.height(glm::normalize(c.pos-b.pos));
    auto passage=PassageTrial::excavate(b,c);
    auto [centre,f,up,rot]=passage;
    if (std::abs(old-b.height(up)-5.7)>.001) return 5;
    Sim sim(w);
    auto proxy=load_proxy(argv[1]);
    if (!proxy || proxy->movable) return 2;
    if (proxy_ray(*proxy,{0,1.6,14},{0,0,-28})<=1 ||
        proxy_ray(*proxy,{0,1,0},{0,6,0})>=1 ||
        proxy_ray(*proxy,{0,1,0},{6,0,0})>=1) return 3;
    sim.fixed({{proxy,centre,rot}});
    auto start=centre-f*36.;
    sim.enter(start-b.altitude(start)*up,f);
    sim.want({.move={0,1}});
    bool below=false;
    for(int i=0;i<3200;++i) {
        sim.step();
        auto p=sim.person_now();
        double z=glm::dot(p.feet-centre,f);
        if (std::abs(z)<.08 && !below) {
            double roof=sim.ray(p.eyes,p.eyes+up*6.);
            double top=sim.ray(centre+up*9.,centre+up*3.);
            printf("ceiling above eyes %.3f, roof above floor %.3f\n",roof*6,9.-top*6);
            if (roof>=1 || top>=1 || roof*6<.25 || b.altitude(p.feet)>.20) return 6;
            below=true;
        }
    }
    double travel=glm::dot(sim.person_now().feet-centre,f);
    printf("exit %.3f m beyond centre\n",travel);
    return below && travel>36 && !sim.stats.rescued ? 0 : 4;
}
