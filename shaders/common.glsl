#extension GL_EXT_scalar_block_layout : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require

#include "stamps.glsl"

struct Vertex {
    vec3 pos;
    float height;
    vec3 morph;
    uint normal, parent_normal;
    uint surface;        // here, and at its place on the parent: see biome.glsl
};
struct Patch {
    vec3 offset;         // centre from the camera
    float morph_from;
    vec3 centre;         // centre from the middle of the body
    float morph_to;
    vec3 grain;          // centre within a repeating 1024 m cube, for detail finer than floats hold
    uint kind;           // 0 planet, 1 moon
    vec3 sun;            // direction
    float radius;
    vec4 hydro; // river stage, wetness, snow, toxin
};
struct Thing {
    vec3 pos;            // from the camera
    uint kind;           // 0 crate, 1 ball, 2 the person: a capsule, only for the sky it hides, 3 plain, 4 lamp, 6 flame, 7 an asset's shadow box
    vec4 rot;
    vec3 half_size;
    float reach;         // radius of a sphere around it
    vec3 color;
    float seed;          // below 0: in the hand, see in_hand
};
layout(buffer_reference, scalar) readonly buffer Things { Thing t[]; };
layout(buffer_reference, scalar) readonly buffer Vertices { Vertex v[]; };
layout(buffer_reference, scalar) readonly buffer Patches { Patch p[]; };

struct AirData {
    vec3 centre;         // of the body, from the camera
    float radius;
    vec3 blue;
    float thins;
    vec3 haze;
    float haze_thins;
    vec3 ozone;
    float top;
    vec3 sun;            // direction, the same all over the body
    float high;          // of the camera
    float low;           // below all ground
    uint layer;          // in the tables
    float cloudy, cloud_low, cloud_high;
};
struct ReliefData {     // see relief.glsl
    vec3 mid;            // from the middle of the body
    float half_wide;     // in radii
    vec3 east;
    float radius;
    vec3 north;
    uint layer;
    vec3 sun;
    uint kind;
    float top;           // nothing is higher
};
struct Stone {
    vec3 pos;            // from the camera
    float size;          // 0 where none lies
    uint seed;
};
layout(buffer_reference, scalar) readonly buffer Stones { Stone s[]; };
struct ShipVertex {
    vec3 pos;
    uint normal;
    uint look;           // material, openness to light, inside: 8 bits each
};
layout(buffer_reference, scalar) readonly buffer ShipVertices { ShipVertex v[]; };
struct Piece {           // where a part of the ship is, in the ship's axes
    vec3 at;
    float stretch;
    vec4 rot;
};
layout(buffer_reference, scalar) readonly buffer Ship {
    ShipVertices vertices;
    vec3 across, along, sun, middle;   // axes of the shadow map and its middle, from the camera
    float reach;         // half its width
    float burn;          // of the main engines, 0..1
    Piece piece[11];
    uint panel[60];       // six displays, ten scan lines each (src/instruments.h)
};
struct SuitVertex {
    vec3 pos;
    uint normal;
    uint look;           // material, openness to light: 8 bits each; then 1 on arms and hands
    uint bones, weights; // four of each
    uint color;          // as the eye sees it; its fourth: how worn, or how dry
};
layout(buffer_reference, scalar) readonly buffer SuitVertices { SuitVertex v[]; };
layout(buffer_reference, scalar) readonly buffer Indices { uint index[]; };
layout(buffer_reference, scalar) readonly buffer Probe { vec3 texels[]; };
layout(buffer_reference, scalar) readonly buffer Suit {
    Indices indices;
    Probe environment;
    int mode;
    float rotation;
    SuitVertices vertices;
    vec3 at;             // of the root, from the camera
    float near_arms;     // 1: arms are drawn before all else
    vec4 rot;
    vec3 across, along, sun, middle;   // as for the ship
    float reach;
    int self;            // among the things, or -1
    uint shown;
    vec3 tone;           // complexion
    vec4 dyes[3];
    vec4 shape, features, finishing;
    vec4 limbs[10];
    vec3 key;            // of the studio's lamp
    mat4x3 bone[];       // the bones, then barrel, rod and muscle of each link
};
// The scanned head, see src/portrait.cpp.
struct FaceVertex {
    vec3 pos;
    uint normal, tangent;
    vec2 uv;
    uint blink[2], blink_normal; // ways to the closed lids, 16 bits each
    uint mood[3];        // to a smile, to raised brows
    uint weights;        // head, neck; openness to light; how thin
    uint extra;          // how bent; hair on it; shade of that; which chart
};
struct EyePoint { vec3 pos; float open; };
struct Strand { uint root, seed; };
layout(buffer_reference, scalar) readonly buffer FaceVertices { FaceVertex v[]; };
layout(buffer_reference, scalar) readonly buffer EyePoints { EyePoint v[]; };
layout(buffer_reference, scalar) readonly buffer Strands { Strand s[]; };
layout(buffer_reference, scalar) readonly buffer HairPoints { uint p[]; };
layout(buffer_reference, scalar) readonly buffer Portrait {
    FaceVertices vertices;
    EyePoints eyes;
    Strands strands;
    HairPoints points;
    vec3 low;            // the box of the hair points
    float box;
    vec3 middle;         // of the head's own shadow maps, from the camera
    float reach;
    vec4 ball[2];        // middle; radius of the ball, of the iris
    vec4 mood;           // lids closed left and right, smile, brows
    vec3 hair;           // how much it takes of each colour
    float morph;         // metres for the whole range of the ways
    vec2 gaze;           // radians to the side and up
    float fewer;         // only so many of the hairs, each that much wider
    uvec4 group[5];      // first hair, points of each, first point: head, brows, stubble, down, lashes
};
layout(buffer_reference, scalar) buffer Eye { float used_to; };
// Plants, made on the card each frame from the ground that is drawn: see src/flora.h and shaders/flora.comp.
struct Plant {
    vec3 pos;            // root, from the camera
    float size;          // tall, metres
    vec3 up;             // the way it grows
    uint seed;
    uint look;           // kind 4 bits, moisture 4, dryness 4, fade 8. Ground adds wetness 6, snow 5, detail 1
};
layout(buffer_reference, scalar) buffer Plants { Plant p[]; };
struct FloraEdit { uvec3 cell; float growth; };
layout(buffer_reference, scalar) readonly buffer FloraEdits { FloraEdit e[]; };
struct FloraPatch {
    vec3 offset;         // centre from the camera
    float morph_from;
    vec3 centre;         // from the middle of the body
    float morph_to;
    uint first;          // its first vertex
    uint face_level;     // face, level << 8, lattice shift << 16
    uint x, y;           // its place in the quadtree
    float productivity;
    uint weather;
};
struct GrassVertex {
    vec3 position, normal;
    vec2 uv;
};
layout(buffer_reference, scalar) readonly buffer GrassMesh { GrassVertex vertex[]; };
struct Clearing { vec4 centre, across, along; };
layout(buffer_reference, scalar) buffer FloraBlock {
    uvec4 draws[5];      // grass near/far, trees near/far, close grass detail
    Plants plants;
    uint count;          // patches
    uint edits;
    FloraEdits changes;
    GrassMesh blades;
    uint detail[512];   // near grass indices, FLORA_DETAIL in flora_hash.h
    uint clearings, reservedWord;
    Clearing areas[32];
    FloraPatch patches[];
};
layout(buffer_reference, scalar) readonly buffer Frame {
    uint airs;
    float exposure;      // by hand; the eye adapts on top of it
    float time, dt;
    uint count, fresh;   // frames so far; 1 when nothing of the last frame is of use
    vec2 size;
    Eye eye;
    uint at_once;        // the eye needs no time, for single pictures
    uint maps, make;     // how many are good; the one being made
    vec3 map_centre;     // of the body they are for, from the camera
    float map_radius, map_high;   // and how high the camera is over it
    vec3 old_right, old_up, old_back, moved;   // the last camera, and the way since
    Stones stones;       // see stones.glsl
    vec3 stone_across, stone_along;
    vec2 stone_zero;
    uint has_stones;
    AirData air[4];
    ReliefData map[6];
    vec4 grade; // strength, warmth, saturation, shadow recovery
    vec4 site_right, site_forward; // axes and camera offsets in metres
    uint surface;
    float site_height;
    uint overlay;        // 0 none, 1 biomes, 2 moisture and trees, 3 detail against pixel size
    vec4 wind;           // xyz: towards, metres a second, from the camera's axes of the world; w: gusts 0..1
    vec4 pushers[8];     // feet that bend the grass: from the camera, w radius; 0 where none
    FloraBlock flora;
    uint has_flora;      // 1 when plants are drawn
    vec3 props_across;   // the assets' shadow map (src/assets.h): its axes and middle from the camera, half its width
    float props_reach;
    vec3 props_along;
    uint props_on;       // 1 when it holds this frame's assets
    vec3 props_sun, props_middle;
    vec4 weather; // cloud, rain mm/h, local C, humidity
    vec4 ocean; // radius, eye above tide, wave amplitude, local phase
    vec4 waves; // underwater depth, clock seconds, lightning, visibility weight
    float coverage[2197];
    StampBatch stamps;
};

