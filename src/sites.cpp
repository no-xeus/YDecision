#include "sites.h"
#include <algorithm>

using glm::dvec3;
using glm::vec3;

const Site* local_site(const std::vector<Site>& sites, const dvec3& eye) {
    for (const Site& site : sites)
        if (glm::length(site.centre - eye) < (site.surface == Site::Surface::Rail ? 600 : 140)) return &site;
    return nullptr;
}

std::vector<Site> build_sites(const World& world, const std::vector<Place>& places) {
    std::vector<Site> result;
    for (size_t i : {3u, 5u, 6u, 7u}) {
        const auto& spot = places.at(i);
        const auto& cam = spot.cam;
        const Body& ground = world.nearest(cam.pos);
        const dvec3 up = glm::normalize(cam.pos - ground.pos), right = glm::normalize(glm::cross(cam.forward(), up));
        const dvec3 forward = glm::cross(up, right);
        const glm::dquat rot = glm::quatLookAt(forward, up);
        const auto surface = i == 3 ? Site::Surface::Yard : i == 5 ? Site::Surface::Lunar :
                             i == 6 ? Site::Surface::Rail : Site::Surface::Transit;
        Site& site = result.emplace_back(Site{spot.name, cam.pos, {}, surface, right, forward});
        const bool market = i == 6, housing = i == 7, moon = i == 5;
        const vec3 steel(.078,.106,.12), rubber(.026,.034,.039), cream(.58,.51,.41), glass(.023,.078,.099);
        const vec3 paint = moon ? vec3(.035,.081,.15) : market ? vec3(.35,.17,.073) : housing ? vec3(.08,.26,.25) : vec3(.53,.19,.04);
        const vec3 light = market ? vec3(1,.52,.19) : vec3(.65,.9,1);
        auto floor = [&](double x, double z) {
            const dvec3 p = cam.pos + right*x + forward*z;
            return p - up * ground.altitude(p);
        };
        auto box = [&](dvec3 base, double x, double y, double z, double w, double h, double d, vec3 color, Thing::Kind kind = Thing::Plain) {
            site.parts.push_back({kind, uint32_t(site.parts.size()+1), base + x*right + y*up + z*forward, rot,
                                  vec3(w,h,d)*.5f, color, 0});
        };
        // Open lane down the centre for the ship's ramp. Workshops sit on either side.
        for (int side : {-1,1}) {
            const dvec3 base = floor(7.7*side, 7);
            const double height = market ? 2.85 : housing ? 5.2 : 4.2;
            box(base,0,height*.5-.3,0,3.8,height+.6,6.6,moon ? cream : steel,Thing::Box);
            box(base,0,height,0,4.2,.23,7,paint);
            box(base,0,1.56,-3.36,3.45,1.08,.14,glass);
            box(base,0,2.25,-3.41,3.75,.12,.17,paint);
            for (double x : {-1.72,-.57,.57,1.72}) box(base,x,1.55,-3.46,.085,1.21,.1,cream);
            if (housing) {
                box(base,0,3.88,-3.36,3.5,1.25,.17,glass);
                box(base,0,3.13,-3.74,4.1,.16,1.2,cream);
                for (int j=-3;j<=3;++j) box(base,.53*j,3.88,-3.5,.09,1.4,.15,paint);
            }
            for (double z : {-3.2,3.2}) {
                box(base,-side*1.97,height*.5-.22,z,.23,height+.5,.25,paint);
                box(base,-side*2.08,1.8,z,.055,1.25,.12,light,Thing::Lamp);
            }
            box(base,-side*1.95,1.21,0,.2,2.6,2.55,rubber);
            for (int j=0;j<6;++j) box(base,-side*2.05,.24+.37*j,0,.08,.33,2.44,moon ? steel : paint,Thing::Box);
            box(base,-side*2.37,2.62,0,1.1,.12,3,cream);
            box(base,-side*2.5,2.54,0,.18,.05,2.35,light,Thing::Lamp);
            if (market) {
                for (int j=0;j<7;++j) box(base,-side*3.22,2.78,-2.8+.92*j,2.7,.065,.93,j%2 ? cream : paint);
                for (double z : {-3.2,3.2}) box(base,-side*4.48,1.23,z,.09,3.1,.09,steel);
            }
        }
        // Low service bench and stacked supply cases behind the stationary resident.
        const int side = moon ? 1 : -1;
        const dvec3 bench = floor(side*2.45,6.25);
        box(bench,0,.87,0,2.35,.105,.87,cream);
        for (double x : {-.97,.97}) box(bench,x,.32,0,.18,1.06,.7,steel);
        box(bench,.45,1.12,0,.73,.40,.56,paint,Thing::Box);
        box(bench,-.58,1.015,0,.72,.18,.61,rubber,Thing::Box);
        box(bench,-.58,1.115,0,.63,.03,.48,light,Thing::Lamp);
        for (int j=0;j<3;++j) box(bench,1.9*side,.36+.72*j,0,.89,.72,.84,j==1 ? paint : steel,Thing::Box);
        if (market) {
            build_farm(site, ground);
            // Remnant of the line behind the stalls, with short sleepers on local ground.
            for (int j=-10; j<=10; ++j) {
                const dvec3 track = floor(j,12);
                box(track,0,.035,0,.25,.13,2.52,steel);
                for (double offset : {-.78,.78}) box(track,0,.146,offset,1.01,.12,.12,cream);
            }
        }
        if (housing) {
            for (int j=0; j<3; ++j) {
                const dvec3 terrace = floor(-9.0+9*j, 13);
                box(terrace,0,2.7,0,7.7,6.6,4.1,cream,Thing::Box);
                for (int storey=0; storey<3; ++storey) {
                    box(terrace,0,1.15+1.92*storey,-2.14,7.1,1.14,.20,glass);
                    box(terrace,0,1.83+1.92*storey,-2.36,7.85,.13,.95,paint);
                    for (int panel=-3; panel<=3; ++panel)
                        box(terrace,panel*1.1,1.15+1.92*storey,-2.29,.125,1.24,.19,steel);
                }
            }
        }
        if (site.surface == Site::Surface::Yard) {
            // Daylight slots between the roof decks. Keep both ends open to the landing lane.
            const dvec3 bay = floor(0, 9.5);
            const vec3 zinc(.23,.275,.29), amber(.77,.325,.043);
            for (double z : {0., 4.5, 9.}) {
                for (double x : {-5.25, 5.25}) {
                    box(bay,x,3.8,z,.46,9.3,.65,steel);
                    box(bay,x,.6,z,.82,2.1,1.05,zinc,Thing::Box);
                    box(bay,x,1.4,z,.87,.23,1.09,amber);
                    box(bay,x,4.4,z-.35,.15,3.6,.07,light,Thing::Lamp);
                    box(bay,x*.83,6.53,z,.34,2.7,.45,zinc);
                    site.parts.back().rot = rot * glm::angleAxis(x < 0 ? -.74 : .74, dvec3(0,0,1));
                }
                for (double y : {7.25,8.48}) box(bay,0,y,z,11.4,.27,.54,steel);
                for (int j=0; j<10; ++j) {
                    box(bay,(j-4.5)*1.05,7.865,z,.15,1.55,.24,zinc);
                    site.parts.back().rot = rot * glm::angleAxis(j%2 ? .71 : -.71, dvec3(0,0,1));
                }
            }
            for (double x : {-4.45,0.,4.45}) box(bay,x,8.73,4.5,2.65,.21,10.5,steel);
            for (double x : {-3.08,-1.34,1.34,3.08}) box(bay,x,8.62,4.5,.13,.36,10.7,zinc);
            for (double x : {-5.13,5.13}) {
                box(bay,x,5.98,4.5,.61,.41,10.3,paint);
                box(bay,x,6.3,4.5,.25,.24,10.4,rubber);
                for (double z : {2.25,6.75}) {
                    box(bay,x,3.15,z,.22,6.58,4.48,steel,Thing::Box);
                    for (int j=0;j<5;++j) box(bay,x*.962,3.62,z+.86*(j-2),.2,4.43,.11,zinc);
                    box(bay,x*.965,1.23,z,.13,.36,4.4,paint);
                }
            }
            // Overhead travelling crane with a service cab and paired task lights.
            box(bay,0,6.55,3.1,10.8,.74,1.2,amber,Thing::Box);
            box(bay,0,6.02,3.1,10.1,.19,1.18,rubber);
            box(bay,-3.56,5.36,3.1,1.7,1.4,1.55,paint,Thing::Box);
            box(bay,-3.56,5.52,2.28,1.48,.67,.12,glass);
            for (double x : {-1.8,1.8}) box(bay,x,5.87,3.1,2.25,.13,.55,light,Thing::Lamp);
            // Stepped dispatch tower offset from the landing approach.
            const dvec3 tower = floor(10.2,16);
            box(tower,0,4.9,0,5.4,12.6,6.1,zinc,Thing::Box);
            box(tower,0,10.2,0,6.7,.6,7.4,steel);
            box(tower,0,11.7,0,6.04,2.5,6.5,glass);
            for (int j=-3;j<=3;++j) box(tower,j,11.7,-3.3,.12,2.6,.13,steel);
            box(tower,0,13,0,6.6,.44,7.15,cream);
            box(tower,0,13.43,0,4.3,.52,4.9,paint);
            for (int j=0;j<3;++j) {
                box(tower,1.42*j-1.42,14.4+.55*j,0,.12,2.3+1.1*j,.12,steel);
                box(tower,1.42*j-1.42,15.59+1.1*j,0,.23,.22,.23,vec3(1,.08,.02),Thing::Lamp);
            }
        }
        if (moon) {
            const dvec3 arch = floor(0,9.5);
            for (double x : {-5.1,5.1}) {
                box(arch,x,2.1,0,.35,5.45,.45,steel);
                box(arch,x,1.05,0,.39,.45,.5,paint);
            }
            box(arch,0,4.66,0,10.6,.47,.59,paint);
            box(arch,0,4.38,0,6,.1,.36,light,Thing::Lamp);
            for (int j=-4;j<=4;++j) box(arch,j,4.65,-.31,.64,.26,.05,steel);
        }
    }
    return result;
}

