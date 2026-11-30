#pragma once
// Tersel v0.5/v0.6: Static Type, Effect, and Match Exhaustiveness Checker

#include "ast.hpp"
#include <set>

namespace ailang {

struct FnSig {
    std::vector<std::pair<std::string, std::string>> params;
    std::string returns;
    std::set<std::string> effects;
};

struct StructDef {
    std::vector<std::pair<std::string, std::string>> fields;
};

struct EnumVariant {
    std::string name;
    std::vector<std::string> types;
};

struct EnumDef {
    std::vector<EnumVariant> variants;
};

class TypeChecker {
    const JsonValue& prog_;
    std::map<std::string, FnSig> sigs_;
    std::map<std::string, std::string> aliases_;
    std::map<std::string, StructDef> structs_;
    std::map<std::string, EnumDef> enums_;
    std::string cur_ret_type_;

    const std::set<std::string> prim_types_ = {
        "i8", "i16", "i32", "Int", "u8", "u16", "u32", "u64",
        "f32", "Float", "Str", "Bool", "Void", "StrBuf", "Bytes", "StrView", "IntArr"
    };
    const std::set<std::string> valid_effects_ = {"io", "fs", "mut"};

    std::string resolve_type(const std::string& raw, int depth = 0) const {
        if (depth > 16) throw ValidationError("Cyclic type alias: " + raw);
        std::string t = canonical_type(raw);
        auto it = aliases_.find(t);
        if (it != aliases_.end()) return resolve_type(it->second, depth + 1);
        if (t.size() >= 2 && t.front() == '(' && t.back() == ')') {
            auto parts = split_type_args(t.substr(1, t.size() - 2));
            if (parts.empty()) return t;
            std::string out = "(" + parts[0];
            for (size_t i = 1; i < parts.size(); ++i) {
                out += " ";
                if (parts[0] == "Arr" && i == 2) out += parts[i];
                else out += resolve_type(parts[i], depth + 1);
            }
            return out + ")";
        }
        return t;
    }

    bool is_valid_type(const std::string& t) const {
        if (prim_types_.count(t) || structs_.count(t) || enums_.count(t)) return true;
        auto args = compound_args(t);
        if (is_compound_of(t, "Vec") && args.size() == 1) return is_valid_type(args[0]);
        if (is_compound_of(t, "Slice") && args.size() == 1) return is_valid_type(args[0]);
        if (is_compound_of(t, "Set") && args.size() == 1) return is_valid_type(args[0]);
        if (is_compound_of(t, "Opt") && args.size() == 1) return is_valid_type(args[0]);
        if (is_compound_of(t, "Map") && args.size() == 2) return is_valid_type(args[0]) && is_valid_type(args[1]);
        if (is_compound_of(t, "Res") && args.size() == 2) return is_valid_type(args[0]) && is_valid_type(args[1]);
        if (is_compound_of(t, "Arr") && args.size() == 2) {
            return is_valid_type(args[0]) && !args[1].empty() &&
                   std::isdigit(static_cast<unsigned char>(args[1][0]));
        }
        if (is_compound_of(t, "Tuple") && !args.empty()) {
            for (const auto& a : args) if (!is_valid_type(a)) return false;
            return true;
        }
        return false;
    }

    static bool is_formattable(const std::string& t) {
        return is_numeric_type(t) || t == "Str" || t == "Bool";
    }

    static std::string container_elem_type(const std::string& t) {
        if (t == "IntArr") return "Int";
        if (t == "Bytes") return "u8";
        if (t == "Str" || t == "StrView") return "Str";
        if (is_compound_of(t, "Vec") || is_compound_of(t, "Slice") || is_compound_of(t, "Arr")) {
            auto a = compound_args(t);
            if (!a.empty()) return a[0];
        }
        return "";
    }

    void check_fmt_args(const std::string& pat, const JsonArray& args,
                        const std::map<std::string, std::string>& env,
                        const std::set<std::string>& allowed_eff, bool in_loop,
                        const std::string& ctx) {
        auto segs = parse_fmt_pattern(pat);
        size_t need = 0;
        std::vector<int> widths;
        for (const auto& s : segs) {
            if (s.is_arg) { ++need; widths.push_back(s.pad_width); }
        }
        if (args.size() != need) {
            throw ValidationError(ctx + ": fmt arg count mismatch (expected " +
                                  std::to_string(need) + ", got " + std::to_string(args.size()) + ")");
        }
        for (size_t i = 0; i < args.size(); ++i) {
            std::string at = check_expr(args[i], env, allowed_eff, in_loop, ctx + ".args");
            if (widths[i] > 0) {
                if (!is_int_type(at)) throw ValidationError(ctx + ": zero-padded format requires integer arg");
            } else if (!is_formattable(at)) {
                throw ValidationError(ctx + ": unsupported type in fmt: " + at);
            }
        }
    }

