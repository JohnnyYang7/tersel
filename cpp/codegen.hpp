#pragma once
// AILang v0.4: Flat Statement/Expression AOT C++ Code Generator

#include "ast.hpp"
#include <iomanip>
#include <sstream>

namespace ailang {

class CppCodegen {
    const JsonValue& prog_;
    std::map<std::string, std::string> fn_returns_;
    int tmp_counter_ = 0;

    std::string next_tmp(const std::string& prefix = "__t") {
        return prefix + std::to_string(tmp_counter_++);
    }

    static std::string cpp_type(const std::string& t) {
        std::string ct = canonical_type(t);
        if (ct == "Int") return "int64_t";
        if (ct == "Float") return "double";
        if (ct == "Str") return "std::string";
        if (ct == "StrBuf") return "std::shared_ptr<std::string>";
        if (ct == "IntArr") return "std::shared_ptr<std::vector<int64_t>>";
        if (ct == "Void") return "void";
        return "bool";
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
            op == "break" || op == "continue" || op == "cset" || op == "sb_push" || op == "sb_fmt") return "Void";
        if (op == "lit") return canonical_type(expr.get("type").as_string());
        if (op == "var") return env.at(expr.get("name").as_string());
        if (op == "let") {
            auto nenv = env;
            nenv[expr.get("name").as_string()] = infer_type(expr.get("value"), env);
            return infer_type(expr.get("in"), nenv);
        }
        if (op == "add" || op == "sub" || op == "mul" || op == "div" || op == "pow" || op == "min" || op == "max")
            return infer_type(expr.get("left"), env);
        if (op == "mod" || op == "bit_and" || op == "bit_or" || op == "bit_xor" || op == "bit_not" ||
            op == "shl" || op == "shr" || op == "to_int" || op == "len" || op == "str_len" || op == "arr_len" || op == "arr_get")
            return "Int";
        if (op == "abs") return infer_type(expr.get("arg"), env);
        if (op == "sqrt" || op == "to_float") return "Float";
        if (op == "sbuf") return "StrBuf";
        if (op == "str_concat" || op == "str_upper" || op == "str_lower" || op == "str_slice" ||
            op == "str_replace" || op == "int_to_str" || op == "float_to_str" || op == "sb_str" || op == "fmt")
            return "Str";
        if (op == "arr_new") return "IntArr";
        if (op == "eq" || op == "neq" || op == "lt" || op == "lte" || op == "gt" || op == "gte" ||
            op == "and" || op == "or" || op == "not" || op == "str_contains" || op == "set" ||
            op == "while" || op == "arr_set" || op == "print")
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
        if (pad_width > 0) return "ail_pad_int(" + e + ", " + std::to_string(pad_width) + ")";
        if (at == "Int") return "std::to_string(" + e + ")";
        if (at == "Float") return "ail_ftos(" + e + ")";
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

