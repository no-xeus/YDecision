#include "damage.h"

#include <algorithm>
#include <cmath>

namespace craft {

namespace {
double resistance(const DamageTuning& t, const std::string& kind) {
    return kind == "armour" ? t.armour_j_m : kind == "structure" ? t.structure_j_m : kind == "utility" ? t.utility_j_m
         : kind == "insulation" ? t.insulation_j_m : t.finish_j_m;
}
std::string breach_id(const std::string& region) { return "dmg_" + region; }
double max_hole(const DamageRegion& r, const DamageTuning& t) {
    const dvec3 s = r.box.size();
    return t.max_hole_share * std::max({s.x * s.y, s.y * s.z, s.z * s.x});
}
}  // namespace

ImpactReport impact(Systems& sys, const Impact& im, const DamageTuning& t) {
    const Definition& d = sys.definition();
    State& s = sys.edit_state();
    ImpactReport rep;
    int ri = im.region.empty() ? -1 : d.find("region", im.region);
    for (size_t k = 0; ri < 0 && k < d.regions.size(); ++k) if (d.regions[k].box.contains(im.at, 0.05)) ri = int(k);
    if (ri < 0) { rep.code = "NO_REGION"; return rep; }
    const DamageRegion& r = d.regions[size_t(ri)];
    rep.region = r.id;
    auto& integ = s.damage[r.id];
    integ.resize(r.layers.size(), 1.0);
    double e = im.energy_j;
    const double scale = im.kind == "thermal" ? t.thermal_resistance : 1;
    bool through_structure = false;
    for (size_t k = 0; k < r.layers.size(); ++k) {
        const double full = resistance(t, r.layers[k].kind) * r.layers[k].thickness_m * scale;
        const double take = std::min(e, full * integ[k]);
        integ[k] = full > 0 ? std::max(0.0, integ[k] - take / full) : 0;
        rep.absorbed_j.push_back(take);
        e -= take;
        if (im.kind == "thermal" && k == 0) {   // a burn scorches the finish beneath without reaching it mechanically
            for (size_t f = 0; f < r.layers.size(); ++f)
                if (r.layers[f].kind == "finish") integ[f] = std::max(0.0, integ[f] - take / t.scorch_j);
        }
        if (r.layers[k].kind == "structure" && integ[k] <= 0) through_structure = true;
        if (e <= 0) break;
    }
    // Past the pressure boundary: a hole into the room and harm to the covered parts.
    if (through_structure && e > 0) {
        rep.penetrated = true;
        rep.through_j = e;
        const double grow = std::max(t.min_hole_m2, e * t.hole_m2_per_j * (im.kind == "explosive" ? t.explosive_hole : 1));
        if (r.compartment >= 0) {
            double now = 0;
            for (const auto& b : s.breaches) if (b.id == breach_id(r.id)) now = b.area_m2;
            sys.breach(breach_id(r.id), d.compartments[size_t(r.compartment)].id, std::min(max_hole(r, t), now + grow));
        }
        for (int c : r.components) {
            auto& p = s.components[d.components[size_t(c)].id];
            if (p.serial.empty()) continue;
            p.condition = std::max(0.0, p.condition - e / (t.part_j * std::max<size_t>(1, r.components.size())));
            rep.parts_hit.push_back(d.components[size_t(c)].id);
        }
    }
    for (size_t k = 0; k < r.layers.size(); ++k)
        if (r.layers[k].kind == "utility" && integ[k] < t.utility_break)
            for (int c : r.connections)
                if (s.broken.insert(d.connections[size_t(c)].id).second) rep.connections_broken.push_back(d.connections[size_t(c)].id);
    for (const auto& b : s.breaches) if (b.id == breach_id(r.id)) rep.hole_m2 = b.area_m2;
    if (r.compartment < 0 && rep.penetrated) rep.hole_m2 = max_hole(r, t);   // the bay's skin is open (no room to vent)
    s.ledger["impact_j"] += im.energy_j;
    return rep;
}

std::string patch(Systems& sys, const std::string& region, const DamageTuning& t) {
    const Definition& d = sys.definition();
    const int ri = d.find("region", region);
    if (ri < 0) return "NO_REGION";
    State& s = sys.edit_state();
    const auto before = s.breaches.size();
    sys.seal(breach_id(region));
    auto& integ = s.damage[region];
    if (s.breaches.size() == before) {
        // No room behind it: the hole is the structure layer itself.
        const DamageRegion& r = d.regions[size_t(ri)];
        bool open = false;
        if (r.compartment < 0)
            for (size_t k = 0; k < r.layers.size() && k < integ.size(); ++k) open |= r.layers[k].kind == "structure" && integ[k] <= 0;
        if (!open) return "NO_BREACH";
    }
    integ.resize(d.regions[size_t(ri)].layers.size(), 1.0);
    for (size_t k = 0; k < integ.size(); ++k)
        if (d.regions[size_t(ri)].layers[k].kind == "structure") integ[k] = std::max(integ[k], t.patch_integrity);
    s.ledger["manual_repair_s"] += t.patch_s;
    return "";
}

std::string reconnect(Systems& sys, const std::string& connection) {
    State& s = sys.edit_state();
    if (!s.broken.erase(connection)) return "NOT_BROKEN";
    s.ledger["manual_repair_s"] += DamageTuning{}.reconnect_s;
    return "";
}

std::vector<RegionView> damage_view(const Systems& sys) {
    const Definition& d = sys.definition();
    const State& s = sys.state();
    std::vector<RegionView> out;
    for (const auto& r : d.regions) {
        RegionView v{r.id};
        auto it = s.damage.find(r.id);
        v.integrity = it != s.damage.end() ? it->second : std::vector<double>(r.layers.size(), 1.0);
        for (const auto& b : s.breaches) if (b.id == breach_id(r.id) && b.area_m2 > 0) v.hole = true, v.hole_m2 = b.area_m2;
        for (size_t k = 0; k < r.layers.size(); ++k) {
            if (r.layers[k].kind == "finish") v.scorch = 1 - v.integrity[k];
            if (v.integrity[k] <= 0) v.exposed = int(k);
            if (r.compartment < 0 && r.layers[k].kind == "structure" && v.integrity[k] <= 0) v.hole = true, v.hole_m2 = max_hole(r, DamageTuning{});
        }
        out.push_back(v);
    }
    return out;
}

}  // namespace craft
