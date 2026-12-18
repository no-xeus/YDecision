#include "geometry_recipe.h"
#include "terrain.h"
#include "vegetation.h"
#include "rivers.h"
#include <cstdio>

int main(int argc,char** argv) {
    if (argc!=2) return 1;
    auto input=craft::json::read_file(argv[1]);
    if (!input) return 2;
    World world;
    auto& b=world.bodies.front();
    auto recipe=survey::recipe(b,{},*input);
    if (!recipe.region || b.geology->woody_bank!=88) return 3;
    auto original=world;
    auto unmasked=std::make_shared<Geology>(*b.geology);
    unmasked->woody_bank=0;
    original.bodies.front().geology=unmasked;
    Vegetation forest(world,nullptr),before(original,nullptr);
    auto d=recipe.region->camera.up;
    auto eye=b.pos+d*(b.radius+b.height(d));
    auto trees=forest.near(eye,65);
    auto all=before.near(eye,65);
    if (trees.empty() || trees.size()>=all.size()) return 4;
    for (auto& t:trees) {
        // Up to one half diagonal from the nearest packed vertex, plus
        // the 12.5 cm bank quantization and slight face distortion.
        if (b.rivers->distance(t.up)<5.4) return 5;
    }
    auto mesh=terrain::build(b,terrain::under(0,d,terrain::max_level(b)));
    for (int i=0;i<(terrain::N+1)*(terrain::N+1);++i) {
        auto& v=mesh.verts[i];
        auto dir=glm::normalize(mesh.centre+glm::dvec3(v.pos));
        auto bank=(v.normal&15u)|((v.normal>>12)&240u);
        if (bank!=terrain::pack_bank(b.rivers->distance(dir))) return 6;
    }
    printf("Woody placements within 65 m before %zu after %zu\n",all.size(),trees.size());
    return 0;
}
