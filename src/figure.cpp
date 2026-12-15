#define GLM_ENABLE_EXPERIMENTAL
#include "figure.h"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

using glm::dquat;
using glm::dvec3;
using glm::mat3;
using glm::quat;
using glm::vec3;

asm(".section .rodata\n.balign 16\nbody_mesh:\n.incbin \"" BODY_MESH "\"\nbody_mesh_end:\n.previous\n");
extern "C" const unsigned char body_mesh[], body_mesh_end[];

namespace {
constexpr float LEAN = 0.011f;      // radians for each m/s2 of push
constexpr float FORWARD = 0.013f;   // and for each m/s, into the way one runs
constexpr float LIFT = 0.35f;       // how much higher the feet come up at top speed
constexpr float QUICKEST = 1.3f;    // steps at most this much faster than recorded
constexpr float LONGEST = 1.45f;    // and this much longer
constexpr double THIN = 0.5;        // kg/m3: air nobody can breathe
constexpr double BEHIND = 0.10;     // metres the body stands behind the eyes
constexpr float EYE_AHEAD = 0.13f, EYE_ABOVE = 0.13f;   // of the neck

double angle(const dvec3& a, const dvec3& b, const dvec3& up) { return std::atan2(glm::dot(up, glm::cross(a, b)), glm::dot(a, b)); }
dvec3 flat(const dvec3& v, const dvec3& up) { return v - up * glm::dot(v, up); }
float toward(double rate, double dt) { return float(1 - std::exp(-rate * dt)); }
mat3 axes(const vec3& a, const vec3& about) {
    const vec3 x = glm::normalize(a), y = glm::normalize(about - x * glm::dot(x, about));
    return mat3(x, y, glm::cross(x, y));
}
vec3 mirrored(const vec3& v, int side) { return side ? vec3(-v.x, v.y, v.z) : v; }
// Turns a bone and all that hangs on it.
void swing(const Moves& m, Bones& p, int bone, const quat& by) {
    std::array<bool, BONES> on{};
    const vec3 about = p.pos[size_t(bone)];
    for (int b = bone; b < BONES; ++b) {
        on[size_t(b)] = b == bone || (m.parent(b) >= 0 && on[size_t(m.parent(b))]);
        if (!on[size_t(b)]) continue;
        p.rot[size_t(b)] = glm::normalize(by * p.rot[size_t(b)]);
        p.pos[size_t(b)] = about + by * (p.pos[size_t(b)] - about);
    }
}
}   // namespace

const BodyFile& body_file() {
    static const BodyFile file = [] {
        const std::span<const unsigned char> f{body_mesh, body_mesh_end};
        uint32_t head[8] = {};   // a mark, then how many parts, links, vertices, indices, complexions
        if (f.size() > sizeof head) memcpy(head, f.data(), sizeof head);
        constexpr size_t VERTEX = 32;
        const size_t need = sizeof head + head[1] * 40 + head[5] * 32 + BONES * 28 + 24 + head[2] * 32 + size_t(head[3]) * VERTEX + size_t(head[4]) * 4;
        if (head[0] != 0x59444F43 || head[6] != 1 || f.size() != need) throw std::runtime_error("models/body.mesh does not fit this program");
        BodyFile b;
        const unsigned char* p = f.data() + sizeof head;
        auto take = [&](void* to, size_t bytes) {
            memcpy(to, p, bytes);
            p += bytes;
        };
        for (uint32_t i = 0; i < head[1]; ++i) {
            uint32_t n[5];
            char name[20];
            take(n, sizeof n);
            take(name, sizeof name);
            name[19] = 0;
            if (n[2] >= SLOTS) throw std::runtime_error("models/body.mesh has a part for an unknown place");
            auto& kinds = b.kinds[n[2]];
            if (kinds.empty() || kinds.back() != name) kinds.push_back(name);   // parts of one kind follow each other
            // Contiguous detail meshes with the same coverage can share one draw.
            if (!b.parts.empty()) {
                auto& last = b.parts.back();
                if (last.slot == Slot(n[2]) && last.kind == int(kinds.size()) - 1 && last.hidden == n[3] &&
                    last.bit == int(n[4]) && last.first + last.count == n[0]) {
                    last.count += n[1];
                    continue;
                }
            }
            b.parts.push_back({n[0], n[1], Slot(n[2]), n[3], int(n[4]), int(kinds.size()) - 1});
        }
        for (uint32_t i = 0; i < head[5]; ++i) {
            char name[20];
            vec3 tone;
            take(name, sizeof name);
            take(&tone, sizeof tone);
            name[19] = 0;
            b.tones.push_back({name, tone});
        }
        for (size_t i = 0; i < BONES; ++i) {
            float q[7];
            take(q, sizeof q);
            b.rest_at[i] = {q[0], q[1], q[2]};
            b.rest[i] = glm::normalize(quat(q[6], q[3], q[4], q[5]));
        }
        take(&b.along, 12);
        take(&b.back, 12);
        b.links.resize(head[2]);
        static_assert(sizeof(Link) == 32);
        take(b.links.data(), head[2] * sizeof(Link));
        b.vertices = {p, size_t(head[3]) * VERTEX};
        b.indices = {p + b.vertices.size(), size_t(head[4]) * 4};
        return b;
    }();
    return file;
}
uint32_t BodyFile::hides(const std::array<int, SLOTS>& wears) const {
    uint32_t bits = 0;
    for (const Part& p : parts)
        if (p.bit >= 0 && wears[p.slot] == p.kind) bits |= 1u << p.bit;
    return bits;
}

