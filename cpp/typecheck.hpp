#pragma once
// Tersel v0.5–v0.7: Static Type, Effect (io/fs/mut/ffi), FFI, and Match Exhaustiveness Checker

#include "ast.hpp"
#include <set>

namespace ailang {

struct FnSig {
    std::vector<std::pair<std::string, std::string>> params;
    std::string returns;
    std::set<std::string> effects;
    bool is_extern = false;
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
    mutable std::map<std::string, bool> returns_fresh_;
    std::map<std::string, std::string> aliases_;
    std::map<std::string, StructDef> structs_;
    std::map<std::string, EnumDef> enums_;
    std::string cur_ret_type_;
    bool in_defer_ = false;  // checking the expression of a defer
    std::set<std::string> local_owned_;

    const std::set<std::string> prim_types_ = {
        "i8", "i16", "i32", "Int", "u8", "u16", "u32", "u64",
        "f32", "Float", "Str", "Bool", "Void", "StrBuf", "Bytes", "StrView", "IntArr"
    };
    const std::set<std::string> valid_effects_ = {"io", "fs", "mut", "ffi"};

    bool type_may_contain_ref(const std::string& t) const {
        if (is_ref_container_type(t)) return true;
        if (structs_.count(t) || enums_.count(t)) return true;
        return is_compound_of(t, "Tuple") || is_compound_of(t, "Opt") ||
               is_compound_of(t, "Res") || is_compound_of(t, "Slice");
    }

    static bool is_reserved_extern_name(const std::string& name) {
        if (name == "main" || name == "abs" || name == "div") return true;
        static const char* prefixes[] = {"fn_", "ail_", "v_", "st_", "en_", "__"};
        for (const char* p : prefixes) {
            if (name.rfind(p, 0) == 0) return true;
        }
        return false;
    }

    // Whitelist check: true only when expr provably yields a freshly allocated local container
    // (or a variable bound exclusively to one). Everything else (params, struct fields,
    // nested container elements, reassigned aliases) is treated as non-local. A call counts when the
    // function always returns a container it allocated itself.
    bool is_fresh_local_container(const JsonValue& expr, const std::set<std::string>& locals) const {
        if (!expr.is_object() || !expr.has("op")) return false;
        const std::string& op = expr.get("op").as_string();
        if (op == "arr_new" || op == "vec_new" || op == "vec_lit" || op == "arr_fixed" ||
            op == "sbuf" || op == "map_new" || op == "set_new" || op == "bytes_new" ||
            op == "pack" || op == "scan_lines" || op == "fields" || op == "split" || op == "keys") {
            return true;
        }
        if (op == "var") return locals.count(expr.get("name").as_string()) > 0;
        if (op == "call") return returns_fresh(expr.get("fn").as_string());
        if (op == "if") {
            return is_fresh_local_container(expr.get("then"), locals) &&
                   is_fresh_local_container(expr.get("else"), locals);
        }
        if (op == "let") {
            auto nl = locals;
            const std::string& nm = expr.get("name").as_string();
            if (is_fresh_local_container(expr.get("value"), locals) && only_fresh_sets(expr.get("in"), nm)) nl.insert(nm);
            else nl.erase(nm);
            return is_fresh_local_container(expr.get("in"), nl);
        }
        if (op == "seq") {
            const auto& steps = expr.get("steps").as_array();
            return !steps.empty() && is_fresh_local_container(steps.back(), locals);
        }
        if (op == "defer_scope") return is_fresh_local_container(expr.get("body"), locals);
        return false;
    }

    // Does every (= name value) inside expr assign a container that is fresh on its own?
    bool only_fresh_sets(const JsonValue& expr, const std::string& name) const {
        if (expr.is_array()) {
            for (const auto& x : expr.as_array())
                if (!only_fresh_sets(x, name)) return false;
            return true;
        }
        if (!expr.is_object()) return true;
        if (expr.has("op") && expr.get("op").is_string() && expr.get("op").as_string() == "set" &&
            expr.get("name").as_string() == name && !is_fresh_local_container(expr.get("value"), {name}))
            return false;
        for (const auto& [_, v] : expr.as_object())
            if (!only_fresh_sets(v, name)) return false;
        return true;
    }

