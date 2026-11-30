#pragma once
// AILang v0.4: JSON Parser, Compact S-expr Parser, and Canonical S-expr Formatter

#include "ast.hpp"
#include <set>
#include <sstream>

namespace ailang {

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

    SExpr parse_node() {
        skip_ws();
        if (pos_ >= src_.size()) throw ValidationError("Unexpected EOF in S-expr");
        char c = src_[pos_];
        // Support !(eff1 eff2 ...) shorthand for (eff eff1 eff2 ...)
        if (c == '!' && pos_ + 1 < src_.size() && src_[pos_ + 1] == '(') {
            pos_ += 2;
            SExpr list{SExpr::Kind::List, "", 0, 0.0, false, {}};
            list.items.push_back(SExpr{SExpr::Kind::Symbol, "eff", 0, 0.0, false, {}});
            while (true) {
                skip_ws();
                if (pos_ >= src_.size()) throw ValidationError("Unterminated '!(' in S-expr");
                if (src_[pos_] == ')') { ++pos_; return list; }
                list.items.push_back(parse_node());
            }
        }
        if (c == '(') {
            ++pos_;
            SExpr list{SExpr::Kind::List, "", 0, 0.0, false, {}};
            while (true) {
                skip_ws();
                if (pos_ >= src_.size()) throw ValidationError("Unterminated '(' in S-expr");
                if (src_[pos_] == ')') { ++pos_; return list; }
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

    static std::string map_op_alias(const std::string& s) {
        if (s == "+") return "add";
        if (s == "-") return "sub";
        if (s == "*") return "mul";
        if (s == "/") return "div";
        if (s == "%") return "mod";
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
        if (last_item.kind == SExpr::Kind::List && !last_item.items.empty() &&
            last_item.items[0].kind == SExpr::Kind::Symbol &&
            (last_item.items[0].text == "val" || last_item.items[0].text == "var" || last_item.items[0].text == "guard")) {
            throw ValidationError("Last item in (do ...) cannot be val/var/guard");
        }
        acc = sexpr_to_expr(last_item);

        for (size_t idx = last; idx-- > start_idx;) {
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

        static const std::set<std::string> bin_ops = {
            "add", "sub", "mul", "div", "mod", "pow", "eq", "neq", "lt", "lte", "gt", "gte", "and", "or",
            "bit_and", "bit_or", "bit_xor", "shl", "shr", "min", "max"
        };
        static const std::set<std::string> un_ops = {
            "abs", "to_float", "to_int", "str_len", "str_upper", "str_lower", "int_to_str", "float_to_str",
            "not", "print", "arr_len", "len", "bit_not", "sqrt", "sb_str"
        };
        static const std::set<std::string> cset_ops = {
            "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^="
        };

        if (bin_ops.count(op)) {
            if (node.items.size() != 3) throw ValidationError("Binary op '" + op + "' requires 2 args");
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
                if (br.kind != SExpr::Kind::List || br.items.size() != 2)
                    throw ValidationError("cond branch must be (pred expr)");
                if (i == node.items.size() - 1 && br.items[0].kind == SExpr::Kind::Symbol &&
                    (br.items[0].text == "_" || br.items[0].text == "else")) {
                    acc = sexpr_to_expr(br.items[1]);
                } else {
                    if (acc.is_null()) throw ValidationError("cond must end with (_ default_expr)");
                    JsonObject ifo;
                    ifo["op"] = JsonValue(std::string("if"));
                    ifo["cond"] = sexpr_to_expr(br.items[0]);
                    ifo["then"] = sexpr_to_expr(br.items[1]);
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

        // Default: function call
        obj["op"] = JsonValue(std::string("call"));
        obj["fn"] = JsonValue(node.items[0].text);
        JsonArray args;
        for (size_t i = 1; i < node.items.size(); ++i) args.push_back(sexpr_to_expr(node.items[i]));
        obj["args"] = JsonValue(std::move(args));
        return JsonValue(std::move(obj));
    }

public:
    explicit SExprParser(const std::string& src) : src_(src) {}

    JsonValue parse_module() {
        SExpr root = parse_node();
        if (root.kind != SExpr::Kind::List || root.items.size() < 2 ||
            (root.items[0].text != "module" && root.items[0].text != "mod"))
            throw ValidationError("Compact AILang file must start with (mod <name> ...) or (module <name> ...)");

        JsonObject prog;
        prog["ailang_version"] = JsonValue(std::string("0.1"));
        prog["module"] = JsonValue(root.items[1].text);
        JsonObject fns;
        JsonArray tests;

        for (size_t i = 2; i < root.items.size(); ++i) {
            const auto& item = root.items[i];
            if (item.kind != SExpr::Kind::List || item.items.empty())
                throw ValidationError("Invalid top-level form in module");
            const std::string& head = item.items[0].text;

            if (head == "fn") {
                if (item.items.size() < 5) throw ValidationError("Invalid fn form");
                const std::string& fn_name = item.items[1].text;
                JsonObject fn_obj;

                JsonArray params;
                for (const auto& p : item.items[2].items) {
                    if (p.kind != SExpr::Kind::List || p.items.size() != 2)
                        throw ValidationError("Invalid param in " + fn_name);
                    JsonObject po;
                    po["name"] = JsonValue(p.items[0].text);
                    po["type"] = JsonValue(canonical_type(p.items[1].text));
                    params.push_back(JsonValue(std::move(po)));
                }
                fn_obj["params"] = JsonValue(std::move(params));
                fn_obj["returns"] = JsonValue(canonical_type(item.items[3].text));

                JsonArray effects;
                size_t idx = 4;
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
                if (idx != item.items.size() - 1) throw ValidationError("Missing or extra body in " + fn_name);
                fn_obj["pre"] = JsonValue(std::move(pre));
                fn_obj["post"] = JsonValue(std::move(post));
                fn_obj["body"] = sexpr_to_expr(item.items[idx]);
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
                for (size_t k = 1; k < call_node.items.size(); ++k) args.push_back(sexpr_to_expr(call_node.items[k]));
                tc["args"] = JsonValue(std::move(args));
                tc["expect"] = sexpr_to_expr(item.items[3]);
                tests.push_back(JsonValue(std::move(tc)));
            } else if (head == "entry") {
                if (item.items.size() != 2) throw ValidationError("Invalid entry form");
                prog["entry"] = JsonValue(item.items[1].text);
            } else {
                throw ValidationError("Unknown module item: " + head);
            }
        }
        prog["functions"] = JsonValue(std::move(fns));
        prog["tests"] = JsonValue(std::move(tests));
        return JsonValue(std::move(prog));
    }
};

inline JsonValue load_program_auto(const std::string& path, const std::string& src) {
    if ((path.size() >= 4 && path.substr(path.size() - 4) == ".tsl") ||
        (path.size() >= 4 && path.substr(path.size() - 4) == ".ail") ||
        (path.size() >= 12 && path.substr(path.size() - 12) == ".compact.ail")) {
        return SExprParser(src).parse_module();
    }
    for (char c : src) {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ';') continue;
        if (c == '(') return SExprParser(src).parse_module();
        break;
    }
    return JsonParser(src).parse();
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

inline std::string format_expr(const JsonValue& expr, int indent) {
    const std::string& op = expr.get("op").as_string();
    std::string pad(static_cast<size_t>(indent), ' ');
    if (op == "lit") {
        const std::string& t = canonical_type(expr.get("type").as_string());
        const auto& v = expr.get("value");
        if (t == "Int") return std::to_string(v.as_int());
        if (t == "Float") { std::ostringstream o; o << v.as_double(); return o.str(); }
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
        for (const auto& st : expr.get("steps").as_array()) s += "\n" + pad + "  " + format_expr(st, indent + 2);
        return s + ")";
    }
    if (op == "if") {
        return "(if " + format_expr(expr.get("cond"), indent) + " " + format_expr(expr.get("then"), indent) + " " + format_expr(expr.get("else"), indent) + ")";
    }
    if (op == "call") {
        std::string s = "(" + expr.get("fn").as_string();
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
    if (expr.has("left") && expr.has("right")) {
        return "(" + fmt_op_short(op) + " " + format_expr(expr.get("left"), indent) + " " + format_expr(expr.get("right"), indent) + ")";
    }
    if (expr.has("arg")) {
        return "(" + fmt_op_short(op) + " " + format_expr(expr.get("arg"), indent) + ")";
    }
    return "(" + op + ")";
}

inline std::string format_canonical_module(const JsonValue& prog) {
    std::ostringstream out;
    out << "(mod " << prog.get("module").as_string() << "\n";
    for (const auto& [name, def] : prog.get("functions").as_object()) {
        out << "  (fn " << name << " (";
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
    if (prog.has("entry")) {
        out << "  (entry " << prog.get("entry").as_string() << ")\n";
    }
    out << ")\n";
    return out.str();
}

} // namespace ailang
