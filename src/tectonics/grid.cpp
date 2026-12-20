#include "tectonics/grid.h"
#include <algorithm>
#include <cmath>

namespace tectonics {
using glm::dvec3;

namespace {
// Normal, u and v axis of each face: +x, -x, +y, -y, +z, -z.
const dvec3 N[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
const dvec3 U[6] = {{0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {-1, 0, 0}};
const dvec3 V[6] = {{0, 1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {0, 1, 0}, {0, 1, 0}};
constexpr double QUARTER = 0.78539816339744831;
}

Grid::Grid(int n_) : n(n_) {
    const size_t count = size_t(6) * n * n;
    dir.resize(count);
    area.resize(count);
    double total = 0;
    for (int f = 0; f < 6; ++f)
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const double x = std::tan(((i + 0.5) / n * 2 - 1) * QUARTER), y = std::tan(((j + 0.5) / n * 2 - 1) * QUARTER);
                const size_t c = (size_t(f) * n + j) * n + i;
                dir[c] = glm::normalize(N[f] + x * U[f] + y * V[f]);
                // Solid angle of the gnomonic patch, times the tan warp's stretch of u and v.
                const double a = (1 + x * x) * (1 + y * y) / std::pow(1 + x * x + y * y, 1.5);
                area[c] = a;
                total += a;
            }
    for (auto& a : area) a /= total;
    spacing = 2 * QUARTER / n;

    next.assign(count * 8, -1);
    for (size_t c = 0; c < count; ++c) {
        const dvec3 d = dir[c];
        dvec3 t1 = glm::normalize(glm::cross(std::abs(d.y) < 0.9 ? dvec3(0, 1, 0) : dvec3(1, 0, 0), d));
        dvec3 t2 = glm::cross(d, t1);
        int k = 0;
        for (int a = 0; a < 8; ++a) {
            const double phi = a * QUARTER;
            const double s = a % 2 ? spacing * 1.414 : spacing;
            const int m = cell(d + (std::cos(phi) * t1 + std::sin(phi) * t2) * s);
            if (m == int(c) || std::find(&next[c * 8], &next[c * 8] + k, m) != &next[c * 8] + k) continue;
            next[c * 8 + k++] = m;
        }
    }
}

int Grid::cell(const dvec3& d) const {
    const dvec3 a = glm::abs(d);
    int f;
    if (a.x >= a.y && a.x >= a.z) f = d.x > 0 ? 0 : 1;
    else if (a.y >= a.z) f = d.y > 0 ? 2 : 3;
    else f = d.z > 0 ? 4 : 5;
    const double w = glm::dot(d, N[f]);
    const double u = std::atan(glm::dot(d, U[f]) / w) / QUARTER, v = std::atan(glm::dot(d, V[f]) / w) / QUARTER;
    const int i = std::clamp(int((u + 1) * 0.5 * n), 0, n - 1), j = std::clamp(int((v + 1) * 0.5 * n), 0, n - 1);
    return (f * n + j) * n + i;
}

dvec3 turn(const dvec3& v, const dvec3& axis, double angle) {
    const double c = std::cos(angle), s = std::sin(angle);
    return v * c + glm::cross(axis, v) * s + axis * glm::dot(axis, v) * (1 - c);
}

double angle(const dvec3& a, const dvec3& b) {
    return std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b));
}

}  // namespace tectonics
