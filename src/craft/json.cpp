#include "json.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace craft::json {

const Value* Value::get(std::string_view key) const {
    if (type != Object) return nullptr;
    for (const auto& [k, v] : members)
        if (k == key) return &v;
    return nullptr;
}

namespace {
struct Parser {
    std::string_view t;
    size_t i = 0;
    int line = 1;
    size_t line_start = 0;
    Error err;
    bool failed = false;
    int depth = 0;

    int col() const { return int(i - line_start) + 1; }
    bool fail(const std::string& m) {
        if (!failed) err = {m, line, col()};
        failed = true;
        return false;
    }
    void ws() {
        while (i < t.size()) {
            char c = t[i];
            if (c == '\n') { ++i; ++line; line_start = i; }
            else if (c == ' ' || c == '\t' || c == '\r') ++i;
            else break;
        }
    }
    bool lit(std::string_view w) {
        if (t.substr(i, w.size()) != w) return fail("unexpected token");
        i += w.size();
        return true;
    }
    static void utf8(std::string& o, uint32_t cp) {
        if (cp < 0x80) o += char(cp);
        else if (cp < 0x800) { o += char(0xC0 | cp >> 6); o += char(0x80 | (cp & 63)); }
        else if (cp < 0x10000) { o += char(0xE0 | cp >> 12); o += char(0x80 | (cp >> 6 & 63)); o += char(0x80 | (cp & 63)); }
        else { o += char(0xF0 | cp >> 18); o += char(0x80 | (cp >> 12 & 63)); o += char(0x80 | (cp >> 6 & 63)); o += char(0x80 | (cp & 63)); }
    }
    bool hex4(uint32_t& v) {
        if (i + 4 > t.size()) return fail("short \\u escape");
        v = 0;
        for (int k = 0; k < 4; ++k) {
            char c = t[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= uint32_t(c - '0');
            else if (c >= 'a' && c <= 'f') v |= uint32_t(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= uint32_t(c - 'A' + 10);
            else return fail("bad \\u escape");
        }
        return true;
    }
    bool str(std::string& o) {
        ++i;  // opening quote
        while (true) {
            if (i >= t.size()) return fail("unterminated string");
            char c = t[i++];
            if (c == '"') return true;
            if (uint8_t(c) < 0x20) return fail("control character in string");
            if (c != '\\') { o += c; continue; }
            if (i >= t.size()) return fail("unterminated string");
            char e = t[i++];
            switch (e) {
            case '"': o += '"'; break;
            case '\\': o += '\\'; break;
            case '/': o += '/'; break;
            case 'b': o += '\b'; break;
            case 'f': o += '\f'; break;
            case 'n': o += '\n'; break;
            case 'r': o += '\r'; break;
            case 't': o += '\t'; break;
            case 'u': {
                uint32_t cp;
                if (!hex4(cp)) return false;
                if (cp >= 0xD800 && cp < 0xDC00) {
                    uint32_t lo;
                    if (t.substr(i, 2) != "\\u") return fail("lone surrogate");
                    i += 2;
                    if (!hex4(lo) || lo < 0xDC00 || lo >= 0xE000) return fail("bad surrogate pair");
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                } else if (cp >= 0xDC00 && cp < 0xE000) return fail("lone surrogate");
                utf8(o, cp);
                break;
            }
            default: return fail("bad escape");
            }
        }
    }
    bool num(Value& v) {
        size_t s = i;
        if (t[i] == '-') ++i;
        if (i >= t.size()) return fail("bad number");
        if (t[i] == '0') ++i;
        else if (t[i] >= '1' && t[i] <= '9') while (i < t.size() && isdigit(uint8_t(t[i]))) ++i;
        else return fail("bad number");
        if (i < t.size() && t[i] == '.') {
            ++i;
            if (i >= t.size() || !isdigit(uint8_t(t[i]))) return fail("bad number");
            while (i < t.size() && isdigit(uint8_t(t[i]))) ++i;
        }
        if (i < t.size() && (t[i] == 'e' || t[i] == 'E')) {
            ++i;
            if (i < t.size() && (t[i] == '+' || t[i] == '-')) ++i;
            if (i >= t.size() || !isdigit(uint8_t(t[i]))) return fail("bad number");
            while (i < t.size() && isdigit(uint8_t(t[i]))) ++i;
        }
        std::string n(t.substr(s, i - s));
        v.type = Value::Number;
        v.n = std::strtod(n.c_str(), nullptr);
        if (!std::isfinite(v.n)) return fail("number out of range");
        return true;
    }
    bool value(Value& v) {
        ws();
        if (i >= t.size()) return fail("unexpected end of input");
        if (++depth > 64) return fail("nesting deeper than 64");
        v.line = line;
        v.col = col();
        bool ok;
        char c = t[i];
        if (c == '{') ok = object(v);
        else if (c == '[') ok = array(v);
        else if (c == '"') { v.type = Value::String; ok = str(v.s); }
        else if (c == 't') { v.type = Value::Bool; v.b = true; ok = lit("true"); }
        else if (c == 'f') { v.type = Value::Bool; ok = lit("false"); }
        else if (c == 'n') { v.type = Value::Null; ok = lit("null"); }
        else if (c == '-' || (c >= '0' && c <= '9')) ok = num(v);
        else ok = fail(std::string("unexpected character '") + c + "'");
        --depth;
        return ok;
    }
    bool array(Value& v) {
        v.type = Value::Array;
        ++i;
        ws();
        if (i < t.size() && t[i] == ']') { ++i; return true; }
        while (true) {
            v.items.emplace_back();
            if (!value(v.items.back())) return false;
            ws();
            if (i >= t.size()) return fail("unterminated array");
            if (t[i] == ',') { ++i; ws(); if (i < t.size() && t[i] == ']') return fail("trailing comma"); continue; }
            if (t[i] == ']') { ++i; return true; }
            return fail("expected ',' or ']'");
        }
    }
    bool object(Value& v) {
        v.type = Value::Object;
        ++i;
        ws();
        if (i < t.size() && t[i] == '}') { ++i; return true; }
        while (true) {
            ws();
            if (i >= t.size() || t[i] != '"') return fail("expected a key in quotes");
            std::string k;
            int kl = line, kc = col();
            if (!str(k)) return false;
            for (const auto& m : v.members)
                if (m.first == k) { err = {"duplicate key '" + k + "'", kl, kc}; failed = true; return false; }
            ws();
            if (i >= t.size() || t[i] != ':') return fail("expected ':'");
            ++i;
            v.members.emplace_back(std::move(k), Value{});
            if (!value(v.members.back().second)) return false;
            ws();
            if (i >= t.size()) return fail("unterminated object");
            if (t[i] == ',') { ++i; ws(); if (i < t.size() && t[i] == '}') return fail("trailing comma"); continue; }
            if (t[i] == '}') { ++i; return true; }
            return fail("expected ',' or '}'");
        }
    }
};
}  // namespace

std::optional<Value> parse(std::string_view text, Error* error) {
    Parser p{text};
    Value v;
    bool ok = p.value(v);
    if (ok) {
        p.ws();
        if (p.i != text.size()) ok = p.fail("trailing characters after the value");
    }
    if (!ok) {
        if (error) *error = p.err;
        return std::nullopt;
    }
    return v;
}

std::optional<std::string> read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return std::nullopt;
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}

std::string quote(std::string_view s) {
    std::string o = "\"";
    for (char c : s) {
        switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
            if (uint8_t(c) < 0x20) {
                char b[8];
                std::snprintf(b, sizeof b, "\\u%04x", c);
                o += b;
            } else o += c;
        }
    }
    return o + "\"";
}

