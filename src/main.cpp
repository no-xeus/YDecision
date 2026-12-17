#include "rivers.h"
#include "figure.h"
#include "craft_play.h"
#include "menu.h"
#include "renderer.h"
#include "residents.h"
#include "sites.h"
#include "yard.h"
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

using glm::dvec3;
using Clock = std::chrono::steady_clock;

struct Options {
    std::string shots, descent, only;   // only: pictures whose name has this in it
    std::string assets = YD_ASSETS;     // where the benchmark assets are (cmake --build build --target assets)
    std::string asset_bench;            // folder for the asset benchmark's pictures and numbers
    std::string asset_stream;           // folder for the streaming and lifecycle benchmark (many distinct assets)
    std::string craft_bench;            // folder for the SDK benchmark ships in the engine (pictures, craft_bench.jsonl)
    std::string craft_only;             // --craft-only: runs whose name starts so (e.g. bench_capital_400)
    std::string craft_inspect;          // folder for one catalog ship's inspection pictures (--craft-only names it)
    std::string asset_assembly, assembly_out;   // an assembly manifest (.yds) and where its pictures go
    std::vector<std::string> assembly_shots;    // NAME:EX,EY,EZ:AX,AY,AZ extra assembly pictures, manifest space (+y up, -z front)
    std::string asset_diverse;          // folder for distinct assets against instances of one, shadows from meshes or boxes
    VkExtent2D size{1600, 900};
    bool studio = false;
    int rig = 0;
    float key = 0, power = 1, orbit = 0, zoom = 1, time = 2;
    bool vsync = true, validate = false;
    uint32_t overlay = 0;               // the ground's debug view in pictures, as F2
};

static glm::vec3 paint(uint32_t i) {
    static const glm::vec3 c[] = {{0.45f, 0.30f, 0.13f}, {0.10f, 0.22f, 0.36f}, {0.50f, 0.12f, 0.06f}, {0.34f, 0.36f, 0.36f}, {0.12f, 0.28f, 0.16f}, {0.62f, 0.46f, 0.08f}};
    return c[i % std::size(c)];
}
// A pyramid of crates on the ground `ahead` metres before a camera, with a few balls on top.
static void pile(Sim& sim, const World& w, const Camera& c, double ahead) {
    const Body& b = w.nearest(c.pos);
    const dvec3 up = glm::normalize(c.pos - b.pos);
    dvec3 front = c.forward() - up * glm::dot(c.forward(), up);
    front = glm::length(front) > 1e-3 ? glm::normalize(front) : glm::normalize(glm::cross(up, dvec3(0.3, 1, 0.2)));
    const dvec3 right = glm::cross(front, up), mid = c.pos + front * ahead;
    const glm::dquat rot = glm::normalize(glm::quat_cast(glm::dmat3(right, up, -front)));
    auto ground = [&](const dvec3& p) { return glm::normalize(p - b.pos); };
    double high = -1e30;
    for (int x = -2; x <= 2; ++x) high = std::max(high, b.height(ground(mid + right * double(x))));
    const dvec3 base = b.pos + ground(mid) * (b.radius + high);
    constexpr float H = 0.45f;
    uint32_t n = 0;
    for (int row = 0; row < 5; ++row)
        for (int i = 0; i < 5 - row; ++i, ++n)
            sim.add({.pos = base + right * ((i - (4 - row) * 0.5) * (2 * H + 0.06)) + up * (H + 0.02 + row * (2 * H + 0.005)), .rot = rot, .half = glm::vec3(H), .color = paint(n * 7 + row), .density = 150});
    for (int i = 0; i < 3; ++i)
        sim.add({.kind = Thing::Ball, .pos = base + right * (i * 1.3 - 4.5) + up * (0.5 + i), .half = glm::vec3(0.3f + 0.1f * i), .color = paint(i + 2), .density = 200});
}
static uint32_t hurl(Sim& sim, const Camera& c, Thing::Kind kind, double speed) {
    static uint32_t n = 0;
    ThingSpec s;
    s.kind = kind;
    s.half = glm::vec3(kind == Thing::Ball ? 0.2f : 0.25f);
    s.pos = c.pos + c.forward() * 1.0;
    s.vel = c.vel + c.forward() * speed;
    s.rot = c.rot;
    s.color = paint(++n);
    s.density = kind == Thing::Ball ? 1200 : 300;
    return sim.add(s);
}

// Where the gun is held, as seen from the eyes. `kick` runs from 1 to 0 after a shot, `out` from 0 to 1 while it is drawn.
struct Gun {
    dvec3 at;
    glm::dquat rot;
};
static Gun hold_gun(const Person& me, double kick, double out) {
    return {me.eyes + me.rot * dvec3(0.21, -0.23 - (1 - out) * 0.35, -0.50 + kick * 0.08),
            me.rot * glm::angleAxis(0.07 + (1 - out) * -0.9, dvec3(1, 0, 0)) * glm::angleAxis(0.05, dvec3(0, 1, 0))};
}
// Where the hands belong: on the ship's sticks, round the gun's grip, at the sides of what is carried.
static std::array<Hand, 2> hands_for(const Sim& sim, const Person& me, const Gun* gun) {
    std::array<Hand, 2> h;   // left, right
    if (me.seated && sim.in_craft()) {   // an SDK ship's seat: hands forward on the controls of the benchmark helm
        for (int i = 0; i < 2; ++i) {
            const double side = i ? 1 : -1;
            h[size_t(i)] = {true, me.eyes + me.rot * dvec3(side * 0.24, -0.52, -0.42), me.rot * dvec3(-side * 0.1, -0.15, -1), me.rot * dvec3(side, 0.25, 0)};
        }
        return h;
    }
    if (me.seated) {
        const ShipState s = sim.ship();
        for (int i = 0; i < 2; ++i) {
            const double side = i ? 1 : -1;
            h[size_t(i)] = {true, s.pos + s.rot * dvec3(side * 0.39, 0.885, -3.435), s.rot * dvec3(-side * 0.1, -0.15, -1), s.rot * dvec3(side, 0.25, 0)};
        }
        return h;
    }
    if (gun) {
        h[1] = {true, gun->at + gun->rot * dvec3(0.028, -0.105, 0.215), gun->rot * dvec3(-0.08, -0.12, -1), gun->rot * dvec3(1, 0.1, 0)};
        return h;
    }
    const Held held = sim.held();
    if (!held.id) return h;
    const Thing t = sim.thing(held.id);
    const dvec3 right = me.rot * dvec3(1, 0, 0), ahead = me.rot * dvec3(0, 0, -1);
    double wide = t.half.x;
    if (t.kind == Thing::Box) {
        wide = 0;
        for (int i = 0; i < 3; ++i) wide += std::abs(glm::dot(glm::mat3_cast(t.rot)[i], right)) * double(t.half[i]);
    }
    for (int i = 0; i < 2; ++i) {
        const dvec3 out = right * (i ? 1.0 : -1.0);
        h[size_t(i)] = {true, held.pos + out * (wide + 0.03) - ahead * 0.12 - me.up * 0.05, glm::normalize(ahead - out * 0.12), out};
    }
    return h;
}
// near: seen with the eyes of who holds it.
static std::vector<Thing> gun_parts(const Gun& gun, const Held& held, double kick, double time, bool near) {
    std::vector<Thing> all;
    const glm::dquat& hand = gun.rot;
    const double use = held.id ? 0.35 + 0.65 * held.strain : 0.12;
    const glm::vec3 glow = glm::mix(glm::vec3(0.15f, 0.65f, 1.0f), glm::vec3(1.0f, 0.35f, 0.08f), float(held.id ? glm::smoothstep(0.5, 1.0, held.strain) : 0));
    auto put = [&](Thing::Kind k, const dvec3& at, const glm::vec3& half, const glm::vec3& color, const glm::dquat& turn = {1, 0, 0, 0}) {
        all.push_back({k, 0, gun.at + hand * at, hand * turn, half, color, 0, false, false, near});
    };
    const glm::vec3 dark(0.06f, 0.065f, 0.07f), pale(0.42f, 0.43f, 0.42f), orange(0.62f, 0.20f, 0.03f);
    put(Thing::Plain, {0, 0, 0.02}, {0.045f, 0.055f, 0.17f}, pale);
    put(Thing::Plain, {0, 0.062, 0.03}, {0.026f, 0.012f, 0.14f}, dark);
    put(Thing::Plain, {0, -0.02, -0.20}, {0.030f, 0.030f, 0.09f}, dark);
    put(Thing::Plain, {0, -0.12, 0.12}, {0.024f, 0.075f, 0.034f}, dark, glm::angleAxis(0.3, dvec3(1, 0, 0)));
    put(Thing::Plain, {0, 0, 0.11}, {0.050f, 0.035f, 0.05f}, orange);
    for (int i = 0; i < 3; ++i) {   // three claws round the mouth, opening with use
        const glm::dquat round = glm::angleAxis(i * 2.0943951 + 0.5236, dvec3(0, 0, 1));
        put(Thing::Plain, dvec3(0, -0.02, -0.33) + round * dvec3(0, 0.052 + 0.03 * use, 0), {0.012f, 0.010f, 0.08f}, pale, round * glm::angleAxis(0.25 * use, dvec3(1, 0, 0)));
    }
    put(Thing::Lamp, {0, -0.02, -0.293}, {0.020f, 0.020f, 0.006f}, glow * float(0.6 + 1.6 * use));
    for (double s : {-1.0, 1.0}) put(Thing::Lamp, {s * 0.046, 0.02, 0.0}, {0.001f, 0.006f, 0.08f}, glow * float(0.3 + use));
    if (held.id) {
        const dvec3 from = gun.at + hand * dvec3(0, -0.02, -0.34);
        const glm::dquat along(dvec3(0, 0, 1), glm::normalize(held.pos - from));
        for (int i = 0; i < 4; ++i) {   // strands that part towards the thing and wind round each other
            const double t = time * 7 + i * 2.0943951;
            const dvec3 to = held.pos + along * dvec3(std::cos(t), std::sin(t), 0) * (i < 3 ? 0.16 : 0.0), way = to - from;
            const double len = glm::length(way);
            const float thick = i < 3 ? 0.007f : 0.016f;
            all.push_back({Thing::Flame, 0, from + way * 0.5, glm::normalize(glm::dquat(dvec3(0, 0, 1), way / len)), glm::vec3(thick, thick, float(len / 2)), glow * (i < 3 ? 1.0f : 0.35f), 0});
        }
    }
    if (kick > 0.02) put(Thing::Flame, {0, -0.02, -0.5}, glm::vec3(0.06f, 0.06f, 0.3f), glow * float(6 * kick), glm::angleAxis(3.14159265, dvec3(0, 1, 0)));
    return all;
}
// Round who walks, with Alt: across and up from behind them, while they go on facing their way.
static Camera around(const Sim& sim, const Person& me, const glm::dvec2& turn) {
    const dvec3 level = me.rot * dvec3(1, 0, 0), back = glm::normalize(glm::cross(level, me.up));
    const glm::dquat stand = glm::normalize(glm::quat_cast(glm::dmat3(glm::cross(me.up, back), me.up, back)));
    Camera c;
    c.rot = stand * glm::angleAxis(-turn.x, dvec3(0, 1, 0)) * glm::angleAxis(-turn.y, dvec3(1, 0, 0));
    c.vel = me.vel;
    const dvec3 middle = me.feet + me.up * 1.15, to = middle + c.rot * dvec3(0, 0, 2.9);
    const double far = sim.ray(middle, to);
    c.pos = glm::mix(middle, to, Camera::boom_fraction(far));
    return c;
}
// Over the right shoulder of who walks, as near as walls allow.
static Camera behind(const Sim& sim, const Person& me) {
    Camera c;
    c.rot = me.rot;
    c.vel = me.vel;
    const dvec3 side = me.eyes + me.rot * dvec3(0.62, 0, 0), to = me.rot * dvec3(0.62, 0.15, 2.5);
    const dvec3 from = glm::mix(me.eyes, side, std::max(0.0, sim.ray(me.eyes, side) - 0.2));
    const double far = sim.ray(from, me.eyes + to);
    c.pos = glm::mix(from, me.eyes + to, Camera::boom_fraction(far));
    return c;
}
// Into the pilot's seat of a ship that hangs `above` metres over a place.
static void take_off(Sim& sim, const dvec3& from, const dvec3& front, double above) {
    sim.put_ship(from, front, above);
    sim.board();
}

static void save_png(const std::string& path, VkExtent2D s, const std::vector<uint8_t>& rgba) {
    SDL_Surface* f = SDL_CreateSurfaceFrom(int(s.width), int(s.height), SDL_PIXELFORMAT_RGBA32, const_cast<uint8_t*>(rgba.data()), int(s.width) * 4);
    const bool ok = f && SDL_SavePNG(f, path.c_str());
    SDL_DestroySurface(f);
    if (!ok) throw std::runtime_error("cannot write " + path + ": " + SDL_GetError());
}

// Chooses what one looks like. Left and right are chosen on their own unless linked; what is not touched stays.
static void look_panel(Look& l) {
    static bool linked = false;
    const BodyFile& f = body_file();
    auto choose = [&](const char* what, Slot s, bool none, const char* no_name = "none") {
        ImGui::SetNextItemWidth(150);
        bool changed = false;
        if (ImGui::BeginCombo(what, l.wears[s] < 0 ? no_name : l.name(s).c_str())) {
            for (int i = none ? -1 : 0; i < int(f.kinds[s].size()); ++i)
                if (ImGui::Selectable(i < 0 ? no_name : f.kinds[s][size_t(i)].c_str(), i == l.wears[s])) l.wears[s] = i, changed = true;
            ImGui::EndCombo();
        }
        return changed;
    };
    ImGui::PushID("look");
    ImGui::TextDisabled("people");
    for (size_t i = 0; i < people().size(); ++i) {
        if (i % 3) ImGui::SameLine();
        if (ImGui::SmallButton(people()[i].name)) l = people()[i].look;
        ImGui::SetItemTooltip("%s", people()[i].where);
    }
    bool scan = l.scanned;
    if (ImGui::Checkbox("scanned head (benchmark)", &scan)) l.scan(scan);
    ImGui::SetItemTooltip("Face and hair from a licensed head scan instead of the generated ones; see Documentation/Portrait.md");
    choose("face", Face, true, "enclosed");
    choose("hair", Hair, true);
    choose("headwear", Headwear, true);
    choose("implant", Implant, true);
    ImGui::SetNextItemWidth(150);
    int shape = int(l.build);
    if (ImGui::Combo("build", &shape, BUILD_NAMES, int(std::size(BUILD_NAMES)))) l.build = Build(shape);
    ImGui::SetNextItemWidth(150);
    ImGui::SliderFloat("torso length", &l.stature, -.065f, .065f, "%+.3f m");
    ImGui::ColorEdit3("complexion", &l.tone.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_NoInputs);
    if (ImGui::TreeNode("Facial detail")) {
        const char* labels[] = {"Jaw width", "Cheek volume", "Nose projection", "Chin length",
                                "Iris lightness", "Brow thickness", "Hair lightness", "Freckles"};
        for (int i = 0; i < 8; ++i) {
            ImGui::SetNextItemWidth(150);
            ImGui::SliderFloat(labels[i], i < 4 ? &l.features[i] : &l.finishing[i-4], -1, 1, "%+.2f");
        }
        if (ImGui::SmallButton("Reset facial detail")) l.features = l.finishing = glm::vec4(0);
        ImGui::TreePop();
    }
    ImGui::TextDisabled("body, left and right");
    ImGui::SameLine();
    ImGui::Checkbox("linked", &linked);
    const struct {
        const char* name;
        Slot left;
        bool none;
    } pairs[] = {{"upper arm", UpperArmLeft, false}, {"forearm", ForearmLeft, false}, {"hand", HandLeft, false}, {"thigh", ThighLeft, false}, {"shin", ShinLeft, false}, {"foot", FootLeft, false}, {"sleeve", SleeveLeft, true}, {"trouser leg", LegLeft, true}};
    for (const auto& p : pairs) {
        if (p.left == SleeveLeft) {
            ImGui::TextDisabled("clothes");
            choose("top", Top, true);
            choose("trousers", Trousers, true);
            choose("wrap", Wrap, true);
            choose("harness", Harness, true);
            choose("scarf", Scarf, true);
            choose("shoulders", Guards, true);
        }
        const Slot right = Slot(p.left + 1);
        ImGui::PushID(p.name);
        if (choose("##left", p.left, p.none) && linked) l.wears[right] = l.wears[p.left];
        ImGui::SameLine();
        if (choose("##right", right, p.none) && linked) l.wears[p.left] = l.wears[right];
        ImGui::SameLine();
        ImGui::TextUnformatted(p.name);
        ImGui::PopID();
    }
    for (const auto& [name, s] : {std::pair{"torso", Torso}, std::pair{"waist", Waist}, std::pair{"hips", Hips}}) choose(name, s, false);
    for (size_t i = 0; i < l.dyes.size(); ++i) {
        auto& d = l.dyes[i];
        ImGui::PushID(int(i));
        if (ImGui::ColorEdit3(DYE_NAMES[i], &d.x, ImGuiColorEditFlags_NoInputs)) d.a = 1;
        ImGui::SameLine();
        if (ImGui::SmallButton("Original")) d = glm::vec4(0);
        ImGui::PopID();
    }
    bool pack = l.wears[Pack] >= 0;
    if (ImGui::Checkbox("backpack", &pack)) l.wears[Pack] = pack ? 0 : -1;
    int sealed = int(l.helmet);
    ImGui::SetNextItemWidth(150);
    if (ImGui::Combo("helmet", &sealed, "where there is no air\0always\0never\0")) l.helmet = Look::Sealed(sealed);
    if (l.wears[Face] < 0) ImGui::TextDisabled("an enclosed head is its own helmet");
    else if (l.wears[Wrap] >= 0 && l.wears[Pack] >= 0) ImGui::TextDisabled("the pack sits on top of the wrap");
    ImGui::PopID();
}

// Pictures of every place, each taken once its ground is complete.
// Rendering trial only. Keep the catalogue, gravity, orbit and surface in
// their original coordinates. Y is the provisional spin axis for this preset.
static dvec3 apparent_star(const Body& planet, const WorldClock& clock) {
    return planet.pos + glm::length(planet.pos) * clock.local_sun(-planet.pos, {0,1,0});
}

