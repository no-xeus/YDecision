// Spacecraft SDK S9 part 2: a compiled ship's interior in Jolt. Tug cabin floor y = 0, rear wall z = -1 (engine door
// at x = 1), cockpit door at z = -6; lander ramp on its hinge.
#include "craft/flight.h"
#include "craft/joints.h"
#include "craft_jolt.h"

#include <cmath>
#include <cstdio>

using namespace craft;
using glm::dvec3;

static int failed = 0;
static void check(bool ok, const char* what, double value = 0) {
    std::printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    if (!ok) ++failed;
}
static const std::string DIR = std::string(YD_CRAFT) + "/ships/";
static void run(CraftBody& b, double s, const dvec3& g) { for (int i = 0; i < int(s * 120 + 0.5); ++i) b.step(1.0 / 120, [&](const dvec3&) { return g; }); }

int main() {
    Loaded l = load(DIR + "test_tug.ship.json");
    const Definition& d = *l.def;
    const Compiled c = compile(d);
    State s = fresh(d, 0.8);
    for (auto& [id, o] : s.openings) o.pos = o.target = 0;

    std::printf("-- The interior as built\n");
    {
        CraftBody b(d, c);
        b.sync(s);
        const auto n = b.counts();
        check(n.static_shapes > 30 && n.leaves == 5 && n.exterior_shapes >= 2, "walls and parts static, five leaves, an exterior", double(n.static_shapes));
        check(b.ray({0, 1, -3}, {0, 1, -7}) < 1, "the shut cockpit door stops a ray", b.ray({0, 1, -3}, {0, 1, -7}));
        s.openings["cockpit_door"].pos = 1;
        b.sync(s);
        check(b.ray({0, 1, -3}, {0, 1, -7}) == 1, "open, it passes");
        check(b.ray({0, 1, -3}, {0, -1, -3}) < 1 && b.ray({1.0, 1, -3}, {1.0, 1, -8}) < 1, "the floor and the cockpit wall beside the door are solid");
        s.openings["cockpit_door"].pos = 0;
        b.sync(s);
    }

    std::printf("-- What is aboard feels gravity and acceleration\n");
    {
        CraftBody b(d, c);
        b.sync(s);
        const auto crate = b.add_loose({0, 1.0, -3}, dvec3(0.15), 20);
        run(b, 2, {0, -9.80665, 0});
        const double y = b.position(crate).y;
        check(std::abs(y - 0.15) < 0.03, "artificial gravity: the crate rests on the cabin floor", y);
        run(b, 3, {0, -9.80665, 3.0});   // the ship accelerates forward (-z): things are pressed back (+z)
        const double z = b.position(crate).z;
        check(z > -1.25 && z < -1.1, "the ship accelerates: the crate slides back against the rear wall", z);
        CraftBody f(d, c);
        f.sync(s);
        const auto drift = f.add_loose({0, 1.0, -3}, dvec3(0.15), 20);
        run(f, 1, {0, 0, 0});
        check(std::abs(f.position(drift).y - 1.0) < 1e-6, "gravity off, coasting: it floats where it was", f.position(drift).y);
    }

    std::printf("-- Doors and joints follow the state\n");
    {
        CraftBody b(d, c);
        b.sync(s);
        const auto ball = b.add_loose({0, 1, -3}, dvec3(0.1), 2, {0, 0, -3});
        run(b, 2, {0, 0, 0});
        check(b.position(ball).z > -6, "thrown at the shut cockpit door: it stays in the cabin", b.position(ball).z);
        s.openings["cockpit_door"].pos = 1;
        b.sync(s);
        const auto ball2 = b.add_loose({0, 1, -3}, dvec3(0.1), 2, {0, 0, -3});
        run(b, 1.5, {0, 0, 0});
        check(b.position(ball2).z < -6, "door open: into the cockpit", b.position(ball2).z);

        Loaded ll = load(DIR + "test_lander.ship.json");
        const Definition& ld = *ll.def;
        const Compiled lc = compile(ld);
        State ls = fresh(ld, 0.8);
        CraftBody lb(ld, lc);
        check(lb.counts().jointed >= 5, "lander: ramp leaf, engine and gear are kinematic", double(lb.counts().jointed));
        const int hinge = ld.find("joint", "ramp_hinge");
        ls.joints["ramp_hinge"] = ld.joints[size_t(hinge)].hi;
        lb.sync(ls);
        const auto poses = joint_poses(ld, ls);
        const Aabb want = posed_box(ld, poses, ld.find("component", "ramp_leaf"));
        const dvec3 mid = (want.min + want.max) * 0.5;
        // A ray down through where the open leaf lies hits it.
        check(lb.ray(mid + dvec3(0, 2, 0), mid - dvec3(0, 2, 0)) < 1, "the open ramp leaf is where the hinge put it");
    }
    std::printf(failed ? "%d FAILED\n" : "all good\n", failed);
    return failed ? 1 : 0;
}
