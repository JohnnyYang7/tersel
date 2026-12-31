#pragma once
// AILang v0.4: JSON Parser, Compact S-expr Parser, and Canonical S-expr Formatter

#include "ast.hpp"
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <set>
#include <sstream>

namespace ailang {

// Loop variable of `(sort_by v fn_name)`, the shorthand for `(sort_by v (lam (x) (fn_name x)))`
inline constexpr const char* kSortByFnVar = "__sk";

class JsonParser {
    const std::string& src_;
    size_t pos_ = 0;

    void skip_ws() {
        while (pos_ < src_.size() && (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\n' || src_[pos_] == '\r'))
            ++pos_;
    }
    char peek() { skip_ws(); return pos_ < src_.size() ? src_[pos_] : '\0'; }
    char next() { skip_ws(); if (pos_ >= src_.size()) throw ValidationError("Unexpected EOF in JSON"); return src_[pos_++]; }

    std::string parse_string() {
        if (next() != '"') throw ValidationError("Expected '\"'");
        std::string out;
        while (pos_ < src_.size()) {
            char c = src_[pos_++];
            if (c == '"') return out;
            if (c == '\\') {
                if (pos_ >= src_.size()) throw ValidationError("Unterminated escape");
                char e = src_[pos_++];
                switch (e) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    default: out += e; break;
                }
            } else {
                out += c;
            }
        }
        throw ValidationError("Unterminated string");
    }

    JsonValue parse_number() {
        skip_ws();
        size_t start = pos_;
        if (src_[pos_] == '-') ++pos_;
        bool is_float = false;
        while (pos_ < src_.size() && (std::isdigit(static_cast<unsigned char>(src_[pos_])) || src_[pos_] == '.' || src_[pos_] == 'e' || src_[pos_] == 'E' || src_[pos_] == '+' || src_[pos_] == '-')) {
            if (src_[pos_] == '.' || src_[pos_] == 'e' || src_[pos_] == 'E') is_float = true;
            ++pos_;
        }
        std::string num_str = src_.substr(start, pos_ - start);
        if (is_float) return JsonValue(std::stod(num_str));
        return JsonValue(static_cast<int64_t>(std::stoll(num_str)));
    }

public:
    explicit JsonParser(const std::string& src) : src_(src) {}

    JsonValue parse() {
        char c = peek();
        if (c == '{') {
            next();
            JsonObject obj;
            if (peek() == '}') { next(); return JsonValue(std::move(obj)); }
            while (true) {
                std::string key = parse_string();
                if (next() != ':') throw ValidationError("Expected ':'");
                obj[std::move(key)] = parse();
                char sep = next();
                if (sep == '}') break;
                if (sep != ',') throw ValidationError("Expected ',' or '}'");
            }
            return JsonValue(std::move(obj));
        }
        if (c == '[') {
            next();
            JsonArray arr;
            if (peek() == ']') { next(); return JsonValue(std::move(arr)); }
            while (true) {
                arr.push_back(parse());
                char sep = next();
                if (sep == ']') break;
                if (sep != ',') throw ValidationError("Expected ',' or ']'");
            }
            return JsonValue(std::move(arr));
        }
        if (c == '"') return JsonValue(parse_string());
        if (c == 't') { pos_ += 4; return JsonValue(true); }
        if (c == 'f') { pos_ += 5; return JsonValue(false); }
        if (c == 'n') { pos_ += 4; return JsonValue(nullptr); }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return parse_number();
        throw ValidationError(std::string("Unexpected char in JSON: ") + c);
    }
};

struct SExpr {
    enum class Kind { Symbol, String, Int, Float, Bool, List };
    Kind kind;
    std::string text;
    int64_t int_val = 0;
    double float_val = 0.0;
    bool bool_val = false;
    std::vector<SExpr> items;
};

class SExprParser {
    const std::string& src_;
    size_t pos_ = 0;

    struct OpenFrame {
        size_t open_pos;
        size_t line_indent;
        bool is_eff;
        size_t suspect_before_line = 0;
    };
    std::vector<OpenFrame> open_stack_;
    bool has_closed_suspect_ = false;
    OpenFrame closed_suspect_{0, 0, false, 0};

    void skip_ws() {
        while (pos_ < src_.size()) {
            char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++pos_;
            } else if (c == ';') {
                while (pos_ < src_.size() && src_[pos_] != '\n') ++pos_;
            } else {
                break;
            }
        }
    }

    size_t line_at(size_t p) const {
        size_t line = 1;
        for (size_t i = 0; i < p && i < src_.size(); ++i) {
            if (src_[i] == '\n') ++line;
        }
        return line;
    }

    std::string snippet_at(size_t p, size_t max_len = 40) const {
        std::string out;
        bool prev_ws = false;
        for (size_t i = p; i < src_.size(); ++i) {
            char c = src_[i];
            if (c == ';') {
                while (i < src_.size() && src_[i] != '\n') ++i;
                c = ' ';
            }
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                if (!out.empty() && !prev_ws) {
                    out += ' ';
                    prev_ws = true;
                }
            } else {
                out += c;
                prev_ws = false;
            }
            if (out.size() >= max_len) {
                out += " ...";
                break;
            }
        }
        return out;
    }

    size_t line_indent_at(size_t p) const {
        size_t line_start = p;
        while (line_start > 0 && src_[line_start - 1] != '\n') --line_start;
        size_t indent = 0;
        while (line_start + indent < src_.size() &&
               (src_[line_start + indent] == ' ' || src_[line_start + indent] == '\t')) {
            ++indent;
        }
        return indent;
    }

    bool is_first_non_ws_on_line(size_t p) const {
        size_t i = p;
        while (i > 0 && src_[i - 1] != '\n') {
            --i;
            if (src_[i] != ' ' && src_[i] != '\t') return false;
        }
        return true;
    }

    void note_open_indent(size_t p) {
        if (!is_first_non_ws_on_line(p)) return;
        size_t cur_indent = line_indent_at(p);
        size_t cur_line = line_at(p);
        // Check unclosed frames inside top-level (skip index 0, i.e., outer (mod ...))
        for (size_t i = open_stack_.size(); i-- > 1;) {
            if (cur_indent <= open_stack_[i].line_indent && open_stack_[i].suspect_before_line == 0) {
                open_stack_[i].suspect_before_line = cur_line;
                break;
            }
        }
    }

    [[noreturn]] void throw_unclosed(const OpenFrame& fallback) const {
        const OpenFrame* chosen = &fallback;
        for (size_t i = open_stack_.size(); i-- > 1;) {
            if (open_stack_[i].suspect_before_line != 0) {
                chosen = &open_stack_[i];
                break;
            }
        }
        if (chosen->suspect_before_line == 0 && has_closed_suspect_) {
            chosen = &closed_suspect_;
        }
        std::string delim = chosen->is_eff ? "!(" : "(";
        std::string msg = "unclosed '" + delim + "' opened at line " +
            std::to_string(line_at(chosen->open_pos)) + ": " + snippet_at(chosen->open_pos);
        if (chosen->suspect_before_line != 0) {
            msg += " (probably missing ')' before line " + std::to_string(chosen->suspect_before_line) + ")";
        }
        throw ValidationError(msg);
    }

    SExpr parse_node() {
        skip_ws();
        if (pos_ >= src_.size()) throw ValidationError("Unexpected EOF in S-expr");
        char c = src_[pos_];
        if (c == ')') {
            throw ValidationError("unexpected ')' at line " + std::to_string(line_at(pos_)));
        }
        // Support !(eff1 eff2 ...) shorthand for (eff eff1 eff2 ...)
        if (c == '!' && pos_ + 1 < src_.size() && src_[pos_ + 1] == '(') {
            note_open_indent(pos_);
            OpenFrame frame{pos_, line_indent_at(pos_), true, 0};
            open_stack_.push_back(frame);
            pos_ += 2;
            SExpr list{SExpr::Kind::List, "", 0, 0.0, false, {}};
            list.items.push_back(SExpr{SExpr::Kind::Symbol, "eff", 0, 0.0, false, {}});
            while (true) {
                skip_ws();
                if (pos_ >= src_.size()) throw_unclosed(open_stack_.back());
                if (src_[pos_] == ')') {
                    OpenFrame closed = open_stack_.back();
                    open_stack_.pop_back();
                    if (closed.suspect_before_line != 0 && !has_closed_suspect_) {
                        has_closed_suspect_ = true;
                        closed_suspect_ = closed;
                    }
                    ++pos_;
                    return list;
                }
                list.items.push_back(parse_node());
            }
        }
        if (c == '(') {
            note_open_indent(pos_);
            OpenFrame frame{pos_, line_indent_at(pos_), false, 0};
            open_stack_.push_back(frame);
            ++pos_;
            SExpr list{SExpr::Kind::List, "", 0, 0.0, false, {}};
            while (true) {
                skip_ws();
                if (pos_ >= src_.size()) throw_unclosed(open_stack_.back());
                if (src_[pos_] == ')') {
                    OpenFrame closed = open_stack_.back();
                    open_stack_.pop_back();
                    if (closed.suspect_before_line != 0 && !has_closed_suspect_) {
                        has_closed_suspect_ = true;
                        closed_suspect_ = closed;
                    }
                    ++pos_;
                    return list;
                }
                list.items.push_back(parse_node());
            }
        }
        if (c == '"') {
            ++pos_;
            std::string out;
            while (pos_ < src_.size()) {
                char ch = src_[pos_++];
                if (ch == '"') return SExpr{SExpr::Kind::String, out, 0, 0.0, false, {}};
                if (ch == '\\') {
                    if (pos_ >= src_.size()) throw ValidationError("Unterminated escape in S-expr");
                    char e = src_[pos_++];
                    switch (e) {
                        case '"': out += '"'; break;
                        case '\\': out += '\\'; break;
                        case 'n': out += '\n'; break;
                        case 'r': out += '\r'; break;
                        case 't': out += '\t'; break;
                        default: out += e; break;
                    }
                } else {
                    out += ch;
                }
            }
            throw ValidationError("Unterminated string in S-expr");
        }
        size_t start = pos_;
        while (pos_ < src_.size()) {
            char ch = src_[pos_];
            if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '(' || ch == ')' || ch == ';') break;
            ++pos_;
        }
        std::string tok = src_.substr(start, pos_ - start);
        if (tok == "true")  return SExpr{SExpr::Kind::Bool, tok, 0, 0.0, true, {}};
        if (tok == "false") return SExpr{SExpr::Kind::Bool, tok, 0, 0.0, false, {}};

