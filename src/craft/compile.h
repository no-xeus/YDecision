#pragma once
// The ship compiler (S9): a validated definition becomes a versioned runtime manifest (`ydship-manifest/1`) plus one
// chunk per sector, so a sector edit rewrites one chunk. Everything is ship-local (x right, y up, z back, metres) and
// deterministic: sorted by stable ID, paths relative to the ship file, no clocks, no absolute paths.
//
// What it makes, all from the definition (assets are referenced by content digest, never copied):
//   parts      stable handles and rest transforms of every component (the assembly), with sector, room and joint
//   cells      rooms for portal visibility and streaming; portals are the openings, with their aperture
//   collision  room walls, floors and ceilings with the openings cut out, opening leaves (solid while shut), part
//              boxes (static or carried by a joint), structure boxes as the exterior fallback
//   nav        rooms and openings as a graph, with passage sizes and lengths
//   lod        a tree: ship, sectors, rooms, parts; each node with bounds for screen-size selection
//   joints, damage   for the renderer and physics, from the same tables systems use
//   budget     texture sets and parts per view (a room and what its portals reach), against the stream's cap
// A runtime reads the manifest with runtime.h; the game binds it to Jolt and the asset stream.
#include "def.h"
#include "json.h"

namespace craft {

struct CompileOptions {
    double wall_m = 0.1;                        // slab thickness: outside the room, centred where two rooms meet
    double portal_reach_m = 0.6;                // an opening this close to a room face cuts it (outer hatches sit in the hull)
    uint32_t texture_sets = 256;                // the stream's resident cap (src/assets.h)
    int view_depth = 3;                         // portals followed for the per-view budget
};

struct Shape {                                  // collision, ship axes
    std::string id, kind;                       // wall | leaf | part | joint_part | structure
    Box box;
    std::string owner;                          // room, opening, component or structure id
    int joint = -1;                             // joint_part: moves with this joint
};

struct NavEdge { int room = -1, opening = -1; double length = 0; };   // room (or EXTERIOR) to opening

struct LodNode {
    std::string id, level;                      // ship | sector | room | part
    Box bounds;
    std::vector<int> children;                  // node indices
    std::vector<int> parts;                     // components drawn at this node
};

struct Compiled {
    std::string ship, definition;               // definition digest
    std::vector<std::string> sector_of_part;    // by component index ("" none)
    std::vector<std::string> sector_of_room;
    std::vector<Shape> collision;
    std::vector<NavEdge> nav;
    std::vector<LodNode> lod;                   // [0] is the ship
    std::map<std::string, std::string> sector_digest;
    struct Budget { uint32_t sets_total = 0, sets_worst_view = 0, parts_worst_view = 0; std::string worst_view; } budget;
    std::vector<Diagnostic> diagnostics;        // SECTOR_NONE, ASSET_MISSING (warn), BUDGET_VIEW (warn)
};

Compiled compile(const Definition& d, const CompileOptions& o = {});
// The manifest and the sector chunks as JSON text (deterministic).
std::string manifest_json(const Definition& d, const Compiled& c);
std::map<std::string, std::string> sector_json(const Definition& d, const Compiled& c);   // sector id -> text

struct WriteReport { std::vector<std::string> written, unchanged; };
// Writes <ship>.manifest.json and <ship>.sector.<id>.json into `dir`, leaving files whose bytes would not change.
WriteReport write(const Definition& d, const Compiled& c, const std::string& dir);

// The texture set an asset path stands for: the file name (one set per built asset, as the stream shares them).
std::string texture_set(const std::string& asset);

}  // namespace craft
