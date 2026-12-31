#pragma once
// Tersel v0.5-v0.7: Flat Statement/Expression AOT C++17 Code Generator

#include "ast.hpp"
#include "big_stack.hpp"
#include <iomanip>
#include <sstream>

namespace ailang {

class CppCodegen {
    const JsonValue& prog_;
    std::map<std::string, std::string> fn_returns_;
    std::map<std::string, std::vector<std::string>> extern_params_;  // v0.7: extern name -> resolved param types
    std::map<std::string, std::string> aliases_;
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> struct_fields_;
    std::map<std::string, std::vector<std::pair<std::string, std::vector<std::string>>>> enum_variants_;
    std::string cur_ret_type_;
    int tmp_counter_ = 0;

    // Tersel names may hold characters that C++ names cannot, as in `leap-year?`
    static std::string cid(const std::string& name) {
        std::string out;
        for (unsigned char c : name) {
            if (std::isalnum(c) || c == '_') out += static_cast<char>(c);
            else { char h[8]; std::snprintf(h, sizeof h, "_x%02X_", c); out += h; }
        }
        return out;
    }

    static std::string int_literal(int64_t v) {  // -9223372036854775808LL is not a C++ literal
        return v == INT64_MIN ? "(-9223372036854775807LL - 1)" : std::to_string(v) + "LL";
    }

    std::string next_tmp(const std::string& prefix = "__t") {
        return prefix + std::to_string(tmp_counter_++);
    }

    std::string resolve_t(const std::string& raw, int depth = 0) const {
        if (depth > 16) return raw;
        std::string t = canonical_type(raw);
        auto it = aliases_.find(t);
        if (it != aliases_.end()) return resolve_t(it->second, depth + 1);
        if (t.size() >= 2 && t.front() == '(' && t.back() == ')') {
            auto parts = split_type_args(t.substr(1, t.size() - 2));
            if (parts.empty()) return t;
            std::string out = "(" + parts[0];
            for (size_t i = 1; i < parts.size(); ++i) {
                out += " ";
                if (parts[0] == "Arr" && i == 2) out += parts[i];
                else out += resolve_t(parts[i], depth + 1);
            }
            return out + ")";
        }
        return t;
    }

    // The std::map / std::set behind a resolved (Map K V) / (Set T)
    std::string cpp_tree_type(const std::string& ct) const {
        auto a = compound_args(ct);
        std::string k = cpp_type(a[0]);
        if (is_compound_of(ct, "Set")) return "std::set<" + k + ", AilLess<" + k + ">>";
        return "std::map<" + k + ", " + cpp_type(a[1]) + ", AilLess<" + k + ">>";
    }

    static bool is_scalar_or_str(const std::string& t) { return is_numeric_type(t) || t == "Bool" || t == "Str"; }

    std::string gen_compare(const std::string& op, const JsonValue& expr, const std::map<std::string, std::string>& env) {
        static const std::map<std::string, std::string> sym = {
            {"eq", "=="}, {"neq", "!="}, {"lt", "<"}, {"lte", "<="}, {"gt", ">"}, {"gte", ">="}};
        std::string l = gen_read(expr.get("left"), env), r = gen_read(expr.get("right"), env);
        if (is_scalar_or_str(infer_type(expr.get("left"), env))) return "(" + l + " " + sym.at(op) + " " + r + ")";
        if (op == "eq") return "ail_eq(" + l + ", " + r + ", 0.0)";
        if (op == "neq") return "(!ail_eq(" + l + ", " + r + ", 0.0))";
        return "(ail_cmp(" + l + ", " + r + ") " + sym.at(op) + " 0)";
    }

    // Lists the field/payload types of struct or enum `n` (see is_ordered_type)
    bool type_parts(const std::string& n, std::vector<std::string>& out) const {
        if (auto s = struct_fields_.find(n); s != struct_fields_.end()) {
            for (const auto& f : s->second) out.push_back(f.second);
            return true;
        }
        if (auto e = enum_variants_.find(n); e != enum_variants_.end()) {
            for (const auto& v : e->second) out.insert(out.end(), v.second.begin(), v.second.end());
            return true;
        }
        return false;
    }

    // Structs/enums in an order where every type held by value comes first.
    // state: 0 = new, 1 = on the current path, 2 = done
    void visit_type_decl(const std::string& t, std::map<std::string, int>& state, std::vector<std::string>& order) const {
        if (is_compound_of(t, "Tuple") || is_compound_of(t, "Opt") || is_compound_of(t, "Res")) {
            for (const auto& a : compound_args(t)) visit_type_decl(a, state, order);
            return;
        }
        std::vector<std::string> parts;
        if (!type_parts(t, parts)) return;  // scalars, and containers (held by pointer)
        int& st = state[t];
        if (st == 2) return;
        if (st == 1) throw ValidationError("type " + t + " contains itself by value; hold it in a (Vec " + t + ") instead");
        st = 1;
        for (const auto& x : parts) visit_type_decl(x, state, order);
        state[t] = 2;
        order.push_back(t);
    }

    std::string cpp_type(const std::string& raw) const {
        std::string ct = resolve_t(raw);
        if (ct == "i8") return "int8_t";
        if (ct == "i16") return "int16_t";
        if (ct == "i32") return "int32_t";
        if (ct == "Int") return "int64_t";
        if (ct == "u8") return "uint8_t";
        if (ct == "u16") return "uint16_t";
        if (ct == "u32") return "uint32_t";
        if (ct == "u64") return "uint64_t";
        if (ct == "f32") return "float";
        if (ct == "Float") return "double";
        if (ct == "Str") return "std::string";
        if (ct == "Bool") return "bool";
        if (ct == "Void") return "void";
        if (ct == "StrBuf") return "std::shared_ptr<std::string>";
        if (ct == "IntArr") return "std::shared_ptr<std::vector<int64_t>>";
        if (ct == "Bytes") return "std::shared_ptr<std::vector<uint8_t>>";
        if (ct == "StrView") return "AilSlice<char>";
        if (is_compound_of(ct, "Vec")) return "std::shared_ptr<std::vector<" + cpp_type(compound_args(ct)[0]) + ">>";
        if (is_compound_of(ct, "Arr")) {
            auto a = compound_args(ct);
            return "std::shared_ptr<std::array<" + cpp_type(a[0]) + ", " + a[1] + ">>";
        }
        if (is_compound_of(ct, "Slice")) return "AilSlice<" + cpp_type(compound_args(ct)[0]) + ">";
        if (is_compound_of(ct, "Map") || is_compound_of(ct, "Set")) return "std::shared_ptr<" + cpp_tree_type(ct) + ">";
        if (is_compound_of(ct, "Opt")) return "std::optional<" + cpp_type(compound_args(ct)[0]) + ">";
        if (is_compound_of(ct, "Res")) {
            auto a = compound_args(ct);
            return "AilRes<" + cpp_type(a[0]) + ", " + cpp_type(a[1]) + ">";
        }
        if (is_compound_of(ct, "Tuple")) {
            auto a = compound_args(ct);
            std::string s = "std::tuple<";
            for (size_t i = 0; i < a.size(); ++i) { if (i > 0) s += ", "; s += cpp_type(a[i]); }
            return s + ">";
        }
        if (struct_fields_.count(ct)) return "st_" + cid(ct);
        if (enum_variants_.count(ct)) return "en_" + cid(ct);
        return "int64_t";
    }

    // v0.7: C ABI type for extern "C" prototypes (Str crosses as const char*)
    std::string c_abi_type(const std::string& raw) const {
        std::string ct = resolve_t(raw);
        if (ct == "Str") return "const char*";
        return cpp_type(ct);
    }

    // v0.7: emit a call to a Tersel function (fn_*) or an extern "C" function (bare C symbol)
    std::string gen_call(const std::string& fn, const JsonValue* args, const std::string& depth_expr,
                         const std::map<std::string, std::string>& env) {
        auto ext = extern_params_.find(fn);
        if (ext == extern_params_.end()) {
            std::string s = "fn_" + cid(fn) + "(" + depth_expr;
            if (args) for (const auto& a : args->as_array()) s += ", " + gen_expr(a, env);
            return s + ")";
        }
        std::string s = fn + "(";
        if (args) {
            const auto& as = args->as_array();
            for (size_t i = 0; i < as.size(); ++i) {
                if (i > 0) s += ", ";
                std::string a = gen_expr(as[i], env);
                // Str temporaries live until the end of the full-expression, so c_str() stays valid during the call
                if (i < ext->second.size() && ext->second[i] == "Str") s += "(" + a + ").c_str()";
                else s += a;
            }
        }
        s += ")";
        if (fn_returns_.at(fn) == "Str") return "ail_from_cstr(" + s + ")";
        return s;
    }

    static std::string escape_str(const std::string& s) {
        std::string out = "std::string(\"";
        for (char c : s) {
            if (c == '"') out += "\\\"";
            else if (c == '\\') out += "\\\\";
            else if (c == '\n') out += "\\n";
            else if (c == '\r') out += "\\r";
            else if (c == '\t') out += "\\t";
            else out += c;
        }
        out += "\")";
        return out;
    }

    std::string infer_type(const JsonValue& expr, const std::map<std::string, std::string>& env) const {
        const std::string& op = expr.get("op").as_string();
        if (op == "void_lit" || op == "when" || op == "for" || op == "forr" ||
            op == "break" || op == "continue" || op == "cset" || op == "sb_push" || op == "sb_fmt" ||
            op == "vec_push" || op == "map_put" || op == "madd" || op == "set_add" || op == "bytes_set" || op == "sort" ||
            op == "sort_by" || op == "heap_push" ||
            op == "arr_set" || op == "set" || op == "while")
            return "Void";
        if (op == "lit") return resolve_t(expr.get("type").as_string());
        if (op == "cast") return resolve_t(expr.get("type").as_string());
        if (op == "var") return env.at(expr.get("name").as_string());
        if (op == "let") {
            auto nenv = env;
            nenv[expr.get("name").as_string()] = infer_type(expr.get("value"), env);
            return infer_type(expr.get("in"), nenv);
        }
        if (op == "defer_scope") return infer_type(expr.get("body"), env);
        if (op == "add" || op == "sub" || op == "mul" || op == "div" || op == "pow" || op == "min" || op == "max" ||
            op == "wadd" || op == "wsub" || op == "wmul" || op == "mod" || op == "bit_and" || op == "bit_or" ||
            op == "bit_xor" || op == "shl" || op == "shr")
            return infer_type(expr.get("left"), env);
        if (op == "divmod") {
            std::string lt = infer_type(expr.get("left"), env);
            return "(Tuple " + lt + " " + lt + ")";
        }
        if (op == "bit_not" || op == "abs" || op == "sqrt" || op == "sin" || op == "cos" || op == "tan" ||
            op == "exp" || op == "log" || op == "floor" || op == "ceil" || op == "round")
            return infer_type(expr.get("arg"), env);
        if (op == "clamp") return infer_type(expr.get("val"), env);
        if (op == "popcnt" || op == "clz" || op == "to_int" || op == "len" || op == "str_len" ||
            op == "arr_len" || op == "bytes_len" || op == "hash" || op == "unpack")
            return "Int";
        if (op == "to_float") return "Float";
        if (op == "sbuf") return "StrBuf";
        if (op == "str_concat" || op == "str_upper" || op == "str_lower" || op == "str_slice" || op == "trim" ||
            op == "str_replace" || op == "int_to_str" || op == "float_to_str" || op == "sb_str" || op == "fmt" ||
            op == "join" || op == "re_sub")
            return "Str";
        if (op == "arr_new") return "IntArr";
        if (op == "bytes_new" || op == "pack") return "Bytes";
        if (op == "bytes_get") return "u8";
        if (op == "vec_new") return "(Vec " + resolve_t(expr.get("elem_type").as_string()) + ")";
        if (op == "vec_lit") return "(Vec " + resolve_t(expr.get("elem_type").as_string()) + ")";
        if (op == "arr_fixed") return "(Arr " + resolve_t(expr.get("elem_type").as_string()) + " " + std::to_string(expr.get("items").as_array().size()) + ")";
        if (op == "vec_pop" || op == "heap_pop") return compound_args(infer_type(expr.get("arg"), env))[0];
        if (op == "keys") return "(Vec " + compound_args(infer_type(expr.get("arg"), env))[0] + ")";
        if (op == "parse_int") return "(Opt Int)";
        if (op == "arr_get") {
            std::string at = infer_type(expr.get("arr"), env);
            if (at == "IntArr") return "Int";
            if (at == "Bytes") return "u8";
            if (at == "Str" || at == "StrView") return "Str";
            return compound_args(at)[0];
        }
        if (op == "slice_of") {
            std::string st = infer_type(expr.get("src"), env);
            return "(Slice " + (st == "IntArr" ? std::string("Int") : compound_args(st)[0]) + ")";
        }
        if (op == "strv") return "StrView";
        if (op == "struct_new") return resolve_t(expr.get("type").as_string());
        if (op == "field_set") return infer_type(expr.get("obj"), env);
        if (op == "field_get") {
            std::string ot = infer_type(expr.get("obj"), env);
            const std::string& fn = expr.get("field").as_string();
            for (const auto& f : struct_fields_.at(ot)) if (f.first == fn) return f.second;
            return "Int";
        }
        if (op == "tup_new") {
            std::string s = "(Tuple";
            for (const auto& it : expr.get("items").as_array()) s += " " + infer_type(it, env);
            return s + ")";
        }
        if (op == "tup_get") {
            return compound_args(infer_type(expr.get("tup"), env))[static_cast<size_t>(expr.get("idx").as_int())];
        }
        if (op == "opt_some") return "(Opt " + infer_type(expr.get("arg"), env) + ")";
        if (op == "opt_none") return "(Opt " + resolve_t(expr.get("elem_type").as_string()) + ")";
        if (op == "res_ok") {
            if (is_compound_of(cur_ret_type_, "Res")) return cur_ret_type_;
            return "(Res " + infer_type(expr.get("arg"), env) + " Str)";
        }
        if (op == "res_err") {
            if (is_compound_of(cur_ret_type_, "Res")) return cur_ret_type_;
            return "(Res Int " + infer_type(expr.get("arg"), env) + ")";
        }
        if (op == "enum_new") return expr.get("enum").as_string();
        if (op == "try_unwrap") return compound_args(infer_type(expr.get("arg"), env))[0];
        if (op == "match") {
            std::string tt = infer_type(expr.get("target"), env);
            const auto& arm0 = expr.get("arms").as_array()[0];
            const auto& pat = arm0.get("pat");
            const std::string& pk = pat.get("kind").as_string();
            auto nenv = env;
            if (pk == "var") {
                nenv[pat.get("name").as_string()] = tt;
            } else if (pk == "ctor") {
                const std::string& cname = pat.get("name").as_string();
                const auto& bs = pat.get("binds").as_array();
                if (cname == "some") nenv[bs[0].as_string()] = compound_args(tt)[0];
                else if (cname == "ok") nenv[bs[0].as_string()] = compound_args(tt)[0];
                else if (cname == "err") nenv[bs[0].as_string()] = compound_args(tt)[1];
                else {
                    std::string vn = cname;
                    size_t sep = cname.find("::");
                    if (sep != std::string::npos) vn = cname.substr(sep + 2);
                    for (const auto& v : enum_variants_.at(tt)) {
                        if (v.first == vn) {
                            for (size_t bi = 0; bi < bs.size(); ++bi) nenv[bs[bi].as_string()] = v.second[bi];
                            break;
                        }
                    }
                }
            }
            return infer_type(arm0.get("body"), nenv);
        }
        if (op == "map_new") return "(Map " + resolve_t(expr.get("key_type").as_string()) + " " + resolve_t(expr.get("val_type").as_string()) + ")";
        if (op == "map_get") return "(Opt " + compound_args(infer_type(expr.get("map"), env))[1] + ")";
        if (op == "set_new") return "(Set " + resolve_t(expr.get("elem_type").as_string()) + ")";
        if (op == "scan_lines" || op == "fields" || op == "split") return "(Vec Str)";
        if (op == "re_find") return "(Opt Str)";
        if (op == "read_text") return "(Res Str Str)";
        if (op == "read_bytes") return "(Res Bytes Str)";
        if (op == "write_text" || op == "write_bytes") return "(Res Bool Str)";
        if (op == "eq" || op == "neq" || op == "lt" || op == "lte" || op == "gt" || op == "gte" ||
            op == "and" || op == "or" || op == "not" || op == "str_contains" ||
            op == "print" || op == "map_has" || op == "map_del" ||
            op == "set_has" || op == "set_del" || op == "re_match" || op == "file_exists")
            return "Bool";
        if (op == "if") return infer_type(expr.get("then"), env);
        if (op == "seq") {
            const auto& steps = expr.get("steps").as_array();
            return steps.empty() ? "Void" : infer_type(steps.back(), env);
        }
        if (op == "call") return fn_returns_.at(expr.get("fn").as_string());
        return "Void";
    }