        bool looks_num = (std::isdigit(static_cast<unsigned char>(tok[0])) ||
                          (tok[0] == '-' && tok.size() > 1 && std::isdigit(static_cast<unsigned char>(tok[1]))));
        if (looks_num) {
            bool is_float = (tok.find('.') != std::string::npos || tok.find('e') != std::string::npos || tok.find('E') != std::string::npos);
            if (is_float) return SExpr{SExpr::Kind::Float, tok, 0, std::stod(tok), false, {}};
            return SExpr{SExpr::Kind::Int, tok, static_cast<int64_t>(std::stoll(tok)), 0.0, false, {}};
        }
        return SExpr{SExpr::Kind::Symbol, tok, 0, 0.0, false, {}};
    }

    static JsonValue make_lit(const std::string& t, JsonValue val) {
        JsonObject obj;
        obj["op"] = JsonValue(std::string("lit"));
        obj["type"] = JsonValue(t);
        obj["value"] = std::move(val);
        return JsonValue(std::move(obj));
    }

    static JsonValue make_void_lit() {
        JsonObject obj;
        obj["op"] = JsonValue(std::string("void_lit"));
        return JsonValue(std::move(obj));
    }

    static std::string sexpr_to_type_str(const SExpr& node) {
        if (node.kind == SExpr::Kind::Symbol) return canonical_type(node.text);
        if (node.kind == SExpr::Kind::Int) return std::to_string(node.int_val);
        if (node.kind == SExpr::Kind::List && !node.items.empty() && node.items[0].kind == SExpr::Kind::Symbol) {
            std::string s = "(" + node.items[0].text;
            for (size_t i = 1; i < node.items.size(); ++i) {
                s += " " + sexpr_to_type_str(node.items[i]);
            }
            return canonical_type(s + ")");
        }
        throw ValidationError("Invalid type expression in S-expr");
    }

    static JsonValue sexpr_to_pattern(const SExpr& node) {
        JsonObject obj;
        if (node.kind == SExpr::Kind::Symbol) {
            if (node.text == "_" || node.text == "none") {
                obj["kind"] = JsonValue(node.text);
            } else {
                obj["kind"] = JsonValue(std::string("var"));
                obj["name"] = JsonValue(node.text);
            }
            return JsonValue(std::move(obj));
        }
        if (node.kind == SExpr::Kind::Int) {
            obj["kind"] = JsonValue(std::string("lit"));
            obj["type"] = JsonValue(std::string("Int"));
            obj["value"] = JsonValue(node.int_val);
            return JsonValue(std::move(obj));
        }
        if (node.kind == SExpr::Kind::Bool) {
            obj["kind"] = JsonValue(std::string("lit"));
            obj["type"] = JsonValue(std::string("Bool"));
            obj["value"] = JsonValue(node.bool_val);
            return JsonValue(std::move(obj));
        }
        if (node.kind == SExpr::Kind::String) {
            obj["kind"] = JsonValue(std::string("lit"));
            obj["type"] = JsonValue(std::string("Str"));
            obj["value"] = JsonValue(node.text);
            return JsonValue(std::move(obj));
        }
        if (node.kind == SExpr::Kind::List && !node.items.empty() && node.items[0].kind == SExpr::Kind::Symbol) {
            const std::string& head = node.items[0].text;
            obj["kind"] = JsonValue(std::string("ctor"));
            obj["name"] = JsonValue(head);
            JsonArray binds;
            for (size_t i = 1; i < node.items.size(); ++i) {
                if (node.items[i].kind != SExpr::Kind::Symbol)
                    throw ValidationError("Pattern binding must be symbol");
                binds.push_back(JsonValue(node.items[i].text));
            }
            obj["binds"] = JsonValue(std::move(binds));
            return JsonValue(std::move(obj));
        }
        throw ValidationError("Invalid match pattern");
    }

    static std::string map_op_alias(const std::string& s) {
        if (s == "+") return "add";
        if (s == "-") return "sub";
        if (s == "*") return "mul";
        if (s == "/") return "div";
        if (s == "%") return "mod";
        if (s == "+%") return "wadd";
        if (s == "-%") return "wsub";
        if (s == "*%") return "wmul";
        if (s == "==") return "eq";
        if (s == "!=") return "neq";
        if (s == "<") return "lt";
        if (s == "<=") return "lte";
        if (s == ">") return "gt";
        if (s == ">=") return "gte";
        if (s == "&") return "bit_and";
        if (s == "|") return "bit_or";
        if (s == "^") return "bit_xor";
        if (s == "~") return "bit_not";
        if (s == "<<") return "shl";
        if (s == ">>") return "shr";
        if (s == "=") return "set";
        if (s == ".") return "field_get";
        if (s == "?") return "try_unwrap";
        if (s == "|>") return "pipe";
        if (s == "cat") return "str_concat";
        if (s == "slice") return "str_slice";
        if (s == "vec") return "arr_new";
        if (s == "at") return "arr_get";
        if (s == "put") return "arr_set";
        return s;
    }

    static JsonValue desugar_do(const std::vector<SExpr>& items, size_t start_idx) {
        if (start_idx >= items.size()) return make_void_lit();
        // Fold from back to front
        JsonValue acc;
        size_t last = items.size() - 1;
        const auto& last_item = items[last];
        bool ends_with_binding = false;  // a trailing val/var has nothing after it: the body is void
        if (last_item.kind == SExpr::Kind::List && !last_item.items.empty() &&
            last_item.items[0].kind == SExpr::Kind::Symbol) {
            const std::string& h = last_item.items[0].text;
            if (h == "guard") throw ValidationError("Last item in a body cannot be guard");
            ends_with_binding = h == "val" || h == "var";
        }
        if (last_item.kind == SExpr::Kind::List && !last_item.items.empty() &&
            last_item.items[0].kind == SExpr::Kind::Symbol && last_item.items[0].text == "defer") {
            if (last_item.items.size() != 2) throw ValidationError("defer requires (defer expr)");
            JsonObject obj;
            obj["op"] = JsonValue(std::string("defer_scope"));
            obj["defer"] = sexpr_to_expr(last_item.items[1]);
            obj["body"] = make_void_lit();
            acc = JsonValue(std::move(obj));
        } else {
            acc = ends_with_binding ? make_void_lit() : sexpr_to_expr(last_item);
        }

        for (size_t idx = ends_with_binding ? items.size() : last; idx-- > start_idx;) {
            const auto& st = items[idx];
            if (st.kind == SExpr::Kind::List && !st.items.empty() && st.items[0].kind == SExpr::Kind::Symbol) {
                const std::string& head = st.items[0].text;
                if (head == "val" || head == "var") {
                    if (st.items.size() != 3 || st.items[1].kind != SExpr::Kind::Symbol)
                        throw ValidationError(head + " requires (" + head + " name value)");
                    JsonObject obj;
                    obj["op"] = JsonValue(std::string("let"));
                    obj["name"] = JsonValue(st.items[1].text);
                    obj["value"] = sexpr_to_expr(st.items[2]);
                    obj["in"] = std::move(acc);
                    acc = JsonValue(std::move(obj));
                    continue;
                }
                if (head == "guard") {
                    if (st.items.size() != 3) throw ValidationError("guard requires (guard cond fallback)");
                    JsonObject obj;
                    obj["op"] = JsonValue(std::string("if"));
                    obj["cond"] = sexpr_to_expr(st.items[1]);
                    obj["then"] = std::move(acc);
                    obj["else"] = sexpr_to_expr(st.items[2]);
                    acc = JsonValue(std::move(obj));
                    continue;
                }
                if (head == "defer") {
                    if (st.items.size() != 2) throw ValidationError("defer requires (defer expr)");
                    JsonObject obj;
                    obj["op"] = JsonValue(std::string("defer_scope"));
                    obj["defer"] = sexpr_to_expr(st.items[1]);
                    obj["body"] = std::move(acc);
                    acc = JsonValue(std::move(obj));
                    continue;
                }
            }
            JsonValue step_expr = sexpr_to_expr(st);
            if (acc.is_object() && acc.get("op").as_string() == "seq") {
                JsonArray steps;
                steps.push_back(std::move(step_expr));
                for (const auto& s : acc.get("steps").as_array()) steps.push_back(s);
                JsonObject obj;
                obj["op"] = JsonValue(std::string("seq"));
                obj["steps"] = JsonValue(std::move(steps));
                acc = JsonValue(std::move(obj));
            } else {
                JsonObject obj;
                obj["op"] = JsonValue(std::string("seq"));
                JsonArray steps;
                steps.push_back(std::move(step_expr));
                steps.push_back(std::move(acc));
                obj["steps"] = JsonValue(std::move(steps));
                acc = JsonValue(std::move(obj));
            }
        }
        return acc;
    }

    // A body is one expression, or several items read like (do ...).
    static JsonValue sexpr_to_body(const std::vector<SExpr>& items, size_t start_idx) {
        const auto& first = items[start_idx];
        const bool binds = first.kind == SExpr::Kind::List && !first.items.empty() && first.items[0].kind == SExpr::Kind::Symbol &&
                           (first.items[0].text == "val" || first.items[0].text == "var");
        return start_idx + 1 == items.size() && !binds ? sexpr_to_expr(first) : desugar_do(items, start_idx);
    }

    static JsonValue apply_lam_or_fn(const SExpr& fn_node, const std::string& arg_var) {
        JsonObject var_ref;
        var_ref["op"] = JsonValue(std::string("var"));
        var_ref["name"] = JsonValue(arg_var);
        if (fn_node.kind == SExpr::Kind::List && fn_node.items.size() >= 3 &&
            fn_node.items[0].kind == SExpr::Kind::Symbol && fn_node.items[0].text == "lam" &&
            fn_node.items[1].kind == SExpr::Kind::List && fn_node.items[1].items.size() == 1 &&
            fn_node.items[1].items[0].kind == SExpr::Kind::Symbol) {
            JsonObject let_obj;
            let_obj["op"] = JsonValue(std::string("let"));
            let_obj["name"] = JsonValue(fn_node.items[1].items[0].text);
            let_obj["value"] = JsonValue(var_ref);
            let_obj["in"] = sexpr_to_body(fn_node.items, 2);
            return JsonValue(std::move(let_obj));
        }
        if (fn_node.kind == SExpr::Kind::Symbol) {
            JsonObject call_obj;
            call_obj["op"] = JsonValue(std::string("call"));
            call_obj["fn"] = JsonValue(fn_node.text);
            JsonArray args;
            args.push_back(JsonValue(var_ref));
            call_obj["args"] = JsonValue(std::move(args));
            return JsonValue(std::move(call_obj));
        }
        throw ValidationError("Pipeline step expects (lam (x) body...) or function symbol");
    }

    static JsonValue desugar_pipe(const std::vector<SExpr>& items) {
        if (items.size() < 3) throw ValidationError("|> requires (|> src step1 ...)");
        static int pipe_uid = 0;
        int uid = pipe_uid++;
        std::string src_var = "__psrc_" + std::to_string(uid);
        std::string idx_var = "__pidx_" + std::to_string(uid);
        std::string cur_var = "__pcur_" + std::to_string(uid);
        std::string acc_var = "__pacc_" + std::to_string(uid);
        std::string take_var = "__ptake_" + std::to_string(uid);

        // Identify terminal op at the end
        const SExpr& term = items.back();
        if (term.kind != SExpr::Kind::List || term.items.empty() || term.items[0].kind != SExpr::Kind::Symbol)
            throw ValidationError("Pipeline terminal step must be a list");
        const std::string& term_op = term.items[0].text;

        bool has_take = false;
        JsonValue take_limit;
        std::vector<const SExpr*> mid_steps;
        for (size_t i = 2; i + 1 < items.size(); ++i) {
            const auto& st = items[i];
            if (st.kind != SExpr::Kind::List || st.items.empty() || st.items[0].kind != SExpr::Kind::Symbol)
                throw ValidationError("Pipeline step must be a list");
            if (st.items[0].text == "take") {
                if (st.items.size() != 2) throw ValidationError("take requires (take n)");
                has_take = true;
                take_limit = sexpr_to_expr(st.items[1]);
            }
            mid_steps.push_back(&st);
        }

        // Build inner loop body starting from terminal action
        JsonValue loop_body;
        auto make_var = [](const std::string& n) {
            JsonObject o; o["op"] = JsonValue(std::string("var")); o["name"] = JsonValue(n); return JsonValue(std::move(o));
        };
        auto make_cset = [](const std::string& k, const std::string& n, JsonValue v) {
            JsonObject o; o["op"] = JsonValue(std::string("cset")); o["kind"] = JsonValue(k);
            o["name"] = JsonValue(n); o["value"] = std::move(v); return JsonValue(std::move(o));
        };
        auto make_set = [](const std::string& n, JsonValue v) {
            JsonObject o; o["op"] = JsonValue(std::string("set")); o["name"] = JsonValue(n);
            o["value"] = std::move(v); return JsonValue(std::move(o));
        };

        JsonValue init_acc;
        bool returns_acc = true;
        if (term_op == "sum") {
            init_acc = make_lit("Int", JsonValue(int64_t(0)));
            loop_body = make_cset("+=", acc_var, make_var(cur_var));
        } else if (term_op == "count") {
            init_acc = make_lit("Int", JsonValue(int64_t(0)));
            loop_body = make_cset("+=", acc_var, make_lit("Int", JsonValue(int64_t(1))));
        } else if (term_op == "collect") {
            if (term.items.size() != 2) throw ValidationError("collect requires (collect T)");
            JsonObject vl; vl["op"] = JsonValue(std::string("vec_lit"));
            vl["elem_type"] = JsonValue(sexpr_to_type_str(term.items[1]));
            vl["items"] = JsonValue(JsonArray{});
            init_acc = JsonValue(std::move(vl));
            JsonObject vp; vp["op"] = JsonValue(std::string("vec_push"));
            vp["vec"] = make_var(acc_var); vp["val"] = make_var(cur_var);
            loop_body = JsonValue(std::move(vp));
        } else if (term_op == "fold") {
            if (term.items.size() != 3) throw ValidationError("fold requires (fold init (lam (acc x) body))");
            init_acc = sexpr_to_expr(term.items[1]);
            const auto& lam = term.items[2];
            if (lam.kind != SExpr::Kind::List || lam.items.size() < 3 || lam.items[0].text != "lam" || lam.items[1].items.size() != 2)
                throw ValidationError("fold requires (lam (acc x) body)");
            JsonObject l2; l2["op"] = JsonValue(std::string("let")); l2["name"] = JsonValue(lam.items[1].items[1].text);
            l2["value"] = make_var(cur_var); l2["in"] = sexpr_to_body(lam.items, 2);
            JsonObject l1; l1["op"] = JsonValue(std::string("let")); l1["name"] = JsonValue(lam.items[1].items[0].text);
            l1["value"] = make_var(acc_var); l1["in"] = JsonValue(std::move(l2));
            JsonObject seqo; seqo["op"] = JsonValue(std::string("seq"));
            JsonArray sts; sts.push_back(make_set(acc_var, JsonValue(std::move(l1)))); sts.push_back(make_void_lit());
            seqo["steps"] = JsonValue(std::move(sts));
            loop_body = JsonValue(std::move(seqo));
        } else if (term_op == "any" || term_op == "all") {
            if (term.items.size() != 2) throw ValidationError(term_op + " requires 1 predicate");
            init_acc = make_lit("Bool", JsonValue(term_op == "all"));
            JsonValue pred = apply_lam_or_fn(term.items[1], cur_var);
            if (term_op == "all") {
                JsonObject n; n["op"] = JsonValue(std::string("not")); n["arg"] = std::move(pred);
                pred = JsonValue(std::move(n));
            }
            JsonObject brk; brk["op"] = JsonValue(std::string("break"));
            JsonObject seqo; seqo["op"] = JsonValue(std::string("seq"));
            JsonArray sts; sts.push_back(make_set(acc_var, make_lit("Bool", JsonValue(term_op == "any")))); sts.push_back(JsonValue(std::move(brk)));
            seqo["steps"] = JsonValue(std::move(sts));
            JsonObject wh; wh["op"] = JsonValue(std::string("when")); wh["cond"] = std::move(pred); wh["body"] = JsonValue(std::move(seqo));
            loop_body = JsonValue(std::move(wh));
        } else if (term_op == "each") {
            if (term.items.size() != 2) throw ValidationError("each requires (each (lam (x) body))");
            returns_acc = false;
            loop_body = apply_lam_or_fn(term.items[1], cur_var);
        } else {
            throw ValidationError("Unknown pipeline terminal: " + term_op);
        }

        // Wrap mid_steps from back to front
        for (size_t i = mid_steps.size(); i-- > 0;) {
            const auto& st = *mid_steps[i];
            const std::string& sop = st.items[0].text;
            if (sop == "filter") {
                if (st.items.size() != 2) throw ValidationError("filter requires 1 predicate");
                JsonObject wh; wh["op"] = JsonValue(std::string("when"));
                wh["cond"] = apply_lam_or_fn(st.items[1], cur_var);
                wh["body"] = std::move(loop_body);
                loop_body = JsonValue(std::move(wh));
            } else if (sop == "map") {
                if (st.items.size() != 2) throw ValidationError("map requires 1 mapper");
                JsonObject lo; lo["op"] = JsonValue(std::string("let"));
                lo["name"] = JsonValue(cur_var);
                lo["value"] = apply_lam_or_fn(st.items[1], cur_var);
                lo["in"] = std::move(loop_body);
                loop_body = JsonValue(std::move(lo));
            } else if (sop == "take") {
                JsonObject seqo; seqo["op"] = JsonValue(std::string("seq"));
                JsonArray sts;
                sts.push_back(make_cset("+=", take_var, make_lit("Int", JsonValue(int64_t(1)))));
                sts.push_back(std::move(loop_body));
                seqo["steps"] = JsonValue(std::move(sts));
                JsonObject lt; lt["op"] = JsonValue(std::string("lt"));
                lt["left"] = make_var(take_var); lt["right"] = take_limit;
                JsonObject brk; brk["op"] = JsonValue(std::string("break"));
                JsonObject ifo; ifo["op"] = JsonValue(std::string("if"));
                ifo["cond"] = JsonValue(std::move(lt)); ifo["then"] = JsonValue(std::move(seqo)); ifo["else"] = JsonValue(std::move(brk));
                loop_body = JsonValue(std::move(ifo));
            } else {
                throw ValidationError("Unknown pipeline step: " + sop);
            }
        }

        // Bind cur_var = (at src_var idx_var)
        JsonObject at_expr;
        at_expr["op"] = JsonValue(std::string("arr_get"));
        at_expr["arr"] = make_var(src_var);
        at_expr["idx"] = make_var(idx_var);
        JsonObject bind_cur;
        bind_cur["op"] = JsonValue(std::string("let"));
        bind_cur["name"] = JsonValue(cur_var);
        bind_cur["value"] = JsonValue(std::move(at_expr));
        bind_cur["in"] = std::move(loop_body);

        // (for idx_var 0 (len src_var) bind_cur)
        JsonObject len_expr; len_expr["op"] = JsonValue(std::string("len")); len_expr["arg"] = make_var(src_var);
        JsonObject for_expr;
        for_expr["op"] = JsonValue(std::string("for"));
        for_expr["var"] = JsonValue(idx_var);
        for_expr["start"] = make_lit("Int", JsonValue(int64_t(0)));
        for_expr["end"] = JsonValue(std::move(len_expr));
        for_expr["body"] = JsonValue(std::move(bind_cur));

        // Assemble outer let/seq
        JsonValue body_after_acc;
        if (returns_acc) {
            JsonObject seqo; seqo["op"] = JsonValue(std::string("seq"));
            JsonArray sts; sts.push_back(JsonValue(std::move(for_expr))); sts.push_back(make_var(acc_var));
            seqo["steps"] = JsonValue(std::move(sts));
            body_after_acc = JsonValue(std::move(seqo));
        } else {
            body_after_acc = JsonValue(std::move(for_expr));
        }

        if (has_take) {
            JsonObject lt; lt["op"] = JsonValue(std::string("let"));
            lt["name"] = JsonValue(take_var); lt["value"] = make_lit("Int", JsonValue(int64_t(0)));
            lt["in"] = std::move(body_after_acc);
            body_after_acc = JsonValue(std::move(lt));
        }
        if (returns_acc) {
            JsonObject la; la["op"] = JsonValue(std::string("let"));
            la["name"] = JsonValue(acc_var); la["value"] = std::move(init_acc);
            la["in"] = std::move(body_after_acc);
            body_after_acc = JsonValue(std::move(la));
        }
        JsonObject ls; ls["op"] = JsonValue(std::string("let"));
        ls["name"] = JsonValue(src_var); ls["value"] = sexpr_to_expr(items[1]);
        ls["in"] = std::move(body_after_acc);
        return JsonValue(std::move(ls));
    }

    static JsonValue sexpr_to_expr(const SExpr& node) {
        if (node.kind == SExpr::Kind::Int)    return make_lit("Int", JsonValue(node.int_val));
        if (node.kind == SExpr::Kind::Float)  return make_lit("Float", JsonValue(node.float_val));
        if (node.kind == SExpr::Kind::String) return make_lit("Str", JsonValue(node.text));
        if (node.kind == SExpr::Kind::Bool)   return make_lit("Bool", JsonValue(node.bool_val));
        if (node.kind == SExpr::Kind::Symbol) {
            JsonObject obj;
            obj["op"] = JsonValue(std::string("var"));
            obj["name"] = JsonValue(node.text);
            return JsonValue(std::move(obj));
        }
        if (node.items.empty() || node.items[0].kind != SExpr::Kind::Symbol)
            throw ValidationError("Invalid S-expr call/form");

        std::string op = map_op_alias(node.items[0].text);
        JsonObject obj;

        // v0.8: a function defined in this module wins over a built-in of the same name
        if (module_fns().count(node.items[0].text)) return make_call(node);

        static const std::set<std::string> bin_ops = {
            "add", "sub", "mul", "div", "mod", "pow", "eq", "neq", "lt", "lte", "gt", "gte", "and", "or",
            "bit_and", "bit_or", "bit_xor", "shl", "shr", "min", "max",
            "wadd", "wsub", "wmul", "divmod"
        };
        static const std::set<std::string> un_ops = {
            "abs", "to_float", "to_int", "str_len", "str_upper", "str_lower", "int_to_str", "float_to_str",
            "not", "print", "arr_len", "len", "bit_not", "sqrt", "sb_str",
            "popcnt", "clz", "sin", "cos", "tan", "exp", "log", "floor", "ceil", "round",
            "trim", "bytes_len", "read_text", "read_bytes", "file_exists", "hash", "scan_lines",
            "heap_pop", "keys", "parse_int"
        };
        static const std::set<std::string> cset_ops = {
            "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^="
        };

        if (op == "and" || op == "or") {
            if (node.items.size() < 3)
                throw ValidationError("Logical op '" + op + "' requires at least 2 args");
            JsonValue acc = sexpr_to_expr(node.items.back());
            for (size_t i = node.items.size() - 1; i-- > 1;) {
                JsonObject pair;
                pair["op"] = JsonValue(op);
                pair["left"] = sexpr_to_expr(node.items[i]);
                pair["right"] = std::move(acc);
                acc = JsonValue(std::move(pair));
            }
            return acc;
        }
        if (op == "add" || op == "mul") {
            if (node.items.size() < 3)
                throw ValidationError("Variadic op '" + node.items[0].text + "' requires at least 2 args");
            JsonValue acc = sexpr_to_expr(node.items[1]);
            for (size_t i = 2; i < node.items.size(); ++i) {
                JsonObject pair;
                pair["op"] = JsonValue(op);
                pair["left"] = std::move(acc);
                pair["right"] = sexpr_to_expr(node.items[i]);
                acc = JsonValue(std::move(pair));
            }
            return acc;
        }
        if (bin_ops.count(op)) {
            if (node.items.size() != 3) throw ValidationError("Binary op '" + op + "' requires 2 args" +
                                                               (op == "sub" && node.items.size() == 2 ? " (to negate x, write (- 0 x))" : ""));
            obj["op"] = JsonValue(op);
            obj["left"] = sexpr_to_expr(node.items[1]);
            obj["right"] = sexpr_to_expr(node.items[2]);
            return JsonValue(std::move(obj));
        }
        if (un_ops.count(op)) {
            if (node.items.size() != 2) throw ValidationError("Unary op '" + op + "' requires 1 arg");
            obj["op"] = JsonValue(op);
            obj["arg"] = sexpr_to_expr(node.items[1]);
            return JsonValue(std::move(obj));
        }
        if (cset_ops.count(op)) {
            if (node.items.size() != 3 || node.items[1].kind != SExpr::Kind::Symbol)
                throw ValidationError("Compound assign '" + op + "' requires (" + op + " var expr)");
            obj["op"] = JsonValue(std::string("cset"));
            obj["kind"] = JsonValue(op);
            obj["name"] = JsonValue(node.items[1].text);
            obj["value"] = sexpr_to_expr(node.items[2]);
            return JsonValue(std::move(obj));
        }
        if (op == "do") {
            return desugar_do(node.items, 1);
        }
        if (op == "when") {
            if (node.items.size() < 3) throw ValidationError("when requires (when cond body...)");
            obj["op"] = JsonValue(op);
            obj["cond"] = sexpr_to_expr(node.items[1]);
            obj["body"] = (node.items.size() == 3) ? sexpr_to_expr(node.items[2]) : desugar_do(node.items, 2);
            return JsonValue(std::move(obj));
        }
        if (op == "cond") {
            if (node.items.size() < 2) throw ValidationError("cond requires at least 1 branch");
            JsonValue acc;
            for (size_t i = node.items.size(); i-- > 1;) {
                const auto& br = node.items[i];
                if (br.kind != SExpr::Kind::List || br.items.size() < 2)
                    throw ValidationError("cond branch must be (pred body...)");
                if (i == node.items.size() - 1 && br.items[0].kind == SExpr::Kind::Symbol &&
                    (br.items[0].text == "_" || br.items[0].text == "else")) {
                    acc = sexpr_to_body(br.items, 1);
                } else if (acc.is_null()) {  // no default: the last branch is a `when`, so the cond is void
                    JsonObject wo;
                    wo["op"] = JsonValue(std::string("when"));
                    wo["cond"] = sexpr_to_expr(br.items[0]);
                    wo["body"] = sexpr_to_body(br.items, 1);
                    acc = JsonValue(std::move(wo));
                } else {
                    JsonObject ifo;
                    ifo["op"] = JsonValue(std::string("if"));
                    ifo["cond"] = sexpr_to_expr(br.items[0]);
                    ifo["then"] = sexpr_to_body(br.items, 1);
                    ifo["else"] = std::move(acc);
                    acc = JsonValue(std::move(ifo));
                }
            }
            return acc;
        }
        if (op == "for") {
            if (node.items.size() < 5 || node.items[1].kind != SExpr::Kind::Symbol)
                throw ValidationError("for requires (for var start end body...)");
            obj["op"] = JsonValue(op);
            obj["var"] = JsonValue(node.items[1].text);
            obj["start"] = sexpr_to_expr(node.items[2]);
            obj["end"] = sexpr_to_expr(node.items[3]);
            obj["body"] = (node.items.size() == 5) ? sexpr_to_expr(node.items[4]) : desugar_do(node.items, 4);
            return JsonValue(std::move(obj));
        }
        if (op == "forr") {
            if (node.items.size() < 6 || node.items[1].kind != SExpr::Kind::Symbol)
                throw ValidationError("forr requires (forr var start end step body...)");
            obj["op"] = JsonValue(op);
            obj["var"] = JsonValue(node.items[1].text);
            obj["start"] = sexpr_to_expr(node.items[2]);
            obj["end"] = sexpr_to_expr(node.items[3]);
            obj["step"] = sexpr_to_expr(node.items[4]);
            obj["body"] = (node.items.size() == 6) ? sexpr_to_expr(node.items[5]) : desugar_do(node.items, 5);
            return JsonValue(std::move(obj));
        }
        if (op == "break" || op == "continue") {
            if (node.items.size() != 1) throw ValidationError(op + " takes no args");
            obj["op"] = JsonValue(op);
            return JsonValue(std::move(obj));
        }
        if (op == "sbuf") {
            if (node.items.size() != 1) throw ValidationError("sbuf takes no args");
            obj["op"] = JsonValue(op);
            return JsonValue(std::move(obj));
        }
        if (op == "sb_push") {
            if (node.items.size() != 3) throw ValidationError("sb_push requires (sb_push sb str)");
            obj["op"] = JsonValue(op);
            obj["sb"] = sexpr_to_expr(node.items[1]);
            obj["str"] = sexpr_to_expr(node.items[2]);
            return JsonValue(std::move(obj));
        }
        if (op == "sb_fmt") {
            if (node.items.size() < 3 || node.items[2].kind != SExpr::Kind::String)
                throw ValidationError("sb_fmt requires (sb_fmt sb \"pattern\" args...)");
            obj["op"] = JsonValue(op);
            obj["sb"] = sexpr_to_expr(node.items[1]);
            obj["pattern"] = JsonValue(node.items[2].text);
            JsonArray args;
            for (size_t i = 3; i < node.items.size(); ++i) args.push_back(sexpr_to_expr(node.items[i]));
            obj["args"] = JsonValue(std::move(args));
            return JsonValue(std::move(obj));
        }
        if (op == "fmt") {
            if (node.items.size() < 2 || node.items[1].kind != SExpr::Kind::String)
                throw ValidationError("fmt requires (fmt \"pattern\" args...)");
            obj["op"] = JsonValue(op);
            obj["pattern"] = JsonValue(node.items[1].text);
            JsonArray args;
            for (size_t i = 2; i < node.items.size(); ++i) args.push_back(sexpr_to_expr(node.items[i]));
            obj["args"] = JsonValue(std::move(args));
            return JsonValue(std::move(obj));
        }
        if (op == "str_concat") {
            obj["op"] = JsonValue(op);
            JsonArray arr;
            for (size_t i = 1; i < node.items.size(); ++i) arr.push_back(sexpr_to_expr(node.items[i]));
            obj["args"] = JsonValue(std::move(arr));
            return JsonValue(std::move(obj));
        }
        if (op == "str_slice") {
            if (node.items.size() != 4) throw ValidationError("str_slice requires 3 args");
            obj["op"] = JsonValue(op);
            obj["str"] = sexpr_to_expr(node.items[1]);
            obj["start"] = sexpr_to_expr(node.items[2]);
            obj["end"] = sexpr_to_expr(node.items[3]);
            return JsonValue(std::move(obj));
        }
        if (op == "str_contains") {
            if (node.items.size() != 3) throw ValidationError("str_contains requires 2 args");
            obj["op"] = JsonValue(op);
            obj["str"] = sexpr_to_expr(node.items[1]);
            obj["sub"] = sexpr_to_expr(node.items[2]);
            return JsonValue(std::move(obj));
        }
        if (op == "str_replace") {
            if (node.items.size() != 4) throw ValidationError("str_replace requires 3 args");
            obj["op"] = JsonValue(op);
            obj["str"] = sexpr_to_expr(node.items[1]);
            obj["old"] = sexpr_to_expr(node.items[2]);
            obj["new"] = sexpr_to_expr(node.items[3]);
            return JsonValue(std::move(obj));
        }
        if (op == "let") {
            if (node.items.size() != 4 || node.items[1].kind != SExpr::Kind::Symbol)
                throw ValidationError("let requires (let name value body)");
            obj["op"] = JsonValue(op);
            obj["name"] = JsonValue(node.items[1].text);
            obj["value"] = sexpr_to_expr(node.items[2]);
            obj["in"] = sexpr_to_expr(node.items[3]);
            return JsonValue(std::move(obj));
        }
        if (op == "if") {
            if (node.items.size() != 4) throw ValidationError("if requires 3 args");
            obj["op"] = JsonValue(op);
            obj["cond"] = sexpr_to_expr(node.items[1]);
            obj["then"] = sexpr_to_expr(node.items[2]);
            obj["else"] = sexpr_to_expr(node.items[3]);
            return JsonValue(std::move(obj));
        }
        if (op == "seq") {
            obj["op"] = JsonValue(op);
            JsonArray steps;
            for (size_t i = 1; i < node.items.size(); ++i) steps.push_back(sexpr_to_expr(node.items[i]));
            obj["steps"] = JsonValue(std::move(steps));
            return JsonValue(std::move(obj));
        }
        if (op == "set") {
            if (node.items.size() != 3 || node.items[1].kind != SExpr::Kind::Symbol)
                throw ValidationError("set requires (set name value)");
            obj["op"] = JsonValue(op);
            obj["name"] = JsonValue(node.items[1].text);
            obj["value"] = sexpr_to_expr(node.items[2]);
            return JsonValue(std::move(obj));
        }
        if (op == "while") {
            if (node.items.size() < 3) throw ValidationError("while requires (while cond body...)");
            obj["op"] = JsonValue(op);
            obj["cond"] = sexpr_to_expr(node.items[1]);
            obj["body"] = (node.items.size() == 3) ? sexpr_to_expr(node.items[2]) : desugar_do(node.items, 2);
            return JsonValue(std::move(obj));
        }
        if (op == "arr_new") {
            if (node.items.size() != 3) throw ValidationError("arr_new requires (arr_new size init)");
            obj["op"] = JsonValue(op);
            obj["size"] = sexpr_to_expr(node.items[1]);
            obj["init"] = sexpr_to_expr(node.items[2]);
            return JsonValue(std::move(obj));
        }
        if (op == "arr_get") {
            if (node.items.size() != 3) throw ValidationError("arr_get requires (arr_get arr idx)");
            obj["op"] = JsonValue(op);
            obj["arr"] = sexpr_to_expr(node.items[1]);
            obj["idx"] = sexpr_to_expr(node.items[2]);
            return JsonValue(std::move(obj));
        }
        if (op == "arr_set") {
            if (node.items.size() != 4) throw ValidationError("arr_set requires (arr_set arr idx val)");
            obj["op"] = JsonValue(op);
            obj["arr"] = sexpr_to_expr(node.items[1]);
            obj["idx"] = sexpr_to_expr(node.items[2]);
            obj["val"] = sexpr_to_expr(node.items[3]);
            return JsonValue(std::move(obj));
        }

        // Phase 2: Cast, clamp, Vec<T>, Arr<T,N>, Slice<T>, StrView, struct/enum/Tuple, Opt/Res/?/match, Map/Set
        if (op == "as") {
            if (node.items.size() != 3) throw ValidationError("as requires (as Type expr)");
            obj["op"] = JsonValue(std::string("cast"));
            obj["type"] = JsonValue(sexpr_to_type_str(node.items[1]));
            obj["arg"] = sexpr_to_expr(node.items[2]);
            return JsonValue(std::move(obj));
        }
        if (op == "clamp") {
            if (node.items.size() != 4) throw ValidationError("clamp requires (clamp val lo hi)");
            obj["op"] = JsonValue(op);
            obj["val"] = sexpr_to_expr(node.items[1]);
            obj["lo"] = sexpr_to_expr(node.items[2]);
            obj["hi"] = sexpr_to_expr(node.items[3]);
            return JsonValue(std::move(obj));
        }
        if (op == "vec_new") {
            if (node.items.size() != 4) throw ValidationError("vec_new requires (vec_new T size init)");
            obj["op"] = JsonValue(op);
            obj["elem_type"] = JsonValue(sexpr_to_type_str(node.items[1]));
            obj["size"] = sexpr_to_expr(node.items[2]);
            obj["init"] = sexpr_to_expr(node.items[3]);
            return JsonValue(std::move(obj));
        }
        if (op == "vec_lit" || op == "arr_fixed") {
            if (node.items.size() < 2) throw ValidationError(op + " requires (" + op + " T items...)");
            obj["op"] = JsonValue(op);
            obj["elem_type"] = JsonValue(sexpr_to_type_str(node.items[1]));
            JsonArray items;
            for (size_t i = 2; i < node.items.size(); ++i) items.push_back(sexpr_to_expr(node.items[i]));
            obj["items"] = JsonValue(std::move(items));
            return JsonValue(std::move(obj));
        }
        if (op == "vec_push" || op == "heap_push") {
            if (node.items.size() != 3) throw ValidationError(op + " requires (" + op + " vec val)");
            obj["op"] = JsonValue(op);
            obj["vec"] = sexpr_to_expr(node.items[1]);
            obj["val"] = sexpr_to_expr(node.items[2]);
            return JsonValue(std::move(obj));
        }
        if (op == "vec_pop") {
            if (node.items.size() != 2) throw ValidationError("vec_pop requires (vec_pop vec)");
            obj["op"] = JsonValue(op);
            obj["arg"] = sexpr_to_expr(node.items[1]);
            return JsonValue(std::move(obj));
        }
        if (op == "slice_of" || op == "strv") {
            if (node.items.size() != 4) throw ValidationError(op + " requires (" + op + " src start end)");
            obj["op"] = JsonValue(op);
            obj["src"] = sexpr_to_expr(node.items[1]);
            obj["start"] = sexpr_to_expr(node.items[2]);
            obj["end"] = sexpr_to_expr(node.items[3]);
            return JsonValue(std::move(obj));
        }
        if (op == "make") {
            if (node.items.size() < 2) throw ValidationError("make requires (make StructType args...)");
            obj["op"] = JsonValue(std::string("struct_new"));
            obj["type"] = JsonValue(sexpr_to_type_str(node.items[1]));
            JsonArray args;
            for (size_t i = 2; i < node.items.size(); ++i) args.push_back(sexpr_to_expr(node.items[i]));
            obj["args"] = JsonValue(std::move(args));
            return JsonValue(std::move(obj));
        }
        if (op == "field_get") {
            if (node.items.size() != 3 || node.items[2].kind != SExpr::Kind::Symbol)
                throw ValidationError(". requires (. obj field)");
            obj["op"] = JsonValue(op);
            obj["obj"] = sexpr_to_expr(node.items[1]);
            obj["field"] = JsonValue(node.items[2].text);
            return JsonValue(std::move(obj));
        }
        if (op == "with") {
            if (node.items.size() != 4 || node.items[2].kind != SExpr::Kind::Symbol)
                throw ValidationError("with requires (with obj field val)");
            obj["op"] = JsonValue(std::string("field_set"));
            obj["obj"] = sexpr_to_expr(node.items[1]);
            obj["field"] = JsonValue(node.items[2].text);
            obj["val"] = sexpr_to_expr(node.items[3]);
            return JsonValue(std::move(obj));
        }
        if (op == "tup") {
            if (node.items.size() < 2) throw ValidationError("tup requires at least 1 element");
            obj["op"] = JsonValue(std::string("tup_new"));
            JsonArray items;
            for (size_t i = 1; i < node.items.size(); ++i) items.push_back(sexpr_to_expr(node.items[i]));
            obj["items"] = JsonValue(std::move(items));
            return JsonValue(std::move(obj));
        }
        if (op == "tup_get") {
            if (node.items.size() != 3 || node.items[2].kind != SExpr::Kind::Int)
                throw ValidationError("tup_get requires (tup_get tup idx_int)");
            obj["op"] = JsonValue(op);
            obj["tup"] = sexpr_to_expr(node.items[1]);
            obj["idx"] = JsonValue(node.items[2].int_val);
            return JsonValue(std::move(obj));
        }
        if (op == "some" || op == "ok" || op == "err") {
            if (node.items.size() != 2) throw ValidationError(op + " requires 1 arg");
            obj["op"] = JsonValue(op == "some" ? std::string("opt_some") : (op == "ok" ? std::string("res_ok") : std::string("res_err")));
            obj["arg"] = sexpr_to_expr(node.items[1]);
            return JsonValue(std::move(obj));
        }
        if (op == "none") {
            if (node.items.size() != 2) throw ValidationError("none requires (none T)");
            obj["op"] = JsonValue(std::string("opt_none"));
            obj["elem_type"] = JsonValue(sexpr_to_type_str(node.items[1]));
            return JsonValue(std::move(obj));
        }
        if (op == "variant") {
            if (node.items.size() < 3 || node.items[1].kind != SExpr::Kind::Symbol || node.items[2].kind != SExpr::Kind::Symbol)
                throw ValidationError("variant requires (variant EnumName VariantName args...)");
            obj["op"] = JsonValue(std::string("enum_new"));
            obj["enum"] = JsonValue(node.items[1].text);
            obj["variant"] = JsonValue(node.items[2].text);
            JsonArray args;
            for (size_t i = 3; i < node.items.size(); ++i) args.push_back(sexpr_to_expr(node.items[i]));
            obj["args"] = JsonValue(std::move(args));
            return JsonValue(std::move(obj));
        }
        if (op.find("::") != std::string::npos) {
            size_t sep = op.find("::");
            obj["op"] = JsonValue(std::string("enum_new"));
            obj["enum"] = JsonValue(op.substr(0, sep));
            obj["variant"] = JsonValue(op.substr(sep + 2));
            JsonArray args;
            for (size_t i = 1; i < node.items.size(); ++i) args.push_back(sexpr_to_expr(node.items[i]));
            obj["args"] = JsonValue(std::move(args));
            return JsonValue(std::move(obj));
        }
        if (op == "try_unwrap") {
            if (node.items.size() != 2) throw ValidationError("? requires (? expr)");
            obj["op"] = JsonValue(op);
            obj["arg"] = sexpr_to_expr(node.items[1]);
            return JsonValue(std::move(obj));
        }
        if (op == "match") {
            if (node.items.size() < 3) throw ValidationError("match requires (match target arms...)");
            obj["op"] = JsonValue(op);
            obj["target"] = sexpr_to_expr(node.items[1]);
            JsonArray arms;
            for (size_t i = 2; i < node.items.size(); ++i) {
                const auto& arm = node.items[i];
                if (arm.kind != SExpr::Kind::List || arm.items.size() < 2)
                    throw ValidationError("match arm must be (pat body...) or (pat (when guard) body...)");
                JsonObject ao;
                ao["pat"] = sexpr_to_pattern(arm.items[0]);
                const auto& g = arm.items[1];  // (when cond) is a guard; (when cond body...) is a statement
                const bool has_guard = arm.items.size() > 2 && g.kind == SExpr::Kind::List && g.items.size() == 2 &&
                                       g.items[0].kind == SExpr::Kind::Symbol && g.items[0].text == "when";
                if (has_guard) ao["guard"] = sexpr_to_expr(g.items[1]);
                ao["body"] = sexpr_to_body(arm.items, has_guard ? 2 : 1);
                arms.push_back(JsonValue(std::move(ao)));
            }
            obj["arms"] = JsonValue(std::move(arms));
            return JsonValue(std::move(obj));
        }
        if (op == "map_new") {
            if (node.items.size() != 3) throw ValidationError("map_new requires (map_new K V)");
            obj["op"] = JsonValue(op);
            obj["key_type"] = JsonValue(sexpr_to_type_str(node.items[1]));
            obj["val_type"] = JsonValue(sexpr_to_type_str(node.items[2]));
            return JsonValue(std::move(obj));
        }
        if (op == "map_get" || op == "map_has" || op == "map_del") {
            if (node.items.size() != 3) throw ValidationError(op + " requires 2 args");
            obj["op"] = JsonValue(op);
            obj["map"] = sexpr_to_expr(node.items[1]);
            obj["key"] = sexpr_to_expr(node.items[2]);
            return JsonValue(std::move(obj));
        }
        if (op == "map_put") {
            if (node.items.size() != 4) throw ValidationError("map_put requires (map_put m k v)");
            obj["op"] = JsonValue(op);
            obj["map"] = sexpr_to_expr(node.items[1]);
            obj["key"] = sexpr_to_expr(node.items[2]);
            obj["val"] = sexpr_to_expr(node.items[3]);
            return JsonValue(std::move(obj));
        }
        if (op == "madd") {
            if (node.items.size() != 4) throw ValidationError("madd requires (madd m k delta)");
            obj["op"] = JsonValue(op);
            obj["map"] = sexpr_to_expr(node.items[1]);
            obj["key"] = sexpr_to_expr(node.items[2]);
            obj["delta"] = sexpr_to_expr(node.items[3]);
            return JsonValue(std::move(obj));
        }
        if (op == "set_new") {
            if (node.items.size() != 2) throw ValidationError("set_new requires (set_new T)");
            obj["op"] = JsonValue(op);
            obj["elem_type"] = JsonValue(sexpr_to_type_str(node.items[1]));
            return JsonValue(std::move(obj));
        }
        if (op == "set_add" || op == "set_has" || op == "set_del") {
            if (node.items.size() != 3) throw ValidationError(op + " requires 2 args");
            obj["op"] = JsonValue(op);
            obj["set"] = sexpr_to_expr(node.items[1]);
            obj["val"] = sexpr_to_expr(node.items[2]);
            return JsonValue(std::move(obj));
        }

        // Phase 3: Stream fusion pipe |>, text/regex/bytes/fs primitives
        if (op == "pipe") {
            return desugar_pipe(node.items);
        }
        if (op == "fields" || op == "split" || op == "join" || op == "re_match" || op == "re_find" ||
            op == "bytes_get" || op == "write_text" || op == "write_bytes") {
            if (node.items.size() != 3) throw ValidationError(op + " requires 2 args");
            obj["op"] = JsonValue(op);
            obj["a"] = sexpr_to_expr(node.items[1]);
            obj["b"] = sexpr_to_expr(node.items[2]);
            return JsonValue(std::move(obj));
        }
        if (op == "re_sub" || op == "bytes_set" || op == "pack" || op == "unpack") {
            if (node.items.size() != 4) throw ValidationError(op + " requires 3 args");
            obj["op"] = JsonValue(op);
            obj["a"] = sexpr_to_expr(node.items[1]);
            obj["b"] = sexpr_to_expr(node.items[2]);
            obj["c"] = sexpr_to_expr(node.items[3]);
            return JsonValue(std::move(obj));
        }
        if (op == "bytes_new") {
            if (node.items.size() != 2) throw ValidationError("bytes_new requires (bytes_new size)");
            obj["op"] = JsonValue(op);
            obj["arg"] = sexpr_to_expr(node.items[1]);
            return JsonValue(std::move(obj));
        }
        if (op == "sort") {
            if (node.items.size() != 2) throw ValidationError("sort requires (sort vec)");
            obj["op"] = JsonValue(op);
            obj["arg"] = sexpr_to_expr(node.items[1]);
            return JsonValue(std::move(obj));
        }
        if (op == "sort_by") {
            if (node.items.size() != 3) throw ValidationError("sort_by requires (sort_by vec (lam (x) key)) or (sort_by vec fn)");
            obj["op"] = JsonValue(op);
            obj["vec"] = sexpr_to_expr(node.items[1]);
            const auto& f = node.items[2];
            if (f.kind == SExpr::Kind::List && f.items.size() >= 3 &&
                f.items[0].kind == SExpr::Kind::Symbol && f.items[0].text == "lam" &&
                f.items[1].kind == SExpr::Kind::List && f.items[1].items.size() == 1 &&
                f.items[1].items[0].kind == SExpr::Kind::Symbol) {
                obj["var"] = JsonValue(f.items[1].items[0].text);
                obj["key"] = sexpr_to_body(f.items, 2);
            } else if (f.kind == SExpr::Kind::Symbol) {
                obj["var"] = JsonValue(std::string(kSortByFnVar));
                obj["key"] = apply_lam_or_fn(f, kSortByFnVar);
            } else {
                throw ValidationError("sort_by key must be (lam (x) key) or a function name");
            }
            return JsonValue(std::move(obj));
        }
        if (op == "call_t") {
            // Explicit generic call: (call_t fn (T1 T2) args...)
            if (node.items.size() < 3 || node.items[1].kind != SExpr::Kind::Symbol || node.items[2].kind != SExpr::Kind::List)
                throw ValidationError("call_t requires (call_t fn (T1 ...) args...)");
            obj["op"] = JsonValue(std::string("call"));
            obj["fn"] = JsonValue(node.items[1].text);
            JsonArray targs;
            for (const auto& t : node.items[2].items) targs.push_back(JsonValue(sexpr_to_type_str(t)));
            obj["type_args"] = JsonValue(std::move(targs));
            JsonArray args;
            for (size_t i = 3; i < node.items.size(); ++i) args.push_back(sexpr_to_expr(node.items[i]));
            obj["args"] = JsonValue(std::move(args));
            return JsonValue(std::move(obj));
        }

        return make_call(node);
    }

    static JsonValue make_call(const SExpr& node) {
        JsonObject obj;
        obj["op"] = JsonValue(std::string("call"));
        obj["fn"] = JsonValue(node.items[0].text);
        JsonArray args;
        for (size_t i = 1; i < node.items.size(); ++i) args.push_back(sexpr_to_expr(node.items[i]));
        obj["args"] = JsonValue(std::move(args));
        return JsonValue(std::move(obj));
    }

    // Names of the functions the module being parsed defines or imports; they win over built-ins
    static std::set<std::string>& module_fns() {
        static std::set<std::string> names;
        return names;
    }

