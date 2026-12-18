#include "rivers.h"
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
    case P::Strata: {
        // Resistant beds intersect both walls at the same dipping horizons.
        // Narrow, branching notches follow the strike down to a talus apron.
        double fork=ridged(dvec3(wall*4,y*13+2*warp,.7),4,seed+17);
        double run=wall-.068*fork+.024*grain(6);
        double apron=glm::smoothstep(.055,.185,run);
        double cliff=glm::smoothstep(.15,.295,run);
        double crest=1-glm::smoothstep(.32,.68,run);
        double h=.13*apron+.72*cliff+.13*crest*cliff;
        double dip=.082*y-.046*x+.038*grain(3);
        double z=h+dip;
        // Variable thickness, softer beds erode into benches between risers.
        double beds=0;
        for (double contact : {.17,.27,.43,.50,.67,.87,.94})
            beds+=glm::smoothstep(contact-.025,contact+.025,z)/7;
        return h+.55*(beds-z)*apron+detail*(.12+.66*apron);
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
    case P::Cut: {
        double ramp=1-glm::smoothstep(.26,.79,std::abs(y));
        double wall=1-glm::smoothstep(.062,.107,std::abs(x)+warp*.018);
        return ramp*wall;
    }
    case P::Soil: return .61*grain(12)+.26*grain(29)-.42*glm::smoothstep(.21,.57,grain(7));
    case P::Drift: return .5+.4*grain(5)+detail;
    default: throw std::invalid_argument("geology profile");
    }
}

// Closed patch transport. Each interior sample sends water and a bounded
// sediment load to its steepest lower neighbour. Incoming material settles
// before the next rainfall. Talus above the repose slope slumps separately.
static void erode(std::vector<double>& h,int n,double pitch,unsigned steps) {
    std::vector<double> next(h), flow(h.size()),rain(h.size());
    auto inside=[&](int i){
        double x=2.*(i%n)/(n-1)-1,y=2.*(i/n)/(n-1)-1;
        return x*x+y*y<.94;
    };
    for (unsigned k=0;k<steps;++k) {
        next=h;
        std::fill(rain.begin(),rain.end(),1.);
        for (int i=n+1;i<int(h.size())-n-1;++i) {
            if (!inside(i)) continue;
            int dest=i;
            for (int j : {i-1,i+1,i-n,i+n})
                if (inside(j) && h[j]<h[dest]) dest=j;
            if (i==dest) continue;
            double drop=h[i]-h[dest];
            double water=1+.8*flow[i];
            rain[dest]+=water;
            double load=.012*std::sqrt(water)*std::min(drop,pitch);
            double slide=.09*std::max(0.,drop-.72*pitch);
            double moved=std::min(.15*drop,slide+load);
            next[i]-=moved;
            next[dest]+=moved;
        }
        h.swap(next);
        flow.swap(rain);
    }

}

void Geology::add(const Body& base,Stamp s) {
    auto up=glm::normalize(s.centre), right=glm::normalize(glm::cross(s.along,up));
    if (!(std::abs(glm::length(right)-1)<1e-8 && s.radius>=1 && s.radius<=base.radius*.1 &&
          std::abs(s.height)<=std::min(s.radius,500.) && s.erosion<=128 && tiles.size()<limit))
        throw std::invalid_argument("geology stamp");
    Tile t{up*base.radius,right,glm::cross(up,right),s.radius,{}};
    const bool watershed=s.profile==Profile::Watershed;
    if (watershed && (s.height<=0 || !s.erosion || base.kind!=Kind::Planet))
        throw std::invalid_argument("watershed depth or steps");
    std::vector<double> surface;
    surface.reserve((N+1)*(N+1));
    for (int j=0;j<=N;++j) for (int i=0;i<=N;++i) {
        double x=2.*i/N-1,y=2.*j/N-1;
        if (watershed) {
            // Route on the actual inherited grade. Never bake transient P7
            // damage or a previously published recipe into the new field.
            dvec3 p=base.radius*glm::normalize(t.origin+s.radius*(x*t.right+y*t.forward));
            surface.push_back(planet::height(p)+offset(p));
            continue;
        }
        double fade=1-glm::smoothstep(.60,1.,x*x+y*y);
        double elevation=shape(s.profile,x,y,s.seed);
        if (s.profile==Profile::Gorge && base.rivers) {
            auto dir=glm::normalize(t.origin+s.radius*(x*t.right+y*t.forward));
            double bank=base.rivers->distance(dir);
            double above=glm::smoothstep(8.,48.,bank);
            double terrace=glm::smoothstep(17.,29.,bank+6*noise(dvec3(x,y,.4)*6.,s.seed));
            elevation=.52*above+.38*terrace+.10*above*noise(dvec3(x,y,.2)*25.,s.seed)
                      -.04*(1-glm::smoothstep(-10.,4.,bank));
        }
        surface.push_back(float(s.height*fade*elevation));
    }
    if (watershed) {
        auto before=surface;
        erode(surface,N+1,2*s.radius/N,s.erosion);
        double peak=s.height;
        for (size_t i=0;i<surface.size();++i) {
            surface[i]-=before[i];
            peak=std::max(peak,std::abs(surface[i]));
        }
        // One scale for all fluxes preserves mass under the author's limit.
        for (auto& delta:surface) delta*=s.height/peak;
    } else if (s.erosion) erode(surface,N+1,2*s.radius/N,s.erosion);
    t.grid.assign(surface.begin(),surface.end());
    // Dune phase must not bury an existing survey point. Restore its
    // datum after transport, with a continuous fade to the tile perimeter.
    if (s.profile==Profile::Dune) {
        float datum=t.grid[t.grid.size()/2];
        for (int j=0;j<=N;++j) for (int i=0;i<=N;++i) {
            double x=2.*i/N-1,y=2.*j/N-1;
            t.grid[j*(N+1)+i]-=datum*float(1-glm::smoothstep(.6,1.,x*x+y*y));
        }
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
