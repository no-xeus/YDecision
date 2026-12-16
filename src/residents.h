#pragma once
#include "figure.h"
#include "travel.h"

// Authored routes in the tangent plane of each landing site.
class Residents {
public:
    Residents(const World& world, const std::vector<Place>& sites, const std::string& folder = {});
    struct Wardrobe {
        std::string id, role, path;
        Look original, saved, current;
        bool failed = false;
        bool save();
    };
    std::vector<Wardrobe*> nearby(const glm::dvec3& eye);
    const std::vector<Person>& bodies() const { return bodies_; }
    const Wardrobe* facing(const Person& player) const;
    std::string talk(const Wardrobe& who);
    bool pumpDelivered() const { return delivery_ >= 2; }
    const char* objective() const;
    // Poses belong to the residents and stay valid until the next update.
    std::vector<const Pose*> update(const glm::dvec3& eye, double time, double dt);

private:
    struct Resident {
        const Body& ground;
        glm::dvec3 home, forward, right;
        double radius, phase;
        Wardrobe wardrobe;
        Figure figure;
        bool active = false;
        double waited = 0;
        glm::dvec3 last{0};
    };
    const World& world_;
    std::vector<Resident> actors_;
    std::vector<Person> bodies_;
    std::string progress_file_;
    std::string advance_delivery(int stage, const char* reply);
    int delivery_ = 0;
};
