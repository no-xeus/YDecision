#pragma once
// Places worth going to, finding level ground, and jumping there on foot or with the ship.
#include "camera.h"
#include "sim.h"
#include <string>
#include <vector>

// The most level ground within `spread` metres. Offshore map picks snap to nearby dry land.
glm::dvec3 level(const Body& b, const glm::dvec3& around, double spread);

// The places of keys 1 to 8 and of --shots.
struct Place {
    const char* name;
    Camera cam;
    bool stand;            // on the ground
};
std::vector<Place> places(const World& w);
// The same kind of places where the sun is `high` radians over the horizon, for pictures of long shadows and dusk.
Camera low_sun(const Body& b, double high, double above, double turn, double down = 0.12);

// Somewhere on, over or round a body. Kept against the ground, so it stays right when the terrain gets finer.
struct Spot {
    enum At { Ground, Air, Orbit } at = Ground;
    int body = 0;
    glm::dvec3 dir{0, 0, 1};        // from the middle of the body
    double above = 0;               // metres above the ground; none on it
    glm::dvec3 facing{0, 1, 0};
    std::string name;
};
double orbit_height(const Body& b);               // safely over air and mountains
Spot here(const World& w, const Sim& sim, const Camera& cam);

enum class Way { Camera, Foot, FootAndShip, Ship };   // FootAndShip: the ship stands beside one
// Takes the ship there is, with all that is in it, or a new one when there is none.
void travel(Sim& sim, const World& w, Camera& cam, const Spot& to, Way way);
// The ship on the most level ground about `ahead` metres before a camera, with its ramp towards it.
void call_ship(Sim& sim, const World& w, const Camera& c, double ahead);
// Back on its legs where it lies, with everybody in it. False when it is not overturned near the ground.
bool right_ship(Sim& sim, const World& w);

// The user's own places, one on a line.
std::vector<Spot> load_spots(const World& w, const std::string& path);
bool save_spots(const World& w, const std::string& path, const std::vector<Spot>& spots);