    std::string check_expr(const JsonValue& expr, const std::map<std::string, std::string>& env,
                           const std::set<std::string>& allowed_eff, bool in_loop, const std::string& ctx) {
        if (!expr.is_object() || !expr.has("op")) throw ValidationError(ctx + ": missing 'op'");
        const std::string& op = expr.get("op").as_string();

        if (op == "void_lit") return "Void";
        if (op == "lit") {
            const std::string t = resolve_type(expr.get("type").as_string());
            if (!is_valid_type(t) || !expr.has("value")) throw ValidationError(ctx + ": invalid lit");
            const auto& v = expr.get("value");
            if (is_int_type(t) && !v.is_int()) throw ValidationError(ctx + ": expected integer literal");
            if (is_float_type(t) && !(v.is_double() || v.is_int())) throw ValidationError(ctx + ": expected float literal");
            if (t == "Str" && !v.is_string()) throw ValidationError(ctx + ": expected Str literal");
            if (t == "Bool" && !v.is_bool()) throw ValidationError(ctx + ": expected Bool literal");
            return t;
        }
        if (op == "var") {
            const std::string& name = expr.get("name").as_string();
            auto it = env.find(name);
            if (it == env.end()) throw ValidationError(ctx + ": undefined var '" + name + "'");
            return it->second;
        }
        if (op == "let") {
            const std::string& name = expr.get("name").as_string();
            std::string vt = check_expr(expr.get("value"), env, allowed_eff, in_loop, ctx + ".value");
            if (vt == "Void") throw ValidationError(ctx + ": cannot bind Void to '" + name + "'");
            auto nenv = env;
            nenv[name] = vt;
            return check_expr(expr.get("in"), nenv, allowed_eff, in_loop, ctx + ".in");
        }
        if (op == "defer_scope") {
            check_expr(expr.get("defer"), env, allowed_eff, in_loop, ctx + ".defer");
            return check_expr(expr.get("body"), env, allowed_eff, in_loop, ctx + ".body");
        }
        if (op == "cast") {
            std::string tt = resolve_type(expr.get("type").as_string());
            std::string at = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (!is_valid_type(tt)) throw ValidationError(ctx + ": invalid cast target " + tt);
            if (!is_numeric_type(tt) || !is_numeric_type(at))
                throw ValidationError(ctx + ": 'as' requires numeric types");
            return tt;
        }
        if (op == "add" || op == "sub" || op == "mul" || op == "div" || op == "pow" || op == "min" || op == "max") {
            auto lt = check_expr(expr.get("left"), env, allowed_eff, in_loop, ctx + ".left");
            auto rt = check_expr(expr.get("right"), env, allowed_eff, in_loop, ctx + ".right");
            if (!is_numeric_type(lt) || lt != rt) throw ValidationError(ctx + ": '" + op + "' type mismatch");
            return lt;
        }
        if (op == "wadd" || op == "wsub" || op == "wmul") {
            auto lt = check_expr(expr.get("left"), env, allowed_eff, in_loop, ctx + ".left");
            auto rt = check_expr(expr.get("right"), env, allowed_eff, in_loop, ctx + ".right");
            if (!is_int_type(lt) || lt != rt) throw ValidationError(ctx + ": '" + op + "' requires matching integer types");
            return lt;
        }
        if (op == "divmod") {
            auto lt = check_expr(expr.get("left"), env, allowed_eff, in_loop, ctx + ".left");
            auto rt = check_expr(expr.get("right"), env, allowed_eff, in_loop, ctx + ".right");
            if (!is_int_type(lt) || lt != rt) throw ValidationError(ctx + ": 'divmod' requires matching integer types");
            return "(Tuple " + lt + " " + lt + ")";
        }
        if (op == "mod" || op == "bit_and" || op == "bit_or" || op == "bit_xor" || op == "shl" || op == "shr") {
            auto lt = check_expr(expr.get("left"), env, allowed_eff, in_loop, ctx + ".left");
            auto rt = check_expr(expr.get("right"), env, allowed_eff, in_loop, ctx + ".right");
            if (!is_int_type(lt) || lt != rt) throw ValidationError(ctx + ": '" + op + "' requires matching integer types");
            return lt;
        }
        if (op == "bit_not" || op == "popcnt" || op == "clz") {
            auto at = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (!is_int_type(at)) throw ValidationError(ctx + ": '" + op + "' requires integer type");
            return (op == "popcnt" || op == "clz") ? "Int" : at;
        }
        if (op == "abs") {
            auto at = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (!is_numeric_type(at)) throw ValidationError(ctx + ": 'abs' requires numeric");
            return at;
        }
        if (op == "clamp") {
            auto vt = check_expr(expr.get("val"), env, allowed_eff, in_loop, ctx + ".val");
            auto lt = check_expr(expr.get("lo"), env, allowed_eff, in_loop, ctx + ".lo");
            auto ht = check_expr(expr.get("hi"), env, allowed_eff, in_loop, ctx + ".hi");
            if (!is_numeric_type(vt) || vt != lt || vt != ht)
                throw ValidationError(ctx + ": 'clamp' requires matching numeric types");
            return vt;
        }
        if (op == "sqrt" || op == "sin" || op == "cos" || op == "tan" || op == "exp" ||
            op == "log" || op == "floor" || op == "ceil" || op == "round") {
            auto at = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (!is_float_type(at)) throw ValidationError(ctx + ": '" + op + "' requires float");
            return at;
        }
        if (op == "to_float") {
            if (!is_int_type(check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg")))
                throw ValidationError(ctx + ": to_float requires integer");
            return "Float";
        }
        if (op == "to_int") {
            if (!is_float_type(check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg")))
                throw ValidationError(ctx + ": to_int requires float");
            return "Int";
        }
        if (op == "str_concat") {
            for (const auto& a : expr.get("args").as_array()) {
                if (check_expr(a, env, allowed_eff, in_loop, ctx + ".args") != "Str")
                    throw ValidationError(ctx + ": str_concat requires Str");
            }
            return "Str";
        }
        if (op == "len") {
            auto at = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (at != "Str" && at != "IntArr" && at != "StrBuf" && at != "Bytes" && at != "StrView" &&
                !is_compound_of(at, "Vec") && !is_compound_of(at, "Arr") && !is_compound_of(at, "Slice") &&
                !is_compound_of(at, "Map") && !is_compound_of(at, "Set"))
                throw ValidationError(ctx + ": 'len' unsupported for " + at);
            return "Int";
        }
        if (op == "str_len") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Str")
                throw ValidationError(ctx + ": str_len requires Str");
            return "Int";
        }
        if (op == "str_upper" || op == "str_lower" || op == "trim") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Str")
                throw ValidationError(ctx + ": requires Str");
            return "Str";
        }
        if (op == "str_slice") {
            if (check_expr(expr.get("str"), env, allowed_eff, in_loop, ctx + ".str") != "Str" ||
                !is_int_type(check_expr(expr.get("start"), env, allowed_eff, in_loop, ctx + ".start")) ||
                !is_int_type(check_expr(expr.get("end"), env, allowed_eff, in_loop, ctx + ".end")))
                throw ValidationError(ctx + ": str_slice requires (Str, Int, Int)");
            return "Str";
        }
        if (op == "str_contains") {
            if (check_expr(expr.get("str"), env, allowed_eff, in_loop, ctx + ".str") != "Str" ||
                check_expr(expr.get("sub"), env, allowed_eff, in_loop, ctx + ".sub") != "Str")
                throw ValidationError(ctx + ": str_contains requires (Str, Str)");
            return "Bool";
        }
        if (op == "str_replace") {
            if (check_expr(expr.get("str"), env, allowed_eff, in_loop, ctx + ".str") != "Str" ||
                check_expr(expr.get("old"), env, allowed_eff, in_loop, ctx + ".old") != "Str" ||
                check_expr(expr.get("new"), env, allowed_eff, in_loop, ctx + ".new") != "Str")
                throw ValidationError(ctx + ": str_replace requires (Str, Str, Str)");
            return "Str";
        }
        if (op == "int_to_str") {
            if (!is_int_type(check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg")))
                throw ValidationError(ctx + ": int_to_str requires integer");
            return "Str";
        }
        if (op == "float_to_str") {
            if (!is_float_type(check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg")))
                throw ValidationError(ctx + ": float_to_str requires float");
            return "Str";
        }
        if (op == "sbuf") return "StrBuf";
        if (op == "sb_push") {
            if (check_expr(expr.get("sb"), env, allowed_eff, in_loop, ctx + ".sb") != "StrBuf" ||
                check_expr(expr.get("str"), env, allowed_eff, in_loop, ctx + ".str") != "Str")
                throw ValidationError(ctx + ": sb_push requires (StrBuf, Str)");
            return "Void";
        }
        if (op == "sb_str") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "StrBuf")
                throw ValidationError(ctx + ": sb_str requires StrBuf");
            return "Str";
        }
        if (op == "sb_fmt") {
            if (check_expr(expr.get("sb"), env, allowed_eff, in_loop, ctx + ".sb") != "StrBuf")
                throw ValidationError(ctx + ": sb_fmt requires StrBuf");
            check_fmt_args(expr.get("pattern").as_string(), expr.get("args").as_array(), env, allowed_eff, in_loop, ctx);
            return "Void";
        }
        if (op == "fmt") {
            check_fmt_args(expr.get("pattern").as_string(), expr.get("args").as_array(), env, allowed_eff, in_loop, ctx);
            return "Str";
        }
        if (op == "eq" || op == "neq") {
            auto lt = check_expr(expr.get("left"), env, allowed_eff, in_loop, ctx + ".left");
            auto rt = check_expr(expr.get("right"), env, allowed_eff, in_loop, ctx + ".right");
            if (lt != rt || lt == "Void") throw ValidationError(ctx + ": '" + op + "' type mismatch");
            return "Bool";
        }
        if (op == "lt" || op == "lte" || op == "gt" || op == "gte") {
            auto lt = check_expr(expr.get("left"), env, allowed_eff, in_loop, ctx + ".left");
            auto rt = check_expr(expr.get("right"), env, allowed_eff, in_loop, ctx + ".right");
            if (!is_numeric_type(lt) || lt != rt) throw ValidationError(ctx + ": '" + op + "' type mismatch");
            return "Bool";
        }
        if (op == "and" || op == "or") {
            if (check_expr(expr.get("left"), env, allowed_eff, in_loop, ctx + ".left") != "Bool" ||
                check_expr(expr.get("right"), env, allowed_eff, in_loop, ctx + ".right") != "Bool")
                throw ValidationError(ctx + ": '" + op + "' requires Bool");
            return "Bool";
        }
        if (op == "not") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Bool")
                throw ValidationError(ctx + ": 'not' requires Bool");
            return "Bool";
        }
        if (op == "if") {
            if (check_expr(expr.get("cond"), env, allowed_eff, in_loop, ctx + ".cond") != "Bool")
                throw ValidationError(ctx + ": if cond must be Bool");
            auto tt = check_expr(expr.get("then"), env, allowed_eff, in_loop, ctx + ".then");
            auto et = check_expr(expr.get("else"), env, allowed_eff, in_loop, ctx + ".else");
            if (tt != et) throw ValidationError(ctx + ": if branches mismatch: " + tt + " vs " + et);
            return tt;
        }
        if (op == "when") {
            if (check_expr(expr.get("cond"), env, allowed_eff, in_loop, ctx + ".cond") != "Bool")
                throw ValidationError(ctx + ": when cond must be Bool");
            check_expr(expr.get("body"), env, allowed_eff, in_loop, ctx + ".body");
            return "Void";
        }
        if (op == "seq") {
            std::string last = "Void";
            for (const auto& s : expr.get("steps").as_array())
                last = check_expr(s, env, allowed_eff, in_loop, ctx + ".steps");
            return last;
        }
        if (op == "set") {
            const std::string& name = expr.get("name").as_string();
            auto it = env.find(name);
            if (it == env.end()) throw ValidationError(ctx + ": undefined var in set '" + name + "'");
            std::string vt = check_expr(expr.get("value"), env, allowed_eff, in_loop, ctx + ".value");
            if (vt != it->second) throw ValidationError(ctx + ": set type mismatch for '" + name + "'");
            return "Bool";
        }
        if (op == "cset") {
            const std::string& name = expr.get("name").as_string();
            const std::string& kind = expr.get("kind").as_string();
            auto it = env.find(name);
            if (it == env.end()) throw ValidationError(ctx + ": undefined var in " + kind + " '" + name + "'");
            std::string vt = check_expr(expr.get("value"), env, allowed_eff, in_loop, ctx + ".value");
            if (vt != it->second) throw ValidationError(ctx + ": " + kind + " type mismatch for '" + name + "'");
            if (kind == "%=" || kind == "&=" || kind == "|=" || kind == "^=") {
                if (!is_int_type(vt)) throw ValidationError(ctx + ": " + kind + " requires integer");
            } else if (!is_numeric_type(vt)) {
                throw ValidationError(ctx + ": " + kind + " requires numeric type");
            }
            return "Void";
        }
        if (op == "while") {
            if (check_expr(expr.get("cond"), env, allowed_eff, in_loop, ctx + ".cond") != "Bool")
                throw ValidationError(ctx + ": while cond must be Bool");
            check_expr(expr.get("body"), env, allowed_eff, true, ctx + ".body");
            return "Bool";
        }
        if (op == "for" || op == "forr") {
            if (!is_int_type(check_expr(expr.get("start"), env, allowed_eff, in_loop, ctx + ".start")) ||
                !is_int_type(check_expr(expr.get("end"), env, allowed_eff, in_loop, ctx + ".end")))
                throw ValidationError(ctx + ": " + op + " start/end must be Int");
            if (op == "forr" && !is_int_type(check_expr(expr.get("step"), env, allowed_eff, in_loop, ctx + ".step")))
                throw ValidationError(ctx + ": forr step must be Int");
            auto nenv = env;
            nenv[expr.get("var").as_string()] = "Int";
            check_expr(expr.get("body"), nenv, allowed_eff, true, ctx + ".body");
            return "Void";
        }
        if (op == "break" || op == "continue") {
            if (!in_loop) throw ValidationError(ctx + ": '" + op + "' outside loop");
            return "Void";
        }
        if (op == "arr_new") {
            if (!is_int_type(check_expr(expr.get("size"), env, allowed_eff, in_loop, ctx + ".size")) ||
                !is_int_type(check_expr(expr.get("init"), env, allowed_eff, in_loop, ctx + ".init")))
                throw ValidationError(ctx + ": arr_new requires (Int, Int)");
            return "IntArr";
        }
        if (op == "vec_new") {
            std::string et = resolve_type(expr.get("elem_type").as_string());
            if (!is_valid_type(et)) throw ValidationError(ctx + ": invalid vec_new elem_type " + et);
            if (!is_int_type(check_expr(expr.get("size"), env, allowed_eff, in_loop, ctx + ".size")))
                throw ValidationError(ctx + ": vec_new size must be Int");
            if (check_expr(expr.get("init"), env, allowed_eff, in_loop, ctx + ".init") != et)
                throw ValidationError(ctx + ": vec_new init type mismatch");
            return "(Vec " + et + ")";
        }
        if (op == "vec_lit" || op == "arr_fixed") {
            std::string et = resolve_type(expr.get("elem_type").as_string());
            if (!is_valid_type(et)) throw ValidationError(ctx + ": invalid elem_type " + et);
            const auto& items = expr.get("items").as_array();
            for (const auto& it : items) {
                if (check_expr(it, env, allowed_eff, in_loop, ctx + ".items") != et)
                    throw ValidationError(ctx + ": element type mismatch in " + op);
            }
            if (op == "arr_fixed") return "(Arr " + et + " " + std::to_string(items.size()) + ")";
            return "(Vec " + et + ")";
        }
        if (op == "vec_push") {
            std::string vt = check_expr(expr.get("vec"), env, allowed_eff, in_loop, ctx + ".vec");
            if (!is_compound_of(vt, "Vec")) throw ValidationError(ctx + ": vec_push requires Vec");
            std::string et = compound_args(vt)[0];
            if (check_expr(expr.get("val"), env, allowed_eff, in_loop, ctx + ".val") != et)
                throw ValidationError(ctx + ": vec_push val type mismatch");
            return "Void";
        }
        if (op == "vec_pop") {
            std::string vt = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (!is_compound_of(vt, "Vec")) throw ValidationError(ctx + ": vec_pop requires Vec");
            return compound_args(vt)[0];
        }
        if (op == "arr_get") {
            std::string at = check_expr(expr.get("arr"), env, allowed_eff, in_loop, ctx + ".arr");
            if (!is_int_type(check_expr(expr.get("idx"), env, allowed_eff, in_loop, ctx + ".idx")))
                throw ValidationError(ctx + ": at idx must be integer");
            std::string et = container_elem_type(at);
            if (et.empty()) throw ValidationError(ctx + ": 'at' unsupported for " + at);
            return et;
        }
        if (op == "arr_set") {
            std::string at = check_expr(expr.get("arr"), env, allowed_eff, in_loop, ctx + ".arr");
            if (!is_int_type(check_expr(expr.get("idx"), env, allowed_eff, in_loop, ctx + ".idx")))
                throw ValidationError(ctx + ": put idx must be integer");
            std::string vt = check_expr(expr.get("val"), env, allowed_eff, in_loop, ctx + ".val");
            if (at == "IntArr" && vt == "Int") return "Bool";
            if ((is_compound_of(at, "Vec") || is_compound_of(at, "Arr")) && vt == compound_args(at)[0]) return "Bool";
            throw ValidationError(ctx + ": put type mismatch for " + at);
        }
        if (op == "arr_len") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "IntArr")
                throw ValidationError(ctx + ": arr_len requires IntArr");
            return "Int";
        }
        if (op == "slice_of") {
            std::string st = check_expr(expr.get("src"), env, allowed_eff, in_loop, ctx + ".src");
            if (!is_int_type(check_expr(expr.get("start"), env, allowed_eff, in_loop, ctx + ".start")) ||
                !is_int_type(check_expr(expr.get("end"), env, allowed_eff, in_loop, ctx + ".end")))
                throw ValidationError(ctx + ": slice_of start/end must be Int");
            std::string et = container_elem_type(st);
            if (et.empty() || st == "Str" || st == "StrView")
                throw ValidationError(ctx + ": slice_of unsupported for " + st);
            return "(Slice " + et + ")";
        }
        if (op == "strv") {
            if (check_expr(expr.get("src"), env, allowed_eff, in_loop, ctx + ".src") != "Str" ||
                !is_int_type(check_expr(expr.get("start"), env, allowed_eff, in_loop, ctx + ".start")) ||
                !is_int_type(check_expr(expr.get("end"), env, allowed_eff, in_loop, ctx + ".end")))
                throw ValidationError(ctx + ": strv requires (Str, Int, Int)");
            return "StrView";
        }
        if (op == "struct_new") {
            std::string sname = resolve_type(expr.get("type").as_string());
            auto it = structs_.find(sname);
            if (it == structs_.end()) throw ValidationError(ctx + ": unknown struct '" + sname + "'");
            const auto& args = expr.get("args").as_array();
            if (args.size() != it->second.fields.size())
                throw ValidationError(ctx + ": struct field count mismatch for " + sname);
            for (size_t i = 0; i < args.size(); ++i) {
                if (check_expr(args[i], env, allowed_eff, in_loop, ctx + ".args") != it->second.fields[i].second)
                    throw ValidationError(ctx + ": struct field type mismatch in " + sname);
            }
            return sname;
        }
        if (op == "field_get" || op == "field_set") {
            std::string ot = check_expr(expr.get("obj"), env, allowed_eff, in_loop, ctx + ".obj");
            auto it = structs_.find(ot);
            if (it == structs_.end()) throw ValidationError(ctx + ": field access on non-struct " + ot);
            const std::string& fn = expr.get("field").as_string();
            for (const auto& f : it->second.fields) {
                if (f.first == fn) {
                    if (op == "field_set") {
                        if (check_expr(expr.get("val"), env, allowed_eff, in_loop, ctx + ".val") != f.second)
                            throw ValidationError(ctx + ": field_set type mismatch for " + fn);
                        return ot;
                    }
                    return f.second;
                }
            }
            throw ValidationError(ctx + ": unknown field '" + fn + "' on " + ot);
        }
        if (op == "tup_new") {
            std::string res = "(Tuple";
            for (const auto& it : expr.get("items").as_array()) {
                res += " " + check_expr(it, env, allowed_eff, in_loop, ctx + ".items");
            }
            return res + ")";
        }
        if (op == "tup_get") {
            std::string tt = check_expr(expr.get("tup"), env, allowed_eff, in_loop, ctx + ".tup");
            if (!is_compound_of(tt, "Tuple")) throw ValidationError(ctx + ": tup_get requires Tuple");
            auto args = compound_args(tt);
            int64_t idx = expr.get("idx").as_int();
            if (idx < 0 || static_cast<size_t>(idx) >= args.size())
                throw ValidationError(ctx + ": tup_get index out of bounds");
            return args[static_cast<size_t>(idx)];
        }
        if (op == "opt_some") {
            return "(Opt " + check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") + ")";
        }
        if (op == "opt_none") {
            std::string et = resolve_type(expr.get("elem_type").as_string());
            if (!is_valid_type(et)) throw ValidationError(ctx + ": invalid none type " + et);
            return "(Opt " + et + ")";
        }
        if (op == "res_ok") {
            // If cur_ret_type_ is (Res T E), infer E; otherwise require match or use Str as default error type
            std::string t = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (is_compound_of(cur_ret_type_, "Res")) {
                auto ra = compound_args(cur_ret_type_);
                if (ra[0] == t) return cur_ret_type_;
            }
            return "(Res " + t + " Str)";
        }
        if (op == "res_err") {
            std::string e = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (is_compound_of(cur_ret_type_, "Res")) {
                auto ra = compound_args(cur_ret_type_);
                if (ra[1] == e) return cur_ret_type_;
            }
            return "(Res Int " + e + ")";
        }
        if (op == "enum_new") {
            const std::string& en = expr.get("enum").as_string();
            const std::string& vn = expr.get("variant").as_string();
            auto it = enums_.find(en);
            if (it == enums_.end()) throw ValidationError(ctx + ": unknown enum '" + en + "'");
            for (const auto& v : it->second.variants) {
                if (v.name == vn) {
                    const auto& args = expr.get("args").as_array();
                    if (args.size() != v.types.size())
                        throw ValidationError(ctx + ": variant arg count mismatch " + en + "::" + vn);
                    for (size_t i = 0; i < args.size(); ++i) {
                        if (check_expr(args[i], env, allowed_eff, in_loop, ctx + ".args") != v.types[i])
                            throw ValidationError(ctx + ": variant arg type mismatch " + en + "::" + vn);
                    }
                    return en;
                }
            }
            throw ValidationError(ctx + ": unknown variant " + en + "::" + vn);
        }
        if (op == "try_unwrap") {
            std::string t = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (is_compound_of(t, "Opt")) {
                if (!is_compound_of(cur_ret_type_, "Opt"))
                    throw ValidationError(ctx + ": '?' on Opt requires Opt return type");
                return compound_args(t)[0];
            }
            if (is_compound_of(t, "Res")) {
                if (!is_compound_of(cur_ret_type_, "Res"))
                    throw ValidationError(ctx + ": '?' on Res requires Res return type");
                auto ta = compound_args(t);
                auto ra = compound_args(cur_ret_type_);
                if (ta[1] != ra[1]) throw ValidationError(ctx + ": '?' Res error type mismatch");
                return ta[0];
            }
            throw ValidationError(ctx + ": '?' requires Opt or Res");
        }
        if (op == "match") {
            std::string tt = check_expr(expr.get("target"), env, allowed_eff, in_loop, ctx + ".target");
            const auto& arms = expr.get("arms").as_array();
            if (arms.empty()) throw ValidationError(ctx + ": match requires at least 1 arm");
            std::string ret_t;
            bool has_wildcard = false;
            bool covered_some = false, covered_none = false;
            bool covered_ok = false, covered_err = false;
            bool covered_true = false, covered_false = false;
            std::set<std::string> covered_variants;

            for (const auto& arm : arms) {
                const auto& pat = arm.get("pat");
                const std::string& pkind = pat.get("kind").as_string();
                auto nenv = env;
                bool has_guard = arm.has("guard");

                if (pkind == "_") {
                    if (!has_guard) has_wildcard = true;
                } else if (pkind == "var") {
                    nenv[pat.get("name").as_string()] = tt;
                    if (!has_guard) has_wildcard = true;
                } else if (pkind == "none") {
                    if (!is_compound_of(tt, "Opt")) throw ValidationError(ctx + ": 'none' pattern on non-Opt");
                    if (!has_guard) covered_none = true;
                } else if (pkind == "lit") {
                    std::string lt = resolve_type(pat.get("type").as_string());
                    if (lt != tt) throw ValidationError(ctx + ": match literal pattern type mismatch");
                    if (lt == "Bool" && !has_guard) {
                        if (pat.get("value").as_bool()) covered_true = true;
                        else covered_false = true;
                    }
                } else if (pkind == "ctor") {
                    const std::string& cname = pat.get("name").as_string();
                    const auto& binds = pat.get("binds").as_array();
                    if (cname == "some") {
                        if (!is_compound_of(tt, "Opt") || binds.size() != 1)
                            throw ValidationError(ctx + ": invalid 'some' pattern");
                        nenv[binds[0].as_string()] = compound_args(tt)[0];
                        if (!has_guard) covered_some = true;
                    } else if (cname == "ok" || cname == "err") {
                        if (!is_compound_of(tt, "Res") || binds.size() != 1)
                            throw ValidationError(ctx + ": invalid '" + cname + "' pattern");
                        auto ra = compound_args(tt);
                        nenv[binds[0].as_string()] = (cname == "ok") ? ra[0] : ra[1];
                        if (!has_guard) {
                            if (cname == "ok") covered_ok = true;
                            else covered_err = true;
                        }
                    } else {
                        auto eit = enums_.find(tt);
                        if (eit == enums_.end()) throw ValidationError(ctx + ": constructor pattern on non-enum " + tt);
                        std::string vname = cname;
                        size_t sep = cname.find("::");
                        if (sep != std::string::npos) vname = cname.substr(sep + 2);
                        bool found = false;
                        for (const auto& v : eit->second.variants) {
                            if (v.name == vname) {
                                found = true;
                                if (binds.size() != v.types.size())
                                    throw ValidationError(ctx + ": pattern binding count mismatch for " + vname);
                                for (size_t b = 0; b < binds.size(); ++b) nenv[binds[b].as_string()] = v.types[b];
                                if (!has_guard) covered_variants.insert(vname);
                                break;
                            }
                        }
                        if (!found) throw ValidationError(ctx + ": unknown variant '" + vname + "' in match");
                    }
                }
                if (has_guard) {
                    if (check_expr(arm.get("guard"), nenv, allowed_eff, in_loop, ctx + ".guard") != "Bool")
                        throw ValidationError(ctx + ": match guard must be Bool");
                }
                std::string bt = check_expr(arm.get("body"), nenv, allowed_eff, in_loop, ctx + ".body");
                if (ret_t.empty()) ret_t = bt;
                else if (ret_t != bt) throw ValidationError(ctx + ": match branch type mismatch");
            }

            if (!has_wildcard) {
                if (is_compound_of(tt, "Opt")) {
                    if (!(covered_some && covered_none))
                        throw ValidationError(ctx + ": non-exhaustive match on " + tt);
                } else if (is_compound_of(tt, "Res")) {
                    if (!(covered_ok && covered_err))
                        throw ValidationError(ctx + ": non-exhaustive match on " + tt);
                } else if (tt == "Bool") {
                    if (!(covered_true && covered_false))
                        throw ValidationError(ctx + ": non-exhaustive match on Bool");
                } else if (enums_.count(tt)) {
                    for (const auto& v : enums_.at(tt).variants) {
                        if (!covered_variants.count(v.name))
                            throw ValidationError(ctx + ": non-exhaustive match on " + tt + " (missing " + v.name + ")");
                    }
                } else {
                    throw ValidationError(ctx + ": non-exhaustive match on " + tt + " (missing _ wildcard)");
                }
            }
            return ret_t;
        }
        if (op == "map_new") {
            std::string kt = resolve_type(expr.get("key_type").as_string());
            std::string vt = resolve_type(expr.get("val_type").as_string());
            if (!is_valid_type(kt) || !is_valid_type(vt)) throw ValidationError(ctx + ": invalid map types");
            return "(Map " + kt + " " + vt + ")";
        }
        if (op == "map_get" || op == "map_has" || op == "map_del") {
            std::string mt = check_expr(expr.get("map"), env, allowed_eff, in_loop, ctx + ".map");
            if (!is_compound_of(mt, "Map")) throw ValidationError(ctx + ": requires Map");
            auto ma = compound_args(mt);
            if (check_expr(expr.get("key"), env, allowed_eff, in_loop, ctx + ".key") != ma[0])
                throw ValidationError(ctx + ": map key type mismatch");
            if (op == "map_get") return "(Opt " + ma[1] + ")";
            return "Bool";
        }
        if (op == "map_put") {
            std::string mt = check_expr(expr.get("map"), env, allowed_eff, in_loop, ctx + ".map");
            if (!is_compound_of(mt, "Map")) throw ValidationError(ctx + ": requires Map");
            auto ma = compound_args(mt);
            if (check_expr(expr.get("key"), env, allowed_eff, in_loop, ctx + ".key") != ma[0] ||
                check_expr(expr.get("val"), env, allowed_eff, in_loop, ctx + ".val") != ma[1])
                throw ValidationError(ctx + ": map_put type mismatch");
            return "Void";
        }
        if (op == "madd") {
            std::string mt = check_expr(expr.get("map"), env, allowed_eff, in_loop, ctx + ".map");
            if (!is_compound_of(mt, "Map")) throw ValidationError(ctx + ": madd requires Map");
            auto ma = compound_args(mt);
            if (check_expr(expr.get("key"), env, allowed_eff, in_loop, ctx + ".key") != ma[0] ||
                check_expr(expr.get("delta"), env, allowed_eff, in_loop, ctx + ".delta") != ma[1] ||
                !is_numeric_type(ma[1]))
                throw ValidationError(ctx + ": madd key/delta mismatch or non-numeric value");
            return "Void";
        }
        if (op == "set_new") {
            std::string et = resolve_type(expr.get("elem_type").as_string());
            if (!is_valid_type(et)) throw ValidationError(ctx + ": invalid set type");
            return "(Set " + et + ")";
        }
        if (op == "set_add" || op == "set_has" || op == "set_del") {
            std::string st = check_expr(expr.get("set"), env, allowed_eff, in_loop, ctx + ".set");
            if (!is_compound_of(st, "Set")) throw ValidationError(ctx + ": requires Set");
            if (check_expr(expr.get("val"), env, allowed_eff, in_loop, ctx + ".val") != compound_args(st)[0])
                throw ValidationError(ctx + ": set element type mismatch");
            return (op == "set_add") ? "Void" : "Bool";
        }

        // Phase 3: Text, Regex, Bytes, FS I/O, Sort, Hash
        if (op == "scan_lines") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Str")
                throw ValidationError(ctx + ": scan_lines requires Str");
            return "(Vec Str)";
        }
        if (op == "fields" || op == "split") {
            if (check_expr(expr.get("a"), env, allowed_eff, in_loop, ctx + ".a") != "Str" ||
                check_expr(expr.get("b"), env, allowed_eff, in_loop, ctx + ".b") != "Str")
                throw ValidationError(ctx + ": " + op + " requires (Str, Str)");
            return "(Vec Str)";
        }
        if (op == "join") {
            if (check_expr(expr.get("a"), env, allowed_eff, in_loop, ctx + ".a") != "(Vec Str)" ||
                check_expr(expr.get("b"), env, allowed_eff, in_loop, ctx + ".b") != "Str")
                throw ValidationError(ctx + ": join requires ((Vec Str), Str)");
            return "Str";
        }
        if (op == "re_match") {
            if (check_expr(expr.get("a"), env, allowed_eff, in_loop, ctx + ".a") != "Str" ||
                check_expr(expr.get("b"), env, allowed_eff, in_loop, ctx + ".b") != "Str")
                throw ValidationError(ctx + ": re_match requires (Str, Str)");
            return "Bool";
        }
        if (op == "re_find") {
            if (check_expr(expr.get("a"), env, allowed_eff, in_loop, ctx + ".a") != "Str" ||
                check_expr(expr.get("b"), env, allowed_eff, in_loop, ctx + ".b") != "Str")
                throw ValidationError(ctx + ": re_find requires (Str, Str)");
            return "(Opt Str)";
        }
        if (op == "re_sub") {
            if (check_expr(expr.get("a"), env, allowed_eff, in_loop, ctx + ".a") != "Str" ||
                check_expr(expr.get("b"), env, allowed_eff, in_loop, ctx + ".b") != "Str" ||
                check_expr(expr.get("c"), env, allowed_eff, in_loop, ctx + ".c") != "Str")
                throw ValidationError(ctx + ": re_sub requires (Str, Str, Str)");
            return "Str";
        }
        if (op == "bytes_new") {
            if (!is_int_type(check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg")))
                throw ValidationError(ctx + ": bytes_new requires Int");
            return "Bytes";
        }
        if (op == "bytes_len") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Bytes")
                throw ValidationError(ctx + ": bytes_len requires Bytes");
            return "Int";
        }
        if (op == "bytes_get") {
            if (check_expr(expr.get("a"), env, allowed_eff, in_loop, ctx + ".a") != "Bytes" ||
                !is_int_type(check_expr(expr.get("b"), env, allowed_eff, in_loop, ctx + ".b")))
                throw ValidationError(ctx + ": bytes_get requires (Bytes, Int)");
            return "u8";
        }
        if (op == "bytes_set") {
            if (check_expr(expr.get("a"), env, allowed_eff, in_loop, ctx + ".a") != "Bytes" ||
                !is_int_type(check_expr(expr.get("b"), env, allowed_eff, in_loop, ctx + ".b")) ||
                !is_int_type(check_expr(expr.get("c"), env, allowed_eff, in_loop, ctx + ".c")))
                throw ValidationError(ctx + ": bytes_set requires (Bytes, Int, Int)");
            return "Void";
        }
        if (op == "pack") {
            if (check_expr(expr.get("a"), env, allowed_eff, in_loop, ctx + ".a") != "Str" ||
                !is_int_type(check_expr(expr.get("b"), env, allowed_eff, in_loop, ctx + ".b")) ||
                !is_int_type(check_expr(expr.get("c"), env, allowed_eff, in_loop, ctx + ".c")))
                throw ValidationError(ctx + ": pack requires (Str, Int, Int)");
            return "Bytes";
        }
        if (op == "unpack") {
            if (check_expr(expr.get("a"), env, allowed_eff, in_loop, ctx + ".a") != "Str" ||
                check_expr(expr.get("b"), env, allowed_eff, in_loop, ctx + ".b") != "Bytes" ||
                !is_int_type(check_expr(expr.get("c"), env, allowed_eff, in_loop, ctx + ".c")))
                throw ValidationError(ctx + ": unpack requires (Str, Bytes, Int)");
            return "Int";
        }
        if (op == "read_text" || op == "read_bytes" || op == "file_exists") {
            if (!allowed_eff.count("fs")) throw ValidationError(ctx + ": '" + op + "' requires 'fs' effect");
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Str")
                throw ValidationError(ctx + ": " + op + " requires Str path");
            if (op == "file_exists") return "Bool";
            return (op == "read_text") ? "(Res Str Str)" : "(Res Bytes Str)";
        }
        if (op == "write_text" || op == "write_bytes") {
            if (!allowed_eff.count("fs")) throw ValidationError(ctx + ": '" + op + "' requires 'fs' effect");
            if (check_expr(expr.get("a"), env, allowed_eff, in_loop, ctx + ".a") != "Str")
                throw ValidationError(ctx + ": " + op + " path must be Str");
            std::string bt = check_expr(expr.get("b"), env, allowed_eff, in_loop, ctx + ".b");
            if ((op == "write_text" && bt != "Str") || (op == "write_bytes" && bt != "Bytes"))
                throw ValidationError(ctx + ": " + op + " data type mismatch");
            return "(Res Bool Str)";
        }
        if (op == "hash") {
            std::string at = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (at != "Str" && !is_int_type(at) && at != "Bytes")
                throw ValidationError(ctx + ": hash requires Str, Int, or Bytes");
            return "Int";
        }
        if (op == "sort") {
            std::string at = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (!is_compound_of(at, "Vec") && at != "IntArr")
                throw ValidationError(ctx + ": sort requires Vec or IntArr");
            return "Void";
        }
        if (op == "call") {
            const std::string& fn = expr.get("fn").as_string();
            auto it = sigs_.find(fn);
            if (it == sigs_.end()) throw ValidationError(ctx + ": unknown fn '" + fn + "'");
            for (const auto& e : it->second.effects) {
                if (!allowed_eff.count(e)) throw ValidationError(ctx + ": missing effect '" + e + "' calling '" + fn + "'");
            }
            const auto& args = expr.get("args").as_array();
            if (args.size() != it->second.params.size()) throw ValidationError(ctx + ": arg count mismatch");
            for (size_t i = 0; i < args.size(); ++i) {
                if (check_expr(args[i], env, allowed_eff, in_loop, ctx + ".args") != it->second.params[i].second)
                    throw ValidationError(ctx + ": arg type mismatch");
            }
            return it->second.returns;
        }
        if (op == "print") {
            if (!allowed_eff.count("io")) throw ValidationError(ctx + ": 'print' requires 'io' effect");
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Str")
                throw ValidationError(ctx + ": print requires Str");
            return "Bool";
        }
        throw ValidationError(ctx + ": unsupported op '" + op + "'");
    }

public:
    explicit TypeChecker(const JsonValue& prog) : prog_(prog) {}

