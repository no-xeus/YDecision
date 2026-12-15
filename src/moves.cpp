#define GLM_ENABLE_EXPERIMENTAL
#include "moves.h"
#include <glm/gtx/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

using glm::dvec3;
using glm::quat;
using glm::vec2;
using glm::vec3;

asm(".section .rodata\n.balign 16\nmoves_bin:\n.incbin \"" MOVES_BIN "\"\nmoves_bin_end:\n.previous\n");
extern "C" const unsigned char moves_bin[], moves_bin_end[];

namespace {
constexpr int FPS = 30, DIMS = 27;
constexpr float SEARCH_EVERY = 0.1f;   // seconds
constexpr float FADE = 0.09f;          // seconds in which half of a change-over is gone
constexpr float STAY = 0.03f;          // how much better another moment has to be
constexpr int TAIL = 4;                // frames before the end of a clip from which one must leave it
constexpr int TRAJECTORY = 12;         // the first numbers of a moment are the way ahead, the rest is the pose
constexpr int WALK = 1;                // the kind of moment wanted; the file also has people who crouch
constexpr int HIP[2] = {ThighL, ThighR};
constexpr double LET_GO = 0.22;        // metres a planted foot may be left behind
constexpr float FOOT_FADE = 0.06f;

// way ahead: 3 x place, 3 x facing; feet: places, speeds; hips: speed
constexpr struct {
    int from, count;
    float weight;
} GROUPS[] = {{0, 6, 1.1f}, {6, 6, 0.9f}, {12, 6, 0.8f}, {18, 6, 0.8f}, {24, 3, 1.1f}};

vec3 turn_of(quat q) {
    if (q.w < 0) q = -q;
    const vec3 v(q.x, q.y, q.z);
    const float s = glm::length(v);
    return s < 1e-6f ? v * 2.0f : v * (2 * std::atan2(s, q.w) / s);
}
quat by_turn(const vec3& v) {
    const float a = glm::length(v);
    if (a < 1e-6f) return glm::normalize(quat(1, v.x * 0.5f, v.y * 0.5f, v.z * 0.5f));
    return glm::angleAxis(a, v / a);
}
// critically damped, towards zero
template <class V> void fade(V& x, vec3& v, float half, float dt) {
    const float y = 2 * 0.69314718f / half, e = std::exp(-y * dt);
    const vec3 j = v + vec3(x) * y;
    x = (x + V(j * dt)) * typename V::value_type(e);
    v = (v - j * (y * dt)) * e;
}
quat shortest(const vec3& a, const vec3& b) { return glm::rotation(glm::normalize(a), glm::normalize(b)); }
}   // namespace

Moves::Recording::Recording() {
    const unsigned char* p = moves_bin;
    const size_t size = size_t(moves_bin_end - moves_bin);
    int32_t head[8] = {};
    if (size >= sizeof head) memcpy(head, p, sizeof head);
    frames_ = head[2];
    const size_t n = size_t(std::max(frames_, 0)), need = sizeof head + BONES * 16 + n * (BONES * 8 + 12 + 8 + 4 + 8 + 4 + 4 + DIMS * 4);
    if (head[0] != 0x45564F4D || head[1] != 1 || head[3] != BONES || head[4] != DIMS || head[5] != FPS || size != need)
        throw std::runtime_error("models/moves.bin is not there as a whole; `git lfs pull` fetches it");
    p += sizeof head;
    auto take = [&](auto& to, size_t count) {
        to.resize(count);
        memcpy(to.data(), p, count * sizeof to[0]);
        p += count * sizeof to[0];
    };
    std::vector<float> spin;
    take(parents_, BONES);
    take(offsets_, BONES);
    take(joints_, n * BONES * 4);
    take(pelvis_, n);
    take(speed_, n);
    take(spin, n);
    take(down_, n * 2);
    take(ends_, n);
    take(kinds_, n);
    take(feats_, n * DIMS);

    // Numbers of one group share a scale, so that small but steady ones are not blown up.
    mean_.assign(DIMS, 0);
    scale_.assign(DIMS, 1);
    for (const auto& g : GROUPS) {
        double spread = 0;
        for (int d = g.from; d < g.from + g.count; ++d) {
            double sum = 0, squares = 0;
            for (size_t f = 0; f < n; ++f) {
                const double x = feats_[f * DIMS + size_t(d)];
                sum += x, squares += x * x;
            }
            mean_[size_t(d)] = float(sum / double(n));
            spread += std::sqrt(std::max(0.0, squares / double(n) - sum / double(n) * (sum / double(n))));
        }
        for (int d = g.from; d < g.from + g.count; ++d) scale_[size_t(d)] = float(g.weight / (spread / g.count) / std::sqrt(double(g.count)));
    }
    for (size_t f = 0; f < n; ++f)
        for (size_t d = 0; d < DIMS; ++d) feats_[f * DIMS + d] = (feats_[f * DIMS + d] - mean_[d]) * scale_[d];
}

