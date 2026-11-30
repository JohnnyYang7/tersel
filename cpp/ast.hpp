#pragma once
// AILang v0.4: AST types, errors, and canonical type helpers

#include <cctype>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace ailang {

struct ValidationError : std::runtime_error { using std::runtime_error::runtime_error; };
struct ContractError   : std::runtime_error { using std::runtime_error::runtime_error; };
struct RuntimeError    : std::runtime_error { using std::runtime_error::runtime_error; };

struct JsonValue;
using JsonArray  = std::vector<JsonValue>;
using JsonObject = std::map<std::string, JsonValue>;

struct JsonValue {
    using Variant = std::variant<std::nullptr_t, bool, int64_t, double, std::string, JsonArray, JsonObject>;
    Variant data;

    JsonValue() : data(nullptr) {}
    explicit JsonValue(Variant v) : data(std::move(v)) {}

    bool is_null()   const { return std::holds_alternative<std::nullptr_t>(data); }
    bool is_bool()   const { return std::holds_alternative<bool>(data); }
    bool is_int()    const { return std::holds_alternative<int64_t>(data); }
    bool is_double() const { return std::holds_alternative<double>(data); }
    bool is_string() const { return std::holds_alternative<std::string>(data); }
    bool is_array()  const { return std::holds_alternative<JsonArray>(data); }
    bool is_object() const { return std::holds_alternative<JsonObject>(data); }

    bool as_bool() const { return std::get<bool>(data); }
    int64_t as_int() const { return std::get<int64_t>(data); }
    double as_double() const {
        if (is_double()) return std::get<double>(data);
        if (is_int()) return static_cast<double>(std::get<int64_t>(data));
        throw ValidationError("Expected number");
    }
    const std::string& as_string() const { return std::get<std::string>(data); }
    const JsonArray& as_array() const { return std::get<JsonArray>(data); }
    const JsonObject& as_object() const { return std::get<JsonObject>(data); }

    bool has(const std::string& key) const {
        if (!is_object()) return false;
        return as_object().count(key) > 0;
    }
    const JsonValue& get(const std::string& key) const {
        static const JsonValue null_val;
        if (!is_object()) return null_val;
        auto it = as_object().find(key);
        return (it != as_object().end()) ? it->second : null_val;
    }
};

// Canonicalize v0.4 short type names to internal AST type names
inline std::string canonical_type(const std::string& t) {
    if (t == "i64" || t == "Int") return "Int";
    if (t == "f64" || t == "Float") return "Float";
    if (t == "str" || t == "Str") return "Str";
    if (t == "bool" || t == "Bool") return "Bool";
    if (t == "void" || t == "Void") return "Void";
    if (t == "sbuf" || t == "StrBuf") return "StrBuf";
    if (t == "IntArr") return "IntArr";
    return t;
}

inline std::string short_type_name(const std::string& t) {
    std::string ct = canonical_type(t);
    if (ct == "Int") return "i64";
    if (ct == "Float") return "f64";
    if (ct == "Str") return "str";
    if (ct == "Bool") return "bool";
    if (ct == "Void") return "void";
    if (ct == "StrBuf") return "sbuf";
    return ct;
}

struct FmtSegment {
    bool is_arg = false;
    std::string literal;
    int pad_width = 0; // >0 for {:0Nd} or %0Nd
};

// Parse format pattern supporting {}, {:0Nd}, and %0Nd (plus %% / {{ / }} escapes)
inline std::vector<FmtSegment> parse_fmt_pattern(const std::string& pat) {
    std::vector<FmtSegment> segs;
    std::string cur;
    auto flush_lit = [&]() {
        if (!cur.empty()) {
            segs.push_back(FmtSegment{false, std::move(cur), 0});
            cur.clear();
        }
    };
    for (size_t i = 0; i < pat.size(); ++i) {
        char c = pat[i];
        if (c == '{') {
            if (i + 1 < pat.size() && pat[i + 1] == '{') { cur += '{'; ++i; continue; }
            if (i + 1 < pat.size() && pat[i + 1] == '}') {
                flush_lit();
                segs.push_back(FmtSegment{true, "", 0});
                ++i;
                continue;
            }
            if (i + 3 < pat.size() && pat[i + 1] == ':' && pat[i + 2] == '0') {
                size_t j = i + 3;
                int w = 0;
                while (j < pat.size() && std::isdigit(static_cast<unsigned char>(pat[j]))) {
                    w = w * 10 + (pat[j] - '0');
                    ++j;
                }
                if (j + 1 < pat.size() && pat[j] == 'd' && pat[j + 1] == '}') {
                    flush_lit();
                    segs.push_back(FmtSegment{true, "", w});
                    i = j + 1;
                    continue;
                }
            }
            throw ValidationError("Invalid '{' placeholder in fmt pattern: " + pat);
        }
        if (c == '}') {
            if (i + 1 < pat.size() && pat[i + 1] == '}') { cur += '}'; ++i; continue; }
            throw ValidationError("Unmatched '}' in fmt pattern: " + pat);
        }
        if (c == '%') {
            if (i + 1 < pat.size() && pat[i + 1] == '%') { cur += '%'; ++i; continue; }
            if (i + 1 < pat.size() && pat[i + 1] == 'd') {
                flush_lit();
                segs.push_back(FmtSegment{true, "", 0});
                ++i;
                continue;
            }
            if (i + 2 < pat.size() && pat[i + 1] == '0') {
                size_t j = i + 2;
                int w = 0;
                while (j < pat.size() && std::isdigit(static_cast<unsigned char>(pat[j]))) {
                    w = w * 10 + (pat[j] - '0');
                    ++j;
                }
                if (j < pat.size() && pat[j] == 'd') {
                    flush_lit();
                    segs.push_back(FmtSegment{true, "", w});
                    i = j;
                    continue;
                }
            }
            throw ValidationError("Invalid '%' specifier in fmt pattern: " + pat);
        }
        cur += c;
    }
    flush_lit();
    return segs;
}

} // namespace ailang
