// Spacecraft SDK S9: the compiler and its runtime queries on the fixtures (tug: two sectors, four rooms, five
// openings; lander: ramp and gear joints; two-deck: stairs, lift, shaft).
#include "craft/compile.h"
#include "craft/json.h"
#include "craft/plan.h"
#include "craft/runtime.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <set>
#include <string>

using namespace craft;
namespace fs = std::filesystem;

static int failed = 0;
static void check(bool ok, const char* what, double value = 0) {
    std::printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    if (!ok) ++failed;
}
static const std::string DIR = std::string(YD_CRAFT) + "/ships/";
static bool solid_at(const std::vector<Shape>& shapes, const dvec3& p, const char* kind = nullptr) {
    for (const auto& s : shapes) if ((!kind || s.kind == kind) && s.box.contains(p)) return true;
    return false;
}
static bool has(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }
static bool has_code(const Compiled& c, const char* code) {
    for (const auto& x : c.diagnostics) if (x.code == code) return true;
    return false;
}

int main() {
    std::printf("-- Every fixture compiles\n");
    for (const char* f : {"test_tug", "test_lander", "test_two_deck", "test_aircraft", "legacy_utility"}) {
        Loaded l = load(DIR + f + ".ship.json");
        if (!l.ok()) { check(false, f); continue; }
        const Compiled c = compile(*l.def);
        bool err = false;
        for (const auto& x : c.diagnostics) err |= x.error;
        check(!err && !c.lod.empty() && manifest_json(*l.def, c) == manifest_json(*l.def, compile(*l.def)), f, double(c.collision.size()));
    }

    Loaded tl = load(DIR + "test_tug.ship.json");
    const Definition& d = *tl.def;
    const Compiled c = compile(d);
    const int cockpit = d.find("compartment", "cockpit"), cabin = d.find("compartment", "cabin"), engine = d.find("compartment", "engine_room");

    std::printf("-- Collision: walls with the openings cut out\n");
    check(solid_at(c.collision, {0, 0, -3}, "wall") && solid_at(c.collision, {0, 2.2, -3}, "wall"), "the cabin has a floor and a ceiling");
    check(solid_at(c.collision, {1.0, 1, -6}, "wall") && !solid_at(c.collision, {0, 1, -6}, "wall"), "the cockpit wall stands, its doorway is open");
    check(solid_at(c.collision, {0, 1, -6}, "leaf"), "the cockpit door leaf fills the doorway");
    check(!solid_at(c.collision, {0, 2.2, 2.5}, "wall") && solid_at(c.collision, {1.2, 2.2, 2.5}, "wall"), "the reactor hatch cuts the engine-room ceiling (0.4 m below the hull)");
    check(!solid_at(c.collision, {1.0, 1.0, 0.6}, "wall"), "no wall inside the engine room's two boxes");
    size_t walls = 0;
    for (const auto& s : c.collision) walls += s.kind == "wall";
    std::set<std::string> ids;
    for (const auto& s : c.collision) ids.insert(s.id);
    check(ids.size() == c.collision.size(), "collision IDs are unique", double(walls));
    bool no_dup = true;
    for (size_t i = 0; i < c.collision.size(); ++i)
        for (size_t j = i + 1; j < c.collision.size(); ++j)
            if (c.collision[i].kind == "wall" && c.collision[j].kind == "wall" && c.collision[i].box.min == c.collision[j].box.min && c.collision[i].box.max == c.collision[j].box.max) no_dup = false;
    check(no_dup, "a shared wall is built once");
    check(!has_code(c, "PORTAL_FACE"), "every opening found its face");

    std::printf("-- Navigation and LOD\n");
    check(c.nav.size() == 2 * d.openings.size(), "every opening joins its two sides", double(c.nav.size()));
    check(c.lod[0].level == "ship" && c.lod[0].children.size() == 3, "LOD: the ship over fore, aft and the unsectored");
    const Box& sb = c.lod[0].bounds;
    check(sb.min.z <= -9 && sb.max.z >= 10, "ship bounds take in the structure", sb.max.z - sb.min.z);
    check(c.sector_of_room[size_t(cockpit)] == "fore" && c.sector_of_room[size_t(engine)] == "aft", "rooms in their sectors");

    std::printf("-- Incremental output\n");
    {
        const std::string out = std::string(YD_BUILD) + "/compile_test_out";
        fs::remove_all(out);
        const WriteReport a = write(d, c, out);
        const WriteReport b = write(d, c, out);
        check(a.written.size() == 4 && b.written.empty() && b.unchanged.size() == 4, "first write: manifest and 3 chunks; again: nothing", double(a.written.size()));
        auto v = json::parse(*json::read_file(DIR + "test_tug.ship.json"));
        for (auto& x : const_cast<json::Value*>(v->get("components"))->items)
            if (x.get("id")->s == "nanotech") const_cast<json::Value*>(x.get("at"))->items[0].n = 0.1;
        json::Writer w;
        w.raw(*v);
        Loaded e = load_text(w.str(), DIR + "test_tug.ship.json");
        const WriteReport r = write(*e.def, compile(*e.def), out);
        check(r.written.size() == 2 && r.written[0] == "test_tug.sector.aft.json" && r.written[1] == "test_tug.manifest.json",
              "moving a part in aft rewrites the aft chunk and the manifest only", double(r.written.size()));
        const std::string m = *json::read_file(out + "/test_tug.manifest.json");
        check(m.find(fs::path(YD_CRAFT).string()) == std::string::npos && m.find("\"ydship-manifest/1\"") != std::string::npos, "no absolute paths; versioned");
        fs::remove_all(out);
    }

    {
        size_t shapes = 0;
        for (const auto& [id, text] : sector_json(d, c)) shapes += json::parse(text)->get("collision")->items.size();
        check(shapes == c.collision.size(), "the chunks carry every compiled shape (walls, leaves, parts, structure)", double(shapes));
    }

    std::printf("-- Plan pictures\n");
    {
        State st = fresh(d, 0.8);
        st.broken.insert("bus_cool");
        PlanOptions po;
        po.overlay = "power";
        PlanLegend lg;
        const Image a = plan(d, c, &st, nullptr, po, &lg), b = plan(d, c, &st, nullptr, po);
        const auto pa = png(a);
        check(pa.size() > 8 && pa[1] == 'P' && pa == png(b) && a.w == 1200 && a.h > 100, "a PNG, the same bytes twice", double(a.h));
        check(!lg.notes.empty() && lg.notes[0].find("1 cut") != std::string::npos, "the power overlay counts the cut cable", 0);
        po.side = true, po.overlay = "collision", po.deck = "main";
        const Image s = plan(d, c, nullptr, nullptr, po);
        check(s.w == 1200 && s.h < a.h, "side view, one deck", double(s.h));
    }

    std::printf("-- Visibility through portals\n");
    auto shut = [&](State st) { for (auto& [id, o] : st.openings) o.pos = o.target = 0; return st; };   // interior doors are normally open
    State s = shut(fresh(d, 0.8));
    const dvec3 eye_cabin(0, 1.6, -3);
    View v = visible(d, s, eye_cabin);
    check(v.eye_room == cabin && v.rooms.size() == 1 && !v.exterior, "doors shut: the cabin alone", double(v.rooms.size()));
    s.openings["cockpit_door"].pos = 1;
    v = visible(d, s, eye_cabin);
    check(has(v.rooms, cockpit) && !has(v.rooms, engine), "cockpit door open: the cockpit too");
    s.openings["lock_inner"].pos = 1, s.openings["lock_outer"].pos = 0.5;
    v = visible(d, s, eye_cabin);
    check(v.exterior, "both airlock doors open: the outside");
    View out = visible(d, s, {0, 1, -30});
    check(out.eye_room == EXTERIOR && out.exterior && has(out.rooms, d.find("compartment", "airlock")), "outside: the airlock through its open door");

    std::printf("-- Residency: required nearby geometry is never dropped\n");
    {
        Compiled cc = c;
        View all = visible(d, s, eye_cabin);
        const Residency big = plan_residency(d, cc, all, eye_cabin, 256);
        check(!big.over && big.drop.empty(), "under the cap: everything kept", double(big.keep.size()));
        const Residency tight = plan_residency(d, cc, all, eye_cabin, 0);
        check(tight.over && tight.code == "BUDGET_REQUIRED" && tight.keep.size() == tight.required && tight.required > 0,
              "cap below what the view needs: kept anyway, and reported", double(tight.required));
    }

    std::printf("-- Collision follows the state\n");
    {
        State t = shut(fresh(d, 0.8));
        check(solid_at(active_collision(d, c, t), {0, 1, -6}, "leaf"), "door shut: its leaf is solid");
        t.openings["cockpit_door"].pos = 1;
        check(!solid_at(active_collision(d, c, t), {0, 1, -6}, "leaf"), "door open: walk through");
        Loaded ll = load(DIR + "test_lander.ship.json");
        const Definition& ld = *ll.def;
        const Compiled lc = compile(ld);
        State ls = fresh(ld, 0.8);
        auto leaf = [&](const State& st) {
            for (const auto& x : active_collision(ld, lc, st)) if (x.owner == "ramp_leaf") return x.box;
            return Box{};
        };
        const Box shut = leaf(ls);
        ls.joints["ramp_hinge"] = ld.joints[size_t(ld.find("joint", "ramp_hinge"))].hi;
        const Box open = leaf(ls);
        check(glm::length(open.mid() - shut.mid()) > 0.5, "the ramp leaf's box follows its hinge", glm::length(open.mid() - shut.mid()));
        bool gear = false;
        for (const auto& x : lc.collision) gear |= x.owner == "gear_nose" && x.kind == "joint_part" && x.joint >= 0;
        check(gear, "gear legs are joint parts");
        Loaded tw = load(DIR + "test_two_deck.ship.json");
        const Compiled twc = compile(*tw.def);
        State tws = fresh(*tw.def, 0.8);
        const View up = visible(*tw.def, tws, {0, 1.6, -4.5});
        check(has(up.rooms, tw.def->find("compartment", "corridor_upper")), "the stairwell is always open: the upper deck shows from the lower");
        check(!has_code(twc, "PORTAL_FACE"), "two-deck: every opening on a face");
    }

    std::printf("-- Moving frame and origin rebasing\n");
    {
        ShipFrame f;
        f.pos = dvec3(4.2e9, -1.3e7, 7.7e8);
        f.rot = glm::angleAxis(0.7, glm::normalize(dvec3(0.2, 1, 0.1)));
        f.vel = dvec3(1200, 0, -300);
        f.omega = dvec3(0, 0.1, 0);
        const dvec3 seat(0.4, 1.1, -7.2);
        const dvec3 w0 = f.to_world(seat);
        const double err = glm::length(f.to_local(w0) - seat);
        check(err < 1e-5, "local -> world -> local at 4e9 m", err);
        ShipFrame g = f;
        g.rebase(dvec3(4.2e9, 0, 7.7e8));
        const double moved = glm::length(g.to_world(seat) - (w0 - dvec3(4.2e9, 0, 7.7e8)));
        check(moved < 1e-5, "rebasing moves the world, not the occupant", moved);
        const dvec3 vp = f.velocity_at(seat);
        check(std::abs(glm::length(vp - f.vel) - glm::length(glm::cross(f.omega, f.rot * seat))) < 1e-9, "a seat's velocity includes the ship's turn");
        State::Motion m;
        m.rot = f.rot, m.omega = dvec3(0, 0, 0.2);
        check(glm::length(frame_of(m).omega - f.rot * dvec3(0, 0, 0.2)) < 1e-12, "motion's ship-axis spin goes to world axes");
    }

    std::printf("-- LOD selection\n");
    {
        State t = shut(fresh(d, 0.8));
        const double fov = 1.0, h = 1080;
        const View far = visible(d, t, {0, 0, -1e5});
        const auto a = select_lod(d, c, far, {0, 0, -1e5}, fov, h);
        check(a.size() == 1 && a[0].node == 0 && a[0].proxy, "100 km out: the ship's stand-in only");
        const View near = visible(d, t, {0, 1, -15});
        const auto b = select_lod(d, c, near, {0, 1, -15}, fov, h);
        check(b.size() > 1, "15 m out: sectors and hull parts", double(b.size()));
        const View in = visible(d, t, eye_cabin);   // doors shut
        const auto e = select_lod(d, c, in, eye_cabin, fov, h);
        check(e.size() == 1 && c.lod[size_t(e[0].node)].id == "cabin" && !e[0].proxy, "inside, doors shut: the cabin at full detail, no exterior");
    }
    std::printf(failed ? "%d FAILED\n" : "all good\n", failed);
    return failed ? 1 : 0;
}