layout(push_constant, scalar) uniform Push {
    mat4 clip;           // from camera-centred world directions
    Vertices vertices;
    Patches patches;
    vec4 right, up, back;   // camera axes; w: tangent of half the width, of half the height, pixels high
    vec4 sun;            // direction from the camera; w: angular radius
    float exposure;
    uint shades;         // how many of the things, the nearest, throw shadows
    Things things;
    vec4 ground;         // up at the camera; w: 1 where the sun shines, 0 behind the body
    vec4 ship_rot, ship_at;   // at: from the camera; w: 0 when there is none
    Ship ship;
    Frame frame;
    Suit suit;
    Portrait portrait;
} pc;

// What one holds oneself seems a good deal nearer than it is to the test of what hides what.
vec4 in_hand(vec4 clip, float share) {
    float z = clip.z / clip.w;
    if (clip.w > 0 && z < 1) clip.z = (1 - pow(1 - z, 1 + 3 * share)) * clip.w;
    return clip;
}
vec3 unpack(uint n) {
    vec2 e = unpackSnorm2x16(n);
    vec3 v = vec3(e, 1 - abs(e.x) - abs(e.y));
    if (v.z < 0) v.xy = (1 - abs(v.yx)) * vec2(v.x >= 0 ? 1 : -1, v.y >= 0 ? 1 : -1);
    return normalize(v);
}
uint hash(ivec3 p) {
    uvec3 q = uvec3(p) * uvec3(1597334673u, 3812015801u, 2798796415u);
    uint h = (q.x ^ q.y ^ q.z) * 1597334673u;
    h ^= h >> 15;
    h *= 2246822519u;
    return h ^ (h >> 13);
}
