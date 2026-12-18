#include "geometry_recipe.h"
#include "../shaders/flora_hash.h"
#include <cstdio>
#include <fstream>

int main(int argc, char** argv) {
    if (argc != 5) return 1;
    std::ifstream file(argv[1], std::ios::binary);
    uint32_t header[4];
    if (!file.read(reinterpret_cast<char*>(header), sizeof header) ||
        header[0]!=0x32474459 || header[1]!=9 || header[2]!=GRASS_COARSE || header[3]!=GRASS_FINE) return 2;
    for (unsigned count : {GRASS_COARSE, GRASS_FINE}) {
        for (int mesh=0; mesh<9; ++mesh) {
            float top=0, bottom=1;
            for (unsigned i=0; i<count; ++i) {
                float v[8];
                if (!file.read(reinterpret_cast<char*>(v), sizeof v)) return 3;
                for (auto x : v) if (!std::isfinite(x) || std::abs(x)>2) return 4;
                if (std::abs(v[3]*v[3]+v[4]*v[4]+v[5]*v[5]-1) > .001 ||
                    v[6]<0 || v[7]<0 || v[6]>1 || v[7]>1) return 5;
                top=std::max(top,v[1]);
                bottom=std::min(bottom,v[1]);
            }
            if (top<.99 || bottom>.05) return 6;
        }
    }
    // One 16-byte mode-6 BC7 block for every 4x4 texels through 32x32.
    for (unsigned side=2048; side>=32; side/=2) {
        std::vector<unsigned char> data(side*side);
        if (!file.read(reinterpret_cast<char*>(data.data()), data.size())) return 7;
        for (size_t i=0; i<data.size(); i+=16) if ((data[i]&127)!=64) return 8;
    }
    if (file.peek()!=EOF) return 9;

    World world;
    const Biome habitats[] = {Biome::Grassland, Biome::Savanna, Biome::Riverbank};
    const uint32_t expected[] = {MEADOW, STRAW, MARSH};
    for (int i=0; i<3; ++i) {
        auto body=world.bodies.front();
        auto text=craft::json::read_file(argv[i+2]);
        if (!text) return 10;
        auto settings=survey::recipe(body,{},*text);
        if (!settings.region) return 11;
        auto up=settings.region->camera.up;
        auto biome=body.biomes(up).a;
        auto moisture=body.climate(up).moisture;
        auto wet=uint32_t(std::round(moisture*15));
        auto dry=uint32_t(std::clamp(1.-1.3*wet/15.+(biome==Biome::Savanna ? .45 : 0.),0.,1.)*15);
        printf("%s moisture %.3f, wet %u dry %u\n",biome_name(biome),moisture,wet,dry);
        if (biome!=habitats[i] || grass_kind(uint32_t(biome),wet,dry,128)!=expected[i]) return 12;
    }
    if (grass_kind(uint32_t(Biome::Tundra),12,2,127)!=SHORT_GRASS ||
        grass_kind(uint32_t(Biome::Grassland),8,5,0)!=STRAW ||
        grass_kind(uint32_t(Biome::Grassland),8,5,220)!=SHORT_GRASS) return 13;
}
