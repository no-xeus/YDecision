#include "sites.h"

using glm::dvec3;
using glm::vec3;

void call_at_site(Sim& sim, const World& world, const Camera& cam, const Site* site) {
    if (!site || site->surface != Site::Surface::Rail || glm::length(cam.pos-site->centre) > 110) {
        call_ship(sim, world, cam, site ? 34 : 20);
        return;
    }
    if (sim.has_ship()) sim.move_ship(site->pad(), site->forward);
    else sim.put_ship(site->pad(), site->forward);
}

void build_farm(Site& site, const Body& ground) {
    const auto up = glm::normalize(site.centre-ground.pos);
    const auto origin = site.centre-up*ground.altitude(site.centre);
    const auto rot = glm::quatLookAt(site.forward,up);
    const vec3 iron(.055,.078,.085), zinc(.26,.31,.32), clay(.47,.116,.048), wood(.32,.155,.066),
               lime(.68,.57,.39), teal(.043,.21,.19), amber(.94,.46,.05), glow(1,.75,.38), pane(.032,.1,.14);
    auto at = [&](double x,double y,double z) -> dvec3 { return origin+x*site.right+y*up+z*site.forward; };
    auto soil = [&](double x,double z) { return -ground.altitude(at(x,0,z)); };
    auto box = [&](double x,double y,double z,double w,double h,double d,vec3 color,Thing::Kind kind=Thing::Plain) -> Thing& {
        return site.parts.emplace_back(Thing{kind,uint32_t(site.parts.size()+1),at(x,y,z),rot,vec3(w,h,d)*.5f,color,0});
    };
    auto post = [&](double x,double z,double top,double width,vec3 color) {
        double bottom=soil(x,z)-.45;
        box(x,(top+bottom)/2,z,width,top-bottom,width,color);
    };
    // A pitched slab meets both endpoints at its upper face. Local -Z points down the lane.
    auto ramp = [&](double x,double z,double low,double end,double high,double width,vec3 color) {
        double angle=std::atan2(high-low,end-z);
        auto& slab=box(x,(low+high)/2,(z+end)/2,width,.32,std::hypot(end-z,high-low),color);
        slab.rot=rot*glm::angleAxis(angle,dvec3(1,0,0));
        slab.pos-=slab.rot*dvec3(0,.16,0);
    };

    // The veranda and service apron face the fields. Both entries are open.
    for (bool home : {true,false}) {
        double x=home ? -20 : 20, y=home ? 1.82 : 2.64, h=home ? 3.3 : 5.2;
        double w=home ? 10 : 13, door=home ? 2 : 6;
        vec3 wall=home ? lime : teal, trim=home ? wood : iron;
        box(x,y-1.6,9,w,3.2,12,zinc);
        ramp(x,-4,soil(x,-4)-.15,3,y,home ? 3 : 7,zinc);
        box(x,y+h/2,14.9,w,h,.2,wall);
        for (int s : {-1,1}) {
            box(x+s*(w/2-.1),y+h/2,10,.2,h,10,wall);
            box(x+s*(door+w)/4,y+h/2,5,(w-door)/2,h,.21,wall);
            box(x+s*(door/2+.08),y+h/2,4.82,.16,h,.21,trim);
            box(x+s*(w/2-.2),y+h/2,3.2,.19,h,.19,trim);
            for (int j=0;j<=5;++j)
                box(x+s*w/2,y+h/2,5+2*j,.16,h,.16,trim);
            if (home) {
                double a=x+s*3;
                box(a,y+1.68,4.86,2.52,1.42,.09,pane);
                for (int j=-2;j<=2;++j) box(a+j*.61,y+1.68,4.79,.052,1.46,.06,wood);
                box(a,y+.91,4.71,2.75,.12,.43,wood);
                box(a,y+.77,4.55,2.1,.33,.32,clay,Thing::Box);
                box(a,y+1.03,4.55,2,.22,.29,vec3(.14,.28,.048));
                // Two standing-seam roof planes and a matching rib at each rafter.
                auto roof=[&](double z,double lift,double depth,vec3 c) {
                    box(x+s*2.7,y+h+1.02+lift,z,5.98,.16,depth,c).rot=
                        rot*glm::angleAxis(-s*.407,dvec3(0,0,1));
                };
                roof(9,0,13,clay);
                for (int j=0;j<=16;++j) roof(2.6+j*.8,.083,.05,wood);
                for (int j=0;j<10;++j)
                    box(x,y+h+.11+j*.22,s<0?5:14.9,10-j*1.04,.22,.18,wood);
            } else {
                box(x+s*4.85,y+3.86,4.85,2.73,.94,.13,pane);
                for (int j=-2;j<=2;++j) box(x+s*4.85+j*.54,y+3.86,4.75,.054,1,.08,iron);
                box(x+s*3.25,y+.46,4.6,.34,.92,.35,amber);
                box(x+s*3.25,y+.61,4.6,.36,.19,.37,iron);
                box(x+s*4.9,y+1.04,10,1.4,2.08,6,zinc,Thing::Box);
                for (int j=0;j<5;++j) box(x+s*4.16,y+1.1,7.6+j*1.2,.12,1.84,1.1,teal,Thing::Box);
                box(x+s*2.48,y+.11,10,.46,.22,6,amber);
            }
        }
        box(x,y+h-.36,5,door,.72,.24,trim);
        box(x,y+h-.23,4.65,door*.81,.095,.15,glow,Thing::Lamp);
        // Worktop, drawers, stacked bins and lights inside.
        box(x,y+.93,13.8,w-1,.14,1.36,trim);
        for (int j=-1;j<=1;++j) {
            box(x+j*3,y+.43,13.8,1.5,.86,1.24,wall,Thing::Box);
            for (int k=0;k<3;++k) box(x+j*3,y+.2+k*.24,13.14,.65,.045,.09,trim);
            box(x+j*2.6,y+1.21,13.8,.85,.42,.71,j?clay:iron,Thing::Box);
            box(x,y+h-.11,7+j*2,2,.09,.22,glow,Thing::Lamp);
        }
        if (home) {
            box(x,y+h,9,10.6,.18,12.5,wood);
            box(x+3,y+3.3,12,.83,6.6,.83,zinc,Thing::Box);
            box(x+3,y+6.6,12,1,.18,1,iron);
            box(x-3,y+.35,10,2.3,.7,3.6,wood);
            box(x-3,y+.81,10,2.24,.23,3.55,teal);
            box(x-3,y+1,11.3,1.65,.18,.7,lime);
            box(x+2.7,y+.81,9,2.6,.13,1.62,wood);
            for (int s : {-1,1}) for (int t : {-1,1}) box(x+2.7+s,y+.38,9+t*.6,.12,.76,.12,wood);
        } else {
            box(x,y+h,9,14,.32,13,iron);
            for (int j=-3;j<=3;++j) {
                box(x+j*1.9,y+h+.21,9,1.81,.12,12,pane,Thing::Box);
                box(x+j*1.9,y+h-.37,2.55,1.87,.48,.18,j%2?amber:iron);
            }
            box(x,y+4.33,10,12.8,.41,.61,amber);
            box(x+1,y+3.88,10,1.12,.52,.9,iron,Thing::Box);
        }
    }
    // Two rising roads join across the low end of the valley.
    constexpr double deck=6.5;
    for (int s : {-1,1}) {
        double x=s*34.;
        double low=soil(x,-29)-.5;
        ramp(x,-29,low,0,deck,6,iron);
        for (int t : {-1,1}) {
            double a=x+t*2.88;
            ramp(a,-29,low+.28,0,deck+.28,.24,zinc);
            ramp(a,-29,low+1.05,0,deck+1.05,.12,lime);
            for (int j=1;j<=7;++j)
                box(a,deck-(deck-low)*j/8+.53,-29.*j/8,.13,1.05,.13,zinc);
        }
        box(x,deck-.25,26,6,.5,52,iron);
        for (int j=0;j<13;++j) box(x,deck+.012,2+j*4,.12,.024,2,lime);
        for (int t : {-1,1}) {
            double a=x+t*2.88, length=s==t?58:52;
            box(a,deck+.14,length/2,.24,.28,length,zinc);
            box(a,deck+.97,length/2,.12,.15,length,lime);
            for (int j=0;j<=length;j+=4) box(a,deck+.53,j,.13,1.05,.13,zinc);
            for (int j=0;j<6;++j) {
                double z=j*10.;
                post(x+t*1.72,z,deck-.5,.72,zinc);
                box(x+t*1.72,deck-1.42,z,.76,.26,.76,amber);
            }
        }
        for (int j=0;j<6;++j) box(x,deck-.72,j*10,5.9,.45,1.18,zinc);
        double z=55+s*2.88, length=s>0?74:62;
        box(0,deck+.14,z,length,.28,.24,zinc);
        box(0,deck+.97,z,length,.15,.12,lime);
        for (int j=-int(length/2);j<=length/2;j+=4) box(j,deck+.53,z,.13,1.05,.13,zinc);
        for (int j=-3;j<=3;++j) post(j*10,55+s*1.8,deck-.5,.81,zinc);
    }
    box(0,deck-.25,55,74,.5,6,iron);
    for (int j=-7;j<=7;++j) box(j*4,deck+.012,55,2,.024,.12,lime);

    // Perimeter beacons leave the stern approach open.
    for (int j=0;j<16;++j) {
        double x=-9+12*std::cos(j*glm::pi<double>()/8), z=32+12*std::sin(j*glm::pi<double>()/8);
        if (z<24 && std::abs(x+9)<5) continue;
        double y=soil(x,z);
        box(x,y,z,.42,.71,.42,iron);
        box(x,y+.43,z,.34,.15,.34,glow,Thing::Lamp);
    }
    site.towerBegin = site.parts.size();
    // Grain towers with faceted skins, cap rings and a shared conveyor.
    for (int i=0;i<3;++i) {
        double x=-26+i*5., y=soil(x,21), h=i==1?11:8;
        for (int k=0;k<8;++k) {
            auto q=rot*glm::angleAxis(k*glm::pi<double>()/8,dvec3(0,1,0));
            box(x,y+h/2-1,21,4,h+2,.79,zinc).rot=q;
            for (double v : {2.,h-.6,h+.08}) box(x,y+v,21,4.14,.18,.82,v==2?clay:iron).rot=q;
        }
        box(x,y+h+.32,21,2.1,.6,2.1,iron,Thing::Box);
        box(x,(y+h+14)/2,21,.57,14-y-h,.57,clay);
    }
    box(-21,14,21,11,.51,.73,iron);
    site.towerEnd = site.parts.size();
    // Each two-metre patch carries local slopes and a canopy height.
    auto field=[&](int left,int start,int width,int depth,bool ripe) {
        for (int x=left+1;x<left+width;x+=2) for (int z=start+1;z<start+depth;z+=2) {
            vec3 slope((soil(x+1,z)-soil(x-1,z))*.5,ripe?1.27:.86,(soil(x,z-1)-soil(x,z+1))*.5);
            site.crops.push_back({Thing::Crop,uint32_t(site.crops.size()+1),at(x,soil(x,z),z),rot,slope,
                                  ripe?vec3(.54,.36,.078):vec3(.15,.32,.045),0});
        }
        for (int x=left;x<=left+width;x+=4) for (int z : {start,start+depth}) {
            double y=soil(x,z);
            post(x,z,y+1.12,.096,wood);
            box(x,y+1.14,z,.17,.1,.17,zinc);
        }
    };
    field(-29,-22,14,14,true);
    field(13,-22,16,14,false);
    field(6,19,22,12,true);
    field(6,34,22,14,false);
    field(-29,26,6,20,false);
    field(-45,-16,6,64,true);
    field(39,-16,6,64,false);
    // Short, irregular grasses along the verges, leaving the ramps clear.
    for (int i=0;i<480;++i) {
        double x=std::sin(i*17.27)*31, z=std::cos(i*13.97)*26+11;
        if (std::abs(z+5)<2 || (std::abs(x)<12 && z>-4) ||
            (z>0 && z<17 && std::abs(x)<28) || (z<0 && std::abs(std::abs(x)-20)<4) ||
            (z>18 && x>5) || (z< -8 && std::abs(x)>13) || std::hypot(x+9,z-32)<14) continue;
        vec3 slope((soil(x+1,z)-soil(x-1,z))*.5,.34+.14*std::sin(i*9.),(soil(x,z-1)-soil(x,z+1))*.5);
        site.crops.push_back({Thing::Crop,uint32_t(site.crops.size()+1),at(x,soil(x,z),z),rot,slope,
                              vec3(.16,.18,.043),0});
    }
}
