#include "motion_player.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/core/class_db.hpp>

using namespace godot;

namespace {
const float SEARCH_EVERY = 0.1f; // seconds
const float FADE = 0.09f; // seconds in which half of a change-over is gone
const float STAY = 0.03f; // how much better another moment has to be
const int TAIL = 4; // frames before the end of a clip from which he must leave it
const int TRAJECTORY = 12; // the first numbers of a moment are the way ahead, the rest is the pose
const int HIP[2] = { 14, 18 };
const float LET_GO = 0.22f; // metres a planted foot may be left behind
const float FOOT_FADE = 0.06f;

// way ahead: 3 x place, 3 x facing; feet: places, speeds; hips: speed
const struct {
	int from, count;
	float weight;
} GROUPS[] = { { 0, 6, 1.1f }, { 6, 6, 0.9f }, { 12, 6, 0.8f }, { 18, 6, 0.8f }, { 24, 3, 1.1f } };

Vector3 rotation_vector(Quaternion q) {
	if (q.w < 0.0f) {
		q = -q;
	}
	Vector3 v(q.x, q.y, q.z);
	float s = v.length();
	return s < 1e-6f ? v * 2.0f : v * (2.0f * std::atan2(s, q.w) / s);
}

Quaternion from_vector(const Vector3 &v) {
	float a = v.length();
	if (a < 1e-6f) {
		return Quaternion(v.x * 0.5f, v.y * 0.5f, v.z * 0.5f, 1.0f).normalized();
	}
	Vector3 s = v * (std::sin(a * 0.5f) / a);
	return Quaternion(s.x, s.y, s.z, std::cos(a * 0.5f));
}

// critically damped, towards zero
void fade(Vector3 &x, Vector3 &v, float half, float dt) {
	float y = 2.0f * 0.69314718f / half;
	Vector3 j = v + x * y;
	float e = std::exp(-y * dt);
	x = (x + j * dt) * e;
	v = (v - j * (y * dt)) * e;
}

Quaternion shortest(Vector3 a, Vector3 b) {
	a.normalize();
	b.normalize();
	float d = a.dot(b);
	if (d < -0.9999f) {
		return Quaternion(1, 0, 0, 0);
	}
	Vector3 c = a.cross(b);
	return Quaternion(c.x, c.y, c.z, 1.0f + d).normalized();
}
} // namespace

void MotionPlayer::_bind_methods() {
	ClassDB::bind_method(D_METHOD("load", "path"), &MotionPlayer::load);
	ClassDB::bind_method(D_METHOD("get_version"), &MotionPlayer::get_version);
	ClassDB::bind_method(D_METHOD("get_frames"), &MotionPlayer::get_frames);
	ClassDB::bind_method(D_METHOD("get_frame"), &MotionPlayer::get_frame);
	ClassDB::bind_method(D_METHOD("get_cost"), &MotionPlayer::get_cost);
	ClassDB::bind_method(D_METHOD("set_frame", "frame"), &MotionPlayer::set_frame);
	ClassDB::bind_method(D_METHOD("get_root_speed"), &MotionPlayer::get_root_speed);
	ClassDB::bind_method(D_METHOD("tick", "ahead", "kind", "dt", "rate", "search_now"), &MotionPlayer::tick);
	ClassDB::bind_method(D_METHOD("get_pose"), &MotionPlayer::get_pose);
	ClassDB::bind_method(D_METHOD("get_pelvis"), &MotionPlayer::get_pelvis);
	ClassDB::bind_method(D_METHOD("step", "root", "going", "stretch", "lift", "ground_l", "ground_r", "hold", "dt"), &MotionPlayer::step);
	ClassDB::bind_method(D_METHOD("set_lean", "turned"), &MotionPlayer::set_lean);
	ClassDB::bind_method(D_METHOD("is_foot_held", "side"), &MotionPlayer::is_foot_held);
	ClassDB::bind_method(D_METHOD("get_foot_place", "side"), &MotionPlayer::get_foot_place);
}