    std::string gen_expr(const JsonValue& expr, const std::map<std::string, std::string>& env) {
        const std::string& op = expr.get("op").as_string();
        if (op == "lit") {
            const std::string t = canonical_type(expr.get("type").as_string());
            const auto& v = expr.get("value");
            if (t == "Int") return "int64_t(" + std::to_string(v.as_int()) + "LL)";
            if (t == "Float") { std::ostringstream oss; oss << std::setprecision(17) << "double(" << v.as_double() << ")"; return oss.str(); }
            if (t == "Str") return escape_str(v.as_string());
            return v.as_bool() ? "true" : "false";
        }
        if (op == "var") return "v_" + expr.get("name").as_string();
        if (op == "let") {
            auto nenv = env;
            nenv[expr.get("name").as_string()] = infer_type(expr.get("value"), env);
            return "([&]() { auto v_" + expr.get("name").as_string() + " = " + gen_expr(expr.get("value"), env) +
                   "; return " + gen_expr(expr.get("in"), nenv) + "; })()";
        }
        if (op == "add") return "(" + gen_expr(expr.get("left"), env) + " + " + gen_expr(expr.get("right"), env) + ")";
        if (op == "sub") return "(" + gen_expr(expr.get("left"), env) + " - " + gen_expr(expr.get("right"), env) + ")";
        if (op == "mul") return "(" + gen_expr(expr.get("left"), env) + " * " + gen_expr(expr.get("right"), env) + ")";
        if (op == "div") return "ail_div(" + gen_expr(expr.get("left"), env) + ", " + gen_expr(expr.get("right"), env) + ")";
        if (op == "mod") return "ail_mod(" + gen_expr(expr.get("left"), env) + ", " + gen_expr(expr.get("right"), env) + ")";
        if (op == "pow") return "ail_pow(" + gen_expr(expr.get("left"), env) + ", " + gen_expr(expr.get("right"), env) + ")";
        if (op == "min") return "std::min(" + gen_expr(expr.get("left"), env) + ", " + gen_expr(expr.get("right"), env) + ")";
        if (op == "max") return "std::max(" + gen_expr(expr.get("left"), env) + ", " + gen_expr(expr.get("right"), env) + ")";
        if (op == "bit_and") return "(" + gen_expr(expr.get("left"), env) + " & " + gen_expr(expr.get("right"), env) + ")";
        if (op == "bit_or")  return "(" + gen_expr(expr.get("left"), env) + " | " + gen_expr(expr.get("right"), env) + ")";
        if (op == "bit_xor") return "(" + gen_expr(expr.get("left"), env) + " ^ " + gen_expr(expr.get("right"), env) + ")";
        if (op == "bit_not") return "(~" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "shl") return "static_cast<int64_t>(static_cast<uint64_t>(" + gen_expr(expr.get("left"), env) + ") << " + gen_expr(expr.get("right"), env) + ")";
        if (op == "shr") return "(" + gen_expr(expr.get("left"), env) + " >> " + gen_expr(expr.get("right"), env) + ")";
        if (op == "abs") return "std::abs(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "sqrt") return "ail_sqrt(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "to_float") return "static_cast<double>(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "to_int") return "static_cast<int64_t>(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "str_concat") {
            std::string s = "(";
            const auto& arr = expr.get("args").as_array();
            for (size_t i = 0; i < arr.size(); ++i) {
                if (i > 0) s += " + ";
                s += gen_expr(arr[i], env);
            }
            return s + ")";
        }
        if (op == "len") {
            std::string t = infer_type(expr.get("arg"), env);
            if (t == "Str") return "static_cast<int64_t>(" + gen_expr(expr.get("arg"), env) + ".size())";
            return "static_cast<int64_t>(" + gen_expr(expr.get("arg"), env) + "->size())";
        }
        if (op == "str_len") return "static_cast<int64_t>(" + gen_expr(expr.get("arg"), env) + ".size())";
        if (op == "str_upper") return "ail_upper(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "str_lower") return "ail_lower(" + gen_expr(expr.get("arg"), env) + ")";
        if (op == "str_slice") return "ail_slice(" + gen_expr(expr.get("str"), env) + ", " + gen_expr(expr.get("start"), env) + ", " + gen_expr(expr.get("end"), env) + ")";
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
        if (op == "eq")  return "(" + gen_expr(expr.get("left"), env) + " == " + gen_expr(expr.get("right"), env) + ")";
        if (op == "neq") return "(" + gen_expr(expr.get("left"), env) + " != " + gen_expr(expr.get("right"), env) + ")";
        if (op == "lt")  return "(" + gen_expr(expr.get("left"), env) + " < " + gen_expr(expr.get("right"), env) + ")";
        if (op == "lte") return "(" + gen_expr(expr.get("left"), env) + " <= " + gen_expr(expr.get("right"), env) + ")";
        if (op == "gt")  return "(" + gen_expr(expr.get("left"), env) + " > " + gen_expr(expr.get("right"), env) + ")";
        if (op == "gte") return "(" + gen_expr(expr.get("left"), env) + " >= " + gen_expr(expr.get("right"), env) + ")";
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
        if (op == "set") return "([&]() { v_" + expr.get("name").as_string() + " = " + gen_expr(expr.get("value"), env) + "; return true; })()";
        if (op == "arr_new") return "ail_arr_new(" + gen_expr(expr.get("size"), env) + ", " + gen_expr(expr.get("init"), env) + ")";
        if (op == "arr_get") return "ail_arr_get(" + gen_expr(expr.get("arr"), env) + ", " + gen_expr(expr.get("idx"), env) + ")";
        if (op == "arr_set") return "ail_arr_set(" + gen_expr(expr.get("arr"), env) + ", " + gen_expr(expr.get("idx"), env) + ", " + gen_expr(expr.get("val"), env) + ")";
        if (op == "arr_len") return "static_cast<int64_t>(" + gen_expr(expr.get("arg"), env) + "->size())";
        if (op == "call") {
            std::string s = "fn_" + expr.get("fn").as_string() + "(__depth + 1";
            if (expr.has("args")) {
                for (const auto& a : expr.get("args").as_array()) s += ", " + gen_expr(a, env);
            }
            return s + ")";
        }
        if (op == "print") return "ail_print(" + gen_expr(expr.get("arg"), env) + ")";
        throw ValidationError("Codegen unsupported expr op: " + op);
    }