void Aftermath::update(const Body& body, const Site* here, dvec3 eye) {
    if (site == here && scars == body.scars && (!scars || glm::length(eye-focus)<64)) return;
    focus = eye;
    site = here;
    scars = body.scars;
    parts.clear();
    if (site) parts = site->parts;
    if (!scars) return;
    unsigned towers = 8;
    bool struck = false;
    // Bound the detailed solids, preserving every scar in terrain and history.
    std::vector<std::pair<double,size_t>> nearby;
    for (size_t i=0;i<scars->marks.size();++i) {
        auto& m=scars->marks[i];
        if (m.path) continue;
        auto up = glm::normalize(m.centre);
        auto p = body.pos + up*(body.radius+body.height(up));
        if (glm::length(p-eye)>800) continue;
        if (site && site->surface == Site::Surface::Rail && glm::length(p-site->centre)<85) {
            struck = true;
            towers = std::min(towers,m.stage);
        }
        // Keep authored pedestrian loops, ramps and pad accessible.
        if (site && site->stone_scale(p)<1) continue;
        nearby.emplace_back(glm::length(p-eye),i);
    }
    std::sort(nearby.begin(),nearby.end());
    if (nearby.size()>32) nearby.resize(32);
    for (auto [distance,index] : nearby) {
        auto& m=scars->marks[index];
        auto up=glm::normalize(m.centre);
        auto p=body.pos+up*(body.radius+body.height(up));
        auto right = glm::normalize(glm::cross(up,std::abs(up.y)<.9?dvec3(0,1,0):dvec3(1,0,0)));
        auto rot = glm::quatLookAt(glm::cross(up,right),up);
        auto box = [&](dvec3 offset,vec3 half,vec3 color,double tilt) {
            parts.push_back({Thing::Plain,uint32_t(parts.size()+1),p+rot*offset,
                rot*glm::angleAxis(tilt,dvec3(0,0,1)),half,color,0});
        };
        vec3 rust(.31,.091,.035), steel(.088,.103,.112);
        // Fractured frame, then salvage down to a buried keel.
        box({0,.03,0},{1.6,.19,.61},rust,.06);
        if (m.stage<6) {
            box({-1,.38,-1.3},{.62,.45,.51},steel,-.25);
            box({2,.31,1.3},{.78,.24,.47},rust,.18);
        }
        if (m.wreck && m.stage<7) {
            box({0,.69,0},{3.3,.57,1.13},steel,.17);
            box({1.7,1.43,0},{1.14,.42,.98},m.stage<4?vec3(.69,.38,.09):rust,.17);
            box({-2.6,1.18,0},{.4,1.2,.26},rust,.45);
            for (double z : {-1.,1.}) {
                box({-.4,.51,2.1*z},{1.15,.16,1.13},rust,-.13);
                box({1.72,1.55,1.01*z},{.89,.18,.06},steel,.17);
            }
        }
    }
    if (struck) {
        auto up = glm::normalize(site->centre-body.pos);
        auto origin = site->centre-up*body.altitude(site->centre);
        auto end=parts.begin()+site->towerEnd;
        auto cutEnd=std::remove_if(parts.begin()+site->towerBegin,end,[&](Thing& t) {
            double y = glm::dot(t.pos-origin,up);
            double limit = towers==8 ? 1e6 : 2.+1.6*towers;
            if (y-t.half.y >= limit) return true;
            if (y+t.half.y > limit) {
                double cut = (y+t.half.y-limit)/2;
                if (t.half.y-cut<.01) return true;
                t.half.y -= float(cut);
                t.pos -= up*cut;
            }
            t.color = towers==8 ? glm::mix(t.color,vec3(.44,.34,.23),.35f) : vec3(.16,.095,.06);
            return false;
        });
        parts.erase(cutEnd,end);
    }
}
