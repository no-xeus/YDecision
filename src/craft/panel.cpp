#include "panel.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>

namespace craft {

namespace {

const std::set<std::string>& component_values() {
    static const std::set<std::string> v = {"on", "powered", "working", "level", "temp", "fill", "condition", "output", "draw", "generated"};
    return v;
}
const std::set<std::string>& room_values() { static const std::set<std::string> v = {"pressure", "room_temp", "o2", "co2"}; return v; }
const std::set<std::string>& plain_values() {
    static const std::set<std::string> v = {"generated_w", "demand_w", "served_w", "battery_w", "battery", "alerts", "time",
                                            "airspeed", "altitude", "clearance", "vertical_speed", "heading", "pitch", "roll", "aoa",
                                            "g", "q", "mass", "thrust", "propellant", "outside_pa", "speed", "seated", "weight_on_wheels",
                                            "clock_s", "clock_m"};
    return v;
}

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}
std::vector<std::string> split(const std::string& s, char c) {
    std::vector<std::string> out(1);
    for (char x : s) { if (x == c) out.emplace_back(); else out.back() += x; }
    return out;
}
bool is_number(const std::string& s, double& v) {
    if (s.empty()) return false;
    char* end = nullptr;
    v = std::strtod(s.c_str(), &end);
    return end && *end == 0 && std::isfinite(v);
}

std::string term_text(const Term& t) {
    std::string s = (t.negate ? "!" : "") + t.name + (t.subject.empty() ? "" : ":" + t.subject);
    if (!t.op.empty()) {
        char b[32];
        std::snprintf(b, sizeof b, "%g", t.value);
        s += t.op + b;
    }
    return s;
}

}  // namespace

std::optional<Expression> parse_expression(const Definition& d, const std::string& text, std::string& why) {
    Expression e;
    e.text = text;
    if (trim(text).empty()) return e;
    for (const std::string& alt : split(text, '|')) {
        std::vector<Term> all;
        for (std::string raw : split(alt, '&')) {
            raw = trim(raw);
            if (raw.empty()) { why = "PANEL_EXPR: empty term in '" + text + "'"; return std::nullopt; }
            Term t;
            if (raw[0] == '!') t.negate = true, raw = trim(raw.substr(1));
            for (const char* op : {"<=", ">=", "==", "!=", "<", ">"}) {
                const size_t k = raw.find(op);
                if (k == std::string::npos) continue;
                t.op = op;
                if (!is_number(trim(raw.substr(k + t.op.size())), t.value)) {
                    why = "PANEL_EXPR: '" + raw + "' compares with something not a number";
                    return std::nullopt;
                }
                raw = trim(raw.substr(0, k));
                break;
            }
            if (is_number(raw, t.constant)) { t.name = "number"; all.push_back(t); continue; }
            const size_t colon = raw.find(':');
            t.name = trim(raw.substr(0, colon));
            if (colon != std::string::npos) t.subject = trim(raw.substr(colon + 1));
            auto need = [&](const char* kind) {
                if (t.subject.empty()) { why = "PANEL_EXPR: '" + t.name + "' needs a " + kind + " (" + t.name + ":id)"; return false; }
                t.index = d.find(kind, t.subject);
                if (t.index < 0) { why = "PANEL_REF: no " + std::string(kind) + " '" + t.subject + "' in '" + text + "'"; return false; }
                return true;
            };
            bool ok = true;
            if (component_values().count(t.name)) ok = need("component");
            else if (room_values().count(t.name)) ok = need("compartment");
            else if (t.name == "joint") ok = need("joint");
            else if (t.name == "open" || t.name == "shut") ok = need("opening");
            else if (t.name == "control" || t.name == "guard") ok = need("control");
            else if (t.name == "running" || t.name == "done") ok = need("procedure");
            else if (t.name == "switch" || t.name == "alert") {
                if (t.subject.empty()) { why = "PANEL_EXPR: '" + t.name + "' needs a name (" + t.name + ":name)"; return std::nullopt; }
            } else if (plain_values().count(t.name)) {
                if (!t.subject.empty()) { why = "PANEL_EXPR: '" + t.name + "' takes no subject"; return std::nullopt; }
            } else {
                why = "PANEL_EXPR: unknown value '" + t.name + "' in '" + text + "'";
                return std::nullopt;
            }
            if (!ok) return std::nullopt;
            all.push_back(t);
        }
        e.any.push_back(all);
    }
    return e;
}