bool MotionPlayer::load(const String &path) {
	PackedByteArray file = FileAccess::get_file_as_bytes(path);
	const uint8_t *p = file.ptr();
	int64_t left = file.size();
	int32_t head[8];
	if (left < (int64_t)sizeof(head)) {
		ERR_FAIL_V_MSG(false, "No motion in " + path);
	}
	std::memcpy(head, p, sizeof(head));
	ERR_FAIL_COND_V_MSG(head[0] != 0x45564F4D || head[1] != 1, false, "Not a motion file: " + path);
	frames = head[2];
	bones = head[3];
	dims = head[4];
	fps = head[5];
	int64_t need = sizeof(head) + (int64_t)bones * 16 + (int64_t)frames * (bones * 8 + 12 + 8 + 4 + 8 + 4 + 4 + dims * 4);
	ERR_FAIL_COND_V_MSG(left != need || bones != 22 || dims != 27, false, "Motion file has the wrong size: " + path);
	p += sizeof(head);
	auto take = [&p](auto &to, size_t count) {
		to.resize(count);
		std::memcpy(to.data(), p, count * sizeof(to[0]));
		p += count * sizeof(to[0]);
	};
	auto take_vectors = [&](std::vector<Vec> &to, size_t count) {
		std::vector<float> raw;
		take(raw, count * 3);
		to.resize(count);
		for (size_t i = 0; i < count; i++) {
			to[i] = Vec(raw[i * 3], raw[i * 3 + 1], raw[i * 3 + 2]);
		}
	};
	take(parents, bones);
	take_vectors(offsets, bones);
	take(joints, (size_t)frames * bones * 4);
	take_vectors(pelvis, frames);
	take(speed, (size_t)frames * 2);
	take(spin, frames);
	take(down, (size_t)frames * 2);
	take(ends, frames);
	take(kinds, frames);
	take(feats, (size_t)frames * dims);

	// Numbers of one group share a scale, so that small but steady ones are not blown up.
	mean.assign(dims, 0.0f);
	scale.assign(dims, 1.0f);
	for (const auto &g : GROUPS) {
		double spread = 0.0;
		for (int d = g.from; d < g.from + g.count; d++) {
			double sum = 0.0, squares = 0.0;
			for (int f = 0; f < frames; f++) {
				double x = feats[(size_t)f * dims + d];
				sum += x;
				squares += x * x;
			}
			mean[d] = sum / frames;
			spread += std::sqrt(std::max(0.0, squares / frames - (sum / frames) * (sum / frames)));
		}
		for (int d = g.from; d < g.from + g.count; d++) {
			scale[d] = g.weight / (spread / g.count) / std::sqrt((float)g.count);
		}
	}
	for (int f = 0; f < frames; f++) {
		for (int d = 0; d < dims; d++) {
			float &x = feats[(size_t)f * dims + d];
			x = (x - mean[d]) * scale[d];
		}
	}
	off_rot.assign(bones, Quat());
	pose_rot.assign(bones, Quat());
	off_spin.assign(bones, Vec());
	set_frame(0);
	return true;
}

Quaternion MotionPlayer::joint(int f, int b) const {
	const int16_t *q = &joints[((size_t)f * bones + b) * 4];
	return Quat(q[0], q[1], q[2], q[3]).normalized();
}

Quaternion MotionPlayer::joint_at(float f, int b) const {
	int lo = (int)f, hi = std::min(lo + 1, last_of(f));
	return joint(lo, b).slerp(joint(hi, b), f - lo);
}

Vector3 MotionPlayer::pelvis_at(float f) const {
	int lo = (int)f, hi = std::min(lo + 1, last_of(f));
	return pelvis[lo].lerp(pelvis[hi], f - lo);
}

void MotionPlayer::set_frame(float f) {
	ERR_FAIL_COND(frames == 0);
	at = CLAMP(f, 0.0f, (float)(frames - 1));
	fresh = true;
	since = 1e9f;
	off_pos = off_vel = Vec();
	for (int b = 0; b < bones; b++) {
		off_rot[b] = Quat();
		off_spin[b] = Vec();
		pose_rot[b] = joint_at(at, b);
	}
	pose_pelvis = pelvis_at(at);
	feet[0] = feet[1] = Foot();
}

Vector3 MotionPlayer::get_root_speed() const {
	if (frames == 0) {
		return Vec();
	}
	int f = (int)at;
	return Vec(speed[f * 2], 0.0f, speed[f * 2 + 1]);
}

// The difference between the old and the new moment is kept and fades, movement included.
void MotionPlayer::change_to(float f) {
	float a0 = at >= 1.0f && ends[(int)at - 1] == ends[(int)at] ? at - 1.0f : at;
	float b1 = std::min(f + 1.0f, (float)last_of(f));
	for (int b = 0; b < bones; b++) {
		Quat from = joint_at(at, b), to = joint_at(f, b);
		Vec from_spin = rotation_vector(from * joint_at(a0, b).inverse()) * (float)fps;
		Vec to_spin = rotation_vector(joint_at(b1, b) * to.inverse()) * (float)fps;
		off_rot[b] = (off_rot[b] * from * to.inverse()).normalized();
		off_spin[b] += from_spin - to_spin;
	}
	Vec from = pelvis_at(at), to = pelvis_at(f);
	off_vel += ((from - pelvis_at(a0)) - (pelvis_at(b1) - to)) * (float)fps;
	off_pos += from - to;
	at = f;
}