public:
    explicit SExprParser(const std::string& src) : src_(src) {}

    // Read only the top level: names of the functions and targets of the `use` forms.
    void scan_module(std::set<std::string>& fns, std::vector<std::string>& uses) {
        const SExpr root = parse_node();
        for (const auto& it : root.items) {
            if (it.kind != SExpr::Kind::List || it.items.size() < 2) continue;
            if (it.items[0].text == "fn") fns.insert(it.items[1].text);
            else if (it.items[0].text == "use") uses.push_back(it.items[1].text);
        }
    }

    JsonValue parse_module(std::set<std::string> known_fns = {}) {
        SExpr root = parse_node();
        const size_t root_close = pos_ > 0 ? pos_ - 1 : 0;
        skip_ws();
        if (pos_ < src_.size()) {
            if (src_[pos_] == ')') {
                throw ValidationError("unexpected ')' at line " + std::to_string(line_at(pos_)));
            }
            // The module list closed before the end of the file: usually an
            // extra ')' earlier on. Point at the ')' that closed the module.
            throw ValidationError("unexpected trailing token at line " +
                std::to_string(line_at(pos_)) + ": " + snippet_at(pos_) +
                " (the module was closed by ')' at line " + std::to_string(line_at(root_close)) +
                "; extra ')' there?)");
        }
        if (root.kind != SExpr::Kind::List || root.items.size() < 2 ||
            (root.items[0].text != "module" && root.items[0].text != "mod"))
            throw ValidationError("Compact AILang file must start with (mod <name> ...) or (module <name> ...)");

        JsonObject prog;
        prog["ailang_version"] = JsonValue(std::string("0.1"));
        prog["module"] = JsonValue(root.items[1].text);
        JsonObject fns;
        JsonObject externs;
        JsonObject structs;
        JsonObject enums;
        JsonObject type_aliases;
        JsonArray uses;
        JsonArray links;
        JsonArray tests;
        JsonArray props;

        module_fns() = std::move(known_fns);
        for (size_t i = 2; i < root.items.size(); ++i) {
            const auto& it = root.items[i];
            if (it.kind == SExpr::Kind::List && it.items.size() > 1 && it.items[0].text == "fn")
                module_fns().insert(it.items[1].text);
        }

        for (size_t i = 2; i < root.items.size(); ++i) {
            const auto& item = root.items[i];
            if (item.kind != SExpr::Kind::List || item.items.empty())
                throw ValidationError("Invalid top-level form in module");
            const std::string& head = item.items[0].text;

            if (head == "use") {
                if (item.items.size() != 2) throw ValidationError("Invalid use form");
                uses.push_back(JsonValue(item.items[1].text));
            } else if (head == "link") {
                if (item.items.size() != 2 ||
                    (item.items[1].kind != SExpr::Kind::String && item.items[1].kind != SExpr::Kind::Symbol))
                    throw ValidationError("link requires (link \"path_or_lib\")");
                links.push_back(JsonValue(item.items[1].text));
            } else if (head == "extern") {
                if (item.items.size() < 4 || item.items.size() > 5 ||
                    item.items[1].kind != SExpr::Kind::Symbol || item.items[2].kind != SExpr::Kind::List)
                    throw ValidationError("extern requires (extern name ((arg Type)...) RetType [!(ffi ...)])");
                const std::string& ext_name = item.items[1].text;
                JsonObject ext_obj;
                JsonArray params;
                for (const auto& p : item.items[2].items) {
                    if (p.kind != SExpr::Kind::List || p.items.size() != 2)
                        throw ValidationError("Invalid param in extern " + ext_name);
                    JsonObject po;
                    po["name"] = JsonValue(p.items[0].text);
                    po["type"] = JsonValue(sexpr_to_type_str(p.items[1]));
                    params.push_back(JsonValue(std::move(po)));
                }
                ext_obj["params"] = JsonValue(std::move(params));
                ext_obj["returns"] = JsonValue(sexpr_to_type_str(item.items[3]));
                JsonArray effects;
                bool has_ffi = false;
                if (item.items.size() == 5) {
                    const auto& eff_list = item.items[4];
                    if (eff_list.kind != SExpr::Kind::List || eff_list.items.empty() || eff_list.items[0].text != "eff")
                        throw ValidationError("Invalid effects in extern " + ext_name);
                    for (size_t e = 1; e < eff_list.items.size(); ++e) {
                        const std::string& es = eff_list.items[e].text;
                        if (es == "ffi") has_ffi = true;
                        effects.push_back(JsonValue(es));
                    }
                }
                if (!has_ffi) effects.insert(effects.begin(), JsonValue(std::string("ffi")));
                ext_obj["effects"] = JsonValue(std::move(effects));
                if (externs.count(ext_name)) throw ValidationError("Duplicate extern '" + ext_name + "'");
                externs[ext_name] = JsonValue(std::move(ext_obj));
            } else if (head == "type") {
                if (item.items.size() != 3 || item.items[1].kind != SExpr::Kind::Symbol)
                    throw ValidationError("type requires (type Alias Target)");
                if (type_aliases.count(item.items[1].text)) throw ValidationError("Duplicate type '" + item.items[1].text + "'");
                type_aliases[item.items[1].text] = JsonValue(sexpr_to_type_str(item.items[2]));
            } else if (head == "struct") {
                if (item.items.size() < 3 || item.items[1].kind != SExpr::Kind::Symbol)
                    throw ValidationError("struct requires (struct Name (field Type)...)");
                JsonObject sobj;
                size_t fidx = 2;
                // Optional generic type params: ((T) (U)) or (type_params T U)
                JsonArray tparams;
                if (item.items[2].kind == SExpr::Kind::List && !item.items[2].items.empty() &&
                    item.items[2].items[0].kind == SExpr::Kind::Symbol && item.items[2].items[0].text == "type_params") {
                    for (size_t k = 1; k < item.items[2].items.size(); ++k)
                        tparams.push_back(JsonValue(item.items[2].items[k].text));
                    fidx = 3;
                }
                sobj["type_params"] = JsonValue(std::move(tparams));
                JsonArray fields;
                for (size_t k = fidx; k < item.items.size(); ++k) {
                    const auto& f = item.items[k];
                    if (f.kind != SExpr::Kind::List || f.items.size() != 2 || f.items[0].kind != SExpr::Kind::Symbol)
                        throw ValidationError("Invalid struct field in " + item.items[1].text);
                    JsonObject fo;
                    fo["name"] = JsonValue(f.items[0].text);
                    fo["type"] = JsonValue(sexpr_to_type_str(f.items[1]));
                    fields.push_back(JsonValue(std::move(fo)));
                }
                sobj["fields"] = JsonValue(std::move(fields));
                if (structs.count(item.items[1].text)) throw ValidationError("Duplicate struct '" + item.items[1].text + "'");
                structs[item.items[1].text] = JsonValue(std::move(sobj));
            } else if (head == "enum") {
                if (item.items.size() < 3 || item.items[1].kind != SExpr::Kind::Symbol)
                    throw ValidationError("enum requires (enum Name (Variant T...)...)");
                JsonObject eobj;
                JsonArray variants;
                for (size_t k = 2; k < item.items.size(); ++k) {
                    const auto& v = item.items[k];
                    if (v.kind != SExpr::Kind::List || v.items.empty() || v.items[0].kind != SExpr::Kind::Symbol)
                        throw ValidationError("Invalid enum variant in " + item.items[1].text);
                    JsonObject vo;
                    vo["name"] = JsonValue(v.items[0].text);
                    JsonArray vtypes;
                    for (size_t t = 1; t < v.items.size(); ++t) vtypes.push_back(JsonValue(sexpr_to_type_str(v.items[t])));
                    vo["types"] = JsonValue(std::move(vtypes));
                    variants.push_back(JsonValue(std::move(vo)));
                }
                eobj["variants"] = JsonValue(std::move(variants));
                if (enums.count(item.items[1].text)) throw ValidationError("Duplicate enum '" + item.items[1].text + "'");
                enums[item.items[1].text] = JsonValue(std::move(eobj));
            } else if (head == "fn") {
                if (item.items.size() < 5) throw ValidationError("Invalid fn form");
                const std::string& fn_name = item.items[1].text;
                JsonObject fn_obj;
                size_t idx = 2;
                JsonArray tparams;
                if (item.items[idx].kind == SExpr::Kind::List && !item.items[idx].items.empty() &&
                    item.items[idx].items[0].kind == SExpr::Kind::Symbol && item.items[idx].items[0].text == "type_params") {
                    for (size_t k = 1; k < item.items[idx].items.size(); ++k)
                        tparams.push_back(JsonValue(item.items[idx].items[k].text));
                    ++idx;
                }
                fn_obj["type_params"] = JsonValue(std::move(tparams));

                JsonArray params;
                for (const auto& p : item.items[idx].items) {
                    if (p.kind != SExpr::Kind::List || p.items.size() != 2)
                        throw ValidationError("Invalid param in " + fn_name);
                    JsonObject po;
                    for (const auto& q : params)
                        if (q.get("name").as_string() == p.items[0].text) throw ValidationError("Duplicate param '" + p.items[0].text + "' in " + fn_name);
                    po["name"] = JsonValue(p.items[0].text);
                    po["type"] = JsonValue(sexpr_to_type_str(p.items[1]));
                    params.push_back(JsonValue(std::move(po)));
                }
                fn_obj["params"] = JsonValue(std::move(params));
                ++idx;
                fn_obj["returns"] = JsonValue(sexpr_to_type_str(item.items[idx]));
                ++idx;

                JsonArray effects;
                if (idx < item.items.size() && item.items[idx].kind == SExpr::Kind::List &&
                    !item.items[idx].items.empty() && item.items[idx].items[0].text == "eff") {
                    const auto& eff_list = item.items[idx];
                    for (size_t e = 1; e < eff_list.items.size(); ++e)
                        effects.push_back(JsonValue(eff_list.items[e].text));
                    ++idx;
                }
                fn_obj["effects"] = JsonValue(std::move(effects));

                JsonArray pre, post;
                while (idx + 1 < item.items.size()) {
                    const auto& sub = item.items[idx];
                    if (sub.kind == SExpr::Kind::List && !sub.items.empty() && sub.items[0].text == "pre") {
                        for (size_t k = 1; k < sub.items.size(); ++k) pre.push_back(sexpr_to_expr(sub.items[k]));
                        ++idx;
                    } else if (sub.kind == SExpr::Kind::List && !sub.items.empty() && sub.items[0].text == "post") {
                        for (size_t k = 1; k < sub.items.size(); ++k) post.push_back(sexpr_to_expr(sub.items[k]));
                        ++idx;
                    } else {
                        break;
                    }
                }
                if (idx >= item.items.size()) throw ValidationError("Missing body in " + fn_name);
                fn_obj["pre"] = JsonValue(std::move(pre));
                fn_obj["post"] = JsonValue(std::move(post));
                fn_obj["body"] = sexpr_to_body(item.items, idx);
                if (fns.count(fn_name)) throw ValidationError("Duplicate fn '" + fn_name + "'");
                fns[fn_name] = JsonValue(std::move(fn_obj));
            } else if (head == "test") {
                if (item.items.size() != 4) throw ValidationError("Invalid test form");
                JsonObject tc;
                tc["name"] = JsonValue(item.items[1].text);
                const auto& call_node = item.items[2];
                if (call_node.kind != SExpr::Kind::List || call_node.items.empty())
                    throw ValidationError("Test call must be (fn args...)");
                tc["call"] = JsonValue(call_node.items[0].text);
                JsonArray args;
                try {
                    for (size_t k = 1; k < call_node.items.size(); ++k) args.push_back(sexpr_to_expr(call_node.items[k]));
                } catch (const ValidationError& err) {
                    throw ValidationError("test " + item.items[1].text + ": " + err.what() + "; write (test name (fn args...) expected)");
                }
                tc["args"] = JsonValue(std::move(args));
                tc["expect"] = sexpr_to_expr(item.items[3]);
                tests.push_back(JsonValue(std::move(tc)));
            } else if (head == "prop") {
                if (item.items.size() != 4 || item.items[1].kind != SExpr::Kind::Symbol || item.items[2].kind != SExpr::Kind::List)
                    throw ValidationError("prop requires (prop name ((x Type)...) body)");
                JsonObject pr;
                pr["name"] = JsonValue(item.items[1].text);
                JsonArray pparams;
                for (const auto& p : item.items[2].items) {
                    if (p.kind != SExpr::Kind::List || p.items.size() != 2)
                        throw ValidationError("Invalid param in prop " + item.items[1].text);
                    JsonObject po;
                    po["name"] = JsonValue(p.items[0].text);
                    po["type"] = JsonValue(sexpr_to_type_str(p.items[1]));
                    pparams.push_back(JsonValue(std::move(po)));
                }
                pr["params"] = JsonValue(std::move(pparams));
                pr["body"] = sexpr_to_expr(item.items[3]);
                props.push_back(JsonValue(std::move(pr)));
            } else if (head == "entry") {
                if (item.items.size() != 2) throw ValidationError("Invalid entry form");
                prog["entry"] = JsonValue(item.items[1].text);
            } else {
                throw ValidationError("Unknown module item: " + head);
            }
        }
        prog["uses"] = JsonValue(std::move(uses));
        prog["links"] = JsonValue(std::move(links));
        prog["types"] = JsonValue(std::move(type_aliases));
        prog["structs"] = JsonValue(std::move(structs));
        prog["enums"] = JsonValue(std::move(enums));
        prog["externs"] = JsonValue(std::move(externs));
        prog["functions"] = JsonValue(std::move(fns));
        prog["tests"] = JsonValue(std::move(tests));
        prog["props"] = JsonValue(std::move(props));
        return JsonValue(std::move(prog));
    }
};

