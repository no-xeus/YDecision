#include "community.h"

// One half of Vertex.surface: biome a, biome b, share of b, moisture. Out: the two material vectors, (moisture, trees).
void cover(uint s, out vec4 soft, out vec4 hard, out vec2 extra) {
    uint a = min(s & 15u, 13u), b = min(s >> 4 & 15u, 13u);
    float blend = float(s >> 8 & 15u) / 30, wet = float(s >> 12 & 15u) / 15;
    soft = mix(BIOME_SOFT[a], BIOME_SOFT[b], blend);
    hard = mix(BIOME_HARD[a], BIOME_HARD[b], blend);
    extra = vec2(wet, mix(BIOME_TREES[a], BIOME_TREES[b], blend));
}