static void shots(const Options& o, World& world) {
    std::filesystem::create_directories(o.shots);
    Gpu gpu(nullptr, o.size, false, o.validate);
    Renderer r(gpu, world);
    r.hurry();
    r.overlay = o.overlay;
    int n = 0;
    struct Shot {
        std::string name;
        Scene scene;
    };
    std::vector<Shot> all;
    const auto spots = places(world);
    const auto sites = build_sites(world, spots);
    for (size_t i = 0; i < 6; ++i) all.push_back({spots[i].name, {spots[i].cam, {}, nullptr}});
    Person people[2];
    std::deque<Pose> bodies;
    std::deque<Person> persons;
    // Goes on for a while and keeps the body as it is then.
    auto follow = [&](Sim& sim, double seconds, bool own, bool gun = false, const Walk& w = {}, int who = 0, Look::Sealed sealed = Look::Sealed::WithoutAir) {
        Figure f;
        f.look = ::people()[size_t(who)].look;
        f.look.helmet = sealed;
        const int pictures = std::max(int(seconds * 60), 1);
        for (int i = 0; i < pictures; ++i) {
            sim.want(w);
            sim.advance(1 / 60.0);
            const Person me = sim.person();
            const Gun g = hold_gun(me, 0, 1);
            f.follow(sim, me, hands_for(sim, me, gun ? &g : nullptr), own, 1 / 60.0);
        }
        bodies.push_back(f.pose());
        bodies.back().near_arms = own && gun ? 1 : 0;
        return &bodies.back();
    };
    for (int k = 0; k < 2; ++k) {
        // Someone stands before a pile and has thrown a ball into it.
        Camera c = spots[k ? 5 : 3].cam;
        const Body& b = world.nearest(c.pos);
        const dvec3 up = glm::normalize(c.pos - b.pos), sun = glm::normalize(-c.pos);
        const dvec3 low = glm::normalize(sun - up * glm::dot(sun, up)), across = glm::cross(up, low);
        c.look_along(glm::normalize(across - low * 0.5 - up * 0.12), up);
        Sim sim(world);
        sim.enter(c.pos - up * Sim::EYES, c.forward());
        pile(sim, world, c, 8);
        for (int i = 0; i < 180; ++i) sim.step();
        hurl(sim, c, Thing::Ball, 16);
        const Pose* body = follow(sim, 75 / 120.0, true);
        people[k] = sim.person();
        c.pos = people[k].eyes;
        all.push_back({k ? "moon, a ball into crates" : "planet, a ball into crates", {c, sim.things(), &people[k], {}, {}, {}, body}});
    }
    // The ship: landed, from its seat, its hold, and from outside in flight.
    Person seen[24];
    int k = 0;
    auto keep = [&](const char* name, const Sim& sim, const Camera& c, bool person) {
        seen[k] = sim.person();
        all.push_back({name, {c, sim.things(), person ? &seen[k] : nullptr, sim.flames(), sim.ship()}});
        ++k;
    };
    auto steps = [](Sim& sim, double seconds) {
        for (int i = 0; i < int(seconds / Sim::STEP); ++i) sim.step();
    };
    auto from_ship = [](const Sim& sim, const dvec3& eye, const dvec3& at) {
        const ShipState h = sim.ship();
        Camera c;
        c.pos = h.pos + h.rot * eye;
        c.look_along(h.rot * (at - eye), h.rot * dvec3(0, 1, 0));
        return c;
    };
    for (int m = 0; m < 2; ++m) {
        Sim sim(world);
        Camera c = spots[m ? 5 : 3].cam;
        call_ship(sim, world, c, 20);
        sim.toggle_ramp();
        sim.toggle_door();
        steps(sim, 5);
        keep(m ? "moon, the ship has landed" : "planet, the ship has landed", sim, from_ship(sim, {-8.5, 1.5, 13.5}, {0.6, 0.9, 0}), false);
        keep(m ? "moon, the ship from ahead" : "planet, the ship from ahead", sim, from_ship(sim, {7.5, 2.6, -11.5}, {0, 0.9, -1}), false);
        if (m) continue;
        keep("an engine close by", sim, from_ship(sim, {5.2, 1.3, -1.6}, {2.6, 0.5, 2.2}), false);
        for (int i = 0; i < 5; ++i) {
            const ShipState h = sim.ship_now();
            sim.add({.pos = h.pos + h.rot * dvec3(i < 3 ? 1.25 : 1.2, i < 3 ? 0.36 : 1.1, i < 3 ? 0.2 + i * 0.95 : 0.6 + (i - 3) * 1.0), .rot = h.rot, .half = glm::vec3(0.35f), .color = paint(i + 1)});
        }
        steps(sim, 2);
        keep("inside the hold", sim, from_ship(sim, {-1.2, 1.68, 4.4}, {0.25, 1.0, -1.7}), false);
    }
    {
        Sim sim(world);
        take_off(sim, spots[2].cam.pos, spots[2].cam.forward(), 900);
        sim.computer().limit = 160;
        sim.computer().gear_down = false;
        sim.fly({.move = {0, 0.1, -1}, .turn = {0, 0, 0}});
        steps(sim, 12);
        sim.fly({.move = {0, 0.1, -1}, .turn = {0.0, 0.3, 0.35}});
        steps(sim, 0.8);
        const Pose* body = follow(sim, 0.02, true);   // moves on a little, so it goes before the pictures
        Camera c;
        c.pos = sim.person().eyes;
        c.rot = sim.person().rot;
        keep("from the pilot's seat", sim, c, false);
        all.back().scene.body = body;
        c.rot = c.rot * glm::angleAxis(-0.75, dvec3(1, 0, 0));
        keep("down at the sticks", sim, c, false);
        all.back().scene.body = body;
        body = follow(sim, 0.02, false);
        keep("the cockpit", sim, from_ship(sim, {0.75, 1.65, -2.2}, {-0.25, 0.95, -4.4}), false);
        all.back().scene.body = body;
        keep("the pilot", sim, from_ship(sim, {1.15, 1.45, -4.35}, {0.0, 0.95, -3.4}), false);
        all.back().scene.body = body;
        sim.fly({.move = {0, 1, -1}});
        steps(sim, 0.4);
        keep("the ship in flight", sim, from_ship(sim, {-11, 4.5, 17}, {0.5, 0.8, 0}), false);
    }
    for (int m = 0; m < 2; ++m) {   // the gravity gun: a crate near the ship, and something heavy on the moon
        Sim sim(world);
        Camera c = spots[m ? 5 : 3].cam;
        sim.enter(c.pos - glm::normalize(c.pos - world.nearest(c.pos).pos) * Sim::EYES, c.forward());
        call_ship(sim, world, c, 20);
        const dvec3 at = c.pos + c.forward() * 5.0;
        const uint32_t id = sim.add({.pos = at, .rot = c.rot, .half = glm::vec3(m ? 0.8f : 0.45f), .color = paint(m ? 1 : 5), .density = m ? 900.0f : 150.0f});
        sim.step();
        const dvec3 d = glm::conjugate(sim.person_now().rot) * glm::normalize(sim.thing(id).pos - sim.person_now().eyes);
        sim.want({.look = {std::atan2(d.x, -d.z), -std::asin(d.y)}});
        sim.grab(GUN);
        sim.want({.look = {0.1, -0.12}});
        const Pose* body = follow(sim, 1, true, true);
        c.pos = sim.person().eyes;
        c.rot = sim.person().rot;
        keep(m ? "moon, the gun lifts 3.7 t" : "planet, the gun lifts a crate", sim, c, true);
        all.back().scene.extra = gun_parts(hold_gun(sim.person(), 0, 1), sim.held(), 0, 0.3, true);
        all.back().scene.body = body;
        if (m) continue;
        const Pose* armed = follow(sim, 0.5, false, true);
        const Person me = sim.person();
        persons.push_back(me);
        Camera o;
        o.pos = me.eyes + me.rot * dvec3(1.0, 0.1, -0.9);
        o.look_along(me.eyes + me.rot * dvec3(0.05, -0.45, -0.3) - o.pos, me.up);
        all.push_back({"the gun from outside", {o, sim.things(), &persons.back(), sim.flames(), sim.ship(), gun_parts(hold_gun(me, 0, 1), sim.held(), 0, 0.3, false), armed}});
    }
    {   // carried by hand
        Sim sim(world);
        const Camera& c = spots[3].cam;
        const dvec3 up = glm::normalize(c.pos - world.nearest(c.pos).pos);
        sim.enter(c.pos - up * Sim::EYES, c.forward());
        Person me = sim.person_now();
        sim.add({.pos = me.eyes + me.rot * dvec3(0, 0, -1.2), .rot = me.rot, .half = glm::vec3(0.22f), .color = paint(1)});
        sim.step();
        sim.grab(HANDS);
        const Pose* body = follow(sim, 1.5, false);
        me = sim.person();
        persons.push_back(me);
        Camera o;
        o.pos = me.eyes + me.rot * dvec3(1.6, 0.2, -1.6);
        o.look_along(me.eyes + me.rot * dvec3(0, -0.4, -0.5) - o.pos, me.up);
        all.push_back({"a crate in both hands", {o, sim.things(), &persons.back(), {}, {}, {}, body}});
        all.push_back({"from behind, as T shows it", {behind(sim, me), sim.things(), &persons.back(), {}, {}, {}, body}});
    }
    {   // people: from afar, whole, and close by
        using enum Look::Sealed;
        const struct {
            const char* name;
            int where;
            Walk walk;
            double seconds;
            dvec3 eye, at;   // from the feet: right, up, back
            bool own;
            double sun = -0.7;   // which way one faces from it
            int who = 0;
            Look::Sealed helmet = WithoutAir;
        } views[] = {
            {"ship technician", 3, {}, 2, {-0.9, 1.45, -2.3}, {0, 0.95, 0}, false},
            {"ship technician, behind", 3, {}, 2, {0.9, 1.5, 2.0}, {0, 0.95, 0}, false, 2.4},
            {"lift mechanic", 3, {}, 2, {-0.9, 1.45, -2.3}, {0, 0.95, 0}, false, -0.7, 1},
            {"itinerant grower", 3, {}, 2, {-0.9, 1.45, -2.3}, {0, 0.95, 0}, false, -0.7, 2},
            {"Federation officer", 3, {}, 2, {-0.9, 1.45, -2.3}, {0, 0.95, 0}, false, -0.7, 3},
            {"full replacement", 3, {}, 2, {-0.9, 1.45, -2.3}, {0, 0.95, 0}, false, -0.7, 4},
            {"face of the technician", 3, {}, 2, {-0.32, 1.66, -0.78}, {0, 1.62, 0}, false},
            {"face of the mechanic", 3, {}, 2, {-0.32, 1.66, -0.78}, {0, 1.62, 0}, false, -0.7, 1},
            {"face of the grower", 3, {}, 2, {-0.32, 1.66, -0.78}, {0, 1.62, 0}, false, -0.7, 2},
            {"sleeve and enamel arm", 3, {}, 2, {-1.0, 1.25, -0.6}, {-0.20, 1.12, 0}, false},
            {"knees and boots", 3, {}, 2, {-0.8, 0.65, -1.2}, {0, 0.40, 0}, false},
            {"officer, shoulder and back", 3, {}, 2, {0.85, 1.6, 0.9}, {0, 1.25, 0}, false, 2.2, 3},
            {"across the street", 3, {}, 2, {-3, 1.6, -7.4}, {0, 0.95, 0}, false, -0.7, 2},
            {"walking", 3, {{0, 1}}, 2.55, {-2.6, 1.2, -1.4}, {0, 0.95, 0}, false},
            {"running", 3, {{0, 1}, {}, true}, 2.3, {-3.0, 1.0, -1.0}, {0, 0.95, 0}, false},
            {"running in the wrap", 3, {{0, 1}, {}, true}, 2.3, {-3.0, 1.0, -1.0}, {0, 0.95, 0}, false, -0.7, 2},
            {"running in uniform", 3, {{0, 1}, {}, true}, 2.1, {-3.0, 1.0, -1.0}, {0, 0.95, 0}, false, -0.7, 3},
            {"surveyor walking", 3, {{0, 1}}, 2.55, {-2.6, 1.2, -1.4}, {0, 0.95, 0}, false, -0.7, 8},
            {"commuter running", 3, {{0, 1}, {}, true}, 2.1, {-3.0, 1.0, -1.0}, {0, 0.95, 0}, false, -0.7, 7},
            {"pathfinder walking", 3, {{0, 1}}, 2.55, {-2.6, 1.2, -1.4}, {0, 0.95, 0}, false, -0.7, 9},
            {"jumping on the moon", 5, {{0, 1}, {}, true, true}, 1.1, {-3.0, 0.8, -1.6}, {0, 0.95, 0}, false},
            {"helmet on over a face", 5, {}, 2, {-0.9, 1.5, -1.9}, {0, 1.15, 0}, false},
            {"down at oneself", 3, {{0, 1}}, 1.9, {}, {}, true},
            {"down at oneself, in the wrap", 3, {{0, 1}}, 1.9, {}, {}, true, -0.7, 2},
        };
        for (const auto& v : views) {
            Sim sim(world);
            const Camera& c = spots[size_t(v.where)].cam;
            const dvec3 up = glm::normalize(c.pos - world.nearest(c.pos).pos), sun = glm::normalize(-c.pos), low = glm::normalize(sun - up * glm::dot(sun, up));
            // The sun comes from ahead and the left.
            sim.enter(c.pos - up * Sim::EYES, glm::angleAxis(v.sun, up) * low);
            const Pose* body = follow(sim, v.seconds, v.own, false, v.walk, v.who, v.helmet);
            const Person me = sim.person();
            persons.push_back(me);
            Camera o;
            const dvec3 ahead = glm::normalize(me.rot * dvec3(0, 0, -1) - me.up * glm::dot(me.rot * dvec3(0, 0, -1), me.up));
            const glm::dmat3 to(glm::cross(ahead, me.up), me.up, -ahead);
            o.pos = v.own ? me.eyes : me.feet + to * v.eye;
            o.look_along(v.own ? ahead * 0.45 - me.up : to * (v.at - v.eye), v.own ? ahead : me.up);
            all.push_back({v.name, {o, {}, &persons.back(), {}, {}, {}, body}});
        }
    }
    const Body &pl = world.bodies[0], &mo = world.bodies[1];
    all.push_back({"planet, low sun, 3 km up", {low_sun(pl, 0.12, 3000, 1.2)}});
    all.push_back({"planet, into the setting sun", {low_sun(pl, 0.03, 1.7, 0.15)}});
    all.push_back({"planet, dusk", {low_sun(pl, -0.06, 800, 0.3)}});
    all.push_back({"moon, low sun, 3 km up", {low_sun(mo, 0.10, 3000, 1.2)}});
    all.push_back({"planet, edge of night from space", {low_sun(pl, 0.1, 300e3, 1.6, 0.6)}});
    // Use the very same pose and sunlight for every wardrobe comparison.
    {
        Sim sim(world);
        const Camera& c = spots[3].cam;
        const dvec3 up = glm::normalize(c.pos - pl.pos), sun = glm::normalize(-c.pos);
        const dvec3 ahead = glm::angleAxis(-0.7, up) * glm::normalize(sun - up * glm::dot(sun, up));
        sim.enter(c.pos - up * Sim::EYES, ahead);
        follow(sim, 2, false);
        const Person& me = persons.emplace_back(sim.person());
        const glm::dmat3 axes(glm::cross(ahead, up), up, -ahead);
        const struct {
            const char* name;
            dvec3 offset;
            double height;
        } angles[] = {{"front", {0, 0, -2.35}, 0.94}, {"side", {2.35, 0, 0}, 0.94},
                      {"back", {0, 0, 2.35}, 0.94}, {"portrait", {0, 0, -0.65}, 1.62}};
        for (const auto& who : ::people()) {
            Figure fitted;
            fitted.look = who.look;
            for (int i = 0; i < 60; ++i) fitted.follow(sim, me, {}, false, 1 / 60.0);
            Pose& pose = bodies.emplace_back(fitted.pose());
            for (const auto& angle : angles) {
                Camera camera;
                camera.pos = me.feet + up * angle.height + axes * angle.offset;
                camera.look_along(axes * -angle.offset, up);
                all.push_back({std::string("wardrobe ") + angle.name + " " + who.name, {camera, {}, &me, {}, {}, {}, &pose}});
            }
        }
    }
    {
        Residents residents(world, spots);
        for (size_t site : {3u, 5u, 6u, 7u}) {
            const Camera& cam = spots[site].cam;
            Scene scene{cam};
            const std::string where = site == 3 ? "repair yard" : site == 5 ? "lunar post" : spots[site].name;
            scene.site = local_site(sites, cam.pos);
            scene.things = scene.site->parts;
            if (site == 6) {
                Sim parked(world);
                call_at_site(parked, world, cam, scene.site);
                for (int i=0;i<180;++i) parked.advance(1./60);
                scene.ship = parked.ship();
            }
            Camera overview = cam;
            const dvec3 up = glm::normalize(cam.pos - world.nearest(cam.pos).pos);
            scene.cam.look_along(cam.forward() - up * 0.24, up);
            for (int i = 0; i < 60; ++i) scene.residents = residents.update(cam.pos, (i - 59) / 60.0, 1 / 60.0);
            for (auto& p : scene.residents) p = &bodies.emplace_back(*p);
            all.push_back({"residents at " + where, scene});
            overview.pos += up * 2.5 - cam.forward() * 6.0;
            overview.look_along(cam.forward() - up * .3, up);
            Scene wide = scene;
            if (site == 3) {
                overview.pos = cam.pos + up * 4.0 - cam.forward() * 12.0;
                overview.look_along(cam.forward() + up * .04, up);
            }
            if (site == 6) {
                overview.pos = cam.pos + up * 24.0 - scene.site->forward * 39.0 + scene.site->right * 26.0;
                overview.look_along(cam.pos + scene.site->forward * 16.0 - overview.pos, up);
            }
            if (site == 6) {
                auto farm_view = [&](const char* title,double x,double y,double z,double tx,double ty,double tz) {
                    Scene view = scene;
                    auto point = [&](double a,double b,double c) -> dvec3 {
                        return cam.pos + scene.site->right*a + up*b + scene.site->forward*c;
                    };
                    view.cam.pos = point(x,y,z);
                    view.cam.look_along(point(tx,ty,tz)-view.cam.pos,up);
                    all.push_back({title,view});
                };
                farm_view("rail settlement harvest",-15,2.4,-12,-19,2,9);
                farm_view("rail settlement service road",34,6.6,26,4,1,16);
                farm_view("rail settlement maintenance",18,2,-3,20,3,8);
            }
            wide.cam = overview;
            all.push_back({"site overview " + where, wide});
            Sim sim(world);
            sim.enter(cam.pos - up * Sim::EYES, cam.forward());
            sim.surroundings(scene.things, residents.bodies());
            scene.body = follow(sim, 1, false, false, {}, 2);
            scene.person = &persons.emplace_back(sim.person());
            Scene own = scene;
            Pose& own_pose = bodies.emplace_back(*scene.body);
            own_pose.own = true;
            own.body = &own_pose;
            own.cam.pos = scene.person->eyes;
            own.cam.look_along(cam.forward() - up * 0.53, up);
            all.push_back({"first person and residents at " + where, own});
            scene.cam.pos -= cam.forward() * 2.6;
            scene.cam.look_along(cam.forward() - up * 0.16, up);
            all.push_back({"player and residents at " + where, scene});
        }
    }
    // Identical framing for comparing actor counts. Each row has its own depth.
    {
        const Camera& cam = spots[3].cam;
        const Body& ground = world.nearest(cam.pos);
        const dvec3 up = glm::normalize(cam.pos - ground.pos);
        const dvec3 right = glm::normalize(glm::cross(cam.forward(), up)), forward = glm::cross(up, right);
        Scene scene{cam};
        scene.cam.look_along(forward - up * 0.1, up);
        for (int i = 0; i < 12; ++i) {
            Figure f;
            f.look = ::people()[size_t(i) % ::people().size()].look;
            Person me;
            const int row = i / 4;
            const double x = (i % 4 - 1.5) * 1.7 + (row - 1) * 0.52;
            me.up = glm::normalize(cam.pos - ground.pos + right * x + forward * (6.0 + row * 1.6));
            me.feet = ground.pos + me.up * (ground.radius + ground.height(me.up));
            me.eyes = me.feet + me.up * Sim::EYES;
            me.rot = glm::quatLookAt(-forward, up);
            me.on_ground = true;
            me.grip = ground.pull;
            me.air = world.air(me.eyes);
            for (int j = 0; j < 30; ++j) f.on_surface(ground, me, 1 / 60.0);
            scene.residents.push_back(&bodies.emplace_back(f.pose()));
            if (i == 0 || i == 2 || i == 11) all.push_back({"crowd " + std::to_string(i + 1), scene});
        }
    }
    // Keep existing capture numbers stable. Compare identical ship-local views across lighting conditions.
    for (bool orbit : {false, true}) {
        Sim sim(world);
        Camera cam;
        Spot target;
        const Body& planet = world.bodies.front();
        target.at = orbit ? Spot::Orbit : Spot::Air;
        target.dir = glm::normalize(planet.pos) * (orbit ? 1.0 : -1.0);
        target.above = orbit ? orbit_height(planet) : 900.0;
        travel(sim, world, cam, target, Way::Ship);
        sim.computer().gear_down = false;
        const Pose* own = follow(sim, 2.5, true, false, {}, 4);
        const ShipState ship_state = sim.ship();
        const std::string prefix = orbit ? "flight deck orbit " : "flight deck daylight ";
        auto capture = [&](const char* name, Camera eye, const Pose* pose) {
            all.push_back({prefix + name, {eye, sim.things(), nullptr, sim.flames(), ship_state, {}, pose}});
        };
        capture("instruments", from_ship(sim, ship::SEAT_EYES, {0, 0.9, -4.65}), own);
        Pose& outside = bodies.emplace_back(*own);
        outside.own = false;
        capture("entrance", from_ship(sim, {0.72, 1.65, -2.05}, {0, 1.0, -4.45}), &outside);
        capture("chase", from_ship(sim, {-11, 4.5, 17}, {0.5, 0.8, 0}), &outside);
    }
    if (o.studio) {
        // The same person with the head made by rule and with the scanned one, before the same camera and lamps.
        all.clear();
        printf("Studio GPU %s\n",gpu.name.c_str());
        const Camera& place = spots[3].cam;
        const dvec3 up = glm::normalize(place.pos - pl.pos), sun = glm::normalize(-place.pos);
        const dvec3 ahead = glm::angleAxis(-.7,up) * glm::normalize(sun-up*glm::dot(sun,up));
        Sim sim(world);
        sim.enter(place.pos-up*Sim::EYES,ahead);
        const Pose* before = follow(sim,2,false);
        auto scanned = [&](const Pose* p) {
            Pose& q = bodies.emplace_back(*p);
            Look l;
            l.scan(true);
            q.scanned = true, q.tone = l.tone, q.mood = glm::vec4(0), q.gaze = glm::vec2(0);
            return &q;
        };
        const Pose* after = scanned(before);
        const Pose* model = after;
        int rig = o.rig;
        auto view = [&](std::string name, int mode, dvec3 target, double span, int bone = Head, double orbit = 0) {
            Scene s{};
            s.body = model;
            s.studio = {mode,glm::radians(o.key),rig};
            glm::dmat4 transform = model->moved[bone];
            dvec3 centre = model->at + model->rot * dvec3(transform * glm::dvec4(target,1));
            dvec3 direction = model->rot * glm::angleAxis(glm::radians(double(o.orbit)+orbit),dvec3(0,1,0)) * dvec3(0,0,1);
            const double off = span < .1 ? .7 : 2.4;
            s.cam.pos = centre + direction * off;
            s.cam.fov = 2*atan(span/(2*off*o.zoom));
            s.cam.look_along(-direction,up);
            all.push_back({name,s});
        };
        const dvec3 face(0,1.675,.06), chest(0,1.33,.16);
        for (const char* which : {"before ","after "}) {
            model = which[0] == 'b' ? before : after;
            const std::string prefix = which;
            view(prefix+"front",2,face,.34);
            view(prefix+"three-quarter",2,face,.34,Head,40);
            view(prefix+"profile",2,face,.34,Head,90);
            view(prefix+"back",2,face,.34,Head,150);
            view(prefix+"eye",2,{-.030,1.692,.14},.062);
            view(prefix+"skin",2,{-.042,1.662,.11},.055,Head,-15);
            view(prefix+"hairline",2,{0,1.760,.1},.12,Head,15);
            view(prefix+"mouth",2,{0,1.625,.14},.075);
            view(prefix+"clothing",2,chest,.36,Spine3);
            view(prefix+"body",2,{0,.93,0},2.1,Pelvis);
            view(prefix+"sun",9,face,.34,Head,20);
            for (int k = 1; k < int(std::size(RIGS)); ++k) {
                rig = k;
                view(prefix+RIGS[k].name,2,face,.34,Head,20);
            }
            rig = o.rig;
            int mode = 3;
            for (auto label : {"wireframe","normals","roughness","albedo","shadow","indirect"})
                view(prefix+label,mode++,face,.34);
        }
        Pose& shut = bodies.emplace_back(*after);
        shut.mood = {1,1,0,0};
        model = &shut;
        view("after blink",2,face,.34);
        Pose& half = bodies.emplace_back(*after);
        half.mood = {.06f,.06f,.6f,.3f}, half.gaze = {.35f,.05f};
        model = &half;
        view("after smile and glance",2,face,.34);
        model = after;
        int mode = 10;
        for (auto label : {"titanium","ceramic","carbon","synthetic","glass","leather","muscle"})
            view(label,mode++,chest,.36,Spine3);
        view("calibration",17,face,.33);
        model = scanned(follow(sim,o.time,false,false,{{0,1},{},true}));
        view("after running",2,{0,.93,0},2.4,Pelvis);
    }
    if (!o.studio) for (size_t i = 8; i < spots.size(); ++i)
        all.push_back({spots[i].name, {spots[i].cam, {}, nullptr}});
    Ecology cleared(world.bodies.front().radius), recruiting = cleared;
    if (!o.studio && spots.size() >= 14) {
        const auto& cam = spots[8].cam;
        const auto local = cam.pos - world.bodies.front().pos;
        const auto up = glm::normalize(local), right = glm::normalize(glm::cross(cam.forward(),up));
        for (int x = -24; x <= 24; ++x)
            for (int y = -8; y <= 40; ++y)
                cleared.disturb(cleared.cell(local + right*double(x) + cam.forward()*double(y),false));
        recruiting = cleared;
        for (auto e : cleared.edits()) recruiting.reclaim(e.cell,WorldClock::rotation_us);
        recruiting.advance(WorldClock::rotation_us/2,1);
        for (auto* state : {&cleared,&recruiting}) {
            Scene view{cam};
            view.ecology = state;
            all.push_back({state == &cleared ? "ecology clearing" : "ecology recruitment",view});
        }
        Scene night{spots[9].cam};
        night.star = apparent_star(world.bodies.front(), WorldClock{WorldClock::rotation_us/2});
        all.push_back({"ecology midnight comparison",night});
    }
    std::vector<Ecology> trials;
    if (!o.studio && (o.only == "weather" || o.only == "combined")) {
        const Body& b = world.bodies.front();
        Ecology state(b.radius);
        state.weather.emplace(b);
        trials.reserve(8);
        const char* labels[] = {"storm","calm overcast","sunlight","snowline","flooded bank","coast","open ocean","underwater"};
        for (int k=0;k<8;k++) {
            Camera c = spots[k==3?11:k==4?13:k==5?12:8].cam;
            auto d = glm::normalize(c.pos-b.pos);
            if (k==6) {
                for (int i=0;i<1000;i++) {
                    d = glm::normalize(dvec3(-1,.45,std::sin(.03*i)));
                    if (b.height(d)<-100) break;
                }
                c = camera_at(b,d,4-b.height(d),{0,1,0},.17);
            }
            if (k<3) {
                d=glm::normalize(spots[9].cam.pos-b.pos);
                c=camera_at(b,d,14,{0,1,0},.2);
            }
            if (k==4) {
                state = trials.front();
                // Half a metre outside the nominal bank, also checked by weather_test.
                d=glm::normalize(dvec3(-.441464646465,.712806132119,-.544992095296));
                dvec3 east=glm::normalize(glm::cross(d,dvec3(0,1,0))), north=glm::cross(east,d);
                auto bank=[&](dvec3 v){return b.rivers->distance(glm::normalize(d+v/b.radius));};
                auto towards=east*(bank(-east)-bank(east))+north*(bank(-north)-bank(north));
                c=camera_at(b,d,19,towards,.57);
            }
            if (k==5) {
                auto land=d, sea=d;
                for(int i=1;i<2000&&b.height(sea)>-20;++i)
                    sea=glm::normalize(d+dvec3(0,.0001*i,0));
                for(int i=0;i<32;++i) {
                    auto mid=glm::normalize(land+sea);
                    if (b.height(mid)>0) land=mid; else sea=mid;
                }
                d=land;
                c=camera_at(b,d,20,sea-land,.42);
            }
            if (k==7) {
                d=glm::normalize(all.back().scene.cam.pos-b.pos);
                auto land=glm::normalize(spots[9].cam.pos-b.pos);
                for (int i=0;i<32;++i) {
                    auto mid=glm::normalize(land+d);
                    if (b.height(mid)>-10) land=mid; else d=mid;
                }
                c=camera_at(b,d,-3-b.height(d),land-d,.13);
            }
            trials.push_back(state);
            double best=-1e9;
            for (int i=0;i<360;i++) {
                state.advance(3600000000,4);
                auto s=state.weather->sample(d);
                double score[]={s.storm+s.rain,-glm::length(s.wind)-10*std::abs(s.cloud-.85)-s.rain,-s.cloud,
                                s.snow+s.rain,s.discharge,-s.rain,-s.cloud,-s.cloud};
                if (score[k]>best) { best=score[k]; trials.back()=state; }
            }
            auto s=trials.back().weather->sample(d);
            if (k==4) printf("bank %.12f %.12f %.12f offset %.3f\n", d.x,d.y,d.z,b.rivers->distance(d));
            printf("weather %s h=%llu cloud=%.2f rain=%.3f snow=%.2f wind=%.2f Q=%.2f depth=%.2f\n",labels[k],
                   (unsigned long long)trials.back().weather->hour,s.cloud,s.rain,s.snow,glm::length(s.wind),s.discharge,
                   trials.back().weather->water(d,trials.back().clock.elapsed_us*1e-6).depth);
            Scene view{c};
            view.ecology=&trials.back();
            all.push_back({std::string("weather ")+labels[k],view});
        }
    }
    if (o.only=="conflict") {
        auto& b = world.bodies.front();
        trials.reserve(8);
        for (bool rail : {false,true}) {
            Ecology state(b.radius);
            state.weather.emplace(b);
            state.civilisation.found(*state.weather,spots[6].cam.pos-b.pos);
            auto& site = sites[2];
            Camera c = rail ? spots[6].cam : spots[8].cam;
            auto d = glm::normalize(c.pos-b.pos);
            auto right = glm::normalize(glm::cross(c.forward(),d)), ahead = glm::cross(d,right);
            auto target = rail ? site.centre-site.right*21.+site.forward*21. : c.pos+ahead*8.-right*2.;
            target -= d*b.altitude(target);
            c.pos = target + d*(rail?16.:3.) - ahead*(rail?24.:8.) + right*2.;
            c.rot = glm::quatLookAt(glm::normalize(target+d*(rail?4.:0.)-c.pos),d);
            auto capture = [&](const char* label) {
                trials.push_back(state);
                Scene view{c};
                view.site = rail ? &site : nullptr;
                view.ecology = &trials.back();
                all.push_back({std::string("conflict ")+(rail?"rail ":"forest ")+label,view});
            };
            auto send = [&](Ecology::Action kind,dvec3 point) {
                if (!state.apply({state.sequence()+1,state.weather->hour,kind,point-b.pos}))
                    throw std::runtime_error("invalid conflict fixture");
            };
            capture("before");
            for (int j=0;j<20;++j) send(Ecology::Action::Path,target-ahead*double(j)+right*6.);
            send(rail?Ecology::Action::Conflict:Ecology::Action::Crash,target);
            capture("impact");
            send(Ecology::Action::Secure,target);
            for (int i=1;i<=1600;++i) {
                state.advance(3600000000ULL,4);
                if (i==800 || i==1600) capture(i==800?"repair":"six months");
            }
        }
    }
    // The benchmark assets in the weather scenes: ground, plants, water and assets drawn together, the assets' mesh
    // shadows under each weather (A7, Documentation/AssetAuthoring.md). Needs `cmake --build build --target assets`.
    if (o.only == "combined") {
        const Yard yard(r.assets(), o.assets);
        if (!yard.complete()) throw std::runtime_error("combined: " + yard.missing);
        for (Shot& p : all) {
            if (p.name.rfind("weather ", 0) != 0) continue;
            p.name = "combined " + p.name.substr(8);
            // These cameras stand up to 20 m above the ground: the grid starts where the ground comes into the picture.
            const double high = std::max(0.0, world.nearest(p.scene.cam.pos).altitude(p.scene.cam.pos));
            uint32_t k = 0;
            for (const char* name : {"crate_industrial", "drum_fuel", "boulder", "wall_module"}) {
                for (Prop q : yard.grid(world, p.scene.cam, name, 4, 2.5, 4 + 1.3 * high + 3.5 * k)) {
                    q.id += k << 8;   // grid ids repeat from kind to kind
                    p.scene.things.push_back(shadow_box(r.assets(), q));
                    p.scene.props.push_back(q);
                }
                ++k;
            }
        }
    }
    for (Shot& p : all) {
        r.exposure = p.scene.studio.isolated() ? o.power : 1;
        ++n;
        if (p.name.find(o.only) == std::string::npos) continue;
        if (o.only=="conflict") {
            auto& b=world.bodies.front();
            b.scars=p.scene.ecology->scars();
            // Isolate surface response from seasonal snow, fog and cloud changes.
            p.scene.ecology=&trials.front();
            Aftermath aftermath;
            aftermath.update(b,p.scene.site,p.scene.cam.pos);
            p.scene.things=std::move(aftermath.parts);
        }
        const auto t0 = Clock::now();
        int settled = 0;
        double pass[Gpu::PASSES]{}, peak_compute = 0;
        while (settled < 24) {
            r.draw(p.scene, [](VkCommandBuffer) {});
            const auto& a = r.assets().stats;
            settled = r.stats.missing || a.reading || a.waiting || a.fading ? 0 : settled + 1;
            if (settled == 8) {
                for (auto& ms : pass) ms = 0;
                peak_compute = 0;
            }
            if (settled > 8) {
                for (int j = 0; j < Gpu::PASSES; ++j) pass[j] += gpu.pass_ms[j] / 16;
                peak_compute = std::max(peak_compute,gpu.pass_ms[1]);
            }
            if (Clock::now() - t0 > std::chrono::seconds(30)) throw std::runtime_error(("ground never completes: " + p.name));
        }
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        if (o.studio) {
            auto threadMs = [] {
                timespec t{};
                clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);
                return t.tv_sec*1000.0 + t.tv_nsec*1e-6;
            };
            double elapsed = 0, timed = 0, cpu = threadMs();
            for (int sample = 0; sample < 16; ++sample) {
                auto start = Clock::now();
                r.draw(p.scene, [](VkCommandBuffer) {});
                elapsed += std::chrono::duration<double,std::milli>(Clock::now()-start).count();
                timed += gpu.gpu_ms;
            }
            cpu = threadMs()-cpu;
            VmaTotalStatistics stats{};
            vmaCalculateStatistics(gpu.memory,&stats);
            VkPhysicalDeviceMemoryProperties props{};
            vkGetPhysicalDeviceMemoryProperties(gpu.physical,&props);
            VkDeviceSize local = 0;
            for (uint32_t h=0; h<props.memoryHeapCount; ++h)
                if (props.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
                    local += stats.memoryHeap[h].statistics.blockBytes;
            const auto& actor = r.character();
            printf("studio %s cpu_ms=%.3f wall_ms=%.3f gpu_ms=%.3f actor_calls=%zu actor_triangles=%zu sampled_bytes=%llu local_blocks=%llu\n",
                   p.name.c_str(),cpu/16,elapsed/16,timed/16,actor.calls+r.portrait().calls,actor.triangles+r.portrait().triangles,
                   (unsigned long long)gpu.sampledBytes,(unsigned long long)local);
        }
        if (o.only == "weather" || o.only == "combined") {
            // Tails over 240 settled frames: wall, this thread's processor time, the card, and the assets' pass.
            std::vector<double> wall, cpu, card, assets;
            for (int f = 0; f < 240; ++f) {
                timespec t0c{}, t1c{};
                clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t0c);
                const auto start = Clock::now();
                r.draw(p.scene, [](VkCommandBuffer) {});
                wall.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
                clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t1c);
                cpu.push_back((t1c.tv_sec - t0c.tv_sec) * 1e3 + (t1c.tv_nsec - t0c.tv_nsec) * 1e-6);
                card.push_back(gpu.gpu_ms), assets.push_back(gpu.pass_ms[4]);
            }
            auto q = [](std::vector<double> v, double at) { std::sort(v.begin(), v.end()); return v[std::min(v.size() - 1, size_t(at * v.size()))]; };
            const auto& a = r.assets().stats;
            printf("tails %s wall=%.3f/%.3f/%.3f cpu=%.3f/%.3f/%.3f card=%.3f/%.3f/%.3f ms (p50/p99/max) assets=%.3f ms props=%zu drawn=%zu draws=%zu triangles=%zu casters=%zu shadow_triangles=%zu resident=%.1f MiB\n",
                   p.name.c_str(), q(wall, .5), q(wall, .99), q(wall, 1), q(cpu, .5), q(cpu, .99), q(cpu, 1), q(card, .5), q(card, .99), q(card, 1),
                   q(assets, .5), a.props, a.visible, a.draws, a.triangles, a.casters, a.shadow_triangles, a.resident / 1048576.0);
        }
        std::vector<uint8_t> rgba;
        gpu.read_back(rgba);
        const std::string path = o.shots + "/" + std::to_string(n) + ".png";
        save_png(path, gpu.size, rgba);
        const auto [used, budget] = gpu.budget();
        printf("%s %ux%u mean16 ground=%.3f flora_compute=%.3f flora_draw=%.3f water=%.3f compute_peak=%.3f ms flora_patches=%zu memory=%.0f/%.0f MiB\n",
               gpu.name.c_str(), gpu.size.width, gpu.size.height, pass[0], pass[1], pass[2], pass[3], peak_compute,
               r.stats.flora_patches, used / 1048576., budget / 1048576.);
        printf("%s  %-34s %4zu patches, complete after %4.0f ms, %.2f ms on the card\n", path.c_str(), p.name.c_str(), r.stats.patches, ms, gpu.gpu_ms);
    }
}