inline std::filesystem::path module_dir(const std::string& path) {
    std::filesystem::path dir = std::filesystem::path(path).parent_path();
    return dir.empty() ? std::filesystem::current_path() : dir;
}

inline std::filesystem::path find_used_module(const std::filesystem::path& base_dir, const std::string& target) {
    std::filesystem::path p = base_dir / target;
    if (!std::filesystem::exists(p) && p.extension().empty()) {
        if (std::filesystem::exists(p.string() + ".ail")) p = p.string() + ".ail";
        else if (std::filesystem::exists(p.string() + ".tsl")) p = p.string() + ".tsl";
    }
    return p;
}

// Names of all functions that `src` reaches through `use`, directly or not. Files that cannot be
// read or parsed are skipped here: resolve_uses_rec reports them.
inline void collect_imported_fns(const std::filesystem::path& base_dir, const std::string& src,
                                 std::set<std::string>& visited, std::set<std::string>& out) {
    if (src.find("use") == std::string::npos) return;
    std::set<std::string> own;
    std::vector<std::string> uses;
    try { SExprParser(src).scan_module(own, uses); } catch (const std::exception&) { return; }
    for (const auto& u : uses) {
        const std::filesystem::path p = find_used_module(base_dir, u);
        if (!visited.insert(std::filesystem::weakly_canonical(p).string()).second) continue;
        std::ifstream ifs(p);
        if (!ifs) continue;
        std::ostringstream ss;
        ss << ifs.rdbuf();
        std::vector<std::string> ignored;
        try { SExprParser(ss.str()).scan_module(out, ignored); } catch (const std::exception&) { continue; }
        collect_imported_fns(p.parent_path(), ss.str(), visited, out);
    }
}

