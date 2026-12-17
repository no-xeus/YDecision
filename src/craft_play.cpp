#include "craft_play.h"

#include "craft/joints.h"
#include "travel.h"

#include <SDL3/SDL_keyboard.h>
#include <imgui.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

using glm::dquat;
using glm::dvec3;

static std::string metres(double m) {
    char s[48];
    if (std::abs(m) < 10e3) snprintf(s, sizeof s, "%.1f m", m);
    else snprintf(s, sizeof s, "%.1f km", m / 1e3);
    return s;
}
static std::string clock(double s) {
    char t[48];
    if (!std::isfinite(s)) return "--";
    if (s < 120) snprintf(t, sizeof t, "%.0f s", s);
    else if (s < 7200) snprintf(t, sizeof t, "%.0f min", s / 60);
    else snprintf(t, sizeof t, "%.1f h", s / 3600);
    return t;
}

const std::vector<CraftPlay::Entry>& CraftPlay::catalog() {
    if (scanned_ == dressings + "|" + ships && !catalog_.empty()) return catalog_;
    catalog_.clear();
    for (int i = 0; i < 4; ++i) catalog_.push_back({BENCH[i], LABEL[i], ships + "/" + BENCH[i] + ".ship.json", dressings + "/" + BENCH[i]});
    std::vector<Entry> more;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dressings, ec)) {
        const std::string id = e.path().filename().string();
        if (!e.is_directory() || !std::filesystem::exists(e.path() / "dressing.json")) continue;
        if (std::any_of(catalog_.begin(), catalog_.end(), [&](const Entry& x) { return x.id == id; })) continue;
        std::string def = (e.path() / (id + ".ship.json")).string();
        if (!std::filesystem::exists(def)) def = ships + "/" + id + ".ship.json";
        if (!std::filesystem::exists(def)) continue;
        std::string label = id;
        if (auto t = craft::json::read_file(def))
            if (auto j = craft::json::parse(*t); j && j->get("name") && j->get("name")->is(craft::json::Value::String)) label = j->get("name")->s;
        more.push_back({id, label, def, e.path().string()});
    }
    std::sort(more.begin(), more.end(), [](const Entry& a, const Entry& b) { return a.id < b.id; });
    catalog_.insert(catalog_.end(), more.begin(), more.end());
    scanned_ = dressings + "|" + ships;
    return catalog_;
}

