#include "geometry_recipe.h"
#include <cstdio>

int main(int argc,char** argv) {
    if (argc!=2) return 1;
    auto input=craft::json::read_file(argv[1]);
    if (!input) return 1;
    World world;
    auto sites=places(world);
    auto& b=world.bodies[0];
    auto original=b;
    auto config=survey::recipe(b,sites,*input);
    auto saved=b.geology;
    if (saved->count()!=7 || config.uploads!=64) return 2;
    for (auto key:{"64","0.85","135","16","81"}) {
        auto invalid=*input;
        invalid.replace(invalid.find(key),std::string(key).size(),"99999999999");
        try { survey::recipe(b,sites,invalid); return 3; }
        catch (const std::invalid_argument&) {}
        if (b.geology!=saved) return 4;
    }
    survey::recipe(original,sites,*input);
    for(auto& site:sites) {
        auto d=glm::normalize(site.cam.pos-b.pos);
        if (b.height(d)!=original.height(d)) return 5;
    }
    printf("replayed %zu stamps\n",saved->count());
}