    // Functions whose result is always a container allocated by the call (never a parameter or part of one).
    bool returns_fresh(const std::string& fn) const {
        auto it = returns_fresh_.find(fn);
        if (it != returns_fresh_.end()) return it->second;
        const auto& fns = prog_.get("functions").as_object();
        auto def = fns.find(fn);
        if (def == fns.end()) return false;
        returns_fresh_[fn] = false;  // recursion: assume not fresh
        const bool fresh = is_fresh_local_container(def->second.get("body"), {});
        returns_fresh_[fn] = fresh;
        return fresh;
    }

    // Before a loop body: variables that the body may rebind to a non-fresh container stop being local.
    void drop_rebound_locals(const JsonValue& body) {
        std::set<std::string> reassigned;
        collect_set_vars(body, reassigned);
        for (const auto& rv : reassigned)
            if (!only_fresh_sets(body, rv)) local_owned_.erase(rv);
    }

    void collect_set_vars(const JsonValue& expr, std::set<std::string>& out) const {
        if (expr.is_array()) {
            for (const auto& x : expr.as_array()) collect_set_vars(x, out);
            return;
        }
        if (!expr.is_object()) return;
        if (expr.has("op") && expr.get("op").as_string() == "set" && expr.has("name")) {
            out.insert(expr.get("name").as_string());
        }
        for (const auto& [_, v] : expr.as_object()) collect_set_vars(v, out);
    }

    // ---- Ownership of nested containers (v0.8.3) ----
    // (vec_push (at g i) x) needs no !(mut) when g and everything ever stored in g were allocated by this
    // function. For each `let` of a function the analysis below decides, over the whole body:
    //   fresh: the variable only ever holds containers allocated here
    //   deep:  the elements it holds are allocated here too
    // Both start as true and are dropped until nothing changes. It is used only for containers whose
    // elements are containers of plain values, so the elements themselves can hold no foreign container.
    struct Sym { bool fresh = true, deep = true; };
    using SymEnv = std::map<std::string, const JsonValue*>;  // name -> its `let` node, or null
    mutable std::map<const JsonValue*, Sym> syms_;
    mutable size_t sym_drops_ = 0;
    mutable std::map<std::string, bool> returns_deep_;
    std::map<std::string, const JsonValue*> cur_syms_;
    std::set<std::string> nested_vars_;  // variables whose type is nested_container()

    bool holds_ref(const std::string& t, int depth = 0) const {
        if (depth > 16 || is_ref_container_type(t)) return true;
        if (auto s = structs_.find(t); s != structs_.end()) {
            for (const auto& f : s->second.fields) if (holds_ref(f.second, depth + 1)) return true;
            return false;
        }
        if (auto e = enums_.find(t); e != enums_.end()) {
            for (const auto& v : e->second.variants)
                for (const auto& vt : v.types) if (holds_ref(vt, depth + 1)) return true;
            return false;
        }
        for (const auto& a : compound_args(t)) if (holds_ref(a, depth + 1)) return true;
        return false;
    }

    // Vec, Arr or Map of containers of plain values
    bool nested_container(const std::string& t) const {
        const auto a = compound_args(t);
        std::string et;
        if ((is_compound_of(t, "Vec") || is_compound_of(t, "Arr")) && !a.empty()) et = a[0];
        else if (is_compound_of(t, "Map") && a.size() == 2) et = a[1];
        if (et.empty() || !is_ref_container_type(et)) return false;
        for (const auto& x : compound_args(et)) if (holds_ref(x)) return false;
        return true;
    }

    static const JsonValue* sym_of(const JsonValue& var, const SymEnv& env) {
        auto it = env.find(var.get("name").as_string());
        return it == env.end() ? nullptr : it->second;
    }

    static SymEnv with_sym(SymEnv env, const std::string& name, const JsonValue* node) {
        env[name] = node;
        return env;
    }

    bool sym_fresh(const JsonValue& e, const SymEnv& env) const {
        if (!e.is_object() || !e.has("op")) return false;
        const std::string& op = e.get("op").as_string();
        if (op == "var") { const auto* s = sym_of(e, env); return s && syms_[s].fresh; }
        if (op == "if") return sym_fresh(e.get("then"), env) && sym_fresh(e.get("else"), env);
        if (op == "let") return sym_fresh(e.get("in"), with_sym(env, e.get("name").as_string(), &e));
        if (op == "seq") return !e.get("steps").as_array().empty() && sym_fresh(e.get("steps").as_array().back(), env);
        if (op == "defer_scope") return sym_fresh(e.get("body"), env);
        return is_fresh_local_container(e, {});  // constructors and calls
    }