bool CraftPlay::spawn(Sim& sim, const World& w, int which, bool orbit, const Camera& cam, double now) {
    std::string why;
    if (which < 0 || size_t(which) >= catalog().size()) return say("no such ship", now), false;
    const Entry entry = catalog()[size_t(which)];
    auto v = Vessel::open(entry.definition, entry.dressing, why);
    if (!v) return say(why, now, 8), false;
    const auto& b = v->compiled().lod[0].bounds;
    const Person me = sim.present() ? sim.person_now() : Person{};
    const dvec3 from = sim.present() ? me.feet : cam.pos;
    const Body& body = w.nearest(from);
    const dvec3 up = glm::normalize(from - body.pos);
    dvec3 ahead = sim.present() ? me.rot * dvec3(0, 0, -1) : cam.forward();
    ahead = ahead - up * glm::dot(ahead, up);
    ahead = glm::length(ahead) > 1e-6 ? glm::normalize(ahead) : glm::normalize(glm::cross(up, dvec3(1, 0, 0)));
    const dvec3 right = glm::cross(ahead, up);
    size_t cleared = 0;
    if (orbit) {
        v->put_in_orbit(w, from, ahead, std::max(150e3, orbit_height(body)));
    } else {
        // Beside the legacy craft if it is here, else beside the person: a clear gap of 12 m to the ship's side.
        dvec3 base = from;
        double gap = 12 + b.max.x;
        const ShipState legacy = sim.ship_now();
        if (legacy.mass > 0 && glm::length(legacy.pos - from) < 300) base = legacy.pos, gap += 6;
        // Where no trunk stands inside the hull: further out to the side, then along, up to some 200 m.
        size_t inside = 0;
        for (int k = 0; k < 24; ++k) {
            const double out = (k % 6) * (b.max.x - b.min.x + 6), along = (k / 6) * (b.max.z - b.min.z + 6) * (k / 6 % 2 ? 1 : -1);
            const dvec3 at = base + right * (gap + out) + ahead * (b.max.z * 0.2 + along);
            const dvec3 dir = level(body, glm::normalize(at - body.pos), std::max(40.0, b.max.z));
            v->set_down(w, body.pos + dir * (body.radius + body.height(dir)), ahead);
            if (!vegetation || body.kind != Kind::Planet) break;
            const auto in = v->trees_inside(*vegetation);
            inside = in.size();
            if (!inside) break;
            if (k == 23) for (const Tree& t : in) vegetation->fell(t);   // nowhere clear: the landing clears its own spot
        }
        cleared = inside;
    }
    v->vegetation = vegetation;
    // In orbit there is no walking up to it: it comes up ready to fly (its own start-up, run to the end). On the ground
    // it stands cold and dark for the pilot to start.
    std::string ready;
    if (orbit) ready = v->ready(w);
    Vessel* h = v.get();
    sim.put_craft(std::move(v));
    which_ = which;
    if (orbit) {
        // Aboard at the helm: there is nowhere else to stand up there.
        int lock = -1;
        for (size_t i = 0; i < h->def().openings.size() && lock < 0; ++i)
            if (h->def().openings[i].between[0] == craft::EXTERIOR || h->def().openings[i].between[1] == craft::EXTERIOR) lock = int(i);
        int seat = -1;
        for (size_t i = 0; i < h->def().components.size() && seat < 0; ++i) {
            const auto& t = h->def().type_of(h->def().components[i]);
            if (t.family == "seat" && h->def().components[i].cap(t, "helm") > 0) seat = int(i);
        }
        if (!sim.present()) sim.enter(h->frame().to_world(dvec3(0)), h->frame().dir_to_world(dvec3(0, 0, -1)));
        sim.board_craft(lock);
        if (seat >= 0) sim.sit_craft(seat);
    }
    if (!ready.empty()) say("start-up stopped: " + ready, now, 8);
    else say(entry.label + (orbit ? " in orbit, you at the helm" : " on the ground beside you") +
        (cleared ? " (" + std::to_string(cleared) + " trees cleared for it)" : "") + ". Benchmark geometry, not final art.", now);
    return true;
}

void CraftPlay::remove(Sim& sim) {
    sim.put_craft(nullptr);
    which_ = -1;
}

bool CraftPlay::save(const Sim& sim, double now) {
    const Vessel* v = sim.craft();
    if (!v || saves.empty()) return false;
    std::filesystem::create_directories(saves);
    const std::string file = saves + "/" + v->def().id + ".state.json", temp = file + ".tmp";
    {
        std::ofstream out(temp);
        out << v->save();
        if (!out) return say("cannot save " + file, now), false;
    }
    std::error_code ec;
    std::filesystem::rename(temp, file, ec);
    // Where the person is aboard, so a reload puts them back there.
    std::ofstream p(saves + "/" + v->def().id + ".aboard.txt");
    if (sim.in_craft()) {
        const dvec3 at = v->frame().to_local(sim.person_now().feet);
        p << "aboard " << at.x << " " << at.y << " " << at.z << " " << (sim.person_now().seated ? 1 : 0) << "\n";
    } else p << "outside\n";
    say("ship saved to " + file, now);
    return !ec;
}

bool CraftPlay::resume(Sim& sim, const World& w, int which, double now) {
    if (which < 0 || size_t(which) >= catalog().size()) return say("no such ship", now), false;
    const Entry entry = catalog()[size_t(which)];
    const std::string file = saves + "/" + entry.id + ".state.json";
    std::ifstream in(file);
    if (!in) return say("no saved state for " + entry.id, now), false;
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    std::string why;
    auto v = Vessel::open(entry.definition, entry.dressing, why);
    if (!v || !v->restore(text, why)) return say("cannot resume: " + why, now, 8), false;
    (void)w;
    Vessel* h = v.get();
    v->vegetation = vegetation;
    sim.put_craft(std::move(v));
    which_ = which;
    std::ifstream p(saves + "/" + entry.id + ".aboard.txt");
    std::string where;
    dvec3 at{0};
    int seated = 0;
    if (p >> where && where == "aboard" && p >> at.x >> at.y >> at.z >> seated) {
        if (!sim.present()) sim.enter(h->frame().to_world(at), h->frame().dir_to_world(dvec3(0, 0, -1)));
        // In through the nearest outside opening, then to where they were.
        sim.board_craft(std::max(0, h->nearest_exterior(at, 1e9)));
        sim.stand_in_craft(at, dvec3(0, 0, -1));
        if (seated) {
            for (size_t i = 0; i < h->def().components.size(); ++i) {
                const auto& t = h->def().type_of(h->def().components[i]);
                if (t.family == "seat" && h->def().components[i].cap(t, "helm") > 0) { sim.sit_craft(int(i)); break; }
            }
        }
    }
    say("resumed " + entry.id + " from " + file, now);
    return true;
}

