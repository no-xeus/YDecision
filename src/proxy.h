#pragma once
// The collision of an asset made by the authoring tools (.yda COLL: boxes, convex hulls or a static mesh) as one Jolt
// shape, in asset space with the asset's pivot as origin, so a body placed where the asset is drawn collides where it
// is seen. See Documentation/AssetAuthoring.md.
#include <glm/glm.hpp>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace yda { struct Shape; }

struct Proxy {
    struct Jolt;                          // the shape itself, see proxy.cpp; sim.cpp makes bodies of it
    std::shared_ptr<const Jolt> jolt;
    glm::vec3 lo{0}, hi{0};               // bounds of the shapes, asset space
    double volume = 0;                    // m3, of the shapes as Jolt has them
    size_t shapes = 0;
    bool movable = true;                  // boxes and hulls only: a triangle mesh can only stay put
    double reach() const;                 // furthest corner from the pivot
};

std::shared_ptr<const Proxy> make_proxy(std::span<const yda::Shape> shapes, std::string* error = nullptr);
// Reads the start of a .yda file, checks it and makes its proxy. Null with `error` set when it cannot.
std::shared_ptr<const Proxy> load_proxy(const std::string& path, std::string* error = nullptr);

// Where a ray from `from` along `dir` first meets the proxy placed at the origin, as a share of `dir`; > 1 for a miss.
double proxy_ray(const Proxy& p, const glm::dvec3& from, const glm::dvec3& dir);
// Whether a point (asset space) is inside.
bool proxy_inside(const Proxy& p, const glm::dvec3& at);