// ---- the asset benchmark (Documentation/AssetAuthoring.md): the card against the CPU preview, close looks in first
// and third person, and what instances, streaming and a tight budget cost. Pictures and bench.jsonl go to the folder.
static double thread_ms() {
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return t.tv_sec * 1e3 + t.tv_nsec * 1e-6;
}

static void asset_bench(const Options& o, const World& world) {
    std::filesystem::create_directories(o.asset_bench);
    FILE* out = fopen((o.asset_bench + "/bench.jsonl").c_str(), "w");
    if (!out) throw std::runtime_error("cannot write in " + o.asset_bench);
    auto record = [&](const char* fmt, auto... args) {
        char line[2048];
        snprintf(line, sizeof line, fmt, args...);
        fprintf(out, "%s\n", line);
        fflush(out);
    };
    const auto spots = places(world);
    auto shoot = [&](Gpu& gpu, Renderer& r, const Scene& s, const std::string& name) {
        // Until the ground is complete and nothing streams any more.
        int settled = 0, frames = 0;
        while (settled < 12 && frames++ < 3000) {
            r.draw(s, [](VkCommandBuffer) {});
            const auto& a = r.assets().stats;
            settled = r.stats.missing || a.reading || a.waiting || a.fading ? 0 : settled + 1;
        }
        std::vector<uint8_t> rgba;
        gpu.read_back(rgba);
        save_png(o.asset_bench + "/" + name + ".png", gpu.size, rgba);
        printf("  %-28s %zu props, %zu drawn in %zu draws, %.1f k triangles, %.1f MiB resident\n", name.c_str(), r.assets().stats.props,
               r.assets().stats.visible, r.assets().stats.draws, r.assets().stats.triangles / 1e3, r.assets().stats.resident / 1048576.0);
    };

    // 1. The card against the CPU preview: the preview's own light, camera and texture level, one asset at a time.
    printf("CPU preview against Vulkan\n");
    {
        Gpu gpu(nullptr, {384, 384}, false, o.validate);
        Renderer r(gpu, world);
        r.hurry();
        Yard yard(r.assets(), o.assets);
        if (!yard.complete()) throw std::runtime_error("asset bench: " + yard.missing);
        r.assets().mode = 6;
        for (const Yard::Kind& k : yard.kinds) {
            Scene s{spots[0].cam};
            s.studio.mode = 17;   // nothing but what is drawn, and its colours as they are
            while (!r.assets().facts(k.asset)) r.draw(s, [](VkCommandBuffer) {});
            const yda::Facts& f = *r.assets().facts(k.asset);
            const yda::Header& h = *r.assets().header(k.asset);
            int level = 0;
            while ((f.width >> level) > 1024) ++level;
            r.assets().preview_level = level;
            const dvec3 where = spots[0].cam.pos, mid((h.bounds_min[0] + h.bounds_max[0]) / 2, (h.bounds_min[1] + h.bounds_max[1]) / 2, (h.bounds_min[2] + h.bounds_max[2]) / 2);
            const dvec3 d = glm::normalize(dvec3(-0.75, 0.35, -0.65));
            const double far = h.radius / std::sin(glm::radians(35.0) / 2) * 1.05;
            s.cam.pos = where + mid + d * far;
            s.cam.look_along(-d, dvec3(0, 1, 0));
            s.cam.fov = glm::radians(35.0);
            s.props = {{k.asset, 1, where, {1, 0, 0, 0}, 1}};
            shoot(gpu, r, s, "compare_" + k.name);
            const dvec3 eye = mid + d * far;
            record(R"({"compare":"%s","png":"compare_%s.png","eye":[%.6f,%.6f,%.6f],"target":[%.6f,%.6f,%.6f],"fov":35,"size":384,"level":%d})",
                   k.name.c_str(), k.name.c_str(), eye.x, eye.y, eye.z, mid.x, mid.y, mid.z, level);
        }
    }

    // 2. The yard on the planet: cold reads, close looks, debug views, a tight budget.
    for (const char* name : {"crate_industrial", "drum_fuel", "boulder", "wall_module"}) {
        // Out of the page cache, so the first reads come from the disk (as far as the disk's own cache lets them).
        const int fd = open((o.assets + "/" + name + ".yda").c_str(), O_RDONLY);
        if (fd >= 0) posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED), close(fd);
    }
    Gpu gpu(nullptr, o.size, false, o.validate);
    Renderer r(gpu, world);
    r.hurry();
    Yard yard(r.assets(), o.assets);
    if (!yard.complete()) throw std::runtime_error("asset bench: " + yard.missing);
    Camera c = spots[3].cam;
    const Body& b = world.nearest(c.pos);
    const dvec3 up = glm::normalize(c.pos - b.pos), sun = glm::normalize(-c.pos);
    const dvec3 low = glm::normalize(sun - up * glm::dot(sun, up)), across = glm::cross(up, low);
    c.look_along(glm::normalize(across - low * 0.5 - up * 0.1), up);
    Sim sim(world);
    sim.enter(c.pos - up * Sim::EYES, c.forward());
    for (int i = 0; i < 60; ++i) sim.step();
    yard.place(sim, world, c, 3);
    for (int i = 0; i < 480; ++i) sim.step();   // four seconds: everything has fallen and lies still
    Person me = sim.person();
    c.pos = me.eyes;
    auto scene = [&](const Camera& cam) {
        Scene s{cam, sim.things()};
        yard.show(r.assets(), s.things, s.props);
        return s;
    };
    printf("the yard\n");
    {
        Scene s = scene(c);
        shoot(gpu, r, s, "yard_first_person");
        for (const Yard::Kind& k : yard.kinds) {
            const auto [first, full] = r.assets().latency(k.asset);
            record(R"({"stream":"%s","cold":true,"first_ms":%.1f,"full_ms":%.1f,"groups":%u})", k.name.c_str(), first, full, r.assets().resident(k.asset));
            printf("  %-18s drawable after %6.1f ms, all it wants here after %6.1f ms (cold page cache)\n", k.name.c_str(), first, full);
        }
    }
    // Rest: where each moving asset came to lie, against the ground under it.
    for (const Thing& t : sim.things()) {
        if (!t.asset) continue;
        const dvec3 tilt = t.rot * dvec3(0, 1, 0);
        record(R"({"rest":"%s","id":%u,"above_ground_m":%.4f,"tilt_deg":%.2f,"asleep":%d})", yard.kinds[0].asset + 1 == t.asset ? "crate_industrial" : "drum_fuel",
               t.id, b.altitude(t.pos), glm::degrees(std::acos(std::clamp(glm::dot(tilt, up), -1.0, 1.0))), int(t.asleep));
    }
    // Close looks, first person: about a metre from each, from where the person stands.
    auto look_at = [&](const dvec3& target, double distance, double lift) {
        Camera v = c;
        dvec3 from = c.pos - target;
        from -= up * glm::dot(from, up);
        v.pos = target + glm::normalize(from) * distance + up * lift;
        v.look_along(glm::normalize(target - v.pos), up);
        return v;
    };
    std::vector<Prop> now_props;
    {
        Scene s = scene(c);
        now_props = s.props;
    }
    auto nearest_of = [&](uint32_t asset) {
        const Prop* best = nullptr;
        for (const Prop& p : now_props)
            if (p.asset == asset && (!best || glm::length(p.pos - c.pos) < glm::length(best->pos - c.pos))) best = &p;
        return best;
    };
    for (const auto& [name, distance, lift] : {std::tuple{"crate_industrial", 0.9, 0.35}, {"drum_fuel", 0.8, 0.3}, {"boulder", 1.6, 0.2}, {"wall_module", 1.2, -0.2}}) {
        const Yard::Kind* k = yard.kind(name);
        const Prop* p = k ? nearest_of(k->asset) : nullptr;
        if (!p) continue;
        const Thing box = shadow_box(r.assets(), *p);
        shoot(gpu, r, scene(look_at(box.pos, distance + glm::length(box.half) * 0.6, lift)), std::string("close_") + name);
    }
    // Third person: from behind and above the person, who stands among it.
    {
        Figure f;
        f.look = ::people()[0].look;
        for (int i = 0; i < 30; ++i) {
            sim.advance(1 / 60.0);
            f.follow(sim, sim.person(), hands_for(sim, sim.person(), nullptr), false, 1 / 60.0);
        }
        me = sim.person();
        const Pose pose = f.pose();
        Scene s = scene(behind(sim, me));
        s.person = &me;
        s.body = &pose;
        shoot(gpu, r, s, "yard_third_person");
    }
    const Camera mid_view = look_at(c.pos + c.forward() * 5.0, 6.5, 1.2);
    for (uint32_t m : {3u, 4u, 5u, 2u}) {
        r.assets().mode = m;
        const char* names[] = {"", "", "normals", "lods", "materials", "texture_levels"};
        shoot(gpu, r, scene(mid_view), std::string("view_") + names[m]);
    }
    r.assets().mode = 0;
    // A tight budget: what is kept stays within it, the nearest first.
    {
        const uint64_t was = r.assets().budget;
        r.assets().budget = 12ull << 20;
        const size_t evicted = r.assets().stats.evicted;
        shoot(gpu, r, scene(mid_view), "budget_12MiB");
        const auto& a = r.assets().stats;
        std::string groups;
        for (const Yard::Kind& k : yard.kinds) groups += (groups.empty() ? "" : ",") + std::to_string(r.assets().resident(k.asset));
        record(R"({"budget_mib":12,"resident_mib":%.2f,"wanted_mib":%.2f,"evicted":%zu,"groups":[%s]})", a.resident / 1048576.0, a.wanted / 1048576.0, a.evicted - evicted, groups.c_str());
        printf("  budget 12 MiB: %.2f MiB resident of %.2f wanted, %zu groups evicted, groups kept %s\n", a.resident / 1048576.0, a.wanted / 1048576.0, a.evicted - evicted, groups.c_str());
        r.assets().budget = was;
        shoot(gpu, r, scene(mid_view), "budget_restored");
    }

    // 3. Instances: a growing field of crates, drums and boulders, 3 m apart, seen from the person's eyes.
    printf("instances\n");
    for (size_t n : {size_t(0), size_t(1), size_t(16), size_t(256), size_t(1024), size_t(4096), size_t(16384), size_t(65536)}) {
        Scene s{c};
        for (const auto& [name, k] : {std::pair{"crate_industrial", 0}, {"drum_fuel", 1}, {"boulder", 2}}) {
            auto g = yard.grid(world, c, name, n, 3, 4);
            for (size_t i = size_t(k); i < g.size(); i += 3) s.props.push_back(g[i]);
        }
        if (n == 1 && s.props.empty()) s.props = yard.grid(world, c, "crate_industrial", 1, 3, 4);
        // Shadow boxes for the nearest only: the things that throw shadows are few.
        std::vector<const Prop*> near;
        for (const Prop& p : s.props) near.push_back(&p);
        std::partial_sort(near.begin(), near.begin() + std::min<size_t>(near.size(), 48), near.end(),
                          [&](const Prop* a, const Prop* b) { return glm::length(a->pos - c.pos) < glm::length(b->pos - c.pos); });
        for (size_t i = 0; i < std::min<size_t>(near.size(), 48); ++i) s.things.push_back(shadow_box(r.assets(), *near[i]));
        for (int i = 0, idle = 0; i < 1200 && idle < 30; ++i) {
            r.draw(s, [](VkCommandBuffer) {});
            idle = r.assets().stats.reading || r.assets().stats.waiting || r.stats.missing ? 0 : idle + 1;
        }
        constexpr int FRAMES = 120;
        double cpu = 0, wall = 0, card = 0, pass = 0, update = 0;
        for (int i = 0; i < FRAMES; ++i) {
            const auto w0 = Clock::now();
            const double c0 = thread_ms();
            r.draw(s, [](VkCommandBuffer) {});
            cpu += thread_ms() - c0;
            wall += std::chrono::duration<double, std::milli>(Clock::now() - w0).count();
            card += gpu.gpu_ms, pass += gpu.pass_ms[4], update += r.assets().stats.cpu_ms;
        }
        const auto& a = r.assets().stats;
        const auto [used, offered] = gpu.budget();
        record(R"({"instances":%zu,"visible":%zu,"draws":%zu,"calls":%zu,"triangles":%zu,"cpu_frame_ms":%.3f,"wall_ms":%.3f,"gpu_ms":%.3f,"asset_pass_ms":%.3f,"asset_update_ms":%.3f,"resident_mib":%.2f,"device_mib":%.1f,"device_budget_mib":%.1f})",
               s.props.size(), a.visible, a.draws, a.calls, a.triangles, cpu / FRAMES, wall / FRAMES, card / FRAMES, pass / FRAMES, update / FRAMES,
               a.resident / 1048576.0, used / 1048576.0, offered / 1048576.0);
        printf("  %6zu props: %6zu drawn, %3zu draws in %zu calls, %7.2f M triangles; CPU %.2f ms (assets %.2f), card %.2f ms (assets %.2f), %.0f MiB resident\n",
               s.props.size(), a.visible, a.draws, a.calls, a.triangles / 1e6, cpu / FRAMES, update / FRAMES, card / FRAMES, pass / FRAMES, a.resident / 1048576.0);
        if (n == 4096) shoot(gpu, r, s, "instances_4096");
    }
    fclose(out);
}


// ---- streaming and lifecycle (Documentation/AssetAuthoring.md, A6.1): a drive past hundreds of distinct assets, each
// with a texture set of its own, so descriptors must be recycled; then the same drive in a small budget and small
// arenas, there and back, so sets shrink, groups are evicted and restored, assets are let go and woken, and meshes are
// moved within fragmented arenas. Identity files check what may share a set. Numbers go to stream.jsonl.
static std::vector<std::string> yda_files(const std::string& folder) {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(folder, ec))
        if (e.path().extension() == ".yda") out.push_back(e.path().string());
    std::sort(out.begin(), out.end());
    return out;
}

static double percentile(std::vector<double> v, double p) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, size_t(p / 100 * double(v.size() - 1) + 0.5))];
}

// An assembly manifest on the ground: every component read, every instance drawn, from above and at eye height.
static void asset_assembly(const Options& o, const World& world) {
    std::filesystem::create_directories(o.assembly_out);
    Gpu gpu(nullptr, o.size, false, o.validate);
    Renderer r(gpu, world);
    r.hurry();
    const int complaints = Gpu::complaints;
    const auto spots = places(world);
    Camera c = spots[3].cam;
    const Placed placed = place_assembly(r.assets(), o.asset_assembly, world, c, 8);
    if (!placed.why.empty()) throw std::runtime_error("assembly: " + placed.why);
    const Body& b = world.nearest(c.pos);
    const dvec3 up = glm::normalize(c.pos - b.pos);
    const dvec3 front = glm::normalize(c.forward() - up * glm::dot(c.forward(), up));
    dvec3 lo(1e30), hi(-1e30);
    for (const Prop& p : placed.props) lo = glm::min(lo, p.pos), hi = glm::max(hi, p.pos);
    const dvec3 mid = (lo + hi) / 2.0;
    const double span = glm::length(hi - lo) + 4;
    auto scene = [&](const dvec3& eye, const dvec3& at) {
        Scene s{c};
        s.cam.pos = eye;
        s.cam.look_along(glm::normalize(at - eye), up);
        s.props = placed.props;
        for (const Prop& p : placed.props) s.things.push_back(shadow_box(r.assets(), p));
        return s;
    };
    const dvec3 right = glm::cross(front, up);
    const Scene views[2] = {scene(mid - front * span * 0.45 - right * span * 0.3 + up * span * 0.6, mid), scene(placed.props.front().pos - front * 3.0 + up * 1.7, placed.props.front().pos + up * 0.8)};
    int ready_frame = -1;
    for (int i = 0; i < 2000; ++i) {
        r.draw(views[0], [](VkCommandBuffer) {});
        bool all = true;
        for (const Prop& p : placed.props) all &= r.assets().ready(p.asset);
        if (all && ready_frame < 0) ready_frame = i + 1;
        if (all && i > 300) break;
    }
    const char* names[2] = {"overview", "eye"};
    for (int v = 0; v < 2; ++v) {
        for (int i = 0; i < 240; ++i) r.draw(views[v], [](VkCommandBuffer) {});
        std::vector<uint8_t> rgba;
        gpu.read_back(rgba);
        save_png(o.assembly_out + "/assembly_" + names[v] + ".png", gpu.size, rgba);
    }
    // Extra pictures aimed in manifest space: NAME:EYE:AT, each x,y,z metres (+y up, -z front), for close inspection.
    for (const std::string& shot : o.assembly_shots) {
        const size_t c1 = shot.find(':'), c2 = shot.find(':', c1 + 1);
        dvec3 p[2];
        if (c1 == std::string::npos || c2 == std::string::npos ||
            sscanf(shot.c_str() + c1 + 1, "%lf,%lf,%lf", &p[0].x, &p[0].y, &p[0].z) != 3 ||
            sscanf(shot.c_str() + c2 + 1, "%lf,%lf,%lf", &p[1].x, &p[1].y, &p[1].z) != 3)
            throw std::runtime_error("--assembly-shot " + shot + ": NAME:EX,EY,EZ:AX,AY,AZ");
        const dvec3 eye = placed.origin + placed.frame * p[0], at = placed.origin + placed.frame * p[1];
        const Scene s = scene(eye, at);
        for (int i = 0; i < 360; ++i) r.draw(s, [](VkCommandBuffer) {});      // let the near texture levels stream in
        std::vector<uint8_t> rgba;
        gpu.read_back(rgba);
        save_png(o.assembly_out + "/assembly_" + shot.substr(0, c1) + ".png", gpu.size, rgba);
    }
    const auto& a = r.assets().stats;
    printf("assembly %s: %zu instances of %zu files, %zu fixed for collision; all drawable after %d frames; at eye height %zu drawn in %zu draws, %.1f k triangles; %.1f MiB resident; %d validation messages\n",
           std::filesystem::path(o.asset_assembly).stem().c_str(), placed.props.size(), placed.components, placed.fixed.size(), ready_frame,
           a.visible, a.draws, a.triangles / 1e3, a.resident / 1048576.0, Gpu::complaints - complaints);
}

// Many distinct assets in view against as many instances of one; mesh shadows against boxes. All in one grid.
static void asset_diverse(const Options& o, const World& world) {
    std::filesystem::create_directories(o.asset_diverse);
    FILE* out = fopen((o.asset_diverse + "/diverse.jsonl").c_str(), "w");
    if (!out) throw std::runtime_error("cannot write in " + o.asset_diverse);
    std::vector<std::string> files;
    for (const char* sub : {"/family", "/family_boulder"})
        for (auto& f : yda_files(o.assets + sub)) files.push_back(f);
    if (files.size() < 384) throw std::runtime_error("asset diverse: needs 384 family assets in " + o.assets + "/family*; build them with yd-asset family");
    // Spread the kinds: drums, walls and boulders mixed, not one family after the other.
    std::vector<std::string> mixed;
    for (size_t k = 0; k < files.size(); ++k) mixed.push_back(files[(k * 151) % files.size()]);
    uint64_t disk = 0;
    for (size_t k = 0; k < 384; ++k) disk += std::filesystem::file_size(mixed[k]);
    const auto spots = places(world);
    printf("diverse: up to 384 of %zu family assets, %.1f MiB on disk for 384\n", files.size(), disk / 1048576.0);
    for (size_t count : {64, 256, 384})
        for (int distinct = 0; distinct < 2; ++distinct)
            for (int mesh = 1; mesh >= 0; --mesh) {
                for (size_t k = 0; k < count; ++k) {   // read from the disk each time, as far as its cache lets
                    const int fd = open(mixed[distinct ? k : 0].c_str(), O_RDONLY);
                    if (fd >= 0) posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED), close(fd);
                }
                Gpu gpu(nullptr, o.size, false, o.validate);
                Renderer r(gpu, world);
                r.hurry();
                Assets& as = r.assets();
                as.mesh_shadows = mesh;
                const int complaints = Gpu::complaints;
                Camera c = spots[3].cam;
                const Body& b = world.nearest(c.pos);
                const dvec3 up = glm::normalize(c.pos - b.pos);
                const dvec3 front = glm::normalize(c.forward() - up * glm::dot(c.forward(), up)), right = glm::cross(front, up);
                auto ground = [&](double x, double z, double lift) {
                    const dvec3 d = glm::normalize(c.pos + right * x + front * z - b.pos);
                    return b.pos + d * (b.radius + b.height(d) + lift);
                };
                const glm::dquat face = glm::normalize(glm::quat_cast(glm::dmat3(right, up, -front)));
                const size_t side = size_t(std::ceil(std::sqrt(double(count))));
                std::vector<Prop> props;
                std::unordered_map<std::string, uint32_t> ids;
                for (size_t k = 0; k < count; ++k) {
                    const std::string& f = mixed[distinct ? k : 0];
                    if (!ids.count(f)) ids[f] = as.add(f);
                    const double x = (double(k % side) - (side - 1) / 2.0) * 3.0, z = 8 + double(k / side) * 3.0;
                    props.push_back({ids[f], uint32_t(k + 1), ground(x, z, -0.02), face * glm::angleAxis(double(k) * 0.9, dvec3(0, 1, 0)), 1});
                }
                Scene s{c};
                const dvec3 mid = ground(0, 8 + (side - 1) * 1.5, 0);
                s.cam.pos = ground(0, -double(side) * 0.6, double(side) * 1.1);
                s.cam.look_along(glm::normalize(mid - s.cam.pos), up);
                s.props = props;
                for (const Prop& p : props) s.things.push_back(shadow_box(as, p));
                const auto t0 = Clock::now();
                double ready_ms = -1;
                for (int i = 0; i < 4000 && ready_ms < 0; ++i) {
                    r.draw(s, [](VkCommandBuffer) {});
                    bool all = true;
                    for (const Prop& p : props) all &= as.ready(p.asset);
                    if (all) ready_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
                }
                for (int i = 0; i < 240; ++i) r.draw(s, [](VkCommandBuffer) {});   // let the finer groups arrive
                std::vector<double> frame, cpu, card, pass;
                auto prev = Clock::now();
                for (int i = 0; i < 300; ++i) {
                    const double c0 = thread_ms();
                    r.draw(s, [](VkCommandBuffer) {});
                    cpu.push_back(thread_ms() - c0);
                    const auto now = Clock::now();
                    frame.push_back(std::chrono::duration<double, std::milli>(now - prev).count()), prev = now;
                    card.push_back(gpu.gpu_ms), pass.push_back(gpu.pass_ms[4]);
                }
                const std::string name = std::string(distinct ? "distinct_" : "same_") + std::to_string(count) + (mesh ? "_mesh" : "_boxes");
                std::vector<uint8_t> rgba;
                gpu.read_back(rgba);
                save_png(o.asset_diverse + "/" + name + ".png", gpu.size, rgba);
                const auto& a = as.stats;
                const auto [used, offered] = gpu.budget();
                fprintf(out, R"({"name":"%s","props":%zu,"assets":%zu,"mesh_shadows":%d,"ready_ms":%.1f,"drawn":%zu,"draws":%zu,"triangles":%zu,"casters":%zu,"casters_unseen":%zu,"shadow_draws":%zu,"shadow_triangles":%zu,"resident_mib":%.2f,"texture_sets":%zu,"device_mib":%.1f,"frame_ms_p50":%.3f,"frame_ms_p99":%.3f,"cpu_ms_p50":%.3f,"cpu_ms_p99":%.3f,"card_ms_p50":%.3f,"card_ms_p99":%.3f,"asset_pass_ms_p50":%.3f,"update_cpu_ms":%.3f,"validation_messages":%d,"png":"%s.png"})" "\n",
                        name.c_str(), count, ids.size(), mesh, ready_ms, a.visible, a.draws, a.triangles, a.casters, a.casters_unseen, a.shadow_draws, a.shadow_triangles,
                        a.resident / 1048576.0, a.texture_sets, used / 1048576.0, percentile(frame, 50), percentile(frame, 99), percentile(cpu, 50), percentile(cpu, 99),
                        percentile(card, 50), percentile(card, 99), percentile(pass, 50), a.cpu_ms, Gpu::complaints - complaints, name.c_str());
                fflush(out);
                printf("  %-20s %3zu props of %3zu assets: drawable %6.0f ms; %3zu drawn, %4zu draws, %5.0f k tri; shadow %3zu casters (%zu unseen), %3zu draws, %5.0f k tri; %6.1f MiB on the card, %5.0f MiB device; frame %.2f/%.2f, CPU %.2f/%.2f, card %.2f/%.2f, asset pass %.2f ms; %d validation messages\n",
                       name.c_str(), count, ids.size(), ready_ms, a.visible, a.draws, a.triangles / 1e3, a.casters, a.casters_unseen, a.shadow_draws, a.shadow_triangles / 1e3,
                       a.resident / 1048576.0, used / 1048576.0, percentile(frame, 50), percentile(frame, 99), percentile(cpu, 50), percentile(cpu, 99), percentile(card, 50),
                       percentile(card, 99), percentile(pass, 50), Gpu::complaints - complaints);
            }
    fclose(out);
}