double value(const Scope& at, const Term& t) {
    const Definition& d = at.d;
    const State& s = at.s;
    const Snapshot& sn = at.sn;
    const Flight& f = at.f;
    const std::string& n = t.name;
    if (n == "number") return t.constant;
    if (component_values().count(n)) {
        const Component& c = d.components[size_t(t.index)];
        const auto it = s.components.find(c.id);
        const bool have = size_t(t.index) < sn.parts.size();
        if (it == s.components.end()) return 0;
        const State::Part& p = it->second;
        if (n == "on") return p.on;
        if (n == "powered") return have && sn.parts[size_t(t.index)].powered;
        if (n == "working") return have && sn.parts[size_t(t.index)].working;
        if (n == "level") return p.level;
        if (n == "temp") return p.temp_k;
        if (n == "fill") return p.fill;
        if (n == "condition") return p.condition;
        if (n == "output") return have ? sn.parts[size_t(t.index)].output : 0;
        if (n == "draw") return have ? sn.parts[size_t(t.index)].draw_w : 0;
        if (n == "generated") return have ? sn.parts[size_t(t.index)].generated_w : 0;
    }
    if (room_values().count(n)) {
        if (size_t(t.index) >= sn.rooms.size()) return 0;
        const auto& r = sn.rooms[size_t(t.index)];
        return n == "pressure" ? r.pressure_pa : n == "room_temp" ? r.temp_k : n == "o2" ? r.pp_o2 : r.pp_co2;
    }
    if (n == "joint") {
        const auto it = s.joints.find(d.joints[size_t(t.index)].id);
        return it == s.joints.end() ? d.joints[size_t(t.index)].rest : it->second;
    }
    if (n == "open" || n == "shut") {
        const auto it = s.openings.find(d.openings[size_t(t.index)].id);
        const double pos = it == s.openings.end() ? 0 : it->second.pos, target = it == s.openings.end() ? 0 : it->second.target;
        return n == "open" ? pos : (pos <= 0 && target <= 0 ? 1 : 0);
    }
    if (n == "control" || n == "guard") {
        const std::string& id = d.controls[size_t(t.index)].id;
        const auto it = s.controls.find(n == "guard" ? id + ".guard" : id);
        return it == s.controls.end() ? (n == "guard" ? 0 : d.controls[size_t(t.index)].initial) : it->second;
    }
    if (n == "switch") { const auto it = s.switches.find(t.subject); return it != s.switches.end() && it->second; }
    if (n == "alert") return double(std::count_if(sn.alerts.begin(), sn.alerts.end(), [&](const Alert& a) { return a.code == t.subject; }));
    if (n == "running") return at.panel && at.panel->running().active && at.panel->running().procedure == t.index;
    if (n == "done") return at.panel && at.panel->current(at, t.index) >= int(d.procedures[size_t(t.index)].steps.size());
    if (n == "generated_w") return sn.generated_w;
    if (n == "demand_w") return sn.demand_w;
    if (n == "served_w") return sn.served_w;
    if (n == "battery_w") return sn.battery_w;
    if (n == "battery") {
        double cap = 0, have = 0;
        for (size_t i = 0; i < d.components.size(); ++i) {
            const auto& ty = d.type_of(d.components[i]);
            if (ty.family != "battery") continue;
            const double c = d.components[i].cap(ty, "capacity_j");
            cap += c, have += c * s.fill(d, int(i));
        }
        return cap > 0 ? have / cap : 0;
    }
    if (n == "alerts") return double(sn.alerts.size());
    if (n == "time") return s.time_s;
    if (n == "clock_s") return std::fmod(s.time_s, 60.0);            // the ship's clock: seconds hand
    if (n == "clock_m") return std::fmod(s.time_s / 60.0, 60.0);     // minutes hand
    if (n == "airspeed") return f.airspeed;
    if (n == "altitude") return f.altitude;
    if (n == "clearance") return f.clearance;
    if (n == "vertical_speed") return f.vertical_speed;
    if (n == "heading") return f.heading;
    if (n == "pitch") return f.pitch;
    if (n == "roll") return f.roll;
    if (n == "aoa") return f.aoa;
    if (n == "g") return f.g;
    if (n == "q") return f.q;
    if (n == "mass") return f.mass;
    if (n == "thrust") return f.thrust;
    if (n == "propellant") return f.propellant;
    if (n == "outside_pa") return f.outside_pa;
    if (n == "speed") return f.speed;
    if (n == "seated") return f.seated;
    if (n == "weight_on_wheels") return f.weight_on_wheels;
    return 0;
}