void MotionPlayer::tick(const PackedFloat32Array &ahead, int want_kind, float dt, float rate, bool search_now) {
	ERR_FAIL_COND(frames == 0 || ahead.size() != TRAJECTORY);
	at = std::min(at + dt * rate * fps, (float)last_of(at));
	since += dt;
	bool ending = at >= last_of(at) - TAIL;
	if (search_now || ending || since >= SEARCH_EVERY || kind != want_kind) {
		float want[32];
		const float *now = &feats[(size_t)at * dims];
		for (int d = 0; d < dims; d++) {
			want[d] = d < TRAJECTORY ? (ahead[d] - mean[d]) * scale[d] : now[d];
		}
		float best = 1e30f;
		int found = (int)at;
		if (!ending && kinds[(int)at] == want_kind) {
			best = -STAY;
			for (int d = 0; d < dims; d++) {
				best += (now[d] - want[d]) * (now[d] - want[d]);
			}
		}
		const int here = (int)at;
		for (int f = 0; f < frames; f++) {
			if (f >= ends[f] - 1 - TAIL * 2 || kinds[f] != want_kind) {
				continue;
			}
			const float *x = &feats[(size_t)f * dims];
			float c = 0.0f;
			for (int d = 0; d < TRAJECTORY; d++) {
				c += (x[d] - want[d]) * (x[d] - want[d]);
			}
			if (c >= best) {
				continue;
			}
			for (int d = TRAJECTORY; d < dims; d++) {
				c += (x[d] - want[d]) * (x[d] - want[d]);
			}
			if (c < best) {
				best = c;
				found = f;
			}
		}
		cost = best;
		// The same stretch a few frames off is not worth a change
		if (found != here && (ending || ends[found] != ends[here] || std::abs(found - here) > 5)) {
			change_to((float)found);
		}
		kind = want_kind;
		since = 0.0f;
	}
	for (int b = 0; b < bones; b++) {
		Vec x = rotation_vector(off_rot[b]);
		fade(x, off_spin[b], FADE, dt);
		off_rot[b] = from_vector(x);
		pose_rot[b] = (off_rot[b] * joint_at(at, b)).normalized();
	}
	fade(off_pos, off_vel, FADE, dt);
	pose_pelvis = pelvis_at(at) + off_pos;
}

PackedVector4Array MotionPlayer::get_pose() const {
	PackedVector4Array out;
	out.resize(bones);
	for (int b = 0; b < bones; b++) {
		const Quat &q = pose_rot[b];
		out[b] = Vector4(q.x, q.y, q.z, q.w);
	}
	return out;
}

void MotionPlayer::world_of(const std::vector<Quat> &local, Vec hips, std::vector<Quat> &rot, std::vector<Vec> &pos) const {
	rot.resize(bones);
	pos.resize(bones);
	for (int b = 0; b < bones; b++) {
		int p = parents[b];
		rot[b] = p < 0 ? local[b] : rot[p] * local[b];
		pos[b] = p < 0 ? hips : pos[p] + rot[p].xform(offsets[b]);
	}
}

// Bends hip and knee so that the ankle gets to `to`; the foot keeps its direction.
void MotionPlayer::bend(std::vector<Quat> &rot, std::vector<Vec> &pos, int hip, Vec to) {
	const int knee = hip + 1, ankle = hip + 2, ball = hip + 3;
	const float upper = offsets[knee].length(), lower = offsets[ankle].length();
	Vec way = to - pos[hip];
	float far = CLAMP(way.length(), std::abs(upper - lower) + 0.02f, (upper + lower) * 0.998f);
	way = way.normalized() * far;
	// Where the knee points stays as recorded; nearly straight legs say little, so add the way the foot points.
	Vec line = (pos[ankle] - pos[hip]).normalized();
	Vec out = pos[knee] - (pos[hip] + line * line.dot(pos[knee] - pos[hip]));
	Vec toe = pos[ball] - pos[ankle];
	out += (toe - line * line.dot(toe)).normalized() * 0.04f;
	Quat carry = shortest(line, way);
	out = carry.xform(out);
	Vec dir = way.normalized();
	out = (out - dir * dir.dot(out)).normalized();
	float c = (upper * upper + far * far - lower * lower) / (2.0f * upper * far);
	Vec bent = pos[hip] + dir * (upper * c) + out * (upper * std::sqrt(std::max(0.0f, 1.0f - c * c)));
	Vec end = pos[hip] + way;
	rot[hip] = (shortest(pos[knee] - pos[hip], bent - pos[hip]) * rot[hip]).normalized();
	Quat turned = shortest(pos[ankle] - pos[knee], end - bent);
	rot[knee] = (turned * rot[knee]).normalized();
	pos[knee] = bent;
	pos[ankle] = end;
}

