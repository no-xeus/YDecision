// T3 of Documentation/TerrainFormation.md: the long-term climate that shapes the ground. Weather keeps ownership of
// live climate and reads the finished ground afterwards. Earth-like: prograde rotation about +y, Earth's tilt, three
// wind cells per hemisphere. Coarse on purpose: it decides where rain falls on the scale of ranges and basins.
#include "tectonics/plates.h"
#include <algorithm>
#include <cmath>
#include <thread>

namespace tectonics {
using glm::dvec3;

namespace {

double smooth(double a, double b, double x) { return glm::smoothstep(a, b, x); }

// Mean rainfall over the whole planet, mm a year: Earth has about 1,000; this planet is somewhat cloudier and wetter
// (creator decision, 19 Dec).
constexpr double MEAN_RAIN = 1100;

// Direction the prevailing air moves, as (east, north), at a signed latitude in degrees: trade winds towards the
// west and the equator, westerlies towards the east and the pole, polar easterlies.
glm::dvec2 wind_at(double latitude) {
    const double a = std::abs(latitude), pole = latitude >= 0 ? 1 : -1;
    const glm::dvec2 trades(-1, -0.35 * pole), westerlies(1, 0.25 * pole), polar(-0.7, -0.3 * pole);
    glm::dvec2 w = glm::mix(trades, westerlies, smooth(26, 34, a));
    w = glm::mix(w, polar, smooth(56, 64, a));
    return glm::normalize(w);
}

// How readily air rains without being lifted by ground: wet where air rises (the equator, the fronts near 55°),
// dry where it sinks (near 25° and the poles).
double rain_rate(double latitude) {
    const double a = std::abs(latitude);
    return 0.03 + 0.10 * std::exp(-a * a / 120.0) + 0.06 * std::exp(-(a - 55) * (a - 55) / 160.0);
}

template <class F> void parallel(size_t n, F f) {
    const unsigned workers = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    std::vector<std::thread> pool;
    for (unsigned w = 0; w < workers; ++w)
        pool.emplace_back([&, w] { for (size_t i = n * w / workers; i < n * (w + 1) / workers; ++i) f(i); });
    for (auto& t : pool) t.join();
}

}  // namespace

void climate(Tectonics& t) {
    const Grid& g = t.grid;
    const size_t n = g.size();
    t.temperature.assign(n, 0);
    t.precipitation.assign(n, 0);
    t.wind_east.assign(n, 0);
    t.wind_north.assign(n, 0);
    t.ice.assign(n, 0);

    std::vector<dvec3> wind(n);
    std::vector<double> lat(n), sea_temp(n);
    for (size_t c = 0; c < n; ++c) {
        const dvec3 d = g.dir[c];
        lat[c] = std::asin(std::clamp(d.y, -1.0, 1.0)) * 57.29577951308232;
        dvec3 east = glm::cross(d, dvec3(0, 1, 0));
        east = glm::length(east) > 1e-9 ? glm::normalize(east) : dvec3(1, 0, 0);
        const dvec3 north = glm::cross(east, d);
        const glm::dvec2 w = wind_at(lat[c]);
        wind[c] = glm::normalize(east * w.x + north * w.y);
        t.wind_east[c] = float(w.x);
        t.wind_north[c] = float(w.y);
        const double s = std::sin(lat[c] / 57.29577951308232), s2 = s * s;
        sea_temp[c] = 27 - 30 * s2 - 20 * s2 * s2 * s2;
        t.temperature[c] = float(sea_temp[c] - 6.5 * std::max(0.f, t.elevation[c]) / 1000);
    }

    // Each cell's air comes from a point one cell upwind. That point lies between cells, so its moisture and ground
    // are a Gaussian blend of the nearest cell and its neighbours, not the nearest cell alone: nearest-cell sampling
    // aliases against the grid and leaves streaks in the rain.
    constexpr int TAPS = 9;
    std::vector<int32_t> tap(n * TAPS, -1);
    std::vector<float> weight(n * TAPS, 0);
    const double sigma = 0.5 * g.spacing;
    parallel(n, [&](size_t c) {
        const dvec3 p = glm::normalize(g.dir[c] - wind[c] * g.spacing);
        const int u = g.cell(p);
        const int32_t* nb = g.neighbours(u);
        double total = 0;
        for (int i = 0; i < TAPS; ++i) {
            const int m = i == 0 ? u : nb[i - 1];
            if (m < 0) continue;
            const double x = angle(p, g.dir[m]) / sigma, w = std::exp(-x * x);
            tap[c * TAPS + i] = m, weight[c * TAPS + i] = float(w), total += w;
        }
        for (int i = 0; i < TAPS; ++i) weight[c * TAPS + i] = float(weight[c * TAPS + i] / total);
    });
    std::vector<double> moisture(n, 0), next(n), rain(n, 0), ground_up(n, 0);
    auto ground = [&](size_t c) { return std::max(0.0, double(t.elevation[c])); };
    for (size_t c = 0; c < n; ++c)
        for (int i = 0; i < TAPS; ++i)
            if (tap[c * TAPS + i] >= 0) ground_up[c] += weight[c * TAPS + i] * ground(size_t(tap[c * TAPS + i]));
    // Rates are tuned per 63.5 km cell (128 cells a face at 32,500 km) and rescaled, so other resolutions carry
    // moisture as far and rain it out as fast per kilometre.
    const double cell = g.spacing * t.params.radius() / 63.5;
    const int passes = int(std::lround(140 / cell));
    // Moisture carried one cell a pass with the wind: the sea adds it, warm sea more; every cell rains some of what
    // it holds, more where the air rises over higher ground; land gives part of its rain back. Jacobi passes, so
    // the result does not depend on cell order or threads.
    for (int pass = 0; pass < passes; ++pass) {
        parallel(n, [&](size_t c) {
            double m = 0;
            for (int i = 0; i < TAPS; ++i)
                if (tap[c * TAPS + i] >= 0) m += weight[c * TAPS + i] * moisture[size_t(tap[c * TAPS + i])];
            const bool sea = t.elevation[c] < 0;
            if (sea) m += 0.12 * cell * std::clamp((sea_temp[c] + 12) / 39, 0.12, 1.0);
            const double rise = std::max(0.0, ground(c) - ground_up[c]) / 1000;   // km climbed this cell
            const double rate = std::min(0.85, 1 - std::pow(1 - rain_rate(lat[c]), cell) + 0.45 * rise);
            const double fall = m * rate;
            m -= fall;
            if (!sea) m += 0.7 * fall;   // evaporation and transpiration from wet land: on Earth about two-thirds of land rain
            next[c] = std::min(m, 4.0);
            rain[c] = fall;
        });
        moisture.swap(next);
    }
    // Light passes against the grid's own pattern, three at the reference cell size, then scale to the planet's mean.
    std::vector<double> smooth_rain = rain;
    const int smoothing = std::max(1, int(std::lround(3 / (cell * cell))));
    for (int pass = 0; pass < smoothing; ++pass) {
        std::vector<double> from = smooth_rain;
        for (size_t c = 0; c < n; ++c) {
            double s = 0;
            int k = 0;
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i)
                if (nb[i] >= 0) s += from[nb[i]], ++k;
            smooth_rain[c] = 0.6 * from[c] + 0.4 * s / std::max(k, 1);
        }
    }
    double mean = 0;
    for (size_t c = 0; c < n; ++c) mean += smooth_rain[c] * g.area[c];
    for (size_t c = 0; c < n; ++c) t.precipitation[c] = float(smooth_rain[c] * MEAN_RAIN / std::max(mean, 1e-12));

    // The last glacial maximum: about 6 °C colder, more towards the poles, the sea about 120 m lower. Ice where the
    // exposed ground was cold enough and not too dry.
    for (size_t c = 0; c < n; ++c) {
        const double s = std::sin(lat[c] / 57.29577951308232);
        const double cold = sea_temp[c] - 4 - 6 * s * s - 6.5 * std::max(0.f, t.elevation[c] + 120) / 1000;
        t.ice[c] = t.elevation[c] > -120 && cold < -4 && t.precipitation[c] > 120;
    }
}

}  // namespace tectonics
