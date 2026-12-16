#pragma once
#include "civilisation.h"
#include <optional>
#include <array>
#include <iosfwd>
#include <map>
#include <set>

// Sparse nodes on the surface of an integer cube. Adjacent faces share
// boundary nodes, including the eight corners. One archive per planet.
class Ecology {
public:
    using Key = std::array<int,3>;
    struct Soil {
        double water_mm = 0, rain_mm_h = 0, evaporation_mm_h = 0;
        double nutrient_g_m2 = 0, toxin_mg_m2 = 0;
        bool operator==(const Soil&) const = default;
    };
    explicit Ecology(double radius);
    // Provisional response scales, independent of the immutable classifier.
    struct Community {
        glm::vec4 soft, hard;
        double grass, trees, shrubs;
        glm::vec4 woody;
    };
    static Community community(uint32_t surface);
    static double productivity(Soil s);
    // Exact lattice address, never the lossy 32-bit random seed.
    using Cell = std::array<uint32_t,3>; // face * 2 + layer, x, y
    struct Edit {
        Cell cell;
        float growth;
    };
    Cell cell(glm::dvec3 d, bool grass) const;
    void disturb(Cell cell);
    void reclaim(Cell cell, uint64_t duration_us);
    std::vector<Edit> edits() const;
    bool empty() const { return !weather && nodes_.empty() && changes_.empty(); }
    static Key nearest(glm::dvec3 direction);
    Soil sample(glm::dvec3 direction) const;
    Soil supplement(glm::dvec3 direction) const;
    void set(Key k, Soil soil);
    // One deterministic hourly step per work item. Backlog survives save/load.
    size_t advance(uint64_t real_us, size_t budget);
    WorldClock clock;
    std::optional<Weather> weather;
    Civilisation civilisation;
    enum class Action : unsigned { Conflict=0, Crash=1, Path=2, Secure=3, PumpDelivered=4, PumpLost=5 };
    // Mission producers share one ordered sequence. Retry rejected events at the simulated hour.
    struct Event { uint64_t sequence, hour; Action kind; glm::dvec3 local; };
    struct Record {
        glm::dvec3 dir;
        size_t region;
        bool path;
        uint64_t first, last=0, sequence=0, hits=0;
        uint64_t crashes=0;
        unsigned stage=0;
    };
    bool apply(const Event&);
    uint64_t sequence() const { return lastEvent; }
    const auto& records() const { return history; }
    std::shared_ptr<const Scars> scars() const { return surface; }
    void save(std::ostream& out) const;
    bool load(std::istream& in);
private:
    static constexpr size_t maxSites=1024, maxPaths=256;
    uint64_t lastEvent=0;
    std::vector<Record> history;
    std::shared_ptr<const Scars> surface;
    void project();
    void recover();
    void writeHistory(std::ostream&) const;
    bool readHistory(std::istream&);
    struct Node { Soil soil; uint64_t hour; };
    double radius_;
    struct Change { uint64_t start, duration; };
    std::map<Cell,Change> changes_;
    std::map<Key, Node> nodes_;
    std::set<std::pair<uint64_t,Key>> pending_;
};
