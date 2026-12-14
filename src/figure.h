#pragma once
// The body of the person: recorded steps on the ground, poses of its own in the air, in the seat and for what the hands
// hold. Follows what `Sim` does with the person and never moves it. Knows nothing about Vulkan; src/suit draws it.
#include "moves.h"
#include "sim.h"
#include <span>

struct Pose {
    glm::dvec3 at{0};                  // of the root, world
    glm::dquat rot{1, 0, 0, 0};
    Bones bones;                       // relative to the root
    std::array<float, 8> bend{};       // how much elbow, knee, armpit and groin are folded, 0..1; left, then right
    bool shown = false;
    bool own = false;                  // seen with the person's own eyes: no helmet in the way
    bool pack = true;
    float near_arms = 0;               // 1: arms are drawn before everything, so what the hand holds goes into no wall
};

struct Hand {                          // where one should be; world
    bool use = false;
    glm::dvec3 wrist{0}, along{0}, back{0};   // along the fingers, out of the back of the hand
};

// The file of the suit: the resting skeleton, then what src/suit draws.
std::span<const unsigned char> suit_file();

class Figure {
public:
    Figure();
    // hands: left, right. own: seen with the person's own eyes. Call it once for each picture.
    const Pose& follow(const Sim& sim, const Person& me, const std::array<Hand, 2>& hands, bool own, double dt);
    const Pose& pose() const { return pose_; }
    const Moves& moves() const { return moves_; }
    void start_over() { known_ = false; }

private:
    using Turns = std::array<glm::quat, BONES>;
    Turns posed(std::initializer_list<std::pair<Bone, glm::vec3>> degrees) const;
    void reach(Bones& p, int side, const Hand& h, float share) const;

    Moves moves_;
    std::array<glm::quat, BONES> rest_;
    std::array<glm::vec3, BONES> rest_at_;
    glm::vec3 along_{0}, back_{0};     // of the left hand, at rest
    Turns rise_, fall_, drift_, sit_, other_;
    Pose pose_;

    // All in the frame the person stands in: the ship's axes aboard, the world's outside.
    bool known_ = false, aboard_ = false, turning_ = false;
    glm::dvec3 front_{0}, feet_{0}, was_going_{0}, was_wish_{0};
    double sink_ = 0, aloft_ = 0, still_ = 0;
    glm::vec3 push_{0}, shift_{0};
    float mix_ = 0;
    std::array<float, 2> high_{0, 0}, use_{0, 0};
    std::array<Hand, 2> last_;         // in the root's frame
};
