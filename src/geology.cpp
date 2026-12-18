#include "geology.h"
#include "world.h"
#include "noise.h"
#include <cmath>
#include <stdexcept>

using glm::dvec3;

static double shape(Geology::Profile profile,double x,double y,uint32_t seed) {
    using P=Geology::Profile;
    if (profile==P::Sculpt) return 1;
    auto grain=[&](double k){return noise(dvec3(x*k,y*k,.31),seed);};
    double warp=grain(3)*.10+grain(11)*.023;
    double wall=std::abs(x+warp);
    double detail=.07*grain(9)+.035*grain(23)+.014*grain(48);
    switch (profile) {
    case P::Glacial: {
        double u=glm::smoothstep(.07,.46,wall);
        double crest=1-glm::smoothstep(.0,.32,std::abs(wall-.44));
        return u*(.7+.3*crest+detail*2)+detail*.18;
    }
    case P::Gorge: {
        double rock=glm::smoothstep(.11,.18,wall);
        return rock*(.83+detail)+.09*glm::smoothstep(.04,.13,wall)-.08*(1-rock);
    }
    case P::Dune: {
        double phase=27*(y+.17*x+warp*.9)+grain(2);
        return .43*std::sin(phase)+.12*std::sin(2*phase+.3)+detail;
    }
    case P::Shelf: return glm::smoothstep(.12,.25,x+warp)*(.84+detail);
    case P::Drift: return .5+.4*grain(5)+detail;
    default: throw std::invalid_argument("geology profile");
    }
}

void Geology::add(const Body& base,Stamp s) {
    auto up=glm::normalize(s.centre), right=glm::normalize(glm::cross(s.along,up));
    if (!(std::abs(glm::length(right)-1)<1e-8 && s.radius>=1 && s.radius<=base.radius*.1 &&
          std::abs(s.height)<=std::min(s.radius,500.) && tiles.size()<64))
        throw std::invalid_argument("geology stamp");
    Tile t{up*base.radius,right,glm::cross(up,right),s.radius,{}};
    t.grid.reserve((N+1)*(N+1));
    for (int j=0;j<=N;++j) for (int i=0;i<=N;++i) {
        double x=2.*i/N-1,y=2.*j/N-1;
        double fade=1-glm::smoothstep(.60,1.,x*x+y*y);
        t.grid.push_back(float(s.height*fade*shape(s.profile,x,y,s.seed)));
    }
    tiles.push_back(std::move(t));
}

double Geology::offset(dvec3 p) const {
    double sum=0;
    for (auto& t:tiles) {
        auto q=p-t.origin;
        if (glm::dot(q,q)>1.1*t.radius*t.radius) continue;
        auto coord=[&](dvec3 axis){return .5*N*(1+glm::dot(q,axis)/t.radius);};
        double x=coord(t.right),y=coord(t.forward);
        if (x<0 || y<0 || x>=N || y>=N) continue;
        int i=int(x),j=int(y);
        auto row=[&](int k){
            auto a=k*(N+1)+i;
            return glm::mix(double(t.grid[a]),double(t.grid[a+1]),x-i);
        };
        sum+=glm::mix(row(j),row(j+1),y-j);
    }
    return sum;
}
