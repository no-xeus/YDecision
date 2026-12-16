#pragma once
// The ship as a place to walk (S3): rooms joined by openings, who fits through what, whether equipment blocks the way,
// and whether each serviceable part can be carried out. Checks add diagnostics; queries answer agents' questions.
#include "def.h"

namespace craft {

struct Aabb { dvec3 min{0}, max{0}; };
Aabb aabb(const Definition& d, const Component& c);                 // of its size box, turned
std::optional<Aabb> service_box(const Definition& d, const Component& c);

// Can a body, or a load of w x h, pass this opening?
bool admits(const Opening& o, const BodySize* body, const glm::dvec2* load = nullptr);

struct Route {
    std::vector<int> rooms;          // compartment indices; EXTERIOR for outside
    std::vector<int> openings;
    double length = 0;               // metres, room middle to opening to opening to room middle
};
// Shortest way between two rooms (EXTERIOR allowed) for a body and an optional load; nullopt when there is none.
std::optional<Route> route(const Definition& d, int from, int to, const BodySize* body = nullptr, const glm::dvec2* load = nullptr, bool lifts = true);
bool lift_only_exit(const Definition& d, int room, const BodySize& body);

void check_layout(const Definition& d, std::vector<Diagnostic>& out);

}  // namespace craft
