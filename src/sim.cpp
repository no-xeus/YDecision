#include "sim.h"
#include "proxy_jolt.h"
#include "vessel.h"
#include "terrain.h"
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/MutableCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>
#include <algorithm>
#include <chrono>
#include <deque>
#include <functional>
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

// PERSON is the body that thrown things hit. It must not touch the ship, which it would push with endless strength; the
// person's own steps already take care of that.
static constexpr J::ObjectLayer GROUND = 0, MOVING = 1, PERSON = 2, SHIP = 3, RESIDENT = 4;
static constexpr double FAR = 2000;        // the origin follows when the person is further than this from it
static constexpr double AWAY = 60e3;       // what is further than this from the person waits, unmoving, until they come back
static constexpr double PERSON_MASS = 80;
static constexpr double FASTEST = 1e5;     // m/s, Jolt wants a limit

struct Layers final : J::BroadPhaseLayerInterface {
    J::uint GetNumBroadPhaseLayers() const override { return 2; }
    J::BroadPhaseLayer GetBroadPhaseLayer(J::ObjectLayer l) const override { return J::BroadPhaseLayer(l == GROUND ? 0 : 1); }
};
struct BroadFilter final : J::ObjectVsBroadPhaseLayerFilter {
    bool ShouldCollide(J::ObjectLayer a, J::BroadPhaseLayer b) const override { return a != GROUND || b == J::BroadPhaseLayer(1); }
};
struct PairFilter final : J::ObjectLayerPairFilter {
    bool ShouldCollide(J::ObjectLayer a, J::ObjectLayer b) const override {
        if (a > b) std::swap(a, b);
        if (b == RESIDENT) return a == MOVING;
        return b != GROUND && !(a == PERSON && b == SHIP) && !(a == SHIP && b == SHIP) && !(a == GROUND && b == PERSON);
    }
};

void start_jolt() {   // also for asset proxies, src/proxy.cpp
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
    double build_ms;
};
static Ground make_ground(const Body& b, terrain::Key key) {
    auto start=std::chrono::steady_clock::now();
    const terrain::Mesh m = terrain::build(b, key);
    constexpr int W = terrain::N + 1;
    J::VertexList verts;
    verts.reserve(W * W);
    for (int i = 0; i < W * W; ++i) verts.push_back({m.verts[i].pos.x, m.verts[i].pos.y, m.verts[i].pos.z});
    J::IndexedTriangleList tris;
    // Use the surface prefix of the shared draw template, never the skirts.
    static const auto indices=terrain::indices();
    constexpr size_t count=terrain::N*terrain::N*2;
    tris.reserve(count);
    for (size_t i=0;i<3*count;i+=3)
        tris.push_back({indices[i],indices[i+1],indices[i+2],0});
    J::MeshShapeSettings s(std::move(verts), std::move(tris));
    s.SetEmbedded();
    auto r = s.Create();
    if (r.HasError()) throw std::runtime_error(std::string("ground: ") + r.GetError().c_str());
    return {r.Get(), m.centre, std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()};
}

struct Sim::Impl {
    struct Item {
        uint32_t id;
        J::BodyID body;
        Thing::Kind kind;
        glm::vec3 half, color;
        float mass, reach;
        dvec3 pos, old_pos;      // from the origin, or in the ship when aboard
        dquat rot, old_rot;
        bool aboard = false;
        bool away = false;       // has no body now
        dvec3 vel{0}, spin{0};   // kept while away
        std::shared_ptr<const Proxy> proxy;   // an asset's collision instead of a box or ball
        uint32_t asset = 0;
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
    J::PhysicsSystem physics, room;      // the world, and the inside of the ship
    struct Fixture {
        J::BodyID body;
        dvec3 centre;
    };
    std::vector<Fixture> buildings, pedestrians, props;
    std::vector<Fixed> props_given;
    std::vector<Thing> previous;
    dvec3 origin, drift{0};              // places and speeds in `physics` count from these
    uint64_t now = 0;            // steps since the start
    double left = 0;             // time not yet stepped
    uint32_t next_id = 1;
    std::deque<Item> items;
    std::unordered_map<uint64_t, Tile> tiles;
    std::shared_ptr<const Scars> scars;
    int coming = 0;

    J::Ref<J::CharacterVirtual> body;
    Walk walk;
    bool jump = false;
    double hindered = 0;         // seconds something has been in the way
    dvec3 wished{0};             // speed over the ground
    double grip = 0;             // how fast it can change
    dvec3 ahead{0, 0, -1};       // where the person faces, level with the ground
    double down = 0;             // how far they look below that
    Person was, is;              // feet from the origin, or in the ship when aboard
    bool aboard = false, seated = false;
    dvec3 seat_look{0};          // right, down
    dvec3 shift{0};              // and of the way of the eyes
    dquat lean{1, 0, 0, 0};      // what is left of the turn of the view when gravity changed at the ramp

    struct {
        uint32_t id = 0;
        Grip grip{};
        double far = 0, wish = 0;   // from the eyes to the middle of the thing, now and as asked for
        dquat rot{1, 0, 0, 0};   // against the way the person stands
        double strain = 0;
    } hold;

    std::optional<dvec3> crash;
    struct Ship {
        bool crashArmed = true;
        J::BodyID body;
        bool waits = false;      // far away from the person
        J::Ref<J::MutableCompoundShape> shape;
        J::uint ramp_part = 0, door_part = 0;
        J::BodyID ramp_inside, door_inside;
        dvec3 com{0};
        dvec3 pos{0}, old_pos{0}, vel{0}, spin{0}, pull{0};   // pos from the origin; pull: what loose mass aboard feels
        dquat rot{1, 0, 0, 0}, old_rot{1, 0, 0, 0};
        double mass = ship::MASS, height = 0, air_lift = 0, jet_lift = 0;
        double ramp = ship::RAMP_SHUT, door = 0, gear = 1;    // angle, share, share
        bool ramp_open = false, door_open = false;
        struct Leg {
            bool touches = false;
            dvec3 anchor{0};     // world: where the foot grips
            double in = 0;       // pressed together, metres
        } legs[ship::LEGS];
        ship::Computer computer;
        ship::Pilot pilot;
    };
    std::unique_ptr<Ship> ship;

    // An SDK ship (src/vessel.h): its own motion in world coordinates, its exterior a kinematic body here, its rooms a
    // Jolt space of their own (CraftBody) that the person moves into when aboard.
    std::unique_ptr<Vessel> craft;
    J::BodyID craft_ext;
    bool in_craft = false;
    Vessel::Seat craft_seat;

    J::PhysicsSystem& pspace() { return in_craft ? craft->body().room() : space(aboard); }
    const J::PhysicsSystem& pspace() const { return in_craft ? craft->body().room() : space(aboard); }

    Impl(const World& w, Stats& s) : world(w), stats(s), origin(w.bodies[0].pos) {
        physics.Init(4096, 0, 16384, 8192, layers, broad, pairs);
        physics.SetGravity(J::Vec3::sZero());   // ours differs from place to place
        room.Init(1024, 0, 8192, 4096, layers, broad, pairs);
        room.SetGravity({0, -float(ship::ROOM_GRAVITY), 0});
    }
    ~Impl() {
        body = nullptr;
        for (auto& [id, t] : tiles)
            if (t.coming.valid()) t.coming.wait();
    }

    J::PhysicsSystem& space(bool in_ship) { return in_ship ? room : physics; }
    const J::PhysicsSystem& space(bool in_ship) const { return in_ship ? room : physics; }

    // Between the ship's axes and places from the origin.
    dvec3 out_of(const dvec3& p) const { return ship->pos + ship->rot * p; }
    dvec3 into(const dvec3& p) const { return glm::conjugate(ship->rot) * (p - ship->pos); }
    dvec3 ship_speed(const dvec3& p) const { return ship->vel + glm::cross(ship->spin, p - out_of(ship->com)); }   // of a point that rides along
    // `slack` keeps what stands on the sill from changing to and fro.
    bool in_room(const dvec3& p, double slack) const {
        if (!ship) return false;
        const dvec3 l = into(p);
        return glm::all(glm::greaterThan(l, ship::ROOM_LOW - dvec3(0.1, 0.1, 0.1))) && glm::all(glm::lessThan(l, ship::ROOM_HIGH + dvec3(0.1, 0.1, slack)));
    }

    // ---- ground

