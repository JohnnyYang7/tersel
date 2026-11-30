#pragma once
// AILang v0.4: Static Type and Effect Checker

#include "ast.hpp"
#include <set>

namespace ailang {

struct FnSig {
    std::vector<std::pair<std::string, std::string>> params;
    std::string returns;
    std::set<std::string> effects;
};

class TypeChecker {
    const JsonValue& prog_;
    std::map<std::string, FnSig> sigs_;
    const std::set<std::string> valid_types_   = {"Int", "Float", "Str", "Bool", "Void", "IntArr", "StrBuf"};
    const std::set<std::string> valid_effects_ = {"io"};

    static bool is_numeric(const std::string& t) { return t == "Int" || t == "Float"; }
    static bool is_formattable(const std::string& t) {
        return t == "Int" || t == "Float" || t == "Str" || t == "Bool";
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
                if (at != "Int") throw ValidationError(ctx + ": zero-padded format requires Int arg");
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
            const std::string t = canonical_type(expr.get("type").as_string());
            if (!valid_types_.count(t) || !expr.has("value")) throw ValidationError(ctx + ": invalid lit");
            const auto& v = expr.get("value");
            if (t == "Int" && !v.is_int()) throw ValidationError(ctx + ": expected Int literal");
            if (t == "Float" && !(v.is_double() || v.is_int())) throw ValidationError(ctx + ": expected Float literal");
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
        if (op == "add" || op == "sub" || op == "mul" || op == "div" || op == "pow" || op == "min" || op == "max") {
            auto lt = check_expr(expr.get("left"), env, allowed_eff, in_loop, ctx + ".left");
            auto rt = check_expr(expr.get("right"), env, allowed_eff, in_loop, ctx + ".right");
            if (!is_numeric(lt) || lt != rt) throw ValidationError(ctx + ": '" + op + "' type mismatch");
            return lt;
        }
        if (op == "mod" || op == "bit_and" || op == "bit_or" || op == "bit_xor" || op == "shl" || op == "shr") {
            auto lt = check_expr(expr.get("left"), env, allowed_eff, in_loop, ctx + ".left");
            auto rt = check_expr(expr.get("right"), env, allowed_eff, in_loop, ctx + ".right");
            if (lt != "Int" || rt != "Int") throw ValidationError(ctx + ": '" + op + "' requires Int");
            return "Int";
        }
        if (op == "bit_not") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Int")
                throw ValidationError(ctx + ": 'bit_not' requires Int");
            return "Int";
        }
        if (op == "abs") {
            auto at = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (!is_numeric(at)) throw ValidationError(ctx + ": 'abs' requires numeric");
            return at;
        }
        if (op == "sqrt") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Float")
                throw ValidationError(ctx + ": 'sqrt' requires Float");
            return "Float";
        }
        if (op == "to_float") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Int") throw ValidationError(ctx + ": to_float requires Int");
            return "Float";
        }
        if (op == "to_int") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Float") throw ValidationError(ctx + ": to_int requires Float");
            return "Int";
        }
        if (op == "str_concat") {
            for (const auto& a : expr.get("args").as_array()) {
                if (check_expr(a, env, allowed_eff, in_loop, ctx + ".args") != "Str") throw ValidationError(ctx + ": str_concat requires Str");
            }
            return "Str";
        }
        if (op == "len") {
            auto at = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (at != "Str" && at != "IntArr" && at != "StrBuf")
                throw ValidationError(ctx + ": 'len' requires Str, IntArr, or StrBuf");
            return "Int";
        }
        if (op == "str_len") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Str") throw ValidationError(ctx + ": str_len requires Str");
            return "Int";
        }
        if (op == "str_upper" || op == "str_lower") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Str") throw ValidationError(ctx + ": requires Str");
            return "Str";
        }
        if (op == "str_slice") {
            if (check_expr(expr.get("str"), env, allowed_eff, in_loop, ctx + ".str") != "Str" ||
                check_expr(expr.get("start"), env, allowed_eff, in_loop, ctx + ".start") != "Int" ||
                check_expr(expr.get("end"), env, allowed_eff, in_loop, ctx + ".end") != "Int")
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
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Int") throw ValidationError(ctx + ": int_to_str requires Int");
            return "Str";
        }
        if (op == "float_to_str") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Float") throw ValidationError(ctx + ": float_to_str requires Float");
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
            if (!is_numeric(lt) || lt != rt) throw ValidationError(ctx + ": '" + op + "' type mismatch");
            return "Bool";
        }
        if (op == "and" || op == "or") {
            if (check_expr(expr.get("left"), env, allowed_eff, in_loop, ctx + ".left") != "Bool" ||
                check_expr(expr.get("right"), env, allowed_eff, in_loop, ctx + ".right") != "Bool")
                throw ValidationError(ctx + ": '" + op + "' requires Bool");
            return "Bool";
        }
        if (op == "not") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Bool") throw ValidationError(ctx + ": 'not' requires Bool");
            return "Bool";
        }
        if (op == "if") {
            if (check_expr(expr.get("cond"), env, allowed_eff, in_loop, ctx + ".cond") != "Bool") throw ValidationError(ctx + ": if cond must be Bool");
            auto tt = check_expr(expr.get("then"), env, allowed_eff, in_loop, ctx + ".then");
            auto et = check_expr(expr.get("else"), env, allowed_eff, in_loop, ctx + ".else");
            if (tt != et) throw ValidationError(ctx + ": if branches mismatch");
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
                if (vt != "Int") throw ValidationError(ctx + ": " + kind + " requires Int");
            } else if (!is_numeric(vt)) {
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
            if (check_expr(expr.get("start"), env, allowed_eff, in_loop, ctx + ".start") != "Int" ||
                check_expr(expr.get("end"), env, allowed_eff, in_loop, ctx + ".end") != "Int")
                throw ValidationError(ctx + ": " + op + " start/end must be Int");
            if (op == "forr" && check_expr(expr.get("step"), env, allowed_eff, in_loop, ctx + ".step") != "Int")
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
            if (check_expr(expr.get("size"), env, allowed_eff, in_loop, ctx + ".size") != "Int" ||
                check_expr(expr.get("init"), env, allowed_eff, in_loop, ctx + ".init") != "Int")
                throw ValidationError(ctx + ": arr_new requires (Int, Int)");
            return "IntArr";
        }
        if (op == "arr_get") {
            if (check_expr(expr.get("arr"), env, allowed_eff, in_loop, ctx + ".arr") != "IntArr" ||
                check_expr(expr.get("idx"), env, allowed_eff, in_loop, ctx + ".idx") != "Int")
                throw ValidationError(ctx + ": arr_get requires (IntArr, Int)");
            return "Int";
        }
        if (op == "arr_set") {
            if (check_expr(expr.get("arr"), env, allowed_eff, in_loop, ctx + ".arr") != "IntArr" ||
                check_expr(expr.get("idx"), env, allowed_eff, in_loop, ctx + ".idx") != "Int" ||
                check_expr(expr.get("val"), env, allowed_eff, in_loop, ctx + ".val") != "Int")
                throw ValidationError(ctx + ": arr_set requires (IntArr, Int, Int)");
            return "Bool";
        }
        if (op == "arr_len") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "IntArr")
                throw ValidationError(ctx + ": arr_len requires IntArr");
            return "Int";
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
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Str") throw ValidationError(ctx + ": print requires Str");
            return "Bool";
        }
        throw ValidationError(ctx + ": unsupported op '" + op + "'");
    }