Figure::Figure() : rest_(body_file().rest), rest_at_(body_file().rest_at) {
    // Degrees about the axes of the standing body: x forward (+) and back, y, z.
    rise_ = posed({{ThighL, {-50, 0, 0}}, {CalfL, {60, 0, 0}}, {ThighR, {5, 0, 0}}, {CalfR, {30, 0, 0}}, {FootR, {25, 0, 0}}, {UpperArmL, {15, 0, -20}},
                   {LowerArmL, {-35, 0, 0}}, {UpperArmR, {-25, 0, 20}}, {LowerArmR, {-35, 0, 0}}, {Spine1, {6, 0, 0}}});
    fall_ = posed({{ThighL, {-35, 0, 0}}, {CalfL, {42, 0, 0}}, {ThighR, {-12, 0, 0}}, {CalfR, {35, 0, 0}}, {UpperArmL, {-15, 0, 8}}, {LowerArmL, {-25, 0, 0}},
                   {UpperArmR, {-15, 0, -8}}, {LowerArmR, {-25, 0, 0}}, {Spine1, {6, 0, 0}}});
    // As people hang in the water or in orbit.
    drift_ = posed({{ThighL, {-38, 0, 4}}, {CalfL, {52, 0, 0}}, {FootL, {20, 0, 0}}, {ThighR, {-28, 0, -4}}, {CalfR, {44, 0, 0}}, {FootR, {20, 0, 0}},
                    {UpperArmL, {-30, 0, -8}}, {LowerArmL, {-30, 0, 0}}, {UpperArmR, {-24, 0, 8}}, {LowerArmR, {-34, 0, 0}}, {Spine1, {8, 0, 0}}, {Spine2, {6, 0, 0}}});
    sit_ = posed({{Pelvis, {-8, 0, 0}}, {Spine1, {3, 0, 0}}, {ThighL, {-76, 0, -3}}, {CalfL, {72, 0, 0}}, {FootL, {10, 0, 0}}, {ThighR, {-76, 0, 3}}, {CalfR, {72, 0, 0}}, {FootR, {10, 0, 0}},
                  {UpperArmL, {10, 0, -20}}, {LowerArmL, {-20, 0, 0}}, {UpperArmR, {10, 0, 20}}, {LowerArmR, {-20, 0, 0}}});
    other_ = fall_;
}

Figure::Turns Figure::posed(std::initializer_list<std::pair<Bone, vec3>> degrees) const {
    Turns out;
    for (int b = 0; b < BONES; ++b) {
        const size_t i = size_t(b);
        const quat local = b ? glm::conjugate(rest_[size_t(moves_.parent(b))]) * rest_[i] : rest_[0];
        vec3 turn(0);
        for (const auto& [bone, d] : degrees)
            if (bone == b) turn = glm::radians(d);
        out[i] = glm::normalize(local * glm::conjugate(rest_[i]) * quat(turn) * rest_[i]);
    }
    return out;
}