inline std::set<std::string> imported_fns(const std::string& path, const std::string& src) {
    std::set<std::string> visited, out;
    if (!path.empty()) visited.insert(std::filesystem::weakly_canonical(path).string());
    collect_imported_fns(module_dir(path), src, visited, out);
    return out;
}

inline JsonValue parse_module_raw(const std::string& path, const std::string& src) {
    if ((path.size() >= 4 && path.substr(path.size() - 4) == ".tsl") ||
        (path.size() >= 4 && path.substr(path.size() - 4) == ".ail") ||
        (path.size() >= 12 && path.substr(path.size() - 12) == ".compact.ail")) {
        return SExprParser(src).parse_module(imported_fns(path, src));
    }
    for (char c : src) {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ';') continue;
        if (c == '(') return SExprParser(src).parse_module(imported_fns(path, src));
        break;
    }
    return JsonParser(src).parse();
}

inline void resolve_uses_rec(JsonObject& root_obj, const std::filesystem::path& base_dir,
                             std::set<std::string>& visited, const JsonValue& cur_mod) {
    if (!cur_mod.has("uses")) return;
    for (const auto& u : cur_mod.get("uses").as_array()) {
        std::string target = u.as_string();
        std::filesystem::path p = find_used_module(base_dir, target);
        std::string canon = std::filesystem::weakly_canonical(p).string();
        if (visited.count(canon)) continue;
        visited.insert(canon);
        std::ifstream ifs(p);
        if (!ifs) throw ValidationError("Cannot open imported module: " + p.string());
        std::ostringstream ss;
        ss << ifs.rdbuf();
        JsonValue imp = parse_module_raw(p.string(), ss.str());
        resolve_uses_rec(root_obj, p.parent_path(), visited, imp);

        // One name, one definition: a clash is an error, never a silent choice. Two exceptions: an
        // equal type alias, and the entry function of an imported module, which is not needed.
        const std::string imp_entry = imp.has("entry") && imp.get("entry").is_string() ? imp.get("entry").as_string() : "";
        auto merge_obj = [&](JsonObject& dst, const JsonValue& src_map) {
            if (!src_map.is_object()) return;
            for (const auto& [k, v] : src_map.as_object()) {
                auto it = dst.find(k);
                if (it == dst.end()) { dst[k] = v; continue; }
                if (k == imp_entry) continue;
                if (v.is_string() && it->second.is_string() && v.as_string() == it->second.as_string()) continue;
                throw ValidationError("'" + k + "' from (use \"" + target + "\") is already defined by this module or another `use`; rename one of them");
            }
        };
        if (imp.has("types")) {
            JsonObject m = root_obj["types"].is_object() ? root_obj["types"].as_object() : JsonObject{};
            merge_obj(m, imp.get("types"));
            root_obj["types"] = JsonValue(std::move(m));
        }
        if (imp.has("structs")) {
            JsonObject m = root_obj["structs"].is_object() ? root_obj["structs"].as_object() : JsonObject{};
            merge_obj(m, imp.get("structs"));
            root_obj["structs"] = JsonValue(std::move(m));
        }
        if (imp.has("enums")) {
            JsonObject m = root_obj["enums"].is_object() ? root_obj["enums"].as_object() : JsonObject{};
            merge_obj(m, imp.get("enums"));
            root_obj["enums"] = JsonValue(std::move(m));
        }
        if (imp.has("functions")) {
            JsonObject m = root_obj["functions"].is_object() ? root_obj["functions"].as_object() : JsonObject{};
            merge_obj(m, imp.get("functions"));
            root_obj["functions"] = JsonValue(std::move(m));
        }
        if (imp.has("externs")) {
            JsonObject m = root_obj["externs"].is_object() ? root_obj["externs"].as_object() : JsonObject{};
            merge_obj(m, imp.get("externs"));
            root_obj["externs"] = JsonValue(std::move(m));
        }
        if (imp.has("links") && imp.get("links").is_array()) {
            JsonArray arr = root_obj["links"].is_array() ? root_obj["links"].as_array() : JsonArray{};
            std::set<std::string> seen;
            for (const auto& x : arr) if (x.is_string()) seen.insert(x.as_string());
            for (const auto& lk : imp.get("links").as_array()) {
                if (!lk.is_string()) continue;
                std::string s = lk.as_string();
                if (!s.empty() && s[0] != '-') {
                    std::filesystem::path lp = p.parent_path() / s;
                    if (std::filesystem::exists(lp)) s = lp.string();
                }
                if (!seen.count(s)) {
                    seen.insert(s);
                    arr.push_back(JsonValue(s));
                }
            }
            root_obj["links"] = JsonValue(std::move(arr));
        }
    }
}

