#pragma once
// A strict JSON reader and a compact writer for the spacecraft SDK. Every value knows the line and column it came from,
// so validation messages point an author (or an agent) at the exact place. No comments, no trailing commas, no NaN.
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace craft::json {

struct Value;
struct Member;

struct Value {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Value> items;                              // Array
    std::vector<Member> members;                           // Object, in file order
    int line = 0, col = 0;

    const Value* get(std::string_view key) const;          // Object member or nullptr
    bool is(Type t) const { return type == t; }
};

struct Member {
    std::string first;
    Value second;
};

struct Error {
    std::string message;
    int line = 0, col = 0;
};

std::optional<Value> parse(std::string_view text, Error* error = nullptr);
std::optional<std::string> read_file(const std::string& path);

// A compact writer that keeps key order; numbers are written so they read back to the same double.
class Writer {
public:
    Writer& begin_object();
    Writer& end_object();
    Writer& begin_array();
    Writer& end_array();
    Writer& key(std::string_view k);
    Writer& value(std::string_view v);
    Writer& value(const char* v) { return value(std::string_view(v)); }
    Writer& value(const std::string& v) { return value(std::string_view(v)); }
    Writer& value(double v);
    Writer& value(int v) { return value(double(v)); }
    Writer& value(int64_t v);
    Writer& value(uint64_t v) { return value(int64_t(v)); }
    Writer& value(bool v);
    Writer& null();
    Writer& raw(const Value& v);                           // re-emits a parsed value
    template <class T> Writer& field(std::string_view k, const T& v) { key(k); return value(v); }
    const std::string& str() const { return out_; }

private:
    void comma();
    std::string out_;
    std::vector<bool> first_;
    bool after_key_ = false;
};

std::string quote(std::string_view s);

}  // namespace craft::json