    bool sym_deep(const JsonValue& e, const SymEnv& env) const {
        if (!e.is_object() || !e.has("op")) return false;
        const std::string& op = e.get("op").as_string();
        if (op == "var") { const auto* s = sym_of(e, env); return s && syms_[s].deep; }
        if (op == "if") return sym_deep(e.get("then"), env) && sym_deep(e.get("else"), env);
        if (op == "let") return sym_deep(e.get("in"), with_sym(env, e.get("name").as_string(), &e));
        if (op == "seq") return !e.get("steps").as_array().empty() && sym_deep(e.get("steps").as_array().back(), env);
        if (op == "defer_scope") return sym_deep(e.get("body"), env);
        if (op == "vec_lit" || op == "arr_fixed") {
            for (const auto& x : e.get("items").as_array()) if (!sym_fresh(x, env)) return false;
            return true;
        }
        if (op == "vec_new") return sym_fresh(e.get("init"), env);
        if (op == "map_new") return true;
        if (op == "call") return returns_deep(e.get("fn").as_string());
        return false;
    }

    // Variables that the value of e may be
    void sym_tails(const JsonValue& e, const SymEnv& env, std::vector<const JsonValue*>& out) const {
        if (!e.is_object() || !e.has("op")) return;
        const std::string& op = e.get("op").as_string();
        if (op == "var") { if (const auto* s = sym_of(e, env)) out.push_back(s); }
        else if (op == "if") { sym_tails(e.get("then"), env, out); sym_tails(e.get("else"), env, out); }
        else if (op == "let") sym_tails(e.get("in"), with_sym(env, e.get("name").as_string(), &e), out);
        else if (op == "seq") { if (!e.get("steps").as_array().empty()) sym_tails(e.get("steps").as_array().back(), env, out); }
        else if (op == "defer_scope") sym_tails(e.get("body"), env, out);
        else if (op == "match") for (const auto& arm : e.get("arms").as_array()) sym_tails(arm.get("body"), arm_env(arm, env), out);
    }

    static SymEnv arm_env(const JsonValue& arm, SymEnv env) {
        const auto& pat = arm.get("pat");
        if (pat.get("kind").as_string() == "var") env[pat.get("name").as_string()] = nullptr;
        if (pat.has("binds")) for (const auto& b : pat.get("binds").as_array()) env[b.as_string()] = nullptr;
        return env;
    }

    void sym_drop(bool& flag) const { if (flag) { flag = false; ++sym_drops_; } }

    // `s` takes the value of `value`: the variables it may be become aliases of s
    void sym_assign(const JsonValue* s, const JsonValue& value, const SymEnv& env) const {
        Sym& y = syms_[s];
        if (!sym_fresh(value, env)) sym_drop(y.fresh);
        if (!sym_deep(value, env)) sym_drop(y.deep);
        std::vector<const JsonValue*> from;
        sym_tails(value, env, from);
        for (const auto* a : from) if (!y.deep) sym_drop(syms_[a].deep);
    }

    void sym_walk(const JsonValue& e, const SymEnv& env) const {
        if (e.is_array()) { for (const auto& x : e.as_array()) sym_walk(x, env); return; }
        if (!e.is_object()) return;
        const std::string op = e.has("op") && e.get("op").is_string() ? e.get("op").as_string() : "";
        auto drop_deep = [&](const JsonValue& target) {
            std::vector<const JsonValue*> t;
            sym_tails(target, env, t);
            for (const auto* a : t) sym_drop(syms_[a].deep);
        };
        if (op == "let") {
            sym_walk(e.get("value"), env);
            sym_assign(&e, e.get("value"), env);
            sym_walk(e.get("in"), with_sym(env, e.get("name").as_string(), &e));
            return;
        }
        if (op == "match") {
            sym_walk(e.get("target"), env);
            for (const auto& arm : e.get("arms").as_array()) {
                if (arm.get("pat").get("kind").as_string() == "var") drop_deep(e.get("target"));
                sym_walk(arm, arm_env(arm, env));
            }
            return;
        }
        if (op == "set") {
            if (const auto* s = sym_of(e, env)) sym_assign(s, e.get("value"), env);
        } else if (op == "vec_push" || op == "heap_push" || op == "arr_set" || op == "map_put") {
            if (!sym_fresh(e.get("val"), env)) drop_deep(e.get(op == "arr_set" ? "arr" : op == "map_put" ? "map" : "vec"));
        } else if (op == "call") {
            // A !(mut) function may store one argument inside another
            auto sig = sigs_.find(e.get("fn").as_string());
            if (sig != sigs_.end() && sig->second.effects.count("mut")) {
                const auto& args = e.get("args").as_array();
                const auto& ps = sig->second.params;
                for (size_t i = 0; i < args.size() && i < ps.size(); ++i)
                    for (size_t j = 0; j < args.size() && j < ps.size(); ++j)
                        if (i != j && holds_ref(ps[j].second) &&
                            !(sym_fresh(args[j], env) && (!nested_container(ps[j].second) || sym_deep(args[j], env))))
                            drop_deep(args[i]);
            }
        }
        for (const auto& [_, v] : e.as_object()) sym_walk(v, env);
    }

