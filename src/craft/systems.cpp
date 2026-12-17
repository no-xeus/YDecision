#include "systems.h"
#include "joints.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace craft {

namespace {

constexpr double R = 8.314462618, SIGMA = 5.670374419e-8, ATM = 101325, GAMMA = 1.4;
// Molar mass and constant-volume heat capacity per species: O2, N2, CO2, H2O.
constexpr double MOLAR[4] = {0.031998, 0.028014, 0.04401, 0.018015};
constexpr double CV[4] = {659, 743, 655, 1400};

double* species(State::Gas& g, int k) { return k == 0 ? &g.o2_kg : k == 1 ? &g.n2_kg : k == 2 ? &g.co2_kg : &g.water_kg; }
double moles(const State::Gas& g) { return g.o2_kg / MOLAR[0] + g.n2_kg / MOLAR[1] + g.co2_kg / MOLAR[2] + g.water_kg / MOLAR[3]; }
double mass(const State::Gas& g) { return g.o2_kg + g.n2_kg + g.co2_kg + g.water_kg; }
double heat_capacity(const State::Gas& g) { return g.o2_kg * CV[0] + g.n2_kg * CV[1] + g.co2_kg * CV[2] + g.water_kg * CV[3]; }
double box_area(const dvec3& s) { return 2 * (s.x * s.y + s.y * s.z + s.z * s.x); }

// Union-find islands over one network's connections, joining only components that pass it.
struct Islands {
    std::vector<int> up;
    int root(int i) { while (up[size_t(i)] != i) i = up[size_t(i)] = up[size_t(up[size_t(i)])]; return i; }
};

int priority(const ComponentType& t, const Component& c) {
    if (c.params.count("priority")) return int(c.params.at("priority"));
    if (t.caps.count("priority")) return int(t.caps.at("priority"));
    const std::string& f = t.family;
    if (f == "oxygen_recycler" || f == "air_handler") return 0;
    if (f == "computer" || f == "sensor") return 1;
    if (f == "valve" || f == "pump" || f == "actuator" || f == "hydraulic_pump" || f == "distributor") return 2;
    if (f == "thruster") return 3;
    if (f == "gravity_generator") return 5;
    return 4;
}

}  // namespace

const char* name(Air a) {
    switch (a) {
        case Air::Ok: return "ok";
        case Air::Vacuum: return "vacuum";
        case Air::Hypoxic: return "hypoxic";
        case Air::Hyperoxic: return "hyperoxic";
        case Air::Carbon_dioxide: return "carbon_dioxide";
        case Air::Cold: return "cold";
        case Air::Hot: return "hot";
    }
    return "?";
}

Systems::Systems(const Definition& d, State s, Tuning t) : d_(d), s_(std::move(s)), t_(t) {
    for (const auto& c : d_.components) part_.push_back(&s_.components[c.id]);
    for (const auto& c : d_.compartments) {
        gas_.push_back(c.pressurised ? &s_.compartments[c.id] : nullptr);
        volume_.push_back(c.volume());
    }
    for (const auto& o : d_.openings) s_.openings.emplace(o.id, State::Door{});
    for (const auto& m : d_.structure) structure_c_ += m.mass_kg * t_.part_cp;
    if (structure_c_ <= 0) structure_c_ = 0.3 * mass_properties(d_).mass_kg * t_.part_cp;   // no structure listed
    hull_area_ = t_.hull_area_share * 2 * (d_.length * d_.width + d_.width * d_.height + d_.height * d_.length);
    snap_.parts.resize(d_.components.size());
    snap_.rooms.resize(d_.compartments.size());
}

double Systems::stored_heat_j() const {
    double q = structure_c_ * s_.hull_temp_k;
    for (size_t i = 0; i < d_.components.size(); ++i) q += d_.type_of(d_.components[i]).mass_kg * t_.part_cp * part_[i]->temp_k;
    for (const auto* g : gas_) if (g) q += heat_capacity(*g) * g->temp_k;
    return q;
}

double Systems::gas_kg() const {
    double m = 0;
    for (const auto* g : gas_) if (g) m += mass(*g);
    return m;
}

std::string Systems::set_on(const std::string& id, bool on) {
    const int i = d_.find("component", id);
    if (i < 0) return "NO_COMPONENT";
    part_[size_t(i)]->on = on;
    if (!on && d_.type_of(d_.components[size_t(i)]).family == "reactor") part_[size_t(i)]->level = 0;   // scram
    return "";
}
void Systems::set_switch(const std::string& n, bool on) { s_.switches[n] = on; }
std::string Systems::set_condition(const std::string& id, double c) {
    const int i = d_.find("component", id);
    if (i < 0) return "NO_COMPONENT";
    part_[size_t(i)]->condition = std::clamp(c, 0.0, 1.0);
    return "";
}
std::string Systems::set_fill(const std::string& id, double fill) {
    const int i = d_.find("component", id);
    if (i < 0) return "NO_COMPONENT";
    const std::string& f = d_.type_of(d_.components[size_t(i)]).family;
    if (f != "tank" && f != "battery") return "NOT_A_STORE";
    part_[size_t(i)]->fill = std::clamp(fill, 0.0, 1.0);
    return "";
}
std::string Systems::replace(const std::string& id, const std::string& serial) {
    const int i = d_.find("component", id);
    if (i < 0) return "NO_COMPONENT";
    State::Part& p = *part_[size_t(i)];
    const int room = d_.components[size_t(i)].compartment;
    p.serial = serial;
    p.condition = 1;
    p.level = 0;
    p.temp_k = room >= 0 && gas_[size_t(room)] ? gas_[size_t(room)]->temp_k : s_.hull_temp_k;
    return "";
}
void Systems::set_occupants(const std::string& room, int n) {
    if (n > 0) s_.occupants[room] = n;
    else s_.occupants.erase(room);
}
std::string Systems::breach(const std::string& id, const std::string& room, double area) {
    if (d_.find("compartment", room) < 0) return "NO_COMPARTMENT";
    for (auto& b : s_.breaches) if (b.id == id) { b.area_m2 = area; return ""; }
    s_.breaches.push_back({id, room, area});
    return "";
}
void Systems::seal(const std::string& id) {
    s_.breaches.erase(std::remove_if(s_.breaches.begin(), s_.breaches.end(), [&](auto& b) { return b.id == id; }), s_.breaches.end());
}

std::string Systems::command(const std::string& id, bool open, bool force) {
    const int k = d_.find("opening", id);
    if (k < 0) return "NO_OPENING";
    const Opening& o = d_.openings[size_t(k)];
    if (open && o.seals && o.kind != "vent" && !force) {
        auto p = [&](int side) {
            if (side == EXTERIOR || !gas_[size_t(side)]) return -1.0;   // known only per step: use the last snapshot
            return snap_.rooms[size_t(side)].pressure_pa;
        };
        const double a = p(o.between[0]), b = p(o.between[1]);
        const double pa = a < 0 ? last_outside_ : a, pb = b < 0 ? last_outside_ : b;
        if (std::abs(pa - pb) > t_.interlock_pa) return "EQUALIZE";
    }
    s_.openings[id].target = open ? 1 : 0;
    return "";
}

std::string Systems::command_joint(const std::string& id, double v) {
    const int j = d_.find("joint", id);
    if (j < 0) return "NO_JOINT";
    if (d_.joints[size_t(j)].follows >= 0) return "FOLLOWS";
    if (!d_.joints[size_t(j)].input.empty()) return "INPUT";
    s_.joint_targets[id] = std::clamp(v, d_.joints[size_t(j)].lo, d_.joints[size_t(j)].hi);
    return "";
}
void Systems::set_obstacle(const std::string& id, const dvec3& lo, const dvec3& hi) {
    clear_obstacle(id);
    obstacles_.push_back({id, {lo, hi}});
}
void Systems::clear_obstacle(const std::string& id) {
    obstacles_.erase(std::remove_if(obstacles_.begin(), obstacles_.end(), [&](auto& o) { return o.first == id; }), obstacles_.end());
}
std::string Systems::remove(const std::string& id) {
    const int c = d_.find("component", id);
    if (c < 0) return "NO_COMPONENT";
    const Removal r = removal(d_, s_, c);
    if (!r.ok) return r.code + (r.blocked_by.empty() ? "" : ":" + r.blocked_by);
    State::Part& p = *part_[size_t(c)];
    p.serial.clear(), p.condition = 0, p.on = false, p.level = 0;
    return "";
}
std::string Systems::install(const std::string& id, const std::string& serial) {
    const int c = d_.find("component", id);
    if (c < 0) return "NO_COMPONENT";
    if (!part_[size_t(c)]->serial.empty()) return "NOT_REMOVED";
    const Removal r = removal(d_, s_, c);   // the same way in
    if (!r.ok) return r.code + (r.blocked_by.empty() ? "" : ":" + r.blocked_by);
    replace(id, serial);
    part_[size_t(c)]->on = true;
    return "";
}