    void validate() {
        if (!prog_.is_object() || prog_.get("ailang_version").as_string() != "0.1")
            throw ValidationError("Invalid ailang_version");

        if (prog_.has("types") && prog_.get("types").is_object()) {
            for (const auto& [k, v] : prog_.get("types").as_object()) {
                aliases_[k] = canonical_type(v.as_string());
            }
        }
        if (prog_.has("structs") && prog_.get("structs").is_object()) {
            for (const auto& [name, sdef] : prog_.get("structs").as_object()) {
                StructDef sd;
                for (const auto& f : sdef.get("fields").as_array()) {
                    sd.fields.emplace_back(f.get("name").as_string(), resolve_type(f.get("type").as_string()));
                }
                structs_[name] = std::move(sd);
            }
        }
        if (prog_.has("enums") && prog_.get("enums").is_object()) {
            for (const auto& [name, edef] : prog_.get("enums").as_object()) {
                EnumDef ed;
                for (const auto& v : edef.get("variants").as_array()) {
                    EnumVariant ev;
                    ev.name = v.get("name").as_string();
                    for (const auto& vt : v.get("types").as_array()) {
                        ev.types.push_back(resolve_type(vt.as_string()));
                    }
                    ed.variants.push_back(std::move(ev));
                }
                enums_[name] = std::move(ed);
            }
        }
        for (const auto& [name, sd] : structs_) {
            for (const auto& f : sd.fields) {
                if (!is_valid_type(f.second)) throw ValidationError("Invalid field type in struct " + name + ": " + f.second);
            }
        }
        for (const auto& [name, ed] : enums_) {
            for (const auto& v : ed.variants) {
                for (const auto& vt : v.types) {
                    if (!is_valid_type(vt)) throw ValidationError("Invalid variant type in enum " + name + ": " + vt);
                }
            }
        }

        const auto& fns = prog_.get("functions").as_object();
        for (const auto& [name, def] : fns) {
            FnSig sig;
            if (def.has("params")) {
                for (const auto& p : def.get("params").as_array()) {
                    std::string pt = resolve_type(p.get("type").as_string());
                    if (!is_valid_type(pt) || pt == "Void") throw ValidationError("Invalid param type: " + pt);
                    sig.params.emplace_back(p.get("name").as_string(), pt);
                }
            }
            sig.returns = resolve_type(def.get("returns").as_string());
            if (!is_valid_type(sig.returns)) throw ValidationError("Invalid return type: " + sig.returns);
            if (def.has("effects")) {
                for (const auto& e : def.get("effects").as_array()) {
                    const auto& es = e.as_string();
                    if (!valid_effects_.count(es)) throw ValidationError("Invalid effect: " + es);
                    sig.effects.insert(es);
                }
            }
            sigs_[name] = std::move(sig);
        }
        for (const auto& [name, def] : fns) {
            const auto& sig = sigs_[name];
            cur_ret_type_ = sig.returns;
            std::map<std::string, std::string> env;
            for (const auto& p : sig.params) env[p.first] = p.second;
            if (def.has("pre")) {
                for (const auto& pr : def.get("pre").as_array())
                    if (check_expr(pr, env, {}, false, name + ".pre") != "Bool")
                        throw ValidationError(name + ".pre must be Bool");
            }
            std::string body_t = check_expr(def.get("body"), env, sig.effects, false, name + ".body");
            if (sig.returns != "Void" && body_t != sig.returns)
                throw ValidationError(name + ".body return type mismatch: expected " + sig.returns + ", got " + body_t);
            auto penv = env;
            penv["result"] = sig.returns;
            if (def.has("post")) {
                for (const auto& po : def.get("post").as_array())
                    if (check_expr(po, penv, {}, false, name + ".post") != "Bool")
                        throw ValidationError(name + ".post must be Bool");
            }
        }
        if (prog_.has("tests")) {
            for (const auto& tc : prog_.get("tests").as_array()) {
                const auto& sig = sigs_.at(tc.get("call").as_string());
                const auto& args = tc.get("args").as_array();
                if (args.size() != sig.params.size()) throw ValidationError("Test arg count mismatch");
                for (size_t i = 0; i < args.size(); ++i)
                    if (check_expr(args[i], {}, {}, false, "test.args") != sig.params[i].second)
                        throw ValidationError("Test arg type mismatch");
                if (check_expr(tc.get("expect"), {}, {}, false, "test.expect") != sig.returns)
                    throw ValidationError("Test expect type mismatch");
            }
        }
        if (prog_.has("props")) {
            for (const auto& pr : prog_.get("props").as_array()) {
                std::map<std::string, std::string> penv;
                for (const auto& p : pr.get("params").as_array()) {
                    std::string pt = resolve_type(p.get("type").as_string());
                    if (!is_valid_type(pt)) throw ValidationError("Invalid prop param type: " + pt);
                    penv[p.get("name").as_string()] = pt;
                }
                if (check_expr(pr.get("body"), penv, {}, false, "prop." + pr.get("name").as_string()) != "Bool")
                    throw ValidationError("prop body must return Bool");
            }
        }
    }
};

} // namespace ailang
