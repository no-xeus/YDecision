#pragma once
// The ground, the weather it has on average, and what covers it, for a body of Kind::Planet.
// Everything here is in doubles and follows from the place alone. shaders/relief.comp repeats planet::height in floats.
#include <glm/glm.hpp>
#include <cstdint>

// What covers the ground. Ocean and River are only places where water will be: nothing is drawn as water yet.
enum class Biome : uint8_t {
    Ocean, Shore, Ice, Tundra, Boreal, Forest, Grassland, Savanna, Sand, Stony, Alpine, Snow, Riverbank, River, Count
};
const char* biome_name(Biome b);

struct Climate {
    double temperature = 15;   // °C, the mean of the year
    double moisture = 0.5;     // 0 dry .. 1 wet
    double river = 1e9;        // metres from the nearest river's bank, below 0 within it
    double coast = 0;          // continent value, 0 at the shore, below it the sea
    double height = 0;         // of the ground above the sea
};
struct Biomes {
    Biome a = Biome::Grassland, b = Biome::Grassland;
    double blend = 0;          // share of b, 0..0.5
};

namespace planet {

constexpr double KM = 1000;

// The fields that shape the ground at continental scale. `texel`: metres; finer octaves are left out, as on the card.
struct Coarse {
    double coast;   // continent value; below 0 lies the sea
    double belt;    // 0..1, how much a mountain range rises here
    double dry;     // 0..1, open desert by latitude and distance from the sea, without rain shadows
    glm::dvec3 q;   // the place pushed about, where the ranges are looked up
};
Coarse coarse(const glm::dvec3& p, double texel = 0);   // p: from the centre, metres
double height(const glm::dvec3& p, double texel = 0);

// The slow part of the climate, which a patch of ground may look up on a coarse grid.
struct Base {
    double t0;      // °C at the sea
    double m0;      // moisture before rivers
    double coast, belt, dry;
};
Base base(const glm::dvec3& dir, double radius);
Climate finish(const Base& b, double height, double river);
Biomes classify(const Climate& c, double dry);
// Weights of all biomes, not normalised, for tests and the classifier.
void weights(const Climate& c, double dry, double out[int(Biome::Count)]);

}   // namespace planet
