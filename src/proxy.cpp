#include "proxy_jolt.h"
#include "yda.h"
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollidePointResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/SubShapeID.h>
#include <algorithm>
#include <fstream>

namespace J = JPH;

double Proxy::reach() const {
    double r = 0;
    for (int k = 0; k < 8; ++k) r = std::max(r, double(glm::length(glm::vec3(k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y, k & 4 ? hi.z : lo.z))));
    return r;
}

std::shared_ptr<const Proxy> make_proxy(std::span<const yda::Shape> shapes, std::string* error) {
    start_jolt();
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return std::shared_ptr<const Proxy>();
    };
    if (shapes.empty()) return fail("no collision shapes");
    J::StaticCompoundShapeSettings compound;
    J::ShapeSettings::ShapeResult single;
    bool movable = true;
    for (const yda::Shape& s : shapes) {
        J::ShapeSettings::ShapeResult r;
        J::Vec3 at = J::Vec3::sZero();
        J::Quat rot = J::Quat::sIdentity();
        if (s.type == yda::Shape::Box) {
            const float least = std::min({s.half[0], s.half[1], s.half[2]});
            // A small rounding keeps Jolt's collision fast; the box stays its full size.
            r = J::BoxShapeSettings(J::Vec3(s.half[0], s.half[1], s.half[2]), std::min(0.005f, 0.1f * least)).Create();
            at = J::Vec3(s.centre[0], s.centre[1], s.centre[2]);
            rot = J::Quat(s.rot[0], s.rot[1], s.rot[2], s.rot[3]).Normalized();
        } else if (s.type == yda::Shape::Hull) {
            J::Array<J::Vec3> points;
            for (size_t i = 0; i + 2 < s.points.size(); i += 3) points.push_back(J::Vec3(s.points[i], s.points[i + 1], s.points[i + 2]));
            r = J::ConvexHullShapeSettings(points, 0.002f).Create();
        } else {
            J::VertexList v;
            J::IndexedTriangleList t;
            for (size_t i = 0; i + 2 < s.points.size(); i += 3) v.push_back(J::Float3(s.points[i], s.points[i + 1], s.points[i + 2]));
            for (size_t i = 0; i + 2 < s.triangles.size(); i += 3) t.push_back(J::IndexedTriangle(s.triangles[i], s.triangles[i + 1], s.triangles[i + 2], 0));
            r = J::MeshShapeSettings(std::move(v), std::move(t)).Create();
            movable = false;
        }
        if (r.HasError()) return fail(std::string("collision shape: ") + r.GetError().c_str());
        if (shapes.size() == 1) {
            single = (at == J::Vec3::sZero() && rot == J::Quat::sIdentity()) ? r : J::RotatedTranslatedShapeSettings(at, rot, r.Get()).Create();
        } else {
            compound.AddShape(at, rot, r.Get());
        }
    }
    J::ShapeSettings::ShapeResult whole = shapes.size() == 1 ? single : compound.Create();
    if (whole.HasError()) return fail(std::string("collision shape: ") + whole.GetError().c_str());
    auto p = std::make_shared<Proxy>();
    auto j = std::make_shared<Proxy::Jolt>();
    j->shape = whole.Get();
    p->jolt = j;
    // Jolt keeps shapes about their centre of mass; bounds, rays and points here are about the pivot.
    const J::AABox box = j->shape->GetLocalBounds();
    const J::Vec3 com = j->shape->GetCenterOfMass();
    p->lo = glm::vec3(box.mMin.GetX() + com.GetX(), box.mMin.GetY() + com.GetY(), box.mMin.GetZ() + com.GetZ());
    p->hi = glm::vec3(box.mMax.GetX() + com.GetX(), box.mMax.GetY() + com.GetY(), box.mMax.GetZ() + com.GetZ());
    p->volume = j->shape->GetVolume();
    p->shapes = shapes.size();
    p->movable = movable;
    return p;
}

std::shared_ptr<const Proxy> load_proxy(const std::string& path, std::string* error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        if (error) *error = "cannot read " + path;
        return {};
    }
    // Group 0 holds the collision; the header and table say how far it reaches.
    std::vector<uint8_t> b(sizeof(yda::Header));
    f.read(reinterpret_cast<char*>(b.data()), std::streamsize(b.size()));
    yda::Header h{};
    if (f) memcpy(&h, b.data(), sizeof h);
    if (!f || h.chunks > yda::limit::CHUNKS) {
        if (error) *error = "not a .yda file: " + path;
        return {};
    }
    b.resize(sizeof h + size_t(h.chunks) * sizeof(yda::Chunk));
    f.read(reinterpret_cast<char*>(b.data() + sizeof h), std::streamsize(b.size() - sizeof h));
    uint64_t end = b.size();
    for (uint32_t i = 0; f && i < h.chunks; ++i) {
        yda::Chunk c;
        memcpy(&c, b.data() + sizeof h + i * sizeof c, sizeof c);
        if (c.group == 0 && c.offset <= yda::limit::FILE) end = std::max<uint64_t>(end, c.offset + c.size);
    }
    if (end > (64ull << 20)) {
        if (error) *error = "group 0 implausibly large: " + path;
        return {};
    }
    b.resize(size_t(end));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(b.data()), std::streamsize(b.size()));
    std::string why;
    auto a = f ? yda::Asset::open(b, &why) : std::nullopt;
    auto shapes = a ? a->shapes() : std::nullopt;
    if (!shapes) {
        if (error) *error = path + ": " + (why.empty() ? "damaged collision" : why);
        return {};
    }
    return make_proxy(*shapes, error);
}

double proxy_ray(const Proxy& p, const glm::dvec3& from, const glm::dvec3& dir) {
    const J::Vec3 com = p.jolt->shape->GetCenterOfMass();
    J::RayCast ray{J::Vec3(float(from.x), float(from.y), float(from.z)) - com, J::Vec3(float(dir.x), float(dir.y), float(dir.z))};
    J::RayCastResult hit;
    hit.mFraction = 2;
    if (!p.jolt->shape->CastRay(ray, J::SubShapeIDCreator(), hit)) return 2;
    return hit.mFraction;
}

bool proxy_inside(const Proxy& p, const glm::dvec3& at) {
    J::AnyHitCollisionCollector<J::CollidePointCollector> c;
    p.jolt->shape->CollidePoint(J::Vec3(float(at.x), float(at.y), float(at.z)) - p.jolt->shape->GetCenterOfMass(), J::SubShapeIDCreator(), c);
    return c.HadHit();
}
