#pragma once
// What somebody looks like: a face, living parts or replacements for every place, left and right on their own, and clothes over
// them. Changing one leaves the others. What there is comes from models/body.mesh; the people are those of the design guide.
#include <array>
#include <glm/glm.hpp>
#include <string>
#include <string_view>
#include <vector>

// The places for parts and clothes, as in models/body.py.
enum Slot {
    Helmet, NeckPart, Torso, Waist, Hips, Pack, UpperArmLeft, UpperArmRight, ForearmLeft, ForearmRight, HandLeft, HandRight,
    ThighLeft, ThighRight, ShinLeft, ShinRight, FootLeft, FootRight, Face, Hair, Top, SleeveLeft, SleeveRight, Trousers, LegLeft, LegRight, Wrap, Headwear, Implant, Harness, Guards, Scarf, SLOTS
};

// RGB swatches in display space. A zero alpha retains the fabric's authored colour.
using Dyes = std::array<glm::vec4, 3>;
inline constexpr const char* DYE_NAMES[] = {"jacket dye", "trouser dye", "wrap dye"};

enum class Build { Regular, Lean, Athletic, Broad, Compact, Slender, Stocky, Heavy };
inline constexpr const char* BUILD_NAMES[] = {"regular", "lean", "athletic", "broad", "compact", "slender", "stocky", "heavy"};

// Chest, waist, hip width and torso depth. One field acts on every layer.
inline constexpr glm::vec4 BUILD_SHAPES[] = {{1,1,1,1}, {0.90f,0.83f,0.94f,0.89f}, {1.09f,0.88f,1,1.04f},
   {1.15f,1.16f,1.09f,1.14f}, {0.95f,1.09f,1.12f,1.06f},
   {.88f,.78f,.89f,.86f}, {1.12f,1.11f,1.14f,1.08f}, {1.11f,1.25f,1.18f,1.17f}};
static_assert(std::size(BUILD_SHAPES) == std::size(BUILD_NAMES));

struct Look {
    Build build = Build::Regular;
    float stature = 0;    // metres added along the spine before hand placement
    Dyes dyes{};
    glm::vec4 features{0};   // jaw, cheek, nose projection and chin length, -1..1
    glm::vec4 finishing{0};  // iris lightness, brow thickness, hair lightness, freckles, -1..1
    enum class Sealed { WithoutAir, Always, Never };
    std::array<int, SLOTS> wears;       // which of the kinds that fit each place, -1 for none
    bool scanned = false;               // head and hair from a scan instead of `Face` and `Hair`; see src/portrait.h
    glm::vec3 tone{0.3f};               // complexion: the colour of the cheeks, all skin goes with it
    Sealed helmet = Sealed::WithoutAir; // helmet and life support

    Look() { wears.fill(-1); }
    bool put(Slot s, std::string_view kind);   // false when there is none of that name
    const std::string& name(Slot s) const;     // of what is there, "none" for nothing
    void face(std::string_view who);           // with hair and complexion
    void scan(bool on);                        // with the complexion that goes with it
    void clothes(std::string_view kind);       // "work" or "uniform", from neck to feet; bodies and faces stay
    // What is to be seen of it now: a helmet where there is no air, no pack in a seat.
    std::array<int, SLOTS> now(bool air, bool seated) const;

    bool operator==(const Look&) const = default;
    bool save(const std::string& path) const;
    std::string written() const;
    static Look read(const std::string& text, const Look& otherwise);   // what it does not know stays as in `otherwise`
};

struct Someone {
    const char *name, *where;
    Look look;
};
const std::vector<Someone>& people();   // the first is who one is at the start