void Writer::comma() {
    if (after_key_) { after_key_ = false; return; }
    if (!first_.empty()) {
        if (!first_.back()) out_ += ',';
        first_.back() = false;
    }
}
Writer& Writer::begin_object() { comma(); out_ += '{'; first_.push_back(true); return *this; }
Writer& Writer::end_object() { out_ += '}'; first_.pop_back(); return *this; }
Writer& Writer::begin_array() { comma(); out_ += '['; first_.push_back(true); return *this; }
Writer& Writer::end_array() { out_ += ']'; first_.pop_back(); return *this; }
Writer& Writer::key(std::string_view k) { comma(); out_ += quote(k); out_ += ':'; after_key_ = true; return *this; }
Writer& Writer::value(std::string_view v) { comma(); out_ += quote(v); return *this; }
Writer& Writer::value(double v) {
    comma();
    if (!std::isfinite(v)) { out_ += "null"; return *this; }
    char b[32];
    std::snprintf(b, sizeof b, "%.17g", v);
    if (v == std::floor(v) && std::abs(v) < 1e15) { out_ += std::to_string(int64_t(v)); return *this; }
    // Shortest form that reads back the same.
    for (int p = 1; p <= 17; ++p) {
        char c[32];
        std::snprintf(c, sizeof c, "%.*g", p, v);
        if (std::strtod(c, nullptr) == v) { out_ += c; return *this; }
    }
    out_ += b;
    return *this;
}
Writer& Writer::value(int64_t v) { comma(); out_ += std::to_string(v); return *this; }
Writer& Writer::value(bool v) { comma(); out_ += v ? "true" : "false"; return *this; }
Writer& Writer::null() { comma(); out_ += "null"; return *this; }
Writer& Writer::raw(const Value& v) {
    switch (v.type) {
    case Value::Null: return null();
    case Value::Bool: return value(v.b);
    case Value::Number: return value(v.n);
    case Value::String: return value(v.s);
    case Value::Array:
        begin_array();
        for (const auto& i : v.items) raw(i);
        return end_array();
    case Value::Object:
        begin_object();
        for (const auto& [k, m] : v.members) { key(k); raw(m); }
        return end_object();
    }
    return *this;
}

}  // namespace craft::json
