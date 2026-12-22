#pragma once
// Tersel v0.5–v0.7: AST types, errors, and canonical type helpers

#include <cctype>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

// Single source of truth for the Tersel release version (CLI `--version`, AOT header).
// Release builds may add the commit: -DTERSEL_GIT_REV=\"abc1234\"
#define TERSEL_VERSION "0.8.0"

namespace ailang {

inline std::string tersel_version_string() {
#ifdef TERSEL_GIT_REV
    return std::string("tersel ") + TERSEL_VERSION + " (" + TERSEL_GIT_REV + ")";
#else
    return std::string("tersel ") + TERSEL_VERSION;
#endif
}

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

// Split top-level tokens inside a compound type string like "(Vec (Opt Int))"
inline std::vector<std::string> split_type_args(const std::string& inner) {
    std::vector<std::string> out;
    int depth = 0;
    size_t start = std::string::npos;
    for (size_t i = 0; i < inner.size(); ++i) {
        char c = inner[i];
        if (depth == 0 && (c == ' ' || c == '\t')) {
            if (start != std::string::npos) {
                out.push_back(inner.substr(start, i - start));
                start = std::string::npos;
            }
        } else {
            if (start == std::string::npos) start = i;
            if (c == '(') ++depth;
            else if (c == ')') --depth;
        }
    }
    if (start != std::string::npos) out.push_back(inner.substr(start));
    return out;
}

// Canonicalize short type names (including compound types) to internal AST type names
inline std::string canonical_type(const std::string& t) {
    if (t == "i64" || t == "Int") return "Int";
    if (t == "i8")  return "i8";
    if (t == "i16") return "i16";
    if (t == "i32") return "i32";
    if (t == "u8")  return "u8";
    if (t == "u16") return "u16";
    if (t == "u32") return "u32";
    if (t == "u64") return "u64";
    if (t == "f64" || t == "Float") return "Float";
    if (t == "f32") return "f32";
    if (t == "str" || t == "Str") return "Str";
    if (t == "bool" || t == "Bool") return "Bool";
    if (t == "void" || t == "Void") return "Void";
    if (t == "sbuf" || t == "StrBuf") return "StrBuf";
    if (t == "bytes" || t == "Bytes") return "Bytes";
    if (t == "strv" || t == "StrView") return "StrView";
    if (t == "IntArr") return "IntArr";
    if (t.size() >= 2 && t.front() == '(' && t.back() == ')') {
        auto parts = split_type_args(t.substr(1, t.size() - 2));
        if (parts.empty()) return t;
        std::string out = "(" + parts[0];
        for (size_t i = 1; i < parts.size(); ++i) {
            out += " ";
            if (parts[0] == "Arr" && i == 2) out += parts[i];
            else out += canonical_type(parts[i]);
        }
        return out + ")";
    }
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
    if (ct == "Bytes") return "bytes";
    if (ct == "StrView") return "strv";
    if (ct.size() >= 2 && ct.front() == '(' && ct.back() == ')') {
        auto parts = split_type_args(ct.substr(1, ct.size() - 2));
        if (parts.empty()) return ct;
        std::string out = "(" + parts[0];
        for (size_t i = 1; i < parts.size(); ++i) {
            out += " ";
            if (parts[0] == "Arr" && i == 2) out += parts[i];
            else out += short_type_name(parts[i]);
        }
        return out + ")";
    }
    return ct;
}

inline bool is_signed_int_type(const std::string& t) {
    return t == "i8" || t == "i16" || t == "i32" || t == "Int";
}
inline bool is_unsigned_int_type(const std::string& t) {
    return t == "u8" || t == "u16" || t == "u32" || t == "u64";
}
inline bool is_int_type(const std::string& t) {
    return is_signed_int_type(t) || is_unsigned_int_type(t);
}
inline bool is_float_type(const std::string& t) {
    return t == "f32" || t == "Float";
}
inline bool is_numeric_type(const std::string& t) {
    return is_int_type(t) || is_float_type(t);
}
inline bool is_ref_container_type(const std::string& t) {
    return t == "IntArr" || t == "StrBuf" || t == "Bytes" ||
           (t.size() > 5 && t[0] == '(' &&
            (t.compare(1, 4, "Vec ") == 0 || t.compare(1, 4, "Arr ") == 0 ||
             t.compare(1, 4, "Map ") == 0 || t.compare(1, 4, "Set ") == 0));
}
inline bool is_ffi_safe_type(const std::string& t, bool allow_void = false) {
    return is_numeric_type(t) || t == "Bool" || t == "Str" || (allow_void && t == "Void");
}
inline bool is_compound_of(const std::string& t, const std::string& head) {
    return t.size() > head.size() + 2 && t[0] == '(' && t.compare(1, head.size(), head) == 0 && t[1 + head.size()] == ' ';
}
inline std::vector<std::string> compound_args(const std::string& t) {
    if (t.size() < 2 || t.front() != '(' || t.back() != ')') return {};
    auto parts = split_type_args(t.substr(1, t.size() - 2));
    if (parts.size() <= 1) return {};
    parts.erase(parts.begin());
    return parts;
}

// v0.8: types with a total order (usable with < <= > >=, sort, heaps, and as Map/Set keys).
// `parts(t, out)` lists the field/payload types of struct or enum `t`; it returns false for any other type.
template <typename PartsFn>
inline bool is_ordered_type(const std::string& t, const PartsFn& parts, int depth = 0) {
    if (is_numeric_type(t) || t == "Str" || t == "Bool") return true;
    if (depth > 32) return false;  // by-value recursion: rejected by the AOT backend anyway
    std::vector<std::string> sub;
    if (is_compound_of(t, "Tuple") || is_compound_of(t, "Opt")) sub = compound_args(t);
    else if (!parts(t, sub)) return false;
    for (const auto& x : sub) if (!is_ordered_type(x, parts, depth + 1)) return false;
    return true;
}

// v0.8: shortest decimal text that reads back as exactly the same f64 (0.1, not 0.10000000000000001)
inline std::string shortest_float_text(double v) {
    char buf[40];
    for (int prec = 6; prec <= 17; ++prec) {
        std::snprintf(buf, sizeof buf, "%.*g", prec, v);
        if (std::strtod(buf, nullptr) == v) break;
    }
    return buf;
}

// v0.8: whole-string decimal i64 (`-?[0-9]+`); false on empty input, other characters, or overflow
inline bool parse_int_text(const std::string& s, int64_t& out) {
    const char* e = s.data() + s.size();
    auto r = std::from_chars(s.data(), e, out);
    return r.ec == std::errc() && r.ptr == e;
}

inline int64_t wrap_int_to_type(int64_t v, const std::string& t) {
    if (t == "i8")  return static_cast<int8_t>(v);
    if (t == "i16") return static_cast<int16_t>(v);
    if (t == "i32") return static_cast<int32_t>(v);
    if (t == "u8")  return static_cast<uint8_t>(v);
    if (t == "u16") return static_cast<uint16_t>(v);
    if (t == "u32") return static_cast<uint32_t>(v);
    return v;
}

inline double wrap_float_to_type(double v, const std::string& t) {
    if (t == "f32") return static_cast<double>(static_cast<float>(v));
    return v;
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
