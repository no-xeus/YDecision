#include "travel.h"
#include <cstdio>

int main(int argc,char** argv) {
    if (argc!=2) return 1;
    World w;
    Sim sim(w);
    const auto& b=w.bodies[0];
    auto c=places(w)[9].cam;
    auto up=glm::normalize(c.pos-b.pos);
    auto f=glm::normalize(c.forward()-up*glm::dot(c.forward(),up));
    auto centre=c.pos-b.altitude(c.pos)*up;
    auto proxy=load_proxy(argv[1]);
    if (!proxy || proxy->movable) return 2;
    if (proxy_ray(*proxy,{0,1.6,14},{0,0,-28})<=1 ||
        proxy_ray(*proxy,{0,1,0},{0,6,0})>=1 ||
        proxy_ray(*proxy,{0,1,0},{6,0,0})>=1) return 3;
    sim.fixed({{proxy,centre,glm::quatLookAt(f,up)}});
    auto start=centre-f*14.;
    sim.enter(start-b.altitude(start)*up,f);
    sim.want({.move={0,1}});
    for(int i=0;i<1200;++i) sim.step();
    double travel=glm::dot(sim.person_now().feet-centre,f);
    printf("exit %.3f m beyond centre\n",travel);
    return travel>12 ? 0 : 4;
}