void CraftPlay::panel(Sim& sim, const World& w, const Camera& cam, double now) {
    if (!ImGui::CollapsingHeader("Benchmark spacecraft (SDK)")) return;
    ImGui::TextDisabled("Test vessels from the spacecraft SDK, drawn with benchmark geometry (not production art).");
    const auto& list = catalog();
    for (int i = 0; i < int(list.size()); ++i) {
        ImGui::PushID(i);
        ImGui::Text("%-28s", list[size_t(i)].label.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("ground")) spawn(sim, w, i, false, cam, now);
        ImGui::SameLine();
        if (ImGui::SmallButton("orbit")) spawn(sim, w, i, true, cam, now);
        ImGui::SameLine();
        if (ImGui::SmallButton("resume")) resume(sim, w, i, now);
        ImGui::PopID();
    }
    if (const Vessel* v = sim.craft()) {
        if (ImGui::SmallButton("save ship")) save(sim, now);
        ImGui::SameLine();
        if (ImGui::SmallButton("remove ship")) remove(sim);
        ImGui::Text("%s: %zu pieces, %zu required (%zu not yet drawn), %zu sets, %zu rooms; step %.2f ms", v->def().id.c_str(), frame.pieces, frame.required, frame.unready,
                    frame.sets, frame.rooms, frame.step_ms);
    }
}

bool CraftPlay::at_helm(const Sim& sim) const { return sim.in_craft() && sim.craft() && sim.craft()->piloted && sim.person().seated; }

static dvec3 jump_target(const World& w, const dvec3& from) {
    const Body& near = w.nearest(from);
    const Body& other = &near == &w.bodies[0] ? w.bodies[1] : w.bodies[0];
    const dvec3 toward = glm::normalize(near.pos - other.pos);
    return other.pos + toward * (other.radius + other.high + (other.kind == Kind::Moon ? 30e3 : 150e3));
}