static bool term_holds(const Scope& at, const Term& t) {
    const double v = value(at, t);
    bool r;
    if (t.op.empty()) r = v != 0;
    else if (t.op == "<") r = v < t.value;
    else if (t.op == "<=") r = v <= t.value;
    else if (t.op == ">") r = v > t.value;
    else if (t.op == ">=") r = v >= t.value;
    else if (t.op == "==") r = std::abs(v - t.value) < 1e-9;
    else r = std::abs(v - t.value) >= 1e-9;
    return t.negate ? !r : r;
}

bool holds(const Scope& at, const Expression& e, std::string* why) {
    if (e.empty()) return true;
    std::string first;
    for (const auto& all : e.any) {
        bool ok = true;
        for (const Term& t : all)
            if (!term_holds(at, t)) {
                if (first.empty()) first = term_text(t);
                ok = false;
                break;
            }
        if (ok) return true;
    }
    if (why) *why = first;
    return false;
}

double number(const Scope& at, const Expression& e) {
    if (e.any.size() == 1 && e.any[0].size() == 1 && e.any[0][0].op.empty() && !e.any[0][0].negate) return value(at, e.any[0][0]);
    return holds(at, e) ? 1 : 0;
}

// ---- ownership: a part is on only while every effect that owns it holds

static void owned(const Definition& d, const State& s, std::map<int, bool>& parts, std::map<std::string, bool>& switches) {
    for (const Control& c : d.controls) {
        const auto it = s.controls.find(c.id);
        const int pos = it == s.controls.end() ? c.initial : it->second;
        for (const Effect& f : c.effects) {
            const bool on = std::find(f.when.begin(), f.when.end(), pos) != f.when.end();
            if (f.kind == "part" && f.target >= 0) parts.try_emplace(f.target, true).first->second &= on;
            if (f.kind == "switch") switches.try_emplace(f.name, true).first->second &= on;
        }
    }
}

void apply_controls(const Definition& d, State& s) {
    std::map<int, bool> parts;
    std::map<std::string, bool> switches;
    owned(d, s, parts, switches);
    for (const auto& [i, on] : parts) s.components[d.components[size_t(i)].id].on = on;
    for (const auto& [k, on] : switches) s.switches[k] = on;
}

void check_panel(const Definition& d, std::vector<Diagnostic>& out) {
    auto expr = [&](const std::string& text, const std::string& path) {
        std::string why;
        if (parse_expression(d, text, why)) return;
        const size_t colon = why.find(':');
        out.push_back({why.substr(0, colon), path, trim(why.substr(colon + 1)), d.file, 0, 0, true});
    };
    for (size_t i = 0; i < d.joints.size(); ++i) {
        const Joint& j = d.joints[i];
        const std::string path = "joints[" + std::to_string(i) + "]";
        if (j.shows < 0 && j.reads.empty()) continue;
        if (!j.reads.empty()) {
            expr(j.reads, path + ".reads.value");
            expr(j.power, path + ".reads.power");
            for (size_t k = 1; k < j.scale.size(); ++k)
                if (!(j.scale[k].x > j.scale[k - 1].x))
                    out.push_back({"FOLLOW_SCHEDULE", path + ".reads.scale", "values must increase", d.file, 0, 0, true});
        }
        if (j.shows >= 0 && !j.reads.empty())
            out.push_back({"PANEL_OWNER", path, "'" + j.id + "' both shows a control and reads a gauge", d.file, 0, 0, true});
        bool opening = false;
        for (const auto& o : d.openings) opening |= o.joint == int(i);
        if (j.actuator >= 0 || !j.control.empty() || !j.input.empty() || j.follows >= 0 || opening)
            out.push_back({"PANEL_OWNER", path, "'" + j.id + "' is posed by its panel and cannot also be driven", d.file, 0, 0, true});
    }
    for (size_t i = 0; i < d.controls.size(); ++i) expr(d.controls[i].enable, "controls[" + std::to_string(i) + "].enable");
    for (size_t i = 0; i < d.indicators.size(); ++i) {
        expr(d.indicators[i].when, "indicators[" + std::to_string(i) + "].when");
        expr(d.indicators[i].power, "indicators[" + std::to_string(i) + "].power");
    }
    for (size_t i = 0; i < d.displays.size(); ++i) expr(d.displays[i].power, "displays[" + std::to_string(i) + "].power");
    for (size_t i = 0; i < d.procedures.size(); ++i)
        for (size_t k = 0; k < d.procedures[i].steps.size(); ++k) {
            const std::string path = "procedures[" + std::to_string(i) + "].steps[" + std::to_string(k) + "]";
            expr(d.procedures[i].steps[k].needs, path + ".needs");
            expr(d.procedures[i].steps[k].done, path + ".done");
        }
}