// --craft-inspect DIR --craft-only ID: a catalog ship parked near the transit district, pictured by the engine for
// art review. Exterior, gear bays and doors, the canopy shut and open, the helm view, and the gear retracting in
// the air, each with its joint state and costs in craft_inspect.jsonl. No take-off search (see --craft-bench for flight).
static void craft_inspect(const Options& o, const World& world) {
    std::filesystem::create_directories(o.craft_inspect);
    FILE* out = fopen((o.craft_inspect + "/craft_inspect.jsonl").c_str(), "w");
    if (!out) throw std::runtime_error("cannot write in " + o.craft_inspect);
    CraftPlay cp;
    cp.ships = std::string(YD_CRAFT) + "/ships", cp.dressings = o.assets + "/craft";
    const auto catalog = cp.catalog();
    int which = -1;
    for (size_t i = 0; i < catalog.size(); ++i) if (catalog[i].id == o.craft_only) which = int(i);
    if (which < 0) throw std::runtime_error("craft inspect: no catalog ship '" + o.craft_only + "' (build its package first)");
    Gpu gpu(nullptr, o.size, false, o.validate);
    Renderer r(gpu, world);
    r.hurry();
    Assets& as = r.assets();
    const int complaints = Gpu::complaints;
    Sim sim(world);
    Ecology eco(world.bodies[0].radius);
    Vegetation veg(world, &eco);
    cp.vegetation = &veg;
    const auto spots = places(world);
    Camera stand = spots[7].cam;
    const Body& planet = world.nearest(stand.pos);
    // Open ground (grass, savanna, sand, stone) with no trunk within 35 m, searched outwards from the transit district,
    // so nothing stands between the cameras and the ship.
    const dvec3 home = glm::normalize(stand.pos - planet.pos), east = glm::normalize(glm::cross(dvec3(0, 1, 0), home)), north = glm::cross(home, east);
    auto open = [&](const dvec3& dir) {
        const Biomes b = planet.biomes(dir);
        auto clear = [](Biome k) { return k == Biome::Grassland || k == Biome::Savanna || k == Biome::Sand || k == Biome::Stony; };
        return clear(b.a) && (b.blend < 0.05 || clear(b.b)) && planet.height(dir) > 20;
    };
    // The clearest of the first 40 open places: fewest solid trunks within 35 m of the ship.
    std::string where;
    size_t best = SIZE_MAX;
    Camera best_stand = stand;
    int tried = 0;
    for (int ring = 0; ring < 60 && tried < 40 && best > 0; ++ring)
        for (int k = 0; k < 8 * std::max(ring, 1) && tried < 40 && best > 0; ++k) {
            const double a = 6.2831853 * k / (8 * std::max(ring, 1)), rr = ring * 1000.0 / planet.radius;
            const dvec3 dir = glm::normalize(home + (east * std::cos(a) + north * std::sin(a)) * rr);
            if (!open(dir)) continue;
            ++tried;
            const Camera c = camera_at(planet, level(planet, dir, 300), 1.7, north, 0.05);
            size_t trunks = 0;
            for (const Tree& t : veg.near(c.pos, 35)) trunks += t.solid();
            if (trunks < best) {
                best = trunks, best_stand = c;
                char t[160];
                snprintf(t, sizeof t, "open %s %d km from the transit district, %zu trunks within 35 m (of %d places)", biome_name(planet.biomes(dir).a), ring, trunks, tried);
                where = t;
            }
        }
    if (where.empty()) throw std::runtime_error("craft inspect: no open ground");
    stand = best_stand;
    sim.enter(stand.pos - glm::normalize(stand.pos - planet.pos) * Sim::EYES, stand.forward());
    for (int i = 0; i < 60; ++i) sim.step();
    if (!cp.spawn(sim, world, which, false, stand, 0)) throw std::runtime_error("craft inspect: " + cp.said);
    printf("craft inspect: %s\n", where.c_str());
    Vessel* v = sim.craft();
    for (int i = 0; i < 240; ++i) sim.step();
    const craft::Definition& d = v->def();
    const craft::Box bounds = v->compiled().lod[0].bounds;
    const double length = bounds.size().z;

    auto joints_json = [&]() {
        std::string s = "{";
        for (const auto& j : d.joints) {
            if (!j.control.empty()) continue;
            const auto& st = v->systems().state().joints;
            char t[96];
            snprintf(t, sizeof t, "%s\"%s\":%.1f", s.size() > 1 ? "," : "", j.id.c_str(), st.count(j.id) ? st.at(j.id) : j.rest);
            s += t;
        }
        return s + "}";
    };
    auto scene = [&](const std::string& label, auto&& view_of, const std::string& note = "") {
        std::vector<double> fr, card;
        int settled = 0, n = 0;
        auto prev = Clock::now();
        while (n < 1500) {
            const Camera view = view_of();
            Scene s{view, sim.things()};
            s.ecology = &eco;
            cp.marks(sim, s.things);
            s.flames = sim.flames();
            cp.flames(sim, s.flames);
            s.ship = sim.ship();
            cp.props(as, sim, view, gpu.size, s.props);
            cp.screens(sim, world, double(n), s.screens, 1e9);   // every frame a fresh picture
            r.draw(s, [](VkCommandBuffer) {});
            const auto now = Clock::now();
            fr.push_back(std::chrono::duration<double, std::milli>(now - prev).count());
            prev = now;
            card.push_back(gpu.gpu_ms);
            ++n;
            const auto& a = as.stats;
            const bool done = cp.frame.unready == 0 && !a.reading && !a.waiting && !a.fading && !r.stats.missing;
            settled = done ? settled + 1 : 0;
            if (n >= 6 && settled >= 12) break;
        }
        std::vector<uint8_t> rgba;
        gpu.read_back(rgba);
        const std::string png = d.id + "_" + label + ".png";
        save_png(o.craft_inspect + "/" + png, gpu.size, rgba);
        const auto& a = as.stats;
        const auto [used, total] = gpu.budget();
        fprintf(out, R"({"ship":"%s","scene":"%s","png":"%s","note":"%s","frames":%d,"frame_ms_p50":%.2f,"gpu_ms_p50":%.3f,"gpu_ms_p95":%.3f,"draws":%zu,"glazed_draws":%zu,"calls":%zu,"triangles":%zu,"shadow_draws":%zu,"resident_mib":%.1f,"device_mib":%.1f,"unready":%zu,"joints":%s,"validation_messages":%d})" "\n",
                d.id.c_str(), label.c_str(), png.c_str(), note.c_str(), n, percentile(fr, 50), percentile(card, 50), percentile(card, 95), a.draws, a.glazed_draws, a.calls,
                a.triangles, a.shadow_draws, (a.resident + a.retiring) / 1048576.0, used / 1048576.0, cp.frame.unready, joints_json().c_str(), Gpu::complaints - complaints);
        fflush(out);
        printf("  %-24s %4d frames, card %5.2f ms, %4zu draws (%zu glazed), %7zu triangles, %6.1f MiB  %s\n", label.c_str(), n, percentile(card, 50), a.draws,
               a.glazed_draws, a.triangles, (a.resident + a.retiring) / 1048576.0, note.c_str());
    };
    auto outside = [&](double az, double el, double dist, dvec3 aim = dvec3(1e9)) {
        return [=, &world, &sim]() {
            const craft::ShipFrame f = v->frame_between(sim.blend());
            const dvec3 at = aim.x > 1e8 ? bounds.mid() : aim;
            const dvec3 dir(std::sin(az) * std::cos(el), std::sin(el), -std::cos(az) * std::cos(el));
            Camera c;
            c.pos = f.to_world(at + dir * dist);
            const Body& b = world.nearest(c.pos);
            if (const double h = b.altitude(c.pos); h < 0.6) c.pos += glm::normalize(c.pos - b.pos) * (0.6 - h);
            const dvec3 up = glm::normalize(c.pos - b.pos);
            c.look_along(f.to_world(at) - c.pos, up);
            c.vel = f.vel;
            return c;
        };
    };
    auto looking = [&](dvec3 from, dvec3 at) {   // ship-local
        return [=, &sim]() {
            const craft::ShipFrame f = v->frame_between(sim.blend());
            Camera c;
            c.pos = f.to_world(from);
            c.look_along(f.dir_to_world(at - from), f.dir_to_world(dvec3(0, 1, 0)));
            c.vel = f.vel;
            return c;
        };
    };
    auto eyes = [&]() {
        const Person me = sim.person();
        Camera c;
        c.pos = me.eyes, c.rot = me.rot, c.vel = me.vel;
        return c;
    };
    auto run = [&](double seconds) { for (double t = 0; t < seconds; t += 1 / 60.0) sim.advance(1 / 60.0); };
    const double L = std::max(14.0, length * 1.15);
    // 1. Parked, from round about and below: silhouette, gear, open bay doors.
    scene("front34", outside(0.75, 0.16, L));
    scene("rear34", outside(2.45, 0.22, L));
    scene("side", outside(1.5708, 0.03, L * 1.05));
    scene("front", outside(0.0, 0.05, L));
    scene("top", outside(0.6, 1.25, L * 1.1));
    scene("nose_bay", looking(dvec3(1.7, -1.35, -5.0), dvec3(0, -0.95, -2.5)), "nose leg, well and doors, parked");
    scene("main_bay", looking(dvec3(3.6, -1.45, -0.6), dvec3(1.7, -0.85, 1.7)), "starboard main leg, well and door, parked");
    scene("canopy_shut", looking(dvec3(2.6, 1.9, -6.6), dvec3(0, 0.75, -4.2)), "glazing, frame, sill seals");
    // 2. The canopy opened by hand from outside, as a player would (E at the opening).
    const int canopy = [&] { for (size_t k = 0; k < d.openings.size(); ++k) if (d.openings[k].id == "canopy") return int(k); return -1; }();
    if (canopy >= 0) {
        const craft::ShipFrame f = v->frame();
        const dvec3 out_at = v->outside_of(canopy);
        sim.enter(f.to_world(out_at + dvec3(2.0, 0, 0)), f.dir_to_world(dvec3(-1, 0, 0)));
        for (int i = 0; i < 30; ++i) sim.step();
        std::string said = v->use({Vessel::Use::Opening, canopy, ""});
        if (said.find("use again") != std::string::npos) said += "; " + v->use({Vessel::Use::Opening, canopy, ""});   // E twice: equalise
        run(0.35);
        scene("canopy_unlatching", looking(dvec3(1.7, 0.55, -4.9), dvec3(0.83, 0.17, -4.0)), "0.35 s after E: " + said);
        run(2.0);
        scene("canopy_open", looking(dvec3(2.6, 1.9, -6.6), dvec3(0, 0.75, -4.0)), "open by hand: " + said);
        scene("canopy_open_side", outside(1.5708, 0.12, 9.0, dvec3(0, 0.8, -4.2)));
        // 3. In the seat: the pilot's view with the canopy open, then shut.
        sim.board_craft(canopy);
        int helm = -1;
        for (size_t i = 0; i < d.components.size() && helm < 0; ++i)
            if (d.type_of(d.components[i]).family == "seat") helm = int(i);
        if (helm >= 0) sim.sit_craft(helm);
        for (int i = 0; i < 30; ++i) sim.step();
        scene("helm_open", eyes, "seated, canopy open");
        said = v->use({Vessel::Use::Opening, canopy, ""});
        run(2.5);
        scene("helm_shut", eyes, "seated, canopy shut and latched: " + said);
        if (helm >= 0) {
            // The cockpit from the seat: panel, consoles, and the inceptors under the pilot's hand.
            const dvec3 eye = v->seat(helm).eyes;
            scene("cockpit_panel", looking(eye, eye + dvec3(0, -0.42, -0.72)), "from the design eye: panel, coaming, head-up unit");
            scene("cockpit_port", looking(eye, eye + dvec3(-0.55, -0.75, -0.30)), "port console: start, propellant, throttle, flight control");
            scene("cockpit_starboard", looking(eye, eye + dvec3(0.55, -0.75, -0.30)), "starboard console: electrical, computer, environment, breakers");
            // From over the starboard console, across the stick to the throttle.
            const auto shoulder = looking(dvec3(0.60, 0.50, -4.30), dvec3(-0.20, 0.05, -4.42));
            v->helm.stick = dvec3(1, 1, -1), v->helm.throttle = 1, v->helm.assist = false;
            run(0.3);
            scene("cockpit_inputs", shoulder, "stick back and left, right pedal, throttle full");
            v->helm.stick = dvec3(0), v->helm.throttle = 0, v->helm.assist = true;
            run(0.3);
            scene("cockpit_centred", shoulder, "hands off: stick centred, throttle idle");
            if (v->panel() && d.find("procedure", "startup") >= 0) {
                // The start-up from the seat, assisted (the STARTUP button), pictured on the way and once flight ready.
                const auto panel_view = looking(eye, eye + dvec3(0, -0.42, -0.72));
                scene("cockpit_unpowered", panel_view, "cold and dark: displays, gauges and lamps unpowered");
                const int start = d.find("control", "assisted_start");
                const std::string said = start >= 0 ? v->use({Vessel::Use::Control, start, ""}) : v->run_procedure("startup");
                run(14);
                scene("cockpit_startup", panel_view, "14 s into the assisted start-up (" + said + "): " + v->panel()->running().status);
                for (int k = 0; k < 400 && v->panel()->running().active; ++k) run(1);
                const std::string state = v->panel()->running().status;
                scene("cockpit_powered", panel_view, "flight ready: " + state);
                scene("cockpit_powered_port", looking(eye, eye + dvec3(-0.55, -0.75, -0.30)), "port console powered: " + state);
                scene("cockpit_powered_starboard", looking(eye, eye + dvec3(0.55, -0.75, -0.30)), "starboard console powered: " + state);
                scene("cockpit_hud", looking(eye, eye + dvec3(0, -0.05, -1)), "through the combiner from the design eye");
                const int mfd = d.find("display", "mfd_starboard");
                if (mfd >= 0) {
                    const dvec3 at = d.displays[size_t(mfd)].at, n = glm::normalize(glm::cross(d.displays[size_t(mfd)].right, d.displays[size_t(mfd)].up));
                    scene("cockpit_mfd_starboard", looking(at + n * 0.32, at), "starboard MFD close up: engine page");
                }
            }
        }
    }
    // A ship with a panel flies only once started (hydraulics for the gear): if the seated route did not, now.
    if (const std::string why = v->ready(world); !why.empty()) printf("  start-up stopped: %s\n", why.c_str());
    // 4. In the air: the gear retracts, its doors shut behind it.
    {
        const craft::ShipFrame f = v->frame();
        const dvec3 ground = planet.pos + glm::normalize(f.pos - planet.pos) * (planet.radius + planet.height(glm::normalize(f.pos - planet.pos)));
        v->set_above(world, ground, f.dir_to_world(dvec3(0, 0, -1)), 600, 0);
        for (int i = 0; i < 10; ++i) sim.step();
        const std::string said = v->gear(false);
        const auto under = outside(0.9, -0.45, L * 0.8);
        run(1.3);
        scene("gear_retracting", under, "1.3 s after gear up " + said);
        run(1.7);
        scene("gear_doors_shutting", under, "3.0 s after gear up");
        run(3.0);
        scene("gear_up_under", under, "6 s after gear up, in the air");
        scene("gear_up_side", outside(1.5708, -0.05, L * 1.05), "gear up, in the air");
        int helm = -1;
        for (size_t i = 0; i < d.components.size() && helm < 0; ++i)
            if (d.type_of(d.components[i]).family == "seat") helm = int(i);
        if (helm >= 0) {
            const dvec3 eye = v->seat(helm).eyes;
            scene("cockpit_gear_up", looking(eye, eye + dvec3(-0.34, -0.80, -0.62)), "gear handle up, in the air");
            // 5. At night (the planet's far side from the sun, which is at the origin), flood lights up; then in orbit.
            if (v->panel()) {
                const dvec3 dark = glm::normalize(planet.pos), along = glm::normalize(glm::cross(dark, dvec3(0, 1, 0)));
                v->set_above(world, planet.pos + dark * (planet.radius + planet.height(dark)), along, 400, 0);
                const int flood = d.find("control", "flood_lights");
                if (flood >= 0) v->use({Vessel::Use::Control, flood, ""}), v->use({Vessel::Use::Control, flood, ""});
                run(1);
                scene("cockpit_night", looking(eye, eye + dvec3(0, -0.42, -0.72)), "night, 400 m up, flood lights bright, displays auto-dimmed");
                scene("cockpit_night_hud", looking(eye, eye + dvec3(0, -0.05, -1)), "night: the head-up symbology over the dark");
                scene("night_outside", outside(0.75, 0.16, L), "night, from outside");
                const dvec3 lit = glm::normalize(-planet.pos);
                v->put_in_orbit(world, planet.pos + lit * planet.radius, glm::normalize(glm::cross(lit, dvec3(0, 1, 0))), 150e3);
                run(1);
                scene("orbit_outside", outside(0.75, 0.16, L), "in orbit, 150 km, sunlit side");
                scene("orbit_cockpit", looking(eye, eye + dvec3(0, -0.30, -0.80)), "in orbit: vacuum pages, wheels for attitude");
            }
        }
    }
    fclose(out);
    printf("craft inspect: %d validation messages\n", Gpu::complaints - complaints);
}

