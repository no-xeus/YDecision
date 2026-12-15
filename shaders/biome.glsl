// What covers the ground, as src/planet.h names it (Biome), turned into shares of eight ground materials:
// grass, litter, sand, cracked earth | rock, moss, snow, silt. And how many trees stand there, 0..1.
const vec4 BIOME_SOFT[14] = vec4[14](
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
    vec4(0, 0, .1, 0));     // river: where its bed will be
const vec4 BIOME_HARD[14] = vec4[14](
    vec4(0, 0, 0, 1), vec4(0, 0, 0, .25), vec4(0, 0, 1, 0), vec4(.2, .7, 0, 0), vec4(0, .3, 0, 0), vec4(0),
    vec4(0), vec4(0), vec4(0), vec4(.25, 0, 0, 0), vec4(.8, .2, 0, 0), vec4(0, 0, 1, 0), vec4(0, 0, 0, .2),
    vec4(.4, 0, 0, .5));
const float BIOME_TREES[14] = float[14](0, .02, 0, .04, .8, .85, .05, .14, 0, .01, 0, 0, .55, 0);

// One half of Vertex.surface: biome a, biome b, share of b, moisture. Out: the two material vectors, (moisture, trees).
void cover(uint s, out vec4 soft, out vec4 hard, out vec2 extra) {
    uint a = min(s & 15u, 13u), b = min(s >> 4 & 15u, 13u);
    float blend = float(s >> 8 & 15u) / 30, wet = float(s >> 12 & 15u) / 15;
    soft = mix(BIOME_SOFT[a], BIOME_SOFT[b], blend);
    hard = mix(BIOME_HARD[a], BIOME_HARD[b], blend);
    extra = vec2(wet, mix(BIOME_TREES[a], BIOME_TREES[b], blend));
}