public:
    explicit TypeChecker(const JsonValue& prog) : prog_(prog) {}

    void validate() {
        if (!prog_.is_object() || prog_.get("ailang_version").as_string() != "0.1")
            throw ValidationError("Invalid ailang_version");
        const auto& fns = prog_.get("functions").as_object();
        for (const auto& [name, def] : fns) {
            FnSig sig;
            if (def.has("params")) {
                for (const auto& p : def.get("params").as_array()) {
                    std::string pt = canonical_type(p.get("type").as_string());
                    if (!valid_types_.count(pt) || pt == "Void") throw ValidationError("Invalid param type: " + pt);
                    sig.params.emplace_back(p.get("name").as_string(), pt);
                }
            }
            sig.returns = canonical_type(def.get("returns").as_string());
            if (!valid_types_.count(sig.returns)) throw ValidationError("Invalid return type: " + sig.returns);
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
            std::map<std::string, std::string> env;
            for (const auto& p : sig.params) env[p.first] = p.second;
            if (def.has("pre")) {
                for (const auto& pr : def.get("pre").as_array())
                    if (check_expr(pr, env, {}, false, name + ".pre") != "Bool") throw ValidationError(name + ".pre must be Bool");
            }
            std::string body_t = check_expr(def.get("body"), env, sig.effects, false, name + ".body");
            if (sig.returns != "Void" && body_t != sig.returns)
                throw ValidationError(name + ".body return type mismatch");
            auto penv = env;
            penv["result"] = sig.returns;
            if (def.has("post")) {
                for (const auto& po : def.get("post").as_array())
                    if (check_expr(po, penv, {}, false, name + ".post") != "Bool") throw ValidationError(name + ".post must be Bool");
            }
        }
        if (prog_.has("tests")) {
            for (const auto& tc : prog_.get("tests").as_array()) {
                const auto& sig = sigs_.at(tc.get("call").as_string());
                const auto& args = tc.get("args").as_array();
                if (args.size() != sig.params.size()) throw ValidationError("Test arg count mismatch");
                for (size_t i = 0; i < args.size(); ++i)
                    if (check_expr(args[i], {}, {}, false, "test.args") != sig.params[i].second) throw ValidationError("Test arg type mismatch");
                if (check_expr(tc.get("expect"), {}, {}, false, "test.expect") != sig.returns) throw ValidationError("Test expect type mismatch");
            }
        }
    }
};

} // namespace ailang
