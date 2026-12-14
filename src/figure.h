#pragma once
// The body of the person: recorded steps on the ground, poses of its own in the air, in the seat and for what the hands
// hold. Follows what `Sim` does with the person and never moves it. Knows nothing about Vulkan; src/suit draws it.
#include "moves.h"
#include "sim.h"
#include <span>
#include <string>
#include <vector>

// The places for parts, as in models/body.py. Each part can be swapped for another that fits the same place.
enum Slot {
    Helmet, NeckPart, Torso, Waist, Hips, Pack, UpperArmLeft, UpperArmRight, ForearmLeft, ForearmRight, HandLeft, HandRight,
    ThighLeft, ThighRight, ShinLeft, ShinRight, FootLeft, FootRight, SLOTS
};
struct Part {
    uint32_t first, count;             // in the file's triangles
    Slot slot;
    std::string name;
};

struct Pose {
    glm::dvec3 at{0};                  // of the root, world
    glm::dquat rot{1, 0, 0, 0};
    Bones bones;                       // relative to the root
    std::vector<glm::mat4> moved;      // from the resting body to this pose: the bones, then for each link its barrel, rod and muscle
    std::array<int, SLOTS> wears{};    // which of the parts that fit each place, -1 for none
    bool shown = false;
    bool own = false;                  // seen with the person's own eyes: no helmet in the way
    float near_arms = 0;               // 1: arms are drawn before everything, so what the hand holds goes into no wall
};

struct Hand {                          // where one should be; world
    bool use = false;
    glm::dvec3 wrist{0}, along{0}, back{0};   // along the fingers, out of the back of the hand
};

// The file of the body: parts, the resting skeleton, what stretches between its bones, then what src/suit draws.
struct Link {                          // a piston or a muscle: from a point on one bone to a point on another, of the resting body
    int from, to;
    glm::vec3 at, end;
};
struct BodyFile {
    std::vector<Part> parts;           // those for one place follow each other
    std::array<glm::quat, BONES> rest;
    std::array<glm::vec3, BONES> rest_at;
    glm::vec3 along, back;             // of the left hand
    std::vector<Link> links;
    std::span<const unsigned char> vertices, indices;
    std::vector<int> fitting(Slot s) const;   // numbers of the parts
};
const BodyFile& body_file();

class Figure {
public:
    Figure();
    // hands: left, right. own: seen with the person's own eyes. Call it once for each picture.
    const Pose& follow(const Sim& sim, const Person& me, const std::array<Hand, 2>& hands, bool own, double dt);
    const Pose& pose() const { return pose_; }
    const Moves& moves() const { return moves_; }
    void start_over() { known_ = false; }
    std::array<int, SLOTS> wears{};     // which part is worn in each place, by its number among those that fit; -1 for none

private:
    using Turns = std::array<glm::quat, BONES>;
    Turns posed(std::initializer_list<std::pair<Bone, glm::vec3>> degrees) const;
    void reach(Bones& p, int side, const Hand& h, float share) const;

    Moves moves_;
    const std::array<glm::quat, BONES>& rest_;
    const std::array<glm::vec3, BONES>& rest_at_;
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