    // Flat statement emission (avoids nested lambdas for blocks/loops)
    void emit_stmt(const JsonValue& expr, const std::map<std::string, std::string>& env,
                   std::ostringstream& out, const std::string& ind) {
        const std::string& op = expr.get("op").as_string();
        if (op == "void_lit") return;
        if (op == "break") { out << ind << "break;\n"; return; }
        if (op == "continue") { out << ind << "continue;\n"; return; }
        if (op == "set") {
            out << ind << "v_" << expr.get("name").as_string() << " = " << gen_expr(expr.get("value"), env) << ";\n";
            return;
        }
        if (op == "cset") {
            out << ind << "v_" << expr.get("name").as_string() << " " << expr.get("kind").as_string()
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
            out << ind << "if (" << gen_expr(expr.get("cond"), env) << ") {\n";
            emit_stmt(expr.get("body"), env, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        if (op == "if") {
            out << ind << "if (" << gen_expr(expr.get("cond"), env) << ") {\n";
            emit_stmt(expr.get("then"), env, out, ind + "    ");
            out << ind << "} else {\n";
            emit_stmt(expr.get("else"), env, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        if (op == "while") {
            out << ind << "while (" << gen_expr(expr.get("cond"), env) << ") {\n";
            emit_stmt(expr.get("body"), env, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        if (op == "for") {
            const std::string& vname = expr.get("var").as_string();
            std::string end_var = next_tmp("__end");
            auto nenv = env;
            nenv[vname] = "Int";
            out << ind << "for (int64_t v_" << vname << " = " << gen_expr(expr.get("start"), env)
                << ", " << end_var << " = " << gen_expr(expr.get("end"), env)
                << "; v_" << vname << " < " << end_var << "; ++v_" << vname << ") {\n";
            emit_stmt(expr.get("body"), nenv, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        if (op == "forr") {
            const std::string& vname = expr.get("var").as_string();
            std::string end_var = next_tmp("__end");
            std::string step_var = next_tmp("__step");
            auto nenv = env;
            nenv[vname] = "Int";
            out << ind << "for (int64_t v_" << vname << " = " << gen_expr(expr.get("start"), env)
                << ", " << end_var << " = " << gen_expr(expr.get("end"), env)
                << ", " << step_var << " = " << gen_expr(expr.get("step"), env)
                << "; (" << step_var << " >= 0 ? v_" << vname << " <= " << end_var
                << " : v_" << vname << " >= " << end_var << "); v_" << vname << " += " << step_var << ") {\n";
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
            std::string vt = infer_type(expr.get("value"), env);
            auto nenv = env;
            nenv[name] = vt;
            out << ind << "{\n";
            out << ind << "    " << cpp_type(vt) << " v_" << name << " = " << gen_expr(expr.get("value"), env) << ";\n";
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
        if (op == "let") {
            const std::string& name = expr.get("name").as_string();
            std::string vt = infer_type(expr.get("value"), env);
            auto nenv = env;
            nenv[name] = vt;
            out << ind << "{\n";
            out << ind << "    " << cpp_type(vt) << " v_" << name << " = " << gen_expr(expr.get("value"), env) << ";\n";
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
            out << ind << "if (" << gen_expr(expr.get("cond"), env) << ") {\n";
            emit_assign_expr(expr.get("then"), dst_var, env, out, ind + "    ");
            out << ind << "} else {\n";
            emit_assign_expr(expr.get("else"), dst_var, env, out, ind + "    ");
            out << ind << "}\n";
            return;
        }
        out << ind << dst_var << " = " << gen_expr(expr, env) << ";\n";
    }

public:
    explicit CppCodegen(const JsonValue& prog) : prog_(prog) {}

    std::string generate() {
        fn_returns_.clear();
        const auto& fns = prog_.get("functions").as_object();
        for (const auto& [name, def] : fns) {
            fn_returns_[name] = canonical_type(def.get("returns").as_string());
        }

        std::ostringstream out;
        out << "// Auto-generated by AILang v0.4 AOT Compiler\n"
            << "#include <algorithm>\n#include <cmath>\n#include <cstdint>\n#include <iostream>\n"
            << "#include <memory>\n#include <sstream>\n#include <stdexcept>\n#include <string>\n#include <vector>\n\n"
            << "inline std::shared_ptr<std::vector<int64_t>> ail_arr_new(int64_t sz, int64_t init) { if (sz < 0) throw std::runtime_error(\"Negative array size\"); return std::make_shared<std::vector<int64_t>>(static_cast<size_t>(sz), init); }\n"
            << "inline int64_t ail_arr_get(const std::shared_ptr<std::vector<int64_t>>& a, int64_t i) { if (i < 0 || static_cast<size_t>(i) >= a->size()) throw std::runtime_error(\"Array index OOB\"); return (*a)[static_cast<size_t>(i)]; }\n"
            << "inline bool ail_arr_set(const std::shared_ptr<std::vector<int64_t>>& a, int64_t i, int64_t v) { if (i < 0 || static_cast<size_t>(i) >= a->size()) throw std::runtime_error(\"Array index OOB\"); (*a)[static_cast<size_t>(i)] = v; return true; }\n"
            << "inline int64_t ail_div(int64_t a, int64_t b) { if (b == 0) throw std::runtime_error(\"Division by zero\"); return a / b; }\n"
            << "inline double ail_div(double a, double b) { if (b == 0.0) throw std::runtime_error(\"Division by zero\"); return a / b; }\n"
            << "inline int64_t ail_mod(int64_t a, int64_t b) { if (b == 0) throw std::runtime_error(\"Modulo by zero\"); return a % b; }\n"
            << "inline int64_t ail_pow(int64_t a, int64_t b) { if (b < 0) throw std::runtime_error(\"Negative pow\"); int64_t r=1; for(int64_t i=0;i<b;++i) r*=a; return r; }\n"
            << "inline double ail_pow(double a, double b) { return std::pow(a, b); }\n"
            << "inline double ail_sqrt(double a) { if (a < 0.0) throw std::runtime_error(\"sqrt of negative\"); return std::sqrt(a); }\n"
            << "inline std::string ail_upper(std::string s) { for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c))); return s; }\n"
            << "inline std::string ail_lower(std::string s) { for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }\n"
            << "inline std::string ail_slice(const std::string& s, int64_t a, int64_t b) { if (a < 0 || b < a || static_cast<size_t>(b) > s.size()) throw std::runtime_error(\"Slice OOB\"); return s.substr(a, b - a); }\n"
            << "inline std::string ail_replace(std::string s, const std::string& o, const std::string& n) { if (o.empty()) return s; size_t p=0; while((p=s.find(o,p))!=std::string::npos){s.replace(p,o.size(),n);p+=n.size();} return s; }\n"
            << "inline std::string ail_ftos(double d) { std::ostringstream oss; oss << d; return oss.str(); }\n"
            << "inline std::string ail_pad_int(int64_t v, int w) { std::string s = std::to_string(v); if (v >= 0 && static_cast<int>(s.size()) < w) s.insert(0, static_cast<size_t>(w) - s.size(), '0'); return s; }\n"
            << "inline bool ail_print(const std::string& s) { std::cout << s << \"\\n\"; return true; }\n\n";

        for (const auto& [name, def] : fns) {
            out << cpp_type(def.get("returns").as_string()) << " fn_" << name << "(int __depth";
            if (def.has("params")) {
                for (const auto& p : def.get("params").as_array())
                    out << ", " << cpp_type(p.get("type").as_string()) << " v_" << p.get("name").as_string();
            }
            out << ");\n";
        }
        out << "\n";

        for (const auto& [name, def] : fns) {
            std::string ret_t = canonical_type(def.get("returns").as_string());
            std::map<std::string, std::string> env;
            out << cpp_type(ret_t) << " fn_" << name << "(int __depth";
            if (def.has("params")) {
                for (const auto& p : def.get("params").as_array()) {
                    std::string pt = canonical_type(p.get("type").as_string());
                    std::string pn = p.get("name").as_string();
                    env[pn] = pt;
                    out << ", " << cpp_type(pt) << " v_" << pn;
                }
            }
            out << ") {\n"
                << "    if (__depth > 200) throw std::runtime_error(\"Recursion limit exceeded\");\n";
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
                out << "    " << cpp_type(ret_t) << " v_result{};\n";
                emit_assign_expr(def.get("body"), "v_result", env, out, "    ");
                if (def.has("post")) {
                    auto penv = env;
                    penv["result"] = ret_t;
                    for (const auto& po : def.get("post").as_array())
                        out << "    if (!(" << gen_expr(po, penv) << ")) throw std::runtime_error(\"Postcondition failed in " << name << "\");\n";
                }
                out << "    return v_result;\n}\n\n";
            }
        }

        std::map<std::string, std::string> empty_env;
        out << "int main() {\n    try {\n        int __depth = 0;\n";
        if (prog_.has("tests")) {
            for (const auto& tc : prog_.get("tests").as_array()) {
                std::string fn_name = tc.get("call").as_string();
                std::string call_str = "fn_" + fn_name + "(0";
                if (tc.has("args")) {
                    for (const auto& a : tc.get("args").as_array()) call_str += ", " + gen_expr(a, empty_env);
                }
                call_str += ")";
                std::string exp_str = gen_expr(tc.get("expect"), empty_env);
                std::string cmp = (fn_returns_[fn_name] == "Float")
                    ? "(std::abs((" + call_str + ") - (" + exp_str + ")) <= 1e-9)"
                    : "((" + call_str + ") == (" + exp_str + "))";
                out << "        if (!" << cmp << ") { std::cerr << \"[TEST] FAIL: "
                    << tc.get("name").as_string() << "\\n\"; return 1; }\n";
            }
        }
        if (prog_.has("entry")) {
            std::string entry = prog_.get("entry").as_string();
            if (fn_returns_[entry] == "Void") {
                out << "        fn_" << entry << "(0);\n"
                    << "        std::cout << \"[AOT RUN] " << entry << "() => Void\\n\";\n";
            } else {
                out << "        auto res = fn_" << entry << "(0);\n"
                    << "        std::cout << \"[AOT RUN] " << entry << "() => \" << res << \"\\n\";\n";
            }
        }
        out << "        return 0;\n    } catch (const std::exception& e) {\n        std::cerr << \"[ERROR] \" << e.what() << \"\\n\";\n        return 1;\n    }\n}\n";
        return out.str();
    }
};

} // namespace ailang
