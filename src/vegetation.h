#pragma once
// The trees the card draws (shaders/flora.comp), found again on the processor so that SDK ships (src/vessel.h) can hit
// them. Which tree stands in which cell, how tall and of what kind follows from the cell alone (shaders/flora_hash.h),
// the ground's cover, slope and scars at the finest terrain patch (src/terrain.cpp, the patch drawn near the camera), the
// soil's productivity (Ecology) and its edits (a felled tree stays gone until it is reclaimed). No Vulkan here.
//
// Agreement with the picture is exact for the finest patches (within about 60 m of the camera); further off the card
// places trees on coarser, changing-over patches, so a tree may move a little or come and go there (as it is drawn).
// The trunk is solid; leaves and shrubs (kind 3) are not.
#include "ecology.h"
#include "world.h"

#include <set>
#include <deque>
#include <unordered_map>
#include <vector>

struct Site;

struct Tree {
    glm::dvec3 root{0};             // world; the trunk goes 15 cm into the ground, as drawn
    glm::dvec3 up{0, 1, 0};
    double height = 0;              // tall, metres (as Plant.size)
    double trunk = 0;               // trunk length (height times the species' share)
    double radius = 0;              // trunk radius at the base
    int kind = 0;                   // 0 broadleaf, 1 conifer, 2 flat-crowned, 3 low woody (shrub)
    Ecology::Cell cell{};           // for Ecology::disturb
    bool solid() const { return kind != 3; }
    // Force that breaks the trunk when pushed `at` metres up it: bending moment against wood of 40 MPa (test preset).
    double breaks_at(double at) const;
};

class Vegetation {
public:
    // `ecology` (productivity, edits; fells write to it) and `sites` (clearings) may be null.
    Vegetation(const World& world, Ecology* ecology, const std::vector<Site>* sites = nullptr);
    // Trees whose root lies within `reach` of `centre` (world), nearest body only. Planets only; a moon has none.
    std::vector<Tree> near(const glm::dvec3& centre, double reach);
    // Fell a tree: the ecology remembers the cell (Ecology::disturb), so it is gone from the picture too.
    void fell(const Tree& t);
    size_t cells_known() const { return cells_.size(); }
    static constexpr size_t capacity=8192;
    void forget() { cells_.clear(); order_.clear(); }   // after the ground changes (scars)

private:
    struct Potential { bool any = false; Tree tree; float disturbance = 0, r1 = 1, woody = 0; };
    Potential cell(const Body& b, int body, uint32_t face, uint32_t gx, uint32_t gy);
    const World& world_;
    Ecology* ecology_;
    const std::vector<Site>* sites_;
    std::unordered_map<uint64_t, Potential> cells_;
    std::deque<uint64_t> order_;
    std::set<Ecology::Cell> felled_;   // without an ecology: remembered here for as long as the finder lives
};