inline std::string sanitize_mangle(const std::string& t) {
    std::string out;
    for (char c : t) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') out += c;
        else if (c == ' ') out += '_';
    }
    return out;
}

inline std::string subst_type_str(const std::string& t, const std::map<std::string, std::string>& sub) {
    auto it = sub.find(t);
    if (it != sub.end()) return it->second;
    if (t.size() >= 2 && t.front() == '(' && t.back() == ')') {
        auto parts = split_type_args(t.substr(1, t.size() - 2));
        if (parts.empty()) return t;
        std::string out = "(" + parts[0];
        for (size_t i = 1; i < parts.size(); ++i) out += " " + subst_type_str(parts[i], sub);
        return canonical_type(out + ")");
    }
    return t;
}

inline JsonValue subst_expr_types(const JsonValue& expr, const std::map<std::string, std::string>& sub) {
    if (expr.is_array()) {
        JsonArray arr;
        for (const auto& x : expr.as_array()) arr.push_back(subst_expr_types(x, sub));
        return JsonValue(std::move(arr));
    }
    if (!expr.is_object()) return expr;
    JsonObject obj = expr.as_object();
    for (auto& [k, v] : obj) {
        if ((k == "type" || k == "elem_type" || k == "key_type" || k == "val_type") && v.is_string()) {
            v = JsonValue(subst_type_str(v.as_string(), sub));
        } else if (k == "type_args" && v.is_array()) {
            JsonArray arr;
            for (const auto& ta : v.as_array()) arr.push_back(JsonValue(subst_type_str(ta.as_string(), sub)));
            v = JsonValue(std::move(arr));
        } else {
            v = subst_expr_types(v, sub);
        }
    }
    return JsonValue(std::move(obj));
}