    void analyze_ownership(const JsonValue& body) const {
        for (size_t before = sym_drops_ + 1; before != sym_drops_;) {
            before = sym_drops_;
            sym_walk(body, {});
        }
    }

    // Functions whose result holds only containers allocated by the call
    bool returns_deep(const std::string& fn) const {
        auto it = returns_deep_.find(fn);
        if (it != returns_deep_.end()) return it->second;
        const auto& fns = prog_.get("functions").as_object();
        auto def = fns.find(fn);
        if (def == fns.end()) return false;
        returns_deep_[fn] = false;  // recursion: assume not
        const JsonValue& body = def->second.get("body");
        analyze_ownership(body);
        const bool deep = sym_deep(body, {});
        returns_deep_[fn] = deep;
        return deep;
    }

    bool is_deep_var(const JsonValue& e) const {
        if (!e.is_object() || !e.has("op") || e.get("op").as_string() != "var") return false;
        const std::string& n = e.get("name").as_string();
        auto it = cur_syms_.find(n);
        return local_owned_.count(n) && nested_vars_.count(n) && it != cur_syms_.end() && syms_[it->second].deep;
    }

    // A !(mut) function may change the elements of this argument, so they must be local as well
    bool is_deep_arg(const JsonValue& e) const {
        if (e.has("op") && e.get("op").as_string() == "var") return is_deep_var(e);
        SymEnv env;
        for (const auto& [n, node] : cur_syms_) if (local_owned_.count(n)) env[n] = node;
        return sym_deep(e, env);
    }

    // An element of a container that is_deep_var
    bool is_owned_element(const JsonValue& e) const {
        if (!e.is_object() || !e.has("op")) return false;
        const std::string& op = e.get("op").as_string();
        return (op == "arr_get" && is_deep_var(e.get("arr"))) || (op == "vec_pop" && is_deep_var(e.get("arg")));
    }

    bool is_owned(const JsonValue& e) const { return is_fresh_local_container(e, local_owned_) || is_owned_element(e); }

    void bind_owned(const std::string& name, bool owned, const JsonValue* node = nullptr, const std::string& type = "") {
        if (owned) local_owned_.insert(name); else local_owned_.erase(name);
        if (node) cur_syms_[name] = node; else cur_syms_.erase(name);
        if (nested_container(type)) nested_vars_.insert(name); else nested_vars_.erase(name);
    }

    void require_mut_if_nonlocal(const JsonValue& target, const std::set<std::string>& allowed_eff,
                                 const std::string& op, const std::string& ctx) const {
        if (!is_owned(target) && !allowed_eff.count("mut")) {
            throw ValidationError(ctx + ": '" + op + "' on non-local container requires 'mut' effect");
        }
    }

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

    // v0.8: see is_ordered_type() in ast.hpp
    bool is_ordered(const std::string& t) const {
        return is_ordered_type(t, [this](const std::string& n, std::vector<std::string>& out) {
            if (auto s = structs_.find(n); s != structs_.end()) {
                for (const auto& f : s->second.fields) out.push_back(f.second);
                return true;
            }
            if (auto e = enums_.find(n); e != enums_.end()) {
                for (const auto& v : e->second.variants) out.insert(out.end(), v.types.begin(), v.types.end());
                return true;
            }
            return false;
        });
    }