bool Systems::quiet(const Controls& c) const {
    if (!s_.breaches.empty() || c.throttle > 0) return false;
    for (const auto& [k, v] : c.thruster) if (v > 0) return false;
    for (size_t i = 0; i < d_.components.size(); ++i) {
        const auto& f = d_.type_of(d_.components[i]).family;
        if (f == "thruster" && part_[i]->level > 0) return false;
        if (f == "reactor" && part_[i]->on && part_[i]->level > 0 && part_[i]->level < 1) return false;
    }
    for (const auto& [k, o] : s_.openings) if (o.pos != o.target) return false;
    for (const auto& [k, v] : s_.joint_targets) if (s_.joints.count(k) && s_.joints.at(k) != v) return false;
    return snap_.max_dp_pa < 50;
}

void Systems::step(const Controls& c, const Environment& e) { integrate(c, e, t_.dt); }

int Systems::advance(double seconds, const Controls& c, const Environment& e, int max_steps) {
    int n = 0;
    while (seconds > 1e-12 && n < max_steps) {
        const double h = std::min(quiet(c) ? t_.coarse_dt : t_.dt, seconds);
        integrate(c, e, h);
        seconds -= h;
        ++n;
    }
    return n;
}

void Systems::integrate(const Controls& ctl, const Environment& env, double dt) {
    const size_t N = d_.components.size(), M = d_.compartments.size();
    auto& L = s_.ledger;
    last_outside_ = env.pressure_pa;
    std::vector<const ComponentType*> T(N);
    for (size_t i = 0; i < N; ++i) T[i] = &d_.type_of(d_.components[i]);
    auto fam = [&](size_t i) -> const std::string& { return T[i]->family; };
    auto cap = [&](size_t i, const char* k, double f = 0) { return d_.components[i].cap(*T[i], k, f); };
    auto alive = [&](size_t i) { return part_[i]->condition > 0; };
    auto derate = [&](size_t i) {
        const double mx = T[i]->max_temp_k;
        if (mx <= 0) return 1.0;
        return std::clamp((mx - part_[i]->temp_k) / (mx * (1 - t_.derate_from)), 0.0, 1.0);
    };
    snap_ = Snapshot{};
    snap_.parts.resize(N);
    snap_.rooms.resize(M);
    auto& P = snap_.parts;

    // ---- Openings: who drives what (needed for actuator demand).
    std::vector<int> driving(N, 0);
    for (const auto& o : d_.openings) {
        const auto& st = s_.openings[o.id];
        if (o.drive >= 0 && st.pos != st.target) driving[size_t(o.drive)] = 1;
    }

    // ---- Power islands. Distributors pass only when on; isolators on a link must pass.
    auto passes_power = [&](size_t i) { return alive(i) && (fam(i) != "distributor" || part_[i]->on); };
    auto islands = [&](const std::string& net, auto&& passes, auto&& link_ok) {
        Islands u{std::vector<int>(N)};
        std::iota(u.up.begin(), u.up.end(), 0);
        for (const auto& c : d_.connections) {
            if (c.network != net || c.from < 0 || c.to < 0 || s_.broken.count(c.id)) continue;
            if (!passes(size_t(c.from)) || !passes(size_t(c.to)) || !link_ok(c)) continue;
            u.up[size_t(u.root(c.from))] = u.root(c.to);
        }
        std::vector<int> r(N);
        for (size_t i = 0; i < N; ++i) r[i] = u.root(int(i));
        return r;
    };
    const auto pw = islands("power", passes_power, [&](const Connection& c) { return c.isolator < 0 || passes_power(size_t(c.isolator)); });

    // Fuel for reactors comes first: it does not depend on power here (cells feed by pressure).
    auto passes_fluid = [&](size_t i, const std::vector<char>& powered) {
        if (!alive(i)) return false;
        if (fam(i) == "pump") return part_[i]->on && powered[i];
        if (fam(i) == "valve") {
            const auto f = T[i]->tags.count("fail") ? T[i]->tags.at("fail") : std::string("closed");
            if (powered[i]) return part_[i]->on;
            return f == "open" || (f == "as_is" && part_[i]->on);
        }
        return true;
    };
    std::vector<char> powered(N, 0);
    // Reactor fuel flows by tank pressure before the bus is solved: valves on that path pass when on.
    const auto fu = islands("reactor_fuel", [&](size_t i) { return alive(i) && (fam(i) != "valve" || part_[i]->on); },
                            [&](const Connection& c) { return c.isolator < 0 || (alive(size_t(c.isolator)) && part_[size_t(c.isolator)]->on); });
    auto fuel_tanks = [&](size_t r) {
        std::vector<size_t> out;
        for (size_t k = 0; k < N; ++k)
            if (fu[k] == fu[r] && fam(k) == "tank" && T[k]->tags.count("contents") && T[k]->tags.at("contents") == "reactor_fuel" && part_[k]->fill > 0) out.push_back(k);
        return out;
    };

    // Reactor start-up and availability.
    std::vector<double> avail(N, 0), floor_w(N, 0);
    for (size_t i = 0; i < N; ++i) {
        if (fam(i) != "reactor") continue;
        if (auto dv = T[i]->tags.find("driven_by"); dv != T[i]->tags.end()) {
            // A generator on an engine's shaft: as much as the engine turns, up to full at its idle; no fuel of its own.
            const int e = d_.find("component", dv->second);
            State::Part& p = *part_[i];
            double turn = 0;
            if (e >= 0) {
                const double idle = cap(size_t(e), "idle_share", 0), lv = part_[size_t(e)]->level;
                turn = idle > 0 ? std::clamp(lv / idle, 0.0, 1.0) : std::clamp(lv, 0.0, 1.0);
            }
            p.level = p.on && alive(i) ? turn : 0;
            avail[i] = cap(i, "output_w") * p.level * p.condition * derate(i);
            floor_w[i] = 0;
            continue;
        }
        const bool needs_fuel = cap(i, "fuel_kg_per_j") > 0;
        const bool fuelled = !needs_fuel || !fuel_tanks(i).empty();
        State::Part& p = *part_[i];
        if (p.on && alive(i) && fuelled) {
            const double start = cap(i, "start_s", 0);
            p.level = start > 0 ? std::min(1.0, p.level + dt / start) : 1.0;
        } else p.level = 0;
        avail[i] = cap(i, "output_w") * p.level * p.condition * derate(i);
        floor_w[i] = avail[i] > 0 ? cap(i, "min_share", 0) * avail[i] : 0;
    }

    // Thruster commands (their demand follows the command, so a cold engine can start).
    std::vector<double> command(N, 0);
    for (size_t i = 0; i < N; ++i) {
        if (fam(i) != "thruster") continue;
        double cmd = ctl.thruster.count(d_.components[i].id) ? ctl.thruster.at(d_.components[i].id) : ctl.throttle;
        cmd = std::clamp(cmd, 0.0, 1.0);
        if (cmd > 0) cmd = std::max(cmd, cap(i, "throttle_min", 0));
        command[i] = cmd;
    }
    bool firing = false;
    for (size_t i = 0; i < N; ++i) firing |= fam(i) == "thruster" && (command[i] > 0 || part_[i]->level > 0);
    // Demand and allocation per island.
    std::vector<double> draw(N, 0);
    std::vector<int> order;
    for (size_t i = 0; i < N; ++i) {
        const ComponentType& t = *T[i];
        if (t.power_w <= 0 && t.idle_w <= 0) continue;
        if (fam(i) == "reactor" || fam(i) == "battery") continue;
        if (!part_[i]->on || !alive(i)) continue;
        if (t.max_temp_k > 0 && part_[i]->temp_k >= t.max_temp_k) continue;   // tripped hot
        double a = 1;
        if (fam(i) == "thruster")   // an engine with an idle draws its starter's full power until lit, then its idle draw
            a = cap(i, "idle_share", 0) > 0 ? (part_[i]->level < cap(i, "idle_share", 0) ? 1 : 0) : std::max(part_[i]->level, command[i]);
        else if (fam(i) == "gravity_generator") a = s_.switches["gravity"] ? 1 : 0;
        else if (fam(i) == "oxygen_recycler") a = s_.switches["oxygen_recycling"] ? 1 : 0;
        else if (fam(i) == "actuator") a = driving[i];
        else if (fam(i) == "jump_drive") a = s_.route && s_.route->kind == "jump" && s_.route->phase == "spool" ? 1 : 0;   // full power while spooling
        else if (fam(i) == "pump" && std::any_of(T[i]->ports.begin(), T[i]->ports.end(), [](const Port& p) { return p.network == "propellant"; }))
            a = firing ? 1 : 0;   // feed pumps run while an engine fires
        draw[i] = t.idle_w + std::max(0.0, t.power_w - t.idle_w) * a;
        if (draw[i] > 0) order.push_back(int(i));
    }
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        return priority(*T[size_t(a)], d_.components[size_t(a)]) < priority(*T[size_t(b)], d_.components[size_t(b)]);
    });
    std::vector<double> reactor_gen(N, 0), batt_flow(N, 0);   // batt_flow > 0 discharge
    std::vector<char> live(N, 0);   // power islands with a source, by root
    std::vector<int> roots;
    for (size_t i = 0; i < N; ++i) if (std::find(roots.begin(), roots.end(), pw[i]) == roots.end()) roots.push_back(pw[i]);
    for (int r : roots) {
        double R_av = 0, R_floor = 0, B_out = 0, B_in = 0, dist = 0;
        bool has_dist = false;
        for (size_t i = 0; i < N; ++i) {
            if (pw[i] != r) continue;
            if (fam(i) == "reactor") R_av += avail[i], R_floor += floor_w[i];
            if (fam(i) == "battery" && alive(i) && part_[i]->on) {
                const double capj = cap(i, "capacity_j"), mx = cap(i, "max_power_w") * part_[i]->condition, eff = cap(i, "efficiency", 1);
                B_out += std::min(mx, part_[i]->fill * capj / dt);
                B_in += std::min(mx, (1 - part_[i]->fill) * capj / (dt * eff));
            }
            if (fam(i) == "distributor" && passes_power(i)) has_dist = true, dist += cap(i, "max_power_w") * part_[i]->condition;
        }
        double supply = R_av + B_out;
        if (has_dist) supply = std::min(supply, dist);
        double served = 0;
        for (int k : order) {
            if (pw[size_t(k)] != r) continue;
            snap_.demand_w += draw[size_t(k)];
            if (served + draw[size_t(k)] <= supply * (1 + 1e-12)) served += draw[size_t(k)], powered[size_t(k)] = 1;
        }
        // Idle consumers drawing nothing now are still energised when their island has supply to spare.
        for (size_t i = 0; i < N; ++i)
            if (pw[i] == r && draw[i] == 0 && (T[i]->power_w > 0 || T[i]->idle_w > 0) && fam(i) != "reactor" && fam(i) != "battery"
                && part_[i]->on && alive(i) && supply > served) powered[i] = 1;
        double gen = std::max(std::min(served, R_av), R_floor);
        double surplus = gen - served, charge = 0, dump = 0, discharge = 0;
        if (surplus > 0) charge = std::min(surplus, B_in), dump = surplus - charge;
        else discharge = std::min(-surplus, B_out);
        // Share among sources by what each can give.
        for (size_t i = 0; i < N; ++i) {
            if (pw[i] != r) continue;
            if (fam(i) == "reactor" && R_av > 0) reactor_gen[i] = gen * avail[i] / R_av;
            if (fam(i) == "battery" && alive(i) && part_[i]->on) {
                const double capj = cap(i, "capacity_j"), mx = cap(i, "max_power_w") * part_[i]->condition, eff = cap(i, "efficiency", 1);
                const double out_i = std::min(mx, part_[i]->fill * capj / dt), in_i = std::min(mx, (1 - part_[i]->fill) * capj / (dt * eff));
                if (discharge > 0 && B_out > 0) batt_flow[i] = discharge * out_i / B_out;
                if (charge > 0 && B_in > 0) batt_flow[i] = -charge * in_i / B_in;
            }
        }
        if (R_av + B_out > 0) live[size_t(r)] = 1;
        snap_.served_w += served;
        snap_.generated_w += gen;
        snap_.battery_w += discharge - charge;
        L["electric_generated_j"] += gen * dt;
        L["electric_served_j"] += served * dt;
        L["electric_dumped_j"] += dump * dt;
        // Dumped power is heat at the reactors.
        if (dump > 0 && R_av > 0)
            for (size_t i = 0; i < N; ++i) if (pw[i] == r && fam(i) == "reactor") P[i].heat_w += dump * avail[i] / R_av;
    }
    for (size_t i = 0; i < N; ++i) {
        if (powered[i]) P[i].powered = true, P[i].draw_w = draw[i], P[i].heat_w += draw[i];
        if (fam(i) == "reactor") {
            const double gen = reactor_gen[i], eff = cap(i, "efficiency", 1);
            P[i].output = gen;
            P[i].generated_w = gen;
            P[i].powered = avail[i] > 0;
            const double thermal = gen / eff;
            P[i].heat_w += thermal - gen;
            L["heat_reactor_j"] += (thermal - gen) * dt;
            double need = thermal * dt * cap(i, "fuel_kg_per_j");
            if (need > 0) {
                auto tanks = fuel_tanks(i);
                double have = 0;
                for (size_t k : tanks) have += part_[k]->fill * cap(k, "capacity_kg");
                need = std::min(need, have);
                for (size_t k : tanks) {
                    const double m = part_[k]->fill * cap(k, "capacity_kg");
                    part_[k]->fill = std::max(0.0, (m - need * m / have) / cap(k, "capacity_kg"));
                }
                L["reactor_fuel_kg"] += need;
            }
        }
        if (fam(i) == "battery" && batt_flow[i] != 0) {
            const double capj = cap(i, "capacity_j"), eff = cap(i, "efficiency", 1);
            if (batt_flow[i] > 0) {
                part_[i]->fill = std::max(0.0, part_[i]->fill - batt_flow[i] * dt / capj);
                L["battery_discharged_j"] += batt_flow[i] * dt;
            } else {
                const double in = -batt_flow[i];
                part_[i]->fill = std::min(1.0, part_[i]->fill + in * eff * dt / capj);
                L["battery_charged_j"] += in * dt;
                L["battery_loss_j"] += in * (1 - eff) * dt;
                P[i].heat_w += in * (1 - eff);
            }
            P[i].output = batt_flow[i];
            P[i].generated_w = std::max(0.0, batt_flow[i]);
            P[i].powered = true;
        }
        if (part_[i]->on && alive(i) && draw[i] > 0 && !powered[i]) snap_.alerts.push_back({"POWER_SHED", d_.components[i].id, 0, "no power"});
    }

    // ---- Propellant to thrusters.
    const auto pr = islands("propellant", [&](size_t i) { return passes_fluid(i, powered); },
                            [&](const Connection& c) { return c.isolator < 0 || passes_fluid(size_t(c.isolator), powered); });
    const auto poses = joint_poses(d_, s_);
    std::vector<size_t> thrusters;
    for (size_t i = 0; i < N; ++i) if (fam(i) == "thruster") thrusters.push_back(i);
    const double pfrac = std::min(1.0, env.pressure_pa / ATM);
    // Desired mass flow per island, then limit by tank contents and pump capacity.
    std::map<int, double> want, have, pump;
    for (size_t i = 0; i < N; ++i) {
        if (fam(i) == "tank" && T[i]->tags.count("contents") && T[i]->tags.at("contents") == "propellant") have[pr[i]] += part_[i]->fill * cap(i, "capacity_kg");
        if (fam(i) == "pump" && passes_fluid(i, powered)) pump[pr[i]] += cap(i, "flow_kg_s") * part_[i]->condition * derate(i);
    }
    std::vector<double> mdot(N, 0);
    for (size_t i : thrusters) {
        State::Part& p = *part_[i];
        const bool fed = have[pr[i]] > 0;
        const bool hot = T[i]->max_temp_k > 0 && p.temp_k >= T[i]->max_temp_k;
        const double spool = cap(i, "spool_s", 0), idle = cap(i, "idle_share", 0);
        // An engine with an idle needs power only for its starter: once lit it runs on its own (its shaft drives it).
        const bool lit = idle > 0 && p.level >= idle * (1 - 1e-9);
        const bool ok = p.on && alive(i) && fed && !hot && (T[i]->power_w <= 0 || powered[i] || lit);
        double cmd = command[i];
        if (!ok) {
            if (cmd > 0 && !fed) snap_.alerts.push_back({"NO_PROPELLANT", d_.components[i].id, 0, "no propellant reaches it"});
            cmd = 0;
        }
        if (idle > 0 && ok) {
            // Lit from on: the starter brings it to idle over start_s (throttle ignored); then it spools above idle.
            if (p.level < idle) p.level = std::min(idle, p.level + idle * dt / std::max(cap(i, "start_s", 0), 1e-6));
            else {
                const double want = std::max(cmd, idle);
                p.level = spool > 0 ? p.level + (want - p.level) * std::min(1.0, dt / spool) : want;
            }
        } else {
            p.level = spool > 0 ? p.level + (cmd - p.level) * std::min(1.0, dt / spool) : cmd;
            if (cmd == 0 && p.level < 1e-4) p.level = 0;
        }
        if (!ok) p.level = 0;
        mdot[i] = cap(i, "thrust_n") * p.level * p.condition * derate(i) / cap(i, "exhaust_velocity_m_s", 1);
        want[pr[i]] += mdot[i];
        P[i].working = ok;
    }
    for (size_t i : thrusters) {
        if (mdot[i] <= 0) continue;
        const int k = pr[i];
        // Pumps limit the flow; an island without a pump is pressure-fed. Contents limit it too.
        double scale = std::min(pump.count(k) ? pump[k] / want[k] : 1.0, have[k] / (want[k] * dt));
        scale = std::clamp(scale, 0.0, 1.0);
        mdot[i] *= scale;
        const double F = mdot[i] * cap(i, "exhaust_velocity_m_s", 1) * (1 - (1 - cap(i, "sea_level_share", 1)) * pfrac);
        const Component& c = d_.components[i];
        const Pose pose = part_pose(d_, poses, int(i));   // a vectored thruster turns with its joint
        P[i].output = F;
        P[i].force = glm::mat3_cast(pose.rot * c.rot) * dvec3(0, 0, -1) * F;
        snap_.thrust += P[i].force;
        snap_.torque += glm::cross(pose.apply(c.at + glm::mat3_cast(c.rot) * dvec3(0, 0.5 * T[i]->size.y, 0)), P[i].force);   // along its axis
        snap_.propellant_kg_s += mdot[i];
        if (T[i]->heat_w > 0) {
            const double h = T[i]->heat_w * (cap(i, "thrust_n") > 0 ? mdot[i] * cap(i, "exhaust_velocity_m_s", 1) / cap(i, "thrust_n") : 0);
            P[i].heat_w += h;
            L["heat_thruster_j"] += h * dt;
        }
    }
    // Draw propellant from each island's tanks in proportion to what they hold.
    std::map<int, double> used;
    for (size_t i : thrusters) used[pr[i]] += mdot[i] * dt;
    for (size_t i = 0; i < N; ++i) {
        if (fam(i) != "tank" || !T[i]->tags.count("contents") || T[i]->tags.at("contents") != "propellant") continue;
        const int k = pr[i];
        if (!used.count(k) || have[k] <= 0) continue;
        const double m = part_[i]->fill * cap(i, "capacity_kg");
        part_[i]->fill = std::max(0.0, (m - used[k] * m / have[k]) / cap(i, "capacity_kg"));
    }
    for (auto& [k, m] : used) L["propellant_kg"] += m;
    for (size_t i = 0; i < N; ++i)
        if (fam(i) == "pump" && passes_fluid(i, powered)) P[i].output = cap(i, "flow_kg_s") * part_[i]->condition;

    // ---- Working flags for the rest.
    for (size_t i = 0; i < N; ++i) {
        if (fam(i) == "thruster") continue;
        const bool needs_power = T[i]->power_w > 0 || T[i]->idle_w > 0;
        P[i].working = part_[i]->on && alive(i) && (!needs_power || powered[i] || fam(i) == "reactor" || fam(i) == "battery") && derate(i) > 0;
        if (fam(i) == "reactor") P[i].working = avail[i] > 0;
        P[i].derate = derate(i);
    }

    // ---- Gas: links between rooms and to the outside.
    struct Link { int a, b; double area; };   // b may be EXTERIOR
    std::vector<Link> links;
    auto side = [&](int r) { return r == EXTERIOR || !gas_[size_t(r)] ? EXTERIOR : r; };
    for (const auto& o : d_.openings) {
        const double pos = s_.openings[o.id].pos;
        double a = o.width * o.height * (o.seals ? pos : std::max(pos, t_.unsealed_leak));
        const int x = side(o.between[0]), y = side(o.between[1]);
        if (a > 0 && x != y) links.push_back({x == EXTERIOR ? y : x, x == EXTERIOR ? EXTERIOR : y, a});
    }
    for (const auto& b : s_.breaches) {
        const int r = d_.find("compartment", b.compartment);
        if (b.area_m2 > 0 && gas_[size_t(r)]) links.push_back({r, EXTERIOR, b.area_m2});
    }
    std::vector<int> nlinks(M, 0);
    for (const auto& l : links) { ++nlinks[size_t(l.a)]; if (l.b != EXTERIOR) ++nlinks[size_t(l.b)]; }
    auto pressure = [&](int r) {
        if (r == EXTERIOR) return env.pressure_pa;
        const auto& g = *gas_[size_t(r)];
        return moles(g) * R * g.temp_k / volume_[size_t(r)];
    };
    std::vector<double> p0(M, 0), co2pp0(M, 0), o2pp0(M, 0);
    for (size_t r = 0; r < M; ++r)
        if (gas_[r]) {
            p0[r] = pressure(int(r));
            const double n = moles(*gas_[r]);
            o2pp0[r] = n > 0 ? p0[r] * gas_[r]->o2_kg / MOLAR[0] / n : 0;
            co2pp0[r] = n > 0 ? p0[r] * gas_[r]->co2_kg / MOLAR[2] / n : 0;
        }
    State::Gas outside{env.o2_share * 1, (1 - env.o2_share), 0, 0, env.air_temp_k};   // composition by mass only
    std::vector<std::array<double, 4>> dm(M, {0, 0, 0, 0});
    std::vector<double> du(M, 0), outflow(M, 0);
    for (const auto& l : links) {
        const double pa = pressure(l.a), pb = pressure(l.b);
        if (std::abs(pa - pb) < 1e-9) continue;
        snap_.max_dp_pa = std::max(snap_.max_dp_pa, std::abs(pa - pb));
        const int up = pa > pb ? l.a : l.b, dn = pa > pb ? l.b : l.a;
        const double p_up = std::max(pa, pb), p_dn = std::min(pa, pb);
        const State::Gas& g = up == EXTERIOR ? outside : *gas_[size_t(up)];
        const double m_up = mass(g), n_up = moles(g);
        if (m_up <= 0 || n_up <= 0) continue;
        const double Mw = m_up / n_up, T_up = up == EXTERIOR ? env.air_temp_k : g.temp_k, Rs = R / Mw;
        const double r = std::max(p_dn / p_up, std::pow(2 / (GAMMA + 1), GAMMA / (GAMMA - 1)));
        const double flux = t_.discharge * l.area * p_up * std::sqrt(2 * GAMMA / ((GAMMA - 1) * Rs * T_up) * (std::pow(r, 2 / GAMMA) - std::pow(r, (GAMMA + 1) / GAMMA)));
        // Never more than half of what would equalise the two sides this step, shared among each room's links.
        auto stiff = [&](int x) { return x == EXTERIOR ? 0.0 : R * gas_[size_t(x)]->temp_k / (Mw * volume_[size_t(x)]); };
        const double eq = (p_up - p_dn) / (stiff(up) + stiff(dn));
        const int share = std::max(up == EXTERIOR ? 1 : nlinks[size_t(up)], dn == EXTERIOR ? 1 : nlinks[size_t(dn)]);
        double m = std::min(flux * dt, 0.5 * eq / share);
        if (up != EXTERIOR) m = std::min(m, 0.5 * m_up);
        const State::Gas& src = g;
        for (int k = 0; k < 4; ++k) {
            const double part = m * *species(const_cast<State::Gas&>(src), k) / m_up;
            if (up != EXTERIOR) dm[size_t(up)][size_t(k)] -= part, du[size_t(up)] -= part * CV[k] * T_up;
            if (dn != EXTERIOR) dm[size_t(dn)][size_t(k)] += part, du[size_t(dn)] += part * CV[k] * T_up;
            if (up == EXTERIOR) L["energy_admitted_j"] += part * CV[k] * T_up;
            if (dn == EXTERIOR) L["energy_vented_j"] += part * CV[k] * T_up;
        }
        if (up != EXTERIOR) outflow[size_t(up)] += dn == EXTERIOR ? m / dt : 0;
        if (dn == EXTERIOR) L["gas_vented_kg"] += m;
        if (up == EXTERIOR) L["gas_admitted_kg"] += m;
    }
    for (size_t r = 0; r < M; ++r) {
        if (!gas_[r]) continue;
        State::Gas& g = *gas_[r];
        const double U = heat_capacity(g) * g.temp_k + du[r];
        for (int k = 0; k < 4; ++k) *species(g, k) = std::max(0.0, *species(g, k) + dm[r][size_t(k)]);
        const double C = heat_capacity(g);
        if (C > 1e-9) g.temp_k = std::max(1.0, U / C);
    }

    // ---- Breathing and oxygen recycling. Gas mass that appears or leaves at room temperature is ledgered as energy.
    auto gas_energy = [&](State::Gas& g, int k, double dmass) {
        const double before = *species(g, k);
        *species(g, k) = std::max(0.0, before + dmass);
        const double real = *species(g, k) - before;
        L["gas_energy_exchange_j"] += real * CV[k] * g.temp_k;
        return real;
    };
    for (const auto& [room, n] : s_.occupants) {
        const int r = d_.find("compartment", room);
        if (r < 0 || !gas_[size_t(r)] || n <= 0) continue;
        State::Gas& g = *gas_[size_t(r)];
        const double o2 = -gas_energy(g, 0, -n * t_.o2_per_person * dt);
        L["o2_consumed_kg"] += o2;
        L["co2_produced_kg"] += gas_energy(g, 2, o2 * t_.co2_per_person / t_.o2_per_person);   // as much as the oxygen breathed
        const double C = heat_capacity(g);
        if (C > 1e-9) g.temp_k += n * t_.heat_per_person * dt / C;
        L["heat_people_j"] += n * t_.heat_per_person * dt;
    }
    // Rooms that share air with each room through open links.
    std::vector<int> zone(M);
    std::iota(zone.begin(), zone.end(), 0);
    {
        Islands u{zone};
        for (const auto& l : links) if (l.b != EXTERIOR && l.area > 1e-3) u.up[size_t(u.root(l.a))] = u.root(l.b);
        for (size_t r = 0; r < M; ++r) zone[r] = u.root(int(r));
    }
    std::vector<char> served_air(M, 0);
    for (size_t i = 0; i < N; ++i) {
        if (fam(i) != "oxygen_recycler" || !P[i].working || !s_.switches["oxygen_recycling"]) continue;
        const int room = d_.components[i].compartment;
        if (room < 0 || !gas_[size_t(room)]) continue;
        const double recovery = cap(i, "recovery", 1), k = t_.o2_per_person / t_.co2_per_person;
        double budget = cap(i, "o2_kg_s") / (recovery * k) * part_[i]->condition * derate(i) * dt;   // CO2 it can take
        double excess = 0, vol = 0;
        for (size_t r = 0; r < M; ++r)
            if (gas_[r] && zone[r] == zone[size_t(room)]) {
                served_air[r] = 1;
                excess += std::max(0.0, gas_[r]->co2_kg - 0.0006 * mass(*gas_[r]));
                vol += volume_[r];
            }
        const double take = std::min(budget, excess);
        if (take <= 0) continue;
        double removed = 0;
        for (size_t r = 0; r < M; ++r)
            if (gas_[r] && zone[r] == zone[size_t(room)]) removed -= gas_energy(*gas_[r], 2, -take * std::max(0.0, gas_[r]->co2_kg - 0.0006 * mass(*gas_[r])) / excess);
        const double restored = recovery * k * removed;
        for (size_t r = 0; r < M; ++r)
            if (gas_[r] && zone[r] == zone[size_t(room)]) gas_energy(*gas_[r], 0, restored * volume_[r] / vol);
        L["co2_removed_kg"] += removed;
        L["o2_restored_kg"] += restored;
        L["recycler_waste_kg"] += removed - restored;
    }

    // ---- Heat. Parts, room air and the structure exchange; cooled parts give heat to their loop, the loop to radiators.
    std::vector<double> q(N, 0), qa(M, 0);
    double qh = 0, rejected = 0;
    auto Cp = [&](size_t i) { return std::max(1.0, T[i]->mass_kg * t_.part_cp); };
    auto Ca = [&](size_t r) { return gas_[r] ? heat_capacity(*gas_[r]) : 0.0; };
    auto limit = [&](double G, double Ca_, double Cb) { return Cb <= 0 ? std::min(G, 0.5 * Ca_ / dt) : std::min(G, 0.5 * Ca_ * Cb / ((Ca_ + Cb) * dt)); };
    for (size_t i = 0; i < N; ++i) q[i] += P[i].heat_w;
    std::vector<char> cooled(N, 0);   // on a circulating loop: jacketed against room air
    // Coolant loops.
    const auto co = islands("coolant", [&](size_t i) { return alive(i); }, [](const Connection&) { return true; });
    std::vector<int> loops;
    for (size_t i = 0; i < N; ++i) if (std::find(loops.begin(), loops.end(), co[i]) == loops.end()) loops.push_back(co[i]);
    for (int lp : loops) {
        double flow = 0, rated = 0;
        std::vector<size_t> parts, sinks;
        for (size_t i = 0; i < N; ++i) {
            if (co[i] != lp) continue;
            bool on_loop = false;
            for (const auto& c : d_.connections) on_loop |= c.network == "coolant" && (size_t(c.from) == i || size_t(c.to) == i);
            if (!on_loop) continue;
            if (fam(i) == "pump") { rated += cap(i, "flow_kg_s"); if (passes_fluid(i, powered)) flow += cap(i, "flow_kg_s") * part_[i]->condition * derate(i); }
            else if (fam(i) == "radiator" || fam(i) == "heat_exchanger") sinks.push_back(i);
            else parts.push_back(i);
        }
        const bool hx = std::any_of(sinks.begin(), sinks.end(), [&](size_t j) { return fam(j) == "heat_exchanger"; });
        if ((parts.empty() && !hx) || sinks.empty() || rated <= 0 || flow <= 0) continue;
        for (size_t i : parts) cooled[i] = 1;
        const double e = flow / rated;
        std::vector<double> G(parts.size());
        double lo = env.temp_k, hi = env.temp_k;
        for (size_t k = 0; k < parts.size(); ++k) {
            const size_t i = parts[k];
            double rating = T[i]->heat_w >= 0 ? T[i]->heat_w : T[i]->power_w;
            if (fam(i) == "reactor") rating = cap(i, "output_w") * (1 / cap(i, "efficiency", 1) - 1);
            G[k] = limit(cap(i, "coolant_w_k", std::max(rating, 1000.0) / t_.coolant_delta_k) * e, Cp(i), 0);
            lo = std::min(lo, part_[i]->temp_k), hi = std::max(hi, part_[i]->temp_k);
        }
        for (size_t j : sinks) {
            const int room = d_.components[j].compartment;
            const double ts = fam(j) == "radiator" ? env.temp_k : room >= 0 && gas_[size_t(room)] ? gas_[size_t(room)]->temp_k : s_.hull_temp_k;
            lo = std::min(lo, ts), hi = std::max(hi, ts);
        }
        auto sink = [&](size_t j, double Tc) {
            const double c = part_[j]->condition;
            if (fam(j) == "radiator") {
                double w = cap(j, "area_m2") * cap(j, "emissivity") * SIGMA * (std::pow(Tc, 4) - std::pow(env.temp_k, 4));
                if (env.pressure_pa > 0) w += cap(j, "area_m2") * cap(j, "convection_w_m2k", 0) * pfrac * (Tc - env.air_temp_k);
                return w * c;
            }
            const int room = d_.components[j].compartment;
            const double ts = room >= 0 && gas_[size_t(room)] ? gas_[size_t(room)]->temp_k : s_.hull_temp_k;
            // Thermostat: the exchanger opens over a band around its setpoint when it would cool the room.
            double open = 1;
            if (Tc < ts) open = std::clamp((ts - (cap(j, "setpoint_k", t_.room_setpoint_k) - 0.5 * t_.thermostat_band_k)) / t_.thermostat_band_k, 0.0, 1.0);
            return cap(j, "conductance_w_k") * c * open * (Tc - ts);
        };
        auto f = [&](double Tc) {
            double x = 0;
            for (size_t k = 0; k < parts.size(); ++k) x += G[k] * (part_[parts[k]]->temp_k - Tc);
            for (size_t j : sinks) x -= sink(j, Tc);
            return x;
        };
        lo -= 1, hi += 1;
        for (int it = 0; it < 80; ++it) {
            const double mid = 0.5 * (lo + hi);
            (f(mid) > 0 ? lo : hi) = mid;
        }
        const double Tc = 0.5 * (lo + hi);
        // Exact accounting: exchangers move what they move at Tc (limited by the air they touch); radiators reject the rest.
        double total = 0, rad_sum = 0;
        for (size_t k = 0; k < parts.size(); ++k) {
            const double x = G[k] * (part_[parts[k]]->temp_k - Tc);
            q[parts[k]] -= x;
            total += x;
        }
        for (size_t j : sinks) {
            if (fam(j) == "radiator") { rad_sum += sink(j, Tc); continue; }
            const int room = d_.components[j].compartment;
            const bool in_air = room >= 0 && gas_[size_t(room)];
            const double ts = in_air ? gas_[size_t(room)]->temp_k : s_.hull_temp_k, C = in_air ? Ca(size_t(room)) : structure_c_;
            const double w = std::clamp(sink(j, Tc), -0.5 * C * std::abs(Tc - ts) / dt, 0.5 * C * std::abs(Tc - ts) / dt);
            (in_air ? qa[size_t(room)] : qh) += w;
            total -= w;
            P[j].output = w;
        }
        rejected += total;
        for (size_t j : sinks)
            if (fam(j) == "radiator") P[j].output = std::abs(rad_sum) > 1e-12 ? total * sink(j, Tc) / rad_sum : 0;
    }
    // Parts with their surroundings.
    for (size_t i = 0; i < N; ++i) {
        const int room = d_.components[i].compartment;
        const double area = box_area(T[i]->size);
        if (room >= 0 && gas_[size_t(room)]) {
            const double pr_ = std::min(1.0, p0[size_t(room)] / ATM);
            const double G = limit(t_.air_h * area * pr_ * (cooled[i] ? t_.jacket_share : 1), Cp(i), Ca(size_t(room)));
            const double x = G * (part_[i]->temp_k - gas_[size_t(room)]->temp_k);
            q[i] -= x, qa[size_t(room)] += x;
        }
        const double G = limit(t_.air_h * area * 0.5, Cp(i), structure_c_);   // conduction through mounts
        const double x = G * (part_[i]->temp_k - s_.hull_temp_k);
        q[i] -= x, qh += x;
    }
    // Air mixing through open doorways.
    for (const auto& l : links) {
        if (l.b == EXTERIOR) continue;
        const double G = limit(t_.door_mixing_w_m2k * l.area, Ca(size_t(l.a)), Ca(size_t(l.b)));
        const double x = G * (gas_[size_t(l.a)]->temp_k - gas_[size_t(l.b)]->temp_k);
        qa[size_t(l.a)] -= x, qa[size_t(l.b)] += x;
    }
    // Room air with the structure.
    for (size_t r = 0; r < M; ++r) {
        if (!gas_[r]) continue;
        double area = 0;
        for (const auto& b : d_.compartments[r].volumes) area += box_area(b.size());
        const double G = limit(t_.wall_u * area, Ca(r), structure_c_);
        const double x = G * (gas_[r]->temp_k - s_.hull_temp_k);
        qa[r] -= x, qh += x;
    }
    // Structure to outside.
    {
        double w = hull_area_ * t_.hull_emissivity * SIGMA * (std::pow(s_.hull_temp_k, 4) - std::pow(env.temp_k, 4));
        if (env.pressure_pa > 0) w += hull_area_ * t_.hull_convection * pfrac * (s_.hull_temp_k - env.air_temp_k);
        w = std::clamp(w, -0.5 * structure_c_ * std::abs(s_.hull_temp_k - env.temp_k) / dt, 0.5 * structure_c_ * std::abs(s_.hull_temp_k - env.temp_k) / dt);
        qh -= w, rejected += w;
    }
    for (size_t i = 0; i < N; ++i) part_[i]->temp_k = std::max(1.0, part_[i]->temp_k + q[i] * dt / Cp(i));
    for (size_t r = 0; r < M; ++r)
        if (gas_[r] && Ca(r) > 1e-9) gas_[r]->temp_k = std::max(1.0, gas_[r]->temp_k + qa[r] * dt / Ca(r));
        else if (gas_[r]) qh += qa[r];   // no air left: the walls take it
    s_.hull_temp_k = std::max(1.0, s_.hull_temp_k + qh * dt / structure_c_);
    L["heat_rejected_j"] += rejected * dt;
    double generated = 0;
    for (size_t i = 0; i < N; ++i) generated += P[i].heat_w;
    L["heat_generated_j"] += generated * dt;
    // Wear above the limit.
    for (size_t i = 0; i < N; ++i) {
        const double mx = T[i]->max_temp_k;
        if (mx > 0 && part_[i]->temp_k > mx) {
            part_[i]->condition = std::max(0.0, part_[i]->condition - t_.overheat_wear_per_s * dt * (part_[i]->temp_k - mx) / 10);
            snap_.alerts.push_back({"OVERHEAT", d_.components[i].id, 0, "above its limit; wearing"});
        } else if (mx > 0 && part_[i]->temp_k > t_.derate_from * mx && q[i] > 0)
            snap_.alerts.push_back({"OVERHEAT", d_.components[i].id, (mx - part_[i]->temp_k) * Cp(i) / q[i], "derated; time to its limit"});
    }

    // ---- Nanotech repair: critical parts first-class, structure slowly and only up to its cap; holes need hands.
    for (size_t i = 0; i < N; ++i) {
        if (fam(i) != "repair_system" || !P[i].working || !powered[i]) continue;
        const double rate = cap(i, "rate_per_s", 1.0 / 3600) * part_[i]->condition, feed = cap(i, "feedstock_kg_per_unit", 0);
        const bool revive = cap(i, "revive", 0) > 0;
        double stock = 0;
        std::vector<size_t> bins;
        for (size_t k = 0; k < N; ++k)
            if (fam(k) == "tank" && T[k]->tags.count("contents") && T[k]->tags.at("contents") == "repair_feedstock") bins.push_back(k), stock += part_[k]->fill * cap(k, "capacity_kg");
        auto draw = [&](double want_units) {   // units of condition granted after feedstock
            if (feed <= 0) return want_units;
            const double kg = std::min(stock, want_units * feed);
            for (size_t k : bins) {
                const double m = part_[k]->fill * cap(k, "capacity_kg");
                if (stock > 0) part_[k]->fill = std::max(0.0, (m - kg * m / stock) / cap(k, "capacity_kg"));
            }
            stock -= kg;
            L["repair_feedstock_kg"] += kg;
            return kg / feed;
        };
        bool starved_feed = false;
        for (size_t k = 0; k < N; ++k) {
            State::Part& p = *part_[k];
            if (!T[k]->critical || p.serial.empty() || p.condition >= 1 || (p.condition <= 0 && !revive)) continue;
            const double got = draw(std::min(1 - p.condition, rate * dt));
            if (got <= 0) { starved_feed = true; continue; }
            p.condition += got;
            P[k].repairing = true;
            L["nano_condition_restored"] += got;
        }
        const double srate = cap(i, "structure_rate_per_s", 1.0 / 7200), scap = cap(i, "structure_cap", 0.75);
        for (const auto& r : d_.regions) {
            bool hole = false;
            for (const auto& b : s_.breaches) hole |= b.compartment == (r.compartment >= 0 ? d_.compartments[size_t(r.compartment)].id : "") && b.id == "dmg_" + r.id;
            auto it = s_.damage.find(r.id);
            if (hole || it == s_.damage.end()) continue;
            for (size_t k = 0; k < r.layers.size() && k < it->second.size(); ++k)
                if (r.layers[k].kind == "structure" && it->second[k] < scap) {
                    const double got = draw(std::min(scap - it->second[k], srate * dt));
                    if (got <= 0) { starved_feed = true; continue; }
                    it->second[k] += got;
                    L["nano_structure_restored"] += got;
                }
        }
        if (starved_feed) snap_.alerts.push_back({"REPAIR_NO_FEEDSTOCK", d_.components[i].id, 0, "no repair feedstock to draw"});
    }

    // ---- Hazards from cut and burst connections.
    for (const auto& id : s_.broken) {
        const Connection& c = d_.connections[size_t(d_.find("connection", id))];
        if (c.from < 0 || c.to < 0) continue;
        if (c.network == "power" && (live[size_t(pw[size_t(c.from)])] || live[size_t(pw[size_t(c.to)])]))
            snap_.alerts.push_back({"HAZARD_ELECTRICAL", id, 0, "a cut cable is live"});
        else if (c.network == "propellant" || c.network == "reactor_fuel") {
            bool full = false;
            const auto& isl = c.network == "propellant" ? pr : fu;
            for (size_t k = 0; k < N; ++k)
                full |= (isl[k] == isl[size_t(c.from)] || isl[k] == isl[size_t(c.to)]) && fam(k) == "tank" && T[k]->tags.count("contents")
                        && T[k]->tags.at("contents") == c.network && part_[k]->fill > 0;
            if (full) snap_.alerts.push_back({"HAZARD_FUEL", id, 0, "a burst " + c.network + " line with contents behind it"});
        } else if (c.network == "coolant") snap_.alerts.push_back({"HAZARD_COOLANT", id, 0, "a burst coolant line"});
        else if (c.network == "hydraulic") snap_.alerts.push_back({"HAZARD_HYDRAULIC", id, 0, "a burst hydraulic line"});
    }

    // ---- Breach isolation by the systems computer, and opening motion.
    bool computer = false;
    for (size_t i = 0; i < N; ++i) computer |= fam(i) == "computer" && P[i].working;
    std::vector<char> breached(M, 0);
    for (const auto& b : s_.breaches) if (b.area_m2 > 0) breached[size_t(d_.find("compartment", b.compartment))] = 1;
    std::vector<Obstacle> obstacles;
    for (const auto& [id, b] : obstacles_) obstacles.push_back({id, {b.first, b.second}});
    std::vector<char> bound(d_.joints.size(), 0);
    // A move of joint j to v: blocked by what it would hit, or by a load beyond the actuator while raising it.
    auto blocked = [&](int j, double from, double to, const Drive& dr) -> std::string {
        if (std::string hit = obstruction(d_, s_, j, to, obstacles); !hit.empty()) return "hits " + hit;
        if (dr.capacity > 0) {
            // Raising (gaining potential energy) needs the strength; lowering is gravity's work, braked by the actuator.
            if (load(d_, s_, j, to, env.load_g) > dr.capacity && potential(d_, s_, j, to, env.load_g) > potential(d_, s_, j, from, env.load_g))
                return "load beyond the actuator";
        }
        return "";
    };
    auto value = [&](int j) { const auto it = s_.joints.find(d_.joints[size_t(j)].id); return it == s_.joints.end() ? d_.joints[size_t(j)].rest : it->second; };
    // Dependent joints: set each follower's target from where its leader is about to be; true when all stand there.
    // A follower that cannot get there (failed or unpowered drive, blocked) holds its leader with JOINT_WAIT.
    auto followers_ready = [&](int lead, double next) {
        bool ready = true;
        for (size_t f = 0; f < d_.joints.size(); ++f) {
            const Joint& fj = d_.joints[f];
            if (fj.follows != lead) continue;
            const double want = scheduled(fj, next);
            s_.joint_targets[fj.id] = want;
            if (std::abs(value(int(f)) - want) <= follow_tolerance(fj)) continue;
            ready = false;
            if (!drive(d_, s_, snap_, int(f), true).ok)
                snap_.alerts.push_back({"JOINT_WAIT", d_.joints[size_t(lead)].id, 0, "waits for " + fj.id});
        }
        return ready;
    };
    for (size_t k = 0; k < d_.openings.size(); ++k) {
        const Opening& o = d_.openings[k];
        auto& st = s_.openings[o.id];
        const int x = side(o.between[0]), y = side(o.between[1]);
        const int j = o.joint;
        Drive dr;
        if (j >= 0) bound[size_t(j)] = 1, dr = drive(d_, s_, snap_, j, true);
        const bool powered_drive = j >= 0 ? dr.ok && dr.why != "MANUAL" : o.drive >= 0 && P[size_t(o.drive)].working && powered[size_t(o.drive)];
        if (computer && o.seals && powered_drive && x != EXTERIOR && y != EXTERIOR && breached[size_t(x)] != breached[size_t(y)]) st.target = 0;
        const bool has_drive = j >= 0 ? dr.why != "MANUAL" : o.drive >= 0;
        double rate = 0, want = st.target;
        if (has_drive && !powered_drive) {
            if (o.fail == "shut") want = 0, rate = 1 / t_.fail_close_s;
            else if (o.fail == "open") want = 1, rate = 1 / t_.fail_close_s;
            else if (st.pos != st.target)
                snap_.alerts.push_back({"JOINT_STUCK", o.id, 0, j >= 0 ? dr.why : std::string("NO_ACTUATOR_POWER")});
        } else if (j >= 0) {
            const Joint& jt = d_.joints[size_t(j)];
            rate = dr.rate / std::max(1e-9, std::abs(joint_value(jt, 1) - jt.rest));
        } else if (o.drive >= 0) {
            rate = cap(size_t(o.drive), "speed", 0.5) * part_[size_t(o.drive)]->condition / std::max(o.width, 0.1);   // a sliding leaf, m/s
        } else rate = 1 / t_.manual_s;
        if (rate <= 0 || st.pos == want) continue;
        const double next = st.pos < want ? std::min(want, st.pos + rate * dt) : std::max(want, st.pos - rate * dt);
        std::string why;
        if (next < st.pos) if (std::string w = in_doorway(d_, s_, int(k), obstacles); !w.empty()) why = w + " in the doorway";
        if (why.empty() && j >= 0) why = blocked(j, joint_value(d_.joints[size_t(j)], st.pos), joint_value(d_.joints[size_t(j)], next), dr);
        if (!why.empty()) { snap_.alerts.push_back({"JOINT_BLOCKED", o.id, 0, why}); continue; }
        if (j >= 0 && !followers_ready(j, joint_value(d_.joints[size_t(j)], next))) continue;
        st.pos = next;
        if (j >= 0) s_.joints[d_.joints[size_t(j)].id] = joint_value(d_.joints[size_t(j)], st.pos);
    }
    // Flight-control joints: the controls command them; they move through their drive like any joint.
    for (const Joint& jt : d_.joints) {
        if (jt.control.empty()) continue;
        const double cmd = jt.control == "pitch" ? ctl.pitch : jt.control == "roll" ? ctl.roll : jt.control == "yaw" ? ctl.yaw : ctl.flap;
        s_.joint_targets[jt.id] = control_target(jt, cmd);
    }
    // Inceptors: the pilot's hand puts them where the command is, at once (they show the command, not the response).
    bool gear_up = false;
    for (const auto& c : d_.components)
        if (c.joint >= 0 && d_.type_of(c).family == "landing_gear") {
            const Joint& g = d_.joints[size_t(c.joint)];
            auto it = s_.joint_targets.find(g.id);
            gear_up |= it != s_.joint_targets.end() && it->second != g.rest;
        }
    for (const Joint& jt : d_.joints) {
        if (jt.input.empty()) continue;
        const std::string& in = jt.input;
        const dvec3 hand = ctl.hand.value_or(dvec3(ctl.pitch, ctl.yaw, ctl.roll));
        const double cmd = in == "pitch" ? hand.x : in == "roll" ? hand.z : in == "yaw" ? hand.y : in == "flap" ? ctl.flap
                         : in == "throttle" ? std::clamp(ctl.throttle, 0.0, 1.0) : gear_up ? 1.0 : 0.0;
        s_.joints[jt.id] = std::clamp(jt.rest + jt.gain * std::clamp(cmd, -1.0, 1.0), jt.lo, jt.hi);
        s_.joint_targets.erase(jt.id);
    }
    // Joints of their own: move toward their commanded position. Leaders go first, so a follower takes the target its
    // leader set this step; a leader steps only once its followers stand where the schedule puts them at that step.
    std::vector<size_t> chain;
    for (size_t j = 0; j < d_.joints.size(); ++j) if (d_.joints[j].follows < 0) chain.push_back(j);
    for (size_t k = 0; k < chain.size(); ++k)
        for (size_t j = 0; j < d_.joints.size(); ++j)
            if (d_.joints[j].follows == int(chain[k])) chain.push_back(j);
    for (size_t j : chain) {
        const Joint& jt = d_.joints[j];
        if (jt.follows >= 0 && !s_.joint_targets.count(jt.id)) s_.joint_targets[jt.id] = scheduled(jt, value(jt.follows));
        auto tg = s_.joint_targets.find(jt.id);
        if (bound[j] || tg == s_.joint_targets.end()) continue;
        double& v = s_.joints.try_emplace(jt.id, jt.rest).first->second;
        if (v == tg->second) continue;
        const Drive dr = drive(d_, s_, snap_, int(j), true);
        if (!dr.ok) { snap_.alerts.push_back({"JOINT_STUCK", jt.id, 0, dr.why}); continue; }
        const double next = v < tg->second ? std::min(tg->second, v + dr.rate * dt) : std::max(tg->second, v - dr.rate * dt);
        if (std::string why = blocked(int(j), v, next, dr); !why.empty()) { snap_.alerts.push_back({"JOINT_BLOCKED", jt.id, 0, why}); continue; }
        if (!followers_ready(int(j), next)) continue;
        v = next;
    }

    // ---- Rooms, breathability, gravity, alerts with state-derived timers.
    std::vector<double> gravity(M, 0);
    for (size_t i = 0; i < N; ++i) {
        if (fam(i) != "gravity_generator" || !P[i].working || !powered[i] || !s_.switches["gravity"]) continue;
        const double g = cap(i, "field_m_s2") * part_[i]->condition;
        if (T[i]->covers.empty()) { for (size_t r = 0; r < M; ++r) if (d_.compartments[r].walkable) gravity[r] = g; }
        else for (const auto& id : T[i]->covers) if (int r = d_.find("compartment", id); r >= 0) gravity[size_t(r)] = g;
    }
    for (size_t r = 0; r < M; ++r) {
        auto& o = snap_.rooms[r];
        o.gravity_m_s2 = gravity[r];
        if (!gas_[r]) { o.pressure_pa = env.pressure_pa; o.temp_k = env.air_temp_k; continue; }
        const State::Gas& g = *gas_[r];
        const double n = moles(g);
        o.pressure_pa = pressure(int(r));
        o.temp_k = g.temp_k;
        o.pp_o2 = n > 0 ? o.pressure_pa * g.o2_kg / MOLAR[0] / n : 0;
        o.pp_co2 = n > 0 ? o.pressure_pa * g.co2_kg / MOLAR[2] / n : 0;
        o.air = o.pressure_pa < t_.min_pressure ? Air::Vacuum : o.pp_o2 < t_.min_pp_o2 ? Air::Hypoxic : o.pp_o2 > t_.max_pp_o2 ? Air::Hyperoxic
              : o.pp_co2 > t_.max_pp_co2 ? Air::Carbon_dioxide : g.temp_k < t_.min_temp ? Air::Cold : g.temp_k > t_.max_temp ? Air::Hot : Air::Ok;
        o.breached = breached[r];
    }
    // A breached room is isolated when no open link joins it to an unbreached room.
    for (size_t r = 0; r < M; ++r) {
        if (!breached[r]) continue;
        bool iso = true;
        for (const auto& l : links) if (l.b != EXTERIOR && ((l.a == int(r) && !breached[size_t(l.b)]) || (l.b == int(r) && !breached[size_t(l.a)]))) iso = false;
        snap_.rooms[r].isolated = iso;
    }
    // Timers: air lost to the outside decays about exponentially (choked flow scales with pressure): t = tau ln(x / limit).
    std::map<int, std::pair<double, double>> zone_mass_out;   // zone: mass, outflow
    for (size_t r = 0; r < M; ++r) if (gas_[r]) zone_mass_out[zone[r]].first += mass(*gas_[r]), zone_mass_out[zone[r]].second += outflow[r];
    auto breach_timer = [&](size_t r) {
        const auto [m, out] = zone_mass_out[zone[r]];
        const auto& o = snap_.rooms[r];
        if (o.air != Air::Ok) return 0.0;
        if (out <= 0) return std::numeric_limits<double>::infinity();
        const double tau = m / out;
        return tau * std::min(std::log(o.pp_o2 / t_.min_pp_o2), std::log(o.pressure_pa / t_.min_pressure));
    };
    for (size_t r = 0; r < M; ++r) {
        if (!breached[r]) continue;
        snap_.alerts.push_back({snap_.rooms[r].isolated ? "BREACH_ISOLATED" : "BREACH", d_.compartments[r].id, breach_timer(r),
                                snap_.rooms[r].isolated ? "sealed off; repair the hole" : computer ? "isolation failed: doors cannot close" : "no systems computer to isolate it"});
    }
    // Life support: rooms whose air is not looked after, with a timer from the present trend.
    for (size_t r = 0; r < M; ++r) {
        if (!gas_[r] || breached[r]) continue;
        const auto& o = snap_.rooms[r];
        const bool occupied = [&] { for (const auto& [k, n] : s_.occupants) if (zone[size_t(d_.find("compartment", k))] == zone[r] && n > 0) return true; return false; }();
        if (!occupied) continue;
        if (o.air != Air::Ok) { snap_.alerts.push_back({"LIFE_SUPPORT", d_.compartments[r].id, 0, std::string("not breathable: ") + name(o.air)}); continue; }
        if (served_air[r]) continue;
        const double co2_rate = (o.pp_co2 - co2pp0[r]) / dt, o2_rate = (o.pp_o2 - o2pp0[r]) / dt;
        double t = std::numeric_limits<double>::infinity();
        if (co2_rate > 0) t = std::min(t, (t_.max_pp_co2 - o.pp_co2) / co2_rate);
        if (o2_rate < 0) t = std::min(t, (o.pp_o2 - t_.min_pp_o2) / -o2_rate);
        snap_.alerts.push_back({"LIFE_SUPPORT", d_.compartments[r].id, t, "no oxygen recycling serves it"});
    }
    s_.time_s += dt;
}

}  // namespace craft