const Moves::Recording& Moves::recording() {
    static const Recording data;
    return data;
}

Moves::Moves() {
    off_.rot.fill(quat(1, 0, 0, 0));
    for (int b = 0; b < BONES; ++b) pose_.rot[size_t(b)] = joint_at(at_, b);
    hips_ = pelvis_at(at_);
}

quat Moves::joint(int f, int b) const {
    const int16_t* q = &data_.joints_[(size_t(f) * BONES + size_t(b)) * 4];
    return glm::normalize(quat(q[3], q[0], q[1], q[2]));
}
quat Moves::joint_at(float f, int b) const {
    const int lo = int(f), hi = std::min(lo + 1, last_of(f));
    return glm::slerp(joint(lo, b), joint(hi, b), f - float(lo));
}
vec3 Moves::pelvis_at(float f) const {
    const int lo = int(f), hi = std::min(lo + 1, last_of(f));
    return glm::mix(data_.pelvis_[size_t(lo)], data_.pelvis_[size_t(hi)], f - float(lo));
}
vec3 Moves::root_speed() const { return {data_.speed_[size_t(at_)].x, 0, data_.speed_[size_t(at_)].y}; }

// The difference between the old and the new moment is kept and fades, movement included.
void Moves::change_to(float f) {
    const float a0 = at_ >= 1 && data_.ends_[size_t(at_) - 1] == data_.ends_[size_t(at_)] ? at_ - 1 : at_;
    const float b1 = std::min(f + 1, float(last_of(f)));
    for (int b = 0; b < BONES; ++b) {
        const size_t i = size_t(b);
        const quat from = joint_at(at_, b), to = joint_at(f, b);
        off_.rot[i] = glm::normalize(off_.rot[i] * from * glm::conjugate(to));
        off_spin_[i] += (turn_of(from * glm::conjugate(joint_at(a0, b))) - turn_of(joint_at(b1, b) * glm::conjugate(to))) * float(FPS);
    }
    const vec3 from = pelvis_at(at_), to = pelvis_at(f);
    off_vel_ += ((from - pelvis_at(a0)) - (pelvis_at(b1) - to)) * float(FPS);
    off_pos_ += from - to;
    at_ = f;
}