// ---- the panel at work

Panel::Panel(const Definition& d) : d_(d) {
    auto parsed = [&](const std::string& t) {
        std::string why;
        auto e = parse_expression(d, t, why);
        return e ? *e : Expression{};   // load() refused a definition whose expressions do not parse
    };
    for (const auto& c : d.controls) enable_.push_back(parsed(c.enable));
    for (const auto& x : d.indicators) when_.push_back(parsed(x.when)), lamp_power_.push_back(parsed(x.power));
    for (const auto& x : d.displays) screen_power_.push_back(parsed(x.power));
    for (const auto& j : d.joints) reads_.push_back(parsed(j.reads)), gauge_power_.push_back(parsed(j.power));
    for (const auto& p : d.procedures) {
        needs_.emplace_back(), done_.emplace_back();
        for (const auto& s : p.steps) needs_.back().push_back(parsed(s.needs)), done_.back().push_back(parsed(s.done));
    }
    lamps_.assign(d.indicators.size(), 0);
    screens_.assign(d.displays.size(), 0);
    held_.assign(d.controls.size(), 0);
}

int Panel::position(const State& s, int c) const {
    const auto it = s.controls.find(d_.controls[size_t(c)].id);
    return it == s.controls.end() ? d_.controls[size_t(c)].initial : it->second;
}
bool Panel::guard(const State& s, int c) const {
    const auto it = s.controls.find(d_.controls[size_t(c)].id + ".guard");
    return it != s.controls.end() && it->second;
}
int Panel::page(const State& s, int i) const {
    const Display& x = d_.displays[size_t(i)];
    if (x.pages.empty()) return 0;
    return x.page_control >= 0 ? position(s, x.page_control) % int(x.pages.size()) : 0;
}

std::optional<double> Panel::command(const State& s, const std::string& input) const {
    for (size_t c = 0; c < d_.controls.size(); ++c)
        for (const Effect& e : d_.controls[c].effects)
            if (e.kind == "command" && e.name == input) {
                const int n = int(d_.controls[c].positions.size());
                return n > 1 ? double(position(s, int(c))) / (n - 1) : 0.0;
            }
    return std::nullopt;
}
int Panel::owner(int component) const {
    for (size_t c = 0; c < d_.controls.size(); ++c)
        for (const Effect& e : d_.controls[c].effects)
            if (e.kind == "part" && e.target == component) return int(c);
    return -1;
}

std::string Panel::set(Systems& sys, const Flight& f, int c, int to) {
    const Control& k = d_.controls[size_t(c)];
    State& s = sys.edit_state();
    const Scope at{d_, s, sys.snapshot(), f, this};
    std::string why;
    // `enable` gates moving away from the initial position only: a switch can always be put back off.
    if (std::clamp(to, 0, int(k.positions.size()) - 1) != k.initial && !holds(at, enable_[size_t(c)], &why)) {
        events_.push_back({"refused", k.id, why, position(s, c)});
        return "REFUSED: " + k.id + " needs " + why;
    }
    to = std::clamp(to, 0, int(k.positions.size()) - 1);
    const int was = position(s, c);
    if (k.kind == "guarded") {
        if (to != k.initial && !guard(s, c)) s.controls[k.id + ".guard"] = 1, events_.push_back({"guard", k.id, "lifted", 1});
        if (to == k.initial && guard(s, c)) s.controls[k.id + ".guard"] = 0, events_.push_back({"guard", k.id, "shut", 0});
    }
    if (to == was && !(k.momentary && to != k.initial)) return k.id + " " + k.positions[size_t(to)];
    s.controls[k.id] = to;
    events_.push_back({k.kind == "button" ? "button" : "switch", k.id, k.positions[size_t(to)], to});
    if (k.momentary) {
        held_[size_t(c)] = 0.25;
        press(sys, f, c);
    }
    effects(sys);
    return k.id + " " + k.positions[size_t(to)];
}