// ---- the SDK benchmark ships in the engine (Documentation/SpacecraftSDK.md, S10): each of the four test vessels placed
// through the game's own path (Sim, Vessel, CraftPlay, the asset stream), flown, boarded, walked, worked on, hit and
// repaired, and pictured from outside and from the person's eyes. Each scene runs until everything required is drawn,
// then is pictured; frame, CPU, card, memory, draws and streaming go to craft_bench.jsonl. Benchmark geometry, not art.
static void craft_bench(const Options& o, const World& world) {
    std::filesystem::create_directories(o.craft_bench);
    FILE* out = fopen((o.craft_bench + "/craft_bench.jsonl").c_str(), "w");
    if (!out) throw std::runtime_error("cannot write in " + o.craft_bench);
    const auto spots = places(world);
    Flora::readable = true;   // the trees each frame drew, to check against the processor's (src/vegetation.h)
    // which: the ship in CraftPlay's catalog; kind: how the bench treats it (0 aircraft, 1 tug, 2 hybrid, 3 capital).
    // Catalog ships beyond the four benchmark vessels (generated studies such as the MSF-33) run as aircraft.
    struct Run { int which, kind; uint32_t sets; const char* tag; };
    std::vector<Run> runs;
    CraftPlay listing;
    listing.ships = std::string(YD_CRAFT) + "/ships", listing.dressings = o.assets + "/craft";
    const auto catalog = listing.catalog();
    for (int i = 0; i < 4; ++i) runs.push_back({i, i, 256, ""});
    runs.push_back({3, 3, 64, "_cap64"});   // the capital with a quarter of the texture-set slots: descriptor pressure
    for (int i = 4; i < int(catalog.size()); ++i) runs.push_back({i, 0, 256, ""});
    for (const Run& run : runs) {
        const std::string ship = catalog[size_t(run.which)].id, dressing = catalog[size_t(run.which)].dressing;
        if (!o.craft_only.empty() && (ship + run.tag).rfind(o.craft_only, 0) != 0) continue;
        if (!std::filesystem::exists(dressing + "/dressing.json")) throw std::runtime_error("craft bench: no " + dressing + " (cmake --build build --target craft_assets)");
        uint64_t disk = 0;
        size_t files = 0;
        for (const auto& e : std::filesystem::recursive_directory_iterator(dressing))
            if (e.path().extension() == ".yda") {   // from the disk, as far as its own cache lets
                disk += e.file_size(), ++files;
                const int fd = open(e.path().c_str(), O_RDONLY);
                if (fd >= 0) posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED), close(fd);
            }
        Gpu gpu(nullptr, o.size, false, o.validate);
        Renderer r(gpu, world);
        r.hurry();
        Assets& as = r.assets();
        if (run.sets < 256 && !as.limit_sets(run.sets)) throw std::runtime_error("craft bench: sets in use before the run");
        const int complaints = Gpu::complaints;
        const auto [base_used, offered] = gpu.budget();
        const std::string name = ship + run.tag;
        printf("%s: %zu benchmark assets, %.1f MiB on disk, %u texture-set slots\n", name.c_str(), files, disk / 1048576.0, run.sets);

        Sim sim(world);
        Ecology eco(world.bodies[0].radius);   // fresh: no save is read; trees felled here are remembered here only
        Vegetation veg(world, &eco);
        CraftPlay cp;
        cp.ships = std::string(YD_CRAFT) + "/ships", cp.dressings = o.assets + "/craft";
        cp.vegetation = &veg;
        const bool vacuum = run.kind == 1 || run.kind == 3, capital = run.kind == 3;
        Camera stand = spots[run.kind == 1 ? 5 : 7].cam;   // the tug on the moon, the rest near the planet's transit district
        const Body& ground = world.nearest(stand.pos);
        dvec3 up0 = glm::normalize(stand.pos - ground.pos);
        // A clear run for the take-off: no trunk within the ship's half span (and 2 m) of its track for 2 km.
        auto runway_clear = [&](Vessel& vs, size_t& in_way) {
            const craft::ShipFrame f = vs.frame();
            const craft::Box hb = vs.compiled().lod[0].bounds;
            const double half = std::max(std::abs(hb.min.x), std::abs(hb.max.x)) + 2;
            std::set<Ecology::Cell> hit;
            for (double z = hb.max.z; z > -2000; z -= 40)
                for (const Tree& t : veg.near(f.to_world(dvec3(0, 0, z)), half + 30)) {
                    const dvec3 l = f.to_local(t.root);
                    if (t.solid() && std::abs(l.x) < half + t.radius && l.z < hb.max.z + 2 && l.z > -2000) hit.insert(t.cell);
                }
            in_way = hit.size();
            return hit.empty();
        };
        std::string where;
        if (run.kind != 1 && !capital) {
            // Open ground (grass, savanna, sand, stone), searched outwards, with a clear run ahead for the take-off.
            const Body& p = world.bodies[0];
            const dvec3 home = glm::normalize(stand.pos - p.pos), east = glm::normalize(glm::cross(dvec3(0, 1, 0), home)), north = glm::cross(home, east);
            auto open = [&](const dvec3& dir) {
                const Biomes b = p.biomes(dir);
                auto clear = [](Biome k) { return k == Biome::Grassland || k == Biome::Savanna || k == Biome::Sand || k == Biome::Stony; };
                return clear(b.a) && (b.blend < 0.05 || clear(b.b)) && p.height(dir) > 20;
            };
            bool found = false;
            int tried = 0;
            for (int ring = 0; ring < 80 && !found; ++ring)
                for (int k = 0; k < 8 * std::max(ring, 1) && !found; ++k) {
                    const double a = 6.2831853 * k / (8 * std::max(ring, 1)), r = ring * 2000.0 / p.radius;
                    const dvec3 dir = glm::normalize(home + (east * std::cos(a) + north * std::sin(a)) * r);
                    if (!open(dir)) continue;
                    const dvec3 lv = level(p, dir, 300);
                    for (int h = 0; h < 4 && !found; ++h) {
                        const dvec3 head = h == 0 ? north : h == 1 ? east : h == 2 ? -north : -east;
                        stand = camera_at(p, lv, 1.7, head, 0.05);
                        up0 = glm::normalize(stand.pos - p.pos);
                        sim.put_craft(nullptr);
                        sim.enter(stand.pos - up0 * Sim::EYES, stand.forward());
                        for (int i = 0; i < 30; ++i) sim.step();
                        if (!cp.spawn(sim, world, run.which, false, stand, 0)) throw std::runtime_error("craft bench: " + cp.said);
                        size_t in_way = 0;
                        ++tried;
                        if (run.kind == 2 && !runway_clear(*sim.craft(), in_way)) continue;
                        if (run.kind == 0 && !runway_clear(*sim.craft(), in_way)) continue;
                        found = true;
                        char t[200];
                        snprintf(t, sizeof t, "open ground %.0f km from the transit district (%s), a clear 2 km run (%d places tried)", ring * 2.0, biome_name(p.biomes(dir).a), tried);
                        where = t;
                        printf("  %s\n", t);
                    }
                }
            if (!found) throw std::runtime_error("craft bench: no clear run for the take-off");
        } else {
            if (!capital) {
                sim.enter(stand.pos - up0 * Sim::EYES, stand.forward());
                for (int i = 0; i < 60; ++i) sim.step();
            }
            if (!cp.spawn(sim, world, run.which, capital, stand, 0)) throw std::runtime_error("craft bench: " + cp.said);
        }
        Vessel* v = sim.craft();
        for (int i = 0; i < 240; ++i) sim.step();   // two seconds: the systems see the air outside
        if (const std::string why = v->ready(world); !why.empty()) throw std::runtime_error("craft bench: start-up stopped: " + why);
        const craft::Definition& d = v->def();
        const craft::Box bounds = v->compiled().lod[0].bounds;
        const double length = bounds.size().z;
        auto find = [&](auto& list, const std::string& id) {
            for (size_t i = 0; i < list.size(); ++i)
                if (list[i].id == id) return int(i);
            return -1;
        };
        int helm = -1;
        for (size_t i = 0; i < d.components.size() && helm < 0; ++i)
            if (d.type_of(d.components[i]).family == "seat" && d.components[i].cap(d.type_of(d.components[i]), "helm") > 0) helm = int(i);

        // Per frame and per scene.
        std::unordered_map<uint32_t, std::pair<bool, double>> was_ready;   // ready, and since when it was asked for (ms)
        std::vector<double> all_frame, all_cpu, all_gpu, latency;
        uint64_t peak_resident = 0, peak_device = 0;
        size_t peak_sets = 0, peak_draws = 0, peak_unready = 0;
        auto prev = Clock::now();
        size_t missing_frames = 0, missing_pieces = 0, worst_missing = 0;   // frames with a required piece not drawable
        double simt = 0;   // seconds the simulation has run in this run
        size_t instant = 0;
        auto draw = [&](const Camera& view, double sim_dt, std::vector<double>& fr, std::vector<double>& cpu, std::vector<double>& card, std::array<std::vector<double>, Gpu::PASSES>& pass) {
            if (sim_dt > 0) sim.advance(sim_dt), simt += sim_dt;
            const double c0 = thread_ms();
            Scene s{view, sim.things()};
            s.ecology = &eco;
            cp.marks(sim, s.things);
            s.flames = sim.flames();
            cp.flames(sim, s.flames);
            s.ship = sim.ship();
            cp.props(as, sim, view, gpu.size, s.props);
            cp.screens(sim, world, simt, s.screens);   // at the game's rate, by the simulated clock
            r.draw(s, [](VkCommandBuffer) {});
            if (cp.frame.unready) ++missing_frames, missing_pieces += cp.frame.unready, worst_missing = std::max(worst_missing, cp.frame.unready);
            const auto now = Clock::now();
            cpu.push_back(thread_ms() - c0);
            fr.push_back(std::chrono::duration<double, std::milli>(now - prev).count());
            const double frame_ms_last = fr.back();
            prev = now;
            card.push_back(gpu.gpu_ms);
            for (int j = 0; j < Gpu::PASSES; ++j) pass[size_t(j)].push_back(gpu.pass_ms[j]);
            // Streaming latency as the game sees it: from the frame a piece is first asked for (or asked again after it
            // was let go) to the frame it can be drawn, the header read included.
            const double now_ms = std::chrono::duration<double, std::milli>(now.time_since_epoch()).count();
            for (const auto& [file, id] : cp.assets_used()) {
                const bool ready = as.ready(id);
                auto [it, fresh] = was_ready.emplace(id, std::pair<bool, double>{false, now_ms - frame_ms_last});
                if (ready && !it->second.first) {
                    const double ms = now_ms - it->second.second;
                    if (fresh) ++instant;   // drawable in the frame it was asked for
                    else latency.push_back(ms);
                }
                if (!ready && it->second.first) it->second.second = now_ms;
                it->second.first = ready;
            }
            const auto& a = as.stats;
            peak_resident = std::max(peak_resident, a.resident + a.retiring), peak_sets = std::max(peak_sets, a.sets);
            peak_draws = std::max(peak_draws, a.draws), peak_unready = std::max(peak_unready, cp.frame.unready);
            peak_device = std::max(peak_device, gpu.budget().first);
        };
        auto json_readings = [&]() {
            const Vessel::Readings rd = v->readings(world);
            char t[900];
            snprintf(t, sizeof t,
                     R"({"speed":%.2f,"vertical":%.2f,"clearance":%.2f,"airspeed":%.2f,"aoa":%.2f,"q_pa":%.1f,"mass_kg":%.0f,"thrust_n":%.0f,"propellant_kg":%.1f,"generated_w":%.0f,"demand_w":%.0f,"battery_w":%.0f,"felt_g":%.3f,"body":"%s","gravity_gen":%s,"envelope":"%s","alerts":%zu,"route":"%s","landed":%s,"parked":%s})",
                     rd.speed, rd.vertical, std::min(rd.clearance, 1e7), rd.airspeed, rd.aoa, rd.q, rd.mass, rd.thrust_n, rd.propellant_kg, rd.generated_w, rd.demand_w, rd.battery_w,
                     rd.felt_g, rd.body.c_str(), rd.gravity ? "true" : "false", rd.envelope.c_str(), rd.alerts.size(),
                     rd.route ? (rd.route->kind + " " + rd.route->phase).c_str() : "", v->landed() ? "true" : "false", v->parked() ? "true" : "false");
            return std::string(t);
        };
        // A scene: frames until everything required is drawn (or `frames` while the sim runs), then a picture.
        auto scene = [&](const std::string& label, auto&& view_of, int frames, double sim_dt, const std::string& note = "") {
            std::vector<double> fr, cpu, card;
            std::array<std::vector<double>, Gpu::PASSES> pass;
            int settled = 0, n = 0;
            const size_t lat0 = latency.size();
            const auto t0 = Clock::now();
            prev = t0;   // frame times count frames only, not the simulation run between scenes
            double ready_ms = -1;
            while (n < 2400) {
                if (sim_dt > 0) sim.advance(sim_dt), simt += sim_dt;   // first, so the view is of this step (130 m a frame in orbit)
                draw(view_of(), 0, fr, cpu, card, pass);
                ++n;
                const auto& a = as.stats;
                const bool done = cp.frame.unready == 0 && !a.reading && !a.waiting && !a.fading && !r.stats.missing;
                if (done && ready_ms < 0) ready_ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
                settled = done ? settled + 1 : 0;
                if (n >= frames && settled >= 12) break;
            }
            if (ready_ms < 0)
                for (const auto& w : cp.frame.waiting) fprintf(stderr, "    still waiting: %s\n", w.c_str());
            all_frame.insert(all_frame.end(), fr.begin(), fr.end()), all_cpu.insert(all_cpu.end(), cpu.begin(), cpu.end()), all_gpu.insert(all_gpu.end(), card.begin(), card.end());
            std::vector<uint8_t> rgba;
            gpu.read_back(rgba);
            const std::string png = name + "_" + label + ".png";
            save_png(o.craft_bench + "/" + png, gpu.size, rgba);
            const auto& a = as.stats;
            const auto [used, total] = gpu.budget();
            std::vector<double> lat(latency.begin() + long(lat0), latency.end());
            const craft::ShipFrame f = v->frame();
            fprintf(out,
                    R"({"ship":"%s","run":"%s","scene":"%s","png":"%s","note":"%s","frames":%d,"ready_ms":%.1f,"frame_ms":[%.2f,%.2f,%.2f,%.2f],"cpu_ms":[%.3f,%.3f,%.3f],"gpu_ms":[%.3f,%.3f,%.3f],"pass_ms_p50":[%.3f,%.3f,%.3f,%.3f,%.3f],"draws":%zu,"calls":%zu,"triangles":%zu,"visible":%zu,"props":%zu,"shadow_draws":%zu,"pieces":%zu,"required":%zu,"unready":%zu,"rooms":%zu,"sets":%zu,"texture_sets":%zu,"resident_mib":%.2f,"retiring_mib":%.2f,"images_mib":%.2f,"device_mib":%.1f,"device_delta_mib":%.1f,"latency_ms":[%.1f,%.1f,%.1f],"woken":%zu,"step_ms":%.3f,"eye_room":"%s","altitude_m":%.1f,"readings":%s,"validation_messages":%d})"
                    "\n",
                    ship.c_str(), name.c_str(), label.c_str(), png.c_str(), note.c_str(), n, ready_ms, percentile(fr, 50), percentile(fr, 95), percentile(fr, 99), percentile(fr, 100),
                    percentile(cpu, 50), percentile(cpu, 95), percentile(cpu, 99), percentile(card, 50), percentile(card, 95), percentile(card, 99), percentile(pass[0], 50),
                    percentile(pass[1], 50), percentile(pass[2], 50), percentile(pass[3], 50), percentile(pass[4], 50), a.draws, a.calls, a.triangles, a.visible, a.props, a.shadow_draws,
                    cp.frame.pieces, cp.frame.required, cp.frame.unready, cp.frame.rooms, a.sets, a.texture_sets, a.resident / 1048576.0, a.retiring / 1048576.0, a.images / 1048576.0,
                    used / 1048576.0, (double(used) - double(base_used)) / 1048576.0, percentile(lat, 50), percentile(lat, 95), percentile(lat, 100), lat.size(), v->step_ms,
                    v->drawn.eye_room.c_str(), world.nearest(f.pos).altitude(f.pos), json_readings().c_str(), Gpu::complaints - complaints);
            fflush(out);
            printf("  %-22s %4d frames, ready %6.0f ms; frame %5.2f / %5.2f ms (p50/p99), CPU %.2f, card %.2f ms; %4zu draws, %4zu pieces, %3zu sets, %6.1f MiB; %s\n", label.c_str(), n,
                   ready_ms, percentile(fr, 50), percentile(fr, 99), percentile(cpu, 50), percentile(card, 50), a.draws, cp.frame.pieces, a.sets, (a.resident + a.retiring) / 1048576.0,
                   note.c_str());
        };
        // Views: from outside (azimuth from the nose, elevation, distance, at a ship-local point), and the person's eyes.
        auto outside = [&](double az, double el, double dist, dvec3 aim = dvec3(1e9)) {
            return [=, &world, &sim]() {
                const craft::ShipFrame f = v->frame_between(sim.blend());
                const dvec3 at = aim.x > 1e8 ? bounds.mid() : aim;
                const dvec3 dir(std::sin(az) * std::cos(el), std::sin(el), -std::cos(az) * std::cos(el));
                Camera c;
                c.pos = f.to_world(at + dir * dist);
                const Body& b = world.nearest(c.pos);
                if (const double h = b.altitude(c.pos); h < 1.5) c.pos += glm::normalize(c.pos - b.pos) * (1.5 - h);
                const dvec3 up = world.air(c.pos) > 1e-4 || b.altitude(c.pos) < 5e3 ? glm::normalize(c.pos - b.pos) : f.dir_to_world(dvec3(0, 1, 0));
                c.look_along(f.to_world(at) - c.pos, up);
                c.vel = f.vel;
                return c;
            };
        };
        auto eyes = [&]() {
            const Person me = sim.person();
            Camera c;
            c.pos = me.eyes, c.rot = me.rot, c.vel = me.vel;
            return c;
        };
        auto looking = [&](dvec3 from, dvec3 at) {   // ship-local
            return [=, &sim]() {
                const craft::ShipFrame f = v->frame_between(sim.blend());
                Camera c;
                c.pos = f.to_world(from);
                c.look_along(f.dir_to_world(at - from), f.dir_to_world(dvec3(0, 1, 0)));
                c.vel = f.vel;
                return c;
            };
        };
        auto pass_time = [&](double seconds) {   // the sim goes on without pictures
            for (double t = 0; t < seconds; t += 0.25) sim.advance(0.25), simt += 0.25;
        };

        // 1. Outside, standing (or in orbit for the capital), hierarchical LOD from far to near.
        if (capital) {
            for (double far : {6000.0, 2000.0, 700.0, 250.0}) scene("exterior_" + std::to_string(int(far)) + "m", outside(0.7, 0.25, far), 6, 0, "in orbit, vacuum");
        } else {
            scene("exterior", outside(0.75, 0.18, std::max(14.0, length * 1.1)), 6, 0, vacuum ? "on the moon, vacuum" : "on the planet, in air; " + where);
            scene("exterior_far", outside(2.3, 0.12, std::max(60.0, length * 6)), 6, 0, "LOD at distance");
        }
        char note[300];
        // 2. Boarding through an exterior opening: opened by hand, airlocks equalising, then in.
        int door = -1;
        for (const char* id : vacuum ? std::initializer_list<const char*>{"lock_outer", "lock_fore_outer"} : std::initializer_list<const char*>{"ramp", "lock_outer", "canopy"})
            if (door < 0) door = find(d.openings, id);
        if (door < 0) throw std::runtime_error("craft bench: no exterior opening on " + ship);
        const dvec3 out_at = v->outside_of(door), in_at = v->inside_of(door);
        dvec3 away = out_at - in_at;
        away.y = 0;
        away = glm::length(away) > 1e-3 ? glm::normalize(away) : dvec3(0, 0, 1);
        const double back = capital ? 18 : 5;
        if (!capital) {
            const craft::ShipFrame f = v->frame();
            sim.enter(f.to_world(out_at + away * 1.5), f.dir_to_world(-away));
            for (int i = 0; i < 30; ++i) sim.step();
        }
        auto open_of = [&](int k) {
            const auto it = v->systems().state().openings.find(d.openings[size_t(k)].id);
            return it == v->systems().state().openings.end() ? 0.0 : it->second.pos;
        };
        auto wait_open = [&](int k) {   // the sim goes on until the door stands open (airlocks cycle first)
            double t = 0;
            for (; open_of(k) < 0.95 && t < 90; t += 1 / 60.0) sim.advance(1 / 60.0), simt += 1 / 60.0;
            return t;
        };
        std::string said = v->use({Vessel::Use::Opening, door, ""});
        if (said.find("use again") != std::string::npos) said += "; " + v->use({Vessel::Use::Opening, door, ""});   // E twice
        snprintf(note, sizeof note, " (open after %.1f s)", wait_open(door));
        scene("boarding", looking(out_at + away * back + dvec3(0, capital ? 4 : 1.2, 0), in_at), 60, 1 / 60.0, "E at " + d.openings[size_t(door)].id + ": " + said + note);
        if (capital) sim.enter(v->frame().to_world(out_at), v->frame().dir_to_world(-away), v->frame().vel);   // in a suit beside the lock
        sim.board_craft(door);
        // Through the airlock: the outer door shuts behind, the lock fills, the inner door opens and one steps through.
        const int lock_room = d.compartments[size_t(d.openings[size_t(door)].between[0] == craft::EXTERIOR ? d.openings[size_t(door)].between[1] : d.openings[size_t(door)].between[0])].kind == "airlock"
                                  ? (d.openings[size_t(door)].between[0] == craft::EXTERIOR ? d.openings[size_t(door)].between[1] : d.openings[size_t(door)].between[0]) : -1;
        if (lock_room >= 0)
            for (size_t k = 0; k < d.openings.size(); ++k) {
                const auto& in = d.openings[k];
                if (int(k) == door || (in.between[0] != lock_room && in.between[1] != lock_room)) continue;
                said = v->use({Vessel::Use::Opening, int(k), ""});
                const double t = wait_open(int(k));
                const int room = in.between[0] == lock_room ? in.between[1] : in.between[0];
                const craft::Box& vol = d.compartments[size_t(room)].volumes[0];
                dvec3 into = vol.mid() - in.at;
                into.y = 0;
                into = glm::length(into) > 1e-3 ? glm::normalize(into) : dvec3(0, 0, -1);
                dvec3 feet = glm::clamp(in.at + into * 0.9, vol.min + dvec3(0.35), vol.max - dvec3(0.35));
                feet.y = vol.min.y;
                sim.stand_in_craft(feet, into);
                snprintf(note, sizeof note, "%s; through after %.1f s", said.c_str(), t);
                scene("airlock", eyes, 6, 1 / 60.0, note);
                break;
            }
        // 3. Walking the deck: forward for two seconds, in the ship's own gravity or the planet's.
        const dvec3 start = v->frame().to_local(sim.person_now().feet);
        std::vector<double> fr, cpu, card;
        std::array<std::vector<double>, Gpu::PASSES> pass;
        prev = Clock::now();
        for (int i = 0; i < 120; ++i) sim.want(Walk{{0, 1}}), sim.advance(1 / 60.0), simt += 1 / 60.0, draw(eyes(), 0, fr, cpu, card, pass);
        const dvec3 walked = v->frame().to_local(sim.person_now().feet) - start;
        snprintf(note, sizeof note, "walked %.2f m on the deck in 2 s", glm::length(dvec3(walked.x, 0, walked.z)));
        sim.want(Walk{});
        {   // and turned to look down the length of the room they are in
            const dvec3 feet = v->frame().to_local(sim.person_now().feet);
            const int room = craft::room_at(d, feet + dvec3(0, 0.5, 0), 0.3);
            if (room >= 0) {
                craft::Box vol = d.compartments[size_t(room)].volumes[0];
                for (const auto& b : d.compartments[size_t(room)].volumes)
                    if (b.contains(feet + dvec3(0, 0.5, 0))) vol = b;
                dvec3 far = vol.size().x > vol.size().z ? dvec3(feet.x < vol.mid().x ? vol.max.x : vol.min.x, feet.y, vol.mid().z)
                                                        : dvec3(vol.mid().x, feet.y, feet.z < vol.mid().z ? vol.max.z : vol.min.z);
                if (glm::length(far - feet) > 0.5) sim.stand_in_craft(feet, glm::normalize(far - feet));
            }
        }
        {   // pictured from their eyes, held still while the stream settles
            const Camera at = eyes();
            scene("interior", [at]() { return at; }, 6, 0, note);
        }
        // Sleep: in a bed, while the ship stands parked (planet or moon) or is underway on a route.
        for (size_t i = 0; i < d.components.size(); ++i)
            if (d.type_of(d.components[i]).family == "bed") {
                sim.sit_craft(int(i));
                std::string why;
                const double t0 = v->systems().state().time_s;
                const double slept = v->sleep(world, 8 * 3600, why);
                snprintf(note, sizeof note, "%s (ship clock %.0f h on)", slept > 0 ? ("slept " + std::to_string(int(slept / 3600)) + " h").c_str() : ("refused: " + why).c_str(),
                         (v->systems().state().time_s - t0) / 3600);
                scene("sleep", eyes, 6, 1 / 60.0, note);
                sim.stand_up();
                break;
            }
        // 4. The helm.
        if (helm >= 0) {
            sim.sit_craft(helm);
            scene("cockpit", eyes, 6, 1 / 60.0, "at the helm");
        }
        // 5. Maintenance, damage and repair. A region with no room behind it (the 12 m aircraft's bays) is worked on from
        // the ground beside the hull, as one services a small aircraft.
        if (!d.regions.empty() && d.regions[0].compartment < 0) {
            const craft::DamageRegion& g = d.regions[0];
            const double side = g.box.mid().x <= 0 ? -1 : 1;
            sim.stand_up();
            sim.leave_craft(door);
            const dvec3 feet_l(side * (bounds.max.x * 0 + std::max(std::abs(g.box.max.x), std::abs(g.box.min.x)) + 1.4), bounds.min.y, g.box.mid().z);
            const craft::ShipFrame f = v->frame();
            sim.enter(f.to_world(feet_l), f.dir_to_world(glm::normalize(dvec3(-side, 0, 0))));
            pass_time(1.0);
            const Person me = sim.person_now();
            const dvec3 eye = v->frame().to_local(me.eyes), at = g.box.mid() - dvec3(0, 0.1, 0);
            auto watch = looking(eye, at);
            std::string work;
            if (!g.components.empty()) {
                const craft::Component& k = d.components[size_t(g.components[0])];
                const auto u = v->reach(eye, glm::normalize(k.at - eye), true);
                work = u.kind == Vessel::Use::Part ? v->use(u) + "; " + v->use(u) : "part out of reach (" + u.hint + ")";
            }
            scene("maintenance", watch, 30, 1 / 60.0, "from the ground: " + work);
            const std::string hit = v->hit(at, 2.5e7);
            pass_time(1.0);
            scene("damage_outside", outside(side < 0 ? -1.3 : 1.3, 0.1, std::max(9.0, length * 0.6), at), 30, 1 / 60.0, hit);
            scene("damage_inside", watch, 30, 1 / 60.0, hit + " (seen up close from the ground)");
            std::string fixed;
            double worked = 0;
            for (int i = 0; i < 6; ++i) {
                const auto u = v->reach(eye, glm::normalize(at - eye), true);
                if (u.kind != Vessel::Use::Region && u.kind != Vessel::Use::Part) break;
                double w = 0;
                const std::string what = v->repair(u, w);
                if (w <= 0) break;
                worked += v->pass(world, w);
                fixed += (fixed.empty() ? "" : "; ") + what;
            }
            snprintf(note, sizeof note, " (%.0f min of work, from the ground)", worked / 60);
            scene("repair_inside", watch, 30, 1 / 60.0, fixed + note);
            scene("repair_outside", outside(side < 0 ? -1.3 : 1.3, 0.1, std::max(9.0, length * 0.6), at), 30, 1 / 60.0, fixed + note);
            sim.board_craft(door);
            if (helm >= 0) sim.sit_craft(helm);
        } else if (!d.regions.empty()) {
            const craft::DamageRegion& g = d.regions[0];
            const craft::Compartment& room = d.compartments[size_t(g.compartment)];
            craft::Box vol = room.volumes[0];
            for (const auto& b : room.volumes)
                if (glm::length(b.mid() - g.box.mid()) < glm::length(vol.mid() - g.box.mid())) vol = b;
            dvec3 feet = glm::clamp(g.box.mid(), vol.min + dvec3(0.45), vol.max - dvec3(0.45));
            const dvec3 toward_room = vol.mid() - g.box.mid();
            feet += glm::normalize(dvec3(toward_room.x, 0, toward_room.z) + dvec3(1e-6)) * std::min(2.2, 0.4 * glm::length(vol.size()));
            feet = glm::clamp(feet, vol.min + dvec3(0.45), vol.max - dvec3(0.45));
            feet.y = vol.min.y;
            sim.stand_up();
            sim.stand_in_craft(feet, glm::normalize(g.box.mid() - feet));
            pass_time(0.5);
            const dvec3 eye = feet + dvec3(0, Sim::EYES, 0);
            const dvec3 at = g.box.mid();
            auto watch = looking(eye, at);
            // A part in the region: switched off and on (E), as a person works on it.
            std::string work;
            if (!g.components.empty()) {
                const craft::Component& k = d.components[size_t(g.components[0])];
                const auto u = v->reach(eye, glm::normalize(k.at + dvec3(0, d.type_of(k).size.y * 0.5, 0) - eye));
                work = u.kind == Vessel::Use::Part ? v->use(u) + "; " : "part out of reach; ";
                if (u.kind == Vessel::Use::Part) work += v->use(u);
            }
            scene("maintenance", watch, 30, 1 / 60.0, work.empty() ? "in " + room.id : work);
            const std::string hit = v->hit(at, capital ? 6e7 : 2.5e7);
            pass_time(1.0);
            scene("damage_inside", watch, 30, 1 / 60.0, hit);
            scene("damage_outside", outside(g.box.mid().x < 0 ? -1.3 : 1.3, 0.15, std::max(9.0, std::min(length * 0.35, 60.0)), at), 30, 1 / 60.0, hit);
            std::string fixed;
            double worked = 0;
            for (int i = 0; i < 6; ++i) {
                const auto u = v->reach(eye, glm::normalize(at - eye));
                if (u.kind != Vessel::Use::Region && u.kind != Vessel::Use::Part) break;
                double w = 0;
                const std::string what = v->repair(u, w);
                if (w <= 0) break;
                worked += v->pass(world, w);
                fixed += (fixed.empty() ? "" : "; ") + what;
            }
            snprintf(note, sizeof note, " (%.0f min of work)", worked / 60);
            scene("repair_inside", watch, 30, 1 / 60.0, fixed + note);
            scene("repair_outside", outside(g.box.mid().x < 0 ? -1.3 : 1.3, 0.15, std::max(9.0, std::min(length * 0.35, 60.0)), at), 30, 1 / 60.0, fixed + note);
            if (helm >= 0) sim.sit_craft(helm);
        }
        // 5b. Trees, on the planet: where the card draws them the processor finds them (parity, read back from the card), and
        // a trunk ahead of the ship holds it (the light aircraft under thrust) or is felled (the 40 m hybrid at 25 m/s).
        if (run.kind == 0 || run.kind == 2) {
            const craft::ShipFrame home = v->frame();
            const Body& p = world.bodies[0];
            const dvec3 home_dir = glm::normalize(home.pos - p.pos);
            const dvec3 home_ground = p.pos + home_dir * (p.radius + p.height(home_dir)), home_fwd = home.dir_to_world(dvec3(0, 0, -1));
            const double gap = run.kind == 0 ? 2.0 : 3.0;
            Tree target;
            bool placed = false;
            dvec3 spot{0};
            const dvec3 east = glm::normalize(glm::cross(dvec3(0, 1, 0), home_dir)), north = glm::cross(home_dir, east);
            for (int ring = 0; ring < 120 && !placed; ++ring)
                for (int k = 0; k < 8 * std::max(ring, 1) && !placed; ++k) {
                    const double a = 6.2831853 * k / (8 * std::max(ring, 1)), rr = ring * 1500.0 / p.radius;
                    const dvec3 dir = glm::normalize(home_dir + (east * std::cos(a) + north * std::sin(a)) * rr);
                    const Biomes bi = p.biomes(dir);
                    if (bi.a != Biome::Savanna || p.height(dir) < 20) continue;
                    const dvec3 lv = level(p, dir, 80);
                    spot = p.pos + lv * (p.radius + p.height(lv));
                    for (const Tree& t : veg.near(spot, 60)) {
                        if (!t.solid() || t.height < 8) continue;
                        const dvec3 fwd = glm::normalize(glm::cross(t.up, glm::cross(dvec3(0, 0, 1), t.up)));
                        const dvec3 g = t.root + t.up * 0.15 - fwd * (-bounds.min.z + gap + t.radius);
                        const dvec3 gd = glm::normalize(g - p.pos);
                        v->set_down(world, p.pos + gd * (p.radius + p.height(gd)), fwd);
                        if (v->trees_inside(veg).empty()) { target = t; placed = true; break; }
                    }
                }
            if (placed) {
                for (int i = 0; i < 30; ++i) sim.step();
                const dvec3 side = glm::normalize(glm::cross(target.up, v->frame().dir_to_world(dvec3(0, 0, -1))));
                // From beside the nose, looking across at the trunk.
                const dvec3 cam_at = target.root + target.up * 4.0 + side * (std::max(bounds.max.x, 4.0) + 10) + v->frame().dir_to_world(dvec3(0, 0, 1)) * 6.0;
                auto at_tree = [=, &world]() {
                    Camera c;
                    c.pos = cam_at;
                    const Body& b = world.nearest(c.pos);
                    c.look_along(target.root + target.up * 3.0 - c.pos, glm::normalize(c.pos - b.pos));
                    return c;
                };
                // Parity: the trees the card drew this frame against the processor's, within 45 m of the camera.
                scene("trees", at_tree, 30, 0, "trees as drawn, against src/vegetation.cpp");
                {
                    const auto gpu_trees = r.trees_drawn();
                    const Camera c = at_tree();
                    const auto cpu_trees = veg.near(c.pos, 60);
                    size_t gpu_n = 0, gpu_matched = 0, cpu_n = 0, cpu_matched = 0;
                    double worst = 0;
                    for (const auto& g : gpu_trees) {
                        if (glm::length(g.root - c.pos) > 45) continue;
                        ++gpu_n;
                        double best = 1e9;
                        const Tree* bt = nullptr;
                        for (const Tree& t : cpu_trees) if (double dd = glm::length(t.root - g.root); dd < best) best = dd, bt = &t;
                        if (bt && best < 0.25 && std::abs(bt->height - g.size) < 0.02 * g.size + 0.01 && int(bt->kind) == int(g.kind)) ++gpu_matched;
                        worst = std::max(worst, best);
                    }
                    const dvec3 fwd = c.forward();
                    for (const Tree& t : cpu_trees) {
                        const dvec3 to = t.root + t.up * (t.height * 0.5) - c.pos;
                        if (glm::length(t.root - c.pos) > 40 || glm::dot(glm::normalize(to), fwd) < std::cos(0.45)) continue;   // well inside the picture
                        ++cpu_n;
                        for (const auto& g : gpu_trees) if (glm::length(g.root - t.root) < 0.25) { ++cpu_matched; break; }
                    }
                    fprintf(out, R"({"ship":"%s","run":"%s","scene":"tree_parity","gpu_trees_near":%zu,"gpu_matched":%zu,"cpu_trees_in_view":%zu,"cpu_matched":%zu,"worst_m":%.3f,"gpu_total":%zu})" "\n",
                            ship.c_str(), name.c_str(), gpu_n, gpu_matched, cpu_n, cpu_matched, worst, gpu_trees.size());
                    printf("  %-22s %zu of %zu drawn trees within 45 m found by the processor (worst %.3f m); %zu of %zu of its trees in view drawn\n", "tree parity", gpu_matched, gpu_n,
                           worst, cpu_matched, cpu_n);
                }
                const size_t felled0 = v->trees.felled;
                if (run.kind == 0) {
                    v->piloted = true, v->helm.throttle = 0.35;
                    int touching = 0;
                    double most = 0;
                    const dvec3 from = v->frame().pos;
                    for (int i = 0; i < 6 * 60; ++i) sim.advance(1 / 60.0), simt += 1 / 60.0, touching = std::max(touching, v->trees.touching), most = std::max(most, v->trees.force_n);
                    snprintf(note, sizeof note, "throttle 35%% towards a %.0f m trunk %.1f m ahead: moved %.2f m, %d touching, %.0f kN at most, %zu felled, %.2f m/s, %zu trees near",
                             target.height, gap, glm::length(v->frame().pos - from), touching, most / 1e3, v->trees.felled - felled0, v->readings(world).speed, v->trees.near);
                    scene("tree_held", at_tree, 30, 1 / 60.0, note);
                    v->helm.throttle = 0;
                } else {
                    v->piloted = true, v->helm.throttle = 0.05;
                    sim.advance(1 / 60.0);
                    v->helm.throttle = 0;
                    v->systems().state_for_flight().motion->vel = v->frame().dir_to_world(dvec3(0, 0, -25));
                    for (int i = 0; i < 3 * 60; ++i) sim.advance(1 / 60.0), simt += 1 / 60.0;
                    snprintf(note, sizeof note, "into the trees at 25 m/s: %zu felled (%s), now %.1f m/s", v->trees.felled - felled0, v->trees.last.c_str(), v->readings(world).speed);
                    scene("tree_felled", at_tree, 30, 1 / 60.0, note);
                }
                v->piloted = false;
            } else {
                fprintf(out, R"({"ship":"%s","run":"%s","scene":"tree_parity","skipped":"no savanna with a tree ahead found"})" "\n", ship.c_str(), name.c_str());
            }
            v->set_down(world, home_ground, home_fwd);   // back on the clear run
            for (int i = 0; i < 60; ++i) sim.step();
            if (helm >= 0) sim.sit_craft(helm);
        }
        // 6. Flight: down the ground and away on wings, or a burn in orbit with the attitude wheels.
        if (helm >= 0) v->piloted = true;
        const double chase = std::max(16.0, glm::length(bounds.size()) * 0.95);
        if (!vacuum) {
            v->helm.throttle = 1;
            double t = 0;
            auto fly = [&]() {
                const auto rd = v->readings(world);
                v->helm.stick = {rd.airspeed > (run.kind == 0 ? 55 : 70) && rd.clearance < 400 ? (run.kind == 0 ? 0.35 : 0.9) : 0.0, 0, 0};
                t += 1 / 60.0;
            };
            for (int i = 0; i < 60 * 70 && (i < 60 * 20 || v->readings(world).clearance < 60); ++i) fly(), sim.advance(1 / 60.0), simt += 1 / 60.0;
            scene("flight", [&]() { fly(); return outside(0.45, 0.12, chase)(); }, 120, 1 / 60.0, "takeoff on the wings, throttle full");
            scene("flight_cockpit", [&]() { fly(); return eyes(); }, 30, 1 / 60.0, "at the helm in climb");
            // Landing: the last eight metres, sinking at 2.5 m/s, onto the gear's springs.
            const craft::ShipFrame f = v->frame();
            const Body& b = world.nearest(f.pos);
            const dvec3 there = stand.pos - up0 * Sim::EYES + glm::cross(stand.forward(), up0) * (length + 30);
            v->helm.throttle = 0, v->helm.stick = dvec3(0);
            v->set_above(world, b.pos + glm::normalize(there - b.pos) * (b.radius + b.height(glm::normalize(there - b.pos))), stand.forward(), 8, 2.5);
            sim.advance(1 / 60.0);
            scene("landing", outside(1.2, 0.08, chase), 150, 1 / 60.0, "touchdown from 8 m at 2.5 m/s");
        } else if (run.kind == 1) {   // the tug: a landing on the moon first
            const Body& b = world.nearest(v->frame().pos);
            const dvec3 there = stand.pos - up0 * Sim::EYES + glm::cross(stand.forward(), up0) * 40.0;
            v->set_above(world, b.pos + glm::normalize(there - b.pos) * (b.radius + b.height(glm::normalize(there - b.pos))), stand.forward(), 8, 1.5);
            sim.advance(1 / 60.0);
            scene("landing", outside(1.2, 0.1, chase), 180, 1 / 60.0, "moon touchdown from 8 m at 1.5 m/s");
        }
        if (vacuum || run.kind == 2) {
            if (!capital) {   // into orbit for the vacuum part
                const craft::ShipFrame f = v->frame();
                v->put_in_orbit(world, f.pos, f.dir_to_world(dvec3(0, 0, -1)), orbit_height(world.nearest(f.pos)));
                sim.advance(1 / 60.0);
            }
            v->helm.throttle = 0.6, v->helm.stick = {0.4, 0, 0};
            scene("burn", outside(0.5, 0.2, chase), 120, 1 / 60.0, "in orbit: main engine at 60%, wheels pitching");
            v->helm.throttle = 0, v->helm.stick = dvec3(0);
            const dvec3 target = [&] {
                const Body& near = world.nearest(v->frame().pos);
                const Body& other = &near == &world.bodies[0] ? world.bodies[1] : world.bodies[0];
                return other.pos + glm::normalize(near.pos - other.pos) * (other.radius + other.high + (other.kind == Kind::Moon ? 30e3 : 150e3));
            }();
            const std::string refused = v->jump(target);
            const double jt0 = simt;
            scene("jump_spool", outside(0.3, 0.1, chase), 300, 1 / 60.0, refused.empty() ? "jump drive spooling" : "jump refused: " + refused);
            std::string arrival;
            double jumped = 0;
            while (refused.empty() && arrival.empty() && jumped < 120) sim.advance(1 / 60.0), simt += 1 / 60.0, jumped += 1 / 60.0, arrival = v->take_arrival();
            snprintf(note, sizeof note, "%s after %.1f s of real time, now over %s", arrival.c_str(), simt - jt0, world.nearest(v->frame().pos).name);
            scene("jump_arrival", outside(2.6, 0.15, chase), 30, 1 / 60.0, note);
            scene("jump_arrival_cockpit", eyes, 30, 1 / 60.0, note);
        }
        // 7. Walkthrough: the camera along the ship's length inside at eye height, then round the outside: streaming,
        // portals and LOD in motion, frame-time tails.
        {
            std::vector<double> wfr, wcpu, wcard;
            std::array<std::vector<double>, Gpu::PASSES> wpass;
            const size_t lat0 = latency.size(), wm0 = missing_frames;
            prev = Clock::now();
            const int frames = capital ? 1800 : 600;
            const double z0 = bounds.max.z - 1, z1 = bounds.min.z + 1;
            std::vector<double> floors;   // eye height over the deck most rooms stand on
            for (const auto& c : d.compartments)
                if (c.walkable && !c.volumes.empty()) floors.push_back(c.volumes[0].min.y);
            const double y = (floors.empty() ? bounds.mid().y : percentile(floors, 50)) + Sim::EYES;
            for (int i = 0; i < frames; ++i) {
                const double s = double(i) / (frames - 1);
                draw(looking(dvec3(0, y, glm::mix(z0, z1, s)), dvec3(0, y, glm::mix(z0, z1, s) - 5))(), 0, wfr, wcpu, wcard, wpass);
            }
            for (int i = 0; i < frames; ++i) {
                const double s = double(i) / (frames - 1);
                draw(outside(6.283 * s, 0.2, glm::mix(length * 3, length * 0.6, s))(), 0, wfr, wcpu, wcard, wpass);
            }
            std::vector<double> lat(latency.begin() + long(lat0), latency.end());
            const auto& a = as.stats;
            fprintf(out,
                    R"({"ship":"%s","run":"%s","scene":"walkthrough","missing_frames":%zu,"frames":%zu,"frame_ms":[%.2f,%.2f,%.2f,%.2f],"cpu_ms":[%.3f,%.3f,%.3f,%.3f],"gpu_ms":[%.3f,%.3f,%.3f,%.3f],"latency_ms":[%.1f,%.1f,%.1f],"woken":%zu,"sets_taken":%zu,"sets_given":%zu,"evicted":%zu,"validation_messages":%d})"
                    "\n",
                    ship.c_str(), name.c_str(), missing_frames - wm0, wfr.size(), percentile(wfr, 50), percentile(wfr, 95), percentile(wfr, 99), percentile(wfr, 100), percentile(wcpu, 50), percentile(wcpu, 95),
                    percentile(wcpu, 99), percentile(wcpu, 100), percentile(wcard, 50), percentile(wcard, 95), percentile(wcard, 99), percentile(wcard, 100), percentile(lat, 50),
                    percentile(lat, 95), percentile(lat, 100), lat.size(), a.sets_taken, a.sets_given, a.evicted, Gpu::complaints - complaints);
            printf("  %-22s %4zu frames; frame %5.2f / %5.2f / %5.2f ms (p50/p99/max), CPU %.2f / %.2f, card %.2f / %.2f; %zu sets taken, %zu given back\n", "walkthrough", wfr.size(),
                   percentile(wfr, 50), percentile(wfr, 99), percentile(wfr, 100), percentile(wcpu, 50), percentile(wcpu, 99), percentile(wcard, 50), percentile(wcard, 99),
                   a.sets_taken, a.sets_given);
        }
        // 8. Streaming under stress: sudden cuts between random places inside and outside (two frames each, the first the
        // cut), then fast passes: down the length inside at 10x walking pace, and past the hull outside at up to 1.2 km/s.
        // Counted: frames in which a required piece (visible, within 30 m) could not be drawn.
        {
            std::mt19937 rng(7);
            std::uniform_real_distribution<double> u(0, 1);
            std::vector<int> walk_rooms;
            for (size_t i = 0; i < d.compartments.size(); ++i)
                if (d.compartments[i].walkable && !d.compartments[i].volumes.empty()) walk_rooms.push_back(int(i));
            auto stress = [&](const char* label, int frames, auto&& view_at) {
                std::vector<double> sfr, scpu, scard;
                std::array<std::vector<double>, Gpu::PASSES> spass;
                const size_t m0 = missing_frames, p0 = missing_pieces;
                worst_missing = 0;
                size_t required = 0;
                prev = Clock::now();
                for (int i = 0; i < frames; ++i) {
                    draw(view_at(i), 0, sfr, scpu, scard, spass);
                    required = std::max(required, cp.frame.required);
                }
                const auto& a = as.stats;
                fprintf(out,
                        R"({"ship":"%s","run":"%s","scene":"%s","frames":%d,"missing_frames":%zu,"missing_piece_frames":%zu,"worst_missing":%zu,"most_required":%zu,"held":%zu,"frame_ms":[%.2f,%.2f,%.2f,%.2f],"cpu_ms":[%.3f,%.3f,%.3f],"gpu_ms":[%.3f,%.3f,%.3f],"resident_mib":%.2f,"sets":%zu,"validation_messages":%d})"
                        "\n",
                        ship.c_str(), name.c_str(), label, frames, missing_frames - m0, missing_pieces - p0, worst_missing, required, cp.frame.held, percentile(sfr, 50), percentile(sfr, 95),
                        percentile(sfr, 99), percentile(sfr, 100), percentile(scpu, 50), percentile(scpu, 99), percentile(scpu, 100), percentile(scard, 50), percentile(scard, 99),
                        percentile(scard, 100), (a.resident + a.retiring) / 1048576.0, a.sets, Gpu::complaints - complaints);
                fflush(out);
                printf("  %-22s %4d frames; %zu with a required piece missing (%zu piece-frames, worst %zu of up to %zu); frame p99 %.2f ms, max %.1f; %zu held\n", label, frames,
                       missing_frames - m0, missing_pieces - p0, worst_missing, required, percentile(sfr, 99), percentile(sfr, 100), cp.frame.held);
            };
            std::vector<Camera> cuts;
            for (int i = 0; i < 200; ++i) {
                if (i % 2 == 0 && !walk_rooms.empty()) {
                    const auto& room = d.compartments[size_t(walk_rooms[size_t(u(rng) * walk_rooms.size()) % walk_rooms.size()])];
                    const craft::Box& vol = room.volumes[size_t(u(rng) * room.volumes.size()) % room.volumes.size()];
                    const dvec3 lo = vol.min + dvec3(0.4, 0, 0.4), hi = vol.max - dvec3(0.4, 0, 0.4);
                    const dvec3 eye(glm::mix(lo.x, hi.x, u(rng)), vol.min.y + std::min(Sim::EYES, vol.size().y - 0.15), glm::mix(lo.z, hi.z, u(rng)));
                    const double yaw = u(rng) * 6.283;
                    cuts.push_back(looking(eye, eye + dvec3(std::sin(yaw), -0.1, -std::cos(yaw)))());
                } else {
                    cuts.push_back(outside(u(rng) * 6.283, 0.05 + u(rng) * 0.6, glm::mix(0.55, 2.5, u(rng)) * std::max(length, 12.0))());
                }
            }
            stress("cuts", int(cuts.size()) * 2, [&](int i) { return cuts[size_t(i / 2)]; });
            const double z0 = bounds.max.z - 1, z1 = bounds.min.z + 1;
            std::vector<double> floors;
            for (const auto& c : d.compartments)
                if (c.walkable && !c.volumes.empty()) floors.push_back(c.volumes[0].min.y);
            const double y = (floors.empty() ? bounds.mid().y : percentile(floors, 50)) + Sim::EYES;
            const int inside_frames = std::max(30, int((z0 - z1) / (15.0 / 60)));   // 15 m/s at 60 frames a second
            stress("fast_inside", inside_frames, [&](int i) {
                const double z = glm::mix(z0, z1, double(i) / (inside_frames - 1));
                return looking(dvec3(0, y, z), dvec3(0, y, z - 5))();
            });
            const double pass_len = std::max(length, 12.0) * 6;
            const int past_frames = 120;   // 6 lengths in two seconds: 1.2 km/s past the capital, 72 m/s past the aircraft
            stress("fast_past", past_frames, [&](int i) {
                const double s = double(i) / (past_frames - 1);
                const dvec3 at(bounds.max.x + std::max(4.0, bounds.size().x * 0.4), bounds.mid().y + 2, bounds.mid().z + (0.5 - s) * pass_len);
                return looking(at, at + dvec3(-0.4, -0.1, -1))();
            });
        }
        const auto& a = as.stats;
        const auto [used, total] = gpu.budget();
        fprintf(out,
                R"({"ship":"%s","run":"%s","summary":true,"missing_frames":%zu,"missing_piece_frames":%zu,"instant_ready":%zu,"assets":%zu,"disk_mib":%.1f,"set_slots":%u,"frames":%zu,"frame_ms":[%.2f,%.2f,%.2f,%.2f],"cpu_ms":[%.3f,%.3f,%.3f],"gpu_ms":[%.3f,%.3f,%.3f],"latency_ms":[%.1f,%.1f,%.1f],"woken":%zu,"peak_resident_mib":%.1f,"peak_device_mib":%.1f,"device_mib_at_start":%.1f,"device_offered_mib":%.0f,"peak_sets":%zu,"texture_sets":%zu,"sets_taken":%zu,"sets_given":%zu,"peak_draws":%zu,"peak_unready_required":%zu,"evicted":%zu,"read_mib":%.1f,"gpu":"%s","size":[%u,%u],"validation_messages":%d})"
                "\n",
                ship.c_str(), name.c_str(), missing_frames, missing_pieces, instant, files, disk / 1048576.0, run.sets, all_frame.size(), percentile(all_frame, 50), percentile(all_frame, 95), percentile(all_frame, 99),
                percentile(all_frame, 100), percentile(all_cpu, 50), percentile(all_cpu, 95), percentile(all_cpu, 99), percentile(all_gpu, 50), percentile(all_gpu, 95),
                percentile(all_gpu, 99), percentile(latency, 50), percentile(latency, 95), percentile(latency, 100), latency.size(), peak_resident / 1048576.0, peak_device / 1048576.0,
                base_used / 1048576.0, offered / 1048576.0, peak_sets, a.texture_sets, a.sets_taken, a.sets_given, peak_draws, peak_unready, a.evicted, a.read / 1048576.0,
                gpu.name.c_str(), gpu.size.width, gpu.size.height, Gpu::complaints - complaints);
        fflush(out);
        printf("  summary: peak %.1f MiB resident, device %.0f MiB (from %.0f), %zu sets at most, %zu draws at most, latency %.0f / %.0f ms (p50/p95); %d validation messages\n",
               peak_resident / 1048576.0, peak_device / 1048576.0, base_used / 1048576.0, peak_sets, peak_draws, percentile(latency, 50), percentile(latency, 95),
               Gpu::complaints - complaints);
        (void)used, (void)total;
    }
    fclose(out);
}

