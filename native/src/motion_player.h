#pragma once
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_vector4_array.hpp>
#include <vector>

// Plays recorded people. Finds the recorded moment that best carries on from the pose he is in towards where he
// is about to go, changes over to it without a jump, and fits the steps to the speed he really has.
// Everything is relative to the root: on the ground below the pelvis, +Z the way he faces.
class MotionPlayer : public godot::RefCounted {
	GDCLASS(MotionPlayer, godot::RefCounted)

	using Vec = godot::Vector3;
	using Quat = godot::Quaternion;

	int frames = 0, bones = 0, dims = 0, fps = 30;
	std::vector<int32_t> parents, ends, kinds, down;
	std::vector<Vec> offsets, pelvis;
	std::vector<int16_t> joints;
	std::vector<float> speed, spin, feats, mean, scale;

	float at = 0.0f; // frame being played
	float since = 0.0f; // seconds since the last search
	int kind = 1;
	bool fresh = true;
	float cost = 0.0f;

	// what is left of the last change-over, fading out
	std::vector<Quat> off_rot, pose_rot;
	std::vector<Vec> off_spin;
	Vec off_pos, off_vel, pose_pelvis;
	Vec lean;
	float dip = 0.0f; // metres the hips are pulled down

	struct Foot {
		bool held = false;
		Vec place; // in the world
		Vec slip; // between where the recording has it and where it is
		Vec slip_vel;
	} feet[2];

	Quat joint(int frame, int bone) const;
	Quat joint_at(float f, int bone) const;
	Vec pelvis_at(float f) const;
	int last_of(float f) const { return ends[(int)f] - 1; }
	void change_to(float f);
	void bend(std::vector<Quat> &rot, std::vector<Vec> &pos, int hip, Vec to);
	void world_of(const std::vector<Quat> &local, Vec hips, std::vector<Quat> &rot, std::vector<Vec> &pos) const;

protected:
	static void _bind_methods();

public:
	bool load(const godot::String &path);
	int get_version() const { return 3; }
	int get_frames() const { return frames; }
	float get_frame() const { return at; }
	float get_cost() const { return cost; }
	void set_frame(float f);
	godot::Vector3 get_root_speed() const;
	void tick(const godot::PackedFloat32Array &ahead, int want_kind, float dt, float rate, bool search_now);
	godot::PackedVector4Array get_pose() const;
	godot::Vector3 get_pelvis() const { return pose_pelvis; }
	godot::PackedVector4Array step(const godot::Transform3D &root, const godot::Vector3 &going, float stretch, float lift, float ground_l, float ground_r, bool hold, float dt);
	void set_lean(const godot::Vector3 &turned) { lean = turned; } // of the whole body over its feet, axis times angle
	bool is_foot_held(int side) const { return feet[side & 1].held; }
	godot::Vector3 get_foot_place(int side) const { return feet[side & 1].place; }
};