void Moves::tick(const Path& ahead, float dt, float rate, bool search_now, bool stand) {
    at_ = std::min(at_ + dt * rate * float(FPS), float(last_of(at_)));
    since_ += dt;
    const bool ending = at_ >= float(last_of(at_) - TAIL);
    if (search_now || ending || since_ >= SEARCH_EVERY) {
        float want[DIMS];
        const size_t here = size_t(at_);
        const float* now = &data_.feats_[here * DIMS];
        for (size_t i = 0; i < 3; ++i) {
            want[i * 2] = ahead.place[i].x, want[i * 2 + 1] = ahead.place[i].y;
            want[6 + i * 2] = ahead.front[i].x, want[7 + i * 2] = ahead.front[i].y;
        }
        // Both ankles beside the root, 12 cm out, and nothing moves.
        constexpr float REST[DIMS - TRAJECTORY] = {0.12f, 0.08f, 0, -0.12f, 0.08f, 0};
        for (size_t d = 0; d < DIMS; ++d) want[d] = d < TRAJECTORY ? (want[d] - data_.mean_[d]) * data_.scale_[d] : stand ? (REST[d - TRAJECTORY] - data_.mean_[d]) * data_.scale_[d] : now[d];
        float best = 1e30f;
        size_t found = here;
        if (!ending && data_.kinds_[here] == WALK) {
            best = -STAY;
            for (size_t d = 0; d < DIMS; ++d) best += (now[d] - want[d]) * (now[d] - want[d]);
        }
        for (size_t f = 0; f < size_t(data_.frames_); ++f) {
            if (int(f) >= data_.ends_[f] - 1 - TAIL * 2 || data_.kinds_[f] != WALK) continue;
            const float* x = &data_.feats_[f * DIMS];
            float c = 0;
            for (size_t d = 0; d < TRAJECTORY; ++d) c += (x[d] - want[d]) * (x[d] - want[d]);
            if (c >= best) continue;
            for (size_t d = TRAJECTORY; d < DIMS; ++d) c += (x[d] - want[d]) * (x[d] - want[d]);
            if (c < best) best = c, found = f;
        }
        // The same stretch a few frames off is not worth a change.
        if (found != here && (ending || data_.ends_[found] != data_.ends_[here] || std::abs(int(found) - int(here)) > 5)) change_to(float(found));
        since_ = 0;
    }
    for (int b = 0; b < BONES; ++b) {
        const size_t i = size_t(b);
        vec3 x = turn_of(off_.rot[i]);
        fade(x, off_spin_[i], FADE, dt);
        off_.rot[i] = by_turn(x);
        pose_.rot[i] = glm::normalize(off_.rot[i] * joint_at(at_, b));
    }
    fade(off_pos_, off_vel_, FADE, dt);
    hips_ = pelvis_at(at_) + off_pos_;
}

void Moves::let_go() {
    for (Foot& f : feet_) f = {};
}

void Moves::world_of(const std::array<quat, BONES>& local, const vec3& hips, Bones& out) const {
    for (size_t b = 0; b < BONES; ++b) {
        const int p = data_.parents_[b];
        out.rot[b] = p < 0 ? local[b] : glm::normalize(out.rot[size_t(p)] * local[b]);
        out.pos[b] = p < 0 ? hips : out.pos[size_t(p)] + out.rot[size_t(p)] * data_.offsets_[b];
    }
}

// Bends hip and knee so that the ankle gets to `to`.
void Moves::bend(Bones& p, int hip, const vec3& to) const {
    const size_t h = size_t(hip), k = h + 1, a = h + 2;
    const float upper = glm::length(data_.offsets_[k]), lower = glm::length(data_.offsets_[a]);
    vec3 way = to - p.pos[h];
    const float far = glm::clamp(glm::length(way), std::abs(upper - lower) + 0.02f, (upper + lower) * 0.998f);
    const vec3 dir = glm::normalize(way);
    // Where the knee points stays as recorded; nearly straight legs say little, so add the way the foot points.
    const vec3 line = glm::normalize(p.pos[a] - p.pos[h]), toe = p.pos[h + 3] - p.pos[a];
    vec3 out = p.pos[k] - (p.pos[h] + line * glm::dot(line, p.pos[k] - p.pos[h]));
    out += glm::normalize(toe - line * glm::dot(line, toe)) * 0.04f;
    out = shortest(line, dir) * out;
    out = glm::normalize(out - dir * glm::dot(dir, out));
    const float c = (upper * upper + far * far - lower * lower) / (2 * upper * far);
    const vec3 knee = p.pos[h] + dir * (upper * c) + out * (upper * std::sqrt(std::max(0.0f, 1 - c * c))), end = p.pos[h] + dir * far;
    p.rot[h] = glm::normalize(shortest(p.pos[k] - p.pos[h], knee - p.pos[h]) * p.rot[h]);
    p.rot[k] = glm::normalize(shortest(p.pos[a] - p.pos[k], end - knee) * p.rot[k]);
    p.pos[k] = knee;
    p.pos[a] = end;
}