static void asset_stream(const Options& o, const World& world) {
    std::filesystem::create_directories(o.asset_stream);
    FILE* out = fopen((o.asset_stream + "/stream.jsonl").c_str(), "w");
    if (!out) throw std::runtime_error("cannot write in " + o.asset_stream);
    auto record = [&](const char* fmt, auto... args) {
        char line[4096];
        snprintf(line, sizeof line, fmt, args...);
        fprintf(out, "%s\n", line);
        fflush(out);
    };
    // The distinct assets: every family the folder has, then the four benchmarks.
    std::vector<std::string> files;
    for (const char* f : {"family", "family_boulder"})
        for (auto& p : yda_files(o.assets + "/" + f)) files.push_back(p);
    for (const char* n : {"crate_industrial", "drum_fuel", "boulder", "wall_module"})
        if (std::filesystem::exists(o.assets + "/" + n + ".yda")) files.push_back(o.assets + "/" + n + ".yda");
    const auto legacy = yda_files(o.assets + "/legacy-a5");                    // written before content digests
    const auto identity = yda_files(o.asset_stream + "/identity");            // asset/yda/identity.py
    uint64_t disk = 0;
    for (auto& f : files) disk += std::filesystem::file_size(f);
    printf("streaming: %zu distinct assets, %.1f MiB on disk; %zu older files, %zu identity files\n", files.size(), disk / 1048576.0, legacy.size(), identity.size());
    if (files.size() < 257) throw std::runtime_error("asset stream: needs more than 256 distinct assets (asset/yd-asset family ...)");
    const auto spots = places(world);

    struct Run { const char* name; uint64_t budget, vertex, index, heads; double idle, speed; bool back; };
    for (const Run& run : {Run{"roomy", 512ull << 20, 96ull << 20, 48ull << 20, 256ull << 20, 20, 30, false},
                           Run{"tight", 20ull << 20, 12ull << 20, 6ull << 20, 24ull << 20, 2, 30, true}}) {
        for (auto& f : files) {   // from the disk, as far as its own cache lets
            const int fd = open(f.c_str(), O_RDONLY);
            if (fd >= 0) posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED), close(fd);
        }
        Gpu gpu(nullptr, o.size, false, o.validate);
        Renderer r(gpu, world);
        r.hurry();
        Assets& as = r.assets();
        as.budget = run.budget, as.head_budget = run.heads, as.idle_s = run.idle;
        if (!as.limit_arenas(run.vertex, run.index)) throw std::runtime_error("arenas in use before the run");
        const int complaints = Gpu::complaints;
        std::vector<uint32_t> ids;
        for (auto& f : files) ids.push_back(as.add(f));

        // Along the ground from the yard's place: two rows of assets 12 m apart, the camera driving between them.
        Camera c = spots[3].cam;
        const Body& b = world.nearest(c.pos);
        const dvec3 up = glm::normalize(c.pos - b.pos);
        dvec3 front = c.forward() - up * glm::dot(c.forward(), up);
        front = glm::normalize(front);
        const dvec3 right = glm::cross(front, up), start = c.pos;
        auto ground = [&](double x, double z, double lift) {
            const dvec3 d = glm::normalize(start + right * x + front * z - b.pos);
            return b.pos + d * (b.radius + b.height(d) + lift);
        };
        const glm::dquat face = glm::normalize(glm::quat_cast(glm::dmat3(right, up, -front)));
        std::vector<Prop> props;
        for (size_t k = 0; k < ids.size(); ++k) {
            const double z = 20 + 6.0 * double(k), x = (k % 2 ? 1 : -1) * (5.0 + double(k % 5));
            props.push_back({ids[k], uint32_t(k + 1), ground(x, z, -0.02), face * glm::angleAxis(double(k) * 0.9, dvec3(0, 1, 0)), 1});
        }
        const double length = 20 + 6.0 * double(ids.size()) + 40;
        // Frames go at the card's pace; the camera moves by the time that has passed, as in play.
        std::vector<double> frame_ms, cpu_ms, gpu_ms, latency, full;
        std::vector<char> was_ready(ids.size(), 0);
        size_t unready = 0, in_view = 0, peak_sets = 0, peak_open = 0;
        uint64_t peak_resident = 0, peak_heads = 0;
        double peak_frag = 0, along = 0, dir = 1, last_log = 0, t = 0;
        auto prev = Clock::now();
        const auto t0 = prev;
        int shots = 0;
        for (int legs = 0; legs < (run.back ? 2 : 1);) {
            const auto now = Clock::now();
            const double dt = std::min(std::chrono::duration<double>(now - prev).count(), 0.1);
            prev = now;
            t += dt;
            along += dir * run.speed * dt;
            if (along > length || along < 0) {
                ++legs, dir = -dir;
                along = std::clamp(along, 0.0, length);
                if (legs >= (run.back ? 2 : 1)) break;
            }
            Camera v = c;
            v.pos = ground(0, along, 1.7);
            v.look_along(glm::normalize(front * dir - up * 0.12), up);
            Scene s{v};
            s.props = props;
            const double c0 = thread_ms();
            r.draw(s, [](VkCommandBuffer) {});
            cpu_ms.push_back(thread_ms() - c0);
            frame_ms.push_back(dt * 1e3), gpu_ms.push_back(gpu.gpu_ms);
            const auto& a = as.stats;
            // What is near and in front but not drawable yet: what one would see pop in.
            for (size_t k = 0; k < ids.size(); ++k) {
                const double dz = (6.0 * double(k) + 20 - along) * dir;
                const bool ready = as.ready(ids[k]);
                if (dz > 2 && dz < 30) ++in_view, unready += !ready;
                if (ready && !was_ready[k]) {
                    const auto [first, all] = as.latency(ids[k]);
                    latency.push_back(first);
                }
                was_ready[k] = ready;
            }
            peak_sets = std::max(peak_sets, a.sets), peak_open = std::max(peak_open, a.open);
            peak_resident = std::max(peak_resident, a.resident + a.retiring), peak_heads = std::max(peak_heads, a.heads);
            peak_frag = std::max({peak_frag, a.vertex_fragmentation, a.index_fragmentation});
            if (a.resident + a.retiring > as.budget + (8ull << 20) && std::string(run.name) == "tight")
                fprintf(stderr, "  over budget: %.1f MiB resident, %.1f retiring\n", a.resident / 1048576.0, a.retiring / 1048576.0);
            if (t - last_log >= 0.5) {
                last_log = t;
                const auto [used, offered] = gpu.budget();
                record(R"({"run":"%s","t":%.2f,"along_m":%.1f,"resident_mib":%.2f,"retiring_mib":%.2f,"wanted_mib":%.2f,"sets":%zu,"texture_sets":%zu,"open":%zu,"dormant":%zu,"heads_mib":%.2f,"reading":%zu,"read_mib":%.1f,"shrinks":%zu,"evicted":%zu,"restores":%zu,"moves":%zu,"vfrag":%.3f,"ifrag":%.3f,"cpu_ms":%.3f,"gpu_ms":%.3f,"device_mib":%.1f,"casters":%zu,"casters_unseen":%zu})",
                       run.name, t, along, a.resident / 1048576.0, a.retiring / 1048576.0, a.wanted / 1048576.0, a.sets, a.texture_sets, a.open, a.dormant, a.heads / 1048576.0,
                       a.reading, a.read / 1048576.0, a.shrinks, a.evicted, a.restores, a.moves, a.vertex_fragmentation, a.index_fragmentation, cpu_ms.back(), gpu.gpu_ms, used / 1048576.0, a.casters, a.casters_unseen);
            }
            if (shots < 2 && along > length * (shots + 1) / 3) {
                std::vector<uint8_t> rgba;
                gpu.read_back(rgba);
                save_png(o.asset_stream + "/" + run.name + "_" + std::to_string(shots++) + ".png", gpu.size, rgba);
            }
        }
        const auto& a = as.stats;
        const double seconds = std::chrono::duration<double>(Clock::now() - t0).count();
        const auto [used, offered] = gpu.budget();
        record(R"({"run":"%s","summary":true,"assets":%zu,"seconds":%.1f,"frames":%zu,"texture_sets":%zu,"sets_taken":%zu,"sets_given":%zu,"peak_sets":%zu,"shrinks":%zu,"evicted":%zu,"restores":%zu,"moves":%zu,"moved_mib":%.2f,"deferred":%zu,"mismatched":%zu,"refused":%zu,"peak_open":%zu,"dormant":%zu,"peak_heads_mib":%.1f,"peak_resident_mib":%.1f,"budget_mib":%.0f,"peak_fragmentation":%.3f,"read_mib":%.1f,"disk_mib":%.1f,"latency_ms_p50":%.1f,"latency_ms_p95":%.1f,"latency_ms_max":%.1f,"woken":%zu,"unready_share":%.4f,"frame_ms_p50":%.2f,"frame_ms_p99":%.2f,"cpu_ms_p50":%.3f,"cpu_ms_p99":%.3f,"gpu_ms_p50":%.3f,"gpu_ms_p99":%.3f,"device_mib":%.1f,"validation_messages":%d})",
               run.name, ids.size(), seconds, frame_ms.size(), a.texture_sets, a.sets_taken, a.sets_given, peak_sets, a.shrinks, a.evicted, a.restores, a.moves, a.moved / 1048576.0,
               a.deferred, a.mismatched, a.refused, peak_open, a.dormant, peak_heads / 1048576.0, peak_resident / 1048576.0, as.budget / 1048576.0, peak_frag, a.read / 1048576.0, disk / 1048576.0,
               percentile(latency, 50), percentile(latency, 95), percentile(latency, 100), latency.size(), in_view ? double(unready) / double(in_view) : 0.0,
               percentile(frame_ms, 50), percentile(frame_ms, 99), percentile(cpu_ms, 50), percentile(cpu_ms, 99), percentile(gpu_ms, 50), percentile(gpu_ms, 99),
               used / 1048576.0, Gpu::complaints - complaints);
        printf("  %-6s %zu assets, %zu texture sets through %zu slots (%zu taken, %zu given back, at most %zu at once); %.0f s, %zu frames\n", run.name, ids.size(),
               a.texture_sets, size_t(256), a.sets_taken, a.sets_given, peak_sets, seconds, frame_ms.size());
        printf("         budget %.0f MiB, peak %.1f MiB; %zu shrinks, %zu groups evicted, %zu restored, %zu moves (%.1f MiB), fragmentation at most %.2f; %zu let go, at most %zu open\n",
               as.budget / 1048576.0, peak_resident / 1048576.0, a.shrinks, a.evicted, a.restores, a.moves, a.moved / 1048576.0, peak_frag, a.dormant, peak_open);
        printf("         drawable %.0f / %.0f / %.0f ms after being asked (p50/p95/max, %zu times), %.2f%% of near assets not yet drawn; frame %.1f / %.1f ms, CPU %.2f / %.2f, card %.2f / %.2f (p50/p99); %d validation messages\n",
               percentile(latency, 50), percentile(latency, 95), percentile(latency, 100), latency.size(), in_view ? 100.0 * double(unready) / double(in_view) : 0.0,
               percentile(frame_ms, 50), percentile(frame_ms, 99), percentile(cpu_ms, 50), percentile(cpu_ms, 99), percentile(gpu_ms, 50), percentile(gpu_ms, 99), Gpu::complaints - complaints);

        // Identity and older files, in the roomy run: each pair is drawn side by side until all is read.
        if (std::string(run.name) == "roomy" && (!identity.empty() || !legacy.empty())) {
            std::vector<uint32_t> extra;
            for (auto& f : identity) extra.push_back(as.add(f));
            for (auto& f : legacy) extra.push_back(as.add(f));
            // The identity files are named after their source: <source>_same, _finer, _damaged.
            std::string source = identity.empty() ? "drum_fuel" : std::filesystem::path(identity[0]).stem().string();
            source = source.substr(0, source.rfind('_'));
            std::string src_path = o.assets + "/" + source + ".yda";
            for (const char* f : {"family", "family_boulder"})
                if (std::filesystem::exists(o.assets + "/" + f + "/" + source + ".yda")) src_path = o.assets + "/" + f + "/" + source + ".yda";
            const uint32_t src = as.add(src_path);
            Camera v = c;
            v.pos = ground(0, -10, 1.7);
            v.look_along(glm::normalize(front - up * 0.2), up);
            Scene s{v};
            s.props.push_back({src, 90000, ground(0, -8, -0.02), face, 1});
            for (size_t k = 0; k < extra.size(); ++k) s.props.push_back({extra[k], uint32_t(90001 + k), ground(-2.0 + double(k % 5), -7.0 + double(k / 5), -0.02), face, 1});
            for (int i = 0; i < 600; ++i) r.draw(s, [](VkCommandBuffer) {});
            // Then close to each, so that it wants every group, its finest included.
            for (size_t k = 0; k < extra.size(); ++k) {
                const dvec3 at = s.props[k + 1].pos;
                Scene near = s;
                near.cam.pos = at - front * 0.9 + up * 0.6;
                near.cam.look_along(glm::normalize(at + up * 0.3 - near.cam.pos), up);
                for (int i = 0; i < 240; ++i) r.draw(near, [](VkCommandBuffer) {});
            }
            for (size_t k = 0; k < extra.size(); ++k) {
                const std::string name = std::filesystem::path(k < identity.size() ? identity[k] : legacy[k - identity.size()]).stem().string();
                const auto* f = as.facts(extra[k]);
                record(R"({"identity":"%s","older":%d,"ready":%d,"groups":%u,"shares_with_source":%d,"content":%d,"error":"%s"})", name.c_str(), int(k >= identity.size()),
                       int(as.ready(extra[k])), as.resident(extra[k]), int(as.shares_textures(src, extra[k])), int(f && f->content), as.error(extra[k]).c_str());
                printf("  %-26s %s, %u groups, %s%s%s\n", name.c_str(), as.ready(extra[k]) ? "drawn" : "not drawn", as.resident(extra[k]),
                       !as.error(extra[k]).empty() ? "refused" : as.shares_textures(src, extra[k]) ? "shares its source's set" : "a set of its own", as.error(extra[k]).empty() ? "" : ": ", as.error(extra[k]).c_str());
            }
        }
    }
    fclose(out);
}

