#include "craft_jolt.h"

#include "craft/joints.h"
#include "craft/layout.h"
#include "proxy_jolt.h"

#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <stdexcept>

namespace J = JPH;
using glm::dquat;
using glm::dvec3;

namespace {
constexpr J::ObjectLayer FIXED = 0, MOVING = 1;
struct Layers final : J::BroadPhaseLayerInterface {
    J::uint GetNumBroadPhaseLayers() const override { return 2; }
    J::BroadPhaseLayer GetBroadPhaseLayer(J::ObjectLayer l) const override { return J::BroadPhaseLayer(l == FIXED ? 0 : 1); }
};
struct BroadFilter final : J::ObjectVsBroadPhaseLayerFilter {
    bool ShouldCollide(J::ObjectLayer a, J::BroadPhaseLayer b) const override { return a != FIXED || b == J::BroadPhaseLayer(1); }
};
struct PairFilter final : J::ObjectLayerPairFilter {
    bool ShouldCollide(J::ObjectLayer a, J::ObjectLayer b) const override { return a == MOVING || b == MOVING; }
};
J::RVec3 place(const dvec3& v) { return {v.x, v.y, v.z}; }
J::Vec3 jolt(const dvec3& v) { return {float(v.x), float(v.y), float(v.z)}; }
J::Quat jolt(const dquat& q) { return J::Quat(float(q.x), float(q.y), float(q.z), float(q.w)).Normalized(); }
dvec3 ours(J::RVec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }

J::ShapeRefC box_shape(const dvec3& half) {
    const float r = std::min(0.02f, float(std::min({half.x, half.y, half.z})) * 0.5f);
    return new J::BoxShape(jolt(glm::max(half, dvec3(1e-3))), r);
}
}  // namespace

struct CraftBody::Impl {
    const craft::Definition& d;
    const craft::Compiled& c;
    bool started = (start_jolt(), true);   // the allocator must exist before the members below
    J::TempAllocatorImpl temp{8 * 1024 * 1024};
    J::JobSystemThreadPool jobs{J::cMaxPhysicsJobs, J::cMaxPhysicsBarriers, 1};
    Layers layers;
    BroadFilter broad;
    PairFilter pairs;
    J::PhysicsSystem room;
    J::BodyID fixed;
    struct Leaf { std::string opening; J::BodyID body; bool in = true; };
    std::vector<Leaf> leaves;
    struct Jointed { int component; dvec3 rest_mid; J::BodyID body; };
    std::vector<Jointed> jointed;
    std::vector<J::BodyID> loose;
    std::vector<double> loose_kg;
    J::ShapeRefC outside;
    Counts n;

    Impl(const craft::Definition& d_, const craft::Compiled& c_) : d(d_), c(c_) {
        room.Init(4096, 0, 8192, 4096, layers, broad, pairs);
        room.SetGravity(J::Vec3::sZero());   // per body, from felt()
        auto& bi = room.GetBodyInterface();
        J::StaticCompoundShapeSettings inside, ext;
        for (const auto& s : c.collision) {
            const dvec3 half = s.box.size() * 0.5, mid = s.box.mid();
            if (s.kind == "wall" || s.kind == "part") { inside.AddShape(jolt(mid), J::Quat::sIdentity(), box_shape(half)); ++n.static_shapes; }
            if (s.kind == "structure") { ext.AddShape(jolt(mid), J::Quat::sIdentity(), box_shape(half)); ++n.exterior_shapes; }
            if ((s.kind == "part" || s.kind == "joint_part") && d.components[size_t(d.find("component", s.owner))].compartment < 0) {
                ext.AddShape(jolt(mid), J::Quat::sIdentity(), box_shape(half));
                ++n.exterior_shapes;
            }
            if (s.kind == "leaf") {
                J::BodyCreationSettings b(box_shape(half), place(mid), J::Quat::sIdentity(), J::EMotionType::Kinematic, MOVING);
                leaves.push_back({s.owner, bi.CreateAndAddBody(b, J::EActivation::DontActivate), true});
                ++n.leaves;
            }
            if (s.kind == "joint_part") {
                const int ci = d.find("component", s.owner);
                J::BodyCreationSettings b(box_shape(half), place(mid), J::Quat::sIdentity(), J::EMotionType::Kinematic, MOVING);
                jointed.push_back({ci, mid, bi.CreateAndAddBody(b, J::EActivation::DontActivate)});
                ++n.jointed;
            }
        }
        if (n.static_shapes) {
            auto r = inside.Create();
            if (r.HasError()) throw std::runtime_error(std::string("craft interior: ") + r.GetError().c_str());
            fixed = bi.CreateAndAddBody(J::BodyCreationSettings(r.Get(), J::RVec3::sZero(), J::Quat::sIdentity(), J::EMotionType::Static, FIXED), J::EActivation::DontActivate);
        }
        if (n.exterior_shapes) {
            auto r = ext.Create();
            if (r.HasError()) throw std::runtime_error(std::string("craft exterior: ") + r.GetError().c_str());
            outside = r.Get();
        }
        room.OptimizeBroadPhase();
    }
    ~Impl() {
        auto& bi = room.GetBodyInterface();
        auto drop = [&](J::BodyID id, bool added) {
            if (id.IsInvalid()) return;
            if (added) bi.RemoveBody(id);
            bi.DestroyBody(id);
        };
        for (auto& l : leaves) drop(l.body, l.in);
        for (auto& j : jointed) drop(j.body, true);
        for (auto id : loose) drop(id, true);
        drop(fixed, true);
    }
};

