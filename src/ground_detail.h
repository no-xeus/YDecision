#pragma once
#include "terrain.h"
#include <algorithm>
#include <cmath>

namespace terrain {
// Reconstruct the supporting triangle from the finest face lattice.
// Input u,v are continuous face coordinates. No dependency on GPU tiles.
struct Footing {
    glm::dvec3 point;
    double up;
};

inline Footing footing(const Body& body, int face, double u, double v) {
    double side=double(uint64_t(N)<<max_level(body));
    auto cell=[&](double t){ return std::clamp(.5*(t+1)*side,0.,side); };
    double x=cell(u),y=cell(v);
    double i=std::min(side-1,std::floor(x)),j=std::min(side-1,std::floor(y));
    auto corner=[&](int a,int b){
        auto d=direction(face,2*(i+a)/side-1,2*(j+b)/side-1);
        return d*(body.radius+body.height(d));
    };
    x-=i;
    y-=j;
    const auto a=corner(0,0), diagonal=corner(1,1)-a;
    const auto edge=(x>=y ? corner(1,0) : corner(0,1))-a;
    auto p=a+std::min(x,y)*diagonal+std::abs(x-y)*edge;
    auto normal=glm::normalize(glm::cross(edge,diagonal));
    return {p,std::abs(glm::dot(normal,glm::normalize(p)))};
}

// Loose debris is progressively buried. Snow is the normalized regional
// cover used by terrain.frag, not a second water store or contact surface.
inline double exposed_radius(double radius,double snow) {
    return std::max(0.,radius-.10*std::clamp(snow,0.,1.));
}
}
