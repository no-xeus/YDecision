#ifdef __cplusplus
#define BIOME_ARRAY(T, name) inline constexpr T name[14] = {
#define BIOME_END };
#else
#define BIOME_ARRAY(T, name) const T name[14] = T[14](
#define BIOME_END );
#endif
// What covers the ground, as src/planet.h names it (Biome), turned into shares of eight ground materials:
// grass, litter, sand, cracked earth | rock, moss, snow, silt. And how many trees stand there, 0..1.
BIOME_ARRAY(vec4, BIOME_SOFT)
    vec4(0, 0, 0, 0),       // ocean: the floor, silt
    vec4(0, 0, .75, 0),     // shore
    vec4(0, 0, 0, 0),       // ice
    vec4(.1, 0, 0, 0),      // tundra
    vec4(.1, .6, 0, 0),     // boreal forest
    vec4(.35, .65, 0, 0),   // temperate forest
    vec4(1, 0, 0, 0),       // grassland
    vec4(.65, 0, .05, .3),  // savanna
    vec4(0, 0, 1, 0),       // sand desert
    vec4(0, 0, .15, .6),    // stony desert
    vec4(0, 0, 0, 0),       // alpine rock
    vec4(0, 0, 0, 0),       // snow
    vec4(.7, .1, 0, 0),     // riverbank
    vec4(0, 0, .1, 0) BIOME_END     // river: where its bed will be
BIOME_ARRAY(vec4, BIOME_HARD)
    vec4(0, 0, 0, 1), vec4(0, 0, 0, .25), vec4(0, 0, 1, 0), vec4(.2, .7, 0, 0), vec4(0, .3, 0, 0), vec4(0),
    vec4(0), vec4(0), vec4(0), vec4(.25, 0, 0, 0), vec4(.8, .2, 0, 0), vec4(0, 0, 1, 0), vec4(0, 0, 0, .2),
    vec4(.4, 0, 0, .5) BIOME_END
BIOME_ARRAY(float, BIOME_TREES)0, .02, 0, .04, .8, .85, .05, .14, 0, .01, 0, 0, .55, 0 BIOME_END

BIOME_ARRAY(float, BIOME_SHRUBS)
    0, .05, 0, .12, .05, .04, .07, .16, .006, .035, .03, 0, .1, 0 BIOME_END
#undef BIOME_ARRAY
#undef BIOME_END

// Relative suitability of broadleaf, conifer, flat-crowned and low woody
// plants. Modulate each potential community by substrate moisture before
// mixing so that a treeless neighbour cannot donate trees to an ecotone.
#ifdef __cplusplus
inline
#endif
vec4 woody_community(int biome, float wet) {
    vec4 species = biome == 4 ? vec4(.1,.9,0,0) :
                   biome == 5 ? vec4(.78,.22,0,0) :
                   biome == 7 ? vec4(0,0,.8,.2) :
                   biome == 3 ? vec4(0,1,0,0) : vec4(1,0,0,0);
    vec4 tolerance = vec4(.55,.75,1,1) + vec4(.45,.25,-.25,-.1) * wet;
    return (species * BIOME_TREES[biome] + vec4(0,0,0,BIOME_SHRUBS[biome])) * tolerance;
}