std::string Panel::operate(Systems& sys, const Flight& f, int c, int dir) {
    const Control& k = d_.controls[size_t(c)];
    const State& s = sys.state();
    const int n = int(k.positions.size()), pos = position(s, c);
    if (k.kind == "guarded") {
        // Guard shut: lift it. Lifted, off: switch on. On: switch off, and the guard comes down over it.
        if (!guard(s, c) && pos == k.initial) {
            const Scope at{d_, s, sys.snapshot(), f, this};
            std::string why;
            if (!holds(at, enable_[size_t(c)], &why)) return events_.push_back({"refused", k.id, why, pos}), "REFUSED: " + k.id + " needs " + why;
            sys.edit_state().controls[k.id + ".guard"] = 1;
            events_.push_back({"guard", k.id, "lifted", 1});
            return k.id + " guard lifted";
        }
        if (dir < 0 && pos == k.initial) {
            sys.edit_state().controls[k.id + ".guard"] = 0;
            events_.push_back({"guard", k.id, "shut", 0});
            return k.id + " guard shut";
        }
        return set(sys, f, c, pos == k.initial ? (k.initial == 0 ? 1 : 0) : k.initial);
    }
    if (k.momentary) return set(sys, f, c, k.initial == 0 ? 1 : 0);
    if (n == 2) return set(sys, f, c, 1 - pos);
    if (k.kind == "rotary") return set(sys, f, c, ((pos + dir) % n + n) % n);
    return set(sys, f, c, std::clamp(pos + dir, 0, n - 1));
}

void Panel::press(Systems& sys, const Flight& f, int c) {
    for (const Effect& e : d_.controls[size_t(c)].effects) {
        if (e.kind != "procedure" || e.target < 0) continue;
        if (run_.active && run_.procedure == e.target) stop("stopped by the pilot");
        else run(sys, f, e.target);
    }
}

void Panel::effects(Systems& sys) {
    std::map<int, bool> parts;
    std::map<std::string, bool> switches;
    owned(d_, sys.state(), parts, switches);
    for (const auto& [i, on] : parts) {
        const std::string& id = d_.components[size_t(i)].id;
        if (sys.state().components.at(id).on != on) sys.set_on(id, on);
    }
    for (const auto& [k, on] : switches) {
        const auto it = sys.state().switches.find(k);
        if (it == sys.state().switches.end() || it->second != on) sys.set_switch(k, on);
    }
}

void Panel::pose(Systems& sys, const Scope& at, double dt) {
    State& s = sys.edit_state();
    for (size_t j = 0; j < d_.joints.size(); ++j) {
        const Joint& jt = d_.joints[j];
        if (jt.shows >= 0) {
            const double v = jt.shows_guard ? (guard(s, jt.shows) ? 1 : 0) : position(s, jt.shows);
            s.joints[jt.id] = std::clamp(jt.rest + jt.gain * v, jt.lo, jt.hi);
            continue;
        }
        if (jt.reads.empty()) continue;
        double target = jt.off;
        if (holds(at, gauge_power_[j]) && !jt.scale.empty()) {
            const double x = number(at, reads_[j]);
            const auto& sc = jt.scale;
            if (x <= sc.front().x) target = sc.front().y;
            else if (x >= sc.back().x) target = sc.back().y;
            else
                for (size_t k = 1; k < sc.size(); ++k)
                    if (x <= sc[k].x) {
                        const double u = (x - sc[k - 1].x) / (sc[k].x - sc[k - 1].x);
                        target = sc[k - 1].y + (sc[k].y - sc[k - 1].y) * u;
                        break;
                    }
        }
        target = std::clamp(target, jt.lo, jt.hi);
        double& v = s.joints.try_emplace(jt.id, jt.rest).first->second;
        v = jt.rate > 0 ? (v < target ? std::min(target, v + jt.rate * dt) : std::max(target, v - jt.rate * dt)) : target;
    }
}

void Panel::step(Systems& sys, const Flight& f, double dt) {
    for (size_t c = 0; c < d_.controls.size(); ++c) {
        if (held_[c] <= 0) continue;
        held_[c] -= dt;
        if (held_[c] <= 0) sys.edit_state().controls[d_.controls[c].id] = d_.controls[c].initial;
    }
    effects(sys);
    advance(sys, f, dt);
    const Scope at{d_, sys.state(), sys.snapshot(), f, this};
    pose(sys, at, dt);
    for (size_t i = 0; i < d_.indicators.size(); ++i) {
        const double lit = holds(at, lamp_power_[i]) && holds(at, when_[i]) ? 1 : 0;
        if (lit != lamps_[i]) events_.push_back({lit > 0 ? "lamp_on" : "lamp_off", d_.indicators[i].id, "", int(lit)});
        lamps_[i] = lit;
    }
    for (size_t i = 0; i < d_.displays.size(); ++i) screens_[i] = holds(at, screen_power_[i]);
}