// Both joints of the arm turn round the axis their hinge has in the model, so plates and bolts stay on the outer side.
void Figure::reach(Bones& p, int side, const Hand& h, float share) const {
    const size_t u = side ? UpperArmR : UpperArmL, l = u + 1, w = u + 2;
    const float a = glm::length(moves_.offset(int(l))), b = glm::length(moves_.offset(int(w)));
    const vec3 from = p.pos[u], way = vec3(h.wrist) - from, dir = glm::normalize(way);
    const float far = glm::clamp(glm::length(way), 0.2f, (a + b) * 0.995f);
    vec3 out(side ? -0.45f : 0.45f, -1, -0.25f);
    out = glm::normalize(out - dir * glm::dot(dir, out));
    const float c = (a * a + far * far - b * b) / (2 * a * far);
    const vec3 elbow = from + dir * (a * c) + out * (a * std::sqrt(std::max(0.0f, 1 - c * c))), end = from + dir * far, axis = glm::cross(dir, out);
    const vec3 rs = rest_at_[u], re = rest_at_[l], rw = rest_at_[w], rest_axis = glm::cross(rs - re, rw - re);
    const quat want[3] = {glm::quat_cast(axes(elbow - from, axis) * glm::transpose(axes(re - rs, rest_axis))) * rest_[u],
                          glm::quat_cast(axes(end - elbow, axis) * glm::transpose(axes(rw - re, rest_axis))) * rest_[l],
                          glm::quat_cast(axes(vec3(h.along), vec3(h.back)) * glm::transpose(axes(mirrored(body_file().along, side), mirrored(body_file().back, side)))) * rest_[w]};
    for (size_t i = 0; i < 3; ++i) {
        p.rot[u + i] = glm::normalize(glm::slerp(p.rot[u + i], want[i], share));
        if (i) p.pos[u + i] = p.pos[u + i - 1] + p.rot[u + i - 1] * moves_.offset(int(u + i));
    }
}

// Blinks every few seconds, and eyes that never rest on one spot for long.
static void lively(Pose& p, double t) {
    auto chance = [](double n) { const double s = std::sin(n * 127.1 + 3.7) * 43758.5453; return s - std::floor(s); };
    const double beat = 3.6, n = std::floor(t / beat), since = t - n * beat - chance(n) * 2.6;
    const float down = float(glm::smoothstep(0.0, 0.07, since) * (1 - glm::smoothstep(0.10, 0.25, since)));
    p.mood = glm::vec4(down, down, 0, 0);
    const double hop = 1.3, k = std::floor(t / hop), into = glm::smoothstep(0.0, 0.04, t - k * hop);
    auto spot = [&](double i) { return glm::dvec2((chance(i + 11) - .5) * .13, (chance(i + 57) - .5) * .07); };
    p.gaze = glm::vec2(glm::mix(spot(k - 1), spot(k), into));
}

const Pose& Figure::follow(const Sim& sim, const Person& me, const std::array<Hand, 2>& hands, bool own, double dt) {
    return animate(&sim, nullptr, me, hands, own, dt);
}

const Pose& Figure::on_surface(const Body& ground, const Person& me, double dt) {
    return animate(nullptr, &ground, me, {}, false, dt);
}