CraftBody::CraftBody(const craft::Definition& d, const craft::Compiled& c) : m_(std::make_unique<Impl>(d, c)) {}
CraftBody::~CraftBody() = default;
J::PhysicsSystem& CraftBody::room() { return m_->room; }
J::ShapeRefC CraftBody::exterior() const { return m_->outside; }
CraftBody::Counts CraftBody::counts() const { return m_->n; }

void CraftBody::sync(const craft::State& s) {
    auto& bi = m_->room.GetBodyInterface();
    const std::vector<craft::Shape> active = craft::active_collision(m_->d, m_->c, s);
    for (auto& l : m_->leaves) {
        bool want = false;
        for (const auto& a : active) want |= a.kind == "leaf" && a.owner == l.opening;
        if (want != l.in) {
            if (want) bi.AddBody(l.body, J::EActivation::Activate); else bi.RemoveBody(l.body);
            l.in = want;
        }
    }
    const auto poses = craft::joint_poses(m_->d, s);
    for (auto& j : m_->jointed) {
        const craft::Pose p = craft::part_pose(m_->d, poses, j.component);
        bi.SetPositionAndRotation(j.body, place(p.apply(j.rest_mid)), jolt(p.rot), J::EActivation::Activate);
    }
}

void CraftBody::step(double dt, const std::function<dvec3(const dvec3&)>& felt) {
    auto& bi = m_->room.GetBodyInterface();
    for (size_t i = 0; i < m_->loose.size(); ++i)
        bi.AddForce(m_->loose[i], jolt(felt(ours(bi.GetCenterOfMassPosition(m_->loose[i]))) * m_->loose_kg[i]));
    m_->room.Update(float(dt), 1, &m_->temp, &m_->jobs);
}

J::BodyID CraftBody::add_loose(const dvec3& at, const dvec3& half, double mass_kg, const dvec3& vel) {
    J::BodyCreationSettings b(box_shape(half), place(at), J::Quat::sIdentity(), J::EMotionType::Dynamic, MOVING);
    b.mOverrideMassProperties = J::EOverrideMassProperties::CalculateInertia;
    b.mMassPropertiesOverride.mMass = float(mass_kg);
    b.mLinearVelocity = jolt(vel);
    b.mLinearDamping = 0;
    b.mAngularDamping = 0.05f;
    const J::BodyID id = m_->room.GetBodyInterface().CreateAndAddBody(b, J::EActivation::Activate);
    m_->loose.push_back(id);
    m_->loose_kg.push_back(mass_kg);
    return id;
}

dvec3 CraftBody::position(J::BodyID id) const { return ours(m_->room.GetBodyInterface().GetCenterOfMassPosition(id)); }

double CraftBody::ray(const dvec3& from, const dvec3& to) const {
    J::RRayCast r{place(from), jolt(to - from)};
    J::RayCastResult hit;
    return m_->room.GetNarrowPhaseQuery().CastRay(r, hit) ? double(hit.mFraction) : 1.0;
}