// Flies from space to the ground at 60 steps a second and says how well it kept up.
static void descent(const Options& o, const World& world) {
    std::filesystem::create_directories(o.descent);
    Gpu gpu(nullptr, o.size, false, o.validate);
    Renderer r(gpu, world);
    const Body& b = world.bodies[0];
    const dvec3 sun = glm::normalize(-b.pos), side = glm::normalize(glm::cross(sun, dvec3(0, 1, 0)));
    Camera c = camera_at(b, sun * 0.5 + side, 3e6, sun, 0);
    c.look_along(b.pos - c.pos, dvec3(0, 1, 0));
    for (int i = 0; i < 60; ++i) r.draw({c, {}, nullptr}, [](VkCommandBuffer) {});

    const int frames = 60 * 22;
    const double dt = 1 / 60.0;
    std::vector<double> cpu, card;
    size_t worst_missing = 0;
    int waiting = 0;
    auto next = Clock::now();
    for (int i = 0; i < frames; ++i) {
        // Down, then pulling up until the horizon is ahead.
        const double alt = b.altitude(c.pos);
        const dvec3 up = glm::normalize(c.pos - b.pos), ahead = glm::normalize(sun - up * glm::dot(sun, up));
        const double tilt = glm::smoothstep(std::log(3e6), std::log(300.0), std::log(std::max(alt, 1.0)));
        const double down = glm::mix(1.5, 0.12, tilt);
        c.look_along(ahead * std::cos(down) - up * std::sin(down), up);
        Camera::Input in;
        const dvec3 want = glm::normalize(ahead * 0.35 - up);
        in.move = alt > 30 ? glm::inverse(c.rot) * want : glm::inverse(c.rot) * ahead;
        c.step(world, in, dt);
        const auto t0 = Clock::now();
        r.draw({c, {}, nullptr}, [](VkCommandBuffer) {});
        cpu.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
        card.push_back(gpu.gpu_ms);
        worst_missing = std::max(worst_missing, r.stats.missing);
        waiting += r.stats.missing > 0;
        if (i % 120 == 0) {
            std::vector<uint8_t> rgba;
            gpu.read_back(rgba);
            char name[64];
            snprintf(name, sizeof name, "/descent_%02d.png", i / 120);
            save_png(o.descent + name, gpu.size, rgba);
            printf("%5.1f s  %10.0f m up, %4zu patches, %3zu awaited\n", i * dt, b.altitude(c.pos), r.stats.patches, r.stats.missing);
            next = Clock::now();
        }
        next += std::chrono::microseconds(16667);   // as a 60 Hz screen would
        std::this_thread::sleep_until(next);
    }
    std::sort(cpu.begin(), cpu.end());
    std::sort(card.begin(), card.end());
    auto at = [](auto& v, double q) { return v[size_t(double(v.size() - 1) * q)]; };
    printf("processor ms: middle %.2f, 99%% %.2f, worst %.2f\n", at(cpu, 0.5), at(cpu, 0.99), cpu.back());
    printf("card ms:      middle %.2f, 99%% %.2f, worst %.2f\n", at(card, 0.5), at(card, 0.99), card.back());
    printf("frames that waited for finer ground: %d of %d, most patches awaited %zu\n", waiting, frames, worst_missing);
}

static std::string metres(double m) {
    char s[48];
    if (m < 10e3)
        snprintf(s, sizeof s, "%.1f m", m);
    else if (m < 1e7)
        snprintf(s, sizeof s, "%.1f km", m / 1e3);
    else
        snprintf(s, sizeof s, "%.0f km", m / 1e3);
    return s;
}

// What a pilot needs to know, drawn over the picture.
static void flight_display(const World& world, Sim& sim, const Camera& cam, const glm::dvec2& stick, bool outside) {
    const ShipState h = sim.ship();
    const ship::Computer& pc = sim.computer();
    const Body& b = world.nearest(h.pos);
    const dvec3 up = glm::normalize(h.pos - b.pos);
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImDrawList* d = ImGui::GetForegroundDrawList();
    const ImU32 on = IM_COL32(150, 240, 255, 255), dim = IM_COL32(150, 240, 255, 150), bad = IM_COL32(255, 120, 70, 255);
    const float x = size.x / 2, y = size.y / 2;
    // Where a direction of the world is on the screen.
    auto spot = [&](const dvec3& dir, ImVec2& out) {
        const dvec3 v = glm::conjugate(cam.rot) * dir;
        if (v.z > -0.05) return false;
        const double f = y / std::tan(cam.fov / 2);
        out = {float(x + v.x / -v.z * f), float(y - v.y / -v.z * f)};
        return true;
    };
    ImVec2 p;
    const double speed = glm::length(h.vel);
    if (speed > 2 && spot(h.vel / speed, p)) {   // the way it really goes
        d->AddCircle(p, 8, on, 0, 1.5f);
        d->AddLine({p.x - 16, p.y}, {p.x - 8, p.y}, on, 1.5f);
        d->AddLine({p.x + 8, p.y}, {p.x + 16, p.y}, on, 1.5f);
        d->AddLine({p.x, p.y - 8}, {p.x, p.y - 14}, on, 1.5f);
    }
    if (!outside) {
        const dvec3 nose = h.rot * dvec3(0, 0, -1);
        if (spot(nose, p)) {
            d->AddLine({p.x - 6, p.y}, {p.x + 6, p.y}, on);
            d->AddLine({p.x, p.y - 6}, {p.x, p.y + 6}, on);
        }
        // The horizon, every ten degrees a line.
        dvec3 flat = nose - up * glm::dot(nose, up);
        if (glm::length(flat) > 0.05) {
            flat = glm::normalize(flat);
            const dvec3 side = glm::cross(flat, up);
            for (int deg = -60; deg <= 60; deg += 10) {
                const dvec3 at = flat * std::cos(glm::radians(double(deg))) + up * std::sin(glm::radians(double(deg)));
                const double wide = deg ? 0.07 : 0.22;
                ImVec2 l, r;
                if (glm::dot(at, nose) > 0.93 && spot(at - side * wide, l) && spot(at + side * wide, r)) d->AddLine(l, r, deg ? dim : on, 1);
            }
        }
        d->AddCircle({x, y}, 70, dim);
        d->AddCircleFilled({x + float(stick.x) * 70, y + float(stick.y) * 70}, 4, on);
    }
    char s[400];
    auto line = [&](float px, float& py, ImU32 c, const char* text) {
        const ImVec2 wide = ImGui::CalcTextSize(text);
        d->AddRectFilled({px - 6, py - 2}, {px + wide.x + 6, py + wide.y + 1}, IM_COL32(0, 10, 16, 150));
        d->AddText({px, py}, c, text);
        py += ImGui::GetTextLineHeight() + 3;
    };
    const double weight = h.mass * glm::length(world.gravity(h.pos)), lift = pc.most_up();
    float py = y - 60;
    snprintf(s, sizeof s, "%.0f m/s   of %.0f", speed, pc.limit);
    line(x - 330, py, on, s);
    snprintf(s, sizeof s, "up %+.1f m/s", glm::dot(h.vel, up));
    line(x - 330, py, on, s);
    snprintf(s, sizeof s, "air %.3f kg/m3", world.air(h.pos));
    line(x - 330, py, on, s);
    py = y - 60;
    line(x + 220, py, on, (metres(std::max(h.height, 0.0)) + " high").c_str());
    snprintf(s, sizeof s, "%.1f t, can lift %.1f t", h.mass / 1000, lift / std::max(weight, 1.0) * h.mass / 1000);
    line(x + 220, py, lift < weight ? bad : on, s);
    snprintf(s, sizeof s, "carried: jets %.0f%%, wings %.0f%%", 100 * h.jet_lift / std::max(weight, 1.0), 100 * h.air_lift / std::max(weight, 1.0));
    line(x + 220, py, on, s);
    py = size.y - 92;
    const bool broken = std::any_of(pc.jets.begin(), pc.jets.end(), [](auto& j) { return j.works <= 0; });
    snprintf(s, sizeof s, "engines %s    assist %s    legs %s%s    ramp %s%s", pc.engines ? (pc.resting ? "idle" : "on") : "OFF", pc.assist ? "on" : "OFF",
             h.gear > 0.99 ? "out" : h.gear < 0.01 ? "in" : "moving", h.legs ? ", on the ground" : "", h.ramp_wanted ? "OPEN" : "shut", broken ? "    THRUSTER DEAD" : "");
    line(x - ImGui::CalcTextSize(s).x / 2, py, !pc.engines || !pc.assist || broken ? bad : on, s);
    const char* keys = "W S A D Space Ctrl: push    mouse: turn    Q E: roll    wheel: speed    X: stand up    I: engines    C: assist    G: legs    O: ramp    T: outside    Alt: look round    K: break a thruster";
    line(x - ImGui::CalcTextSize(keys).x / 2, py, dim, keys);
}

struct Window {   // goes last, after everything that draws into it
    SDL_Window* window = nullptr;
    ~Window() {
        if (window) SDL_DestroyWindow(window);
        SDL_Quit();
    }
};

