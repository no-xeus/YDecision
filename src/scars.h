#pragma once
#include <array>
#include <cstdint>
#include <glm/glm.hpp>
#include <map>
#include <vector>

// Immutable, body-local projection of the durable ledger. Published between
// steps.
struct Scars {
  struct Mark {
    glm::dvec3 centre;
    double radius;
    unsigned stage; // 0 fresh .. 8 restored
    bool path, wreck;
    bool operator==(const Mark &) const = default;
  };
  struct Surface {
    double depth = 0;
    unsigned cover = 0;
  };
  std::vector<Mark> marks;
  void index();
  Surface sample(glm::dvec3 p) const;

private:
  std::map<std::array<int, 3>, std::vector<size_t>> bins;
};