bool CraftPlay::key(Sim& sim, const World& w, SDL_Scancode k, bool& outside, double now, double& slept) {
    slept = 0;
    Vessel* v = sim.craft();
    if (!v || !sim.present()) return false;
    if (at_helm(sim)) {
        switch (k) {
        case SDL_SCANCODE_X: sim.stand_up(); say("out of the seat", now, 2); return true;
        case SDL_SCANCODE_C: v->helm.assist = !v->helm.assist; say(v->helm.assist ? "assist on: rate damping and gimbal trim" : "assist OFF", now, 3); return true;
        case SDL_SCANCODE_T: outside = !outside, round = {0.35, 0.2}; return true;
        case SDL_SCANCODE_G: {
            const bool on = !v->readings(w).gravity;
            v->systems().set_switch("gravity", on);
            say(on ? "artificial gravity on (it adds to any planet's)" : "artificial gravity off", now, 3);
            return true;
        }
        case SDL_SCANCODE_F: v->helm.flap = v->helm.flap > 0.5 ? 0 : 1; say(v->helm.flap > 0.5 ? "flaps down" : "flaps up", now, 2); return true;
        case SDL_SCANCODE_L: {   // landing gear, through the legs' actuators (refused with weight on the wheels)
            const bool down = !v->gear_down();
            const std::string why = v->gear(down);
            say(why.empty() ? (down ? "gear down" : "gear up") : "gear: " + why, now, 3);
            return true;
        }
        case SDL_SCANCODE_J: {
            const dvec3 target = jump_target(w, v->frame().pos);
            const std::string why = v->jump(target);
            say(why.empty() ? "jump drive spooling to " + std::string(w.nearest(target).name) : "jump refused: " + why, now, 5);
            return true;
        }
        case SDL_SCANCODE_K: case SDL_SCANCODE_E: case SDL_SCANCODE_SPACE: case SDL_SCANCODE_B: case SDL_SCANCODE_I: case SDL_SCANCODE_O: return true;
        default: return false;
        }
    }
    const Person me = sim.person_now();
    if (!sim.in_craft()) {
        // On foot beside the ship: doors, and what is on or in the hull's outside (parts, damage), from the ground.
        if (me.seated) return false;
        const auto u = v->reach(v->frame().to_local(me.eyes), glm::inverse(v->frame().rot) * (me.rot * dvec3(0, 0, -1)), true);
        if (k == SDL_SCANCODE_E) {
            if (u.kind == Vessel::Use::Exit) { sim.board_craft(u.index); say("aboard " + v->def().id, now, 2); return true; }
            if (u.kind == Vessel::Use::Opening || u.kind == Vessel::Use::Part) { say(v->use(u), now, 3); return true; }
            return false;
        }
        if (k == SDL_SCANCODE_R && (u.kind == Vessel::Use::Part || u.kind == Vessel::Use::Region)) {
            double worked = 0;
            const std::string what = v->repair(u, worked);
            if (worked > 0) slept = v->pass(w, worked);
            say(what + (worked > 0 ? " after " + clock(worked) + " of work" : ""), now, 5);
            return true;
        }
        if (k == SDL_SCANCODE_K) {   // a test hit on the hull where one looks, within 4 m
            const dvec3 dir = me.rot * dvec3(0, 0, -1);
            const double share = sim.ray(me.eyes, me.eyes + dir * 4.0);
            if (share >= 1) return say("nothing within 4 m to hit", now, 2), true;
            say(v->hit(v->frame().to_local(me.eyes + dir * (4 * share + 0.15)), 4e8), now, 5);
            return true;
        }
        return false;
    }
    const dvec3 eye = sim.craft_eyes(), look = sim.craft_look();
    const auto u = v->reach(eye, look);
    if (k == SDL_SCANCODE_E) {
        if (u.kind == Vessel::Use::Seat) { sim.sit_craft(u.index); say(v->piloted ? "at the helm" : "seated", now, 2); return true; }
        if (u.kind == Vessel::Use::Bed) {
            std::string why;
            slept = v->sleep(w, 8 * 3600, why);
            say(slept > 0 ? "slept " + clock(slept) : "cannot sleep: " + why, now, 6);
            return true;
        }
        if (u.kind == Vessel::Use::Exit) { sim.leave_craft(u.index); say("outside", now, 2); return true; }
        if (u.kind == Vessel::Use::Opening || u.kind == Vessel::Use::Part) { say(v->use(u), now, 3); return true; }
        if (u.kind == Vessel::Use::Control) {   // a cockpit switch: E forward, Shift+E back
            Vessel::Use b = u;
            b.dir = (SDL_GetModState() & SDL_KMOD_SHIFT) ? -1 : 1;
            say(v->use(b), now, 3);
            return true;
        }
        return false;
    }
    if (k == SDL_SCANCODE_R && (u.kind == Vessel::Use::Part || u.kind == Vessel::Use::Region)) {
        double worked = 0;
        const std::string what = v->repair(u, worked);
        if (worked > 0) slept = v->pass(w, worked);   // the work takes its time: the ship's time goes on as in sleep
        say(what + (worked > 0 ? " after " + clock(worked) + " of work" : ""), now, 5);
        return true;
    }
    if (k == SDL_SCANCODE_K) {   // a test hit where one looks: the first wall within 4 m
        const double share = sim.ray(me.eyes, me.eyes + me.rot * dvec3(0, 0, -4));
        if (share >= 1) return say("nothing within 4 m to hit", now, 2), true;
        say(v->hit(eye + look * (4 * share + 0.15), 4e8), now, 5);
        return true;
    }
    return false;
}

