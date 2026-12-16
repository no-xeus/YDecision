#include "network.h"
#include "layout.h"

#include <algorithm>

namespace craft {

dvec3 port_position(const Definition& d, int component, int port) {
    const Component& c = d.components[size_t(component)];
    return c.at + glm::mat3_cast(c.rot) * d.type_of(c).ports[size_t(port)].at;
}

std::vector<std::string> needs(const ComponentType& t) {
    if (t.needs_set) return t.needs;   // as declared; [] needs nothing (a description without systems, such as the legacy craft)
    std::vector<std::string> n;
    if (t.power_w > 0) n.push_back("power");
    if (t.family == "thruster") n.push_back("propellant");
    if (t.family == "reactor" && t.caps.count("fuel_kg_per_j")) n.push_back("reactor_fuel");
    return n;
}

bool is_source(const Definition& d, int component, const std::string& net) {
    const ComponentType& t = d.type_of(d.components[size_t(component)]);
    if (net == "power") return t.family == "reactor" || t.family == "battery";
    if (net == "propellant" || net == "reactor_fuel" || net == "water")
        return t.family == "tank" && t.tags.count("contents") && t.tags.at("contents") == net;
    if (net == "hydraulic") return t.family == "hydraulic_pump";
    return false;
}

std::set<int> reach(const Definition& d, int start, const std::string& net, const Cut& cut) {
    std::set<int> seen{start};
    std::vector<int> todo{start};
    while (!todo.empty()) {
        const int u = todo.back();
        todo.pop_back();
        if (u != start && cut.components.count(u)) continue;   // a failed part is reached but passes nothing on
        for (size_t k = 0; k < d.connections.size(); ++k) {
            const Connection& c = d.connections[k];
            if (c.network != net || cut.connections.count(int(k)) || c.from < 0 || c.to < 0) continue;
            if (c.isolator >= 0 && cut.components.count(c.isolator)) continue;   // a failed valve or breaker isolates
            int v = c.from == u ? c.to : c.to == u ? c.from : -1;
            if (v >= 0 && seen.insert(v).second) todo.push_back(v);
        }
    }
    if (cut.components.count(start)) return {start};
    return seen;
}

std::vector<std::pair<int, std::string>> starved(const Definition& d, const Cut& cut) {
    std::vector<std::pair<int, std::string>> out;
    for (size_t i = 0; i < d.components.size(); ++i) {
        if (cut.components.count(int(i))) continue;
        for (const auto& net : needs(d.type_of(d.components[i]))) {
            if (net != "power" && net != "propellant" && net != "reactor_fuel" && net != "hydraulic") continue;
            if (is_source(d, int(i), net)) continue;
            bool fed = false;
            for (int k : reach(d, int(i), net, cut))
                if (k != int(i) && !cut.components.count(k) && is_source(d, k, net)) fed = true;
            if (!fed) out.push_back({int(i), net});
        }
    }
    return out;
}

void check_networks(const Definition& d, std::vector<Diagnostic>& out) {
    auto add = [&](const std::string& code, const std::string& path, const std::string& m, bool error = true) {
        out.push_back({code, path, m, d.file, 0, 0, error});
    };
    // Connected ports.
    std::set<std::pair<int, int>> linked;
    for (const auto& c : d.connections) linked.insert({c.from, c.from_port}), linked.insert({c.to, c.to_port});
    for (size_t i = 0; i < d.components.size(); ++i) {
        const ComponentType& t = d.type_of(d.components[i]);
        for (const auto& net : needs(t)) {
            bool any = false, has = false;
            for (size_t p = 0; p < t.ports.size(); ++p)
                if (t.ports[p].network == net && t.ports[p].dir != Dir::Out) has = true, any |= linked.count({int(i), int(p)}) > 0;
            if (!has) add("NET_UNCONNECTED", "components." + d.components[i].id, "'" + d.components[i].id + "' needs " + net + " but its type '" + t.id + "' has no " + net + " in port");
            else if (!any) add("NET_UNCONNECTED", "components." + d.components[i].id, "'" + d.components[i].id + "' needs " + net + "; no connection reaches it");
        }
    }
    for (const auto& [i, net] : starved(d, {})) {
        bool reported = false;
        for (const auto& x : out) reported |= x.code == "NET_UNCONNECTED" && x.path == "components." + d.components[size_t(i)].id;
        if (!reported) add("NET_SOURCE", "components." + d.components[size_t(i)].id, "'" + d.components[size_t(i)].id + "' reaches no " + net + " source");
    }
    // Cooling loops: a part with coolant ports is on a loop that has a radiator and a pump.
    for (size_t i = 0; i < d.components.size(); ++i) {
        const ComponentType& t = d.type_of(d.components[i]);
        const bool cooled = std::any_of(t.ports.begin(), t.ports.end(), [](const Port& p) { return p.network == "coolant"; });
        if (!cooled || t.family == "radiator" || t.family == "pump" || t.family == "heat_exchanger") continue;
        bool radiator = false, pump = false, any = false;
        for (size_t p = 0; p < t.ports.size(); ++p) any |= t.ports[p].network == "coolant" && linked.count({int(i), int(p)});
        if (!any) { add("NET_UNCONNECTED", "components." + d.components[i].id, "'" + d.components[i].id + "' has coolant ports and no coolant connection"); continue; }
        for (int k : reach(d, int(i), "coolant")) {
            const std::string& f = d.type_of(d.components[size_t(k)]).family;
            radiator |= f == "radiator" || f == "heat_exchanger";
            pump |= f == "pump";
        }
        if (!radiator || !pump)
            add("NET_LOOP", "components." + d.components[i].id, "coolant of '" + d.components[i].id + "' reaches " + (radiator ? "no pump" : pump ? "no radiator" : "no radiator and no pump"));
    }
    // Access style.
    if (d.access_style == "exposed")
        for (const auto& c : d.components)
            if (d.type_of(c).critical && d.type_of(c).service.access == "internal")
                add("ACCESS_STYLE", "components." + c.id, "critical '" + c.id + "' is sealed internally in an exposed-service design", false);
    // Routes.
    std::vector<Aabb> boxes;
    for (const auto& c : d.components) boxes.push_back(aabb(d, c));
    for (size_t k = 0; k < d.connections.size(); ++k) {
        const Connection& c = d.connections[k];
        if (c.route.empty() || c.from < 0 || c.to < 0 || c.from_port < 0 || c.to_port < 0) continue;
        const std::string path = "connections." + c.id;
        const dvec3 a = port_position(d, c.from, c.from_port), b = port_position(d, c.to, c.to_port);
        std::vector<dvec3> pts{a};
        pts.insert(pts.end(), c.route.begin(), c.route.end());
        pts.push_back(b);
        if (glm::length(c.route.front() - a) > 0.35 || glm::length(c.route.back() - b) > 0.35) {
            char m[200];
            std::snprintf(m, sizeof m, "'%s' route ends %.2f m and %.2f m from its ports", c.id.c_str(), glm::length(c.route.front() - a), glm::length(c.route.back() - b));
            add("ROUTE_ENDS", path, m);
        }
        bool bad_path = false, bad_hit = false;
        for (size_t s = 0; s + 1 < pts.size() && !(bad_path && bad_hit); ++s) {
            const double len = glm::length(pts[s + 1] - pts[s]);
            const int n = std::max(1, int(std::ceil(len / 0.1)));
            for (int q = 0; q <= n; ++q) {
                const dvec3 p = glm::mix(pts[s], pts[s + 1], double(q) / n);
                const bool near_end = glm::length(p - a) < 0.35 || glm::length(p - b) < 0.35;
                bool in_room = false, deep = false;
                for (const auto& r : d.compartments)
                    for (const Box& x : r.volumes) {
                        in_room |= x.contains(p, 0.05);
                        deep |= x.contains(p, -0.05);
                    }
                if (!bad_path && !near_end) {
                    if (c.concealed && deep) {
                        add("ROUTE_PATH", path, "concealed '" + c.id + "' runs through open room space");
                        bad_path = true;
                    } else if (!c.concealed && !in_room && d.hull) {
                        auto in = d.hull->inside(p);
                        if (in && *in > 0.02) {
                            add("ROUTE_PATH", path, "visible '" + c.id + "' runs hidden inside the hull outside any room; mark it concealed or move it");
                            bad_path = true;
                        }
                    }
                }
                if (!bad_hit && !near_end)
                    for (size_t j = 0; j < boxes.size(); ++j) {
                        if (int(j) == c.from || int(j) == c.to) continue;
                        if (glm::all(glm::greaterThan(p, boxes[j].min + 0.02)) && glm::all(glm::lessThan(p, boxes[j].max - 0.02))) {
                            add("ROUTE_COLLISION", path, "'" + c.id + "' passes through '" + d.components[j].id + "'");
                            bad_hit = true;
                            break;
                        }
                    }
            }
        }
    }
}

}  // namespace craft