    void need(int b, const dvec3& dir, bool at_once) {
        const terrain::Key key = terrain::under(b, dir, terrain::max_level(world.bodies[b]));
        auto it = tiles.find(key.id());
        if (it == tiles.end()) {
            if (coming >= 6 && !at_once) return;   // asked again in the next step
            it = tiles.emplace(key.id(), Tile{}).first;
            it->second.coming = std::async(std::launch::async, make_ground, world.bodies[b], key);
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
        stats.collision_ms+=g.build_ms;
        ++stats.built;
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

    void forget_ground(bool reset=false) {
        auto& bi = physics.GetBodyInterface();
        for (auto it = tiles.begin(); it != tiles.end();) {
            Tile& t = it->second;
            if (reset || t.used + 240 < now) {
                if (t.coming.valid()) {
                    if (!reset && t.coming.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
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
            if (i.aboard) continue;
            if (!i.away) bi.SetPosition(i.body, bi.GetPosition(i.body) + J::RVec3(place(by)), J::EActivation::DontActivate);
            i.pos += by;
            i.old_pos += by;
        }
        origin = fresh;
        for (const auto* group : {&buildings, &pedestrians, &props})
            for (const Fixture& f : *group)
                bi.SetPosition(f.body, place(f.centre - origin), J::EActivation::DontActivate);
        for (auto& [id, t] : tiles)
            if (!t.coming.valid()) bi.SetPosition(t.body, place(t.centre - origin), J::EActivation::DontActivate);
        if (ship) {
            bi.SetPosition(ship->body, bi.GetPosition(ship->body) + J::RVec3(place(by)), J::EActivation::DontActivate);
            ship->pos += by;
            ship->old_pos += by;
        }
        part_with_far();
        if (aboard || in_craft) return;
        was.feet += by;
        is.feet += by;
        if (body) {
            body->SetPosition(body->GetPosition() + J::RVec3(place(by)));
            refresh();
        }
    }

    // In orbit one moves 26 m in a step and would run into whatever floats ahead before that has moved as well. So high
    // above all ground the origin itself flies along, and only speeds against each other are left.
    void drift_with(const dvec3& speed) {   // world
        const dvec3 by = drift - speed;
        drift = speed;
        if (by == dvec3(0)) return;
        auto& bi = physics.GetBodyInterface();
        for (Item& i : items)
            if (!i.aboard && !i.away) bi.SetLinearVelocity(i.body, bi.GetLinearVelocity(i.body) + jolt(by));   // wakes it
        if (ship) {
            ship->vel += by;
            if (!ship->waits) bi.SetLinearVelocity(ship->body, jolt(ship->vel));
        }
        if (body && !aboard && !in_craft) {
            body->SetLinearVelocity(body->GetLinearVelocity() + jolt(by));
            was.vel += by;
            is.vel += by;
        }
    }
    void choose_drift() {
        const bool with_ship = ship && (aboard || !body);
        if (!with_ship && !body) return;
        dvec3 p = origin + (with_ship ? ship->pos : ours(body->GetPosition()));
        dvec3 v = with_ship ? ship->vel : ours(body->GetLinearVelocity());
        if (in_craft) p = craft->frame().pos, v = craft->frame().vel - drift;
        const Body& b = world.nearest(p);
        const double high = glm::length(p - b.pos) - b.radius - b.high;
        const bool on = drift != dvec3(0);
        if (high < AWAY + (on ? 0 : 5e3)) drift_with(dvec3(0));   // everything here could be near the ground
        else if (glm::length(v) > 20) drift_with(drift + v);
    }
    void go_along() {   // after each step
        if (drift == dvec3(0)) return;
        // Far from the sun the origin cannot take every bit of a step: what waits moves back by what it really took.
        const dvec3 was = origin;
        origin += drift * STEP;
        const dvec3 by = origin - was;
        for (Item& i : items)
            if (i.away) i.pos -= by, i.old_pos = i.pos;
        if (ship && ship->waits) ship->pos -= by, ship->old_pos = ship->pos;
    }
    dvec3 base() const { return origin - drift * (STEP - left); }   // of the picture, between the last two steps

    // Jolt sorts bodies in floats, so far away they would all seem to touch. What is left behind waits without a body.
    void part_with_far() {
        if (!body && !ship) return;   // nobody to be far from
        auto& bi = physics.GetBodyInterface();
        for (Item& i : items) {
            if (i.aboard) continue;
            const double d = glm::length(i.pos);
            if (!i.away && d > AWAY) {
                i.vel = drift + ours(bi.GetLinearVelocity(i.body));
                i.spin = ours(bi.GetAngularVelocity(i.body));
                drop(i);
                i.away = true;
                i.old_pos = i.pos;
                i.old_rot = i.rot;
            } else if (i.away && d < AWAY * 0.8) {
                i.away = false;
                i.body = make_body(i, i.pos, i.rot, i.vel - drift, i.spin);
            }
        }
        if (!ship) return;
        const bool waits = body && !aboard && glm::length(ship->pos) > AWAY * (ship->waits ? 0.8 : 1);
        if (waits == ship->waits) return;
        ship->waits = waits;
        if (waits) {
            ship->old_pos = ship->pos;
            ship->old_rot = ship->rot;
            bi.DeactivateBody(ship->body);
        } else {
            bi.ActivateBody(ship->body);
            bi.SetLinearAndAngularVelocity(ship->body, jolt(ship->vel), jolt(ship->spin));
        }
    }

    // Speed after one step of air resistance; `area` with the shape's factor. Written so that it can only slow down.
    dvec3 brake(const dvec3& vel, double area, double mass, const dvec3& at) const {
        const double air = world.air(at);
        return air > 0 ? vel / (1 + 0.5 * air * area * glm::length(vel) * STEP / mass) : vel;
    }

    // ---- the person

    void make_person(const dvec3& feet, const dvec3& up, const dvec3& vel) {
        J::CharacterVirtualSettings s;
        // The capsule stands on its lower end, so the place of the body is between the feet.
        const J::ShapeRefC shape = J::RotatedTranslatedShapeSettings(J::Vec3(0, float(TALL / 2), 0), J::Quat::sIdentity(),
                                                                     new J::CapsuleShape(float(TALL / 2 - WIDE), float(WIDE))).Create().Get();
        s.mShape = shape;
        s.mInnerBodyShape = shape;             // thrown things hit the person
        s.mInnerBodyLayer = PERSON;
        s.mMass = 80;
        s.mMaxStrength = 350;
        s.mMaxSlopeAngle = J::DegreesToRadians(50);
        s.mSupportingVolume = J::Plane(J::Vec3::sAxisY(), -float(WIDE));   // only what is under the round end carries
        s.mUp = jolt(up);
        body = nullptr;                        // out of the old space first
        body = new J::CharacterVirtual(&s, place(feet), J::Quat::sIdentity(), 0, &pspace());
        body->SetLinearVelocity(jolt(vel));
    }

    // Through the ramp, to the other world. Place and speed stay; only "down" changes, and the view follows gently. The body
    // turns about its middle: about the feet it would end up in the ceiling of a ship that lies on its back.
    void change_space(bool in) {
        const Person old = look();
        const dquat seen = old.rot, to = in ? glm::conjugate(ship->rot) : ship->rot;
        const dvec3 feet = ours(body->GetPosition()), vel = ours(body->GetLinearVelocity());
        const dvec3 mid = feet + old.up * (TALL / 2), there = in ? into(mid) : out_of(mid), eyes = in ? into(old.eyes) : out_of(old.eyes);
        const dvec3 speed = in ? to * (vel - ship_speed(mid)) : to * vel + ship_speed(there);
        ahead = to * ahead;
        aboard = in;
        const dvec3 g = in ? dvec3(0, -1, 0) : world.gravity(origin + there);
        const dvec3 up = glm::length(g) > 1e-3 ? -glm::normalize(g) : to * is.up;
        make_person(there - up * (TALL / 2), up, speed);
        refresh();
        lean = dquat(1, 0, 0, 0);
        shift = dvec3(0);
        lean = glm::normalize(to * seen * glm::conjugate(look().rot));
        shift = eyes - look().eyes;
        was = is = look();
    }

    void refresh() {
        body->RefreshContacts(pspace().GetDefaultBroadPhaseLayerFilter(MOVING), pspace().GetDefaultLayerFilter(MOVING), {}, {}, temp);
    }

    void step_person() {
        const double dt = STEP;
        dvec3 feet = ours(body->GetPosition()), vel = ours(body->GetLinearVelocity());
        dvec3 g = in_craft ? craft->felt(feet + is.up * (TALL / 2)) : aboard ? dvec3(0, -ship::ROOM_GRAVITY, 0) : world.gravity(origin + feet);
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

        wished = wish;
        grip = 2.0 + 2.5 * glm::length(g);
        const dvec3 under = ours(body->GetGroundVelocity());
        const bool stands = body->GetGroundState() == J::CharacterBase::EGroundState::OnGround && glm::dot(vel - under, up) < 0.2;
        dvec3 level(0);   // the same without the rise of the slope
        if (stands) {
            // Feet push no harder than their grip, which goes with weight: on the moon one starts and stops slowly.
            dvec3 slide = vel - under;
            slide -= up * glm::dot(slide, up);
            const dvec3 change = wish - slide;
            const double most = grip * dt, size = glm::length(change);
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
        if (!aboard && !in_craft && !stands) vel = brake(vel + drift, 0.45, PERSON_MASS, origin + feet) - drift;
        vel += (stands ? n * std::min(glm::dot(g, n), 0.0) : g) * dt;
        body->SetLinearVelocity(jolt(vel));

        J::CharacterVirtual::ExtendedUpdateSettings s;
        s.mStickToFloorStepDown = J::Vec3::sZero();   // done below, also when going uphill
        s.mWalkStairsStepUp = jolt(up * 0.35);
        const bool leaps = stands && jump;
        jump = false;
        const dvec3 before = feet;
        body->ExtendedUpdate(float(dt), jolt(g), s, pspace().GetDefaultBroadPhaseLayerFilter(MOVING), pspace().GetDefaultLayerFilter(MOVING), {}, {}, temp);
        if (stands && !leaps && body->GetGroundState() != J::CharacterBase::EGroundState::OnGround)
            body->StickToFloor(jolt(up * -0.3), pspace().GetDefaultBroadPhaseLayerFilter(MOVING), pspace().GetDefaultLayerFilter(MOVING), {}, {}, temp);

        feet = ours(body->GetPosition());
        // What stops the body also takes its speed: go on with what it really moved, never more than it wanted.
        const dvec3 moved = (feet - before) / dt;
        if (stands && !leaps) {
            const dvec3 want = level - under;
            dvec3 got = moved - under;
            got -= up * glm::dot(got, up);   // steps and slopes are no jumps
            const double share = glm::length(want) > 1e-6 ? glm::dot(got, want) / glm::dot(want, want) : 1;
            // Only when it lasts: the edge of a step is no wall.
            hindered = share < 0.7 ? hindered + dt : 0;
            vel = hindered > 0.12 ? under + got * std::min(1.0, glm::length(want) / std::max(glm::length(got), 1e-9)) : level;
        } else {
            const double most = glm::length(vel), got = glm::length(moved);
            vel = got > most ? moved * (most / got) : moved;
        }
        body->SetLinearVelocity(jolt(vel));

        // Should the ground ever be missed, stand on it again.
        const Body& b = world.nearest(origin + feet);
        const double alt = aboard || in_craft ? 0 : b.altitude(origin + feet);
        if (alt < -1) {
            body->SetPosition(place(feet + up * (0.1 - alt)));
            body->SetLinearVelocity(J::Vec3::sZero());
            ++stats.rescued;
        }
        lean = glm::slerp(lean, dquat(1, 0, 0, 0), 1 - std::exp(-6 * dt));
        shift *= std::exp(-6 * dt);
        was = is;
        is = look();
        const dvec3 mid = feet + is.up * (TALL / 2);
        if (in_craft) return;   // in and out of an SDK ship only through its exterior openings (Sim::board_craft)
        if (ship && !aboard && in_room(mid, -0.3)) change_space(true);
        else if (aboard && !in_room(out_of(mid), 0.25)) change_space(false);
    }

    Person look() const {
        Person p;
        p.feet = ours(body->GetPosition());
        p.vel = ours(body->GetLinearVelocity());
        p.up = ours(body->GetUp());
        p.on_ground = body->GetGroundState() == J::CharacterBase::EGroundState::OnGround;
        const dvec3 a = glm::normalize(ahead - p.up * glm::dot(ahead, p.up));
        p.rot = glm::normalize(glm::quat_cast(glm::dmat3(glm::cross(a, p.up), p.up, -a)) * glm::angleAxis(-down, dvec3(1, 0, 0)));
        p.rot = glm::normalize(lean * p.rot);
        p.eyes = p.feet + p.up * EYES + shift;
        p.aboard = aboard || in_craft;
        p.going = p.on_ground ? p.vel - ours(body->GetGroundVelocity()) : p.vel;
        p.wish = wished;
        p.grip = grip;
        return p;
    }

    // ---- things

    J::BodyID make_body(const Item& i, const dvec3& pos, const dquat& rot, const dvec3& vel, const dvec3& spin) {
        J::ShapeRefC shape;
        if (i.proxy)
            shape = i.proxy->jolt->shape;
        else if (i.kind == Thing::Ball)
            shape = new J::SphereShape(i.half.x);
        else
            shape = new J::BoxShape({i.half.x, i.half.y, i.half.z}, std::min(0.03f, 0.2f * std::min({i.half.x, i.half.y, i.half.z})));
        J::BodyCreationSettings c(shape, place(pos), jolt(rot), J::EMotionType::Dynamic, MOVING);
        c.mOverrideMassProperties = J::EOverrideMassProperties::CalculateInertia;
        c.mMassPropertiesOverride.mMass = i.mass;
        c.mLinearVelocity = jolt(vel);
        c.mAngularVelocity = jolt(spin);
        c.mMaxLinearVelocity = float(FASTEST);
        c.mLinearDamping = 0;                  // space has no friction; air is added where there is any
        c.mAngularDamping = i.kind == Thing::Ball ? 0.3f : 0.02f;   // a ball on loose ground does not roll for ever
        c.mFriction = 0.6f;
        c.mRestitution = i.kind == Thing::Ball ? 0.45f : 0.1f;
        c.mMotionQuality = J::EMotionQuality::LinearCast;   // nothing slips through the ground, however fast
        c.mEnhancedInternalEdgeRemoval = true;
        const J::BodyID id = space(i.aboard).GetBodyInterface().CreateAndAddBody(c, J::EActivation::Activate);
        if (id.IsInvalid()) throw std::runtime_error("too many bodies");
        return id;
    }

    void change_space(Item& i, bool in) {
        auto& bi = space(i.aboard).GetBodyInterface();
        const dvec3 pos = ours(bi.GetPosition(i.body)), vel = ours(bi.GetLinearVelocity(i.body)), spin = ours(bi.GetAngularVelocity(i.body));
        const dquat rot = ours(bi.GetRotation(i.body)), to = in ? glm::conjugate(ship->rot) : ship->rot;
        drop(i);
        i.aboard = in;
        const dvec3 there = in ? into(pos) : out_of(pos);
        i.old_pos = in ? into(i.old_pos) : out_of(i.old_pos);
        i.old_rot = to * i.old_rot;
        i.pos = there;
        i.rot = to * rot;
        i.body = make_body(i, there, i.rot, in ? to * (vel - ship_speed(pos)) : to * vel + ship_speed(there), in ? to * (spin - ship->spin) : to * spin + ship->spin);
    }

    // ---- holding

    Item* find(uint32_t id) {
        for (Item& i : items)
            if (i.id == id) return &i;
        return nullptr;
    }
    // From the space the person is in to another one: how it is turned, where the eyes are, how fast they go.
    dquat turned(bool in) const { return in == aboard ? dquat(1, 0, 0, 0) : in ? glm::conjugate(ship->rot) : ship->rot; }
    dvec3 eyes_in(bool in) const { return in == aboard ? is.eyes : in ? into(is.eyes) : out_of(is.eyes); }
    dvec3 speed_in(bool in) const {
        const dvec3 v = ours(body->GetLinearVelocity());
        if (in == aboard) return v;
        return in ? turned(in) * (v - ship_speed(is.feet)) : turned(in) * v + ship_speed(out_of(is.feet));
    }
    dquat stance() const {   // the person without their nodding
        const dvec3 a = glm::normalize(ahead - is.up * glm::dot(ahead, is.up));
        return glm::normalize(glm::quat_cast(glm::dmat3(glm::cross(a, is.up), is.up, -a)));
    }

    struct NotPerson final : J::ObjectLayerFilter {
        bool ShouldCollide(J::ObjectLayer l) const override { return l != PERSON; }
    };
    // Looks into both spaces, since a crate in the hold is only in one; the hull stands in the way in either.
    Target aim(const Grip& grip, dvec3* spot = nullptr) {
        Target t;
        if (!body || seated || in_craft) return t;
        double nearest = grip.reach;
        for (bool in : {false, true}) {
            if (in && (!ship || ship->waits)) continue;
            const dvec3 eyes = eyes_in(in), look = turned(in) * is.rot * dvec3(0, 0, -1);
            J::RayCastResult hit;
            if (!space(in).GetNarrowPhaseQuery().CastRay(J::RRayCast(place(eyes), jolt(look * grip.reach)), hit, {}, NotPerson())) continue;
            const double d = hit.mFraction * grip.reach;
            if (d >= nearest) continue;
            nearest = d;
            t = {};
            t.distance = d;
            const dvec3 p = eyes + look * d;
            t.point = origin + (in ? out_of(p) : p);
            if (spot) *spot = p;
            for (const Item& i : items)
                if (i.aboard == in && !i.away && i.body == hit.mBodyID) {
                    t.id = i.id;
                    t.mass = i.mass;
                    t.weight = i.mass * (in ? ship::ROOM_GRAVITY : glm::length(world.gravity(origin + i.pos)));
                }
        }
        return t;
    }

    bool grab(const Grip& grip) {
        hold.id = 0;
        const Target t = aim(grip);
        Item* i = t.id ? find(t.id) : nullptr;
        if (!i) return false;
        hold.id = t.id;
        hold.grip = grip;
        hold.far = glm::length(i->pos - eyes_in(i->aboard));
        hold.wish = glm::clamp(hold.far, grip.least, grip.most);
        hold.rot = glm::conjugate(turned(i->aboard) * stance()) * i->rot;
        hold.strain = 0;
        return true;
    }

    void push_back(const dvec3& impulse) {   // on the person, in their space
        if (!is.on_ground) body->SetLinearVelocity(body->GetLinearVelocity() - jolt(impulse / PERSON_MASS));
    }

    void fling(const Grip& grip) {
        if (!body || seated) return;
        dvec3 spot(0);
        const bool had = hold.id != 0;
        const uint32_t id = had ? hold.id : aim(grip, &spot).id;
        Item* i = id ? find(id) : nullptr;
        hold.id = 0;
        if (!i || i->away) return;
        auto& bi = space(i->aboard).GetBodyInterface();
        const dvec3 look = turned(i->aboard) * is.rot * dvec3(0, 0, -1);
        const double fast = std::min(grip.throw_speed, grip.throw_push / i->mass);
        if (had) bi.SetLinearVelocity(i->body, jolt(speed_in(i->aboard) + look * fast));
        else bi.AddImpulse(i->body, jolt(look * (fast * i->mass)), place(spot));
        bi.ActivateBody(i->body);
        push_back(is.rot * dvec3(0, 0, -fast * i->mass));
    }

    void step_hold() {
        Item* i = hold.id ? find(hold.id) : nullptr;
        if (!i || i->away || !body || seated) {
            hold.id = 0;
            return;
        }
        const bool in = i->aboard;
        auto& bi = space(in).GetBodyInterface();
        const dquat to = turned(in);
        const double aim_at = std::max(hold.wish, WIDE + i->reach + hold.grip.gap);
        const dvec3 eyes = eyes_in(in), pos = ours(bi.GetPosition(i->body)), vel = ours(bi.GetLinearVelocity(i->body));
        const dvec3 look = to * is.rot * dvec3(0, 0, -1);
        // Against a wall it gives way and comes nearer.
        const double lies = glm::dot(pos - eyes, look);
        if (lies < hold.far - 0.6) hold.far = std::max(lies + 0.6, std::min(hold.far, hold.grip.least));
        const dvec3 off = eyes + look * hold.far - to * is.up * hold.grip.low - pos;
        if (glm::length(off) > 5) {                // torn out of it
            hold.id = 0;
            return;
        }
        // Drawn in from afar, but no faster than it can follow.
        if (glm::length(off) < 1.5) {
            if (hold.far > aim_at) hold.far = std::max(aim_at, hold.far - 12 * STEP);
            if (hold.far < aim_at) hold.far = std::min(aim_at, hold.far + 6 * STEP);
        }
        // Whoever stands has the ground to push against. In free fall both fall alike, and both are moved.
        const bool stands = is.on_ground;
        const J::BodyID floor = body->GetGroundBodyID();
        if (stands && in == aboard && floor == i->body) {   // nobody lifts what they stand on
            hold.id = 0;
            return;
        }
        dvec3 pull = off * 8.0;
        if (glm::length(pull) > 12) pull *= 12 / glm::length(pull);
        const double mass = stands ? i->mass : i->mass * PERSON_MASS / (i->mass + PERSON_MASS);
        dvec3 force = (speed_in(in) + pull - vel) * (mass * 0.25 / STEP);
        if (stands) force -= (in ? dvec3(0, -ship::ROOM_GRAVITY, 0) : world.gravity(origin + pos)) * double(i->mass);
        const double size = glm::length(force);
        hold.strain = std::min(size / hold.grip.force, 1.0);
        if (size > hold.grip.force) force *= hold.grip.force / size;
        bi.ActivateBody(i->body);
        bi.AddForce(i->body, jolt(force));
        const dvec3 back = glm::conjugate(to) * force;
        if (!stands) push_back(back * STEP);
        else if (space(aboard).GetBodyInterface().GetObjectLayer(floor) == MOVING) space(aboard).GetBodyInterface().AddForce(floor, jolt(-back));

        dquat err = to * stance() * hold.rot * glm::conjugate(ours(bi.GetRotation(i->body)));
        if (err.w < 0) err = -err;
        dvec3 spin = dvec3(err.x, err.y, err.z) * 16.0;
        if (glm::length(spin) > 8) spin *= 8 / glm::length(spin);
        const dvec3 now_spin = ours(bi.GetAngularVelocity(i->body));
        dvec3 change = (spin - now_spin) * 0.3;
        const double quick = hold.grip.force / (i->mass * i->reach) * STEP;   // heavy things turn slowly
        if (glm::length(change) > quick) change *= quick / glm::length(change);
        bi.SetAngularVelocity(i->body, jolt(now_spin + change));
    }

    // ---- the ship

    static J::ShapeRefC box_shape(const ship::Part& p) {
        J::BoxShapeSettings b({p.half.x, p.half.y, p.half.z}, 0.4f * std::min({p.half.x, p.half.y, p.half.z, 0.1f}));
        b.SetEmbedded();
        b.SetDensity(std::max(p.weight, 0.01f) * 1000);
        return b.Create().Get();
    }

    void remove_ship() {
        if (!ship) return;
        if (seated) stand_up();
        if (body && aboard) change_space(false);
        for (Item& i : items)
            if (i.aboard) change_space(i, false);
        auto& bi = physics.GetBodyInterface();
        bi.RemoveBody(ship->body);
        bi.DestroyBody(ship->body);
        J::BodyIDVector all;
        room.GetBodies(all);
        for (J::BodyID id : all) {
            room.GetBodyInterface().RemoveBody(id);
            room.GetBodyInterface().DestroyBody(id);
        }
        ship.reset();
    }

    void put_ship(const dvec3& at, const dquat& rot) {   // from the origin
        remove_ship();
        ship = std::make_unique<Ship>();
        Ship& h = *ship;
        J::MutableCompoundShapeSettings c;
        auto put = [&](const ship::Part& p) { c.AddShape({p.at.x, p.at.y, p.at.z}, jolt(dquat(p.rot)), box_shape(p)); };
        J::uint n = 0;
        for (const ship::Part& p : ship::hull())
            put(p), ++n;
        h.ramp_part = n;
        put(ship::ramp(h.ramp));
        h.door_part = n + 1;
        put(ship::door(0));
        auto made = c.Create();
        if (made.HasError()) throw std::runtime_error(std::string("ship: ") + made.GetError().c_str());
        h.shape = static_cast<J::MutableCompoundShape*>(made.Get().GetPtr());
        h.com = ours(h.shape->GetCenterOfMass());
        h.pos = h.old_pos = at;
        h.rot = h.old_rot = rot;
        h.computer.jets = ship::thrusters(h.com);

        J::BodyCreationSettings b(h.shape, place(at), jolt(rot), J::EMotionType::Dynamic, SHIP);
        b.mOverrideMassProperties = J::EOverrideMassProperties::MassAndInertiaProvided;
        b.mMassPropertiesOverride.mMass = float(ship::MASS);
        b.mMassPropertiesOverride.mInertia = J::Mat44::sScale(jolt(ship::INERTIA));
        b.mMaxLinearVelocity = float(FASTEST);
        b.mMaxAngularVelocity = 10;
        b.mLinearDamping = b.mAngularDamping = 0;
        b.mFriction = 0.5f;
        b.mRestitution = 0.05f;
        b.mAllowSleeping = false;
        b.mMotionQuality = J::EMotionQuality::LinearCast;
        h.body = physics.GetBodyInterface().CreateAndAddBody(b, J::EActivation::Activate);

        // Inside, the hull is as fixed as the ground; ramp and door are moved by hand.
        J::StaticCompoundShapeSettings r;
        for (const ship::Part& p : ship::hull())
            r.AddShape({p.at.x, p.at.y, p.at.z}, jolt(dquat(p.rot)), box_shape(p));
        auto inside = r.Create();
        if (inside.HasError()) throw std::runtime_error(std::string("ship: ") + inside.GetError().c_str());
        auto& bi = room.GetBodyInterface();
        J::BodyCreationSettings walls(inside.Get(), J::RVec3::sZero(), J::Quat::sIdentity(), J::EMotionType::Static, GROUND);
        walls.mFriction = 0.7f;
        bi.CreateAndAddBody(walls, J::EActivation::DontActivate);
        auto moving = [&](const ship::Part& p) {
            J::BodyCreationSettings m(box_shape(p), place(dvec3(p.at)), jolt(dquat(p.rot)), J::EMotionType::Kinematic, SHIP);
            m.mFriction = 0.8f;
            return bi.CreateAndAddBody(m, J::EActivation::Activate);
        };
        h.ramp_inside = moving(ship::ramp(h.ramp));
        h.door_inside = moving(ship::door(0));
    }

    // How far the end of the ramp would be above the ground at an angle.
    double ramp_clear(double a) const {
        double least = 1e9;
        for (double x : {-1.4, 0.0, 1.4}) {
            const dvec3 tip = origin + out_of({x, std::sin(a) * ship::RAMP_LONG - ship::RAMP_THICK, 5 + std::cos(a) * ship::RAMP_LONG});
            least = std::min(least, world.nearest(tip).altitude(tip));
        }
        return least;
    }

    void move_ship(const dvec3& at, const dquat& rot, const dvec3& vel, bool lands) {
        Ship& h = *ship;
        h.pos = h.old_pos = at;
        h.rot = h.old_rot = rot;
        h.vel = vel;
        h.spin = dvec3(0);
        h.waits = false;
        for (auto& l : h.legs) l = {};
        h.computer.forget();
        if (lands) {
            h.gear = 1;
            h.computer.gear_down = true;
            const double was_at = h.ramp;
            while (h.ramp < ship::RAMP_SHUT && ramp_clear(h.ramp) < 0.03) h.ramp = std::min(h.ramp + 0.02, ship::RAMP_SHUT);
            if (h.ramp != was_at) {
                const ship::Part p = ship::ramp(h.ramp);
                room.GetBodyInterface().SetPositionAndRotation(h.ramp_inside, place(dvec3(p.at)), jolt(dquat(p.rot)), J::EActivation::Activate);
                h.shape->ModifyShape(h.ramp_part, J::Vec3(p.at.x, p.at.y, p.at.z), jolt(dquat(p.rot)));
                physics.GetBodyInterface().NotifyShapeChanged(h.body, h.shape->GetCenterOfMass(), false, J::EActivation::DontActivate);
            }
        }
        auto& bi = physics.GetBodyInterface();
        bi.SetPositionRotationAndVelocity(h.body, place(at), jolt(rot), jolt(vel), J::Vec3::sZero());
        bi.ActivateBody(h.body);
    }

    // Is anybody or anything where a closing door would go? In the ship's axes.
    bool blocked(const dvec3& low, const dvec3& high) const {
        auto hit = [&](const dvec3& p, double reach) { return glm::all(glm::greaterThan(p, low - reach)) && glm::all(glm::lessThan(p, high + reach)); };
        if (body && !seated) {
            const dvec3 feet = aboard ? is.feet : into(is.feet);
            if (hit(feet + dvec3(0, 0.3, 0), WIDE) || hit(feet + dvec3(0, 1.2, 0), WIDE)) return true;
        }
        for (const Item& i : items)
            if (!i.away && hit(i.aboard ? i.pos : into(i.pos), i.reach * 0.7)) return true;
        return false;
    }

    void move_doors() {
        Ship& h = *ship;
        double ramp = h.ramp, door = h.door;
        if (h.ramp_open) {
            ramp = std::max(ramp - 0.9 * STEP, ship::RAMP_LOWEST);
        } else if (!blocked({-1.5, -1.2, 5.0}, {1.5, 2.3, 7.4})) {
            ramp = std::min(ramp + 0.9 * STEP, ship::RAMP_SHUT);
        }
        // Its end stops just above the ground, whatever the ground is like, and never carries the ship.
        if (ramp < 0.6) {
            for (int i = 0; i < 4 && ramp_clear(ramp) < 0.03; ++i) ramp += 0.6 * STEP;
        }
        if (h.door_open) door = std::min(door + 1.6 * STEP, 1.0);
        else if (!blocked({-0.6, 0, -1.75}, {0.6, 2.0, -1.57})) door = std::max(door - 1.6 * STEP, 0.0);

        auto& bi = room.GetBodyInterface();
        auto move = [&](J::BodyID id, J::uint part, const ship::Part& p) {
            const J::Vec3 at(p.at.x, p.at.y, p.at.z);
            bi.MoveKinematic(id, place(dvec3(p.at)), jolt(dquat(p.rot)), float(STEP));
            h.shape->ModifyShape(part, at, jolt(dquat(p.rot)));
            physics.GetBodyInterface().NotifyShapeChanged(h.body, h.shape->GetCenterOfMass(), false, J::EActivation::DontActivate);
        };
        // The one more step after the last move takes its speed away again.
        if (ramp != h.ramp || ramp_moved) move(h.ramp_inside, h.ramp_part, ship::ramp(ramp));
        if (door != h.door || door_moved) move(h.door_inside, h.door_part, ship::door(door));
        ramp_moved = ramp != h.ramp;
        door_moved = door != h.door;
        h.ramp = ramp;
        h.door = door;
        h.gear += std::clamp((h.computer.gear_down ? 1.0 : 0.0) - h.gear, -0.5 * STEP, 0.5 * STEP);
    }
    bool ramp_moved = false, door_moved = false;

    // Only the ground and loose things carry the legs.
    struct LegFilter final : J::ObjectLayerFilter {
        bool ShouldCollide(J::ObjectLayer l) const override { return l == GROUND || l == MOVING; }
    };

    // Springs in the legs. Each foot grips the place it first touched, and drags once its grip is not enough.
    ship::Wrench push_of_legs() {   // in the world's axes, round the middle of the mass
        Ship& h = *ship;
        ship::Wrench sum;
        const dvec3 up = h.rot * dvec3(0, 1, 0), mid = out_of(h.com);
        for (int i = 0; i < ship::LEGS; ++i) {
            Ship::Leg& leg = h.legs[i];
            const double reach = ship::LEG_LONG * h.gear;
            const dvec3 top = out_of(ship::LEG_AT[i]);
            J::RayCastResult hit;
            leg.in = 0;
            if (h.gear < 0.3 || !physics.GetNarrowPhaseQuery().CastRay(J::RRayCast(place(top), jolt(-up * reach)), hit, {}, LegFilter())) {
                leg.touches = false;
                continue;
            }
            const dvec3 foot = top - up * (reach * hit.mFraction);
            auto& bi = physics.GetBodyInterface();
            const bool loose = bi.GetObjectLayer(hit.mBodyID) == MOVING;
            dvec3 vel = ship_speed(foot);
            if (loose) vel -= ours(bi.GetPointVelocity(hit.mBodyID, place(foot)));
            leg.in = reach * (1 - hit.mFraction);
            double press = ship::LEG_SPRING * leg.in - ship::LEG_DAMPING * glm::dot(vel, up);
            if (leg.in > ship::LEG_TRAVEL) press += 2e6 * (leg.in - ship::LEG_TRAVEL);
            press = std::max(press, 0.0);
            if (!leg.touches || loose) leg.anchor = origin + foot;
            leg.touches = true;
            dvec3 slip = origin + foot - leg.anchor, slide = vel;
            slip -= up * glm::dot(slip, up);
            slide -= up * glm::dot(slide, up);
            dvec3 grip = slip * -5e5 - slide * 5e4;
            const double most = 0.8 * press, size = glm::length(grip);
            if (size > most) {
                grip *= size > 0 ? most / size : 0;
                leg.anchor = origin + foot + grip / 5e5;   // it drags
            }
            const dvec3 f = up * press + grip;
            if (loose) bi.AddForce(hit.mBodyID, jolt(-f), place(foot));
            sum.force += f;
            sum.torque += glm::cross(foot - mid, f);
        }
        return sum;
    }

    void step_ship() {
        Ship& h = *ship;
        const dvec3 at = origin + h.pos, up_there = glm::normalize(at - world.nearest(at).pos);
        const dquat back = glm::conjugate(h.rot);
        feel(at, h.vel + drift, 9, 1);
        move_doors();

        // What is aboard weighs on the place where it lies, as strongly as the ship holds it up.
        double load = 0;
        dvec3 twist(0);
        auto carry = [&](double mass, const dvec3& where) {
            load += mass;
            twist += glm::cross(where - h.com, h.pull * mass);
        };
        for (const Item& i : items)
            if (i.aboard) carry(i.mass, i.pos);
        if (body && aboard) carry(80, is.feet + dvec3(0, 1, 0));
        h.mass = ship::MASS + load;

        ship::State st;
        st.rot = h.rot;
        st.pos = at;
        st.vel = h.vel + drift;
        st.spin = h.spin;
        st.gravity = world.gravity(at);
        st.up = up_there;
        st.mass = h.mass;
        st.load = twist;
        const double alt = world.nearest(at).altitude(at);
        h.height = alt + ship::LEG_AT[0].y - ship::LEG_LONG * h.gear;
        st.clearance = std::max(h.height, 0.0);
        const ship::Wrench legs = push_of_legs();
        for (const auto& l : h.legs) st.legs += l.touches;
        if (st.clearance > 3 && !st.legs) h.crashArmed = true;
        if (st.legs || h.height <= 0) {
            if (h.crashArmed && glm::dot(st.vel,st.up) < -12. && world.nearest(at).kind==Kind::Planet)
                crash = at;
            h.crashArmed = false;
        }
        st.air = ship::air_push(h.com, back * st.vel, back * h.spin, world.air(at), seated ? h.pilot.turn : dvec3(0));
        // Never more than would stop it within a few steps, whatever the speed it dives into the air with.
        const double hard = glm::length(st.air.force) / h.mass, most = glm::length(st.vel) * 0.2 / STEP;
        if (hard > most) st.air.force *= most / hard, st.air.torque *= most / hard;

        const ship::Wrench jets = h.computer.step(h.com, st, seated ? &h.pilot : nullptr, STEP);
        const dvec3 down = glm::length(st.gravity) > 1e-3 ? glm::normalize(st.gravity) : -up_there;
        h.air_lift = -glm::dot(h.rot * st.air.force, down);
        h.jet_lift = -glm::dot(h.rot * jets.force, down);

        const dvec3 force = h.rot * (st.air.force + jets.force) + legs.force + st.gravity * h.mass;
        const dvec3 torque = h.rot * (st.air.torque + jets.torque + twist) + legs.torque;
        J::BodyLockWrite lock(physics.GetBodyLockInterface(), h.body);
        if (!lock.Succeeded()) return;
        J::Body& b = lock.GetBody();
        b.GetMotionProperties()->SetInverseMass(float(1 / h.mass));
        b.AddForce(jolt(force));
        b.AddTorque(jolt(torque));
    }

    void after_ship() {
        Ship& h = *ship;
        auto& bi = physics.GetBodyInterface();
        J::RVec3 p;
        J::Quat q;
        bi.GetPositionAndRotation(h.body, p, q);
        h.old_pos = h.pos;
        h.old_rot = h.rot;
        h.pos = ours(p);
        h.rot = glm::normalize(ours(q));
        const dvec3 before = h.vel;
        h.vel = ours(bi.GetLinearVelocity(h.body));
        h.spin = ours(bi.GetAngularVelocity(h.body));
        dvec3 pull = glm::conjugate(h.rot) * (world.gravity(origin + h.pos) - (h.vel - before) / STEP);
        if (glm::length(pull) > 30) pull *= 30 / glm::length(pull);
        h.pull += (pull - h.pull) * 0.1;
        const dvec3 at = origin + h.pos;
        const Body& b = world.nearest(at);
        const double alt = b.altitude(at);
        if (alt < -3) {
            h.pos += glm::normalize(at - b.pos) * (3 - alt);
            h.old_pos = h.pos;
            bi.SetPositionRotationAndVelocity(h.body, place(h.pos), q, J::Vec3::sZero(), J::Vec3::sZero());
            h.vel = h.spin = dvec3(0);
            ++stats.rescued;
        }
    }

    void sit() {
        if (!ship || !body || !aboard) return;
        seated = true;
        hold.id = 0;
        seat_look = dvec3(0);
        ship->pilot = {};
        ship->computer.engines = true;
        body->SetPosition(place(ship::SEAT));
        body->SetLinearVelocity(J::Vec3::sZero());
        ahead = {0, 0, -1};
        down = 0;
        lean = dquat(1, 0, 0, 0);
        shift = dvec3(0);
        was = is = look();
    }
    void stand_up() {
        seated = false;
        ship->pilot = {};
        ahead = {0, 0, 1};       // towards the door
        down = 0;
        make_person(ship::SEAT_EXIT, {0, 1, 0}, dvec3(0));
        refresh();
        was = is = look();
    }

    // ---- the SDK ship

    void step_craft() {
        craft->step(world, STEP);
        if (in_craft) craft->body().step(STEP, [&](const dvec3& at) { return craft->felt(at); });
        if (craft_ext.IsInvalid()) return;
        // Where the hull will be after this step, counted from where the origin will be then.
        const craft::ShipFrame f = craft->frame();
        const dvec3 to = f.pos - (origin + drift * STEP);
        auto& bi = physics.GetBodyInterface();
        const dvec3 now = ours(bi.GetPosition(craft_ext));
        if (glm::length(to - now) > 50 || glm::length(to) > AWAY) bi.SetPositionAndRotation(craft_ext, place(to), jolt(f.rot), J::EActivation::DontActivate);
        else bi.MoveKinematic(craft_ext, place(to), jolt(f.rot), float(STEP));
    }
    void drop_craft() {   // the person is out of it already
        if (!craft_ext.IsInvalid()) {
            physics.GetBodyInterface().RemoveBody(craft_ext);
            physics.GetBodyInterface().DestroyBody(craft_ext);
            craft_ext = {};
        }
        craft.reset();
    }

    // ---- all together

    void step() {
        const auto t0 = std::chrono::steady_clock::now();
        ++now;
        if (scars != world.bodies.front().scars) {
            forget_ground(true);
            scars = world.bodies.front().scars;
            for (auto& i : items)
                if (!i.away && !i.aboard) physics.GetBodyInterface().ActivateBody(i.body);
        }
        auto& bi = physics.GetBodyInterface();
        choose_drift();
        const bool with_ship = ship && (aboard || !body);
        if (in_craft) {
            if (const dvec3 p = craft->frame().pos - origin; glm::length(p) > FAR) follow(origin + p);
        } else if (body || ship)
            if (const dvec3 p = with_ship ? ship->pos : ours(body->GetPosition()); glm::length(p) > FAR) follow(origin + p);

        const bool all = now % 60 == 0;   // sleeping things only keep their ground
        if (all) part_with_far();
        const bool sails = ship && !ship->waits;
        stats.awake = 0;
        for (Item& i : items) {
            if (i.aboard || i.away) continue;
            const bool active = bi.IsActive(i.body);
            if (!active && !all) continue;
            const dvec3 pos = origin + ours(bi.GetPosition(i.body)), vel = drift + ours(bi.GetLinearVelocity(i.body));
            feel(pos, vel, i.reach, 0.5);
            if (!active) continue;
            ++stats.awake;
            dvec3 g = world.gravity(pos);
            g += (brake(vel, resist(i, vel), i.mass, pos) - vel) / STEP;
            J::BodyLockWrite lock(physics.GetBodyLockInterface(), i.body);
            if (lock.Succeeded()) lock.GetBody().AddForce(jolt(g * double(i.mass)));   // wakes nothing up
        }
        if (sails) step_ship();
        if (craft) step_craft();
        if (body && !seated) {
            if (!aboard && !in_craft) feel(origin + ours(body->GetPosition()), drift + ours(body->GetLinearVelocity()), TALL, 2);
            step_person();
        }
        step_hold();
        const auto error = physics.Update(float(STEP), 1, &temp, &jobs);
        const auto inner = sails ? room.Update(float(STEP), 1, &temp, &jobs) : J::EPhysicsUpdateError::None;
        if (error != J::EPhysicsUpdateError::None || inner != J::EPhysicsUpdateError::None) throw std::runtime_error("physics ran out of room");
        if (sails) after_ship();

        for (Item& i : items) {
            if (i.away) continue;
            i.old_pos = i.pos;
            i.old_rot = i.rot;
            auto& own = space(i.aboard).GetBodyInterface();
            if (!own.IsActive(i.body) && !all) continue;
            J::RVec3 p;
            J::Quat q;
            own.GetPositionAndRotation(i.body, p, q);
            i.pos = ours(p);
            i.rot = ours(q);
            if (i.aboard) {
                if (!in_room(out_of(i.pos), 0.25)) change_space(i, false);
                continue;
            }
            if (in_room(i.pos, -0.3)) {
                change_space(i, true);
                continue;
            }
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
        go_along();
        if (all) forget_ground();
        stats.things = items.size();
        stats.tiles = tiles.size();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        stats.ms += (ms - stats.ms) * 0.05;
    }

    // Area against the wind, with the factor of the shape.
    double resist(const Item& i, const dvec3& vel) const {
        if (i.kind == Thing::Ball) return 0.47 * 3.14159 * i.half.x * i.half.x;
        const double speed = glm::length(vel);
        if (speed < 1e-6) return 0;
        const dvec3 d = glm::abs(glm::conjugate(i.rot) * vel) / speed;
        return 1.05 * 4 * (d.x * i.half.y * i.half.z + d.y * i.half.x * i.half.z + d.z * i.half.x * i.half.y);
    }

    void drop(const Item& i) {
        if (i.away) return;
        auto& bi = space(i.aboard).GetBodyInterface();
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
    if (in.items.empty() && !in.body && !in.ship) in.follow(s.pos);
    if (s.proxy && !s.proxy->movable) throw std::runtime_error("a triangle mesh proxy cannot move: use Sim::fixed");
    const float volume = s.proxy ? float(s.proxy->volume) : s.kind == Thing::Ball ? 4.18879f * s.half.x * s.half.x * s.half.x : 8 * s.half.x * s.half.y * s.half.z;
    Impl::Item i;
    i.id = in.next_id++;
    i.kind = s.proxy ? Thing::Box : s.kind;
    i.half = s.proxy ? (s.proxy->hi - s.proxy->lo) * 0.5f : s.half;
    i.color = s.color;
    i.mass = volume * s.density;
    i.reach = s.proxy ? float(s.proxy->reach()) : s.kind == Thing::Ball ? s.half.x : glm::length(s.half);
    i.proxy = s.proxy;
    i.asset = s.asset;
    dvec3 pos = s.pos - in.origin, vel = s.vel - in.drift;
    dquat rot = s.rot;
    if (in.in_room(pos, -0.05)) {
        i.aboard = true;
        const dquat to = glm::conjugate(in.ship->rot);
        vel = to * (vel - in.ship_speed(pos));
        pos = in.into(pos);
        rot = to * rot;
    }
    i.pos = i.old_pos = pos;
    i.rot = i.old_rot = rot;
    i.body = in.make_body(i, pos, rot, vel, dvec3(0));
    in.items.push_back(i);
    return i.id;
}

void Sim::surroundings(const std::vector<Thing>& structures, const std::vector<Person>& residents) {
    auto& in = *in_;
    auto& bi = in.physics.GetBodyInterface();
    auto remove = [&](auto& group) {
        for (auto& f : group) {
            bi.RemoveBody(f.body);
            bi.DestroyBody(f.body);
        }
        group.clear();
    };
    auto add = [&](auto& group, const J::Shape* shape, dvec3 centre, dquat rot, bool moving) {
        J::BodyCreationSettings c(shape, place(centre - in.origin), jolt(rot),
                                  moving ? J::EMotionType::Kinematic : J::EMotionType::Static, moving ? RESIDENT : GROUND);
        auto id = bi.CreateAndAddBody(c, J::EActivation::DontActivate);
        if (id.IsInvalid()) throw std::runtime_error("site exceeds physics capacity");
        group.push_back({id, centre});
    };
    // Rebuilt fixtures can change size or rotation at the same position.
    if (structures.size() != in.buildings.size() || !std::equal(structures.begin(),structures.end(),in.previous.begin(),
        [](const Thing& a,const Thing& b){ return a.pos==b.pos && a.rot==b.rot && a.half==b.half; })) {
        in.previous = structures;
        remove(in.buildings);
        for (const auto& t : structures) {
            J::Vec3 half(t.half.x, t.half.y, t.half.z);
            add(in.buildings, new J::BoxShape(half, 0.003f), t.pos, t.rot, false);
        }
    }
    if (residents.size() != in.pedestrians.size()) remove(in.pedestrians);
    for (size_t i = 0; i < residents.size(); ++i) {
        const auto& p = residents[i];
        const dvec3 centre = p.feet + p.up * 0.9;
        const dquat rot(dvec3(0, 1, 0), p.up);
        if (i == in.pedestrians.size()) add(in.pedestrians, new J::CapsuleShape(0.61f, 0.265f), centre, rot, true);
        else {
            auto& f = in.pedestrians[i];
            bi.SetPositionAndRotationWhenChanged(f.body, place(centre - in.origin), jolt(rot), J::EActivation::DontActivate);
            f.centre = centre;
        }
    }
}

void Sim::fixed(const std::vector<Fixed>& assets) {
    auto& in = *in_;
    auto same = [](const Fixed& a, const Fixed& b) { return a.proxy == b.proxy && a.pos == b.pos && a.rot == b.rot; };
    if (assets.size() == in.props_given.size() && std::equal(assets.begin(), assets.end(), in.props_given.begin(), same)) return;
    auto& bi = in.physics.GetBodyInterface();
    for (auto& f : in.props) {
        bi.RemoveBody(f.body);
        bi.DestroyBody(f.body);
    }
    in.props.clear();
    if (in.items.empty() && !in.body && !in.ship && !assets.empty()) in.follow(assets.front().pos);
    for (const Fixed& a : assets) {
        if (!a.proxy) continue;
        J::BodyCreationSettings c(a.proxy->jolt->shape, place(a.pos - in.origin), jolt(a.rot), J::EMotionType::Static, GROUND);
        c.mFriction = 0.7f;
        const auto id = bi.CreateAndAddBody(c, J::EActivation::DontActivate);
        if (id.IsInvalid()) throw std::runtime_error("assets exceed physics capacity");
        in.props.push_back({id, a.pos});
    }
    in.props_given = assets;
}

void Sim::clear() {
    for (const auto& i : in_->items) in_->drop(i);
    in_->items.clear();
    in_->hold.id = 0;
}

std::vector<Thing> Sim::things() const {
    const Impl& in = *in_;
    const double t = in.left / STEP;
    const dvec3 base = in.base();
    std::vector<Thing> out;
    out.reserve(in.items.size());
    const ShipState h = ship();
    for (const auto& i : in.items) {
        dvec3 pos = glm::mix(i.old_pos, i.pos, t);
        dquat rot = glm::slerp(i.old_rot, i.rot, t);
        if (i.aboard) pos = h.pos + h.rot * pos, rot = h.rot * rot;
        else pos += base;
        out.push_back({i.kind, i.id, pos, rot, i.half, i.color, i.mass, i.away || !in.space(i.aboard).GetBodyInterface().IsActive(i.body), i.aboard, false, i.asset});
    }
    return out;
}

Thing Sim::thing(uint32_t id) const {
    const Impl& in = *in_;
    for (const auto& i : in.items)
        if (i.id == id)
            return {i.kind, i.id, in.origin + (i.aboard ? in.out_of(i.pos) : i.pos), i.aboard ? in.ship->rot * i.rot : i.rot, i.half, i.color, i.mass,
                    i.away || !in.space(i.aboard).GetBodyInterface().IsActive(i.body), i.aboard, false, i.asset};
    throw std::runtime_error("no such thing");
}

void Sim::enter(const dvec3& feet_world, const dvec3& forward, const dvec3& vel_world) {
    Impl& in = *in_;
    if (in.seated && !in.in_craft) in.stand_up();
    in.seated = false;
    if (in.craft) in.craft->piloted = false;
    in.in_craft = false;
    in.hold.id = 0;
    in.body = nullptr;
    in.aboard = false;
    in.drift_with(dvec3(0));
    in.follow(feet_world);
    dvec3 feet(0), vel = vel_world, look = glm::normalize(forward);
    feet = feet_world - in.origin;
    // Only where the body fits under the roof; otherwise the ramp decides as for anyone who comes in.
    if (in.in_room(feet, -0.05) && in.into(feet).y < ship::ROOM_HIGH.y - TALL) {
        in.aboard = true;
        const dquat to = glm::conjugate(in.ship->rot);
        vel = to * (vel - in.ship_speed(feet));
        feet = in.into(feet);
        look = to * look;
    }
    const dvec3 g = in.aboard ? dvec3(0, -1, 0) : in.world.gravity(feet_world);
    const dvec3 up = glm::length(g) > 1e-3 ? -glm::normalize(g) : dvec3(0, 1, 0);
    dvec3 level = look - up * glm::dot(look, up);
    if (glm::length(level) < 1e-3) level = std::abs(up.y) < 0.9 ? glm::cross(up, dvec3(0, 1, 0)) : glm::cross(up, dvec3(1, 0, 0));
    in.ahead = glm::normalize(level);
    in.down = -std::asin(glm::clamp(glm::dot(look, up), -0.99, 0.99));
    in.lean = dquat(1, 0, 0, 0);
    in.shift = dvec3(0);
    in.walk = {};
    in.jump = false;
    in.make_person(feet, up, vel);
    if (!in.aboard) in.feel(feet_world, vel, TALL, 2);
    in.was = in.is = in.look();
}

void Sim::leave() {
    if (in_->seated && !in_->in_craft) in_->stand_up();
    in_->seated = false;
    if (in_->craft) in_->craft->piloted = false;
    in_->in_craft = false;
    in_->hold.id = 0;
    in_->body = nullptr;
    in_->aboard = false;
}
bool Sim::present() const { return in_->body != nullptr; }

void Sim::want(const Walk& w) {
    Impl& in = *in_;
    in.walk = w;
    if (!in.body) return;
    if (in.seated) {             // only the head turns
        in.seat_look.x = glm::clamp(in.seat_look.x + w.look.x, -2.2, 2.2);
        in.seat_look.y = glm::clamp(in.seat_look.y + w.look.y, -1.2, 1.2);
        return;
    }
    in.jump |= w.jump;           // held until a step has seen it
    in.ahead = glm::angleAxis(-w.look.x, in.is.up) * in.ahead;
    in.down = glm::clamp(in.down + w.look.y, -1.5, 1.5);
    // Looking around does not wait for the next step.
    in.is.rot = in.look().rot;
}

// From the ship's axes to the world's; `h` says where the ship is.
static Person outside(Person p, const ShipState& h) {
    const dvec3 spot = p.feet;
    p.feet = h.pos + h.rot * p.feet;
    p.vel = h.vel + glm::cross(h.spin, h.rot * (spot - h.com)) + h.rot * p.vel;
    p.up = h.rot * p.up;
    p.eyes = h.pos + h.rot * p.eyes;
    p.rot = h.rot * p.rot;
    p.going = h.rot * p.going;
    p.wish = h.rot * p.wish;
    return p;
}

static void take_seat(Person& p, const dvec3& look) {
    p.seated = p.on_ground = true;
    p.feet = ship::SEAT;
    p.vel = p.going = p.wish = dvec3(0);
    p.eyes = ship::SEAT_EYES;
    p.rot = glm::angleAxis(-look.x, dvec3(0, 1, 0)) * glm::angleAxis(-look.y, dvec3(1, 0, 0));
}

double Sim::ray(const dvec3& from, const dvec3& to) const {
    const Impl& in = *in_;
    dvec3 a = from, b = to;
    if (in.in_craft) {
        const craft::ShipFrame f = in.craft->frame_between(in.left / STEP);
        a = f.to_local(a), b = f.to_local(b);
    } else if (in.aboard) {
        const ShipState h = ship();
        a = glm::conjugate(h.rot) * (a - h.pos), b = glm::conjugate(h.rot) * (b - h.pos);
    } else {
        a -= in.base(), b -= in.base();
    }
    J::RayCastResult hit;
    return in.pspace().GetNarrowPhaseQuery().CastRay(J::RRayCast(place(a), jolt(b - a)), hit, {}, Impl::NotPerson()) ? double(hit.mFraction) : 1;
}

// Only with the place in the world is it known what air is there.
static Person breathes(const World& world, Person p) {
    p.air = world.air(p.eyes);
    return p;
}

// From an SDK ship's axes to the world's.
static Person outside_craft(Person p, const craft::ShipFrame& f) {
    const dvec3 spot = p.feet;
    p.vel = f.velocity_at(spot, p.vel);
    p.feet = f.to_world(p.feet);
    p.up = f.dir_to_world(p.up);
    p.eyes = f.to_world(p.eyes);
    p.rot = f.rot * p.rot;
    p.going = f.dir_to_world(p.going);
    p.wish = f.dir_to_world(p.wish);
    return p;
}
static void take_craft_seat(Person& p, const Vessel::Seat& s, const dvec3& look) {
    p.seated = p.on_ground = true;
    p.feet = s.feet;
    p.vel = p.going = p.wish = dvec3(0);
    p.eyes = s.eyes;
    p.up = dvec3(0, 1, 0);
    p.rot = glm::angleAxis(-look.x, dvec3(0, 1, 0)) * glm::angleAxis(-look.y, dvec3(1, 0, 0));
}

Person Sim::person_now() const {
    Person p = in_->is;
    if (in_->in_craft) {
        if (in_->seated) take_craft_seat(p, in_->craft_seat, in_->seat_look);
        return breathes(in_->world, outside_craft(p, in_->craft->frame()));
    }
    if (in_->seated) take_seat(p, in_->seat_look);
    if (in_->aboard) return breathes(in_->world, outside(p, ship_now()));
    p.vel += in_->drift;
    p.feet += in_->origin;
    p.eyes += in_->origin;
    return breathes(in_->world, p);
}

double Sim::blend() const { return in_->left / STEP; }

Person Sim::person() const {
    Person p = in_->is;
    const double t = in_->left / STEP;
    p.feet = glm::mix(in_->was.feet, in_->is.feet, t);
    p.eyes = p.feet + p.up * EYES + in_->shift;
    if (in_->in_craft) {
        if (in_->seated) take_craft_seat(p, in_->craft_seat, in_->seat_look);
        return breathes(in_->world, outside_craft(p, in_->craft->frame_between(t)));
    }
    if (in_->seated) take_seat(p, in_->seat_look);
    if (in_->aboard) return breathes(in_->world, outside(p, ship()));
    const dvec3 base = in_->base();
    p.vel += in_->drift;
    p.feet += base;
    p.eyes += base;
    return breathes(in_->world, p);
}

// ---- the ship

// Where the middle of the floor is when the ship stands at a place, or hangs `above` it, and how it is turned.
static std::pair<dvec3, dquat> berth(const World& world, const dvec3& ground, const dvec3& forward, double above) {
    const Body& b = world.nearest(ground);
    const dvec3 up = glm::normalize(ground - b.pos);
    const dvec3 front = glm::normalize(forward - up * glm::dot(forward, up));
    // Over the highest ground under any leg.
    const dquat rot = glm::normalize(glm::quat_cast(glm::dmat3(glm::cross(front, up), up, -front)));
    double high = -1e30;
    for (const dvec3& l : ship::LEG_AT) high = std::max(high, b.height(glm::normalize(ground + rot * dvec3(l.x, 0, l.z) - b.pos)));
    return {b.pos + up * (b.radius + high + above + ship::LEG_LONG - ship::LEG_AT[0].y - 0.1), rot};
}
void Sim::put_ship(const dvec3& ground, const dvec3& forward, double above) {
    Impl& in = *in_;
    const auto [at, rot] = berth(in.world, ground, forward, above);
    in.drift_with(dvec3(0));
    if (!in.body) in.follow(at);
    in.put_ship(at - in.origin, rot);
    in.ship->computer.engines = above > 0;   // on the ground it waits with everything off
    in.feel(at, dvec3(0), 9, 1);
}
void Sim::move_ship(const dvec3& ground, const dvec3& forward, double above, const dvec3& vel) {
    Impl& in = *in_;
    if (!in.ship) throw std::runtime_error("no ship");
    const auto [at, rot] = berth(in.world, ground, forward, above);
    in.drift_with(dvec3(0));
    if (!in.body || in.aboard) in.follow(at);
    in.move_ship(at - in.origin, rot, vel, above <= 0);
    in.part_with_far();
    in.ship->computer.engines = above > 0 || in.seated;
    in.feel(at, vel, 9, 1);
}
void Sim::board() {
    if (!in_->ship) return;
    if (in_->seated) return;
    const ShipState h = ship_now();
    enter(h.pos + h.rot * dvec3(0, 0.05, -2.3), h.rot * dvec3(0, 0, -1));
    in_->sit();
}
void Sim::put_craft(std::unique_ptr<Vessel> v) {
    Impl& in = *in_;
    if (in.in_craft) {
        const Person p = person_now();
        enter(p.feet, p.rot * dvec3(0, 0, -1), p.vel);
    }
    in.drop_craft();
    in.craft = std::move(v);
    if (!in.craft) return;
    if (const auto shape = in.craft->body().exterior()) {
        const craft::ShipFrame f = in.craft->frame();
        J::BodyCreationSettings b(shape, place(f.pos - in.origin), jolt(f.rot), J::EMotionType::Kinematic, MOVING);
        in.craft_ext = in.physics.GetBodyInterface().CreateAndAddBody(b, J::EActivation::Activate);
    }
    in.feel(in.craft->frame().pos, dvec3(0), glm::length(in.craft->compiled().lod[0].bounds.size()) / 2, 1);
}
Vessel* Sim::craft() { return in_->craft.get(); }
const Vessel* Sim::craft() const { return in_->craft.get(); }
bool Sim::in_craft() const { return in_->in_craft; }

void Sim::board_craft(int opening) {
    Impl& in = *in_;
    if (!in.craft || opening < 0 || size_t(opening) >= in.craft->def().openings.size()) return;
    const glm::dvec3 at = in.craft->inside_of(opening);
    const craft::ShipFrame f = in.craft->frame();
    const Person was = present() ? person_now() : Person{};
    // Facing into the room, away from the opening.
    dvec3 look = glm::conjugate(f.rot) * (was.rot * dvec3(0, 0, -1));
    const dvec3 into_room = at - in.craft->def().openings[size_t(opening)].at;
    if (glm::length(glm::dvec2(into_room.x, into_room.z)) > 1e-3) look = glm::normalize(dvec3(into_room.x, 0, into_room.z));
    stand_in_craft(at, look);
}

void Sim::stand_in_craft(const glm::dvec3& at, const glm::dvec3& facing) {
    Impl& in = *in_;
    if (!in.craft) return;
    const craft::ShipFrame f = in.craft->frame();
    dvec3 look = facing;
    if (in.seated && !in.in_craft) in.stand_up();
    in.seated = false;
    in.hold.id = 0;
    in.body = nullptr;
    in.aboard = false;
    in.in_craft = true;
    in.drift_with(dvec3(0));
    in.follow(f.pos);
    const dvec3 g = in.craft->felt(at + dvec3(0, 0.9, 0));
    const dvec3 up = glm::length(g) > 1e-3 ? -glm::normalize(g) : dvec3(0, 1, 0);
    in.ahead = glm::normalize(look - up * glm::dot(look, up));
    in.down = 0;
    in.lean = dquat(1, 0, 0, 0);
    in.shift = dvec3(0);
    in.walk = {};
    in.make_person(at, up, dvec3(0));
    in.refresh();
    in.was = in.is = in.look();
}

void Sim::leave_craft(int opening) {
    Impl& in = *in_;
    if (!in.craft || !in.in_craft || opening < 0 || size_t(opening) >= in.craft->def().openings.size()) return;
    const craft::ShipFrame f = in.craft->frame();
    const dvec3 local = in.craft->outside_of(opening);
    dvec3 feet = f.to_world(local);
    const Body& b = in.world.nearest(feet);
    const double alt = b.altitude(feet);
    // Down to the ground when it is near (a step, a ladder); else out into space beside the hull.
    if (alt > -0.5 && alt < 6) feet -= glm::normalize(feet - b.pos) * (alt - 0.05);
    const dvec3 forward = f.dir_to_world(local - in.craft->def().openings[size_t(opening)].at);
    enter(feet, glm::length(forward) > 1e-6 ? forward : f.dir_to_world(dvec3(0, 0, -1)), in.craft->landed() ? dvec3(0) : f.velocity_at(local));
}

void Sim::sit_craft(int component) {
    Impl& in = *in_;
    if (!in.craft || !in.in_craft || !in.body || component < 0 || size_t(component) >= in.craft->def().components.size()) return;
    in.craft_seat = in.craft->seat(component);
    in.seated = true;
    in.hold.id = 0;
    in.seat_look = dvec3(0);
    in.craft->piloted = in.craft_seat.helm;
    in.body->SetPosition(place(in.craft_seat.feet));
    in.body->SetLinearVelocity(J::Vec3::sZero());
    in.ahead = {0, 0, -1};
    in.down = 0;
    in.lean = dquat(1, 0, 0, 0);
    in.shift = dvec3(0);
    in.was = in.is = in.look();
}

glm::dvec3 Sim::craft_eyes() const {
    if (!in_->in_craft) return dvec3(0);
    Person p = in_->is;
    if (in_->seated) take_craft_seat(p, in_->craft_seat, in_->seat_look);
    return p.eyes;
}
glm::dvec3 Sim::craft_look() const {
    if (!in_->in_craft) return dvec3(0, 0, -1);
    Person p = in_->is;
    if (in_->seated) take_craft_seat(p, in_->craft_seat, in_->seat_look);
    return p.rot * dvec3(0, 0, -1);
}

std::optional<dvec3> Sim::take_crash() {
    auto hit = in_->crash;
    in_->crash.reset();
    return hit;
}
bool Sim::has_ship() const { return in_->ship != nullptr; }

ShipState Sim::ship_now() const {
    ShipState s;
    if (!in_->ship) return s;
    const auto& h = *in_->ship;
    s.pos = in_->origin + h.pos;
    s.rot = h.rot;
    s.vel = in_->drift + h.vel;
    s.spin = h.spin;
    s.com = h.com;
    s.mass = h.mass;
    s.height = h.height;
    s.air_lift = h.air_lift;
    s.jet_lift = h.jet_lift;
    s.ramp = (ship::RAMP_SHUT - h.ramp) / (ship::RAMP_SHUT - ship::RAMP_LOWEST);
    s.door = h.door;
    s.ramp_angle = h.ramp;
    for (int i = 0; i < ship::LEGS; ++i) s.leg[i] = ship::LEG_LONG * h.gear - h.legs[i].in;
    for (size_t i = 0; i < h.computer.fire.size(); ++i)
        if (h.computer.jets[i].most > 2e5) s.burn = std::max(s.burn, h.computer.fire[i] * h.computer.jets[i].works);
    s.gear = h.gear;
    s.engines = h.computer.engines;
    s.assist = h.computer.assist;
    s.ramp_wanted = h.ramp_open;
    s.door_wanted = h.door_open;
    for (const auto& l : h.legs) s.legs += l.touches;
    return s;
}

ShipState Sim::ship() const {
    ShipState s = ship_now();
    if (!in_->ship) return s;
    const double t = in_->left / STEP;
    s.pos = in_->base() + glm::mix(in_->ship->old_pos, in_->ship->pos, t);
    s.rot = glm::normalize(glm::slerp(in_->ship->old_rot, in_->ship->rot, t));
    return s;
}

std::vector<Thing> Sim::flames() const {
    std::vector<Thing> all;
    if (!in_->ship) return all;
    const auto& h = *in_->ship;
    const ShipState s = ship();
    for (size_t i = 0; i < h.computer.jets.size() && i < h.computer.fire.size(); ++i) {
        const ship::Thruster& j = h.computer.jets[i];
        const double burn = h.computer.fire[i] * j.works;
        if (burn < 0.02) continue;
        const double wide = j.most > 2e5 ? 0.38 : j.most > 9e4 ? 0.22 : 0.12, lengthy = wide * (2 + 7 * burn);
        all.push_back({Thing::Flame, 0, s.pos + s.rot * (j.at - j.push * lengthy * 0.8), s.rot * dquat(dvec3(0, 0, 1), -j.push + dvec3(0, 0, 1e-6)), glm::vec3(wide, wide, lengthy),
                       glm::vec3(0.35f, 0.6f, 1.0f) * float(0.4 + 2.2 * burn), 0});
    }
    return all;
}

ship::Computer& Sim::computer() {
    if (!in_->ship) throw std::runtime_error("no ship");
    return in_->ship->computer;
}
void Sim::fly(const ship::Pilot& p) {
    if (in_->ship) in_->ship->pilot = p;
}
void Sim::toggle_ramp() {
    if (in_->ship) in_->ship->ramp_open = !in_->ship->ramp_open;
}
void Sim::toggle_door() {
    if (in_->ship) in_->ship->door_open = !in_->ship->door_open;
}
void Sim::sit() { in_->sit(); }
void Sim::stand_up() {
    Impl& in = *in_;
    if (!in.seated) return;
    if (!in.in_craft) return in.stand_up();
    in.seated = false;
    in.craft->piloted = false;
    in.down = 0;
    const dvec3 g = in.craft->felt(in.craft_seat.exit + dvec3(0, 0.9, 0));
    const dvec3 up = glm::length(g) > 1e-3 ? -glm::normalize(g) : dvec3(0, 1, 0);
    in.make_person(in.craft_seat.exit, up, dvec3(0));
    in.refresh();
    in.was = in.is = in.look();
}

Sim::Use Sim::in_reach() const {
    const Impl& in = *in_;
    if (!in.body || !in.ship || in.seated || in.in_craft) return Use::Nothing;
    const dvec3 eyes = in.aboard ? in.is.eyes : in.into(in.is.eyes);
    const dvec3 look = (in.aboard ? dquat(1, 0, 0, 0) : glm::conjugate(in.ship->rot)) * in.is.rot * dvec3(0, 0, -1);
    Use best = Use::Nothing;
    double most = 0.4;          // how straight one must look at it
    auto offer = [&](Use u, const dvec3& at, double reach) {
        const dvec3 d = at - eyes;
        if (glm::length(d) > reach) return;
        const double c = glm::dot(glm::normalize(d), look);
        if (c > most) most = c, best = u;
    };
    if (in.aboard) {
        offer(Use::Seat, ship::SEAT + dvec3(0, 1.0, 0), 1.9);
        offer(Use::Door, {0, 1.2, -1.7}, 2.2);
        offer(Use::Door, {1.1, 1.2, -1.7}, 1.8);
    }
    const ship::Part r = ship::ramp(in.ship->ramp);
    offer(Use::Ramp, dvec3(r.at), 3.2);
    for (double x : {-1.75, 1.75}) offer(Use::Ramp, {x, 1.2, 4.9}, 2.8);
    return best;
}

void Sim::use() {
    switch (in_reach()) {
    case Use::Seat: sit(); break;
    case Use::Door: toggle_door(); break;
    case Use::Ramp: toggle_ramp(); break;
    case Use::Nothing: break;
    }
}

// ---- holding

Target Sim::aim(const Grip& g) const { return in_->aim(g); }
bool Sim::grab(const Grip& g) { return in_->grab(g); }
void Sim::let_go() { in_->hold.id = 0; }
void Sim::fling(const Grip& g) { in_->fling(g); }
void Sim::reach_out(double metres) {
    auto& h = in_->hold;
    h.wish = glm::clamp(h.wish + metres, h.grip.least, h.grip.most);
}
void Sim::turn_held(const glm::dvec2& by) {
    auto& h = in_->hold;
    h.rot = glm::normalize(glm::angleAxis(by.x, dvec3(0, 1, 0)) * glm::angleAxis(by.y, dvec3(1, 0, 0)) * h.rot);
}
Held Sim::held() const {
    Held h;
    if (!in_->hold.id) return h;
    for (const Thing& t : things())
        if (t.id == in_->hold.id) h = {t.id, t.pos, t.mass, t.mass * (t.aboard ? ship::ROOM_GRAVITY : glm::length(in_->world.gravity(t.pos))), in_->hold.strain};
    return h;
}
