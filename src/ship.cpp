#include "ship.h"
#include <algorithm>
#include <array>
#include <cmath>

using glm::dquat;
using glm::dvec3;
using glm::vec3;

namespace ship {

const dvec3 LEG_AT[LEGS] = {{-1.8, -0.1, -3.9}, {1.8, -0.1, -3.9}, {-1.8, -0.1, 3.9}, {1.8, -0.1, 3.9}};

const std::vector<Part>& hull() {
    static const std::vector<Part> all = [] {
        const vec3 white(0.52f, 0.53f, 0.54f), grey(0.22f, 0.23f, 0.25f), dark(0.06f, 0.065f, 0.07f), orange(0.60f, 0.20f, 0.04f);
        const vec3 lamp(0.9f, 0.85f, 0.75f), glass(0.35f, 0.5f, 0.55f), screen(0.008f, 0.05f, 0.065f);
        std::vector<Part> p;
        // From one corner to the other.
        auto box = [&](vec3 a, vec3 b, vec3 color, float weight = 0.5f, Part::Look look = Part::Hull, bool solid = true) {
            p.push_back({look, (a + b) * 0.5f, glm::abs(b - a) * 0.5f, {1, 0, 0, 0}, color, weight, solid});
        };
        auto both = [&](vec3 a, vec3 b, vec3 color, float weight = 0.5f, Part::Look look = Part::Hull, bool solid = true) {
            box(a, b, color, weight, look, solid);
            box(a * vec3(-1, 1, 1), b * vec3(-1, 1, 1), color, weight, look, solid);
        };
        // Floor, roof, walls.
        box({-2.2, -0.3, -5.2}, {2.2, 0, 5}, grey, 2.5f);
        box({-2.2, 2.4, -3.6}, {2.2, 2.6, 5}, white);
        both({2.0, 2.4, -5.2}, {2.2, 2.6, -3.6}, white);
        box({-2.0, 2.4, -5.2}, {2.0, 2.6, -5.0}, white);
        both({2.0, 0, -2.4}, {2.2, 2.4, 5}, white);
        both({2.0, 0, -5.2}, {2.2, 0.9, -2.4}, white);
        both({2.0, 2.2, -5.2}, {2.2, 2.4, -2.4}, white);
        both({2.0, 0.9, -5.2}, {2.2, 2.2, -5.0}, white);
        box({-2.0, 0, -5.2}, {2.0, 0.3, -5.0}, white);
        // Windows.
        box({-2.0, 0.3, -5.12}, {2.0, 2.4, -5.06}, glass, 0.5f, Part::Glass);
        box({-2.0, 2.47, -5.0}, {2.0, 2.53, -3.6}, glass, 0.5f, Part::Glass);
        both({2.07, 0.9, -5.0}, {2.13, 2.2, -2.4}, glass, 0.5f, Part::Glass);
        // The wall between cockpit and hold, with a gap for the door; the frame of the ramp.
        both({0.55, 0, -1.88}, {2.0, 2.4, -1.72}, white);
        box({-0.55, 2.1, -1.88}, {0.55, 2.4, -1.72}, white);
        both({1.5, 0, 4.8}, {2.0, 2.4, 5.0}, orange);
        // Inside.
        box({-0.18, 2.37, 0.0}, {0.18, 2.4, 3.6}, lamp, 0, Part::Lamp, false);
        box({-0.6, 2.37, -2.7}, {0.6, 2.4, -2.5}, lamp, 0, Part::Lamp, false);
        box({-0.25, 0, -3.55}, {0.25, 0.46, -3.05}, dark);
        box({-0.3, 0.46, -3.62}, {0.3, 0.56, -3.0}, orange);
        box({-0.3, 0.56, -3.08}, {0.3, 1.45, -2.96}, orange);
        box({-1.0, 0.55, -4.75}, {1.0, 0.78, -4.25}, dark);
        box({-0.12, 0, -4.7}, {0.12, 0.55, -4.4}, dark);
        both({0.25, 0.782, -4.65}, {0.85, 0.79, -4.3}, screen, 0, Part::Lamp, false);
        both({1.45, 0, -4.9}, {2.0, 0.7, -2.6}, grey);
        both({1.8, 0, -1.2}, {2.0, 0.35, 4.6}, grey);
        // Outside: wings, engines, fins, chin.
        both({2.2, 0.25, -0.35}, {7.2, 0.45, 3.45}, white);
        both({6.9, 0.2, -0.45}, {7.3, 0.5, 3.55}, orange);
        both({2.35, 0.35, 1.7}, {3.85, 1.45, 5.5}, grey, 1.2f);
        both({2.55, 0.5, 5.5}, {3.65, 1.3, 5.75}, dark, 0.5f);
        both({3.03, 1.45, 3.4}, {3.17, 3.1, 5.2}, orange);
        box({-1.4, -0.25, -6.1}, {1.4, 0.15, -5.2}, grey, 2.5f);
        return p;
    }();
    return all;
}

Part ramp(double angle) {
    const dvec3 hinge(0, 0, 5), d(0, std::sin(angle), std::cos(angle)), n(0, std::cos(angle), -std::sin(angle));
    Part p{Part::Hull, vec3(hinge + d * (RAMP_LONG / 2) - n * (RAMP_THICK / 2)), vec3(RAMP_WIDE / 2, RAMP_THICK / 2, RAMP_LONG / 2), {}, vec3(0.16f, 0.17f, 0.18f), 0.5f, true};
    p.rot = glm::quat(glm::angleAxis(-angle, dvec3(1, 0, 0)));
    return p;
}

Part door(double open) {
    return {Part::Hull, vec3(DOOR_SLIDES * open, 1.05, -1.66), vec3(0.6, 1.05, 0.04), {1, 0, 0, 0}, vec3(0.60f, 0.20f, 0.04f), 0.5f, true};
}

// ---- air

namespace {
struct Wing {
    dvec3 at, n;          // a quarter behind its front edge; n is the side it lifts to
    double area, slope;   // slope: lift for each radian of angle
    double set;           // angle it is built in at
    dvec3 flap;           // angle added for each unit of the pilot's turn
};
// A flat side of the hull. Wind on it presses, wind from behind it sucks a little.
struct Side {
    dvec3 at, n;
    double area, press, suck;
};
}   // namespace

static Wrench wing_push(const Wing& w, const dvec3& r, const dvec3& v, double density, const dvec3& turn) {
    const dvec3 ahead(0, 0, -1);
    const double vf = glm::dot(v, ahead), vn = glm::dot(v, w.n), v2 = vf * vf + vn * vn;
    if (v2 < 1e-6) return {};
    const double speed = std::sqrt(v2);
    const double a = std::atan2(-vn, vf) + w.set + glm::dot(w.flap, turn);
    // Smooth flow up to about 14 degrees; beyond, it tears off and the wing is a mere board: that is a stall.
    const double torn = glm::smoothstep(0.24, 0.40, std::abs(a));
    const double cl = glm::mix(w.slope * a, 0.75 * std::sin(2 * a), torn);
    const double smooth = w.slope * a;
    const double cd = glm::mix(0.012 + smooth * smooth * 0.08, 0.02 + 1.9 * std::sin(a) * std::sin(a), torn);
    const dvec3 lift = (w.n * vf - ahead * vn) / speed, drag = -(ahead * vf + w.n * vn) / speed;
    const dvec3 f = (lift * cl + drag * cd) * (0.5 * density * v2 * w.area);
    return {f, glm::cross(r, f)};
}

Wrench air_push(const dvec3& com, const dvec3& vel, const dvec3& spin, double density, const dvec3& turn) {
    static const std::vector<Wing> wings = {
        // Main wings in two halves each, so rolling is slowed by the far ends.
        {{-3.5, 0.35, 0}, {0, 1, 0}, 8.75, 4.3, 0.07, {0, 0, 0.06}},
        {{3.5, 0.35, 0}, {0, 1, 0}, 8.75, 4.3, 0.07, {0, 0, -0.06}},
        {{-5.9, 0.35, 0}, {0, 1, 0}, 8.75, 4.3, 0.07, {0, 0, 0.12}},
        {{5.9, 0.35, 0}, {0, 1, 0}, 8.75, 4.3, 0.07, {0, 0, -0.12}},
        // Flaps at the rear edge hold the nose up against the wings, and steer it.
        {{-3.1, 0.35, 4.6}, {0, 1, 0}, 3.0, 3.5, -0.10, {-0.22, 0, 0}},
        {{3.1, 0.35, 4.6}, {0, 1, 0}, 3.0, 3.5, -0.10, {-0.22, 0, 0}},
        // Fins.
        {{-3.1, 2.3, 4.0}, {1, 0, 0}, 3.0, 3.0, 0, {0, -0.2, 0}},
        {{3.1, 2.3, 4.0}, {1, 0, 0}, 3.0, 3.0, 0, {0, -0.2, 0}},
    };
    static const std::vector<Side> sides = [] {
        std::vector<Side> s;
        for (double z : {-3.5, 0.0, 3.5}) {
            for (double x : {-1.0, 1.0}) s.push_back({{2.2 * x, 1.15, z}, {x, 0, 0}, 10.2, 1.0, 0.3});
            for (double y : {-1.0, 1.0}) s.push_back({{0, 1.15 + 1.45 * y, z}, {0, y, 0}, 15.4, 0.7, 0.1});
        }
        s.push_back({{0, 0.9, -5.2}, {0, 0, -1}, 12.8, 0.33, 0.2});
        s.push_back({{0, 0.9, 5.2}, {0, 0, 1}, 12.8, 0.9, 0.18});
        return s;
    }();
    Wrench sum;
    if (density <= 0) return sum;
    for (Wing w : wings) {
        // The main wings sit so that they push a little behind the middle of the mass: the nose follows the wind.
        if (w.at.z == 0) w.at.z = com.z + 0.4;
        const dvec3 r = w.at - com;
        const Wrench f = wing_push(w, r, vel + glm::cross(spin, r), density, turn);
        sum.force += f.force;
        sum.torque += f.torque;
    }
    for (const Side& s : sides) {
        const dvec3 r = s.at - com;
        const double into = glm::dot(vel + glm::cross(spin, r), s.n);
        const dvec3 f = -s.n * (0.5 * density * into * std::abs(into) * s.area * (into > 0 ? s.press : s.suck));
        sum.force += f;
        sum.torque += glm::cross(r, f);
    }
    return sum;
}

// ---- thrusters

std::vector<Thruster> thrusters(const dvec3& c) {
    std::vector<Thruster> t;
    for (double x : {-1.0, 1.0}) {
        t.push_back({{3.1 * x, c.y, 5.8}, {0, 0, -1}, 260e3});                 // main, in line with the mass
        t.push_back({{1.9 * x, c.y, -5.3}, {0, 0, 1}, 110e3});                 // brakes
        for (double z : {-1.0, 1.0}) {
            t.push_back({{2.0 * x, -0.3, c.z + 4.3 * z}, {0, 1, 0}, 100e3});   // lift
            t.push_back({{2.0 * x, 2.6, c.z + 4.3 * z}, {0, -1, 0}, 40e3});    // down
            t.push_back({{2.3 * x, c.y, c.z + 4.3 * z}, {-x, 0, 0}, 45e3});    // sideways
        }
    }
    return t;
}

double Computer::most_up() const {
    double sum = 0;
    for (const Thruster& t : jets) sum += std::max(t.push.y, 0.0) * t.most * t.works;
    return sum;
}

// Finds how hard each jet must burn so that together they come nearest to the wanted push. Each only pushes, and not
// beyond its most. Returns how much of the wanted torque is missing, in newton metres.
double Computer::burn_for(const dvec3& com, const Wrench& want) {
    constexpr double TURNS = 0.6, SAVE = 2e-4, UNIT = 1e5;
    using Six = std::array<double, 6>;
    auto six = [&](const dvec3& f, const dvec3& t) { return Six{f.x / UNIT, f.y / UNIT, f.z / UNIT, t.x * TURNS / UNIT, t.y * TURNS / UNIT, t.z * TURNS / UNIT}; };
    std::vector<Six> can;
    Six left = six(want.force, want.torque);
    for (size_t i = 0; i < jets.size(); ++i) {
        const dvec3 f = jets[i].push * (jets[i].most * jets[i].works);
        can.push_back(six(f, glm::cross(jets[i].at - com, f)));
        for (int k = 0; k < 6; ++k) left[k] -= can[i][k] * ask_[i];
    }
    for (int round = 0; round < 80; ++round) {
        double most = 0;
        for (size_t i = 0; i < jets.size(); ++i) {
            double up = -SAVE * ask_[i], down = SAVE;
            for (int k = 0; k < 6; ++k) up += can[i][k] * left[k], down += can[i][k] * can[i][k];
            const double next = std::clamp(ask_[i] + up / down, 0.0, 1.0), by = next - ask_[i];
            ask_[i] = next;
            most = std::max(most, std::abs(by));
            for (int k = 0; k < 6; ++k) left[k] -= can[i][k] * by;
        }
        if (most < 1e-5) break;
    }
    return glm::length(dvec3(left[3], left[4], left[5])) * UNIT / TURNS;
}

// Turning as wanted comes first: an overloaded ship would tip over while it strains to climb. So when the jets cannot do
// both, less push is asked for until the turn is right.
void Computer::share_out(const dvec3& com, const Wrench& want) {
    const double fair = 1.5e4 + 0.05 * glm::length(want.torque);
    if (burn_for(com, want) < fair) return;
    double low = 0, high = 1;
    for (int i = 0; i < 6; ++i) {
        const double mid = (low + high) / 2;
        (burn_for(com, {want.force * mid, want.torque}) < fair ? low : high) = mid;
    }
    burn_for(com, {want.force * low, want.torque});
}

Wrench Computer::step(const dvec3& com, const State& s, const Pilot* pilot, double dt) {
    ask_.resize(jets.size(), 0);
    fire.resize(jets.size(), 0);
    const dquat back = glm::conjugate(s.rot);
    const dvec3 spin = back * s.spin;
    const Pilot none;
    const Pilot& p = pilot ? *pilot : none;
    const bool hands_off = glm::length(p.turn) < 0.01 && std::abs(p.move.x) < 0.01 && std::abs(p.move.z) < 0.01;
    // Once a foot is down on uneven ground it lets go as well, and sinks onto the others.
    const bool down = s.legs >= 3 || (s.legs >= 1 && s.clearance < 0.5);
    resting = down && hands_off && p.move.y <= 0 && glm::length(s.vel) < 1.5 && assist;

    if (resting || !assist || !engines) holding_ = steady_ = parked_ = false;
    if (!engines || resting) {
        std::fill(ask_.begin(), ask_.end(), 0.0);
    } else if (!assist) {
        // Stick and throttle go straight to the jets; nobody corrects anything.
        const dvec3 turn(p.turn.x, -p.turn.y, -p.turn.z);
        for (size_t i = 0; i < jets.size(); ++i) {
            const dvec3 arm = glm::cross(jets[i].at - com, jets[i].push);
            const double twist = glm::length(arm) > 0.5 ? std::max(glm::dot(glm::normalize(arm), turn), 0.0) : 0;
            ask_[i] = std::clamp(std::max(glm::dot(jets[i].push, p.move), 0.0) + twist * 0.35, 0.0, 1.0);
        }
    } else {
        dvec3 vel(0), turn(0);   // wanted: speed in the world, turning in the ship
        if (pilot) {
            const double side = std::min(limit, 60.0);
            vel = s.rot * (p.move * dvec3(side, side, p.move.z < 0 ? limit : side));
            turn = dvec3(p.turn.x * 0.9, -p.turn.y * 0.7, -p.turn.z * 1.6);
            holding_ = false;
        }
        // Along a globe "straight on" bends with the ground.
        const dquat bend(hold_up_, s.up);
        hold_vel_ = bend * hold_vel_;
        hold_rot_ = glm::normalize(bend * hold_rot_);
        hold_up_ = s.up;
        if (!pilot) {
            if (!holding_) hold_vel_ = glm::length(s.vel) < 3 ? dvec3(0) : s.vel;
            holding_ = true;
            vel = hold_vel_;
        }
        // Asked to stand still, it comes to a halt and then keeps to the spot.
        if (glm::length(vel) > 0.01) {
            parked_ = false;
        } else {
            if (!parked_ && glm::length(s.vel) < 0.3) parked_ = true, spot_ = s.pos;
            if (parked_) {
                const dvec3 off = spot_ - s.pos;
                if (glm::length(off) > 5) parked_ = false;   // pushed away; start anew
                else vel = off * 0.8;
            }
        }
        // A stick let go of first stops the turn, then keeps the attitude.
        if (glm::length(turn) > 0.01) {
            steady_ = false;
        } else {
            if (!steady_ && glm::length(spin) < 0.1) steady_ = true, hold_rot_ = s.rot;
        }
        if (steady_) {
            dquat off = back * hold_rot_;
            if (off.w < 0) off = -off;
            turn = dvec3(off.x, off.y, off.z) * 4.0;
            if (glm::length(turn) > 0.8) turn *= 0.8 / glm::length(turn);
        }
        // With the legs out it never sinks faster than it can still stop.
        const double sink = glm::dot(vel, s.up), slowest = -std::max(0.8, s.clearance * 0.4);
        if (gear_down && sink < slowest) vel += s.up * (slowest - sink);
        dvec3 push = back * (vel - s.vel) * 1.5;
        if (glm::length(push) > 40) push *= 40 / glm::length(push);
        Wrench want;
        want.force = s.mass * (push - back * s.gravity) - s.air.force;
        want.torque = INERTIA * (turn - spin) * 5.0 + glm::cross(spin, INERTIA * spin) - s.air.torque - s.load;
        share_out(com, want);
    }
    Wrench out;
    for (size_t i = 0; i < jets.size(); ++i) {
        fire[i] += (ask_[i] - fire[i]) * (1 - std::exp(-dt / 0.05));   // a flame needs a moment
        const dvec3 f = jets[i].push * (jets[i].most * jets[i].works * fire[i]);
        out.force += f;
        out.torque += glm::cross(jets[i].at - com, f);
    }
    return out;
}

}   // namespace ship