    std::string gen_fmt_arg(const JsonValue& arg, int pad_width, const std::map<std::string, std::string>& env) {
        std::string at = infer_type(arg, env);
        std::string e = gen_expr(arg, env);
        if (pad_width > 0) return "ail_pad_int(static_cast<int64_t>(" + e + "), " + std::to_string(pad_width) + ")";
        if (is_int_type(at)) return "std::to_string(" + e + ")";
        if (is_float_type(at)) return "ail_ftos(static_cast<double>(" + e + "))";
        if (at == "Bool") return "((" + e + ") ? std::string(\"true\") : std::string(\"false\"))";
        return e;
    }

    void emit_sb_fmt_stmts(const std::string& sb_expr, const std::string& pat, const JsonArray& args,
                           const std::map<std::string, std::string>& env, std::ostringstream& out, const std::string& ind) {
        auto segs = parse_fmt_pattern(pat);
        size_t idx = 0;
        for (const auto& seg : segs) {
            if (!seg.is_arg) {
                out << ind << "*(" << sb_expr << ") += " << escape_str(seg.literal) << ";\n";
            } else {
                out << ind << "*(" << sb_expr << ") += " << gen_fmt_arg(args[idx++], seg.pad_width, env) << ";\n";
            }
        }
    }

    // C++ leaves the order of evaluating operands and arguments open; Tersel evaluates them left to
    // right. When one operand has an effect that another could see, bind them to temporaries in order.

    // Fields of the operands of `op`, in evaluation order (must match BytecodeVM's compile_expr).
    static const std::vector<const char*>* operand_fields(const std::string& op) {
        static const std::map<std::string, std::vector<const char*>> table = [] {
            std::map<std::string, std::vector<const char*>> t;
            for (const char* o : {"add", "sub", "mul", "div", "mod", "pow", "min", "max", "wadd", "wsub", "wmul", "divmod",
                                  "bit_and", "bit_or", "bit_xor", "shl", "shr", "eq", "neq", "lt", "lte", "gt", "gte"})
                t[o] = {"left", "right"};
            for (const char* o : {"fields", "split", "join", "re_match", "re_find", "bytes_get", "write_text", "write_bytes"})
                t[o] = {"a", "b"};
            for (const char* o : {"re_sub", "bytes_set", "pack", "unpack"}) t[o] = {"a", "b", "c"};
            for (const char* o : {"map_get", "map_has", "map_del"}) t[o] = {"map", "key"};
            for (const char* o : {"set_add", "set_has", "set_del"}) t[o] = {"set", "val"};
            for (const char* o : {"vec_push", "heap_push"}) t[o] = {"vec", "val"};
            for (const char* o : {"arr_new", "vec_new"}) t[o] = {"size", "init"};
            for (const char* o : {"slice_of", "strv"}) t[o] = {"src", "start", "end"};
            t["clamp"] = {"val", "lo", "hi"};
            t["str_slice"] = {"str", "start", "end"};
            t["str_contains"] = {"str", "sub"};
            t["str_replace"] = {"str", "old", "new"};
            t["arr_get"] = {"arr", "idx"};
            t["arr_set"] = {"arr", "idx", "val"};
            t["map_put"] = {"map", "key", "val"};
            t["madd"] = {"map", "key", "delta"};
            t["sb_push"] = {"sb", "str"};
            t["field_set"] = {"obj", "val"};
            return t;
        }();
        auto it = table.find(op);
        return it == table.end() ? nullptr : &it->second;
    }

    // Field that holds a list of operands
    static const char* operand_list(const std::string& op) {
        if (op == "call" || op == "str_concat" || op == "enum_new" || op == "struct_new" || op == "sb_fmt" || op == "fmt") return "args";
        if (op == "tup_new" || op == "vec_lit" || op == "arr_fixed") return "items";
        return nullptr;
    }

    // Can evaluating expr change something another expression reads (or the outside world)?
    // `rebinds` is set when it assigns a variable. Operations not known to be pure count as effects.
    bool has_effect(const JsonValue& expr, bool& rebinds) const {
        if (expr.is_array()) {
            bool e = false;
            for (const auto& x : expr.as_array()) e = has_effect(x, rebinds) || e;
            return e;
        }
        if (!expr.is_object()) return false;
        bool e = false;
        if (expr.has("op") && expr.get("op").is_string()) {
            static const std::set<std::string> pure = {
                "lit", "void_lit", "var", "let", "if", "seq", "match", "and", "or", "not", "cast", "abs", "sqrt", "sin", "cos",
                "tan", "exp", "log", "floor", "ceil", "round", "bit_not", "popcnt", "clz", "to_int", "to_float", "tup_get",
                "field_get", "len", "str_len", "arr_len", "bytes_len", "str_upper", "str_lower", "trim", "int_to_str",
                "float_to_str", "scan_lines", "hash", "parse_int", "keys", "sb_str", "sbuf", "map_new", "set_new", "bytes_new",
                "opt_some", "opt_none", "res_ok", "res_err"};
            static const std::set<std::string> writes = {"arr_set", "vec_push", "heap_push", "map_put", "map_del", "madd",
                "set_add", "set_del", "bytes_set", "sb_push", "sb_fmt", "write_text", "write_bytes"};
            const std::string& op = expr.get("op").as_string();
            if (op == "call") {
                const auto& fns = prog_.get("functions").as_object();
                auto def = fns.find(expr.get("fn").as_string());
                e = def == fns.end() || (def->second.has("effects") && !def->second.get("effects").as_array().empty());
                if (!e) {  // without !(mut) a function may still pop from its own containers, never from ours
                    return has_effect(expr.get("args"), rebinds);
                }
            } else {
                if (op == "set") rebinds = true;
                e = writes.count(op) > 0 || (!pure.count(op) && !operand_fields(op) && !operand_list(op));
            }
        }
        for (const auto& [k, v] : expr.as_object()) if (k != "op") e = has_effect(v, rebinds) || e;
        return e;
    }

    // An operand whose value no effect of a sibling can change
    static bool is_fixed(const JsonValue& e, bool rebinds) {
        const std::string& op = e.get("op").as_string();
        return op == "lit" || (op == "var" && !rebinds) || (op == "field_get" && is_fixed(e.get("obj"), rebinds));
    }

    std::string gen_expr(const JsonValue& expr, const std::map<std::string, std::string>& env) {
        const std::string& op = expr.get("op").as_string();
        const auto* fields = operand_fields(op);
        const char* list = fields ? nullptr : operand_list(op);
        if (!fields && !(list && expr.has(list))) return gen_plain(expr, env);
        std::vector<JsonValue> operands;
        if (fields) for (const char* f : *fields) operands.push_back(expr.get(f));
        else operands = expr.get(list).as_array();
        bool rebinds = false;
        size_t effects = 0, open = 0;
        for (const auto& o : operands) effects += has_effect(o, rebinds);
        if (effects == 0) return gen_plain(expr, env);
        for (const auto& o : operands) { bool rb = false; open += !has_effect(o, rb) && !is_fixed(o, rebinds); }
        if (effects + open < 2) return gen_plain(expr, env);

        auto nenv = env;
        std::string code = "([&]() { ";
        for (auto& o : operands) {
            if (o.get("op").as_string() == "lit") continue;
            const std::string name = next_tmp("__ord");
            code += "auto v_" + cid(name) + " = " + gen_expr(o, env) + "; ";
            nenv[name] = infer_type(o, env);
            JsonObject v;
            v["op"] = JsonValue(std::string("var"));
            v["name"] = JsonValue(name);
            o = JsonValue(std::move(v));
        }
        JsonObject ordered = expr.as_object();
        if (fields) for (size_t i = 0; i < operands.size(); ++i) ordered[(*fields)[i]] = operands[i];
        else ordered[list] = JsonValue(JsonArray(operands.begin(), operands.end()));
        return code + "return " + gen_plain(JsonValue(std::move(ordered)), nenv) + "; })()";
    }

    // For a value that the enclosing operation only reads: `at` gives a reference instead of a copy of the
    // element. Safe because gen_expr binds operands to temporaries when a sibling has an effect.
    std::string gen_read(const JsonValue& expr, const std::map<std::string, std::string>& env) {
        bool rebinds = false;
        if (expr.get("op").as_string() == "arr_get" && !has_effect(expr, rebinds)) {
            const std::string at = infer_type(expr.get("arr"), env);
            if (at != "Str" && at != "StrView" && !is_compound_of(at, "Slice"))
                return "ail_arr_ref(" + gen_read(expr.get("arr"), env) + ", " + gen_expr(expr.get("idx"), env) + ")";
        }
        return gen_expr(expr, env);
    }