// Fits the recorded step to the ground and the speed he really has. Returns the pose; get_pelvis() is fitted as well.
//   going: his real speed, relative to the root   stretch: how much longer the steps have to be
//   lift: how much higher the feet come up between steps, 0.3 is a third
//   ground_*: height of the ground below each foot above the root   hold: whether feet stay put when down
PackedVector4Array MotionPlayer::step(const Transform3D &root, const Vector3 &going, float stretch, float lift, float ground_l, float ground_r, bool hold, float dt) {
	std::vector<Quat> rot;
	std::vector<Vec> pos;
	world_of(pose_rot, pose_pelvis, rot, pos);
	const float ground[2] = { ground_l, ground_r };
	const Transform3D back = root.affine_inverse();
	Vec recorded = get_root_speed();
	Quat turned;
	if (recorded.length() > 0.5f && going.length() > 0.5f) {
		float a = recorded.signed_angle_to(going, Vec(0, 1, 0));
		turned = Quat(Vec(0, 1, 0), CLAMP(a, -0.7f, 0.7f));
	}
	const Quat tipped = from_vector(lean);
	// The ball of the foot is what stays put; the heel comes up around it.
	Vec goal[2], to_ball[2];
	for (int s = 0; s < 2; s++) {
		Foot &foot = feet[s];
		Vec a = pos[HIP[s] + 3];
		to_ball[s] = a - pos[HIP[s] + 2];
		Vec flat = turned.xform(Vec(a.x, 0.0f, a.z));
		// Longer steps reach further fore and aft, not wider.
		Vec dir = going.length() > 0.5f ? going.normalized() : Vec(0, 0, 1);
		flat += dir * (dir.dot(flat) * (stretch - 1.0f));
		Vec want = Vec(flat.x, a.y + ground[s] + (foot.held ? 0.0f : std::max(0.0f, a.y - 0.06f) * lift), flat.z);
		Vec want_world = root.xform(want);
		bool is_down = hold && down[(size_t)at * 2 + s];
		if (foot.held && (!is_down || Vec(foot.place - want_world).length() > LET_GO)) {
			foot.held = false;
		} else if (!foot.held && is_down && foot.slip.length() < 0.12f) {
			foot.held = true;
			foot.place = want_world + foot.slip;
		}
		if (foot.held) {
			foot.slip = foot.place - want_world;
			foot.slip.y *= std::exp(-dt * 14.0f); // the height follows the recording: heel up, rolling off
			foot.place.y = want_world.y + foot.slip.y;
			foot.slip_vel = Vec();
		} else {
			fade(foot.slip, foot.slip_vel, FOOT_FADE, dt);
		}
		goal[s] = back.xform(want_world + foot.slip) - to_ball[s];
	}
	// Legs that don't reach pull the hips down.
	Vec hips = tipped.xform(pose_pelvis);
	hips.y += std::min(ground_l, ground_r);
	const float reach = (offsets[HIP[0] + 1].length() + offsets[HIP[0] + 2].length()) * 0.995f;
	// Standing on stairs they may go down a lot; running, the foot comes off the ground instead.
	const float deepest = 0.16f - 0.12f * CLAMP((going.length() - 1.5f) / 3.0f, 0.0f, 1.0f);
	float drop = 0.0f;
	for (int s = 0; s < 2; s++) {
		if (!feet[s].held) {
			continue;
		}
		Vec joint = pos[HIP[s]] - pose_pelvis + hips;
		Vec by = goal[s] - joint;
		float side = by.x * by.x + by.z * by.z;
		if (side < reach * reach) {
			float by_this = -by.y - std::sqrt(reach * reach - side);
			if (by_this > deepest + 0.02f) {
				feet[s].held = false;
			}
			drop = std::max(drop, std::min(by_this, deepest));
		} else {
			feet[s].held = false;
		}
	}
	dip += (drop - dip) * (1.0f - std::exp(-16.0f * dt));
	hips.y -= dip;
	std::vector<Quat> leaning = pose_rot;
	leaning[0] = tipped * leaning[0];
	world_of(leaning, hips, rot, pos);
	for (int s = 0; s < 2; s++) {
		const Quat foot = tipped.inverse() * rot[HIP[s] + 2]; // leaning is for the body; soles stay flat
		const Quat toes = tipped.inverse() * rot[HIP[s] + 3];
		bend(rot, pos, HIP[s], goal[s]);
		rot[HIP[s] + 2] = foot;
		rot[HIP[s] + 3] = toes;
	}
	PackedVector4Array out;
	out.resize(bones);
	for (int b = 0; b < bones; b++) {
		Quat q = parents[b] < 0 ? rot[b] : (rot[parents[b]].inverse() * rot[b]).normalized();
		out[b] = Vector4(q.x, q.y, q.z, q.w);
	}
	pose_pelvis = hips;
	return out;
}
