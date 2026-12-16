#pragma once
// Typed networks (S4): ports joined by connections and, inside a component, its ports of one network joined to each
// other. Answers which sources a consumer reaches, which loops a cooled part is on, and what isolating a link or losing
// a part cuts off. Also checks that routes run where they say: from port to port, visible ones in rooms, concealed ones
// in structure, through no equipment.
#include "def.h"

#include <set>

namespace craft {

dvec3 port_position(const Definition& d, int component, int port);   // ship axes

struct Cut {                          // what is out of service
    std::set<int> connections;        // isolated links (valve shut, breaker open, pipe burst)
    std::set<int> components;         // failed or removed parts: they pass nothing through
};

// Components on network `net` connected to `component` (itself included) when `cut` is out of service.
std::set<int> reach(const Definition& d, int component, const std::string& net, const Cut& cut = {});
bool is_source(const Definition& d, int component, const std::string& net);
std::vector<std::string> needs(const ComponentType& t);   // declared, or by family
// Consumers that lose every source of a network they need when `cut` is out of service.
std::vector<std::pair<int, std::string>> starved(const Definition& d, const Cut& cut);

void check_networks(const Definition& d, std::vector<Diagnostic>& out);

}  // namespace craft
