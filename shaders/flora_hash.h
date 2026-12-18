// Which plant may grow in a cell follows from the cell alone: the face of the cube, the cell's place on it at a fixed level
// of the terrain's quadtree, and the layer (0 trees and shrubs, 1 grass). The same text is compiled by C++ (src/flora.h,
// tests/world_test.cpp) and by GLSL (shaders/flora.comp), so both always agree on where a tree stands.
#ifndef FLORA_HASH_H
#define FLORA_HASH_H
#ifdef __cplusplus
#include <cstdint>
#define FLORA_UINT uint32_t
#define FLORA_FN inline
#else
#define FLORA_UINT uint
#define FLORA_FN
#endif

const FLORA_UINT FLORA_TREE_LEVEL = 18u;    // cells of about 6 m on a body of 1000 km
const FLORA_UINT FLORA_GRASS_LEVEL = 21u;   // cells of about 75 cm

// Where each kind of plant lies in the buffer of plants, and how many fit. Draws: grass near, grass far, trees near, far.
const FLORA_UINT FLORA_BASE[4] = {0u, 48000u, 112000u, 120000u};
// The fifth command reuses near grass slots via a bounded list of indices.
const FLORA_UINT FLORA_DETAIL = 512u, GRASS_COARSE = 198u, GRASS_FINE = 2304u;
const FLORA_UINT FLORA_CAP[5] = {48000u, 64000u, 8000u, 96000u, FLORA_DETAIL};
const FLORA_UINT FLORA_PLANTS = 216000u;
// Corners drawn for one plant of each kind, see shaders/flora.vert.
const FLORA_UINT FLORA_CORNERS[4] = {288u, 36u, 144u + 14u * 24u + 8u * 18u + 36u * 6u, 18u};

FLORA_FN FLORA_UINT flora_hash(FLORA_UINT face, FLORA_UINT x, FLORA_UINT y, FLORA_UINT layer) {
    FLORA_UINT h = x * 0x8da6b343u ^ y * 0xd8163841u ^ (face * 8u + layer + 1u) * 0xcb1ab31fu;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}
// Visual variants within a single grass cell. Moisture and dryness are
// packed nibbles. Transient snow and rainfall never change the species.
const FLORA_UINT MEADOW = 0u, FROND = 1u, STRAW = 2u, MARSH = 3u, SHORT_GRASS = 4u;
FLORA_FN FLORA_UINT grass_kind(FLORA_UINT biome, FLORA_UINT wet, FLORA_UINT dry, FLORA_UINT roll) {
    if (biome == 3u || biome == 10u || biome == 11u) return SHORT_GRASS;
    if (biome == 12u || (wet >= 11u && biome != 7u)) return MARSH;
    if (biome == 7u || biome == 8u || biome == 9u || roll < dry*13u) return STRAW;
    if (biome == 1u || biome == 4u || biome == 5u || roll >= 204u) return SHORT_GRASS;
    return MEADOW;
}
// A second, independent number from the first.
FLORA_FN FLORA_UINT flora_next(FLORA_UINT h) {
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return h;
}
#endif