const Pose& Figure::animate(const Sim* sim, const Body* ground, const Person& me, const std::array<Hand, 2>& hands, bool own, double dt) {
    dt = glm::clamp(dt, 1e-4, 0.05);
    const ShipState ship = me.aboard && sim ? sim->ship() : ShipState{};
    const dquat into = glm::conjugate(ship.rot);   // the frame: the ship when aboard, otherwise the world
    const dvec3 up = glm::normalize(into * me.up), eyes = into * (me.eyes - ship.pos), feet = into * (me.feet - ship.pos);
    const dvec3 look = glm::normalize(flat(into * (me.rot * dvec3(0, 0, -1)), up)), wish = into * me.wish;
    const dvec3 going = me.on_ground ? flat(into * me.going, up) : into * me.going;
    const double speed = glm::length(flat(going, up));
    if (!known_ || aboard_ != me.aboard || glm::length(feet - feet_) > 3) {
        if (!known_ || glm::length(feet - feet_) > 3 || me.aboard != aboard_) moves_.let_go();
        known_ = true, aboard_ = me.aboard, turning_ = false;
        front_ = look, sink_ = 0, was_going_ = going, was_wish_ = wish, push_ = shift_ = vec3(0), high_ = {0, 0};
        feet_ = feet;
    }

    // ---- which way the body faces: to where one walks, half-way; standing, the feet follow only when the head has turned far
    front_ = glm::normalize(flat(front_, up));
    dvec3 want = look;
    double rate = 12;
    if (me.seated) {
        want = flat(dvec3(0, 0, -1), up);
        rate = 1000;
    } else if (speed > 0.4 && me.on_ground) {
        double a = angle(look, flat(going, up), up);
        if (std::abs(a) > 1.9) a -= std::copysign(3.14159265, a);
        want = glm::angleAxis(glm::clamp(a * 0.5, -0.75, 0.75), up) * look;
        turning_ = false;
    } else if (me.on_ground) {
        const double off = std::abs(angle(front_, look, up));
        turning_ = off > (turning_ ? 0.08 : 0.8);
        rate = 5;
        if (!turning_) want = front_;
    } else {
        rate = 4;
    }
    const double to_turn = angle(front_, want, up);
    double by = to_turn * double(toward(rate, dt));
    const double over = std::abs(to_turn - by) - 1.2;   // the neck turns no further
    if (over > 0 && want == look) by += std::copysign(over, to_turn);
    front_ = glm::angleAxis(by, up) * front_;

    // ---- the root. Steps lift the person in jumps; the body rises evenly.
    sink_ = glm::clamp(sink_ - glm::dot(feet - feet_, up), -0.35, 0.35) * std::exp(-(me.on_ground ? 18 : 60) * dt);
    feet_ = feet;
    Moves::Ground g;
    g.at = feet + up * sink_ - (me.seated ? dvec3(0) : look * BEHIND);
    g.rot = glm::normalize(glm::quat_cast(glm::dmat3(glm::cross(up, front_), up, front_)));
    const dquat back = glm::conjugate(g.rot);
    g.going = vec3(back * flat(going, up));

    // ---- the recordings
    Moves::Path path;
    {
        dvec3 v = flat(going, up), at(0);
        const dvec3 aim = me.on_ground ? flat(wish, up) : v;
        size_t k = 0;
        for (int i = 1; k < 3; ++i) {
            constexpr double T = 0.05;
            const dvec3 change = aim - v;
            const double most = me.grip * T, size = glm::length(change);
            v += size > most ? change * (most / size) : change;
            at += v * T;
            if (i * T < double(Moves::AHEAD[k]) - 1e-3) continue;
            const double a = angle(front_, want, up) * (1 - std::exp(-rate * i * T));
            const dvec3 p = back * at;
            path.place[k] = {float(p.x), float(p.z)};
            path.front[k] = {float(std::sin(a)), float(std::cos(a))};
            ++k;
        }
    }
    const float recorded = glm::length(moves_.root_speed());
    float quick = 1;
    if (speed > 0.3 && recorded > 0.3f) {
        const float need = float(speed) / recorded;
        quick = glm::clamp(std::sqrt(need), 0.75f, QUICKEST);
        g.stretch = glm::clamp(need / quick, 0.5f, LONGEST);
    }
    const bool changed = glm::length(wish - was_wish_) > 1.5;
    was_wish_ = wish;
    still_ = speed < 0.15 && glm::length(wish) < 0.1 && !turning_ ? still_ + dt : 0;
    moves_.tick(path, float(dt), quick, changed, still_ > 0.25);

    vec3 push = vec3(back * flat(going - was_going_, up) / dt);
    if (glm::length(push) > 30) push *= 30 / glm::length(push);
    was_going_ = going;
    push_ += (push - push_) * toward(7, dt);
    if (me.on_ground && !me.seated) g.lean = glm::cross(vec3(0, 1, 0), push_ * LEAN + g.going * (FORWARD * glm::smoothstep(2.0f, 6.0f, float(speed))));
    g.lift = LIFT * glm::smoothstep(3.0f, 8.0f, float(speed));
    g.hold = me.on_ground && !me.seated;
    g.high = high_;
    g.shift = me.seated ? vec3(0) : shift_;
    Bones p = moves_.step(g, float(dt));

    // ---- in the air and in the seat
    aloft_ = me.on_ground ? 0 : aloft_ + dt;
    const bool still = me.grip < 2.6;   // next to no gravity
    mix_ = me.seated ? 1 : mix_ + ((aloft_ > 0.1 ? 1 : 0) - mix_) * toward(aloft_ > 0.1 ? 10 : 14, dt);
    const Turns& like = me.seated ? sit_ : still ? drift_ : glm::dot(going, up) > 0.8 ? rise_ : fall_;
    const float hurry = me.seated ? 1 : toward(still ? 3 : 8, dt);
    for (size_t b = 0; b < BONES; ++b) other_[b] = mix_ < 0.02f ? like[b] : glm::slerp(other_[b], like[b], hurry);
    if (mix_ > 0.001f) {
        Turns mixed;
        for (size_t b = 0; b < BONES; ++b) {
            const int up_one = moves_.parent(int(b));
            const quat local = up_one < 0 ? p.rot[b] : glm::conjugate(p.rot[size_t(up_one)]) * p.rot[b];
            mixed[b] = glm::normalize(glm::slerp(local, other_[b], mix_));
        }
        moves_.world_of(mixed, glm::mix(p.pos[0], vec3(0, 0.95f, 0) + g.shift, mix_), p);
    }

    // ---- the back twists to where one looks, the head looks there
    const quat gaze(back * into * me.rot);
    const vec3 ahead = gaze * vec3(0, 0, -1);
    const float aside = glm::clamp(float(angle(front_, look, up)), -1.6f, 1.6f), low = -std::asin(glm::clamp(ahead.y, -1.0f, 1.0f));
    const float twist[] = {0.16f, 0.22f, 0.26f};
    const vec3 across = glm::angleAxis(aside, vec3(0, 1, 0)) * vec3(1, 0, 0);
    for (int i = 0; i < 3; ++i) swing(moves_, p, Spine1 + i, glm::angleAxis(low * (own ? 0.0f : 0.07f), across) * glm::angleAxis(aside * twist[i], vec3(0, 1, 0)));
    const quat head = glm::normalize(gaze * quat(0, 0, 1, 0) * rest_[Head]);   // eyes look along -z, the model along +z
    const quat half = glm::slerp(quat(1, 0, 0, 0), glm::normalize(head * glm::conjugate(p.rot[Head])), 0.4f);
    swing(moves_, p, Neck, half);
    swing(moves_, p, Head, glm::slerp(quat(1, 0, 0, 0), glm::normalize(head * glm::conjugate(p.rot[Head])), 0.9f));

    // Distribute standing height over the spine. Leave the feet planted and solve
    // arm reach afterwards. The seat fixes the eye and pelvis positions.
    if (!me.seated && this->look.stature != 0) {
        const vec3 extra = glm::normalize(p.pos[Neck] - p.pos[Pelvis]) * this->look.stature;
        for (int b = Spine1; b <= HandR; ++b)
            p.pos[b] += extra * std::min(float(b) / 4.0f, 1.0f);
    }

    // ---- the neck stays below the eyes
    const vec3 eye(back * (eyes - g.at)), side_look = glm::angleAxis(aside, vec3(0, 1, 0)) * vec3(0, 0, 1);
    vec3 miss = eye - side_look * (EYE_AHEAD + 0.06f * std::max(low, 0.0f)) - vec3(0, EYE_ABOVE, 0) - p.pos[Neck];
    if (me.seated) {
        for (vec3& v : p.pos) v += miss;
    } else {
        miss.y = 0;
        shift_ += miss * ((own ? 1.0f : 0.5f) * toward(own ? 14 : 4, dt));
        if (glm::length(shift_) > 0.22f) shift_ *= 0.22f / glm::length(shift_);
    }

    // ---- hands
    for (int s = 0; s < 2; ++s) {
        const size_t i = size_t(s);
        if (hands[i].use) {
            const dquat q = back * into;
            last_[i] = {true, back * (into * (hands[i].wrist - ship.pos) - g.at), q * hands[i].along, q * hands[i].back};
        }
        use_[i] += ((hands[i].use ? 1.0f : 0.0f) - use_[i]) * toward(12, dt);
        if (me.seated) use_[i] = hands[i].use;
        // Keep relaxed arms clear of the waist. Leave more space around
        // pouches even in a run. Reaching and seated poses own the arms fully.
        const bool bulky = this->look.wears[Harness] >= 0 || this->look.name(Top) == "parka";
        const Build build = this->look.build;
        const bool broad = build == Build::Broad || build == Build::Stocky || build == Build::Heavy;
        const float run = glm::smoothstep(1.0f, 4.5f, float(speed));
        const float clearance = glm::mix(bulky ? .17f : broad ? .13f : .092f, bulky ? .105f : .045f, run);
        const float free = (1 - use_[i]) * (1 - mix_);
        if (free > .001f)
            swing(moves_, p, s ? UpperArmR : UpperArmL, glm::angleAxis((s ? -1 : 1) * clearance * free, vec3(0, 0, 1)));
        if (use_[i] > 0.01f && last_[i].use) reach(p, s, last_[i], use_[i]);
    }

    // ---- the ground below each foot, for the next picture
    const dvec3 world_up = me.up;
    const dvec3 root = ship.pos + ship.rot * g.at;
    const dquat turned = glm::normalize(ship.rot * g.rot);
    for (size_t s = 0; s < 2; ++s) {
        float high = 0;
        if (me.on_ground && !me.seated) {
            vec3 ball = p.pos[s ? BallR : BallL];
            ball.y = 0;
            const dvec3 at = root + turned * dvec3(ball);
            if (ground) high = float(glm::clamp(-ground->altitude(at), -0.45, 0.5));
            else {
                const double hit = sim->ray(at + world_up * 0.5, at - world_up * 0.45);
                if (hit < 1) high = float(0.5 - 0.95 * hit);
            }
        }
        high_[s] += (high - high_[s]) * toward(24, dt);
    }

    pose_.at = root;
    pose_.rot = turned;
    pose_.bones = p;
    pose_.shown = true;
    pose_.own = own;
    pose_.wears = this->look.now(me.aboard || me.air > THIN, me.seated);
    pose_.build = this->look.build;
    pose_.dyes = this->look.dyes;
    pose_.features = this->look.features;
    pose_.finishing = this->look.finishing;
    pose_.tone = this->look.tone;
    pose_.scanned = this->look.scanned;
    awake_ += dt;
    lively(pose_, awake_);
    // From the resting body to this one; then what is stretched between two bones.
    const auto& links = body_file().links;
    pose_.moved.resize(BONES + links.size() * 3);
    for (size_t b = 0; b < BONES; ++b)
        pose_.moved[b] = glm::translate(glm::mat4(1), p.pos[b]) * glm::mat4_cast(glm::normalize(p.rot[b] * glm::conjugate(rest_[b]))) * glm::translate(glm::mat4(1), -rest_at_[b]);
    for (size_t i = 0; i < links.size(); ++i) {
        const Link& l = links[i];
        const glm::mat4 &a = pose_.moved[size_t(l.from)], &b = pose_.moved[size_t(l.to)];
        const vec3 at(a * glm::vec4(l.at, 1)), end(b * glm::vec4(l.end, 1)), was = l.end - l.at, is = end - at;
        // Each end keeps the twist of the bone it sits on.
        auto aimed = [&](const glm::mat4& bone, const vec3& from, const vec3& to) {
            return glm::translate(glm::mat4(1), to) * glm::mat4_cast(glm::rotation(glm::normalize(mat3(bone) * was), glm::normalize(is))) * glm::mat4(mat3(bone)) * glm::translate(glm::mat4(1), -from);
        };
        glm::mat4* out = &pose_.moved[BONES + i * 3];
        out[0] = aimed(a, l.at, at);
        out[1] = aimed(b, l.end, end);
        // A muscle keeps its bulk: shorter is thicker.
        const vec3 d = glm::normalize(was);
        const float longer = glm::clamp(glm::length(is) / glm::length(was), 0.3f, 2.0f), thick = glm::clamp(std::pow(longer, -0.7f), 0.75f, 1.45f);
        const mat3 stretch = mat3(thick) + glm::outerProduct(d, d) * (longer - thick);
        out[2] = out[0] * glm::translate(glm::mat4(1), l.at) * glm::mat4(stretch) * glm::translate(glm::mat4(1), -l.at);
    }
    return pose_;
}