// ---- procedures

bool Panel::step_done(const Scope& at, int p, int k) const {
    if (holds(at, done_[size_t(p)][size_t(k)])) return true;
    // Superseded: a later step sets the same control again (APU start ... APU off) and is done, with the step before it
    // done too (so the later step was reached, not merely true from the start: a cold APU is also off).
    const auto& st = d_.procedures[size_t(p)].steps;
    if (st[size_t(k)].control < 0) return false;
    for (size_t j = size_t(k) + 1; j < st.size(); ++j)
        if (st[j].control == st[size_t(k)].control)
            return (j == size_t(k) + 1 || step_done(at, p, int(j) - 1)) && step_done(at, p, int(j));
    return false;
}
int Panel::current(const Scope& at, int p) const {
    const int n = int(d_.procedures[size_t(p)].steps.size());
    for (int k = 0; k < n; ++k) if (!step_done(at, p, k)) return k;
    return n;
}
std::string Panel::waiting_for(const Scope& at, int p) const {
    const int k = current(at, p);
    if (k >= int(d_.procedures[size_t(p)].steps.size())) return "";
    std::string why;
    return holds(at, needs_[size_t(p)][size_t(k)], &why) ? "" : why;
}

std::string Panel::run(const Systems& sys, const Flight& f, int p) {
    if (p < 0 || size_t(p) >= d_.procedures.size()) return "NO_PROCEDURE";
    if (run_.active) return "RUNNING: " + d_.procedures[size_t(run_.procedure)].id;
    const Scope at{d_, sys.state(), sys.snapshot(), f, this};
    run_ = {};
    run_.procedure = p, run_.active = true, run_.step = current(at, p);
    run_.status = d_.procedures[size_t(p)].name.empty() ? d_.procedures[size_t(p)].id : d_.procedures[size_t(p)].name;
    events_.push_back({"step", d_.procedures[size_t(p)].id, "started", run_.step});
    return "";
}

void Panel::stop(const std::string& why) {
    if (!run_.active) return;
    run_.active = false;
    run_.status = why;
    events_.push_back({"failed", d_.procedures[size_t(run_.procedure)].id, why, run_.step});
}

void Panel::advance(Systems& sys, const Flight& f, double dt) {
    if (!run_.active) return;
    const Procedure& p = d_.procedures[size_t(run_.procedure)];
    const Scope at{d_, sys.state(), sys.snapshot(), f, this};
    run_.pace -= dt;
    // Steps already complete (by hand, or as the ship stands) are passed over in order.
    while (run_.step < int(p.steps.size()) && step_done(at, run_.procedure, run_.step)) {
        ++run_.step, run_.waited = 0;
        if (run_.step < int(p.steps.size())) events_.push_back({"step", p.id, p.steps[size_t(run_.step)].text, run_.step});
    }
    if (run_.step >= int(p.steps.size())) {
        run_.active = false, run_.finished = true;
        run_.status = (p.name.empty() ? p.id : p.name) + " complete";
        events_.push_back({"finished", p.id, run_.status, run_.step});
        return;
    }
    const ProcedureStep& st = p.steps[size_t(run_.step)];
    run_.waited += dt;
    std::string why;
    if (!holds(at, needs_[size_t(run_.procedure)][size_t(run_.step)], &why)) {
        run_.status = st.text + ": waiting for " + why;
        if (run_.waited > st.wait_s) {
            run_.failed = true;
            stop(st.text + ": " + why + " not met");
        }
        return;
    }
    if (st.control >= 0 && position(sys.state(), st.control) != st.position) {
        if (run_.pace > 0) return;
        const std::string r = set(sys, f, st.control, st.position);
        run_.pace = pace_s;
        run_.status = st.text;
        if (r.rfind("REFUSED", 0) == 0) { run_.failed = true; stop(st.text + ": " + r); }
        return;
    }
    holds(at, done_[size_t(run_.procedure)][size_t(run_.step)], &why);
    run_.status = st.text + ": waiting for " + why;
    if (run_.waited > st.wait_s) {
        run_.failed = true;
        stop(st.text + ": " + why + " not reached");
    }
}

}  // namespace craft