    std::string gen_plain(const JsonValue& expr, const std::map<std::string, std::string>& env) {
        const std::string& op = expr.get("op").as_string();
        if (op == "lit") {
            const std::string t = resolve_t(expr.get("type").as_string());
            const auto& v = expr.get("value");
            if (is_int_type(t)) return cpp_type(t) + "(" + int_literal(v.as_int()) + ")";
            if (is_float_type(t)) { std::ostringstream oss; oss << std::setprecision(17) << cpp_type(t) << "(" << v.as_double() << ")"; return oss.str(); }
            if (t == "Str") return escape_str(v.as_string());
            return v.as_bool() ? "true" : "false";
        }
        if (op == "cast") return "static_cast<" + cpp_type(expr.get("type").as_string()) + ">(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "var") return "v_" + cid(expr.get("name").as_string());
        if (op == "let") {
            auto nenv = env;
            std::string ltmp = next_tmp("__lv");
            nenv[expr.get("name").as_string()] = infer_type(expr.get("value"), env);
            return "([&]() { auto " + ltmp + " = " + gen_expr(expr.get("value"), env) +
                   "; auto v_" + cid(expr.get("name").as_string()) + " = std::move(" + ltmp + "); return " +
                   gen_expr(expr.get("in"), nenv) + "; })()";
        }
        if (op == "defer_scope") {
            std::string body_t = infer_type(expr.get("body"), env);
            std::string d_str = gen_expr(expr.get("defer"), env);
            if (body_t == "Void") {
                return "([&]() { auto __d = ail_make_defer([&]() { (void)(" + d_str + "); }); (void)(" + gen_expr(expr.get("body"), env) + "); })()";
            }
            return "([&]() { auto __d = ail_make_defer([&]() { (void)(" + d_str + "); }); return " + gen_expr(expr.get("body"), env) + "; })()";
        }
        if (op == "add") return "static_cast<" + cpp_type(infer_type(expr.get("left"), env)) + ">(" + gen_expr(expr.get("left"), env) + " + " + gen_expr(expr.get("right"), env) + ")";
        if (op == "sub") return "static_cast<" + cpp_type(infer_type(expr.get("left"), env)) + ">(" + gen_expr(expr.get("left"), env) + " - " + gen_expr(expr.get("right"), env) + ")";
        if (op == "mul") return "static_cast<" + cpp_type(infer_type(expr.get("left"), env)) + ">(" + gen_expr(expr.get("left"), env) + " * " + gen_expr(expr.get("right"), env) + ")";
        if (op == "wadd" || op == "wsub" || op == "wmul") {
            std::string lt = infer_type(expr.get("left"), env);
            std::string sym = (op == "wadd") ? " + " : (op == "wsub" ? " - " : " * ");
            return "static_cast<" + cpp_type(lt) + ">(static_cast<uint64_t>(" + gen_expr(expr.get("left"), env) + ")" + sym + "static_cast<uint64_t>(" + gen_expr(expr.get("right"), env) + "))";
        }
        if (op == "div") return "ail_div(" + gen_expr(expr.get("left"), env) + ", " + gen_expr(expr.get("right"), env) + ")";
        if (op == "mod") return "ail_mod(" + gen_expr(expr.get("left"), env) + ", " + gen_expr(expr.get("right"), env) + ")";
        if (op == "divmod") {
            std::string lt = cpp_type(infer_type(expr.get("left"), env));
            return "ail_divmod<" + lt + ">(" + gen_expr(expr.get("left"), env) + ", " + gen_expr(expr.get("right"), env) + ")";
        }
        if (op == "pow") return "ail_pow(" + gen_expr(expr.get("left"), env) + ", " + gen_expr(expr.get("right"), env) + ")";
        if (op == "min") return "std::min(" + gen_expr(expr.get("left"), env) + ", " + gen_expr(expr.get("right"), env) + ")";
        if (op == "max") return "std::max(" + gen_expr(expr.get("left"), env) + ", " + gen_expr(expr.get("right"), env) + ")";
        if (op == "clamp") return "ail_clamp(" + gen_expr(expr.get("val"), env) + ", " + gen_expr(expr.get("lo"), env) + ", " + gen_expr(expr.get("hi"), env) + ")";
        if (op == "bit_and") return "static_cast<" + cpp_type(infer_type(expr.get("left"), env)) + ">(" + gen_expr(expr.get("left"), env) + " & " + gen_expr(expr.get("right"), env) + ")";
        if (op == "bit_or")  return "static_cast<" + cpp_type(infer_type(expr.get("left"), env)) + ">(" + gen_expr(expr.get("left"), env) + " | " + gen_expr(expr.get("right"), env) + ")";
        if (op == "bit_xor") return "static_cast<" + cpp_type(infer_type(expr.get("left"), env)) + ">(" + gen_expr(expr.get("left"), env) + " ^ " + gen_expr(expr.get("right"), env) + ")";
        if (op == "bit_not") return "static_cast<" + cpp_type(infer_type(expr.get("arg"), env)) + ">(~" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "shl") return "static_cast<" + cpp_type(infer_type(expr.get("left"), env)) + ">(static_cast<uint64_t>(" + gen_expr(expr.get("left"), env) + ") << ail_shift(" + gen_expr(expr.get("right"), env) + "))";
        if (op == "shr") return "static_cast<" + cpp_type(infer_type(expr.get("left"), env)) + ">(" + gen_expr(expr.get("left"), env) + " >> ail_shift(" + gen_expr(expr.get("right"), env) + "))";
        if (op == "popcnt") return "ail_popcnt(static_cast<uint64_t>(" + gen_expr(expr.get("arg"), env) + "))";
        if (op == "clz") return "ail_clz(static_cast<uint64_t>(" + gen_expr(expr.get("arg"), env) + "))";
        if (op == "abs") return "std::abs(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "sqrt") return "static_cast<" + cpp_type(infer_type(expr.get("arg"), env)) + ">(ail_sqrt(" + gen_expr(expr.get("arg"), env) + "))";
        if (op == "sin" || op == "cos" || op == "tan" || op == "exp" || op == "log" || op == "floor" || op == "ceil" || op == "round")
            return "std::" + op + "(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "to_float") return "static_cast<double>(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "to_int") return "static_cast<int64_t>(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "str_concat") {
            std::string s = "(";
            const auto& arr = expr.get("args").as_array();
            for (size_t i = 0; i < arr.size(); ++i) { if (i > 0) s += " + "; s += gen_expr(arr[i], env); }
            return s + ")";
        }
        if (op == "len") {
            std::string t = infer_type(expr.get("arg"), env);
            if (t == "Str") return "static_cast<int64_t>(" + gen_read(expr.get("arg"), env) + ".size())";
            if (t == "StrView" || is_compound_of(t, "Slice")) return "static_cast<int64_t>(" + gen_read(expr.get("arg"), env) + ".len)";
            return "static_cast<int64_t>(" + gen_read(expr.get("arg"), env) + "->size())";
        }
        if (op == "str_len") return "static_cast<int64_t>(" + gen_read(expr.get("arg"), env) + ".size())";
        if (op == "str_upper") return "ail_upper(" + gen_read(expr.get("arg"), env) + ")";
        if (op == "str_lower") return "ail_lower(" + gen_read(expr.get("arg"), env) + ")";
        if (op == "trim") return "ail_trim(" + gen_read(expr.get("arg"), env) + ")";
        if (op == "str_slice") return "ail_slice(" + gen_read(expr.get("str"), env) + ", " + gen_expr(expr.get("start"), env) + ", " + gen_expr(expr.get("end"), env) + ")";
        if (op == "str_contains") return "(" + gen_expr(expr.get("str"), env) + ".find(" + gen_expr(expr.get("sub"), env) + ") != std::string::npos)";
        if (op == "str_replace") return "ail_replace(" + gen_expr(expr.get("str"), env) + ", " + gen_expr(expr.get("old"), env) + ", " + gen_expr(expr.get("new"), env) + ")";
        if (op == "int_to_str") return "std::to_string(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "float_to_str") return "ail_ftos(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "sbuf") return "std::make_shared<std::string>()";
        if (op == "sb_str") return "(*(" + gen_expr(expr.get("arg"), env) + "))";
        if (op == "fmt") {
            std::string tmp = next_tmp("__f");
            std::ostringstream oss;
            oss << "([&]() { std::string " << tmp << "; ";
            auto segs = parse_fmt_pattern(expr.get("pattern").as_string());
            const auto& args = expr.get("args").as_array();
            size_t idx = 0;
            for (const auto& seg : segs) {
                if (!seg.is_arg) oss << tmp << " += " << escape_str(seg.literal) << "; ";
                else oss << tmp << " += " << gen_fmt_arg(args[idx++], seg.pad_width, env) << "; ";
            }
            oss << "return " << tmp << "; })()";
            return oss.str();
        }
        if (op == "eq" || op == "neq" || op == "lt" || op == "lte" || op == "gt" || op == "gte") return gen_compare(op, expr, env);
        if (op == "and") return "(" + gen_expr(expr.get("left"), env) + " && " + gen_expr(expr.get("right"), env) + ")";
        if (op == "or")  return "(" + gen_expr(expr.get("left"), env) + " || " + gen_expr(expr.get("right"), env) + ")";
        if (op == "not") return "(!" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "if")  return "(" + gen_expr(expr.get("cond"), env) + " ? " + gen_expr(expr.get("then"), env) + " : " + gen_expr(expr.get("else"), env) + ")";
        if (op == "seq") {
            std::string s = "([&]() { ";
            const auto& steps = expr.get("steps").as_array();
            for (size_t i = 0; i + 1 < steps.size(); ++i) s += "(void)" + gen_expr(steps[i], env) + "; ";
            s += "return " + gen_expr(steps.back(), env) + "; })()";
            return s;
        }
        if (op == "set") return "([&]() { v_" + cid(expr.get("name").as_string()) + " = " + gen_expr(expr.get("value"), env) + "; })()";
        if (op == "arr_new") return "ail_arr_new(" + gen_expr(expr.get("size"), env) + ", " + gen_expr(expr.get("init"), env) + ")";
        if (op == "vec_new") {
            std::string et = cpp_type(expr.get("elem_type").as_string());
            return "ail_vec_new<" + et + ">(" + gen_expr(expr.get("size"), env) + ", " + gen_expr(expr.get("init"), env) + ")";
        }
        if (op == "vec_lit") {
            std::string et = cpp_type(expr.get("elem_type").as_string());
            std::string s = "std::make_shared<std::vector<" + et + ">>(std::initializer_list<" + et + ">{";
            const auto& items = expr.get("items").as_array();
            for (size_t i = 0; i < items.size(); ++i) { if (i > 0) s += ", "; s += gen_expr(items[i], env); }
            return s + "})";
        }
        if (op == "arr_fixed") {
            std::string et = cpp_type(expr.get("elem_type").as_string());
            const auto& items = expr.get("items").as_array();
            std::string s = "std::make_shared<std::array<" + et + ", " + std::to_string(items.size()) + ">>(std::array<" + et + ", " + std::to_string(items.size()) + ">{";
            for (size_t i = 0; i < items.size(); ++i) { if (i > 0) s += ", "; s += gen_expr(items[i], env); }
            return s + "})";
        }
        if (op == "vec_push") return "([&]() { " + gen_expr(expr.get("vec"), env) + "->push_back(" + gen_expr(expr.get("val"), env) + "); })()";
        if (op == "vec_pop") return "ail_vec_pop(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "heap_push") return "ail_heap_push(" + gen_expr(expr.get("vec"), env) + ", " + gen_expr(expr.get("val"), env) + ")";
        if (op == "heap_pop") return "ail_heap_pop(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "keys") return "ail_keys(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "parse_int") return "ail_parse_int(" + gen_read(expr.get("arg"), env) + ")";
        if (op == "arr_get") {
            std::string at = infer_type(expr.get("arr"), env);
            if (at == "StrView") return "std::string(1, " + gen_read(expr.get("arr"), env) + ".at(" + gen_expr(expr.get("idx"), env) + "))";
            if (is_compound_of(at, "Slice")) return gen_read(expr.get("arr"), env) + ".at(" + gen_expr(expr.get("idx"), env) + ")";
            if (at == "Str") return "ail_str_at(" + gen_read(expr.get("arr"), env) + ", " + gen_expr(expr.get("idx"), env) + ")";
            return "ail_arr_get(" + gen_read(expr.get("arr"), env) + ", " + gen_expr(expr.get("idx"), env) + ")";
        }
        if (op == "arr_set") return "ail_arr_set(" + gen_read(expr.get("arr"), env) + ", " + gen_expr(expr.get("idx"), env) + ", " + gen_expr(expr.get("val"), env) + ")";
        if (op == "arr_len") return "static_cast<int64_t>(" + gen_read(expr.get("arg"), env) + "->size())";
        if (op == "slice_of") return "ail_slice_of(" + gen_expr(expr.get("src"), env) + ", " + gen_expr(expr.get("start"), env) + ", " + gen_expr(expr.get("end"), env) + ")";
        if (op == "strv") return "ail_strv(" + gen_expr(expr.get("src"), env) + ", " + gen_expr(expr.get("start"), env) + ", " + gen_expr(expr.get("end"), env) + ")";
        if (op == "struct_new") {
            std::string sn = resolve_t(expr.get("type").as_string());
            std::string s = "st_" + cid(sn) + "{";
            const auto& args = expr.get("args").as_array();
            for (size_t i = 0; i < args.size(); ++i) { if (i > 0) s += ", "; s += gen_expr(args[i], env); }
            return s + "}";
        }
        if (op == "field_get") return gen_read(expr.get("obj"), env) + ".f_" + cid(expr.get("field").as_string());
        if (op == "field_set") {
            std::string tmp = next_tmp("__st");
            return "([&]() { auto " + tmp + " = " + gen_expr(expr.get("obj"), env) + "; " + tmp + ".f_" + cid(expr.get("field").as_string()) + " = " + gen_expr(expr.get("val"), env) + "; return " + tmp + "; })()";
        }
        if (op == "tup_new") {
            std::string s = "std::make_tuple(";
            const auto& items = expr.get("items").as_array();
            for (size_t i = 0; i < items.size(); ++i) { if (i > 0) s += ", "; s += gen_expr(items[i], env); }
            return s + ")";
        }
        if (op == "tup_get") return "std::get<" + std::to_string(expr.get("idx").as_int()) + ">(" + gen_expr(expr.get("tup"), env) + ")";
        if (op == "opt_some") return "std::make_optional(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "opt_none") return "std::optional<" + cpp_type(expr.get("elem_type").as_string()) + ">(std::nullopt)";
        if (op == "res_ok") return cpp_type(infer_type(expr, env)) + "::ok(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "res_err") return cpp_type(infer_type(expr, env)) + "::err(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "enum_new") {
            const std::string& en = expr.get("enum").as_string();
            const std::string& vn = expr.get("variant").as_string();
            const auto& vs = enum_variants_.at(en);
            size_t tag = 0;
            for (size_t i = 0; i < vs.size(); ++i) if (vs[i].first == vn) { tag = i; break; }
            std::string s = "en_" + cid(en) + "::make_" + std::to_string(tag) + "(";
            const auto& args = expr.get("args").as_array();
            for (size_t i = 0; i < args.size(); ++i) { if (i > 0) s += ", "; s += gen_expr(args[i], env); }
            return s + ")";
        }
        if (op == "match") {
            std::string tt = infer_type(expr.get("target"), env);
            std::string mtmp = next_tmp("__m");
            std::ostringstream oss;
            oss << "([&]() { auto " << mtmp << " = " << gen_expr(expr.get("target"), env) << "; ";
            for (const auto& arm : expr.get("arms").as_array()) {
                std::string cond, binds_code;
                const auto nenv = match_arm(arm, tt, mtmp, env, cond, binds_code);
                if (arm.has("guard")) {
                    oss << "if (" << cond << ") { " << binds_code << "if (" << gen_expr(arm.get("guard"), nenv)
                        << ") return " << gen_expr(arm.get("body"), nenv) << "; } ";
                } else {
                    oss << "if (" << cond << ") { " << binds_code << "return " << gen_expr(arm.get("body"), nenv) << "; } ";
                }
            }
            oss << "throw std::runtime_error(\"Match exhausted\"); })()";
            return oss.str();
        }
        if (op == "map_new") return "std::make_shared<" + cpp_tree_type(infer_type(expr, env)) + ">()";
        if (op == "map_get") return "ail_map_get(" + gen_read(expr.get("map"), env) + ", " + gen_read(expr.get("key"), env) + ")";
        if (op == "map_has") return "(" + gen_read(expr.get("map"), env) + "->count(" + gen_read(expr.get("key"), env) + ") > 0)";
        if (op == "map_del") return "(" + gen_expr(expr.get("map"), env) + "->erase(" + gen_expr(expr.get("key"), env) + ") > 0)";
        if (op == "map_put") return "([&]() { (*" + gen_expr(expr.get("map"), env) + ")[" + gen_expr(expr.get("key"), env) + "] = " + gen_expr(expr.get("val"), env) + "; })()";
        if (op == "madd") return "([&]() { (*" + gen_expr(expr.get("map"), env) + ")[" + gen_expr(expr.get("key"), env) + "] += " + gen_expr(expr.get("delta"), env) + "; })()";
        if (op == "set_new") return "std::make_shared<" + cpp_tree_type(infer_type(expr, env)) + ">()";
        if (op == "set_add") return "([&]() { " + gen_expr(expr.get("set"), env) + "->insert(" + gen_expr(expr.get("val"), env) + "); })()";
        if (op == "set_has") return "(" + gen_expr(expr.get("set"), env) + "->count(" + gen_expr(expr.get("val"), env) + ") > 0)";
        if (op == "set_del") return "(" + gen_expr(expr.get("set"), env) + "->erase(" + gen_expr(expr.get("val"), env) + ") > 0)";
        if (op == "scan_lines") return "ail_scan_lines(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "fields") return "ail_fields(" + gen_read(expr.get("a"), env) + ", " + gen_expr(expr.get("b"), env) + ")";
        if (op == "split") return "ail_split(" + gen_read(expr.get("a"), env) + ", " + gen_expr(expr.get("b"), env) + ")";
        if (op == "join") return "ail_join(" + gen_expr(expr.get("a"), env) + ", " + gen_expr(expr.get("b"), env) + ")";
        if (op == "re_match") return "std::regex_search(" + gen_expr(expr.get("b"), env) + ", std::regex(" + gen_expr(expr.get("a"), env) + "))";
        if (op == "re_find") return "ail_re_find(" + gen_expr(expr.get("a"), env) + ", " + gen_expr(expr.get("b"), env) + ")";
        if (op == "re_sub") return "std::regex_replace(" + gen_expr(expr.get("b"), env) + ", std::regex(" + gen_expr(expr.get("a"), env) + "), " + gen_expr(expr.get("c"), env) + ")";
        if (op == "bytes_new") return "ail_bytes_new(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "bytes_len") return "static_cast<int64_t>(" + gen_expr(expr.get("arg"), env) + "->size())";
        if (op == "bytes_get") return "ail_bytes_get(" + gen_expr(expr.get("a"), env) + ", " + gen_expr(expr.get("b"), env) + ")";
        if (op == "bytes_set") return "ail_bytes_set(" + gen_expr(expr.get("a"), env) + ", " + gen_expr(expr.get("b"), env) + ", static_cast<int64_t>(" + gen_expr(expr.get("c"), env) + "))";
        if (op == "pack") return "ail_pack(" + gen_expr(expr.get("a"), env) + ", static_cast<int64_t>(" + gen_expr(expr.get("b"), env) + "), static_cast<int64_t>(" + gen_expr(expr.get("c"), env) + "))";
        if (op == "unpack") return "ail_unpack(" + gen_expr(expr.get("a"), env) + ", " + gen_expr(expr.get("b"), env) + ", static_cast<int64_t>(" + gen_expr(expr.get("c"), env) + "))";
        if (op == "read_text") return "ail_read_text(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "write_text") return "ail_write_text(" + gen_expr(expr.get("a"), env) + ", " + gen_expr(expr.get("b"), env) + ")";
        if (op == "read_bytes") return "ail_read_bytes(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "write_bytes") return "ail_write_bytes(" + gen_expr(expr.get("a"), env) + ", " + gen_expr(expr.get("b"), env) + ")";
        if (op == "file_exists") return "ail_file_exists(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "hash") return "ail_hash(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "sort") return "ail_sort(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "sort_by") {
            std::string vt = infer_type(expr.get("vec"), env);
            std::string et = (vt == "IntArr") ? std::string("Int") : compound_args(vt)[0];
            const std::string& var = expr.get("var").as_string();
            auto nenv = env;
            nenv[var] = et;
            std::string v = next_tmp("__v"), ks = next_tmp("__key"), i = next_tmp("__i");
            return "([&]() { auto " + v + " = " + gen_expr(expr.get("vec"), env) + "; std::vector<" +
                   cpp_type(infer_type(expr.get("key"), nenv)) + "> " + ks + "; " + ks + ".reserve(" + v + "->size()); for (size_t " +
                   i + " = 0; " + i + " < " + v + "->size(); ++" + i + ") { " + cpp_type(et) + " v_" + cid(var) + " = (*" + v + ")[" + i +
                   "]; " + ks + ".push_back(" + gen_expr(expr.get("key"), nenv) + "); } ail_sort_by_keys(" + v + ", " + ks + "); })()";
        }
        if (op == "call") {
            return gen_call(expr.get("fn").as_string(), expr.has("args") ? &expr.get("args") : nullptr, "__depth + 1", env);
        }
        if (op == "print") return "ail_print(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "void_lit") return "((void)0)";
        if (op == "for" || op == "forr" || op == "while" || op == "when" || op == "cset" ||
            op == "sb_push" || op == "sb_fmt" || op == "break" || op == "continue") {
            std::ostringstream oss;
            oss << "([&]() { ";
            emit_stmt(expr, env, oss, "");
            oss << " })()";
            return oss.str();
        }
        throw ValidationError("Codegen unsupported expr op: " + op);
    }

    // Condition and bindings of one match arm; returns the environment of its body
    std::map<std::string, std::string> match_arm(const JsonValue& arm, const std::string& tt, const std::string& mtmp,
                                                 const std::map<std::string, std::string>& env,
                                                 std::string& cond, std::string& binds_code) {
        auto nenv = env;
        cond = "true";
        const auto& pat = arm.get("pat");
        const std::string& pk = pat.get("kind").as_string();
        if (pk == "_") {
            cond = "true";
        } else if (pk == "var") {
            nenv[pat.get("name").as_string()] = tt;
            binds_code = "auto v_" + cid(pat.get("name").as_string()) + " = " + mtmp + "; ";
        } else if (pk == "none") {
            cond = "!" + mtmp + ".has_value()";
        } else if (pk == "lit") {
            std::string lt = resolve_t(pat.get("type").as_string());
            const auto& pv = pat.get("value");
            std::string lit_s = (lt == "Bool") ? (pv.as_bool() ? "true" : "false")
                                : (lt == "Str" ? escape_str(pv.as_string()) : int_literal(pv.as_int()));
            cond = "(" + mtmp + " == " + lit_s + ")";
        } else if (pk == "ctor") {
            const std::string& cname = pat.get("name").as_string();
            const auto& bs = pat.get("binds").as_array();
            if (cname == "some") {
                cond = mtmp + ".has_value()";
                std::string bn = bs[0].as_string();
                nenv[bn] = compound_args(tt)[0];
                binds_code = "auto v_" + cid(bn) + " = *" + mtmp + "; ";
            } else if (cname == "ok" || cname == "err") {
                cond = (cname == "ok") ? mtmp + ".is_ok" : "!" + mtmp + ".is_ok";
                std::string bn = bs[0].as_string();
                auto ra = compound_args(tt);
                nenv[bn] = (cname == "ok") ? ra[0] : ra[1];
                binds_code = "auto v_" + cid(bn) + " = " + mtmp + "." + (cname == "ok" ? "ok_val()" : "err_val()") + "; ";
            } else {
                std::string vn = cname;
                size_t sep = cname.find("::");
                if (sep != std::string::npos) vn = cname.substr(sep + 2);
                const auto& vs = enum_variants_.at(tt);
                size_t tag = 0;
                std::vector<std::string> vts;
                for (size_t vi = 0; vi < vs.size(); ++vi) if (vs[vi].first == vn) { tag = vi; vts = vs[vi].second; break; }
                cond = "(" + mtmp + ".tag == " + std::to_string(tag) + ")";
                for (size_t bi = 0; bi < bs.size(); ++bi) {
                    std::string bn = bs[bi].as_string();
                    if (bn == "_") continue;
                    nenv[bn] = vts[bi];
                    binds_code += "auto v_" + cid(bn) + " = std::get<" + std::to_string(bi) + ">(std::get<" + std::to_string(tag + 1) + ">(" + mtmp + ".data)); ";
                }
            }
        }
        return nenv;
    }

    // Does expr leave the enclosing C++ statement by break, continue or `?`? Such code cannot sit in a lambda.
    static bool has_jump(const JsonValue& expr, bool in_loop = false) {
        if (expr.is_array()) {
            for (const auto& x : expr.as_array()) if (has_jump(x, in_loop)) return true;
            return false;
        }
        if (!expr.is_object()) return false;
        if (expr.has("op") && expr.get("op").is_string()) {
            const std::string& op = expr.get("op").as_string();
            if (op == "try_unwrap") return true;
            if (op == "break" || op == "continue") return !in_loop;
            if (op == "for" || op == "forr") {  // the range belongs to the outer loop
                return has_jump(expr.get("start"), in_loop) || has_jump(expr.get("end"), in_loop) ||
                       (op == "forr" && has_jump(expr.get("step"), in_loop)) || has_jump(expr.get("body"), true);
            }
            if (op == "while") in_loop = true;
        }
        for (const auto& [_, v] : expr.as_object()) if (has_jump(v, in_loop)) return true;
        return false;
    }

    // Operations that emit_stmt and emit_assign_expr write as C++ statements, so a jump may sit inside them
    static bool is_structural(const std::string& op) {
        static const std::set<std::string> ops = {"let", "seq", "if", "when", "while", "for", "forr", "match", "set", "defer_scope",
                                                  "try_unwrap", "break", "continue", "and", "or", "sort_by"};
        return ops.count(op) > 0;
    }

    // Moves the operands that jump, and those evaluated before them, to variables declared in `out`.
    void lift_operands(std::vector<JsonValue>& operands, std::map<std::string, std::string>& env,
                       std::ostringstream& out, const std::string& ind) {
        size_t last = operands.size();
        while (last > 0 && !has_jump(operands[last - 1])) --last;
        bool rebinds = false;
        for (const auto& o : operands) has_effect(o, rebinds);
        for (size_t i = 0; i < last; ++i) {
            JsonValue o = lift(operands[i], env, out, ind);
            if (i + 1 < last && !is_fixed(o, rebinds)) {
                const std::string name = next_tmp("__ord");
                out << ind << "auto v_" << cid(name) << " = " << gen_expr(o, env) << ";\n";
                env[name] = infer_type(o, env);
                o = var_ref(name);
            }
            operands[i] = std::move(o);
        }
    }

    static JsonValue var_ref(const std::string& name) {
        JsonObject v;
        v["op"] = JsonValue(std::string("var"));
        v["name"] = JsonValue(name);
        return JsonValue(std::move(v));
    }

    // An expression with the value of expr that has no jump; the statements it needs first go to `out`.
    JsonValue lift(const JsonValue& expr, std::map<std::string, std::string>& env, std::ostringstream& out, const std::string& ind) {
        if (!has_jump(expr)) return expr;
        const std::string& op = expr.get("op").as_string();
        if (is_structural(op)) {
            const std::string t = infer_type(expr, env);
            if (t == "Void") {
                emit_stmt(expr, env, out, ind);
                JsonObject v;
                v["op"] = JsonValue(std::string("void_lit"));
                return JsonValue(std::move(v));
            }
            const std::string name = next_tmp("__val");
            out << ind << cpp_type(t) << " v_" << cid(name) << "{};\n";
            emit_assign_expr(expr, "v_" + cid(name), env, out, ind);
            env[name] = t;
            return var_ref(name);
        }
        JsonObject lifted = expr.as_object();
        const auto* fields = operand_fields(op);
        const char* list = fields ? nullptr : operand_list(op);
        std::vector<JsonValue> operands;
        if (list && expr.has(list)) {
            operands = expr.get(list).as_array();
            lift_operands(operands, env, out, ind);
            lifted[list] = JsonValue(JsonArray(operands.begin(), operands.end()));
            return JsonValue(std::move(lifted));
        }
        std::vector<std::string> names;
        if (fields) names.assign(fields->begin(), fields->end());
        else for (const auto& [k, v] : expr.as_object()) if (v.is_object() && v.has("op")) names.push_back(k);
        for (const auto& n : names) operands.push_back(expr.get(n));
        lift_operands(operands, env, out, ind);
        for (size_t i = 0; i < names.size(); ++i) lifted[names[i]] = operands[i];
        return JsonValue(std::move(lifted));
    }

    // gen_expr for an expression that may jump
    std::string gen_lifted(const JsonValue& expr, const std::map<std::string, std::string>& env, std::ostringstream& out, const std::string& ind) {
        if (!has_jump(expr)) return gen_expr(expr, env);
        auto nenv = env;
        const JsonValue e = lift(expr, nenv, out, ind);
        return gen_expr(e, nenv);
    }

    // `(? arg)`: leaves the function when arg has no value; returns the C++ expression of the value
    std::string emit_try(const JsonValue& expr, const std::map<std::string, std::string>& env, std::ostringstream& out, const std::string& ind) {
        const std::string tname = next_tmp("__try");
        const std::string arg = gen_lifted(expr.get("arg"), env, out, ind);
        out << ind << "auto " << tname << " = " << arg << ";\n";
        if (is_compound_of(infer_type(expr.get("arg"), env), "Opt")) {
            out << ind << "if (!" << tname << ".has_value()) return std::nullopt;\n";
            return "*" + tname;
        }
        out << ind << "if (!" << tname << ".is_ok) return " << cpp_type(cur_ret_type_) << "::err(" << tname << ".err_val());\n";
        return tname + ".ok_val()";
    }

    // match as statements; the result goes to dst_var unless it is empty
    void emit_match(const JsonValue& expr, const std::string& dst_var, const std::map<std::string, std::string>& env,
                    std::ostringstream& out, const std::string& ind) {
        const std::string tt = infer_type(expr.get("target"), env);
        const std::string mtmp = next_tmp("__m"), done = next_tmp("__done"), in2 = ind + "    ", in3 = in2 + "    ";
        out << ind << "{\n";
        const std::string target = gen_lifted(expr.get("target"), env, out, in2);
        out << in2 << "auto " << mtmp << " = " << target << ";\n";
        for (const auto& arm : expr.get("arms").as_array()) {
            std::string cond, binds;
            const auto nenv = match_arm(arm, tt, mtmp, env, cond, binds);
            out << in2 << "if (" << cond << ") {\n";
            if (!binds.empty()) out << in3 << binds << "\n";
            if (arm.has("guard")) {
                const std::string guard = gen_lifted(arm.get("guard"), nenv, out, in3);
                out << in3 << "if (" << guard << ") {\n";
            }
            if (dst_var.empty()) emit_stmt(arm.get("body"), nenv, out, in3);
            else emit_assign_expr(arm.get("body"), dst_var, nenv, out, in3);
            out << in3 << "goto " << done << ";\n";
            if (arm.has("guard")) out << in3 << "}\n";
            out << in2 << "}\n";
        }
        out << in2 << "throw std::runtime_error(\"Match exhausted\");\n" << in2 << done << ":;\n" << ind << "}\n";
    }

    // Flat statement emission (avoids nested lambdas for blocks/loops and supports zero-cost '?' & defer)
    void emit_stmt(const JsonValue& expr, const std::map<std::string, std::string>& env,
                   std::ostringstream& out, const std::string& ind) {
        const std::string& op = expr.get("op").as_string();
        if (op == "void_lit") return;
        if (!is_structural(op) && has_jump(expr)) {
            auto nenv = env;
            out << ind << "{\n";
            const JsonValue e = lift(expr, nenv, out, ind + "    ");
            emit_stmt(e, nenv, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        if (op == "try_unwrap" || op == "and" || op == "or") {
            out << ind << "{\n";
            const std::string v = gen_lifted(expr, env, out, ind + "    ");
            out << ind << "    (void)(" << v << ");\n" << ind << "}\n";
            return;
        }
        if (op == "sort_by" && has_jump(expr)) {
            const std::string vt = infer_type(expr.get("vec"), env);
            const std::string et = (vt == "IntArr") ? std::string("Int") : compound_args(vt)[0];
            const std::string v = next_tmp("__v"), ks = next_tmp("__key"), x = next_tmp("__i"), var = "v_" + cid(expr.get("var").as_string());
            const std::string in2 = ind + "    ", in3 = in2 + "    ";
            auto nenv = env;
            nenv[expr.get("var").as_string()] = et;
            out << ind << "{\n";
            const std::string vec = gen_lifted(expr.get("vec"), env, out, in2);
            out << in2 << "auto " << v << " = " << vec << ";\n";
            out << in2 << "std::vector<" << cpp_type(infer_type(expr.get("key"), nenv)) << "> " << ks << ";\n";
            out << in2 << "for (size_t " << x << " = 0; " << x << " < " << v << "->size(); ++" << x << ") {\n";
            out << in3 << cpp_type(et) << " " << var << " = (*" << v << ")[" << x << "];\n";
            const std::string key = gen_lifted(expr.get("key"), nenv, out, in3);
            out << in3 << ks << ".push_back(" << key << ");\n" << in2 << "}\n";
            out << in2 << "ail_sort_by_keys(" << v << ", " << ks << ");\n" << ind << "}\n";
            return;
        }
        if (op == "break") { out << ind << "break;\n"; return; }
        if (op == "continue") { out << ind << "continue;\n"; return; }
        if (op == "defer_scope") {
            std::string dname = next_tmp("__defer");
            out << ind << "{\n";
            out << ind << "    auto " << dname << " = ail_make_defer([&]() { ";
            emit_stmt(expr.get("defer"), env, out, "");
            out << " });\n";
            emit_stmt(expr.get("body"), env, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        if (op == "set" && has_jump(expr.get("value"))) {
            const std::string tmp = next_tmp("__set");
            out << ind << "{\n" << ind << "    " << cpp_type(infer_type(expr.get("value"), env)) << " " << tmp << "{};\n";
            emit_assign_expr(expr.get("value"), tmp, env, out, ind + "    ");
            out << ind << "    v_" << cid(expr.get("name").as_string()) << " = std::move(" << tmp << ");\n" << ind << "}\n";
            return;
        }
        if (op == "set") {
            out << ind << "v_" << cid(expr.get("name").as_string()) << " = " << gen_expr(expr.get("value"), env) << ";\n";
            return;
        }
        if (op == "cset") {
            out << ind << "v_" << cid(expr.get("name").as_string()) << " " << expr.get("kind").as_string()
                << " " << gen_expr(expr.get("value"), env) << ";\n";
            return;
        }
        if (op == "sb_push") {
            out << ind << "*(" << gen_expr(expr.get("sb"), env) << ") += " << gen_expr(expr.get("str"), env) << ";\n";
            return;
        }
        if (op == "sb_fmt") {
            emit_sb_fmt_stmts(gen_expr(expr.get("sb"), env), expr.get("pattern").as_string(),
                              expr.get("args").as_array(), env, out, ind);
            return;
        }
        if (op == "when") {
            const std::string cond = gen_lifted(expr.get("cond"), env, out, ind);
            out << ind << "if (" << cond << ") {\n";
            emit_stmt(expr.get("body"), env, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        if (op == "if") {
            const std::string cond = gen_lifted(expr.get("cond"), env, out, ind);
            out << ind << "if (" << cond << ") {\n";
            emit_stmt(expr.get("then"), env, out, ind + "    ");
            out << ind << "} else {\n";
            emit_stmt(expr.get("else"), env, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        if (op == "match") { emit_match(expr, "", env, out, ind); return; }
        if (op == "while") {
            if (has_jump(expr.get("cond"))) {
                out << ind << "while (true) {\n";
                const std::string cond = gen_lifted(expr.get("cond"), env, out, ind + "    ");
                out << ind << "    if (!(" << cond << ")) break;\n";
            } else {
                out << ind << "while (" << gen_expr(expr.get("cond"), env) << ") {\n";
            }
            emit_stmt(expr.get("body"), env, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        if (op == "for") {
            const std::string& vname = expr.get("var").as_string();
            std::string end_var = next_tmp("__end");
            auto nenv = env;
            std::vector<JsonValue> range = {expr.get("start"), expr.get("end")};
            if (op == "forr") range.push_back(expr.get("step"));
            lift_operands(range, nenv, out, ind);
            const auto renv = nenv;
            nenv[vname] = "Int";
            out << ind << "for (int64_t v_" << cid(vname) << " = " << gen_expr(range[0], renv)
                << ", " << end_var << " = " << gen_expr(range[1], renv)
                << "; v_" << cid(vname) << " < " << end_var << "; ++v_" << cid(vname) << ") {\n";
            emit_stmt(expr.get("body"), nenv, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        if (op == "forr") {
            const std::string& vname = expr.get("var").as_string();
            std::string end_var = next_tmp("__end");
            std::string step_var = next_tmp("__step");
            auto nenv = env;
            std::vector<JsonValue> range = {expr.get("start"), expr.get("end")};
            if (op == "forr") range.push_back(expr.get("step"));
            lift_operands(range, nenv, out, ind);
            const auto renv = nenv;
            nenv[vname] = "Int";
            out << ind << "for (int64_t v_" << cid(vname) << " = " << gen_expr(range[0], renv)
                << ", " << end_var << " = " << gen_expr(range[1], renv)
                << ", " << step_var << " = " << gen_expr(range[2], renv)
                << "; (" << step_var << " >= 0 ? v_" << cid(vname) << " <= " << end_var
                << " : v_" << cid(vname) << " >= " << end_var << "); v_" << cid(vname) << " += " << step_var << ") {\n";
            emit_stmt(expr.get("body"), nenv, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        if (op == "seq") {
            for (const auto& s : expr.get("steps").as_array()) emit_stmt(s, env, out, ind);
            return;
        }
        if (op == "let") {
            const std::string& name = expr.get("name").as_string();
            const auto& val_expr = expr.get("value");
            std::string vt = infer_type(val_expr, env);
            auto nenv = env;
            nenv[name] = vt;
            out << ind << "{\n";
            if (val_expr.is_object() && val_expr.get("op").as_string() == "try_unwrap") {
                const std::string v = emit_try(val_expr, env, out, ind + "    ");
                out << ind << "    " << cpp_type(vt) << " v_" << cid(name) << " = " << v << ";\n";
            } else {
                std::string ltmp = next_tmp("__lv");
                if (has_jump(val_expr)) {
                    out << ind << "    " << cpp_type(vt) << " " << ltmp << "{};\n";
                    emit_assign_expr(val_expr, ltmp, env, out, ind + "    ");
                } else {
                    out << ind << "    auto " << ltmp << " = " << gen_expr(val_expr, env) << ";\n";
                }
                out << ind << "    " << cpp_type(vt) << " v_" << cid(name) << " = std::move(" << ltmp << ");\n";
            }
            emit_stmt(expr.get("in"), nenv, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        out << ind << "(void)(" << gen_expr(expr, env) << ");\n";
    }

    void emit_assign_expr(const JsonValue& expr, const std::string& dst_var,
                          const std::map<std::string, std::string>& env,
                          std::ostringstream& out, const std::string& ind) {
        const std::string& op = expr.get("op").as_string();
        if (op == "defer_scope") {
            std::string dname = next_tmp("__defer");
            out << ind << "{\n";
            out << ind << "    auto " << dname << " = ail_make_defer([&]() { ";
            emit_stmt(expr.get("defer"), env, out, "");
            out << " });\n";
            emit_assign_expr(expr.get("body"), dst_var, env, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        if (op == "let") {
            const std::string& name = expr.get("name").as_string();
            const auto& val_expr = expr.get("value");
            std::string vt = infer_type(val_expr, env);
            auto nenv = env;
            nenv[name] = vt;
            out << ind << "{\n";
            if (val_expr.is_object() && val_expr.get("op").as_string() == "try_unwrap") {
                const std::string v = emit_try(val_expr, env, out, ind + "    ");
                out << ind << "    " << cpp_type(vt) << " v_" << cid(name) << " = " << v << ";\n";
            } else {
                std::string ltmp = next_tmp("__lv");
                if (has_jump(val_expr)) {
                    out << ind << "    " << cpp_type(vt) << " " << ltmp << "{};\n";
                    emit_assign_expr(val_expr, ltmp, env, out, ind + "    ");
                } else {
                    out << ind << "    auto " << ltmp << " = " << gen_expr(val_expr, env) << ";\n";
                }
                out << ind << "    " << cpp_type(vt) << " v_" << cid(name) << " = std::move(" << ltmp << ");\n";
            }
            emit_assign_expr(expr.get("in"), dst_var, nenv, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        if (op == "seq") {
            const auto& steps = expr.get("steps").as_array();
            for (size_t i = 0; i + 1 < steps.size(); ++i) emit_stmt(steps[i], env, out, ind);
            if (!steps.empty()) emit_assign_expr(steps.back(), dst_var, env, out, ind);
            return;
        }
        if (op == "if") {
            const std::string cond = gen_lifted(expr.get("cond"), env, out, ind);
            out << ind << "if (" << cond << ") {\n";
            emit_assign_expr(expr.get("then"), dst_var, env, out, ind + "    ");
            out << ind << "} else {\n";
            emit_assign_expr(expr.get("else"), dst_var, env, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        if (op == "match") { emit_match(expr, dst_var, env, out, ind); return; }
        if (infer_type(expr, env) == "Void") { emit_stmt(expr, env, out, ind); return; }
        if (op == "try_unwrap") {
            const std::string v = emit_try(expr, env, out, ind);
            out << ind << dst_var << " = " << v << ";\n";
            return;
        }
        if ((op == "and" || op == "or") && has_jump(expr)) {
            emit_assign_expr(expr.get("left"), dst_var, env, out, ind);
            out << ind << "if (" << (op == "and" ? "" : "!") << dst_var << ") {\n";
            emit_assign_expr(expr.get("right"), dst_var, env, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        const std::string value = gen_lifted(expr, env, out, ind);
        out << ind << dst_var << " = " << value << ";\n";
    }

    void emit_type_decls(std::ostringstream& out) const {
        std::map<std::string, int> state;
        std::vector<std::string> order;
        for (const auto& [name, _] : struct_fields_) visit_type_decl(name, state, order);
        for (const auto& [name, _] : enum_variants_) visit_type_decl(name, state, order);

        auto is_ordered = [this](const std::string& t) {
            return is_ordered_type(t, [this](const std::string& n, std::vector<std::string>& ps) { return type_parts(n, ps); });
        };
        for (const auto& name : order) {
            const std::string t = cpp_type(name);
            out << "struct " << t << ";\nbool ail_eq(const " << t << "& a, const " << t << "& b, double tol);\n";
            if (is_ordered(name)) out << "int ail_cmp(const " << t << "& a, const " << t << "& b);\n";
        }
        for (const auto& name : order) {
            if (struct_fields_.count(name)) emit_struct(name, out);
            else emit_enum(name, out);
        }
        // Bodies come after every type is complete
        for (const auto& name : order) {
            const std::string t = cpp_type(name);
            const bool is_struct = struct_fields_.count(name) > 0;
            const size_t n = is_struct ? 0 : enum_variants_.at(name).size();
            out << "bool ail_eq(const " << t << "& a, const " << t << "& b, double tol) {\n    (void)a; (void)b; (void)tol;\n";
            if (is_struct) {
                out << "    return true";
                for (const auto& f : struct_fields_.at(name)) out << " && ail_eq(a.f_" << cid(f.first) << ", b.f_" << cid(f.first) << ", tol)";
                out << ";\n}\n";
            } else {
                out << "    if (a.tag != b.tag) return false;\n    switch (a.tag) {\n";
                for (size_t i = 0; i < n; ++i)
                    out << "        case " << i << ": return ail_eq(std::get<" << i + 1 << ">(a.data), std::get<" << i + 1 << ">(b.data), tol);\n";
                out << "    }\n    return true;\n}\n";
            }
            if (!is_ordered(name)) continue;
            out << "int ail_cmp(const " << t << "& a, const " << t << "& b) {\n    (void)a; (void)b;\n";
            if (is_struct) {
                for (const auto& f : struct_fields_.at(name)) out << "    if (int c = ail_cmp(a.f_" << cid(f.first) << ", b.f_" << cid(f.first) << ")) return c;\n";
            } else {
                out << "    if (a.tag != b.tag) return a.tag < b.tag ? -1 : 1;\n    switch (a.tag) {\n";
                for (size_t i = 0; i < n; ++i)
                    out << "        case " << i << ": return ail_cmp(std::get<" << i + 1 << ">(a.data), std::get<" << i + 1 << ">(b.data));\n";
                out << "    }\n";
            }
            out << "    return 0;\n}\n";
        }
        out << "\n";
    }

    void emit_struct(const std::string& name, std::ostringstream& out) const {
        out << "struct st_" << cid(name) << " {\n";
        for (const auto& f : struct_fields_.at(name)) out << "    " << cpp_type(f.second) << " f_" << cid(f.first) << "{};\n";
        out << "};\ninline void ail_print_any(std::ostream& os, const st_" << cid(name) << "&) { os << \"" << name << "{...}\"; }\n\n";
    }

    void emit_enum(const std::string& name, std::ostringstream& out) const {
        const auto& vs = enum_variants_.at(name);
        out << "struct en_" << cid(name) << " {\n    int32_t tag = 0;\n    std::variant<std::monostate";
        for (const auto& v : vs) {
            out << ", std::tuple<";
            for (size_t i = 0; i < v.second.size(); ++i) { if (i > 0) out << ", "; out << cpp_type(v.second[i]); }
            out << ">";
        }
        out << "> data;\n";
        for (size_t vi = 0; vi < vs.size(); ++vi) {
            out << "    static en_" << cid(name) << " make_" << vi << "(";
            for (size_t i = 0; i < vs[vi].second.size(); ++i) {
                if (i > 0) out << ", ";
                out << cpp_type(vs[vi].second[i]) << " a" << i;
            }
            out << ") { en_" << cid(name) << " r; r.tag = " << vi << "; r.data.template emplace<" << (vi + 1) << ">(";
            for (size_t i = 0; i < vs[vi].second.size(); ++i) { if (i > 0) out << ", "; out << "std::move(a" << i << ")"; }
            out << "); return r; }\n";
        }
        out << "};\ninline void ail_print_any(std::ostream& os, const en_" << cid(name) << "& v) { os << \"" << name << "#\" << v.tag; }\n\n";
    }

public:
    explicit CppCodegen(const JsonValue& prog) : prog_(prog) {}

    std::string generate() {
        fn_returns_.clear();
        extern_params_.clear();
        aliases_.clear();
        struct_fields_.clear();
        enum_variants_.clear();

        if (prog_.has("types") && prog_.get("types").is_object()) {
            for (const auto& [k, v] : prog_.get("types").as_object()) aliases_[k] = canonical_type(v.as_string());
        }
        if (prog_.has("structs") && prog_.get("structs").is_object()) {
            for (const auto& [name, sdef] : prog_.get("structs").as_object()) {
                std::vector<std::pair<std::string, std::string>> fs;
                for (const auto& f : sdef.get("fields").as_array()) {
                    fs.emplace_back(f.get("name").as_string(), resolve_t(f.get("type").as_string()));
                }
                struct_fields_[name] = std::move(fs);
            }
        }
        if (prog_.has("enums") && prog_.get("enums").is_object()) {
            for (const auto& [name, edef] : prog_.get("enums").as_object()) {
                std::vector<std::pair<std::string, std::vector<std::string>>> vs;
                for (const auto& v : edef.get("variants").as_array()) {
                    std::vector<std::string> ts;
                    for (const auto& vt : v.get("types").as_array()) ts.push_back(resolve_t(vt.as_string()));
                    vs.emplace_back(v.get("name").as_string(), std::move(ts));
                }
                enum_variants_[name] = std::move(vs);
            }
        }

        const auto& fns = prog_.get("functions").as_object();
        for (const auto& [name, def] : fns) {
            fn_returns_[name] = resolve_t(def.get("returns").as_string());
        }
        const bool has_externs = prog_.has("externs") && prog_.get("externs").is_object();
        if (has_externs) {
            for (const auto& [name, def] : prog_.get("externs").as_object()) {
                fn_returns_[name] = resolve_t(def.get("returns").as_string());
                std::vector<std::string> pts;
                if (def.has("params"))
                    for (const auto& p : def.get("params").as_array()) pts.push_back(resolve_t(p.get("type").as_string()));
                extern_params_[name] = std::move(pts);
            }
        }

        std::ostringstream out;
        out << "// Auto-generated by Tersel " TERSEL_VERSION " AOT Compiler\n"
            << "#include <algorithm>\n#include <array>\n#include <charconv>\n#include <cmath>\n#include <cstdint>\n"
            << "#include <fstream>\n#include <iostream>\n#include <map>\n#include <memory>\n"
            << "#include <optional>\n#include <random>\n#include <regex>\n#include <set>\n"
            << "#include <sstream>\n#include <stdexcept>\n#include <string>\n#include <tuple>\n"
            << "#include <type_traits>\n#include <utility>\n#include <variant>\n#include <vector>\n\n"
            << "template <typename F> struct AilDefer { F f; ~AilDefer() { f(); } };\n"
            << "template <typename F> AilDefer<F> ail_make_defer(F f) { return AilDefer<F>{std::move(f)}; }\n"
            << "template <typename T> struct AilSlice {\n"
            << "    std::shared_ptr<const std::vector<T>> vec_owner;\n"
            << "    std::shared_ptr<const std::string> str_owner;\n"
            << "    size_t start = 0, len = 0;\n"
            << "    T at(int64_t i) const {\n"
            << "        if (i < 0 || static_cast<size_t>(i) >= len) throw std::runtime_error(\"Slice index out of bounds\");\n"
            << "        if constexpr (!std::is_same_v<T, char>) return (*vec_owner)[start + static_cast<size_t>(i)];\n"
            << "        else return (*str_owner)[start + static_cast<size_t>(i)];\n"
            << "    }\n"
            << "};\n"
            << "template <typename T, typename E> struct AilRes {\n"
            << "    bool is_ok = false;\n"
            << "    std::variant<E, T> data;\n"
            << "    static AilRes ok(T v) { AilRes r; r.is_ok = true; r.data.template emplace<1>(std::move(v)); return r; }\n"
            << "    static AilRes err(E e) { AilRes r; r.is_ok = false; r.data.template emplace<0>(std::move(e)); return r; }\n"
            << "    const T& ok_val() const { return std::get<1>(data); }\n"
            << "    const E& err_val() const { return std::get<0>(data); }\n"
            << "};\n"
            << "// v0.8: value equality for every type (tol is 0 for `==`, 1e-9 in embedded tests) and one total order for\n"
            << "// ordered types. f64: -0.0 equals 0.0, NaN sorts last. Must match vmval_eq / vmval_cmp in vm.hpp.\n"
            << "template <typename T, std::enable_if_t<std::is_arithmetic_v<T>, int> = 0> inline bool ail_eq(T a, T b, double tol) { if constexpr (std::is_floating_point_v<T>) return a == b || std::abs(static_cast<double>(a) - static_cast<double>(b)) <= tol; else { (void)tol; return a == b; } }\n"
            << "inline bool ail_eq(const std::string& a, const std::string& b, double) { return a == b; }\n"
            << "template <typename T> bool ail_eq(const std::shared_ptr<T>& a, const std::shared_ptr<T>& b, double tol);\n"
            << "template <typename T> bool ail_eq(const std::vector<T>& a, const std::vector<T>& b, double tol);\n"
            << "template <typename T, size_t N> bool ail_eq(const std::array<T, N>& a, const std::array<T, N>& b, double tol);\n"
            << "template <typename K, typename V, typename L> bool ail_eq(const std::map<K, V, L>& a, const std::map<K, V, L>& b, double tol);\n"
            << "template <typename T, typename L> bool ail_eq(const std::set<T, L>& a, const std::set<T, L>& b, double tol);\n"
            << "template <typename T> bool ail_eq(const std::optional<T>& a, const std::optional<T>& b, double tol);\n"
            << "template <typename... T> bool ail_eq(const std::tuple<T...>& a, const std::tuple<T...>& b, double tol);\n"
            << "template <typename T> bool ail_eq(const AilSlice<T>& a, const AilSlice<T>& b, double tol);\n"
            << "template <typename T, typename E> bool ail_eq(const AilRes<T, E>& a, const AilRes<T, E>& b, double tol);\n"
            << "template <typename C> inline bool ail_eq_seq(const C& a, const C& b, double tol) { if (a.size() != b.size()) return false; auto j = b.begin(); for (auto i = a.begin(); i != a.end(); ++i, ++j) if (!ail_eq(static_cast<const typename C::value_type&>(*i), static_cast<const typename C::value_type&>(*j), tol)) return false; return true; }\n"
            << "template <typename T> bool ail_eq(const std::shared_ptr<T>& a, const std::shared_ptr<T>& b, double tol) { return (a && b) ? ail_eq(*a, *b, tol) : a == b; }\n"
            << "template <typename T> bool ail_eq(const std::vector<T>& a, const std::vector<T>& b, double tol) { return ail_eq_seq(a, b, tol); }\n"
            << "template <typename T, size_t N> bool ail_eq(const std::array<T, N>& a, const std::array<T, N>& b, double tol) { return ail_eq_seq(a, b, tol); }\n"
            << "template <typename K, typename V, typename L> bool ail_eq(const std::map<K, V, L>& a, const std::map<K, V, L>& b, double tol) { if (a.size() != b.size()) return false; auto j = b.begin(); for (const auto& kv : a) { if (!ail_eq(kv.first, j->first, tol) || !ail_eq(kv.second, j->second, tol)) return false; ++j; } return true; }\n"
            << "template <typename T, typename L> bool ail_eq(const std::set<T, L>& a, const std::set<T, L>& b, double tol) { return ail_eq_seq(a, b, tol); }\n"
            << "template <typename T> bool ail_eq(const std::optional<T>& a, const std::optional<T>& b, double tol) { return (a && b) ? ail_eq(*a, *b, tol) : a.has_value() == b.has_value(); }\n"
            << "template <typename Tp, size_t... I> inline bool ail_eq_tup(const Tp& a, const Tp& b, double tol, std::index_sequence<I...>) { (void)a; (void)b; (void)tol; return (ail_eq(std::get<I>(a), std::get<I>(b), tol) && ...); }\n"
            << "template <typename... T> bool ail_eq(const std::tuple<T...>& a, const std::tuple<T...>& b, double tol) { return ail_eq_tup(a, b, tol, std::index_sequence_for<T...>{}); }\n"
            << "template <typename T> bool ail_eq(const AilSlice<T>& a, const AilSlice<T>& b, double tol) { if (a.len != b.len) return false; for (size_t i = 0; i < a.len; ++i) if (!ail_eq(a.at(static_cast<int64_t>(i)), b.at(static_cast<int64_t>(i)), tol)) return false; return true; }\n"
            << "template <typename T, typename E> bool ail_eq(const AilRes<T, E>& a, const AilRes<T, E>& b, double tol) { return a.is_ok == b.is_ok && (a.is_ok ? ail_eq(a.ok_val(), b.ok_val(), tol) : ail_eq(a.err_val(), b.err_val(), tol)); }\n"
            << "template <typename T, std::enable_if_t<std::is_arithmetic_v<T>, int> = 0> inline int ail_cmp(T a, T b) { if (a < b) return -1; if (b < a) return 1; if constexpr (std::is_floating_point_v<T>) return static_cast<int>(std::isnan(a)) - static_cast<int>(std::isnan(b)); else return 0; }\n"
            << "inline int ail_cmp(const std::string& a, const std::string& b) { return a.compare(b); }\n"
            << "template <typename T> int ail_cmp(const std::optional<T>& a, const std::optional<T>& b);\n"
            << "template <typename... T> int ail_cmp(const std::tuple<T...>& a, const std::tuple<T...>& b);\n"
            << "template <typename T> int ail_cmp(const std::optional<T>& a, const std::optional<T>& b) { return (a && b) ? ail_cmp(*a, *b) : static_cast<int>(a.has_value()) - static_cast<int>(b.has_value()); }\n"
            << "template <typename Tp, size_t... I> inline int ail_cmp_tup(const Tp& a, const Tp& b, std::index_sequence<I...>) { (void)a; (void)b; int c = 0; (void)(((c = ail_cmp(std::get<I>(a), std::get<I>(b))) != 0) || ...); return c; }\n"
            << "template <typename... T> int ail_cmp(const std::tuple<T...>& a, const std::tuple<T...>& b) { return ail_cmp_tup(a, b, std::index_sequence_for<T...>{}); }\n"
            << "template <typename T> struct AilLess { bool operator()(const T& a, const T& b) const { if constexpr (std::is_integral_v<T>) return a < b; else if constexpr (std::is_floating_point_v<T>) return a < b || (std::isnan(b) && !std::isnan(a)); else return ail_cmp(a, b) < 0; } };\n"
            << "template <typename T> struct AilGreater { bool operator()(const T& a, const T& b) const { return AilLess<T>{}(b, a); } };\n"
            << "template <typename T> inline void ail_sort(const std::shared_ptr<std::vector<T>>& v) { std::sort(v->begin(), v->end(), AilLess<T>{}); }\n"
            << "template <typename T, typename K> inline void ail_sort_by_keys(const std::shared_ptr<std::vector<T>>& v, const std::vector<K>& ks) { std::vector<size_t> idx(ks.size()); for (size_t i = 0; i < idx.size(); ++i) idx[i] = i; std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) { return AilLess<K>{}(ks[a], ks[b]); }); std::vector<T> src = std::move(*v); v->clear(); v->reserve(src.size()); for (size_t i : idx) v->push_back(std::move(src[i])); }\n"
            << "template <typename T> inline void ail_heap_push(const std::shared_ptr<std::vector<T>>& v, T x) { v->push_back(std::move(x)); std::push_heap(v->begin(), v->end(), AilGreater<T>{}); }\n"
            << "template <typename T> inline T ail_heap_pop(const std::shared_ptr<std::vector<T>>& v) { if (v->empty()) throw std::runtime_error(\"heap_pop on empty Vec\"); std::pop_heap(v->begin(), v->end(), AilGreater<T>{}); T x = std::move(v->back()); v->pop_back(); return x; }\n"
            << "template <typename K, typename V, typename L> inline std::shared_ptr<std::vector<K>> ail_keys(const std::shared_ptr<std::map<K, V, L>>& m) { auto r = std::make_shared<std::vector<K>>(); r->reserve(m->size()); for (const auto& kv : *m) r->push_back(kv.first); return r; }\n"
            << "template <typename T, typename L> inline std::shared_ptr<std::vector<T>> ail_keys(const std::shared_ptr<std::set<T, L>>& s) { return std::make_shared<std::vector<T>>(s->begin(), s->end()); }\n"
            << "inline std::optional<int64_t> ail_parse_int(const std::string& s) { int64_t n = 0; const char* e = s.data() + s.size(); auto r = std::from_chars(s.data(), e, n); if (r.ec != std::errc() || r.ptr != e) return std::nullopt; return n; }\n"
            << "inline std::shared_ptr<std::vector<int64_t>> ail_arr_new(int64_t sz, int64_t init) { if (sz < 0) throw std::runtime_error(\"Negative array size\"); return std::make_shared<std::vector<int64_t>>(static_cast<size_t>(sz), init); }\n"
            << "template <typename T> inline std::shared_ptr<std::vector<T>> ail_vec_new(int64_t sz, T init) { if (sz < 0) throw std::runtime_error(\"Negative vec size\"); return std::make_shared<std::vector<T>>(static_cast<size_t>(sz), init); }\n"
            << "template <typename T> inline T ail_vec_pop(const std::shared_ptr<std::vector<T>>& v) { if (v->empty()) throw std::runtime_error(\"vec_pop on empty Vec\"); T x = std::move(v->back()); v->pop_back(); return x; }\n"
            << "template <typename C> inline auto ail_arr_get(const std::shared_ptr<C>& a, int64_t i) { if (i < 0 || static_cast<size_t>(i) >= a->size()) throw std::runtime_error(\"Array index out of bounds\"); return (*a)[static_cast<size_t>(i)]; }\n"
            << "template <typename C> inline decltype(auto) ail_arr_ref(const std::shared_ptr<C>& a, int64_t i) { if (i < 0 || static_cast<size_t>(i) >= a->size()) throw std::runtime_error(\"Array index out of bounds\"); return static_cast<const C&>(*a)[static_cast<size_t>(i)]; }\n"
            << "template <typename C, typename V> inline void ail_arr_set(const std::shared_ptr<C>& a, int64_t i, V v) { if (i < 0 || static_cast<size_t>(i) >= a->size()) throw std::runtime_error(\"Array index out of bounds\"); (*a)[static_cast<size_t>(i)] = v; }\n"
            << "template <typename T> inline AilSlice<T> ail_slice_of(const std::shared_ptr<std::vector<T>>& v, int64_t s, int64_t e) { if (s < 0) s = 0; if (e < s) e = s; if (static_cast<size_t>(e) > v->size()) e = static_cast<int64_t>(v->size()); return AilSlice<T>{v, nullptr, static_cast<size_t>(s), static_cast<size_t>(e - s)}; }\n"
            << "inline AilSlice<char> ail_strv(const std::string& s, int64_t st, int64_t en) { if (st < 0) st = 0; if (en < st) en = st; if (static_cast<size_t>(en) > s.size()) en = static_cast<int64_t>(s.size()); return AilSlice<char>{nullptr, std::make_shared<std::string>(s), static_cast<size_t>(st), static_cast<size_t>(en - st)}; }\n"
            << "template <typename K, typename V, typename L> inline std::optional<V> ail_map_get(const std::shared_ptr<std::map<K, V, L>>& m, const K& k) { auto it = m->find(k); if (it == m->end()) return std::nullopt; return it->second; }\n"
            << "template <typename T> inline T ail_div(T a, T b) { if (b == T(0)) throw std::runtime_error(\"Division by zero\"); return static_cast<T>(a / b); }\n"
            << "template <typename T> inline T ail_mod(T a, T b) { if (b == T(0)) throw std::runtime_error(\"Modulo by zero\"); return static_cast<T>(a % b); }\n"
            << "template <typename T> inline std::tuple<T, T> ail_divmod(T a, T b) { if (b == T(0)) throw std::runtime_error(\"Division by zero\"); return {static_cast<T>(a / b), static_cast<T>(a % b)}; }\n"
            << "inline int64_t ail_popcnt(uint64_t u) { int64_t c=0; while(u){c+=int64_t(u&1ULL);u>>=1;} return c; }\n"
            << "inline int64_t ail_clz(uint64_t u) { if(u==0)return 64; int64_t c=0; while((u&(1ULL<<63))==0){++c;u<<=1;} return c; }\n"
            << "inline int64_t ail_pow(int64_t a, int64_t b) { if (b < 0) throw std::runtime_error(\"Negative exponent for Int pow\"); uint64_t r=1, x=static_cast<uint64_t>(a); for(;b>0;b>>=1,x*=x) if(b&1) r*=x; return static_cast<int64_t>(r); }\n"
            << "template <typename T> inline T ail_clamp(T v, T lo, T hi) { return std::max(lo, std::min(v, hi)); }\n"
            << "inline int64_t ail_shift(int64_t n) { if (n < 0 || n > 63) throw std::runtime_error(\"Shift amount out of range (0..63)\"); return n; }\n"
            << "using AilBytes = std::shared_ptr<std::vector<uint8_t>>;\n"
            << "inline AilBytes ail_bytes_new(int64_t n) { if (n < 0) throw std::runtime_error(\"Negative bytes size\"); return std::make_shared<std::vector<uint8_t>>(static_cast<size_t>(n), 0); }\n"
            << "inline uint8_t ail_bytes_get(const AilBytes& a, int64_t i) { if (i < 0 || static_cast<size_t>(i) >= a->size()) throw std::runtime_error(\"Bytes index out of bounds\"); return (*a)[static_cast<size_t>(i)]; }\n"
            << "inline void ail_bytes_set(const AilBytes& a, int64_t i, int64_t v) { if (i < 0 || static_cast<size_t>(i) >= a->size()) throw std::runtime_error(\"Bytes index out of bounds\"); (*a)[static_cast<size_t>(i)] = static_cast<uint8_t>(v); }\n"
            << "inline size_t ail_pack_size(const std::string& f) { if (f==\"u8\"||f==\"i8\") return 1; if (f==\"u16\"||f==\"i16\") return 2; if (f==\"u32\"||f==\"i32\") return 4; if (f==\"u64\"||f==\"i64\") return 8; throw std::runtime_error(\"pack/unpack: unknown format '\" + f + \"'\"); }\n"
            << "inline double ail_pow(double a, double b) { return std::pow(a, b); }\n"
            << "inline double ail_sqrt(double a) { if (a < 0.0) throw std::runtime_error(\"sqrt of negative number\"); return std::sqrt(a); }\n"
            << "inline std::string ail_upper(std::string s) { for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c))); return s; }\n"
            << "inline std::string ail_lower(std::string s) { for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }\n"
            << "inline std::string ail_trim(const std::string& s) { size_t b=0, e=s.size(); while(b<e&&std::isspace(static_cast<unsigned char>(s[b])))++b; while(e>b&&std::isspace(static_cast<unsigned char>(s[e-1])))--e; return s.substr(b, e-b); }\n"
            << "inline std::string ail_str_at(const std::string& s, int64_t i) { if (i < 0 || static_cast<size_t>(i) >= s.size()) throw std::runtime_error(\"String index out of bounds\"); return std::string(1, s[static_cast<size_t>(i)]); }\n"
            << "inline std::string ail_slice(const std::string& s, int64_t a, int64_t b) { if (a < 0 || b < a || static_cast<size_t>(b) > s.size()) throw std::runtime_error(\"String slice out of bounds\"); return s.substr(a, b - a); }\n"
            << "inline std::string ail_replace(std::string s, const std::string& o, const std::string& n) { if (o.empty()) return s; size_t p=0; while((p=s.find(o,p))!=std::string::npos){s.replace(p,o.size(),n);p+=n.size();} return s; }\n"
            << "inline std::string ail_ftos(double d) { std::ostringstream oss; oss << d; return oss.str(); }\n"
            << "inline std::string ail_pad_int(int64_t v, int w) { std::string s = std::to_string(v); if (v >= 0 && static_cast<int>(s.size()) < w) s.insert(0, static_cast<size_t>(w) - s.size(), '0'); return s; }\n"
            << "inline std::string ail_from_cstr(const char* p) { return p ? std::string(p) : std::string(); }\n"
            << "inline bool ail_print(const std::string& s) { std::cout << s << \"\\n\"; return true; }\n"
            << "inline std::shared_ptr<std::vector<std::string>> ail_scan_lines(const std::string& s) { auto r = std::make_shared<std::vector<std::string>>(); size_t st=0; while(st<=s.size()){size_t p=s.find('\\n',st); if(p==std::string::npos){if(st<s.size()){auto l=s.substr(st);if(!l.empty()&&l.back()=='\\r')l.pop_back();r->push_back(std::move(l));}break;} auto l=s.substr(st,p-st);if(!l.empty()&&l.back()=='\\r')l.pop_back();r->push_back(std::move(l));st=p+1;} return r; }\n"
            << "inline bool ail_is_space(char c) { return c==' '||(c>='\\t'&&c<='\\r'); }\n"
            << "inline std::shared_ptr<std::vector<std::string>> ail_fields(const std::string& s, const std::string& sep) { auto r = std::make_shared<std::vector<std::string>>(); const char* b=s.data(); const size_t n=s.size(); if(sep.empty()){for(size_t i=0;i<n;){while(i<n&&ail_is_space(b[i]))++i;size_t st=i;while(i<n&&!ail_is_space(b[i]))++i;if(i>st)r->emplace_back(b+st,i-st);}return r;} if(sep.size()==1){const char c=sep[0];r->reserve(1+std::count(s.begin(),s.end(),c));size_t st=0;for(size_t i=0;i<n;++i)if(b[i]==c){r->emplace_back(b+st,i-st);st=i+1;}r->emplace_back(b+st,n-st);return r;} size_t st=0;while(true){size_t p=s.find(sep,st);if(p==std::string::npos){r->emplace_back(b+st,n-st);break;}r->emplace_back(b+st,p-st);st=p+sep.size();} return r; }\n"
            << "inline std::shared_ptr<std::vector<std::string>> ail_split(const std::string& s, const std::string& sep) { if (sep.empty()) throw std::runtime_error(\"split: empty separator (use fields for whitespace)\"); return ail_fields(s, sep); }\n"
            << "inline std::string ail_join(const std::shared_ptr<std::vector<std::string>>& v, const std::string& sep) { std::string o; for(size_t i=0;i<v->size();++i){if(i>0)o+=sep;o+=(*v)[i];} return o; }\n"
            << "inline std::optional<std::string> ail_re_find(const std::string& pat, const std::string& s) { std::smatch m; if (std::regex_search(s, m, std::regex(pat))) return m[0].str(); return std::nullopt; }\n"
            << "inline std::shared_ptr<std::vector<uint8_t>> ail_pack(const std::string& fmt, int64_t v, int64_t big) { size_t n=ail_pack_size(fmt); auto r=std::make_shared<std::vector<uint8_t>>(n); uint64_t u=static_cast<uint64_t>(v); for(size_t i=0;i<n;++i){size_t sh=big?(n-1-i)*8:i*8;(*r)[i]=static_cast<uint8_t>((u>>sh)&0xFF);} return r; }\n"
            << "inline int64_t ail_unpack(const std::string& fmt, const std::shared_ptr<std::vector<uint8_t>>& bs, int64_t big) { size_t n=ail_pack_size(fmt); if (bs->size() < n) throw std::runtime_error(\"unpack: insufficient bytes\"); uint64_t u=0; for(size_t i=0;i<n;++i){size_t sh=big?(n-1-i)*8:i*8;u|=static_cast<uint64_t>((*bs)[i])<<sh;} if(fmt==\"i8\")return static_cast<int8_t>(u); if(fmt==\"i16\")return static_cast<int16_t>(u); if(fmt==\"i32\")return static_cast<int32_t>(u); return static_cast<int64_t>(u); }\n"
            << "inline AilRes<std::string, std::string> ail_read_text(const std::string& p) { std::ifstream f(p); if(!f) return AilRes<std::string, std::string>::err(\"Cannot open file\"); std::ostringstream ss; ss<<f.rdbuf(); return AilRes<std::string, std::string>::ok(ss.str()); }\n"
            << "inline AilRes<bool, std::string> ail_write_text(const std::string& p, const std::string& s) { std::ofstream f(p); if(!f) return AilRes<bool, std::string>::err(\"Cannot write file\"); f<<s; return AilRes<bool, std::string>::ok(true); }\n"
            << "inline AilRes<std::shared_ptr<std::vector<uint8_t>>, std::string> ail_read_bytes(const std::string& p) { std::ifstream f(p, std::ios::binary); if(!f) return AilRes<std::shared_ptr<std::vector<uint8_t>>, std::string>::err(\"Cannot open binary file\"); return AilRes<std::shared_ptr<std::vector<uint8_t>>, std::string>::ok(std::make_shared<std::vector<uint8_t>>(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>())); }\n"
            << "inline AilRes<bool, std::string> ail_write_bytes(const std::string& p, const std::shared_ptr<std::vector<uint8_t>>& d) { std::ofstream f(p, std::ios::binary); if(!f) return AilRes<bool, std::string>::err(\"Cannot write binary file\"); f.write(reinterpret_cast<const char*>(d->data()), static_cast<std::streamsize>(d->size())); return AilRes<bool, std::string>::ok(true); }\n"
            << "inline bool ail_file_exists(const std::string& p) { std::ifstream f(p); return f.good(); }\n"
            << "inline int64_t ail_hash(const std::string& s) { uint64_t h=14695981039346656037ULL; for(unsigned char c:s){h^=c;h*=1099511628211ULL;} return static_cast<int64_t>(h); }\n"
            << "inline int64_t ail_hash(int64_t v) { uint64_t h=14695981039346656037ULL, x=static_cast<uint64_t>(v); for(int i=0;i<8;++i){h^=(x&0xFF);h*=1099511628211ULL;x>>=8;} return static_cast<int64_t>(h); }\n"
            << "inline int64_t ail_hash(const std::shared_ptr<std::vector<uint8_t>>& d) { uint64_t h=14695981039346656037ULL; for(uint8_t c:*d){h^=c;h*=1099511628211ULL;} return static_cast<int64_t>(h); }\n"
            << "template <typename T> inline void ail_print_any(std::ostream& os, const T& v) { os << v; }\n"
            << "template <typename T> inline void ail_print_any(std::ostream& os, const std::optional<T>& v) { if(v) os<<\"some(...)\"; else os<<\"none\"; }\n"
            << "template <typename T, typename E> inline void ail_print_any(std::ostream& os, const AilRes<T, E>& v) { os<<(v.is_ok?\"ok\":\"err\"); }\n"
            << "template <typename T> inline void ail_print_any(std::ostream& os, const std::shared_ptr<std::vector<T>>& v) { os<<\"Vec(len=\"<<v->size()<<\")\"; }\n"
            << "template <typename K, typename V, typename L> inline void ail_print_any(std::ostream& os, const std::shared_ptr<std::map<K, V, L>>& v) { os<<\"Map(len=\"<<v->size()<<\")\"; }\n"
            << "template <typename T, typename L> inline void ail_print_any(std::ostream& os, const std::shared_ptr<std::set<T, L>>& v) { os<<\"Set(len=\"<<v->size()<<\")\"; }\n"
            << "template <typename... T> inline void ail_print_any(std::ostream& os, const std::tuple<T...>&) { os<<\"Tuple(\"<<sizeof...(T)<<\")\"; }\n\n";

        // v0.7: extern "C" prototypes (C ABI; Str <-> const char*)
        if (has_externs && !prog_.get("externs").as_object().empty()) {
            out << "extern \"C\" {\n";
            for (const auto& [name, def] : prog_.get("externs").as_object()) {
                out << "    " << c_abi_type(def.get("returns").as_string()) << " " << name << "(";
                bool any = false;
                if (def.has("params")) {
                    const auto& ps = def.get("params").as_array();
                    for (size_t i = 0; i < ps.size(); ++i) {
                        if (i > 0) out << ", ";
                        out << c_abi_type(ps[i].get("type").as_string()) << " " << ps[i].get("name").as_string();
                        any = true;
                    }
                }
                if (!any) out << "void";
                out << ");\n";
            }
            out << "}\n\n";
        }

        emit_type_decls(out);

        for (const auto& [name, def] : fns) {
            out << cpp_type(def.get("returns").as_string()) << " fn_" << cid(name) << "(int __depth";
            if (def.has("params")) {
                for (const auto& p : def.get("params").as_array())
                    out << ", " << cpp_type(p.get("type").as_string()) << " v_" << cid(p.get("name").as_string());
            }
            out << ");\n";
        }
        out << "\n";

        for (const auto& [name, def] : fns) {
            std::string ret_t = resolve_t(def.get("returns").as_string());
            cur_ret_type_ = ret_t;
            std::map<std::string, std::string> env;
            out << cpp_type(ret_t) << " fn_" << cid(name) << "(int __depth";
            if (def.has("params")) {
                for (const auto& p : def.get("params").as_array()) {
                    std::string pt = resolve_t(p.get("type").as_string());
                    std::string pn = p.get("name").as_string();
                    env[pn] = pt;
                    out << ", " << cpp_type(pt) << " v_" << cid(pn);
                }
            }
            out << ") {\n"
                << "    if (__depth > " << TERSEL_MAX_DEPTH << ") throw std::runtime_error(\"Recursion limit exceeded\");\n";
            if (def.has("pre")) {
                for (const auto& pr : def.get("pre").as_array())
                    out << "    if (!(" << gen_expr(pr, env) << ")) throw std::runtime_error(\"Precondition failed in " << name << "\");\n";
            }
            if (ret_t == "Void") {
                emit_stmt(def.get("body"), env, out, "    ");
                if (def.has("post")) {
                    for (const auto& po : def.get("post").as_array())
                        out << "    if (!(" << gen_expr(po, env) << ")) throw std::runtime_error(\"Postcondition failed in " << name << "\");\n";
                }
                out << "}\n\n";
            } else {
                // Not v_result: a local variable or parameter may be called `result`
                out << "    " << cpp_type(ret_t) << " __ret{};\n";
                emit_assign_expr(def.get("body"), "__ret", env, out, "    ");
                if (def.has("post")) {
                    auto penv = env;
                    penv["result"] = ret_t;
                    out << "    { [[maybe_unused]] const auto& v_result = __ret;\n";
                    for (const auto& po : def.get("post").as_array())
                        out << "    if (!(" << gen_expr(po, penv) << ")) throw std::runtime_error(\"Postcondition failed in " << name << "\");\n";
                    out << "    }\n";
                }
                out << "    return __ret;\n}\n\n";
            }
        }

        std::map<std::string, std::string> empty_env;
        out << "static int program_main(int, char**) {\n    try {\n        int __depth = 0;\n";
        if (prog_.has("tests")) {
            for (const auto& tc : prog_.get("tests").as_array()) {
                std::string fn_name = tc.get("call").as_string();
                cur_ret_type_ = fn_returns_[fn_name];
                std::string call_str = gen_call(fn_name, tc.has("args") ? &tc.get("args") : nullptr, "0", empty_env);
                std::string exp_str = gen_expr(tc.get("expect"), empty_env);
                std::string cmp = "ail_eq(" + call_str + ", " + exp_str + ", 1e-9)";
                out << "        if (!" << cmp << ") { std::cerr << \"[TEST] FAIL: "
                    << tc.get("name").as_string() << "\\n\"; return 1; }\n";
            }
        }
        if (prog_.has("props")) {
            out << "        std::mt19937_64 __rng(42);\n";
            for (const auto& pr : prog_.get("props").as_array()) {
                std::string pname = pr.get("name").as_string();
                std::map<std::string, std::string> penv;
                out << "        for (int __pc = 0; __pc < 20; ++__pc) {\n";
                for (const auto& p : pr.get("params").as_array()) {
                    std::string pn = p.get("name").as_string();
                    std::string pt = resolve_t(p.get("type").as_string());
                    penv[pn] = pt;
                    if (is_int_type(pt)) {
                        out << "            " << cpp_type(pt) << " v_" << cid(pn) << " = static_cast<" << cpp_type(pt) << ">("
                            << (is_unsigned_int_type(pt) ? "(__rng() % 1000)" : "(static_cast<int64_t>(__rng() % 2001) - 1000)") << ");\n";
                    } else if (is_float_type(pt)) {
                        out << "            " << cpp_type(pt) << " v_" << cid(pn) << " = static_cast<" << cpp_type(pt) << ">(static_cast<int64_t>(__rng() % 2001) - 1000) / 10.0;\n";
                    } else if (pt == "Bool") {
                        out << "            bool v_" << cid(pn) << " = ((__rng() & 1) != 0);\n";
                    } else {
                        out << "            " << cpp_type(pt) << " v_" << cid(pn) << "{};\n";
                    }
                }
                out << "            if (!(" << gen_expr(pr.get("body"), penv) << ")) { std::cerr << \"[PROP] FAIL: " << pname << "\\n\"; return 1; }\n";
                out << "        }\n";
            }
        }
        if (prog_.has("entry")) {
            std::string entry = prog_.get("entry").as_string();
            if (fn_returns_[entry] == "Void") {
                out << "        fn_" << cid(entry) << "(0);\n"
                    << "        std::cout << \"[AOT RUN] " << entry << "() => Void\\n\";\n";
            } else {
                out << "        auto res = fn_" << cid(entry) << "(0);\n"
                    << "        std::cout << \"[AOT RUN] " << entry << "() => \"; ail_print_any(std::cout, res); std::cout << \"\\n\";\n";
            }
        }
        out << "        return 0;\n    } catch (const std::exception& e) {\n        std::cerr << \"[ERROR] \" << e.what() << \"\\n\";\n        return 1;\n    }\n}\n"
#ifndef _WIN32
            << "#include <pthread.h>\n"
#endif
            << big_stack_src << "\nint main(int argc, char** argv) { return run_on_big_stack(program_main, argc, argv); }\n";
        return out.str();
    }
};

} // namespace ailang
