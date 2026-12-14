#include "sim.h"
#include "terrain.h"
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>
#include <algorithm>
#include <chrono>
#include <deque>
#include <future>
#include <stdexcept>
#include <unordered_map>

using glm::dquat;
using glm::dvec3;
namespace J = JPH;

static J::RVec3 place(const dvec3& v) { return {v.x, v.y, v.z}; }
static J::Vec3 jolt(const dvec3& v) { return {float(v.x), float(v.y), float(v.z)}; }
static J::Quat jolt(const dquat& q) { return J::Quat(float(q.x), float(q.y), float(q.z), float(q.w)).Normalized(); }
static dvec3 ours(J::RVec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
static dvec3 ours(J::Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
static dquat ours(J::QuatArg q) { return {q.GetW(), q.GetX(), q.GetY(), q.GetZ()}; }

static constexpr J::ObjectLayer GROUND = 0, MOVING = 1;
static constexpr double FAR = 2000;        // the origin follows when the person is further than this from it
static constexpr double FASTEST = 1e5;     // m/s, Jolt wants a limit

struct Layers final : J::BroadPhaseLayerInterface {
    J::uint GetNumBroadPhaseLayers() const override { return 2; }
    J::BroadPhaseLayer GetBroadPhaseLayer(J::ObjectLayer l) const override { return J::BroadPhaseLayer(J::BroadPhaseLayer::Type(l)); }
};
struct BroadFilter final : J::ObjectVsBroadPhaseLayerFilter {
    bool ShouldCollide(J::ObjectLayer a, J::BroadPhaseLayer b) const override { return a == MOVING || b == J::BroadPhaseLayer(MOVING); }
};
struct PairFilter final : J::ObjectLayerPairFilter {
    bool ShouldCollide(J::ObjectLayer a, J::ObjectLayer b) const override { return a == MOVING || b == MOVING; }
};

static void start_jolt() {
    static const bool once = [] {
        J::RegisterDefaultAllocator();
        J::Factory::sInstance = new J::Factory();
        J::RegisterTypes();
        return true;
    }();
    (void)once;
}

// A patch of ground to stand on, the same triangles as drawn near the camera.
struct Ground {
    J::ShapeRefC shape;
    dvec3 centre;
};
static Ground make_ground(const Body& b, terrain::Key key) {
    const terrain::Mesh m = terrain::build(b, key);
    constexpr int W = terrain::N + 1;
    J::VertexList verts;
    verts.reserve(W * W);
    for (int i = 0; i < W * W; ++i) verts.push_back({m.verts[i].pos.x, m.verts[i].pos.y, m.verts[i].pos.z});
    J::IndexedTriangleList tris;
    tris.reserve(terrain::N * terrain::N * 2);
    for (uint32_t j = 0; j < terrain::N; ++j)
        for (uint32_t i = 0; i < terrain::N; ++i) {
            const uint32_t a = j * W + i;
            tris.push_back({a, a + 1, a + W + 1, 0});
            tris.push_back({a, a + W + 1, a + W, 0});
        }
    J::MeshShapeSettings s(std::move(verts), std::move(tris));
    s.SetEmbedded();
    auto r = s.Create();
    if (r.HasError()) throw std::runtime_error(std::string("ground: ") + r.GetError().c_str());
    return {r.Get(), m.centre};
}

struct Sim::Impl {
    struct Item {
        uint32_t id;
        J::BodyID body;
        Thing::Kind kind;
        glm::vec3 half, color;
        float mass, reach;
        dvec3 pos, old_pos;      // from the origin
        dquat rot, old_rot;
    };
    struct Tile {
        std::future<Ground> coming;
        J::BodyID body;          // once it is there
        dvec3 centre;            // world
        uint64_t used = 0;
    };

    const World& world;
    Stats& stats;
    J::TempAllocatorImpl temp{32 * 1024 * 1024};
    J::JobSystemThreadPool jobs{J::cMaxPhysicsJobs, J::cMaxPhysicsBarriers, 3};
    Layers layers;
    BroadFilter broad;
    PairFilter pairs;
    J::PhysicsSystem physics;
    dvec3 origin;
    uint64_t now = 0;            // steps since the start
    double left = 0;             // time not yet stepped
    uint32_t next_id = 1;
    std::deque<Item> items;
    std::unordered_map<uint64_t, Tile> tiles;
    int coming = 0;

    J::Ref<J::CharacterVirtual> body;
    Walk walk;
    bool jump = false;
    dvec3 ahead{0, 0, -1};       // where the person faces, level with the ground
    double down = 0;             // how far they look below that
    Person was, is;              // feet from the origin

    Impl(const World& w, Stats& s) : world(w), stats(s), origin(w.bodies[0].pos) {
        physics.Init(4096, 0, 16384, 8192, layers, broad, pairs);
        physics.SetGravity(J::Vec3::sZero());   // ours differs from place to place
    }
    ~Impl() {
        body = nullptr;
        for (auto& [id, t] : tiles)
            if (t.coming.valid()) t.coming.wait();
    }

    // ---- ground

    void need(int b, const dvec3& dir, bool at_once) {
        const terrain::Key key = terrain::under(b, dir, terrain::max_level(world.bodies[b]));
        auto it = tiles.find(key.id());
        if (it == tiles.end()) {
            if (coming >= 6 && !at_once) return;   // asked again in the next step
            it = tiles.emplace(key.id(), Tile{}).first;
            it->second.coming = std::async(std::launch::async, make_ground, std::cref(world.bodies[b]), key);
            ++coming;
        }
        Tile& t = it->second;
        t.used = now;
        if (!t.coming.valid()) return;
        if (t.coming.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            if (!at_once) return;
            ++stats.waited;
        }
        const Ground g = t.coming.get();
        --coming;
        t.centre = world.bodies[b].pos + g.centre;
        J::BodyCreationSettings c(g.shape, place(t.centre - origin), J::Quat::sIdentity(), J::EMotionType::Static, GROUND);
        c.mFriction = 0.8f;
        t.body = physics.GetBodyInterface().CreateAndAddBody(c, J::EActivation::DontActivate);
        if (t.body.IsInvalid()) throw std::runtime_error("too many bodies");
    }

    // Asks for the ground that something at `pos` (world) moving with `vel` can touch within `soon` seconds.
    void feel(const dvec3& pos, const dvec3& vel, double reach, double soon) {
        const Body& b = world.nearest(pos);
        const int index = int(&b - world.bodies.data());
        const dvec3 d = pos - b.pos;
        const double r = glm::length(d), speed = glm::length(vel);
        // Cheap first: nothing to ask for high above the highest mountain.
        if (r - b.radius - b.high > reach + speed * soon) return;
        const dvec3 up = d / r;
        const double alt = r - b.radius - b.height(up), margin = reach * 2 + 1.5;
        if (alt > margin + speed * soon * 1.5) return;
        const dvec3 e = glm::normalize(std::abs(up.y) < 0.9 ? glm::cross(up, dvec3(0, 1, 0)) : glm::cross(up, dvec3(1, 0, 0))), f = glm::cross(up, e);
        const double size = b.radius * 1.5 / double(1u << terrain::max_level(b));
        const int along = int(std::ceil(speed * soon / (size * 0.5)));
        const int wide = int(std::ceil((reach + 0.5) / (size * 0.5)));
        for (int k = 0; k <= along; ++k) {
            const double t = along ? soon * k / along : 0;
            const dvec3 p = d + vel * t;
            const bool at_once = speed * t <= speed * STEP * 3 + 1 && alt < margin + speed * STEP * 4;
            for (int i = -wide; i <= wide; ++i)
                for (int j = -wide; j <= wide; ++j)
                    need(index, glm::normalize(p + (e * double(i) + f * double(j)) * ((reach + 0.5) / wide)), at_once);
        }
    }

    void forget_ground() {
        auto& bi = physics.GetBodyInterface();
        for (auto it = tiles.begin(); it != tiles.end();) {
            Tile& t = it->second;
            if (t.used + 240 < now) {
                if (t.coming.valid()) {
                    if (t.coming.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
                        ++it;
                        continue;
                    }
                    t.coming.get();
                    --coming;
                } else {
                    bi.RemoveBody(t.body);
                    bi.DestroyBody(t.body);
                }
                it = tiles.erase(it);
            } else {
                ++it;
            }
        }
    }

    // ---- the origin

    void follow(const dvec3& to) {   // world
        const dvec3 fresh = glm::round(to), by = origin - fresh;
        auto& bi = physics.GetBodyInterface();
        for (Item& i : items) {
            bi.SetPosition(i.body, bi.GetPosition(i.body) + J::RVec3(place(by)), J::EActivation::DontActivate);
            i.pos += by;
            i.old_pos += by;
        }
        origin = fresh;
        for (auto& [id, t] : tiles)
            if (!t.coming.valid()) bi.SetPosition(t.body, place(t.centre - origin), J::EActivation::DontActivate);
        was.feet += by;
        is.feet += by;
        if (body) {
            body->SetPosition(body->GetPosition() + J::RVec3(place(by)));
            refresh();
        }
    }

    // ---- the person

    void refresh() {
        body->RefreshContacts(physics.GetDefaultBroadPhaseLayerFilter(MOVING), physics.GetDefaultLayerFilter(MOVING), {}, {}, temp);
    }

    void step_person() {
        const double dt = STEP;
        dvec3 feet = ours(body->GetPosition()), vel = ours(body->GetLinearVelocity());
        const dvec3 g = world.gravity(origin + feet);
        // Up is against gravity; far from everything it stays what it was.
        const dvec3 up = glm::length(g) > 1e-3 ? -glm::normalize(g) : is.up;
        ahead = glm::normalize(ahead - up * glm::dot(ahead, up));
        const dvec3 right = glm::cross(ahead, up);

        body->SetUp(jolt(up));
        body->SetRotation(jolt(glm::quat_cast(glm::dmat3(right, up, -ahead))));
        body->UpdateGroundVelocity();

        dvec3 wish = right * walk.move.x + ahead * walk.move.y;
        if (glm::length(wish) > 1) wish = glm::normalize(wish);
        wish *= walk.run ? 7.0 : 3.2;

        const dvec3 under = ours(body->GetGroundVelocity());
        const bool stands = body->GetGroundState() == J::CharacterBase::EGroundState::OnGround && glm::dot(vel - under, up) < 0.2;
        dvec3 level(0);   // the same without the rise of the slope
        if (stands) {
            // Feet push no harder than their grip, which goes with weight: on the moon one starts and stops slowly.
            dvec3 slide = vel - under;
            slide -= up * glm::dot(slide, up);
            const dvec3 change = wish - slide;
            const double most = (2.0 + 2.5 * glm::length(g)) * dt, size = glm::length(change);
            vel = under + slide + (size > most ? change * (most / size) : change);
            level = vel;
            if (jump) vel += up * 3.3;
            else {
                // Along the slope rather than into it, so hills take no speed.
                const dvec3 gn = ours(body->GetGroundNormal()), flat = vel - under;
                vel -= up * (glm::dot(flat, gn) / std::max(glm::dot(gn, up), 0.5));
            }
        } else {
            // In the air only a little can be changed, and never to go faster than one could run.
            const dvec3 flat = vel - up * glm::dot(vel, up);
            if (glm::length(wish) > 0 && glm::dot(flat, glm::normalize(wish)) < glm::length(wish)) vel += wish * (0.5 * dt);
        }
        // On the ground weight only presses down on it; its pull along a slope is held by the feet.
        const dvec3 n = ours(body->GetGroundNormal());
        vel += (stands ? n * std::min(glm::dot(g, n), 0.0) : g) * dt;
        body->SetLinearVelocity(jolt(vel));

        J::CharacterVirtual::ExtendedUpdateSettings s;
        s.mStickToFloorStepDown = J::Vec3::sZero();   // done below, also when going uphill
        s.mWalkStairsStepUp = jolt(up * 0.35);
        const bool leaps = stands && jump;
        jump = false;
        const dvec3 before = feet;
        body->ExtendedUpdate(float(dt), jolt(g), s, physics.GetDefaultBroadPhaseLayerFilter(MOVING), physics.GetDefaultLayerFilter(MOVING), {}, {}, temp);
        if (stands && !leaps && body->GetGroundState() != J::CharacterBase::EGroundState::OnGround)
            body->StickToFloor(jolt(up * -0.3), physics.GetDefaultBroadPhaseLayerFilter(MOVING), physics.GetDefaultLayerFilter(MOVING), {}, {}, temp);

        feet = ours(body->GetPosition());
        // What stops the body also takes its speed: go on with what it really moved, never more than it wanted.
        const dvec3 moved = (feet - before) / dt;
        if (stands && !leaps) {
            const dvec3 want = level - under;
            dvec3 got = moved - under;
            got -= up * glm::dot(got, up);   // steps and slopes are no jumps
            const double share = glm::length(want) > 1e-6 ? glm::dot(got, want) / glm::dot(want, want) : 1;
            vel = share < 0.7 ? under + got * std::min(1.0, glm::length(want) / std::max(glm::length(got), 1e-9)) : level;
        } else {
            const double most = glm::length(vel), got = glm::length(moved);
            vel = got > most ? moved * (most / got) : moved;
        }
        body->SetLinearVelocity(jolt(vel));

        // Should the ground ever be missed, stand on it again.
        const Body& b = world.nearest(origin + feet);
        const double alt = b.altitude(origin + feet);
        if (alt < -1) {
            body->SetPosition(place(feet + up * (0.1 - alt)));
            body->SetLinearVelocity(J::Vec3::sZero());
            ++stats.rescued;
        }
        was = is;
        is = look();
    }

    Person look() const {
        Person p;
        p.feet = ours(body->GetPosition());
        p.vel = ours(body->GetLinearVelocity());
        p.up = ours(body->GetUp());
        p.on_ground = body->GetGroundState() == J::CharacterBase::EGroundState::OnGround;
        const dvec3 a = glm::normalize(ahead - p.up * glm::dot(ahead, p.up));
        p.rot = glm::normalize(glm::quat_cast(glm::dmat3(glm::cross(a, p.up), p.up, -a)) * glm::angleAxis(-down, dvec3(1, 0, 0)));
        p.eyes = p.feet + p.up * EYES;
        return p;
    }

    // ---- all together

    void step() {
        const auto t0 = std::chrono::steady_clock::now();
        ++now;
        auto& bi = physics.GetBodyInterface();
        if (body && glm::length(ours(body->GetPosition())) > FAR) follow(origin + ours(body->GetPosition()));

        const bool all = now % 60 == 0;   // sleeping things only keep their ground
        stats.awake = 0;
        for (Item& i : items) {
            const bool active = bi.IsActive(i.body);
            if (!active && !all) continue;
            const dvec3 pos = origin + ours(bi.GetPosition(i.body)), vel = ours(bi.GetLinearVelocity(i.body));
            feel(pos, vel, i.reach, 0.5);
            if (!active) continue;
            ++stats.awake;
            const dvec3 g = world.gravity(pos);
            J::BodyLockWrite lock(physics.GetBodyLockInterface(), i.body);
            if (lock.Succeeded()) lock.GetBody().AddForce(jolt(g * double(i.mass)));   // wakes nothing up
        }
        if (body) {
            feel(origin + ours(body->GetPosition()), ours(body->GetLinearVelocity()), TALL, 2);
            step_person();
        }
        const auto error = physics.Update(float(STEP), 1, &temp, &jobs);
        if (error != J::EPhysicsUpdateError::None) throw std::runtime_error("physics ran out of room");

        for (Item& i : items) {
            i.old_pos = i.pos;
            i.old_rot = i.rot;
            if (!bi.IsActive(i.body) && !all) continue;
            J::RVec3 p;
            J::Quat q;
            bi.GetPositionAndRotation(i.body, p, q);
            i.pos = ours(p);
            i.rot = ours(q);
            const Body& b = world.nearest(origin + i.pos);
            const dvec3 d = origin + i.pos - b.pos;
            const double r = glm::length(d);
            if (r < b.radius + b.high) {
                const double alt = r - b.radius - b.height(d / r);
                if (alt < -i.reach - 0.5) {
                    i.pos += d / r * (i.reach + 0.1 - alt);
                    bi.SetPosition(i.body, place(i.pos), J::EActivation::Activate);
                    bi.SetLinearVelocity(i.body, J::Vec3::sZero());
                    i.old_pos = i.pos;
                    ++stats.rescued;
                }
            }
        }
        if (all) forget_ground();
        stats.things = items.size();
        stats.tiles = tiles.size();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        stats.ms += (ms - stats.ms) * 0.05;
    }

    void drop(const Item& i) {
        auto& bi = physics.GetBodyInterface();
        bi.RemoveBody(i.body);
        bi.DestroyBody(i.body);
    }
};

Sim::Sim(const World& world) {
    start_jolt();
    in_ = std::make_unique<Impl>(world, stats);
}
Sim::~Sim() = default;

void Sim::step() { in_->step(); }

void Sim::advance(double seconds) {
    in_->left += std::min(seconds, 0.1);   // after a long pause time is lost rather than caught up
    while (in_->left >= STEP) {
        in_->left -= STEP;
        in_->step();
    }
}

uint32_t Sim::add(const ThingSpec& s) {
    Impl& in = *in_;
    if (in.items.size() >= MOST) {
        in.drop(in.items.front());
        in.items.pop_front();
    }
    if (in.items.empty() && !in.body) in.follow(s.pos);
    J::ShapeRefC shape;
    if (s.kind == Thing::Ball)
        shape = new J::SphereShape(s.half.x);
    else
        shape = new J::BoxShape({s.half.x, s.half.y, s.half.z}, std::min(0.03f, 0.2f * std::min({s.half.x, s.half.y, s.half.z})));
    J::BodyCreationSettings c(shape, place(s.pos - in.origin), jolt(s.rot), J::EMotionType::Dynamic, MOVING);
    const float volume = s.kind == Thing::Ball ? 4.18879f * s.half.x * s.half.x * s.half.x : 8 * s.half.x * s.half.y * s.half.z;
    c.mOverrideMassProperties = J::EOverrideMassProperties::CalculateInertia;
    c.mMassPropertiesOverride.mMass = volume * s.density;
    c.mLinearVelocity = jolt(s.vel);
    c.mMaxLinearVelocity = float(FASTEST);
    c.mLinearDamping = 0;                      // space has no friction; air comes later
    c.mAngularDamping = s.kind == Thing::Ball ? 0.3f : 0.02f;   // a ball on loose ground does not roll for ever
    c.mFriction = 0.6f;
    c.mRestitution = s.kind == Thing::Ball ? 0.45f : 0.1f;
    c.mMotionQuality = J::EMotionQuality::LinearCast;   // nothing slips through the ground, however fast
    c.mEnhancedInternalEdgeRemoval = true;
    Impl::Item i;
    i.id = in.next_id++;
    i.body = in.physics.GetBodyInterface().CreateAndAddBody(c, J::EActivation::Activate);
    if (i.body.IsInvalid()) throw std::runtime_error("too many bodies");
    i.kind = s.kind;
    i.half = s.half;
    i.color = s.color;
    i.mass = volume * s.density;
    i.reach = s.kind == Thing::Ball ? s.half.x : glm::length(s.half);
    i.pos = i.old_pos = s.pos - in.origin;
    i.rot = i.old_rot = s.rot;
    in.items.push_back(i);
    return i.id;
}

void Sim::clear() {
    for (const auto& i : in_->items) in_->drop(i);
    in_->items.clear();
}

std::vector<Thing> Sim::things() const {
    const Impl& in = *in_;
    const double t = in.left / STEP;
    std::vector<Thing> out;
    out.reserve(in.items.size());
    for (const auto& i : in.items)
        out.push_back({i.kind, i.id, in.origin + glm::mix(i.old_pos, i.pos, t), glm::slerp(i.old_rot, i.rot, t), i.half, i.color, i.mass,
                       !in.physics.GetBodyInterface().IsActive(i.body)});
    return out;
}

Thing Sim::thing(uint32_t id) const {
    const Impl& in = *in_;
    for (const auto& i : in.items)
        if (i.id == id)
            return {i.kind, i.id, in.origin + i.pos, i.rot, i.half, i.color, i.mass, !in.physics.GetBodyInterface().IsActive(i.body)};
    throw std::runtime_error("no such thing");
}

void Sim::enter(const dvec3& feet, const dvec3& forward, const dvec3& vel) {
    Impl& in = *in_;
    in.body = nullptr;
    in.follow(feet);
    J::CharacterVirtualSettings s;
    // The capsule stands on its lower end, so the place of the body is between the feet.
    const J::ShapeRefC shape = J::RotatedTranslatedShapeSettings(J::Vec3(0, float(TALL / 2), 0), J::Quat::sIdentity(),
                                                                 new J::CapsuleShape(float(TALL / 2 - WIDE), float(WIDE))).Create().Get();
    s.mShape = shape;
    s.mInnerBodyShape = shape;                 // thrown things hit the person
    s.mInnerBodyLayer = MOVING;
    s.mMass = 80;
    s.mMaxStrength = 350;
    s.mMaxSlopeAngle = J::DegreesToRadians(50);
    s.mSupportingVolume = J::Plane(J::Vec3::sAxisY(), -float(WIDE));   // only what is under the round end carries
    const dvec3 g = in.world.gravity(feet);
    const dvec3 up = glm::length(g) > 1e-3 ? -glm::normalize(g) : dvec3(0, 1, 0);
    dvec3 level = forward - up * glm::dot(forward, up);
    if (glm::length(level) < 1e-3) level = std::abs(up.y) < 0.9 ? glm::cross(up, dvec3(0, 1, 0)) : glm::cross(up, dvec3(1, 0, 0));
    in.ahead = glm::normalize(level);
    in.down = -std::asin(glm::clamp(glm::dot(glm::normalize(forward), up), -0.99, 0.99));
    s.mUp = jolt(up);
    in.body = new J::CharacterVirtual(&s, place(feet - in.origin), J::Quat::sIdentity(), 0, &in.physics);
    in.body->SetLinearVelocity(jolt(vel));
    in.walk = {};
    in.jump = false;
    in.feel(feet, vel, TALL, 2);
    in.was = in.is = in.look();
}

void Sim::leave() { in_->body = nullptr; }
bool Sim::present() const { return in_->body != nullptr; }

void Sim::want(const Walk& w) {
    Impl& in = *in_;
    in.walk = w;
    in.jump |= w.jump;   // held until a step has seen it
    if (!in.body) return;
    in.ahead = glm::angleAxis(-w.look.x, in.is.up) * in.ahead;
    in.down = glm::clamp(in.down + w.look.y, -1.5, 1.5);
    // Looking around does not wait for the next step.
    in.is.rot = in.look().rot;
}

Person Sim::person_now() const {
    Person p = in_->is;
    p.feet += in_->origin;
    p.eyes += in_->origin;
    return p;
}

Person Sim::person() const {
    Person p = in_->is;
    const double t = in_->left / STEP;
    p.feet = in_->origin + glm::mix(in_->was.feet, in_->is.feet, t);
    p.eyes = p.feet + p.up * EYES;
    return p;
}