bool CraftPlay::click(Sim& sim, bool back, double now) {
    Vessel* v = sim.craft();
    if (!v || !sim.present() || !sim.in_craft()) return false;
    Vessel::Use u = v->reach(sim.craft_eyes(), sim.craft_look());
    if (u.kind != Vessel::Use::Control) return false;
    u.dir = back ? -1 : 1;
    say(v->use(u), now, 3);
    return true;
}

void CraftPlay::helm(Sim& sim, const bool* keys, const glm::dvec2& stick, double dt) {
    Vessel* v = sim.craft();
    if (!v || !at_helm(sim)) return;
    auto axis = [&](SDL_Scancode plus, SDL_Scancode minus) { return double(keys[plus]) - double(keys[minus]); };
    v->helm.throttle = std::clamp(v->helm.throttle + axis(SDL_SCANCODE_W, SDL_SCANCODE_S) * dt * 0.5, 0.0, 1.0);
    if (keys[SDL_SCANCODE_LCTRL] && keys[SDL_SCANCODE_S]) v->helm.throttle = 0;
    const double off = glm::length(stick), use = off > 0.06 ? std::pow((off - 0.06) / 0.94, 1.5) / off : 0;
    v->helm.stick = {-stick.y * use, std::clamp(stick.x * use + axis(SDL_SCANCODE_D, SDL_SCANCODE_A), -1.0, 1.0), axis(SDL_SCANCODE_E, SDL_SCANCODE_Q)};
}

Camera CraftPlay::chase(const Sim& sim, const World& w) const {
    const Vessel* v = sim.craft();
    Camera c;
    if (!v) return c;
    const craft::ShipFrame f = v->frame_between(sim.blend());
    const auto& b = v->compiled().lod[0].bounds;
    const double far = std::max(14.0, glm::length(b.size()) * 0.9);
    const dquat q = f.rot * glm::angleAxis(-round.x, dvec3(0, 1, 0)) * glm::angleAxis(-round.y, dvec3(1, 0, 0));
    c.pos = f.to_world(b.mid()) + q * dvec3(0, 0, far);
    c.rot = q;
    c.vel = f.vel;
    const Body& body = w.nearest(c.pos);
    if (const double under = body.altitude(c.pos); under < 2) c.pos += glm::normalize(c.pos - body.pos) * (2 - under);
    return c;
}

void CraftPlay::props(Assets& as, const Sim& sim, const Camera& view, VkExtent2D screen, std::vector<Prop>& out) {
    frame = {};
    const Vessel* v = sim.craft();
    if (!v) return;
    const auto pieces = v->pieces(view.pos, view.fov, double(screen.height), sim.blend());
    for (const VesselPiece& p : pieces) {
        auto it = ids_.find(p.file);
        if (it == ids_.end()) it = ids_.emplace(p.file, as.add(p.file)).first;
        out.push_back({it->second, p.key | 0x80000000u, p.pos, p.rot, 1.0f, p.glow, p.hold});
        if (p.required && !as.ready(it->second)) {
            ++frame.unready;
            if (frame.waiting.size() < 8) frame.waiting.push_back(p.file + " " + as.error(it->second));
        }
    }
    if (getenv("YD_CRAFT_PIECES"))   // diagnostics: every piece this frame, with whether it can be drawn
        for (const VesselPiece& p : pieces)
            fprintf(stderr, "piece %s ready=%d required=%d at %.0f m: %s\n", p.file.substr(p.file.rfind('/') + 1).c_str(), as.ready(ids_[p.file]), p.required,
                    glm::length(p.pos - view.pos), as.error(ids_[p.file]).c_str());
    frame.pieces = v->drawn.pieces, frame.held = v->drawn.held;
    frame.required = v->drawn.required, frame.sets = v->drawn.sets, frame.rooms = v->drawn.rooms;
    frame.step_ms = v->step_ms;
}