inline void monomorphize_program(JsonObject& prog_obj) {
    if (!prog_obj["functions"].is_object()) return;
    JsonObject fns = prog_obj["functions"].as_object();
    JsonObject structs = prog_obj.count("structs") && prog_obj["structs"].is_object()
                             ? prog_obj["structs"].as_object() : JsonObject{};

    // Collect generic templates
    std::map<std::string, JsonValue> gen_fns;
    for (auto it = fns.begin(); it != fns.end();) {
        if (it->second.has("type_params") && !it->second.get("type_params").as_array().empty()) {
            gen_fns[it->first] = it->second;
            it = fns.erase(it);
        } else {
            ++it;
        }
    }
    std::map<std::string, JsonValue> gen_structs;
    for (auto it = structs.begin(); it != structs.end();) {
        if (it->second.has("type_params") && !it->second.get("type_params").as_array().empty()) {
            gen_structs[it->first] = it->second;
            it = structs.erase(it);
        } else {
            ++it;
        }
    }
    if (gen_fns.empty() && gen_structs.empty()) return;

    auto inst_struct_type = [&](const std::string& t, auto& self_ref) -> std::string {
        if (t.size() >= 2 && t.front() == '(' && t.back() == ')') {
            auto parts = split_type_args(t.substr(1, t.size() - 2));
            if (!parts.empty() && gen_structs.count(parts[0])) {
                const auto& tpl = gen_structs[parts[0]];
                const auto& tps = tpl.get("type_params").as_array();
                if (parts.size() - 1 != tps.size())
                    throw ValidationError("Generic struct type arg count mismatch: " + t);
                std::map<std::string, std::string> sub;
                std::string mname = parts[0];
                for (size_t i = 0; i < tps.size(); ++i) {
                    std::string ct = self_ref(parts[i + 1], self_ref);
                    sub[tps[i].as_string()] = ct;
                    mname += "__" + sanitize_mangle(ct);
                }
                if (!structs.count(mname)) {
                    JsonObject ns;
                    JsonArray nf;
                    for (const auto& f : tpl.get("fields").as_array()) {
                        JsonObject fo = f.as_object();
                        fo["type"] = JsonValue(self_ref(subst_type_str(fo["type"].as_string(), sub), self_ref));
                        nf.push_back(JsonValue(std::move(fo)));
                    }
                    ns["fields"] = JsonValue(std::move(nf));
                    structs[mname] = JsonValue(std::move(ns));
                }
                return mname;
            }
            std::string out = "(" + parts[0];
            for (size_t i = 1; i < parts.size(); ++i) out += " " + self_ref(parts[i], self_ref);
            return out + ")";
        }
        return t;
    };

    std::function<JsonValue(const JsonValue&)> rewrite_expr = [&](const JsonValue& e) -> JsonValue {
        if (e.is_array()) {
            JsonArray arr;
            for (const auto& x : e.as_array()) arr.push_back(rewrite_expr(x));
            return JsonValue(std::move(arr));
        }
        if (!e.is_object()) return e;
        JsonObject obj = e.as_object();
        for (auto& [k, v] : obj) {
            if ((k == "type" || k == "elem_type" || k == "key_type" || k == "val_type") && v.is_string()) {
                v = JsonValue(inst_struct_type(v.as_string(), inst_struct_type));
            } else if (k == "type_args" && v.is_array()) {
                JsonArray arr;
                for (const auto& ta : v.as_array()) arr.push_back(JsonValue(inst_struct_type(ta.as_string(), inst_struct_type)));
                v = JsonValue(std::move(arr));
            } else {
                v = rewrite_expr(v);
            }
        }
        if (obj.count("op") && obj["op"].as_string() == "call" && obj.count("type_args")) {
            std::string fn = obj["fn"].as_string();
            if (gen_fns.count(fn)) {
                const auto& tpl = gen_fns[fn];
                const auto& tps = tpl.get("type_params").as_array();
                const auto& targs = obj["type_args"].as_array();
                if (tps.size() != targs.size())
                    throw ValidationError("Generic fn type arg count mismatch: " + fn);
                std::map<std::string, std::string> sub;
                std::string mname = fn;
                for (size_t i = 0; i < tps.size(); ++i) {
                    std::string ct = inst_struct_type(targs[i].as_string(), inst_struct_type);
                    sub[tps[i].as_string()] = ct;
                    mname += "__" + sanitize_mangle(ct);
                }
                if (!fns.count(mname)) {
                    JsonObject nf = tpl.as_object();
                    nf.erase("type_params");
                    JsonArray np;
                    for (const auto& p : nf["params"].as_array()) {
                        JsonObject po = p.as_object();
                        po["type"] = JsonValue(inst_struct_type(subst_type_str(po["type"].as_string(), sub), inst_struct_type));
                        np.push_back(JsonValue(std::move(po)));
                    }
                    nf["params"] = JsonValue(std::move(np));
                    nf["returns"] = JsonValue(inst_struct_type(subst_type_str(nf["returns"].as_string(), sub), inst_struct_type));
                    nf["body"] = rewrite_expr(subst_expr_types(nf["body"], sub));
                    if (nf.count("pre")) nf["pre"] = rewrite_expr(subst_expr_types(nf["pre"], sub));
                    if (nf.count("post")) nf["post"] = rewrite_expr(subst_expr_types(nf["post"], sub));
                    fns[mname] = JsonValue(std::move(nf));
                }
                obj["fn"] = JsonValue(mname);
                obj.erase("type_args");
            }
        }
        return JsonValue(std::move(obj));
    };

    // Rewrite existing concrete functions
    std::vector<std::string> concrete_names;
    for (const auto& [k, _] : fns) concrete_names.push_back(k);
    for (const auto& name : concrete_names) {
        JsonObject fobj = fns[name].as_object();
        JsonArray np;
        if (fobj.count("params")) {
            for (const auto& p : fobj["params"].as_array()) {
                JsonObject po = p.as_object();
                po["type"] = JsonValue(inst_struct_type(po["type"].as_string(), inst_struct_type));
                np.push_back(JsonValue(std::move(po)));
            }
            fobj["params"] = JsonValue(std::move(np));
        }
        fobj["returns"] = JsonValue(inst_struct_type(fobj["returns"].as_string(), inst_struct_type));
        fobj["body"] = rewrite_expr(fobj["body"]);
        if (fobj.count("pre")) fobj["pre"] = rewrite_expr(fobj["pre"]);
        if (fobj.count("post")) fobj["post"] = rewrite_expr(fobj["post"]);
        fns[name] = JsonValue(std::move(fobj));
    }
    if (prog_obj.count("tests") && prog_obj["tests"].is_array()) {
        JsonArray nt;
        for (const auto& tc : prog_obj["tests"].as_array()) nt.push_back(rewrite_expr(tc));
        prog_obj["tests"] = JsonValue(std::move(nt));
    }
    prog_obj["functions"] = JsonValue(std::move(fns));
    prog_obj["structs"] = JsonValue(std::move(structs));
}

inline JsonValue load_program_auto(const std::string& path, const std::string& src) {
    JsonValue prog = parse_module_raw(path, src);
    if (prog.is_object()) {
        JsonObject obj = prog.as_object();
        std::set<std::string> visited;
        if (!path.empty()) visited.insert(std::filesystem::weakly_canonical(path).string());
        std::filesystem::path base_dir = path.empty() ? std::filesystem::current_path() : std::filesystem::path(path).parent_path();
        if (base_dir.empty()) base_dir = std::filesystem::current_path();
        resolve_uses_rec(obj, base_dir, visited, prog);
        monomorphize_program(obj);
        return JsonValue(std::move(obj));
    }
    return prog;
}

// Canonical S-expr formatter (`ailang fmt`)
inline std::string fmt_escape_str(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out += c;
    }
    out += "\"";
    return out;
}

inline std::string fmt_op_short(const std::string& op) {
    if (op == "add") return "+";
    if (op == "sub") return "-";
    if (op == "mul") return "*";
    if (op == "div") return "/";
    if (op == "mod") return "%";
    if (op == "eq") return "==";
    if (op == "neq") return "!=";
    if (op == "lt") return "<";
    if (op == "lte") return "<=";
    if (op == "gt") return ">";
    if (op == "gte") return ">=";
    if (op == "bit_and") return "&";
    if (op == "bit_or") return "|";
    if (op == "bit_xor") return "^";
    if (op == "bit_not") return "~";
    if (op == "shl") return "<<";
    if (op == "shr") return ">>";
    if (op == "set") return "=";
    if (op == "str_concat") return "cat";
    if (op == "str_slice") return "slice";
    if (op == "str_len" || op == "arr_len") return "len";
    if (op == "arr_new") return "vec";
    if (op == "arr_get") return "at";
    if (op == "arr_set") return "put";
    return op;
}

inline std::string format_pattern(const JsonValue& pat) {
    const std::string& kind = pat.get("kind").as_string();
    if (kind == "_" || kind == "none") return kind;
    if (kind == "var") return pat.get("name").as_string();
    if (kind == "lit") {
        std::string t = canonical_type(pat.get("type").as_string());
        const auto& v = pat.get("value");
        if (t == "Int") return std::to_string(v.as_int());
        if (t == "Bool") return v.as_bool() ? "true" : "false";
        if (t == "Str") return fmt_escape_str(v.as_string());
        throw ValidationError("Unknown literal pattern type in format_pattern: " + t);
    }
    if (kind == "ctor") {
        std::string s = "(" + pat.get("name").as_string();
        if (pat.has("binds") && pat.get("binds").is_array()) {
            for (const auto& b : pat.get("binds").as_array()) s += " " + b.as_string();
        }
        return s + ")";
    }
    throw ValidationError("Unknown pattern kind in format_pattern: " + kind);
}