Bones Moves::step(const Ground& g, float dt) {
    Bones p;
    world_of(pose_.rot, hips_, p);
    const vec3 recorded = root_speed();
    const float speed = glm::length(g.going);
    quat turned(1, 0, 0, 0);
    if (glm::length(recorded) > 0.5f && speed > 0.5f) {
        const float a = std::atan2(g.going.x, g.going.z) - std::atan2(recorded.x, recorded.z);
        turned = glm::angleAxis(glm::clamp(std::remainder(a, 6.2831853f), -0.7f, 0.7f), vec3(0, 1, 0));
    }
    const quat tipped = by_turn(g.lean);
    // The ball of the foot is what stays put; the heel comes up around it.
    vec3 goal[2];
    for (int s = 0; s < 2; ++s) {
        Foot& foot = feet_[s];
        const vec3 a = p.pos[size_t(HIP[s] + 3)], to_ball = a - p.pos[size_t(HIP[s] + 2)];
        vec3 flat = turned * vec3(a.x, 0, a.z);
        // Longer steps reach further fore and aft, not wider.
        const vec3 dir = speed > 0.5f ? g.going / speed : vec3(0, 0, 1);
        flat += dir * (glm::dot(dir, flat) * (g.stretch - 1));
        const vec3 want(flat.x, a.y + g.high[size_t(s)] + (foot.held ? 0 : std::max(0.0f, a.y - 0.06f) * g.lift), flat.z);
        const dvec3 place = g.at + g.rot * dvec3(want), up = g.rot * dvec3(0, 1, 0);
        const bool is_down = g.hold && data_.down_[size_t(at_) * 2 + size_t(s)];
        if (foot.held && (!is_down || glm::length(foot.place - place) > LET_GO)) {
            foot.held = false;
        } else if (!foot.held && is_down && glm::length(foot.slip) < 0.12) {
            foot.held = true;
            foot.place = place + foot.slip;
        }
        if (foot.held) {
            foot.slip = foot.place - place;
            // The height follows the recording: heel up, rolling off.
            foot.slip -= up * (glm::dot(foot.slip, up) * (1 - std::exp(-dt * 14)));
            foot.place = place + foot.slip;
            foot.slip_vel = vec3(0);
        } else {
            fade(foot.slip, foot.slip_vel, FOOT_FADE, dt);
        }
        goal[s] = vec3(glm::conjugate(g.rot) * (place + foot.slip - g.at)) - to_ball;
    }
    // Legs that don't reach pull the hips down.
    vec3 hips = tipped * hips_ + g.shift;
    hips.y += std::min(g.high[0], g.high[1]);
    const float reach = (glm::length(data_.offsets_[CalfL]) + glm::length(data_.offsets_[FootL])) * 0.995f;
    // Standing on a step they may go down a lot; running, the foot comes off the ground instead.
    const float deepest = 0.16f - 0.12f * glm::clamp((speed - 1.5f) / 3, 0.0f, 1.0f);
    float drop = 0;
    for (int s = 0; s < 2; ++s) {
        if (!feet_[s].held) continue;
        const vec3 by = goal[s] - (p.pos[size_t(HIP[s])] - hips_ + hips);
        const float side = by.x * by.x + by.z * by.z;
        if (side < reach * reach) {
            const float needs = -by.y - std::sqrt(reach * reach - side);
            if (needs > deepest + 0.02f) feet_[s].held = false;
            drop = std::max(drop, std::min(needs, deepest));
        } else {
            feet_[s].held = false;
        }
    }
    dip_ += (drop - dip_) * (1 - std::exp(-16 * dt));
    hips.y -= dip_;
    auto leaning = pose_.rot;
    leaning[0] = tipped * leaning[0];
    world_of(leaning, hips, p);
    for (int s = 0; s < 2; ++s) {
        const size_t h = size_t(HIP[s]);
        // Leaning is for the body; soles stay flat.
        const quat foot = glm::conjugate(tipped) * p.rot[h + 2], toes = glm::conjugate(tipped) * p.rot[h + 3];
        bend(p, HIP[s], goal[s]);
        p.rot[h + 2] = foot;
        p.rot[h + 3] = toes;
        p.pos[h + 3] = p.pos[h + 2] + foot * data_.offsets_[h + 3];
    }
    return p;
}