void CraftPlay::flames(const Sim& sim, std::vector<Thing>& out) const {
    const Vessel* v = sim.craft();
    if (!v) return;
    for (const VesselFlame& f : v->flames(sim.blend()))
        out.push_back({Thing::Flame, 0, f.pos, f.rot, f.half, glm::vec3(0.35f, 0.6f, 1.0f) * float(0.4 + 2.2 * f.burn), 0});
    for (const VesselMark& m : v->marks(sim.blend())) {   // damage, drawn with the engine's boxes
        if (m.kind == VesselMark::Vent) out.push_back({Thing::Flame, 0, m.pos, m.rot, m.half, glm::vec3(0.55f, 0.6f, 0.65f) * float(0.3 + 0.6 * m.strength), 0});
        if (m.kind == VesselMark::Fault) out.push_back({Thing::Lamp, 0, m.pos, m.rot, m.half, glm::vec3(3.0f, 0.15f, 0.05f), 0});
    }
    // Panel lamps and annunciators that are lit: a thin glowing disc over the lens (dark ones show the lens itself).
    for (const VesselLamp& l : v->lamps(sim.blend())) {
        if (l.lit <= 0.02) continue;
        const dvec3 n = glm::normalize(l.normal);
        const dvec3 axis = glm::cross(dvec3(0, 0, 1), n);
        const double sa = glm::length(axis);
        const glm::dquat q = sa > 1e-9 ? glm::angleAxis(std::atan2(sa, n.z), axis / sa) : n.z > 0 ? glm::dquat(1, 0, 0, 0) : glm::dquat(0, 1, 0, 0);
        out.push_back({Thing::Lamp, 0, l.pos + n * 0.0012, q, glm::vec3(float(l.size), float(l.size), 0.0006f), l.colour * float(2.5 * l.lit), 0});
    }
}

void CraftPlay::screens(const Sim& sim, const World& w, double now, std::vector<ScreenView>& out, double hz) {
    const Vessel* v = sim.craft();
    if (!v || !v->panel()) { canvases_.clear(), lit_.clear(), painted_for_ = nullptr; return; }
    const auto& ds = v->def().displays;
    if (painted_for_ != v || canvases_.size() != ds.size()) canvases_.assign(ds.size(), {}), lit_.assign(ds.size(), 0), painted_for_ = v, painted_ = -1e9;
    if (now - painted_ >= 1 / hz || now < painted_) {
        painted_ = now, ++version_;
        for (size_t i = 0; i < ds.size(); ++i) lit_[i] = displays::paint(*v, w, int(i), canvases_[i]);
    }
    // How much daylight the ship is in: the sun is at the world's origin.
    const dvec3 at = v->frame().pos, up = glm::normalize(at - w.nearest(at).pos);
    const double day = glm::smoothstep(-0.1, 0.25, glm::dot(up, glm::normalize(-at)));
    for (const VesselScreen& s : v->screens(sim.blend())) {
        if (s.display < 0 || !lit_[size_t(s.display)]) continue;   // dark: its own glass shows
        const Canvas& c = canvases_[size_t(s.display)];
        const bool hud = ds[size_t(s.display)].kind == "hud";
        // Automatic brightness, as such units have: bright enough to read against a sunlit outside, dim at night.
        out.push_back({c.px.data(), c.w, c.h, version_, s.centre, s.right, s.up, hud, hud ? float(glm::mix(0.6, 7.0, day)) : float(glm::mix(0.3, 0.85, day))});
    }
}

void CraftPlay::marks(const Sim& sim, std::vector<Thing>& out) const {
    const Vessel* v = sim.craft();
    if (!v) return;
    for (const VesselMark& m : v->marks(sim.blend())) {
        if (m.kind == VesselMark::Hole) out.push_back({Thing::Plain, 0, m.pos, m.rot, m.half, glm::vec3(0.01f, 0.01f, 0.012f), 0});
        if (m.kind == VesselMark::Scorch) out.push_back({Thing::Plain, 0, m.pos, m.rot, m.half, glm::mix(glm::vec3(0.3f), glm::vec3(0.035f, 0.03f, 0.025f), float(m.strength)), 0});
        if (m.kind == VesselMark::Patch) out.push_back({Thing::Plain, 0, m.pos, m.rot, m.half, glm::vec3(0.62f, 0.6f, 0.42f), 0});
    }
}