inline std::string format_expr(const JsonValue& expr, int indent) {
    const std::string& op = expr.get("op").as_string();
    std::string pad(static_cast<size_t>(indent), ' ');
    if (op == "lit") {
        const std::string& t = canonical_type(expr.get("type").as_string());
        const auto& v = expr.get("value");
        if (t == "Int") return std::to_string(v.as_int());
        if (t == "Float") {
            std::string fs = shortest_float_text(v.as_double());
            if (fs.find('.') == std::string::npos && fs.find('e') == std::string::npos && fs.find('E') == std::string::npos) fs += ".0";
            return fs;
        }
        if (t == "Str") return fmt_escape_str(v.as_string());
        return v.as_bool() ? "true" : "false";
    }
    if (op == "var") return expr.get("name").as_string();
    if (op == "void_lit") return "(do)";
    if (op == "break" || op == "continue" || op == "sbuf") return "(" + op + ")";
    if (op == "let") {
        return "(let " + expr.get("name").as_string() + " " + format_expr(expr.get("value"), indent) +
               "\n" + pad + "  " + format_expr(expr.get("in"), indent + 2) + ")";
    }
    if (op == "cset") {
        return "(" + expr.get("kind").as_string() + " " + expr.get("name").as_string() + " " + format_expr(expr.get("value"), indent) + ")";
    }
    if (op == "set") {
        return "(= " + expr.get("name").as_string() + " " + format_expr(expr.get("value"), indent) + ")";
    }
    if (op == "when") {
        return "(when " + format_expr(expr.get("cond"), indent) + " " + format_expr(expr.get("body"), indent) + ")";
    }
    if (op == "while") {
        return "(while " + format_expr(expr.get("cond"), indent) + "\n" + pad + "  " + format_expr(expr.get("body"), indent + 2) + ")";
    }
    if (op == "for") {
        return "(for " + expr.get("var").as_string() + " " + format_expr(expr.get("start"), indent) + " " +
               format_expr(expr.get("end"), indent) + "\n" + pad + "  " + format_expr(expr.get("body"), indent + 2) + ")";
    }
    if (op == "forr") {
        return "(forr " + expr.get("var").as_string() + " " + format_expr(expr.get("start"), indent) + " " +
               format_expr(expr.get("end"), indent) + " " + format_expr(expr.get("step"), indent) +
               "\n" + pad + "  " + format_expr(expr.get("body"), indent + 2) + ")";
    }
    if (op == "seq") {
        std::string s = "(do";
        std::function<void(const JsonValue&)> emit_step = [&](const JsonValue& st) {
            if (st.is_object() && st.has("op") && st.get("op").as_string() == "seq") {
                for (const auto& sub : st.get("steps").as_array()) emit_step(sub);
            } else {
                s += "\n" + pad + "  " + format_expr(st, indent + 2);
            }
        };
        for (const auto& st : expr.get("steps").as_array()) emit_step(st);
        return s + ")";
    }
    if (op == "if") {
        return "(if " + format_expr(expr.get("cond"), indent) + " " + format_expr(expr.get("then"), indent) + " " + format_expr(expr.get("else"), indent) + ")";
    }
    if (op == "call") {
        std::string s;
        if (expr.has("type_args") && expr.get("type_args").is_array() && !expr.get("type_args").as_array().empty()) {
            s = "(call_t " + expr.get("fn").as_string() + " (";
            const auto& targs = expr.get("type_args").as_array();
            for (size_t i = 0; i < targs.size(); ++i) {
                if (i > 0) s += " ";
                s += short_type_name(targs[i].as_string());
            }
            s += ")";
        } else {
            s = "(" + expr.get("fn").as_string();
        }
        if (expr.has("args")) {
            for (const auto& a : expr.get("args").as_array()) s += " " + format_expr(a, indent);
        }
        return s + ")";
    }
    if (op == "fmt") {
        std::string s = "(fmt " + fmt_escape_str(expr.get("pattern").as_string());
        for (const auto& a : expr.get("args").as_array()) s += " " + format_expr(a, indent);
        return s + ")";
    }
    if (op == "sb_fmt") {
        std::string s = "(sb_fmt " + format_expr(expr.get("sb"), indent) + " " + fmt_escape_str(expr.get("pattern").as_string());
        for (const auto& a : expr.get("args").as_array()) s += " " + format_expr(a, indent);
        return s + ")";
    }
    if (op == "sb_push") return "(sb_push " + format_expr(expr.get("sb"), indent) + " " + format_expr(expr.get("str"), indent) + ")";
    if (op == "str_concat") {
        std::string s = "(cat";
        for (const auto& a : expr.get("args").as_array()) s += " " + format_expr(a, indent);
        return s + ")";
    }
    if (op == "str_slice") return "(slice " + format_expr(expr.get("str"), indent) + " " + format_expr(expr.get("start"), indent) + " " + format_expr(expr.get("end"), indent) + ")";
    if (op == "str_contains") return "(str_contains " + format_expr(expr.get("str"), indent) + " " + format_expr(expr.get("sub"), indent) + ")";
    if (op == "str_replace") return "(str_replace " + format_expr(expr.get("str"), indent) + " " + format_expr(expr.get("old"), indent) + " " + format_expr(expr.get("new"), indent) + ")";
    if (op == "arr_new") return "(vec " + format_expr(expr.get("size"), indent) + " " + format_expr(expr.get("init"), indent) + ")";
    if (op == "arr_get") return "(at " + format_expr(expr.get("arr"), indent) + " " + format_expr(expr.get("idx"), indent) + ")";
    if (op == "arr_set") return "(put " + format_expr(expr.get("arr"), indent) + " " + format_expr(expr.get("idx"), indent) + " " + format_expr(expr.get("val"), indent) + ")";
    if (op == "wadd") return "(+% " + format_expr(expr.get("left"), indent) + " " + format_expr(expr.get("right"), indent) + ")";
    if (op == "wsub") return "(-% " + format_expr(expr.get("left"), indent) + " " + format_expr(expr.get("right"), indent) + ")";
    if (op == "wmul") return "(*% " + format_expr(expr.get("left"), indent) + " " + format_expr(expr.get("right"), indent) + ")";
    if (op == "cast") return "(as " + short_type_name(expr.get("type").as_string()) + " " + format_expr(expr.get("arg"), indent) + ")";
    if (op == "clamp") return "(clamp " + format_expr(expr.get("val"), indent) + " " + format_expr(expr.get("lo"), indent) + " " + format_expr(expr.get("hi"), indent) + ")";
    if (op == "defer_scope") return "(do (defer " + format_expr(expr.get("defer"), indent) + ") " + format_expr(expr.get("body"), indent) + ")";
    if (op == "try_unwrap") return "(? " + format_expr(expr.get("arg"), indent) + ")";
    if (op == "opt_some") return "(some " + format_expr(expr.get("arg"), indent) + ")";
    if (op == "opt_none") return "(none " + short_type_name(expr.get("elem_type").as_string()) + ")";
    if (op == "res_ok") return "(ok " + format_expr(expr.get("arg"), indent) + ")";
    if (op == "res_err") return "(err " + format_expr(expr.get("arg"), indent) + ")";
    if (op == "struct_new") {
        std::string s = "(make " + short_type_name(expr.get("type").as_string());
        if (expr.has("args")) {
            for (const auto& a : expr.get("args").as_array()) s += " " + format_expr(a, indent);
        }
        return s + ")";
    }
    if (op == "enum_new") {
        std::string s = "(" + expr.get("enum").as_string() + "::" + expr.get("variant").as_string();
        if (expr.has("args")) {
            for (const auto& a : expr.get("args").as_array()) s += " " + format_expr(a, indent);
        }
        return s + ")";
    }
    if (op == "tup_new") {
        std::string s = "(tup";
        for (const auto& it : expr.get("items").as_array()) s += " " + format_expr(it, indent);
        return s + ")";
    }
    if (op == "tup_get") return "(tup_get " + format_expr(expr.get("tup"), indent) + " " + std::to_string(expr.get("idx").as_int()) + ")";
    if (op == "match") {
        std::string s = "(match " + format_expr(expr.get("target"), indent);
        for (const auto& arm : expr.get("arms").as_array()) {
            s += "\n" + pad + "  (" + format_pattern(arm.get("pat"));
            if (arm.has("guard")) {
                s += " (when " + format_expr(arm.get("guard"), indent + 2) + ")";
            }
            s += " " + format_expr(arm.get("body"), indent + 2) + ")";
        }
        return s + ")";
    }
    if (op == "field_get") return "(. " + format_expr(expr.get("obj"), indent) + " " + expr.get("field").as_string() + ")";
    if (op == "field_set") return "(with " + format_expr(expr.get("obj"), indent) + " " + expr.get("field").as_string() + " " + format_expr(expr.get("val"), indent) + ")";
    if (op == "slice_of" || op == "strv") {
        return "(" + op + " " + format_expr(expr.get("src"), indent) + " " + format_expr(expr.get("start"), indent) + " " + format_expr(expr.get("end"), indent) + ")";
    }
    if (op == "vec_new") return "(vec_new " + short_type_name(expr.get("elem_type").as_string()) + " " + format_expr(expr.get("size"), indent) + " " + format_expr(expr.get("init"), indent) + ")";
    if (op == "vec_lit" || op == "arr_fixed") {
        std::string s = "(" + op + " " + short_type_name(expr.get("elem_type").as_string());
        for (const auto& it : expr.get("items").as_array()) s += " " + format_expr(it, indent);
        return s + ")";
    }
    if (op == "sort_by") {
        const std::string& var = expr.get("var").as_string();
        std::string key = (var == kSortByFnVar) ? expr.get("key").get("fn").as_string()
                                                : "(lam (" + var + ") " + format_expr(expr.get("key"), indent) + ")";
        return "(sort_by " + format_expr(expr.get("vec"), indent) + " " + key + ")";
    }
    if (op == "vec_push" || op == "heap_push") return "(" + op + " " + format_expr(expr.get("vec"), indent) + " " + format_expr(expr.get("val"), indent) + ")";
    if (op == "vec_pop") return "(vec_pop " + format_expr(expr.get("arg"), indent) + ")";
    if (op == "map_new") return "(map_new " + short_type_name(expr.get("key_type").as_string()) + " " + short_type_name(expr.get("val_type").as_string()) + ")";
    if (op == "map_get" || op == "map_has" || op == "map_del") return "(" + op + " " + format_expr(expr.get("map"), indent) + " " + format_expr(expr.get("key"), indent) + ")";
    if (op == "map_put") return "(map_put " + format_expr(expr.get("map"), indent) + " " + format_expr(expr.get("key"), indent) + " " + format_expr(expr.get("val"), indent) + ")";
    if (op == "madd") return "(madd " + format_expr(expr.get("map"), indent) + " " + format_expr(expr.get("key"), indent) + " " + format_expr(expr.get("delta"), indent) + ")";
    if (op == "set_new") return "(set_new " + short_type_name(expr.get("elem_type").as_string()) + ")";
    if (op == "set_add" || op == "set_has" || op == "set_del") return "(" + op + " " + format_expr(expr.get("set"), indent) + " " + format_expr(expr.get("val"), indent) + ")";
    if (op == "fields" || op == "split" || op == "join" || op == "re_match" || op == "re_find" ||
        op == "bytes_get" || op == "write_text" || op == "write_bytes") {
        return "(" + op + " " + format_expr(expr.get("a"), indent) + " " + format_expr(expr.get("b"), indent) + ")";
    }
    if (op == "re_sub" || op == "bytes_set" || op == "pack" || op == "unpack") {
        return "(" + op + " " + format_expr(expr.get("a"), indent) + " " + format_expr(expr.get("b"), indent) + " " + format_expr(expr.get("c"), indent) + ")";
    }
    if (op == "add" || op == "mul") {
        std::vector<const JsonValue*> args;
        const JsonValue* cur = &expr;
        while (cur->is_object() && cur->has("op") && cur->get("op").as_string() == op &&
               cur->has("left") && cur->has("right")) {
            args.push_back(&cur->get("right"));
            cur = &cur->get("left");
        }
        args.push_back(cur);
        std::string s = "(" + fmt_op_short(op);
        for (size_t i = args.size(); i-- > 0;) {
            s += " " + format_expr(*args[i], indent);
        }
        return s + ")";
    }
    if (op == "and" || op == "or") {
        std::string s = "(" + op + " " + format_expr(expr.get("left"), indent);
        const JsonValue* cur = &expr.get("right");
        while (cur->is_object() && cur->has("op") && cur->get("op").as_string() == op) {
            s += " " + format_expr(cur->get("left"), indent);
            cur = &cur->get("right");
        }
        return s + " " + format_expr(*cur, indent) + ")";
    }
    if (expr.has("left") && expr.has("right")) {
        return "(" + fmt_op_short(op) + " " + format_expr(expr.get("left"), indent) + " " + format_expr(expr.get("right"), indent) + ")";
    }
    if (expr.has("arg")) {
        return "(" + fmt_op_short(op) + " " + format_expr(expr.get("arg"), indent) + ")";
    }
    throw ValidationError("Unknown AST op in format_expr: " + op);
}

inline std::string format_canonical_module(const JsonValue& prog) {
    std::ostringstream out;
    out << "(mod " << prog.get("module").as_string() << "\n";
    if (prog.has("uses") && prog.get("uses").is_array()) {
        for (const auto& u : prog.get("uses").as_array()) {
            out << "  (use " << fmt_escape_str(u.as_string()) << ")\n";
        }
    }
    if (prog.has("links") && prog.get("links").is_array()) {
        for (const auto& lk : prog.get("links").as_array()) {
            out << "  (link " << fmt_escape_str(lk.as_string()) << ")\n";
        }
    }
    if (prog.has("types") && prog.get("types").is_object()) {
        for (const auto& [alias, target] : prog.get("types").as_object()) {
            out << "  (type " << alias << " " << short_type_name(target.as_string()) << ")\n";
        }
    }
    if (prog.has("structs") && prog.get("structs").is_object()) {
        for (const auto& [name, sdef] : prog.get("structs").as_object()) {
            out << "  (struct " << name;
            if (sdef.has("type_params") && sdef.get("type_params").is_array() && !sdef.get("type_params").as_array().empty()) {
                out << " (type_params";
                for (const auto& tp : sdef.get("type_params").as_array()) out << " " << tp.as_string();
                out << ")";
            }
            if (sdef.has("fields") && sdef.get("fields").is_array()) {
                for (const auto& f : sdef.get("fields").as_array()) {
                    out << " (" << f.get("name").as_string() << " " << short_type_name(f.get("type").as_string()) << ")";
                }
            }
            out << ")\n";
        }
    }
    if (prog.has("enums") && prog.get("enums").is_object()) {
        for (const auto& [name, edef] : prog.get("enums").as_object()) {
            out << "  (enum " << name;
            if (edef.has("variants") && edef.get("variants").is_array()) {
                for (const auto& v : edef.get("variants").as_array()) {
                    out << " (" << v.get("name").as_string();
                    if (v.has("types") && v.get("types").is_array()) {
                        for (const auto& vt : v.get("types").as_array()) {
                            out << " " << short_type_name(vt.as_string());
                        }
                    }
                    out << ")";
                }
            }
            out << ")\n";
        }
    }
    if (prog.has("externs") && prog.get("externs").is_object()) {
        for (const auto& [name, def] : prog.get("externs").as_object()) {
            out << "  (extern " << name << " (";
            if (def.has("params")) {
                const auto& ps = def.get("params").as_array();
                for (size_t i = 0; i < ps.size(); ++i) {
                    if (i > 0) out << " ";
                    out << "(" << ps[i].get("name").as_string() << " " << short_type_name(ps[i].get("type").as_string()) << ")";
                }
            }
            out << ") " << short_type_name(def.get("returns").as_string());
            if (def.has("effects") && !def.get("effects").as_array().empty()) {
                out << " !(";
                const auto& es = def.get("effects").as_array();
                for (size_t i = 0; i < es.size(); ++i) {
                    if (i > 0) out << " ";
                    out << es[i].as_string();
                }
                out << ")";
            }
            out << ")\n";
        }
    }
    for (const auto& [name, def] : prog.get("functions").as_object()) {
        out << "  (fn " << name;
        if (def.has("type_params") && def.get("type_params").is_array() && !def.get("type_params").as_array().empty()) {
            out << " (type_params";
            for (const auto& tp : def.get("type_params").as_array()) out << " " << tp.as_string();
            out << ")";
        }
        out << " (";
        if (def.has("params")) {
            const auto& ps = def.get("params").as_array();
            for (size_t i = 0; i < ps.size(); ++i) {
                if (i > 0) out << " ";
                out << "(" << ps[i].get("name").as_string() << " " << short_type_name(ps[i].get("type").as_string()) << ")";
            }
        }
        out << ") " << short_type_name(def.get("returns").as_string());
        if (def.has("effects") && !def.get("effects").as_array().empty()) {
            out << " !(";
            const auto& es = def.get("effects").as_array();
            for (size_t i = 0; i < es.size(); ++i) {
                if (i > 0) out << " ";
                out << es[i].as_string();
            }
            out << ")";
        }
        out << "\n";
        if (def.has("pre") && !def.get("pre").as_array().empty()) {
            out << "    (pre";
            for (const auto& pr : def.get("pre").as_array()) out << " " << format_expr(pr, 4);
            out << ")\n";
        }
        if (def.has("post") && !def.get("post").as_array().empty()) {
            out << "    (post";
            for (const auto& po : def.get("post").as_array()) out << " " << format_expr(po, 4);
            out << ")\n";
        }
        out << "    " << format_expr(def.get("body"), 4) << ")\n\n";
    }
    if (prog.has("tests")) {
        for (const auto& tc : prog.get("tests").as_array()) {
            out << "  (test " << tc.get("name").as_string() << " (" << tc.get("call").as_string();
            if (tc.has("args")) {
                for (const auto& a : tc.get("args").as_array()) out << " " << format_expr(a, 2);
            }
            out << ") " << format_expr(tc.get("expect"), 2) << ")\n";
        }
    }
    if (prog.has("props") && prog.get("props").is_array()) {
        for (const auto& pr : prog.get("props").as_array()) {
            out << "  (prop " << pr.get("name").as_string() << " (";
            if (pr.has("params") && pr.get("params").is_array()) {
                const auto& ps = pr.get("params").as_array();
                for (size_t i = 0; i < ps.size(); ++i) {
                    if (i > 0) out << " ";
                    out << "(" << ps[i].get("name").as_string() << " " << short_type_name(ps[i].get("type").as_string()) << ")";
                }
            }
            out << ") " << format_expr(pr.get("body"), 2) << ")\n";
        }
    }
    if (prog.has("entry")) {
        out << "  (entry " << prog.get("entry").as_string() << ")\n";
    }
    out << ")\n";
    return out.str();
}

} // namespace ailang
