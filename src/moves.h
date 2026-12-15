#pragma once
// Plays recorded people. Finds the recorded moment that best carries on from the pose one is in towards where one is
// about to go, changes over to it without a jump, and fits the steps to the speed one really has.
// Everything is relative to the root: on the ground below the hips, y up, +z the way the body faces, +x to its left.
#include <array>
#include <cstdint>
#include <glm/gtc/quaternion.hpp>
#include <vector>

// In the order of models/moves.bin and models/body.mesh.
enum Bone {
    Pelvis, Spine1, Spine2, Spine3, Neck, Head, ClavicleL, UpperArmL, LowerArmL, HandL, ClavicleR, UpperArmR, LowerArmR, HandR,
    ThighL, CalfL, FootL, BallL, ThighR, CalfR, FootR, BallR, BONES
};

struct Bones {                              // a pose
    std::array<glm::quat, BONES> rot;       // relative to the bone before, or to the root
    std::array<glm::vec3, BONES> pos;       // filled in when rot is relative to the root
};

class Moves {
public:
    Moves();                                // the recordings are part of the program

    static constexpr std::array<float, 3> AHEAD{0.2f, 0.4f, 0.7f};   // seconds
    struct Path {                           // where one will be, and face, after those times; x and z
        std::array<glm::vec2, 3> place, front;
    };
    void tick(const Path& ahead, float dt, float rate, bool search_now, bool stand);   // stand: come to rest, feet side by side

    struct Ground {                         // what the steps are fitted to
        glm::dvec3 at{0};                   // the root, in any frame that does not jump
        glm::dquat rot{1, 0, 0, 0};
        glm::vec3 going{0};                 // speed relative to the root
        float stretch = 1;                  // how much longer than recorded the steps are
        float lift = 0;                     // how much higher the feet come up, 0.3 is a third
        std::array<float, 2> high{0, 0};    // ground below each foot, above the root
        glm::vec3 lean{0};                  // of the body over its feet, axis times angle
        glm::vec3 shift{0};                 // of the hips
        bool hold = true;                   // feet stay put while they are down
    };
    Bones step(const Ground& g, float dt);  // relative to the root
    void let_go();                          // of the ground, when the frame changes

    glm::vec3 root_speed() const;           // as recorded
    glm::vec3 hips() const { return hips_; }
    const Bones& recorded() const { return pose_; }   // relative to the bone before
    bool held(int side) const { return feet_[side].held; }
    glm::dvec3 foot_place(int side) const { return feet_[side].place; }
    int frames() const { return data_.frames_; }

    void world_of(const std::array<glm::quat, BONES>& local, const glm::vec3& hips, Bones& out) const;
    int parent(int bone) const { return data_.parents_[size_t(bone)]; }
    glm::vec3 offset(int bone) const { return data_.offsets_[size_t(bone)]; }

private:
    glm::quat joint(int f, int b) const;
    glm::quat joint_at(float f, int b) const;
    glm::vec3 pelvis_at(float f) const;
    int last_of(float f) const { return data_.ends_[size_t(f)] - 1; }
    void change_to(float f);
    void bend(Bones& p, int hip, const glm::vec3& to) const;

    // The recording and search tables are immutable. Each actor keeps only playback state.
    struct Recording {
        Recording();
        int frames_ = 0;
        std::vector<int32_t> parents_, ends_, kinds_, down_;
        std::vector<glm::vec3> offsets_, pelvis_;
        std::vector<int16_t> joints_;
        std::vector<glm::vec2> speed_;
        std::vector<float> feats_, mean_, scale_;
    };
    static const Recording& recording();
    const Recording& data_ = recording();

    float at_ = 0, since_ = 1e9f;           // frame being played; seconds since the last search
    Bones pose_, off_;                      // what is left of the last change-over fades out
    std::array<glm::vec3, BONES> off_spin_;
    glm::vec3 off_pos_{0}, off_vel_{0}, hips_{0};
    float dip_ = 0;                         // metres the hips are pulled down
    struct Foot {
        bool held = false;
        glm::dvec3 place{0};                // in the outer frame
        glm::dvec3 slip{0};                 // between where the recording has it and where it is
        glm::vec3 slip_vel{0};
    } feet_[2];
};