static void play(const Options& o, World& world) {
    Window w;
    if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
    w.window = SDL_CreateWindow("YD", int(o.size.width), int(o.size.height), SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!w.window) throw std::runtime_error(SDL_GetError());
    Gpu gpu(w.window, o.size, o.vsync, o.validate);
    Renderer r(gpu, world);

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui_ImplSDL3_InitForVulkan(w.window);
    ImGui_ImplVulkan_InitInfo ii{};
    ii.ApiVersion = VK_API_VERSION_1_3;
    ii.Instance = gpu.instance;
    ii.PhysicalDevice = gpu.physical;
    ii.Device = gpu.device;
    ii.QueueFamily = gpu.family;
    ii.Queue = gpu.queue;
    ii.DescriptorPoolSize = 16;
    ii.MinImageCount = 2;
    ii.ImageCount = std::max(gpu.image_count, 2u);
    ii.UseDynamicRendering = true;
    ii.MinAllocationSize = 1024 * 1024;
    const VkFormat format = gpu.format;
    ii.PipelineInfoMain.PipelineRenderingCreateInfo = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ii.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    ii.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &format;
    ii.CheckVkResultFn = [](VkResult e) { vk_check(e, "Dear ImGui"); };
    ImGui_ImplVulkan_Init(&ii);

    const auto spots = places(world);
    const auto sites = build_sites(world, spots);
    Camera cam = spots[0].cam;
    Sim sim(world);
    Yard yard(r.assets(), o.assets);
    if (!yard.missing.empty()) fprintf(stderr, "asset yard: %s\n", yard.missing.c_str());
    CraftPlay craft_play;                    // the SDK benchmark ships (info panel), beside the legacy craft
    craft_play.ships = std::string(YD_CRAFT) + "/ships";
    craft_play.dressings = o.assets + "/craft";
    glm::dvec2 stick{0}, round{0.35, 0.2};   // the pilot's stick; the view from outside
    bool outside = false;                    // sees ship or person from behind
    Figure figure;
    Pose shown;
    bool circling = false;                   // on foot, Alt looks at the person from all sides
    glm::dvec2 circle{0, 0.1};
    char* folder = SDL_GetPrefPath(nullptr, "yd");
    Residents residents(world, spots, folder ? folder : "");
    Menu menu(world, std::string(folder ? folder : "") + "places.txt");
    const std::string person_file = std::string(folder ? folder : "") + "person.txt";
    craft_play.saves = folder ? std::string(folder) + "craft" : "";   // files of their own; no older save is touched
    Ecology ecology(world.bodies.front().radius);
    ecology.weather.emplace(world.bodies.front());
    Vegetation vegetation(world, &ecology, &sites);   // trees the SDK ships hit; a felled one stays in the ecology
    craft_play.vegetation = &vegetation;
    const std::string regional = folder ? std::string(folder) + "ecology.txt" : "";
    bool solar_trial = false;
    bool writable = !regional.empty();
    if (writable && std::filesystem::exists(regional)) {
        std::ifstream input(regional);
        writable = input && ecology.load(input);
        if (!writable) fprintf(stderr, "Preserving unreadable archive %s\n", regional.c_str());
    }
    ecology.civilisation.found(*ecology.weather,spots[6].cam.pos-world.bodies.front().pos);
    auto save_ecology = [&] {
        if (!writable || ecology.empty()) return;
        const auto temp = regional + ".tmp";
        std::ofstream out(temp);
        ecology.save(out);
        out.close();
        std::error_code ec;
        if (out) std::filesystem::rename(temp,regional,ec);
        if (!out || ec) fprintf(stderr,"Cannot save %s\n",regional.c_str());
    };
    auto sync_dispatch = [&] {
        if (residents.pumpDelivered() && ecology.apply({ecology.sequence()+1,ecology.clock.elapsed_us/3600000000ULL,
            Ecology::Action::PumpDelivered,spots[6].cam.pos-world.bodies.front().pos}))
            save_ecology();
    };
    sync_dispatch();
    auto& planet = world.bodies.front();
    planet.scars = ecology.scars();
    Aftermath aftermath;
    bool tracks = true;
    dvec3 lastTrack{};
    const char* eventStatus = "";
    auto event = [&](Ecology::Action kind,dvec3 local) {
        if (!writable) return false;
        if (!ecology.apply({ecology.sequence()+1,ecology.weather->hour,kind,local})) {
            if (kind==Ecology::Action::Conflict || kind==Ecology::Action::Crash)
                eventStatus="Impact declined. Check settlement occupancy and scar capacity.";
            return false;
        }
        if (kind!=Ecology::Action::Path) eventStatus="";
        if (kind!=Ecology::Action::Path) save_ecology();
        return true;
    };
    SDL_free(folder);
    if (std::ifstream f{person_file}; f) figure.look = Look::read({std::istreambuf_iterator<char>(f), {}}, figure.look);
    Look kept = figure.look, previous = kept;
    bool save_failed = false;
    double retry_at = 0;
    std::string reply;
    double reply_until = 0;
    bool gun = false, turning = false, was_open = false;
    double kick = 0, drawn = 0, veil = 0, veiled = 0, time = 0;
    auto land = [&] { sim.enter(cam.pos - glm::normalize(-world.gravity(cam.pos)) * Sim::EYES, cam.forward()); };
    bool run = true, held = false, info = true;
    auto hold = [&](bool on) {
        held = on;
        SDL_SetWindowRelativeMouseMode(w.window, on);
    };
    auto last = Clock::now();
    double smooth = 1 / 60.0;
    while (run) {
        Camera::Input in;
        Walk walk;
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            ImGui_ImplSDL3_ProcessEvent(&e);
            if (menu.open) {       // all keys belong to it
                if (e.type == SDL_EVENT_QUIT) run = false;
                if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && (e.key.scancode == SDL_SCANCODE_ESCAPE || (e.key.scancode == SDL_SCANCODE_M && !ImGui::GetIO().WantTextInput))) {
                    menu.open = false;
                    hold(true);
                }
                continue;
            }
            switch (e.type) {
            case SDL_EVENT_QUIT: run = false; break;
            case SDL_EVENT_WINDOW_FOCUS_LOST: hold(false); break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (held && sim.present() && sim.person().seated) {
                    if (sim.in_craft() && (e.button.button == SDL_BUTTON_LEFT || e.button.button == SDL_BUTTON_RIGHT))
                        craft_play.click(sim, e.button.button == SDL_BUTTON_RIGHT, time);
                    break;
                }
                if (held && sim.present() && (gun || sim.held().id)) {
                    // Hands throw with the left button; the gun holds with it and throws with the right one.
                    const bool left = e.button.button == SDL_BUTTON_LEFT, right = e.button.button == SDL_BUTTON_RIGHT;
                    if ((gun && right) || (!gun && left)) {
                        sim.fling(gun ? GUN : HANDS);
                        kick = 1;
                    } else if (!left && !right) {
                    } else if (sim.held().id) {
                        sim.let_go();
                    } else if (gun) {
                        sim.grab(GUN);
                    }
                    break;
                }
                if (held)
                    hurl(sim, cam, e.button.button == SDL_BUTTON_RIGHT ? Thing::Box : Thing::Ball, 14);
                else if (!ImGui::GetIO().WantCaptureMouse)
                    hold(true);
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (held) in.look += glm::dvec2(e.motion.xrel, e.motion.yrel) * 0.0018;
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (sim.present() && sim.person().seated && !sim.in_craft()) {
                    sim.computer().limit = std::clamp(sim.computer().limit * std::pow(1.2, e.wheel.y), 5.0, 8000.0);
                    break;
                }
                if (sim.present()) sim.reach_out(e.wheel.y * 0.6);
                else cam.speed_scale = std::clamp(cam.speed_scale * std::pow(1.2, e.wheel.y), 0.05, 20.0);
                break;
            case SDL_EVENT_KEY_DOWN:
                if (e.key.repeat) break;
                if (sim.craft() && !ImGui::GetIO().WantTextInput) {
                    double slept = 0;
                    if (craft_play.key(sim, world, e.key.scancode, outside, time, slept)) {
                        if (slept > 0) ecology.advance(uint64_t(slept * 1e6), 128);   // sleep and work: the world's clock goes on too
                        break;
                    }
                }
                if (e.key.scancode == SDL_SCANCODE_V && sim.present()) {
                    if (const auto* who = residents.facing(sim.person())) {
                        reply = who->role + "  /  " + residents.talk(*who);
                        sync_dispatch();
                        reply_until = time + 6;
                    }
                    break;
                }
                if (e.key.scancode == SDL_SCANCODE_ESCAPE) {
                    if (held) hold(false);
                    else run = false;
                }
                if (e.key.scancode == SDL_SCANCODE_M) {
                    menu.show(sim, cam);
                    hold(false);
                    break;
                }
                if (e.key.scancode == SDL_SCANCODE_J && sim.present() && sim.person().aboard && !sim.in_craft()) {
                    right_ship(sim, world);
                    break;
                }
                if (sim.present() && sim.person().seated && !sim.in_craft()) {
                    ship::Computer& pc = sim.computer();
                    bool taken = true;
                    switch (e.key.scancode) {
                    case SDL_SCANCODE_X: sim.stand_up(); break;
                    case SDL_SCANCODE_C: pc.assist = !pc.assist; break;
                    case SDL_SCANCODE_I: pc.engines = !pc.engines; break;
                    case SDL_SCANCODE_G: pc.gear_down = !pc.gear_down; break;
                    case SDL_SCANCODE_O: sim.toggle_ramp(); break;
                    case SDL_SCANCODE_T: outside = !outside, round = {0.35, 0.2}; break;
                    case SDL_SCANCODE_K:   // the first lift thruster dies, or lives again
                        for (auto& j : pc.jets)
                            if (j.push.y > 0.5) {
                                j.works = j.works > 0 ? 0 : 1;
                                break;
                            }
                        break;
                    case SDL_SCANCODE_F: case SDL_SCANCODE_B: case SDL_SCANCODE_J: case SDL_SCANCODE_E: case SDL_SCANCODE_SPACE: break;
                    default: taken = false;
                    }
                    if (taken) break;
                }
                if (e.key.scancode == SDL_SCANCODE_E && sim.present()) {
                    if (sim.held().id) {
                        sim.let_go();
                    } else if (const Target t = sim.aim(HANDS); t.id && t.weight < HANDS.force) {
                        gun = false;
                        sim.grab(HANDS);
                    } else {
                        sim.use();
                        stick = {0, 0};
                        outside = false;
                    }
                }
                if (e.key.scancode == SDL_SCANCODE_T && sim.present()) outside = !outside;
                if (e.key.scancode == SDL_SCANCODE_G && sim.present()) {
                    gun = !gun;
                    sim.let_go();
                }
                if (e.key.scancode == SDL_SCANCODE_J && !(sim.present() && sim.person().aboard)) call_at_site(sim, world, cam, local_site(sites, cam.pos));
                if (e.key.scancode == SDL_SCANCODE_F) {
                    if (sim.present()) sim.leave();
                    else land();
                }
                if (e.key.scancode == SDL_SCANCODE_SPACE) walk.jump = true;
                if (e.key.scancode == SDL_SCANCODE_B) pile(sim, world, cam, 8);
                if (e.key.scancode == SDL_SCANCODE_C) sim.clear();
                if (e.key.scancode == SDL_SCANCODE_F1) info = !info;
                if (e.key.scancode == SDL_SCANCODE_F2) r.overlay = (r.overlay + 1) % 4;
                if (e.key.scancode == SDL_SCANCODE_F7) {
                    if (yard.kinds.empty() || !sim.present()) {
                        reply = yard.kinds.empty() ? "No benchmark assets: cmake --build build --target assets" : "Stand on the ground to lay out the asset yard";
                        reply_until = time + 4;
                    } else {
                        yard.place(sim, world, cam, 3);
                    }
                }
                if (e.key.scancode == SDL_SCANCODE_F8) r.assets().mode = (r.assets().mode + 1) % (Assets::MODES - 1);   // the preview's light is for comparisons only
                if (e.key.scancode == SDL_SCANCODE_F11) SDL_SetWindowFullscreen(w.window, !(SDL_GetWindowFlags(w.window) & SDL_WINDOW_FULLSCREEN));
                if (e.key.scancode >= SDL_SCANCODE_1 && e.key.scancode < SDL_SCANCODE_1 + std::min(10, int(spots.size()))) {
                    const double scale = cam.speed_scale;
                    cam = spots[e.key.scancode - SDL_SCANCODE_1].cam;
                    cam.speed_scale = scale;
                    // On one's feet in the places to stand, flying in the others.
                    sim.leave();
                    if (spots[size_t(e.key.scancode - SDL_SCANCODE_1)].stand) {
                        land();
                        call_at_site(sim, world, cam, local_site(sites, cam.pos));
                    }
                }
                break;
            default: break;
            }
        }
        const auto now = Clock::now();
        const double dt = std::min(std::chrono::duration<double>(now - last).count(), 0.1);
        last = now;
        smooth += (dt - smooth) * 0.05;

        static const bool none[SDL_SCANCODE_COUNT] = {};
        const bool* k = menu.open ? none : SDL_GetKeyboardState(nullptr);
        const uint64_t before_us = uint64_t(time * 1e6);
        time += dt;
        ecology.advance(uint64_t(time * 1e6) - before_us, 128);
        if (planet.scars != ecology.scars()) vegetation.forget();   // new scars: trees found again where they lie
        planet.scars = ecology.scars();
        kick *= std::exp(-dt * 9);
        auto axis = [&](SDL_Scancode plus, SDL_Scancode minus) { return double(k[plus]) - double(k[minus]); };
        in.move = {axis(SDL_SCANCODE_D, SDL_SCANCODE_A), axis(SDL_SCANCODE_SPACE, SDL_SCANCODE_LCTRL), axis(SDL_SCANCODE_S, SDL_SCANCODE_W)};
        in.roll = axis(SDL_SCANCODE_E, SDL_SCANCODE_Q);
        in.fast = k[SDL_SCANCODE_LSHIFT];
        const bool craft_seated = sim.present() && sim.in_craft() && sim.person().seated, craft_helm = craft_play.at_helm(sim);
        const bool flying = sim.present() && sim.person().seated && !sim.in_craft();
        circling = false;
        if (craft_seated) {
            if (k[SDL_SCANCODE_LALT] || (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_MMASK) || !craft_helm) {
                if (outside) craft_play.round = {craft_play.round.x + in.look.x, glm::clamp(craft_play.round.y + in.look.y, -1.4, 1.4)};
                else walk.look = in.look;
                sim.want(walk);
            } else {
                stick += in.look * 1.1;
                if (glm::length(stick) > 1) stick = glm::normalize(stick);
            }
            craft_play.helm(sim, k, stick, dt);
        } else if (flying) {
            if (k[SDL_SCANCODE_LALT] || (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_MMASK)) {
                if (outside) round = {round.x + in.look.x, glm::clamp(round.y + in.look.y, -1.4, 1.4)};
                else walk.look = in.look;
                sim.want(walk);
            } else {
                // The mouse holds a stick that stays where it is put.
                stick += in.look * 1.1;
                if (glm::length(stick) > 1) stick = glm::normalize(stick);
            }
            const double off = glm::length(stick), use = off > 0.06 ? std::pow((off - 0.06) / 0.94, 1.5) / off : 0;
            sim.fly({.move = in.move, .turn = {-stick.y * use, stick.x * use, in.roll}});
        } else if (sim.present()) {
            walk.move = {in.move.x, -in.move.z};
            turning = k[SDL_SCANCODE_R] && sim.held().id;
            circling = k[SDL_SCANCODE_LALT];
            if (circling) circle = {circle.x + in.look.x, glm::clamp(circle.y + in.look.y, -1.2, 1.4)};
            else circle = {0, 0.1};
            if (circling) {
            } else if (turning) sim.turn_held(in.look * 1.5);   // R turns the thing instead of the head
            else walk.look = in.look;
            walk.run = in.fast;
            sim.want(walk);
        } else {
            cam.step(world, in, dt);
        }
        const Site* site = local_site(sites, cam.pos);
        const auto actors = residents.update(cam.pos, time, dt);
        static const std::vector<Thing> empty_site;
        aftermath.update(planet,site,cam.pos);
        if (sim.present()) sim.surroundings(aftermath.parts, residents.bodies());
        else sim.surroundings(empty_site, {});
        sim.advance(dt);
        if (auto crash = sim.take_crash()) event(Ecology::Action::Crash,*crash-planet.pos);
        Person me;
        if (sim.present()) {
            me = sim.person();
            cam.pos = me.eyes;
            cam.rot = me.rot;
            cam.vel = me.vel;
        }
        if (tracks && writable && sim.present() && glm::length(me.going)>.5 && me.on_ground && !me.aboard && glm::length(me.feet-lastTrack)>1.25 &&
            &world.nearest(me.feet)==&planet && std::abs(planet.altitude(me.feet))<.4) {
            if (auto delta=me.feet-lastTrack; glm::length(delta)<6.) {
                for (double s=1.25;s<glm::length(delta)-1.;s+=1.25)
                    event(Ecology::Action::Path,lastTrack+glm::normalize(delta)*s-planet.pos);
            }
            event(Ecology::Action::Path,me.feet-planet.pos);
            lastTrack=me.feet;
        }
        Camera view = cam;         // what one sees with; cam stays in the eyes
        if (sim.present()) {
            if (circling) view = around(sim, me, circle);
            else if (outside && !flying) view = behind(sim, me);
            if (craft_seated && outside) view = craft_play.chase(sim, world);
            if (flying && outside) {
                const ShipState h = sim.ship();
                const glm::dquat q = h.rot * glm::angleAxis(-round.x, dvec3(0, 1, 0)) * glm::angleAxis(-round.y, dvec3(1, 0, 0));
                view.pos = h.pos + h.rot * dvec3(0, 1.2, 0) + q * dvec3(0, 0, 22);
                const double under = world.nearest(view.pos).altitude(view.pos);
                if (under < 1) view.pos += me.up * (1 - under);
                view.rot = q;
            }
        }

        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        if (info) {
            const Body& b = world.nearest(cam.pos);
            ImGui::SetNextWindowPos({12, 12});
            ImGui::SetNextWindowBgAlpha(0.45f);
            ImGui::SetNextWindowSizeConstraints({0, 0}, {ImGui::GetIO().DisplaySize.x - 24, ImGui::GetIO().DisplaySize.y - 24});
            ImGui::Begin("info", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
            ImGui::Text("%s, %s above the ground", b.name, metres(b.altitude(cam.pos)).c_str());
            ImGui::Text("speed %s/s", metres(glm::length(cam.vel)).c_str());
            const double felt = sim.in_craft() ? glm::length(sim.craft()->felt(sim.craft()->frame().to_local(me.feet + me.up * 0.9)))
                              : me.aboard ? ship::ROOM_GRAVITY : glm::length(world.gravity(cam.pos));
            ImGui::Text("gravity %.2f m/s2, %s", felt, !sim.present() ? "flying" : sim.in_craft() ? "aboard the SDK ship" : me.aboard ? "aboard" : me.on_ground ? "on foot" : "falling");
            ImGui::Text("%zu things, %zu moving, physics %.2f ms a step", sim.stats.things, sim.stats.awake, sim.stats.ms);
            ImGui::Text("%.0f frames/s, card %.1f ms", 1 / smooth, gpu.gpu_ms);
            ImGui::Text("%zu patches, %zu awaited, %zu kept", r.stats.patches, r.stats.missing, r.stats.resident);
            if (const auto& a = r.assets().stats; a.props)
                ImGui::Text("assets: %zu of %zu drawn in %zu draws, %.1f k triangles, %.0f of %.0f MiB, %zu reading; view %u (F8), %.2f ms on the card",
                            a.visible, a.props, a.draws, a.triangles / 1e3, a.resident / 1048576.0, r.assets().budget / 1048576.0, a.reading, r.assets().mode, gpu.pass_ms[4]);
            ImGui::Text("ground %.2f ms, flora compute %.2f ms, flora draw %.2f ms (%zu patches)", gpu.pass_ms[0], gpu.pass_ms[1], gpu.pass_ms[2], r.stats.flora_patches);
            const auto [used, budget] = gpu.budget();
            if (budget) ImGui::Text("device memory %.0f / %.0f MiB", double(used) / 1048576, double(budget) / 1048576);
            ImGui::Checkbox("20-hour lighting trial (Y axis)", &solar_trial);
            if (writable && b.kind == Kind::Planet && sim.present() && me.on_ground && !me.aboard &&
                ImGui::CollapsingHeader("Ecology trials")) {
                const auto local = me.feet - b.pos;
                if (*eventStatus) ImGui::TextUnformatted(eventStatus);
                ImGui::Checkbox("Wear path while walking",&tracks);
                auto& settlement=ecology.civilisation.at(ecology.weather->landRegion(local));
                ImGui::Text("Damage %.1f%%   Displaced %.0f   %s",100*settlement.damage,settlement.displaced,
                            settlement.safe?"secure":"unsafe");
                if (ImGui::Button("Conflict nearby")) event(Ecology::Action::Conflict,local+cam.forward()*12.);
                if (ImGui::Button("Crash nearby")) event(Ecology::Action::Crash,local+cam.forward()*16.);
                if (ImGui::Button("Secure region")) event(Ecology::Action::Secure,local);
                const auto tree = ecology.cell(local,false), grass = ecology.cell(local,true);
                ImGui::Text("Soil productivity %.2f", Ecology::productivity(ecology.sample(local)));
                const auto k = Ecology::nearest(local);
                auto soil = ecology.supplement(dvec3(k[0], k[1], k[2]));
                if (ImGui::Button("Advance one planetary hour")) {
                    ecology.advance(0,128);
                    if (ecology.clock.elapsed_us <= UINT64_MAX-3600000000ULL) {
                        ecology.clock.elapsed_us+=3600000000ULL;
                        ecology.advance(0,128);
                    }
                }
                const auto& rail = ecology.civilisation.at(ecology.civilisation.rail());
                ImGui::Text("Rail region %.0f housed / %.0f displaced", rail.people, rail.displaced);
                if (rail.water > 0) ImGui::Text("Capacity %.0f | industry influence %.1f%%",rail.capacity,100*rail.influence);
                ImGui::Text("Food %.1f t | industry %.1f t | civil works %.1f t",rail.food,rail.industry,rail.works);
                auto climate = ecology.weather->sample(local);
                ImGui::Text("Cloud %.0f%%  Precip %.2f mm/h  Wind %.1f m/s", climate.cloud*100, climate.rain, glm::length(climate.wind));
                if (ImGui::Button("Release 1 tonne into watershed")) { ecology.weather->pollute(local,1000); save_ecology(); }
                if (ImGui::Button("Add nutrients (10 g/m2)")) {
                    soil.nutrient_g_m2 += 10;
                    ecology.set(k,soil);
                    save_ecology();
                }
                if (ImGui::Button("Add pollutants (50 mg/m2)")) {
                    soil.toxin_mg_m2 += 50;
                    ecology.set(k,soil);
                    save_ecology();
                }
                if (ImGui::Button("Treat soil (remove up to 25 mg/m2)")) {
                    soil.toxin_mg_m2 = std::max(0.,soil.toxin_mg_m2-25);
                    ecology.set(k,soil);
                    save_ecology();
                }
                if (ImGui::Button("Cut tree cell")) { ecology.disturb(tree); save_ecology(); }
                if (ImGui::Button("Trample grass cell")) { ecology.disturb(grass); save_ecology(); }
                if (ImGui::Button("Reclaim cells (one trial rotation)")) {
                    ecology.reclaim(tree,WorldClock::rotation_us);
                    ecology.reclaim(grass,WorldClock::rotation_us);
                    save_ecology();
                }
            }
            craft_play.panel(sim, world, cam, time);
            ImGui::SliderFloat("exposure", &r.exposure, 0.1f, 10, "%.1f", ImGuiSliderFlags_Logarithmic);
            if (ImGui::CollapsingHeader("Camera color")) {
                ImGui::SliderFloat("grade strength", &r.grade.strength, 0, 1, "%.2f");
                ImGui::SliderFloat("warmth", &r.grade.warmth, -1, 1, "%+.2f");
                ImGui::SliderFloat("saturation", &r.grade.saturation, 0, 1.5f, "%.2f");
                ImGui::SliderFloat("shadow recovery", &r.grade.shadows, 0, 1, "%.2f");
                if (ImGui::SmallButton("Original curve")) r.grade.strength = 0;
                ImGui::SameLine();
                if (ImGui::SmallButton("Reset color")) r.grade = {};
            }
            if (sim.present() && ImGui::CollapsingHeader("Who you are")) {
                if (ImGui::SmallButton("Undo last change")) figure.look = previous;
                ImGui::SameLine();
                if (ImGui::SmallButton("Reset to technician")) figure.look = people().front().look;
                if (save_failed) ImGui::TextColored({1, 0.5f, 0.3f, 1}, "Appearance not saved. Retrying...");
                look_panel(figure.look);
            }
            for (auto* outfit : residents.nearby(view.pos)) {
                ImGui::PushID(outfit->id.c_str());
                if (ImGui::CollapsingHeader(outfit->role.c_str())) {
                    if (ImGui::SmallButton("Save outfit")) outfit->save();
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Revert")) {
                        outfit->current = outfit->saved;
                        outfit->failed = false;
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Default outfit")) outfit->current = outfit->original;
                    if (outfit->failed) ImGui::TextColored({1, 0.5f, 0.3f, 1}, "Could not save this outfit");
                    else if (outfit->current != outfit->saved) ImGui::TextDisabled("Unsaved preview");
                    look_panel(outfit->current);
                }
                ImGui::PopID();
            }
            if (!flying) ImGui::TextDisabled("M: go to   J: call the ship   E: use, pick up\nF: fly / on foot   WASD, Space, Shift: move, jump, run   T: from outside, Alt: look round yourself\nG: gravity gun   left: hold, right: throw, wheel: distance, R: turn\nno gun, click: look, then throw a ball, right: a crate\nB: pile of crates   C: clear   F7: asset yard   F8: asset view   flying: Space Ctrl up down, Q E roll\n1-8: places   V: talk   F1: this   F11: full screen   Esc: mouse, then quit");
            ImGui::End();
        }
        if (menu.open) {           // nothing over the map
        } else if (flying) flight_display(world, sim, view, stick, outside);
        else if (craft_helm) craft_play.display(world, sim, view, stick, outside);
        else if (sim.present()) {
            const Sim::Use u = sim.in_reach();
            const ShipState h = sim.ship();
            const Held h_now = sim.held();
            const Target t = h_now.id ? Target{} : sim.aim(gun ? GUN : HANDS);
            char words[160] = "";
            if (h_now.id) {
                snprintf(words, sizeof words, "%.0f kg%s", h_now.mass, h_now.weight > (gun ? GUN : HANDS).force ? ", too heavy to lift here" : gun ? "    left: let go    right: throw    wheel: distance    R: turn" : "    E: put down    click: throw    R: turn");
            } else if (t.id && gun) {
                snprintf(words, sizeof words, "%.0f kg, %.0f m%s", t.mass, t.distance, t.weight > GUN.force ? ", too heavy to lift here" : "    left: hold    right: push");
            } else if (t.id) {
                if (t.weight < HANDS.force) snprintf(words, sizeof words, "E  pick up, %.0f kg", t.mass);
                else snprintf(words, sizeof words, "%.0f kg, too heavy for hands", t.mass);
            }
            const bool thing_first = h_now.id || (t.id && (gun || t.weight < HANDS.force));
            const char* use = u == Sim::Use::Seat ? "E  sit down" : u == Sim::Use::Door ? (h.door_wanted ? "E  shut the door" : "E  open the door")
                             : u == Sim::Use::Ramp ? (h.ramp_wanted ? "E  shut the ramp" : "E  open the ramp") : nullptr;
            const char* hint = words[0] && (thing_first || !use) ? words : use;
            const std::string craft_hint = craft_play.hint(sim);
            if (!hint && !craft_hint.empty()) hint = craft_hint.c_str();
            if (!hint)
                if (auto* who = residents.facing(me)) {
                    snprintf(words, sizeof words, "V  Talk to %s", who->role.c_str());
                    hint = words;
                }
            const ImVec2 size = ImGui::GetIO().DisplaySize;
            ImDrawList* d = ImGui::GetForegroundDrawList();
            d->AddCircleFilled({size.x / 2, size.y / 2}, 2, IM_COL32(255, 255, 255, 140));
            if (hint) {
                const ImVec2 w = ImGui::CalcTextSize(hint);
                d->AddRectFilled({size.x / 2 - w.x / 2 - 8, size.y / 2 + 22}, {size.x / 2 + w.x / 2 + 8, size.y / 2 + 30 + w.y}, IM_COL32(0, 0, 0, 150), 4);
            }
            if (hint) d->AddText({size.x / 2 - ImGui::CalcTextSize(hint).x / 2, size.y / 2 + 26}, IM_COL32(255, 255, 255, 230), hint);
        }
        if (Vessel* v = sim.craft())
            if (const std::string a = v->take_arrival(); !a.empty()) craft_play.said = a == "ARRIVED" ? "route complete: arrived" : "dropped out of the jump", craft_play.said_until = time + 6;
        if (time < craft_play.said_until && craft_play.said != reply) reply = craft_play.said, reply_until = craft_play.said_until;
        if (!menu.open && (time < reply_until || residents.objective())) {
            const ImVec2 size = ImGui::GetIO().DisplaySize;
            ImGui::SetNextWindowPos({size.x * .5f, size.y - 35}, ImGuiCond_Always, {.5f, 1});
            ImGui::SetNextWindowBgAlpha(.83f);
            ImGui::Begin("Dispatch", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs);
            ImGui::PushTextWrapPos(std::min(570.0f, size.x - 45));
            if (time < reply_until) ImGui::TextUnformatted(reply.c_str());
            if (const auto* task = residents.objective()) ImGui::TextColored({.95f,.77f,.38f,1}, "%s", task);
            ImGui::PopTextWrapPos();
            ImGui::End();
        }
        if (const auto order = menu.draw(sim, cam)) {
            travel(sim, world, cam, order->to, order->way);
            stick = {0, 0};
            outside = false;
            veil = 1;
            veiled = 0;
            hold(true);
        } else if (was_open && !menu.open) {
            hold(true);            // shut with its own button
        }
        was_open = menu.open;
        // After a jump the picture comes back once the ground is there.
        if (veil > 0) {
            veiled += dt;
            ImGui::GetForegroundDrawList()->AddRectFilled({0, 0}, ImGui::GetIO().DisplaySize, IM_COL32(0, 0, 0, int(255 * std::min(veil, 1.0))));
            if (veiled > 2 || (veiled > 0.1 && r.stats.missing == 0)) veil -= dt * 3;
        }
        drawn = glm::clamp(drawn + (gun ? dt : -dt) * 5, 0.0, 1.0);
        std::vector<Thing> extra;
        const bool armed = sim.present() && !me.seated && drawn > 0;
        const Pose* body = nullptr;
        if (!sim.present()) figure.start_over();
        else {
            const Gun g = hold_gun(me, gun ? kick : 0, drawn);
            if (armed) extra = gun_parts(g, gun ? sim.held() : Held{}, gun ? kick : 0, time, !(outside || circling));
            Pose& p = shown = figure.follow(sim, me, hands_for(sim, me, armed ? &g : nullptr), !(outside || circling), dt);
            p.near_arms = armed && !outside && !circling ? 1 : 0;
            body = &p;
        }
        if (figure.look == kept) save_failed = false;
        else if (!ImGui::IsAnyItemActive() && (!save_failed || time >= retry_at)) {
            save_failed = !figure.look.save(person_file);
            if (save_failed) retry_at = time + 3;
            else {
                previous = kept;
                kept = figure.look;
            }
        }
        ImGui::Render();
        auto visible = sim.things();
        visible.insert(visible.end(), aftermath.parts.begin(), aftermath.parts.end());
        std::vector<Prop> props;
        yard.show(r.assets(), visible, props);
        craft_play.props(r.assets(), sim, view, gpu.size, props);
        craft_play.marks(sim, visible);
        auto flames = sim.flames();
        craft_play.flames(sim, flames);
        Scene scene{view, std::move(visible), sim.present() && !me.seated ? &me : nullptr, std::move(flames), sim.ship(), extra, body, actors, site, {}, ecology.empty() ? nullptr : &ecology,
                    solar_trial ? apparent_star(world.bodies.front(),ecology.clock) : dvec3(0)};
        scene.props = std::move(props);
        craft_play.screens(sim, world, time, scene.screens);
        if (!r.draw(scene, [](VkCommandBuffer cmd) { ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd); })) SDL_Delay(10);
    }
    save_ecology();
    if (sim.craft()) craft_play.save(sim, time);
    if (figure.look != kept && !figure.look.save(person_file))
        fprintf(stderr, "Cannot save appearance to %s\n", person_file.c_str());
    vkDeviceWaitIdle(gpu.device);
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
}

int main(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const char* next = i + 1 < argc ? argv[i + 1] : nullptr;
        if (a == "--shots" && next) o.shots = argv[++i];
        else if (a == "--studio" && next) { o.studio = true; o.shots = argv[++i]; }
        else if (a == "--orbit" && next) o.orbit = std::atof(argv[++i]);
        else if (a == "--key" && next) o.key = std::atof(argv[++i]);
        else if (a == "--rig" && next) {
            const std::string want = argv[++i];
            for (size_t k = 0; k < std::size(RIGS); ++k)
                if (want == RIGS[k].name) o.rig = int(k);
        }
        else if (a == "--zoom" && next) o.zoom = glm::clamp(float(std::atof(argv[++i])),.2f,5.f);
        else if (a == "--power" && next) o.power = glm::clamp(float(std::atof(argv[++i])),.05f,10.f);
        else if (a == "--time" && next) o.time = glm::clamp(float(std::atof(argv[++i])),.1f,10.f);
        else if (a == "--only" && next) o.only = argv[++i];
        else if (a == "--overlay" && next) o.overlay = uint32_t(std::clamp(std::atoi(argv[++i]), 0, 3));
        else if (a == "--descent" && next) o.descent = argv[++i];
        else if (a == "--size" && next && sscanf(next, "%ux%u", &o.size.width, &o.size.height) == 2 && o.size.width && o.size.height) ++i;
        else if (a == "--no-vsync") o.vsync = false;
        else if (a == "--validate") o.validate = true;
        else if (a == "--assets" && next) o.assets = argv[++i];
        else if (a == "--asset-bench" && next) o.asset_bench = argv[++i];
        else if (a == "--asset-stream" && next) o.asset_stream = argv[++i];
        else if (a == "--craft-bench" && next) o.craft_bench = argv[++i];
        else if (a == "--craft-only" && next) o.craft_only = argv[++i];
        else if (a == "--craft-inspect" && next) o.craft_inspect = argv[++i];
        else if (a == "--asset-diverse" && next) o.asset_diverse = argv[++i];
        else if (a == "--asset-assembly" && i + 2 < argc) o.asset_assembly = argv[++i], o.assembly_out = argv[++i];
        else if (a == "--assembly-shot" && next) o.assembly_shots.push_back(argv[++i]);
        else {
            fprintf(stderr, "yd [--size 1600x900] [--no-vsync] [--validate] [--shots folder [--only words] [--overlay 0-3] | --studio folder [--rig studio|overcast|indoor|night --orbit deg --key deg --power scale --zoom scale --time seconds] | --descent folder | --asset-bench folder | --asset-stream folder | --asset-assembly manifest.yds folder [--assembly-shot NAME:EX,EY,EZ:AX,AY,AZ ...] | --asset-diverse folder] [--assets folder]\n");
            return 2;
        }
    }
    try {
        World world;
        if (!o.asset_bench.empty()) asset_bench(o, world);
        else if (!o.asset_stream.empty()) asset_stream(o, world);
        else if (!o.craft_bench.empty()) craft_bench(o, world);
        else if (!o.craft_inspect.empty()) craft_inspect(o, world);
        else if (!o.asset_assembly.empty()) asset_assembly(o, world);
        else if (!o.asset_diverse.empty()) asset_diverse(o, world);
        else if (!o.shots.empty()) shots(o, world);
        else if (!o.descent.empty()) descent(o, world);
        else play(o, world);
    } catch (const std::exception& e) {
        fprintf(stderr, "%s\n", e.what());
        return 1;
    }
    if (Gpu::complaints) fprintf(stderr, "%d complaints from the validation layer\n", Gpu::complaints);
    return Gpu::complaints != 0;
}