    void require_ordered(const std::string& t, const std::string& what) const {
        if (!is_ordered(t))
            throw ValidationError(what + " needs an ordered type (numbers, str, bool, or a Tuple/Opt/struct/enum of those), got " +
                                  short_type_name(t));
    }

    // void is not a value, so no container, tuple, Opt or Res can hold it
    static bool holds_void(const std::string& t) {
        for (const auto& a : compound_args(t)) if (a == "Void" || holds_void(a)) return true;
        return false;
    }

    bool is_valid_type(const std::string& t) const {
        if (holds_void(t)) return false;
        if (prim_types_.count(t) || structs_.count(t) || enums_.count(t)) return true;
        auto args = compound_args(t);
        if (is_compound_of(t, "Vec") && args.size() == 1) return is_valid_type(args[0]);
        if (is_compound_of(t, "Slice") && args.size() == 1) return is_valid_type(args[0]);
        if (is_compound_of(t, "Set") && args.size() == 1) {
            if (!is_valid_type(args[0])) return false;
            require_ordered(args[0], "Set element");
            return true;
        }
        if (is_compound_of(t, "Opt") && args.size() == 1) return is_valid_type(args[0]);
        if (is_compound_of(t, "Map") && args.size() == 2) {
            if (!is_valid_type(args[0]) || !is_valid_type(args[1])) return false;
            require_ordered(args[0], "Map key");
            return true;
        }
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
        std::string t = check_op(expr, env, allowed_eff, in_loop, ctx);
        if (holds_void(t)) throw ValidationError(ctx + ": a void expression cannot be part of a value of type " + t);
        return t;
    }

