#pragma once
// Static drainage and bank geometry. Weather owns the time-dependent stores and discharge.
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>
#include <memory>
namespace yd::terrain { class Bake; }

class Rivers {
public:
    static constexpr int RES = 256;                // cells along each side of a face of the cube, about 6 km each
    Rivers(double radius);                         // for the ground of planet::height

    explicit Rivers(std::shared_ptr<const yd::terrain::Bake> bake);

    // Metres from the bank of the nearest river; below 0 inside it. Far away, more than about a cell: a large number.
    double distance(const glm::dvec3& dir) const;

    struct Segment {
        glm::dvec3 a, b;                           // on the unit sphere, downstream from a to b
        float width;                               // metres
        float flow;                                // in units of the threshold that makes a river
    };
    const std::vector<Segment>& segments() const { return segments_; }

    // The map itself, for tests and pictures.
    int cell(const glm::dvec3& dir) const;
    glm::dvec3 centre(int cell) const;
    std::vector<float> ground, filled, flow;       // per cell: height, with hollows filled, water passing
    std::vector<int32_t> down;                     // where each cell's water goes, -1 into the sea
    std::vector<uint8_t> sea, river;
    double threshold = 0;                          // flow that makes a river
    double seconds = 0;                            // to make it all

private:
    double radius_;
    std::shared_ptr<const yd::terrain::Bake> bake_;
    std::vector<int32_t> near_;                    // 8 neighbours of each cell, -1 where there is none
    std::vector<uint32_t> first_;                  // per cell: its segments in list_, from first_[c] to first_[c + 1]
    std::vector<uint32_t> list_;
    std::vector<Segment> segments_;
};
