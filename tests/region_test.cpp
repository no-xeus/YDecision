#include "geometry_recipe.h"
#include <cstdio>

int main(int argc,char** argv) {
    if (argc!=3) return 1;
    auto text=craft::json::read_file(argv[1]);
    if (!text) return 2;
    World world;
    auto& b=world.bodies[0];
    auto base=b;
    auto settings=survey::recipe(b,{},*text);
    if (!settings.region || settings.region->formations.size()!=2 || b.geology->count()!=3) return 3;
    auto& area=*settings.region;
    const auto& vault=area.formations.front().mesh;
    if (b.geology->clearings.size()!=2) return 16;
    for (auto& box:b.geology->clearings) {
        auto eye=area.camera.up*(b.radius+1.65);
        auto gpu=box.project(eye);
        for (double s:{-.99,.4,1.01}) for (double t:{-.2,.99,1.1}) {
            auto p=box.centre+box.across*(s*box.half.x)+box.along*(t*box.half.y);
            glm::vec3 q=glm::vec3(p-eye)-glm::vec3(gpu.centre);
            bool projected=std::abs(glm::dot(q,glm::vec3(gpu.across)))<=gpu.across.w &&
                           std::abs(glm::dot(q,glm::vec3(gpu.along)))<=gpu.along.w;
            if (box.contains(p)!=projected || projected!=(s<1 && t<1)) return 17;
        }
        if (box.contains(-box.centre)) return 18;
    }
    Weather weather(b);
    auto report=survey::describe(area,b,weather);
    auto again=base;
    auto replay=survey::recipe(again,{},*text);
    if (report!=survey::describe(*replay.region,again,Weather(again)) || !craft::json::parse(report)) return 4;
    if (base.height(area.camera.up)!=b.height(area.camera.up)) return 5;
    auto old=b.geology;
    auto high=b.high;
    for (auto [key,replacement]:std::initializer_list<std::pair<std::string,std::string>>{
            {"[0,1,0]","[0,0,0]"},{"[0,-36]","[1]"},{"[0,-36]","[0,10001]"},
            {vault,"../ship"},{"[10,-12]","[1,2,3]"},{"offset","spot"},{"shelf","unknown"}}) {
        auto malformed=*text;
        malformed.replace(malformed.find(key),key.size(),replacement);
        try { survey::recipe(b,{},malformed); return 6; }
        catch (const std::invalid_argument& e) { if (!craft::json::parse(e.what())) return 7; }
        if (b.geology!=old || b.high!=high) return 8;
    }
    // The preview and Jolt consume identical double positions and rotations.
    Sim sim(world);
    std::vector<Fixed> rocks;
    for (const auto& rock:area.formations) {
        auto proxy=load_proxy(std::string(argv[2])+"/"+rock.mesh+".yda");
        if (!proxy || proxy->movable) return 9;
        rocks.push_back({proxy,rock.position(b),rock.rotation()});
    }
    sim.fixed(rocks);
    auto& camera=area.camera;
    auto& frame=area.formations.front().frame;
    auto centre=rocks.front().pos;
    if (std::abs(base.height(frame.up)-b.height(frame.up)-5.7)>.001) return 10;
    sim.enter(b.pos+camera.up*(b.radius+b.height(camera.up)),camera.forward);
    sim.want({.move={0,1}});
    bool crossed=false;
    for (int i=0;i<3200;++i) {
        sim.step();
        auto p=sim.person_now();
        if (i%32==0 && weather.water(glm::normalize(p.feet-b.pos),0).depth>0) return 13;
        if (!crossed && std::abs(glm::dot(p.feet-centre,frame.forward))<.08) {
            double gap=sim.ray(p.eyes,p.eyes+frame.up*6.)*6;
            if (!(gap>.25 && gap<6 && b.altitude(p.feet)<.2)) return 11;
            printf("clearance above eyes %.4f m\n",gap);
            crossed=true;
        }
    }
    double z=glm::dot(sim.person_now().feet-centre,frame.forward);
    printf("exit %.3f m beyond centre, %u rescues\n",z,unsigned(sim.stats.rescued));
    if (!crossed || z<=36 || sim.stats.rescued) return 12;
    if (vault=="crossing") {
        auto right=glm::cross(frame.forward,frame.up);
        auto start=centre-11.*right;
        sim.enter(start-b.altitude(start)*frame.up,right);
        sim.want({.move={0,1}});
        bool above=false;
        for (int i=0;i<950;++i) {
            sim.step();
            auto p=sim.person_now();
            double x=glm::dot(p.feet-centre,right);
            if (!above && std::abs(x)<.06) {
                double h=glm::dot(p.feet-centre,frame.up);
                printf("crossing at %.4f m over the passage\n",h);
                if (h<5.6 || h>6.1 || b.altitude(p.feet)<5) return 14;
                above=true;
            }
        }
        double x=glm::dot(sim.person_now().feet-centre,right);
        printf("upper exit %.4f m, %u rescues\n",x,unsigned(sim.stats.rescued));
        if (!above || x<10 || sim.stats.rescued) return 15;
    }
    return 0;
}