    std::string check_op(const JsonValue& expr, const std::map<std::string, std::string>& env,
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
            if (it == env.end()) throw ValidationError(ctx + ": undefined var '" + name + "'" + (name == "none" ? " (write (none T), with the element type)" : ""));
            return it->second;
        }
        if (op == "let") {
            const std::string& name = expr.get("name").as_string();
            std::string vt = check_expr(expr.get("value"), env, allowed_eff, in_loop, ctx + ".value");
            if (vt == "Void") throw ValidationError(ctx + ": cannot bind Void to '" + name + "'");
            auto nenv = env;
            nenv[name] = vt;
            auto saved_locals = local_owned_;
            auto saved_syms = cur_syms_;
            auto saved_nested = nested_vars_;
            bind_owned(name, is_owned(expr.get("value")), &expr, vt);
            std::string res = check_expr(expr.get("in"), nenv, allowed_eff, in_loop, ctx + ".in");
            local_owned_ = std::move(saved_locals);
            cur_syms_ = std::move(saved_syms);
            nested_vars_ = std::move(saved_nested);
            return res;
        }
        if (op == "defer_scope") {
            const bool outer_defer = in_defer_;
            in_defer_ = true;
            check_expr(expr.get("defer"), env, allowed_eff, false, ctx + ".defer");
            in_defer_ = outer_defer;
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
            require_mut_if_nonlocal(expr.get("sb"), allowed_eff, op, ctx);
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
            require_mut_if_nonlocal(expr.get("sb"), allowed_eff, op, ctx);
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
            if (lt != rt) throw ValidationError(ctx + ": '" + op + "' type mismatch");
            require_ordered(lt, ctx + ": '" + op + "'");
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
            if (tt != et) throw ValidationError(ctx + ": if branches mismatch: " + tt + " vs " + et +
                    (tt == "Void" || et == "Void" ? " (statements are void: leave out the (_ ...) of a cond, or use when)" : ""));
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
            if (!is_owned(expr.get("value"))) {
                local_owned_.erase(name);
            }
            return "Void";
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
            drop_rebound_locals(expr.get("body"));
            check_expr(expr.get("body"), env, allowed_eff, true, ctx + ".body");
            return "Void";
        }
        if (op == "for" || op == "forr") {
            if (!is_int_type(check_expr(expr.get("start"), env, allowed_eff, in_loop, ctx + ".start")) ||
                !is_int_type(check_expr(expr.get("end"), env, allowed_eff, in_loop, ctx + ".end")))
                throw ValidationError(ctx + ": " + op + " start/end must be Int");
            if (op == "forr" && !is_int_type(check_expr(expr.get("step"), env, allowed_eff, in_loop, ctx + ".step")))
                throw ValidationError(ctx + ": forr step must be Int");
            auto nenv = env;
            const std::string& lvar = expr.get("var").as_string();
            nenv[lvar] = "Int";
            drop_rebound_locals(expr.get("body"));
            auto saved_locals = local_owned_;
            local_owned_.erase(lvar);
            check_expr(expr.get("body"), nenv, allowed_eff, true, ctx + ".body");
            local_owned_ = std::move(saved_locals);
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
        if (op == "vec_push" || op == "heap_push") {
            std::string vt = check_expr(expr.get("vec"), env, allowed_eff, in_loop, ctx + ".vec");
            if (!is_compound_of(vt, "Vec")) throw ValidationError(ctx + ": " + op + " requires Vec");
            std::string et = compound_args(vt)[0];
            if (check_expr(expr.get("val"), env, allowed_eff, in_loop, ctx + ".val") != et)
                throw ValidationError(ctx + ": " + op + " val type mismatch");
            if (op == "heap_push") require_ordered(et, ctx + ": heap_push");
            require_mut_if_nonlocal(expr.get("vec"), allowed_eff, op, ctx);
            return "Void";
        }
        if (op == "vec_pop" || op == "heap_pop") {
            std::string vt = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (!is_compound_of(vt, "Vec")) throw ValidationError(ctx + ": " + op + " requires Vec");
            if (op == "heap_pop") require_ordered(compound_args(vt)[0], ctx + ": heap_pop");
            require_mut_if_nonlocal(expr.get("arg"), allowed_eff, op, ctx);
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
            require_mut_if_nonlocal(expr.get("arr"), allowed_eff, "put", ctx);
            if (at == "IntArr" && vt == "Int") return "Void";
            if ((is_compound_of(at, "Vec") || is_compound_of(at, "Arr")) && vt == compound_args(at)[0]) return "Void";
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
            if (et.empty() || st == "Str" || st == "Bytes" || st == "StrView" || is_compound_of(st, "Slice"))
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
            if (in_defer_) throw ValidationError(ctx + ": '?' cannot leave the function from a defer");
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
                auto saved_locals = local_owned_;
                auto saved_syms = cur_syms_;
                auto saved_nested = nested_vars_;
                bool has_guard = arm.has("guard");

                if (pkind == "_") {
                    if (!has_guard) has_wildcard = true;
                } else if (pkind == "var") {
                    const std::string& bname = pat.get("name").as_string();
                    nenv[bname] = tt;
                    bind_owned(bname, is_fresh_local_container(expr.get("target"), saved_locals));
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
                        const auto& tg = expr.get("target");
                        bind_owned(binds[0].as_string(), tg.get("op").as_string() == "map_get" && is_deep_var(tg.get("map")));
                        if (!has_guard) covered_some = true;
                    } else if (cname == "ok" || cname == "err") {
                        if (!is_compound_of(tt, "Res") || binds.size() != 1)
                            throw ValidationError(ctx + ": invalid '" + cname + "' pattern");
                        auto ra = compound_args(tt);
                        nenv[binds[0].as_string()] = (cname == "ok") ? ra[0] : ra[1];
                        bind_owned(binds[0].as_string(), false);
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
                                for (size_t b = 0; b < binds.size(); ++b) {
                                    nenv[binds[b].as_string()] = v.types[b];
                                    bind_owned(binds[b].as_string(), false);
                                }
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
                local_owned_ = std::move(saved_locals);
                cur_syms_ = std::move(saved_syms);
                nested_vars_ = std::move(saved_nested);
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
            const std::string mt = "(Map " + kt + " " + vt + ")";
            if (!is_valid_type(mt)) throw ValidationError(ctx + ": invalid map types");
            return mt;
        }
        if (op == "map_get" || op == "map_has" || op == "map_del") {
            std::string mt = check_expr(expr.get("map"), env, allowed_eff, in_loop, ctx + ".map");
            if (!is_compound_of(mt, "Map")) throw ValidationError(ctx + ": requires Map");
            auto ma = compound_args(mt);
            if (check_expr(expr.get("key"), env, allowed_eff, in_loop, ctx + ".key") != ma[0])
                throw ValidationError(ctx + ": map key type mismatch");
            if (op == "map_del") require_mut_if_nonlocal(expr.get("map"), allowed_eff, op, ctx);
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
            require_mut_if_nonlocal(expr.get("map"), allowed_eff, op, ctx);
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
            require_mut_if_nonlocal(expr.get("map"), allowed_eff, op, ctx);
            return "Void";
        }
        if (op == "set_new") {
            std::string et = resolve_type(expr.get("elem_type").as_string());
            const std::string st = "(Set " + et + ")";
            if (!is_valid_type(st)) throw ValidationError(ctx + ": invalid set type");
            return st;
        }
        if (op == "set_add" || op == "set_has" || op == "set_del") {
            std::string st = check_expr(expr.get("set"), env, allowed_eff, in_loop, ctx + ".set");
            if (!is_compound_of(st, "Set")) throw ValidationError(ctx + ": requires Set");
            if (check_expr(expr.get("val"), env, allowed_eff, in_loop, ctx + ".val") != compound_args(st)[0])
                throw ValidationError(ctx + ": set element type mismatch");
            if (op == "set_add" || op == "set_del") require_mut_if_nonlocal(expr.get("set"), allowed_eff, op, ctx);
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
            require_mut_if_nonlocal(expr.get("a"), allowed_eff, op, ctx);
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
            if (at != "IntArr" && !is_ordered(compound_args(at)[0]))
                require_ordered(compound_args(at)[0], ctx + ": sort (use sort_by with a key)");
            require_mut_if_nonlocal(expr.get("arg"), allowed_eff, op, ctx);
            return "Void";
        }
        if (op == "sort_by") {
            std::string vt = check_expr(expr.get("vec"), env, allowed_eff, in_loop, ctx + ".vec");
            if (!is_compound_of(vt, "Vec") && vt != "IntArr")
                throw ValidationError(ctx + ": sort_by requires Vec or IntArr");
            require_mut_if_nonlocal(expr.get("vec"), allowed_eff, op, ctx);
            // The key must be pure: no effects, and no container counts as local inside it
            auto nenv = env;
            nenv[expr.get("var").as_string()] = container_elem_type(vt);
            auto saved_locals = local_owned_;
            local_owned_.clear();
            std::string kt = check_expr(expr.get("key"), nenv, {}, false, ctx + ".key");
            local_owned_ = std::move(saved_locals);
            require_ordered(kt, ctx + ": sort_by key");
            return "Void";
        }
        if (op == "keys") {
            std::string at = check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg");
            if (!is_compound_of(at, "Map") && !is_compound_of(at, "Set"))
                throw ValidationError(ctx + ": keys requires Map or Set");
            return "(Vec " + compound_args(at)[0] + ")";
        }
        if (op == "parse_int") {
            if (check_expr(expr.get("arg"), env, allowed_eff, in_loop, ctx + ".arg") != "Str")
                throw ValidationError(ctx + ": parse_int requires Str");
            return "(Opt Int)";
        }
        if (op == "call") {
            const std::string& fn = expr.get("fn").as_string();
            auto it = sigs_.find(fn);
            if (it == sigs_.end())
                throw ValidationError(ctx + ": unknown fn '" + fn + "'" +
                                      (fn == "val" || fn == "var" ? " (a binding stands directly in a body; in an `if` branch write (do ...))" : ""));
            const auto& args = expr.get("args").as_array();
            if (args.size() != it->second.params.size()) throw ValidationError(ctx + ": arg count mismatch");
            for (size_t i = 0; i < args.size(); ++i) {
                if (check_expr(args[i], env, allowed_eff, in_loop, ctx + ".args") != it->second.params[i].second)
                    throw ValidationError(ctx + ": arg type mismatch");
            }
            for (const auto& e : it->second.effects) {
                if (allowed_eff.count(e)) continue;
                if (e == "mut" && !it->second.is_extern) {
                    bool has_ref_param = false;
                    bool all_refs_local = true;
                    for (size_t i = 0; i < args.size(); ++i) {
                        if (type_may_contain_ref(it->second.params[i].second)) {
                            has_ref_param = true;
                            const std::string& pt = it->second.params[i].second;
                            if (!is_owned(args[i]) || (nested_container(pt) && !is_deep_arg(args[i]))) {
                                all_refs_local = false;
                                break;
                            }
                        }
                    }
                    if (has_ref_param && all_refs_local) continue;
                }
                throw ValidationError(ctx + ": missing effect '" + e + "' calling '" + fn + "'");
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
                if (!is_valid_type(f.second) || f.second == "Void") throw ValidationError("Invalid field type in struct " + name + ": " + f.second);
            }
        }
        for (const auto& [name, ed] : enums_) {
            for (const auto& v : ed.variants) {
                for (const auto& vt : v.types) {
                    if (!is_valid_type(vt) || vt == "Void") throw ValidationError("Invalid variant type in enum " + name + ": " + vt);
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
        if (prog_.has("externs") && prog_.get("externs").is_object()) {
            for (const auto& [name, def] : prog_.get("externs").as_object()) {
                if (is_reserved_extern_name(name))
                    throw ValidationError("Reserved or conflicting extern name: " + name);
                if (sigs_.count(name))
                    throw ValidationError("Duplicate extern/function name: " + name);
                FnSig sig;
                sig.is_extern = true;
                if (def.has("params")) {
                    for (const auto& p : def.get("params").as_array()) {
                        std::string pt = resolve_type(p.get("type").as_string());
                        if (!is_valid_type(pt) || !is_ffi_safe_type(pt, false))
                            throw ValidationError("Unsupported FFI param type in extern '" + name + "': " + pt);
                        sig.params.emplace_back(p.get("name").as_string(), pt);
                    }
                }
                sig.returns = resolve_type(def.get("returns").as_string());
                if (!is_valid_type(sig.returns) || !is_ffi_safe_type(sig.returns, true))
                    throw ValidationError("Unsupported FFI return type in extern '" + name + "': " + sig.returns);
                if (def.has("effects")) {
                    for (const auto& e : def.get("effects").as_array()) {
                        const auto& es = e.as_string();
                        if (!valid_effects_.count(es)) throw ValidationError("Invalid effect in extern '" + name + "': " + es);
                        sig.effects.insert(es);
                    }
                }
                if (!sig.effects.count("ffi"))
                    throw ValidationError("extern '" + name + "' must declare 'ffi' effect");
                sigs_[name] = std::move(sig);
            }
        }
        for (const auto& [name, def] : fns) {
            const auto& sig = sigs_[name];
            cur_ret_type_ = sig.returns;
            std::map<std::string, std::string> env;
            local_owned_.clear();
            for (const auto& p : sig.params) {
                env[p.first] = p.second;
            }
            if (def.has("pre")) {
                for (const auto& pr : def.get("pre").as_array())
                    if (check_expr(pr, env, {}, false, name + ".pre") != "Bool")
                        throw ValidationError(name + ".pre must be Bool");
            }
            local_owned_.clear();
            analyze_ownership(def.get("body"));
            std::string body_t = check_expr(def.get("body"), env, sig.effects, false, name + ".body");
            if (sig.returns != "Void" && body_t != sig.returns)
                throw ValidationError(name + ".body return type mismatch: expected " + sig.returns + ", got " + body_t);
            auto penv = env;
            penv["result"] = sig.returns;
            local_owned_.clear();
            if (def.has("post")) {
                for (const auto& po : def.get("post").as_array())
                    if (check_expr(po, penv, {}, false, name + ".post") != "Bool")
                        throw ValidationError(name + ".post must be Bool");
            }
        }
        local_owned_.clear();
        if (prog_.has("entry")) {
            const std::string& entry = prog_.get("entry").as_string();
            auto it = sigs_.find(entry);
            if (it == sigs_.end()) throw ValidationError("entry: unknown fn '" + entry + "'");
            if (!it->second.params.empty()) throw ValidationError("entry: '" + entry + "' takes parameters; the entry function has none");
        }
        if (prog_.has("tests")) {
            for (const auto& tc : prog_.get("tests").as_array()) {
                const std::string& callee = tc.get("call").as_string();
                auto sit = sigs_.find(callee);
                if (sit == sigs_.end())
                    throw ValidationError("test " + (tc.has("name") ? tc.get("name").as_string() : std::string("?")) +
                                          ": '" + callee + "' is not a function of this module; write (test name (fn args...) expected)");
                const auto& sig = sit->second;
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
                    if (!is_valid_type(pt) || pt == "Void") throw ValidationError("Invalid prop param type: " + pt);
                    penv[p.get("name").as_string()] = pt;
                }
                if (check_expr(pr.get("body"), penv, {}, false, "prop." + pr.get("name").as_string()) != "Bool")
                    throw ValidationError("prop body must return Bool");
            }
        }
    }
};

} // namespace ailang
