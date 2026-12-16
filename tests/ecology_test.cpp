#include "terrain.h"
#include "ecology.h"
#include <chrono>
#include <sstream>
#include <iostream>
#include <stdexcept>

static void check(bool ok) {
    if (!ok) throw std::runtime_error("ecology regression");
}
static std::string snapshot(const Ecology& e) {
    std::ostringstream o;
    e.save(o);
    return o.str();
}
int main() {
    Ecology a(1e6);
    a.clock.acceleration = 10;
    for (int i = -32; i < 32; ++i)
        for (int j = -32; j < 32; ++j) a.set({128,i,j}, {20,3,1,7,.25});
    a.set(Ecology::nearest({1,1,0}),{10});
    check(std::abs(a.sample({1,1+1e-10,0}).water_mm-10)<1e-6);
    check(std::abs(a.sample({1,1-1e-10,0}).water_mm-10)<1e-6);
    Ecology b = a;
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 360; ++i) a.advance(3000000, 100);
    while (a.advance(0,100)) {}
    auto updated = std::chrono::steady_clock::now();
    auto data = snapshot(a);
    auto saved = std::chrono::steady_clock::now();
    std::cout << "12291 updates ms " << std::chrono::duration<double,std::milli>(updated-start).count()
              << " save ms " << std::chrono::duration<double,std::milli>(saved-updated).count() << " bytes " << data.size() << '\n';
    check(b.advance(1080000000,5) == 5);
    Ecology resumed(1e6);
    std::istringstream input(snapshot(b));
    check(resumed.load(input));
    while (resumed.advance(0,19)) {}
    check(snapshot(resumed)==data && resumed.sample({1,0,0}).water_mm == 26);
    for (auto bad : {data.substr(0,data.size()/2), data+"junk", std::string("YDREG 2 1000000 0 1 0")}) {
        std::istringstream in(bad);
        check(!resumed.load(in) && snapshot(resumed)==data);
    }
    for (auto bad : {"YDREG 2 1000000 0 1 0 1 0 262144 0 0 0", "YDREG 3 1000000 0 1 0 0"}) {
        std::istringstream in(bad);
        check(!resumed.load(in) && snapshot(resumed)==data);
    }
    for (int i=0; i<14; ++i) {
        const auto c = Ecology::community(terrain::pack_surface({Biome(i),Biome(i),0},.6));
        check(std::abs(glm::dot(c.soft+c.hard,glm::vec4(1))-1)<1e-5);
        check(c.grass >= 0 && c.trees >= 0 && c.shrubs >= 0);
        if (i==0 || i==2 || i==11 || i==13) check(!c.grass && !c.trees && !c.shrubs);
    }
    const auto edge = Ecology::community(terrain::pack_surface({Biome::Forest,Biome::Grassland,.5},.6));
    check(std::abs(edge.trees-.45)<1e-5 && edge.grass > .6);
    check(Ecology::productivity({0,0,0,10,0})>1 && Ecology::productivity({0,0,0,10,200})<1);
    auto dry = Ecology::community(terrain::pack_surface({Biome::Forest,Biome::Forest,0},0));
    auto wet = Ecology::community(terrain::pack_surface({Biome::Forest,Biome::Forest,0},1));
    check(wet.woody.x > dry.woody.x && wet.woody.y > dry.woody.y && wet.woody.z == 0);
    auto tree = a.cell({1,0,0},false), grass = a.cell({1,0,0},true);
    a.disturb(tree);
    a.disturb(grass);
    a.reclaim(grass,1000);
    a.advance(50,1);
    std::istringstream edited(snapshot(a));
    check(resumed.load(edited));
    auto edits = resumed.edits();
    check(edits.size()==2 && edits[0].cell==tree && edits[0].growth==0 && edits[1].growth==.5);
    resumed.advance(50,0);
    check(resumed.edits().size()==1 && resumed.edits()[0].cell==tree);
}
