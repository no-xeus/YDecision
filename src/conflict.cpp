#include "ecology.h"
#include <algorithm>
#include <istream>
#include <ostream>

static std::array<int, 3> bin(glm::dvec3 p) {
  auto v = glm::ivec3(glm::floor(p / 32.));
  return {v.x, v.y, v.z};
}
void Scars::index() {
  for (size_t i = 0; i < marks.size(); ++i) {
    auto &m = marks[i];
    auto a = bin(m.centre - m.radius), b = bin(m.centre + m.radius);
    for (int x = a[0]; x <= b[0]; ++x)
      for (int y = a[1]; y <= b[1]; ++y)
        for (int z = a[2]; z <= b[2]; ++z)
          bins[{x, y, z}].push_back(i);
  }
}
Scars::Surface Scars::sample(glm::dvec3 p) const {
  Surface s;
  auto it = bins.find(bin(p));
  if (it == bins.end())
    return s;
  for (auto i : it->second) {
    auto &m = marks[i];
    auto v = (p - m.centre) / m.radius;
    double f = 1 - glm::dot(v, v);
    if (f <= 0)
      continue;
    // Never stack depressions. A shallow bowl survives grading.
    double depth = f * f * (m.path ? .085 : 1.75) * (1 - .09 * m.stage);
    s.depth = std::max(s.depth, depth);
    unsigned damage =
        unsigned(std::round(15 * std::min(1., 3 * f) * (1 - .105 * m.stage)));
    // A compacted, stony core remains unsuitable for mature trees.
    if (!m.path && f > .84)
      damage = std::max(damage, 8u);
    if (damage > (s.cover & 15))
      s.cover = damage | ((m.path ? 15 : m.stage) << 4);
  }
  return s;
}

bool Ecology::apply(const Event &e) {
  if (!weather || !civilisation.active() || e.sequence <= lastEvent ||
      !(glm::length(e.local) > 0 && std::isfinite(glm::length(e.local))) ||
      unsigned(e.kind) > unsigned(Action::PumpLost))
    return false;
  auto &w = *weather;
  auto d = glm::normalize(e.local);
  auto region = w.landRegion(d);
  if (e.kind == Action::PumpDelivered || e.kind == Action::PumpLost) {
    // Keep the original dispatch clock during catch-up. P6 books the damage
    // at its due hour. Reserve the corresponding physical site exactly once.
    bool loss = e.kind == Action::PumpLost;
    if (region != civilisation.rail() ||
        e.hour != clock.elapsed_us / 3600000000ULL ||
        !civilisation.dispatch(!loss, e.hour))
      return false;
    lastEvent = e.sequence;
    if (loss)
      history.push_back(
          {d, region, false, e.hour + 1, e.hour + 1, e.sequence, 1});
    return true;
  }
  if (e.hour != w.hour)
    return false;
  if (e.kind == Action::Secure) {
    if (!civilisation.secure(region, w))
      return false;
  } else {
    bool path = e.kind == Action::Path;
    auto it = std::find_if(history.begin(), history.end(), [&](auto &s) {
      return s.first <= w.hour && s.region == region && s.path == path &&
             glm::length(s.dir - d) * radius_ < (path ? .9 : 4.);
    });
    if (it == history.end()) {
      size_t paths = std::count_if(history.begin(), history.end(),
                                   [](auto &s) { return s.path; });
      if (!path && history.size() - paths >= maxSites)
        return false;
      if (path && paths == maxPaths) {
        // Only transient traffic can roll out. Oldest touch first, including
        // ties.
        it = std::min_element(
            history.begin(), history.end(), [](auto &a, auto &b) {
              return a.path != b.path ? a.path : a.sequence < b.sequence;
            });
        *it = {d, region, true, e.hour};
      }
    }
    if (!path && !civilisation.impact(region, w, d, e.kind == Action::Crash))
      return false;
    if (it == history.end()) {
      history.push_back({d, region, path, e.hour});
      it = history.end() - 1;
    }
    it->last = e.hour;
    it->sequence = e.sequence;
    ++it->hits;
    it->crashes += e.kind == Action::Crash;
    it->stage = 0;
  }
  lastEvent = e.sequence;
  project();
  return true;
}

void Ecology::recover() {
  bool changed = false;
  for (auto &s : history) {
    auto &t = civilisation.at(s.region);
    if (s.first > weather->hour || !t.safe || s.stage == 8)
      continue;
    double progress =
        s.path
            ? std::min(1.,
                       double(weather->hour - std::max(t.secureSince, s.last)) /
                           400)
            : (t.damage ? 1 - t.damage / t.peakDamage : 1.);
    unsigned stage = progress >= 1 ? 8 : unsigned(8 * std::max(0., progress));
    if (stage > s.stage) {
      s.stage = stage;
      changed = true;
    }
  }
  // Only transient traffic fades out of the ledger.
  if (changed) {
    std::erase_if(history, [](auto &s) { return s.path && s.stage == 8; });
    project();
  }
}
void Ecology::project() {
  auto next = std::make_shared<Scars>();
  for (auto &s : history)
    if (s.first <= weather->hour)
      next->marks.push_back({s.dir * radius_, s.path ? 1.8 : 12., s.stage,
                             s.path, s.crashes > 0});
  next->index();
  surface = next->marks.empty() ? nullptr : next;
  weather->body.scars = surface;
}
void Ecology::writeHistory(std::ostream &out) const {
  out << lastEvent << ' ' << history.size() << '\n';
  for (auto &s : history)
    out << s.dir.x << ' ' << s.dir.y << ' ' << s.dir.z << ' ' << s.region << ' '
        << s.path << ' ' << s.first << ' ' << s.last << ' ' << s.sequence << ' '
        << s.hits << ' ' << s.crashes << ' ' << s.stage << '\n';
}
bool Ecology::readHistory(std::istream &in) {
  size_t n;
  if (!(in >> lastEvent >> n) || !lastEvent || n > maxSites + maxPaths + 1)
    return false;
  std::set<uint64_t> ids;
  history.resize(n);
  size_t paths = 0, pending = 0;
  for (auto &s : history) {
    if (!(in >> s.dir.x >> s.dir.y >> s.dir.z >> s.region >> s.path >>
          s.first >> s.last >> s.sequence >> s.hits >> s.crashes >> s.stage) ||
        !(std::abs(glm::length(s.dir) - 1) < 1e-12) ||
        s.region != weather->landRegion(s.dir) || s.first > s.last ||
        s.crashes > s.hits || !s.hits || s.hits > s.sequence ||
        s.sequence > lastEvent || !ids.insert(s.sequence).second ||
        s.stage > 8 || (s.path && (s.crashes || s.stage == 8)))
      return false;
    paths += s.path;
    if (s.last > weather->hour &&
        (++pending > 1 || s.path || s.stage || s.crashes || s.hits != 1 ||
         s.first != s.last || s.region != civilisation.rail() ||
         s.last != civilisation.pendingLoss()))
      return false;
  }
  if (paths > maxPaths || n - paths > maxSites + 1)
    return false;
  project();
  return true;
}