std::string CraftPlay::hint(const Sim& sim) const {
    const Vessel* v = sim.craft();
    if (!v || !sim.present()) return "";
    if (sim.person().seated) {   // seated aboard: only the cockpit's controls, by the mouse (see click)
        if (!sim.in_craft()) return "";
        const auto u = v->reach(sim.craft_eyes(), sim.craft_look());
        if (u.kind != Vessel::Use::Control) return "";
        std::string h = u.hint;
        for (auto [from, to] : {std::pair<const char*, const char*>{"Shift+E", "right-click"}, {"   E  ", "   click  "}})
            if (const size_t at = h.find(from); at != std::string::npos) h.replace(at, std::strlen(from), to);
        return h;
    }
    if (!sim.in_craft()) {
        const Person me = sim.person();
        const auto u = v->reach(v->frame().to_local(me.eyes), glm::inverse(v->frame().rot) * (me.rot * dvec3(0, 0, -1)), true);
        return u.hint;
    }
    return v->reach(sim.craft_eyes(), sim.craft_look()).hint;
}

void CraftPlay::display(const World& w, const Sim& sim, const Camera& view, const glm::dvec2& stick, bool outside) const {
    const Vessel* v = sim.craft();
    if (!v) return;
    const craft::ShipFrame f = v->frame_between(sim.blend());
    const Vessel::Readings r = v->readings(w);
    const Body& b = w.nearest(f.pos);
    const dvec3 up = glm::normalize(f.pos - b.pos);
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImDrawList* d = ImGui::GetForegroundDrawList();
    const ImU32 on = IM_COL32(150, 240, 255, 255), dim = IM_COL32(150, 240, 255, 150), warn = IM_COL32(255, 196, 90, 255), bad = IM_COL32(255, 120, 70, 255);
    const float x = size.x / 2, y = size.y / 2;
    auto spot = [&](const dvec3& dir, ImVec2& out) {
        const dvec3 q = glm::conjugate(view.rot) * dir;
        if (q.z > -0.05) return false;
        const double fl = y / std::tan(view.fov / 2);
        out = {float(x + q.x / -q.z * fl), float(y - q.y / -q.z * fl)};
        return true;
    };
    char s[300];
    auto line = [&](float px, float& py, ImU32 c, const char* text) {
        const ImVec2 wide = ImGui::CalcTextSize(text);
        d->AddRectFilled({px - 6, py - 2}, {px + wide.x + 6, py + wide.y + 1}, IM_COL32(0, 10, 16, 160));
        d->AddText({px, py}, c, text);
        py += ImGui::GetTextLineHeight() + 3;
    };
    if (v->panel()) {
        // A ship with a cockpit panel (craft/panel.h): its instruments are its own displays, gauges and lamps in the
        // scene (src/screens.h), so nothing here repeats them. Only aids to the hands: the crosshair that picks a
        // control, the mouse stick's place, what a click would do, and the keys.
        if (!outside) {
            d->AddCircleFilled({x, y}, 2.5f, dim);
            d->AddCircle({x, y}, 70, IM_COL32(150, 240, 255, 60));
            d->AddCircleFilled({x + float(stick.x) * 70, y + float(stick.y) * 70}, 3, dim);
        }
        float py = y + 40;
        if (const std::string h = hint(sim); !h.empty()) line(x - ImGui::CalcTextSize(h.c_str()).x / 2, py, on, h.c_str());
        py = size.y - 70;
        const char* keys = "W S: throttle  mouse: stick  Alt: look  click / right-click: cockpit control  A D: yaw  Q E: roll  L: gear  T: outside  X: stand up";
        line(x - ImGui::CalcTextSize(keys).x / 2, py, dim, keys);
        return;
    }
    ImVec2 p;
    if (r.speed > 2 && spot(f.vel / r.speed, p)) {   // where it really goes, relative to the body it flies over
        d->AddCircle(p, 8, on, 0, 1.5f);
        d->AddLine({p.x - 16, p.y}, {p.x - 8, p.y}, on, 1.5f);
        d->AddLine({p.x + 8, p.y}, {p.x + 16, p.y}, on, 1.5f);
    }
    if (!outside) {
        if (spot(f.dir_to_world(dvec3(0, 0, -1)), p)) {
            d->AddLine({p.x - 6, p.y}, {p.x + 6, p.y}, on);
            d->AddLine({p.x, p.y - 6}, {p.x, p.y + 6}, on);
        }
        const dvec3 nose = f.dir_to_world(dvec3(0, 0, -1));
        dvec3 flat = nose - up * glm::dot(nose, up);
        if (glm::length(flat) > 0.05) {
            flat = glm::normalize(flat);
            const dvec3 side = glm::cross(flat, up);
            for (int deg = -60; deg <= 60; deg += 10) {
                const dvec3 at = flat * std::cos(glm::radians(double(deg))) + up * std::sin(glm::radians(double(deg)));
                ImVec2 l, rr;
                if (glm::dot(at, nose) > 0.93 && spot(at - side * (deg ? 0.07 : 0.22), l) && spot(at + side * (deg ? 0.07 : 0.22), rr)) d->AddLine(l, rr, deg ? dim : on, 1);
            }
        }
        d->AddCircle({x, y}, 70, dim);
        d->AddCircleFilled({x + float(stick.x) * 70, y + float(stick.y) * 70}, 4, on);
    }
    float py = y - 90;
    const float left = x - 380;
    snprintf(s, sizeof s, "%.0f m/s   up %+.1f m/s", r.speed, r.vertical);
    line(left, py, on, s);
    if (r.airspeed > 0.5 && w.air(f.pos) > 1e-4) {
        snprintf(s, sizeof s, "air %.0f m/s  AoA %+.1f  q %.1f kPa", r.airspeed, r.aoa, r.q / 1e3);
        line(left, py, on, s);
    }
    snprintf(s, sizeof s, "throttle %.0f%%   thrust %.1f kN", v->helm.throttle * 100, r.thrust_n / 1e3);
    line(left, py, on, s);
    snprintf(s, sizeof s, "propellant %.0f kg (%.0f%%)   mass %.1f t", r.propellant_kg, r.propellant_share * 100, r.mass / 1e3);
    line(left, py, r.propellant_share < 0.1 ? warn : on, s);
    snprintf(s, sizeof s, "felt %.2f g   gravity gen %s", r.felt_g, r.gravity ? "ON" : "off");
    line(left, py, on, s);
    py = y - 90;
    const float right = x + 230;
    line(right, py, on, (std::string(v->parked() ? "PARKED" : v->landed() ? "on the ground" : metres(r.clearance) + " over ground") + ", " + r.body).c_str());
    snprintf(s, sizeof s, "power %.0f / %.0f kW   battery %+.0f kW", r.generated_w / 1e3, r.demand_w / 1e3, -r.battery_w / 1e3);
    line(right, py, r.demand_w > r.generated_w + std::max(0.0, r.battery_w) + 1 ? warn : on, s);
    if (r.route) {
        snprintf(s, sizeof s, "ROUTE %s %s  %s to go  ETA %s%s", r.route->kind.c_str(), r.route->phase.c_str(), metres(r.route->remaining_m).c_str(), clock(r.route->eta_s).c_str(),
                 r.route->spool_left_s > 0 ? ("  spool " + clock(r.route->spool_left_s)).c_str() : "");
        line(right, py, r.route->phase == "dropped" ? bad : on, s);
    } else line(right, py, dim, "no route (J: jump)");
    snprintf(s, sizeof s, "assist %s   attitude %s", v->helm.assist ? "on" : "OFF", r.wheels ? "wheels" : r.surfaces ? "surfaces only" : "NONE");
    line(right, py, v->helm.assist ? on : warn, s);
    if (!r.envelope.empty()) line(right, py, bad, ("ENVELOPE  " + r.envelope).c_str());
    int shown = 0;
    for (const auto& a : r.alerts) {
        if (shown++ >= 4) break;
        snprintf(s, sizeof s, "%s %s%s", a.code.c_str(), a.subject.c_str(), std::isfinite(a.timer_s) ? ("  " + clock(a.timer_s)).c_str() : "");
        line(right, py, bad, s);
    }
    py = size.y - 70;
    const char* keys = "W S: throttle  mouse: pitch, yaw  A D: yaw  Q E: roll  C: assist  F: flaps  L: gear  G: gravity  J: jump  T: outside  X: stand up";
    line(x - ImGui::CalcTextSize(keys).x / 2, py, dim, keys);
}
