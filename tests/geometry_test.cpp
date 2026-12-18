#include "terrain.h"
#include <chrono>
#include <cstdio>
#include <stdexcept>
using namespace terrain;
using glm::dvec3;
void require(bool ok) {
    if (!ok) throw std::runtime_error("geometry invariant");
}

int main() {
    World world;
    auto b=world.bodies[0];
    auto level=max_level(b);
    double worst=0, chord=0;
    auto start=std::chrono::steady_clock::now();
    for (int face=0;face<6;++face) for (double t : {-.96,-.3,0.,.8}) {
        auto d=direction(face,t,.1);
        auto key=under(0,d,level);
        auto mesh=build(b,key);
        require(mesh.verts.size()==VERTS);
        for (int y=0;y<N;y+=4) for(int x=0;x<N;x+=4) {
            auto a=y*(N+1)+x;
            auto p=mesh.centre+dvec3(mesh.verts[a].pos);
            auto error=[&](dvec3 q){return std::abs(glm::length(q)-b.radius-b.height(glm::normalize(q)));};
            worst=std::max(worst,error(p));
            chord=std::max(chord,error(mesh.centre+.5*(dvec3(mesh.verts[a].pos)+dvec3(mesh.verts[a+N+2].pos))));
        }
    }
    printf("{\"level\":%d,\"pitch_m\":%.6f,\"vertex_m\":%.9f,\"midpoint_m\":%.9f,\"patch_probe_ms\":%.3f}\n",
           level,range(b,level)/DETAIL/N,worst,chord,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/24);
    require(worst<.00001 && chord<.2);
}
