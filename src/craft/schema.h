#pragma once
// The ship definition schema as data. The same tables drive validation and `yd-craft schema`, so what an agent is told
// is exactly what is checked. Field names and families are proposals (Documentation/SpacecraftSDK.md).
#include "json.h"

#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace craft {

constexpr const char* FORMAT = "ydship/1";
constexpr const char* CATALOG_FORMAT = "ydcomp/1";
constexpr const char* STATE_FORMAT = "ydship-state/1";

struct Diagnostic {
    std::string code;        // stable, see codes()
    std::string path;        // JSON path, e.g. components[3].ports[0].network
    std::string message;
    std::string file;
    int line = 0, col = 0;
    bool error = true;       // else a warning
};
struct Code {
    const char* code;
    const char* fix;
};
const std::vector<Code>& codes();

struct Node;
struct Field {
    std::string name;
    bool required;
    std::shared_ptr<Node> node;
    std::string doc;
};
struct Node {
    enum Kind { String, Id, Ref, Number, Int, Bool, Vec3, Enum, Array, Object, Map, Any } kind = Any;
    std::string unit;                                  // SI unit of a number, "" for none
    double lo = -std::numeric_limits<double>::infinity(), hi = std::numeric_limits<double>::infinity();
    bool lo_open = false;                              // lo itself not allowed (strictly positive)
    std::string ref;                                   // Id: the kind it declares; Ref: the kind it names
    std::vector<std::string> values;                   // Enum; for Ref, extra names that are always allowed
    std::shared_ptr<Node> item;                        // Array item, Map value
    std::vector<Field> fields;                         // Object
    bool open = false;                                 // Object: keys not listed are accepted (free-form style tags)
    size_t min_items = 0, max_items = std::numeric_limits<size_t>::max();
};

// A capability family: what a component of this kind can do, with units.
struct Family {
    std::string id, doc;
    std::vector<Field> capabilities;
    bool open = false;                                 // role systems: any numeric capability
};
const std::vector<Family>& families();
const Family* family(const std::string& id);
const std::vector<std::string>& networks();           // typed port networks
const std::vector<std::pair<std::string, std::pair<double, double>>>& size_bins();   // name, [lo, hi) metres length

const Node& ship_schema();
const Node& catalog_schema();
const Node& state_schema();
const Node& component_type_schema();

// Declared IDs per kind, with where they were declared, for reference checks.
struct Declared {
    std::string kind, id, path;
    int line = 0, col = 0;
};

// Checks `v` against `n`, adding diagnostics; collects declared IDs and references for a later resolution pass.
struct Walk {
    std::vector<Diagnostic>* out;
    std::string file;
    std::vector<Declared> ids;
    struct Use { std::string kind, id, path; std::vector<std::string> extra; int line, col; };
    std::vector<Use> refs;
    void check(const json::Value& v, const Node& n, const std::string& path);
    void add(const std::string& code, const std::string& path, const std::string& msg, const json::Value* at, bool error = true);
};

std::string schema_json(const std::string& section = "");   // compact discovery for agents; "" lists sections
bool valid_id(const std::string& s);

}  // namespace craft
