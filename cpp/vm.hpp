#pragma once
// AILang v0.4: Bytecode Compiler & Deterministic Stack VM (VMVal 16 bytes)

#include "ast.hpp"
#include <cmath>
#include <iostream>
#include <memory>
#include <sstream>

namespace ailang {

using IntArrPtr = std::shared_ptr<std::vector<int64_t>>;
using Val = std::variant<int64_t, double, std::string, bool, IntArrPtr>;

inline std::string val_repr(const Val& v) {
    if (std::holds_alternative<int64_t>(v)) return std::to_string(std::get<int64_t>(v));
    if (std::holds_alternative<double>(v)) {
        std::ostringstream oss;
        oss << std::get<double>(v);
        return oss.str();
    }
    if (std::holds_alternative<std::string>(v)) return "'" + std::get<std::string>(v) + "'";
    if (std::holds_alternative<IntArrPtr>(v)) return "IntArr(len=" + std::to_string(std::get<IntArrPtr>(v)->size()) + ")";
    return std::get<bool>(v) ? "True" : "False";
}

enum class OpCode : uint8_t {
    LOAD_CONST, LOAD_LOCAL, STORE_LOCAL, POP,
    ADD_I, SUB_I, MUL_I, DIV_I, MOD_I, POW_I, ABS_I,
    ADD_F, SUB_F, MUL_F, DIV_F, POW_F, ABS_F, SQRT_F,
    MIN_I, MAX_I, MIN_F, MAX_F,
    BIT_AND, BIT_OR, BIT_XOR, BIT_NOT, SHL, SHR,
    INC_LOCAL_I, ADD_LOCAL_STEP_I,
    I_TO_F, F_TO_I,
    EQ_I, NEQ_I, LT_I, LTE_I, GT_I, GTE_I,
    EQ_F, NEQ_F, LT_F, LTE_F, GT_F, GTE_F,
    EQ_S, NEQ_S, LT_S, LTE_S, GT_S, GTE_S,
    EQ_B, NEQ_B,
    NOT,
    JUMP, JUMP_IF_FALSE, JUMP_IF_FALSE_KEEP, JUMP_IF_TRUE_KEEP,
    STR_CONCAT, STR_LEN, STR_UPPER, STR_LOWER, STR_SLICE, STR_CONTAINS, STR_REPLACE,
    INT_TO_STR, FLOAT_TO_STR,
    SB_NEW, SB_PUSH, SB_PUSH_LIT, SB_PUSH_ARG, SB_STR, SB_MOVE_STR, SB_LEN,
    ARR_NEW, ARR_GET, ARR_SET, ARR_LEN,
    CALL, PRINT, FAIL_CONTRACT, RETURN
};

struct Instr {
    OpCode op;
    uint32_t a = 0;
    uint32_t b = 0;
};

enum class VTag : uint8_t { Int, Float, Bool, Str, IntArr, StrBuf, Void };
struct VMVal {
    VTag tag = VTag::Int;
    union {
        int64_t i;
        double d;
        bool b;
        uint32_t id;
    };
    VMVal() : tag(VTag::Int), i(0) {}
    static VMVal make_int(int64_t v) { VMVal x; x.tag = VTag::Int; x.i = v; return x; }
    static VMVal make_float(double v) { VMVal x; x.tag = VTag::Float; x.d = v; return x; }
    static VMVal make_bool(bool v) { VMVal x; x.tag = VTag::Bool; x.b = v; return x; }
    static VMVal make_str(uint32_t id) { VMVal x; x.tag = VTag::Str; x.id = id; return x; }
    static VMVal make_sbuf(uint32_t id) { VMVal x; x.tag = VTag::StrBuf; x.id = id; return x; }
    static VMVal make_arr(uint32_t id) { VMVal x; x.tag = VTag::IntArr; x.id = id; return x; }
    static VMVal make_void() { VMVal x; x.tag = VTag::Void; x.i = 0; return x; }
};
static_assert(std::is_trivially_copyable_v<VMVal>, "VMVal must be trivially copyable");
static_assert(sizeof(VMVal) <= 16, "VMVal must stay <= 16 bytes");

struct BytecodeFunc {
    std::string name;
    uint32_t num_params = 0;
    uint32_t num_locals = 0;
    uint32_t max_stack = 16;
    std::vector<Instr> code;
    std::vector<uint32_t> heap_slots;
};

struct StrSlot {
    std::string val;
    uint32_t rc = 0;
};

struct ArrSlot {
    std::vector<int64_t> val;
    uint32_t rc = 0;
};

class BytecodeVM {
    const JsonValue& prog_;
    std::vector<VMVal> constants_;
    std::vector<StrSlot> str_heap_;
    std::vector<ArrSlot> arr_heap_;
    std::vector<uint32_t> free_strs_;
    std::vector<uint32_t> free_arrs_;
    size_t live_strs_ = 0, peak_strs_ = 0, alloc_str_cnt_ = 0, free_str_cnt_ = 0;
    size_t live_arrs_ = 0, peak_arrs_ = 0, alloc_arr_cnt_ = 0, free_arr_cnt_ = 0;
    std::vector<std::string> messages_;
    std::vector<BytecodeFunc> funcs_;
    std::map<std::string, uint32_t> fn_ids_;
    std::map<std::string, std::string> fn_returns_;
    std::vector<VMVal> stack_;
    static constexpr int MAX_DEPTH = 200;
    static constexpr uint32_t PINNED_RC = UINT32_MAX;

    uint32_t alloc_str(std::string s, bool pinned = false) {
        uint32_t id;
        if (!pinned && !free_strs_.empty()) {
            id = free_strs_.back();
            free_strs_.pop_back();
            str_heap_[id].val = std::move(s);
            str_heap_[id].rc = 1;
        } else {
            id = static_cast<uint32_t>(str_heap_.size());
            str_heap_.push_back(StrSlot{std::move(s), pinned ? PINNED_RC : 1u});
        }
        if (!pinned) {
            ++live_strs_;
            ++alloc_str_cnt_;
            if (live_strs_ > peak_strs_) peak_strs_ = live_strs_;
        }
        return id;
    }

    uint32_t alloc_arr(size_t sz, int64_t init) {
        uint32_t id;
        if (!free_arrs_.empty()) {
            id = free_arrs_.back();
            free_arrs_.pop_back();
            arr_heap_[id].val.assign(sz, init);
            arr_heap_[id].rc = 1;
        } else {
            id = static_cast<uint32_t>(arr_heap_.size());
            arr_heap_.push_back(ArrSlot{std::vector<int64_t>(sz, init), 1u});
        }
        ++live_arrs_;
        ++alloc_arr_cnt_;
        if (live_arrs_ > peak_arrs_) peak_arrs_ = live_arrs_;
        return id;
    }

    inline void retain(VMVal v) {
        if (v.tag == VTag::Str || v.tag == VTag::StrBuf) {
            uint32_t& rc = str_heap_[v.id].rc;
            if (rc != PINNED_RC) ++rc;
        } else if (v.tag == VTag::IntArr) {
            uint32_t& rc = arr_heap_[v.id].rc;
            if (rc != PINNED_RC) ++rc;
        }
    }

    inline void release(VMVal v) {
        if (v.tag == VTag::Str || v.tag == VTag::StrBuf) {
            auto& slot = str_heap_[v.id];
            if (slot.rc != PINNED_RC && --slot.rc == 0) {
                slot.val.clear();
                free_strs_.push_back(v.id);
                --live_strs_;
                ++free_str_cnt_;
            }
        } else if (v.tag == VTag::IntArr) {
            auto& slot = arr_heap_[v.id];
            if (slot.rc != PINNED_RC && --slot.rc == 0) {
                slot.val.clear();
                free_arrs_.push_back(v.id);
                --live_arrs_;
                ++free_arr_cnt_;
            }
        }
    }

    uint32_t add_const(VMVal v) {
        constants_.push_back(v);
        return static_cast<uint32_t>(constants_.size() - 1);
    }

    uint32_t add_msg(std::string s) {
        messages_.push_back(std::move(s));
        return static_cast<uint32_t>(messages_.size() - 1);
    }

    Val to_val(VMVal v) const {
        switch (v.tag) {
            case VTag::Int: return v.i;
            case VTag::Float: return v.d;
            case VTag::Bool: return v.b;
            case VTag::Str:
            case VTag::StrBuf: return str_heap_[v.id].val;
            case VTag::IntArr: return std::make_shared<std::vector<int64_t>>(arr_heap_[v.id].val);
            case VTag::Void: return false;
        }
        return false;
    }

    VMVal from_val(const Val& v) {
        if (std::holds_alternative<int64_t>(v)) return VMVal::make_int(std::get<int64_t>(v));
        if (std::holds_alternative<double>(v)) return VMVal::make_float(std::get<double>(v));
        if (std::holds_alternative<bool>(v)) return VMVal::make_bool(std::get<bool>(v));
        if (std::holds_alternative<std::string>(v)) return VMVal::make_str(alloc_str(std::get<std::string>(v)));
        const auto& vec = *std::get<IntArrPtr>(v);
        uint32_t id = alloc_arr(vec.size(), 0);
        arr_heap_[id].val = vec;
        return VMVal::make_arr(id);
    }

    struct LoopCtx {
        std::vector<size_t> break_jumps;
        std::vector<size_t> continue_jumps;
    };

    struct CompileCtx {
        BytecodeFunc func;
        std::map<std::string, std::pair<uint32_t, std::string>> env;
        std::vector<LoopCtx> loops;
        uint32_t next_slot = 0;
        int32_t cur_stack = 0;

        uint32_t alloc_slot(const std::string& name, const std::string& type) {
            uint32_t s = next_slot++;
            if (next_slot > func.num_locals) func.num_locals = next_slot;
            if (type == "Str" || type == "StrBuf" || type == "IntArr") func.heap_slots.push_back(s);
            env[name] = {s, type};
            return s;
        }
        uint32_t alloc_temp_int() {
            uint32_t s = next_slot++;
            if (next_slot > func.num_locals) func.num_locals = next_slot;
            return s;
        }
        static int32_t op_delta(OpCode op, uint32_t a, uint32_t b) {
            switch (op) {
                case OpCode::LOAD_CONST:
                case OpCode::LOAD_LOCAL:
                case OpCode::SB_NEW: return 1;
                case OpCode::STORE_LOCAL:
                case OpCode::POP:
                case OpCode::JUMP_IF_FALSE:
                case OpCode::RETURN:
                case OpCode::SB_PUSH_ARG: return -1;
                case OpCode::ADD_I: case OpCode::SUB_I: case OpCode::MUL_I: case OpCode::DIV_I: case OpCode::MOD_I: case OpCode::POW_I:
                case OpCode::ADD_F: case OpCode::SUB_F: case OpCode::MUL_F: case OpCode::DIV_F: case OpCode::POW_F:
                case OpCode::MIN_I: case OpCode::MAX_I: case OpCode::MIN_F: case OpCode::MAX_F:
                case OpCode::BIT_AND: case OpCode::BIT_OR: case OpCode::BIT_XOR: case OpCode::SHL: case OpCode::SHR:
                case OpCode::EQ_I: case OpCode::NEQ_I: case OpCode::LT_I: case OpCode::LTE_I: case OpCode::GT_I: case OpCode::GTE_I:
                case OpCode::EQ_F: case OpCode::NEQ_F: case OpCode::LT_F: case OpCode::LTE_F: case OpCode::GT_F: case OpCode::GTE_F:
                case OpCode::EQ_S: case OpCode::NEQ_S: case OpCode::LT_S: case OpCode::LTE_S: case OpCode::GT_S: case OpCode::GTE_S:
                case OpCode::EQ_B: case OpCode::NEQ_B:
                case OpCode::STR_CONTAINS: case OpCode::ARR_NEW: case OpCode::ARR_GET: case OpCode::SB_PUSH:
                    return -1;
                case OpCode::STR_SLICE: case OpCode::STR_REPLACE: case OpCode::ARR_SET:
                    return -2;
                case OpCode::STR_CONCAT:
                    return 1 - static_cast<int32_t>(a);
                case OpCode::CALL:
                    return 1 - static_cast<int32_t>(b);
                default:
                    return 0;
            }
        }
        size_t emit(OpCode op, uint32_t a = 0, uint32_t b = 0) {
            cur_stack += op_delta(op, a, b);
            if (cur_stack > static_cast<int32_t>(func.max_stack)) {
                func.max_stack = static_cast<uint32_t>(cur_stack);
            }
            func.code.push_back(Instr{op, a, b});
            return func.code.size() - 1;
        }
    };

    void compile_fmt_segments(const std::string& pat, const JsonArray& args, CompileCtx& ctx) {
        auto segs = parse_fmt_pattern(pat);
        size_t arg_idx = 0;
        for (const auto& seg : segs) {
            if (!seg.is_arg) {
                uint32_t sid = alloc_str(seg.literal, true);
                ctx.emit(OpCode::SB_PUSH_LIT, sid);
            } else {
                compile_expr(args[arg_idx++], ctx);
                ctx.emit(OpCode::SB_PUSH_ARG, static_cast<uint32_t>(seg.pad_width));
            }
        }
    }

    std::string compile_expr(const JsonValue& expr, CompileCtx& ctx) {
        const std::string& op = expr.get("op").as_string();

        if (op == "void_lit") {
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_void()));
            return "Void";
        }
        if (op == "lit") {
            const std::string t = canonical_type(expr.get("type").as_string());
            const auto& v = expr.get("value");
            VMVal val;
            if (t == "Int") val = VMVal::make_int(v.as_int());
            else if (t == "Float") val = VMVal::make_float(v.as_double());
            else if (t == "Str") val = VMVal::make_str(alloc_str(v.as_string(), true));
            else val = VMVal::make_bool(v.as_bool());
            ctx.emit(OpCode::LOAD_CONST, add_const(val));
            return t;
        }
        if (op == "var") {
            const auto& entry = ctx.env.at(expr.get("name").as_string());
            ctx.emit(OpCode::LOAD_LOCAL, entry.first);
            return entry.second;
        }
        if (op == "let") {
            const std::string& name = expr.get("name").as_string();
            std::string vt = compile_expr(expr.get("value"), ctx);
            auto prev_it = ctx.env.find(name);
            bool had_prev = (prev_it != ctx.env.end());
            std::pair<uint32_t, std::string> prev;
            if (had_prev) prev = prev_it->second;
            uint32_t slot = ctx.alloc_slot(name, vt);
            ctx.emit(OpCode::STORE_LOCAL, slot);
            std::string rt = compile_expr(expr.get("in"), ctx);
            if (had_prev) ctx.env[name] = prev;
            else ctx.env.erase(name);
            return rt;
        }
        if (op == "set") {
            const std::string& name = expr.get("name").as_string();
            compile_expr(expr.get("value"), ctx);
            ctx.emit(OpCode::STORE_LOCAL, ctx.env.at(name).first);
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_bool(true)));
            return "Bool";
        }
        if (op == "cset") {
            const std::string& name = expr.get("name").as_string();
            const std::string& kind = expr.get("kind").as_string();
            const auto& entry = ctx.env.at(name);
            ctx.emit(OpCode::LOAD_LOCAL, entry.first);
            compile_expr(expr.get("value"), ctx);
            if (entry.second == "Int") {
                if (kind == "+=") ctx.emit(OpCode::ADD_I);
                else if (kind == "-=") ctx.emit(OpCode::SUB_I);
                else if (kind == "*=") ctx.emit(OpCode::MUL_I);
                else if (kind == "/=") ctx.emit(OpCode::DIV_I);
                else if (kind == "%=") ctx.emit(OpCode::MOD_I);
                else if (kind == "&=") ctx.emit(OpCode::BIT_AND);
                else if (kind == "|=") ctx.emit(OpCode::BIT_OR);
                else if (kind == "^=") ctx.emit(OpCode::BIT_XOR);
            } else {
                if (kind == "+=") ctx.emit(OpCode::ADD_F);
                else if (kind == "-=") ctx.emit(OpCode::SUB_F);
                else if (kind == "*=") ctx.emit(OpCode::MUL_F);
                else ctx.emit(OpCode::DIV_F);
            }
            ctx.emit(OpCode::STORE_LOCAL, entry.first);
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_void()));
            return "Void";
        }
        if (op == "add" || op == "sub" || op == "mul" || op == "div" || op == "mod" || op == "pow" || op == "min" || op == "max") {
            std::string lt = compile_expr(expr.get("left"), ctx);
            compile_expr(expr.get("right"), ctx);
            if (lt == "Int") {
                if (op == "add") ctx.emit(OpCode::ADD_I);
                else if (op == "sub") ctx.emit(OpCode::SUB_I);
                else if (op == "mul") ctx.emit(OpCode::MUL_I);
                else if (op == "div") ctx.emit(OpCode::DIV_I);
                else if (op == "mod") ctx.emit(OpCode::MOD_I);
                else if (op == "pow") ctx.emit(OpCode::POW_I);
                else if (op == "min") ctx.emit(OpCode::MIN_I);
                else ctx.emit(OpCode::MAX_I);
                return "Int";
            } else {
                if (op == "add") ctx.emit(OpCode::ADD_F);
                else if (op == "sub") ctx.emit(OpCode::SUB_F);
                else if (op == "mul") ctx.emit(OpCode::MUL_F);
                else if (op == "div") ctx.emit(OpCode::DIV_F);
                else if (op == "pow") ctx.emit(OpCode::POW_F);
                else if (op == "min") ctx.emit(OpCode::MIN_F);
                else ctx.emit(OpCode::MAX_F);
                return "Float";
            }
        }
        if (op == "bit_and" || op == "bit_or" || op == "bit_xor" || op == "shl" || op == "shr") {
            compile_expr(expr.get("left"), ctx);
            compile_expr(expr.get("right"), ctx);
            if (op == "bit_and") ctx.emit(OpCode::BIT_AND);
            else if (op == "bit_or") ctx.emit(OpCode::BIT_OR);
            else if (op == "bit_xor") ctx.emit(OpCode::BIT_XOR);
            else if (op == "shl") ctx.emit(OpCode::SHL);
            else ctx.emit(OpCode::SHR);
            return "Int";
        }
        if (op == "bit_not") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::BIT_NOT); return "Int"; }
        if (op == "abs") {
            std::string t = compile_expr(expr.get("arg"), ctx);
            ctx.emit(t == "Int" ? OpCode::ABS_I : OpCode::ABS_F);
            return t;
        }
        if (op == "sqrt") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::SQRT_F); return "Float"; }
        if (op == "to_float") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::I_TO_F); return "Float"; }
        if (op == "to_int") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::F_TO_I); return "Int"; }
        if (op == "eq" || op == "neq" || op == "lt" || op == "lte" || op == "gt" || op == "gte") {
            std::string lt = compile_expr(expr.get("left"), ctx);
            compile_expr(expr.get("right"), ctx);
            if (lt == "Int") {
                if (op == "eq") ctx.emit(OpCode::EQ_I);
                else if (op == "neq") ctx.emit(OpCode::NEQ_I);
                else if (op == "lt") ctx.emit(OpCode::LT_I);
                else if (op == "lte") ctx.emit(OpCode::LTE_I);
                else if (op == "gt") ctx.emit(OpCode::GT_I);
                else ctx.emit(OpCode::GTE_I);
            } else if (lt == "Float") {
                if (op == "eq") ctx.emit(OpCode::EQ_F);
                else if (op == "neq") ctx.emit(OpCode::NEQ_F);
                else if (op == "lt") ctx.emit(OpCode::LT_F);
                else if (op == "lte") ctx.emit(OpCode::LTE_F);
                else if (op == "gt") ctx.emit(OpCode::GT_F);
                else ctx.emit(OpCode::GTE_F);
            } else if (lt == "Str") {
                if (op == "eq") ctx.emit(OpCode::EQ_S);
                else if (op == "neq") ctx.emit(OpCode::NEQ_S);
                else if (op == "lt") ctx.emit(OpCode::LT_S);
                else if (op == "lte") ctx.emit(OpCode::LTE_S);
                else if (op == "gt") ctx.emit(OpCode::GT_S);
                else ctx.emit(OpCode::GTE_S);
            } else {
                ctx.emit(op == "eq" ? OpCode::EQ_B : OpCode::NEQ_B);
            }
            return "Bool";
        }
        if (op == "and") {
            compile_expr(expr.get("left"), ctx);
            size_t jmp = ctx.emit(OpCode::JUMP_IF_FALSE_KEEP, 0);
            ctx.emit(OpCode::POP);
            compile_expr(expr.get("right"), ctx);
            ctx.func.code[jmp].a = static_cast<uint32_t>(ctx.func.code.size());
            return "Bool";
        }
        if (op == "or") {
            compile_expr(expr.get("left"), ctx);
            size_t jmp = ctx.emit(OpCode::JUMP_IF_TRUE_KEEP, 0);
            ctx.emit(OpCode::POP);
            compile_expr(expr.get("right"), ctx);
            ctx.func.code[jmp].a = static_cast<uint32_t>(ctx.func.code.size());
            return "Bool";
        }
        if (op == "not") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::NOT); return "Bool"; }
        if (op == "if") {
            compile_expr(expr.get("cond"), ctx);
            size_t jf = ctx.emit(OpCode::JUMP_IF_FALSE, 0);
            int32_t saved_stack = ctx.cur_stack;
            std::string tt = compile_expr(expr.get("then"), ctx);
            size_t je = ctx.emit(OpCode::JUMP, 0);
            ctx.func.code[jf].a = static_cast<uint32_t>(ctx.func.code.size());
            ctx.cur_stack = saved_stack;
            compile_expr(expr.get("else"), ctx);
            ctx.func.code[je].a = static_cast<uint32_t>(ctx.func.code.size());
            return tt;
        }
        if (op == "when") {
            compile_expr(expr.get("cond"), ctx);
            size_t jf = ctx.emit(OpCode::JUMP_IF_FALSE, 0);
            compile_expr(expr.get("body"), ctx);
            ctx.emit(OpCode::POP);
            ctx.func.code[jf].a = static_cast<uint32_t>(ctx.func.code.size());
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_void()));
            return "Void";
        }
        if (op == "seq") {
            const auto& steps = expr.get("steps").as_array();
            std::string last = "Void";
            if (steps.empty()) {
                ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_void()));
                return last;
            }
            for (size_t i = 0; i < steps.size(); ++i) {
                last = compile_expr(steps[i], ctx);
                if (i + 1 < steps.size()) ctx.emit(OpCode::POP);
            }
            return last;
        }
        if (op == "while") {
            uint32_t loop_start = static_cast<uint32_t>(ctx.func.code.size());
            ctx.loops.push_back(LoopCtx{});
            compile_expr(expr.get("cond"), ctx);
            size_t jf = ctx.emit(OpCode::JUMP_IF_FALSE, 0);
            compile_expr(expr.get("body"), ctx);
            ctx.emit(OpCode::POP);
            uint32_t cont_pc = loop_start;
            ctx.emit(OpCode::JUMP, loop_start);
            uint32_t end_pc = static_cast<uint32_t>(ctx.func.code.size());
            ctx.func.code[jf].a = end_pc;
            for (size_t j : ctx.loops.back().break_jumps) ctx.func.code[j].a = end_pc;
            for (size_t j : ctx.loops.back().continue_jumps) ctx.func.code[j].a = cont_pc;
            ctx.loops.pop_back();
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_bool(true)));
            return "Bool";
        }
        if (op == "for" || op == "forr") {
            const std::string& vname = expr.get("var").as_string();
            compile_expr(expr.get("start"), ctx);
            auto prev_it = ctx.env.find(vname);
            bool had_prev = (prev_it != ctx.env.end());
            std::pair<uint32_t, std::string> prev;
            if (had_prev) prev = prev_it->second;
            uint32_t ivar = ctx.alloc_slot(vname, "Int");
            ctx.emit(OpCode::STORE_LOCAL, ivar);

            compile_expr(expr.get("end"), ctx);
            uint32_t iend = ctx.alloc_temp_int();
            ctx.emit(OpCode::STORE_LOCAL, iend);

            uint32_t istep = 0;
            bool is_forr = (op == "forr");
            if (is_forr) {
                compile_expr(expr.get("step"), ctx);
                istep = ctx.alloc_temp_int();
                ctx.emit(OpCode::STORE_LOCAL, istep);
            }

            uint32_t loop_start = static_cast<uint32_t>(ctx.func.code.size());
            ctx.loops.push_back(LoopCtx{});

            size_t jf = 0;
            if (!is_forr) {
                ctx.emit(OpCode::LOAD_LOCAL, ivar);
                ctx.emit(OpCode::LOAD_LOCAL, iend);
                ctx.emit(OpCode::LT_I);
                jf = ctx.emit(OpCode::JUMP_IF_FALSE, 0);
            } else {
                // If step >= 0: ivar <= iend else ivar >= iend
                ctx.emit(OpCode::LOAD_LOCAL, istep);
                ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(0)));
                ctx.emit(OpCode::GTE_I);
                size_t jneg = ctx.emit(OpCode::JUMP_IF_FALSE, 0);
                ctx.emit(OpCode::LOAD_LOCAL, ivar);
                ctx.emit(OpCode::LOAD_LOCAL, iend);
                ctx.emit(OpCode::LTE_I);
                size_t jcmp_done = ctx.emit(OpCode::JUMP, 0);
                ctx.func.code[jneg].a = static_cast<uint32_t>(ctx.func.code.size());
                ctx.emit(OpCode::LOAD_LOCAL, ivar);
                ctx.emit(OpCode::LOAD_LOCAL, iend);
                ctx.emit(OpCode::GTE_I);
                ctx.func.code[jcmp_done].a = static_cast<uint32_t>(ctx.func.code.size());
                jf = ctx.emit(OpCode::JUMP_IF_FALSE, 0);
            }

            compile_expr(expr.get("body"), ctx);
            ctx.emit(OpCode::POP);

            uint32_t cont_pc = static_cast<uint32_t>(ctx.func.code.size());
            if (!is_forr) ctx.emit(OpCode::INC_LOCAL_I, ivar);
            else ctx.emit(OpCode::ADD_LOCAL_STEP_I, ivar, istep);
            ctx.emit(OpCode::JUMP, loop_start);

            uint32_t end_pc = static_cast<uint32_t>(ctx.func.code.size());
            ctx.func.code[jf].a = end_pc;
            for (size_t j : ctx.loops.back().break_jumps) ctx.func.code[j].a = end_pc;
            for (size_t j : ctx.loops.back().continue_jumps) ctx.func.code[j].a = cont_pc;
            ctx.loops.pop_back();

            if (had_prev) ctx.env[vname] = prev;
            else ctx.env.erase(vname);

            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_void()));
            return "Void";
        }
        if (op == "break") {
            ctx.loops.back().break_jumps.push_back(ctx.emit(OpCode::JUMP, 0));
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_void()));
            return "Void";
        }
        if (op == "continue") {
            ctx.loops.back().continue_jumps.push_back(ctx.emit(OpCode::JUMP, 0));
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_void()));
            return "Void";
        }
        if (op == "sbuf") {
            ctx.emit(OpCode::SB_NEW);
            return "StrBuf";
        }
        if (op == "sb_push") {
            compile_expr(expr.get("sb"), ctx);
            compile_expr(expr.get("str"), ctx);
            ctx.emit(OpCode::SB_PUSH);
            return "Void";
        }
        if (op == "sb_str") {
            compile_expr(expr.get("arg"), ctx);
            ctx.emit(OpCode::SB_STR);
            return "Str";
        }
        if (op == "sb_fmt") {
            compile_expr(expr.get("sb"), ctx);
            compile_fmt_segments(expr.get("pattern").as_string(), expr.get("args").as_array(), ctx);
            ctx.emit(OpCode::POP); // pop sb
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_void()));
            return "Void";
        }
        if (op == "fmt") {
            ctx.emit(OpCode::SB_NEW);
            compile_fmt_segments(expr.get("pattern").as_string(), expr.get("args").as_array(), ctx);
            ctx.emit(OpCode::SB_MOVE_STR);
            return "Str";
        }
        if (op == "str_concat") {
            const auto& args = expr.get("args").as_array();
            for (const auto& a : args) compile_expr(a, ctx);
            ctx.emit(OpCode::STR_CONCAT, static_cast<uint32_t>(args.size()));
            return "Str";
        }
        if (op == "len") {
            std::string t = compile_expr(expr.get("arg"), ctx);
            if (t == "Str") ctx.emit(OpCode::STR_LEN);
            else if (t == "StrBuf") ctx.emit(OpCode::SB_LEN);
            else ctx.emit(OpCode::ARR_LEN);
            return "Int";
        }
        if (op == "str_len") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::STR_LEN); return "Int"; }
        if (op == "str_upper") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::STR_UPPER); return "Str"; }
        if (op == "str_lower") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::STR_LOWER); return "Str"; }
        if (op == "str_slice") {
            compile_expr(expr.get("str"), ctx);
            compile_expr(expr.get("start"), ctx);
            compile_expr(expr.get("end"), ctx);
            ctx.emit(OpCode::STR_SLICE);
            return "Str";
        }
        if (op == "str_contains") {
            compile_expr(expr.get("str"), ctx);
            compile_expr(expr.get("sub"), ctx);
            ctx.emit(OpCode::STR_CONTAINS);
            return "Bool";
        }
        if (op == "str_replace") {
            compile_expr(expr.get("str"), ctx);
            compile_expr(expr.get("old"), ctx);
            compile_expr(expr.get("new"), ctx);
            ctx.emit(OpCode::STR_REPLACE);
            return "Str";
        }
        if (op == "int_to_str") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::INT_TO_STR); return "Str"; }
        if (op == "float_to_str") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::FLOAT_TO_STR); return "Str"; }
        if (op == "arr_new") {
            compile_expr(expr.get("size"), ctx);
            compile_expr(expr.get("init"), ctx);
            ctx.emit(OpCode::ARR_NEW);
            return "IntArr";
        }
        if (op == "arr_get") {
            compile_expr(expr.get("arr"), ctx);
            compile_expr(expr.get("idx"), ctx);
            ctx.emit(OpCode::ARR_GET);
            return "Int";
        }
        if (op == "arr_set") {
            compile_expr(expr.get("arr"), ctx);
            compile_expr(expr.get("idx"), ctx);
            compile_expr(expr.get("val"), ctx);
            ctx.emit(OpCode::ARR_SET);
            return "Bool";
        }
        if (op == "arr_len") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::ARR_LEN); return "Int"; }
        if (op == "call") {
            const std::string& fn = expr.get("fn").as_string();
            uint32_t argc = 0;
            if (expr.has("args")) {
                const auto& args = expr.get("args").as_array();
                argc = static_cast<uint32_t>(args.size());
                for (const auto& a : args) compile_expr(a, ctx);
            }
            ctx.emit(OpCode::CALL, fn_ids_.at(fn), argc);
            return fn_returns_.at(fn);
        }
        if (op == "print") {
            compile_expr(expr.get("arg"), ctx);
            ctx.emit(OpCode::PRINT);
            return "Bool";
        }
        throw RuntimeError("Unsupported op in bytecode compiler: " + op);
    }

    void compile_all() {
        const auto& fns = prog_.get("functions").as_object();
        uint32_t id = 0;
        for (const auto& [name, def] : fns) {
            fn_ids_[name] = id++;
            fn_returns_[name] = canonical_type(def.get("returns").as_string());
        }
        funcs_.resize(id);
        for (const auto& [name, def] : fns) {
            CompileCtx ctx;
            ctx.func.name = name;
            if (def.has("params")) {
                const auto& ps = def.get("params").as_array();
                ctx.func.num_params = static_cast<uint32_t>(ps.size());
                for (const auto& p : ps) {
                    ctx.alloc_slot(p.get("name").as_string(), canonical_type(p.get("type").as_string()));
                }
            }
            if (def.has("pre")) {
                uint32_t msg = add_msg("Precondition failed in " + name);
                for (const auto& pr : def.get("pre").as_array()) {
                    compile_expr(pr, ctx);
                    size_t jf = ctx.emit(OpCode::JUMP_IF_FALSE, 0);
                    size_t je = ctx.emit(OpCode::JUMP, 0);
                    ctx.func.code[jf].a = static_cast<uint32_t>(ctx.func.code.size());
                    ctx.emit(OpCode::FAIL_CONTRACT, msg);
                    ctx.func.code[je].a = static_cast<uint32_t>(ctx.func.code.size());
                }
            }
            std::string rt = compile_expr(def.get("body"), ctx);
            std::string sig_ret = fn_returns_[name];
            if (sig_ret == "Void" && rt != "Void") {
                ctx.emit(OpCode::POP);
                ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_void()));
                rt = "Void";
            }
            if (def.has("post") && !def.get("post").as_array().empty()) {
                uint32_t res_slot = ctx.alloc_slot("result", rt);
                ctx.emit(OpCode::STORE_LOCAL, res_slot);
                uint32_t msg = add_msg("Postcondition failed in " + name);
                for (const auto& po : def.get("post").as_array()) {
                    compile_expr(po, ctx);
                    size_t jf = ctx.emit(OpCode::JUMP_IF_FALSE, 0);
                    size_t je = ctx.emit(OpCode::JUMP, 0);
                    ctx.func.code[jf].a = static_cast<uint32_t>(ctx.func.code.size());
                    ctx.emit(OpCode::FAIL_CONTRACT, msg);
                    ctx.func.code[je].a = static_cast<uint32_t>(ctx.func.code.size());
                }
                ctx.emit(OpCode::LOAD_LOCAL, res_slot);
            }
            ctx.emit(OpCode::RETURN);
            funcs_[fn_ids_[name]] = std::move(ctx.func);
        }
    }

    VMVal eval_const_expr(const JsonValue& expr) {
        CompileCtx ctx;
        ctx.func.name = "__eval__";
        compile_expr(expr, ctx);
        ctx.emit(OpCode::RETURN);
        return exec_func(ctx.func, 0, 0);
    }

    struct FrameGuard {
        BytecodeVM& vm;
        const BytecodeFunc& fn;
        size_t base;
        size_t& sp;
        bool committed = false;
        ~FrameGuard() {
            if (!committed) {
                for (size_t i = base + fn.num_locals; i < sp; ++i) vm.release(vm.stack_[i]);
                for (uint32_t s : fn.heap_slots) {
                    vm.release(vm.stack_[base + s]);
                    vm.stack_[base + s] = VMVal::make_int(0);
                }
            }
        }
    };

    static void append_vmval_to_buf(std::string& dst, VMVal v, uint32_t pad_width, const std::vector<StrSlot>& str_heap) {
        if (pad_width > 0 && v.tag == VTag::Int) {
            std::string num = std::to_string(v.i);
            if (v.i >= 0 && num.size() < pad_width) {
                dst.append(pad_width - num.size(), '0');
            }
            dst += num;
            return;
        }
        switch (v.tag) {
            case VTag::Int: dst += std::to_string(v.i); break;
            case VTag::Float: { std::ostringstream oss; oss << v.d; dst += oss.str(); break; }
            case VTag::Bool: dst += (v.b ? "true" : "false"); break;
            case VTag::Str:
            case VTag::StrBuf: dst += str_heap[v.id].val; break;
            default: break;
        }
    }

    VMVal exec_func(const BytecodeFunc& fn, size_t base, int depth) {
        if (depth > MAX_DEPTH) throw RuntimeError("Recursion limit exceeded in " + fn.name);
        size_t need = base + fn.num_locals + fn.max_stack + 32;
        if (stack_.size() < need) stack_.resize(need * 2);
        for (uint32_t s = fn.num_params; s < fn.num_locals; ++s) {
            stack_[base + s] = VMVal::make_int(0);
        }
        size_t sp = base + fn.num_locals;
        FrameGuard guard{*this, fn, base, sp, false};
        const Instr* code = fn.code.data();
        size_t pc = 0;

        while (true) {
            const Instr& ins = code[pc++];
            switch (ins.op) {
                case OpCode::LOAD_CONST: stack_[sp++] = constants_[ins.a]; break;
                case OpCode::LOAD_LOCAL: {
                    VMVal v = stack_[base + ins.a];
                    retain(v);
                    stack_[sp++] = v;
                    break;
                }
                case OpCode::STORE_LOCAL:
                    release(stack_[base + ins.a]);
                    stack_[base + ins.a] = stack_[--sp];
                    break;
                case OpCode::POP:
                    release(stack_[--sp]);
                    break;

                case OpCode::ADD_I: stack_[sp - 2].i += stack_[sp - 1].i; --sp; break;
                case OpCode::SUB_I: stack_[sp - 2].i -= stack_[sp - 1].i; --sp; break;
                case OpCode::MUL_I: stack_[sp - 2].i *= stack_[sp - 1].i; --sp; break;
                case OpCode::DIV_I: { int64_t b = stack_[sp - 1].i; if (b == 0) throw RuntimeError("Division by zero"); stack_[sp - 2].i /= b; --sp; break; }
                case OpCode::MOD_I: { int64_t b = stack_[sp - 1].i; if (b == 0) throw RuntimeError("Modulo by zero"); stack_[sp - 2].i %= b; --sp; break; }
                case OpCode::POW_I: {
                    int64_t a = stack_[sp - 2].i, b = stack_[sp - 1].i;
                    if (b < 0) throw RuntimeError("Negative exponent for Int pow");
                    int64_t r = 1; for (int64_t i = 0; i < b; ++i) r *= a;
                    stack_[sp - 2].i = r; --sp; break;
                }
                case OpCode::ABS_I: stack_[sp - 1].i = std::abs(stack_[sp - 1].i); break;
                case OpCode::MIN_I: if (stack_[sp - 1].i < stack_[sp - 2].i) stack_[sp - 2].i = stack_[sp - 1].i; --sp; break;
                case OpCode::MAX_I: if (stack_[sp - 1].i > stack_[sp - 2].i) stack_[sp - 2].i = stack_[sp - 1].i; --sp; break;
                case OpCode::BIT_AND: stack_[sp - 2].i &= stack_[sp - 1].i; --sp; break;
                case OpCode::BIT_OR:  stack_[sp - 2].i |= stack_[sp - 1].i; --sp; break;
                case OpCode::BIT_XOR: stack_[sp - 2].i ^= stack_[sp - 1].i; --sp; break;
                case OpCode::BIT_NOT: stack_[sp - 1].i = ~stack_[sp - 1].i; break;
                case OpCode::SHL:     stack_[sp - 2].i = static_cast<int64_t>(static_cast<uint64_t>(stack_[sp - 2].i) << stack_[sp - 1].i); --sp; break;
                case OpCode::SHR:     stack_[sp - 2].i >>= stack_[sp - 1].i; --sp; break;
                case OpCode::INC_LOCAL_I: ++stack_[base + ins.a].i; break;
                case OpCode::ADD_LOCAL_STEP_I: stack_[base + ins.a].i += stack_[base + ins.b].i; break;

                case OpCode::ADD_F: stack_[sp - 2].d += stack_[sp - 1].d; --sp; break;
                case OpCode::SUB_F: stack_[sp - 2].d -= stack_[sp - 1].d; --sp; break;
                case OpCode::MUL_F: stack_[sp - 2].d *= stack_[sp - 1].d; --sp; break;
                case OpCode::DIV_F: { double b = stack_[sp - 1].d; if (b == 0.0) throw RuntimeError("Division by zero"); stack_[sp - 2].d /= b; --sp; break; }
                case OpCode::POW_F: {
                    double res = std::pow(stack_[sp - 2].d, stack_[sp - 1].d);
                    if (std::isnan(res) || std::isinf(res)) throw RuntimeError("Numeric overflow or NaN");
                    stack_[sp - 2].d = res; --sp; break;
                }
                case OpCode::ABS_F: stack_[sp - 1].d = std::abs(stack_[sp - 1].d); break;
                case OpCode::SQRT_F: {
                    double v = stack_[sp - 1].d;
                    if (v < 0.0) throw RuntimeError("sqrt of negative number");
                    stack_[sp - 1].d = std::sqrt(v);
                    break;
                }
                case OpCode::MIN_F: if (stack_[sp - 1].d < stack_[sp - 2].d) stack_[sp - 2].d = stack_[sp - 1].d; --sp; break;
                case OpCode::MAX_F: if (stack_[sp - 1].d > stack_[sp - 2].d) stack_[sp - 2].d = stack_[sp - 1].d; --sp; break;

                case OpCode::I_TO_F: stack_[sp - 1] = VMVal::make_float(static_cast<double>(stack_[sp - 1].i)); break;
                case OpCode::F_TO_I: stack_[sp - 1] = VMVal::make_int(static_cast<int64_t>(stack_[sp - 1].d)); break;

                case OpCode::EQ_I:  stack_[sp - 2] = VMVal::make_bool(stack_[sp - 2].i == stack_[sp - 1].i); --sp; break;
                case OpCode::NEQ_I: stack_[sp - 2] = VMVal::make_bool(stack_[sp - 2].i != stack_[sp - 1].i); --sp; break;
                case OpCode::LT_I:  stack_[sp - 2] = VMVal::make_bool(stack_[sp - 2].i <  stack_[sp - 1].i); --sp; break;
                case OpCode::LTE_I: stack_[sp - 2] = VMVal::make_bool(stack_[sp - 2].i <= stack_[sp - 1].i); --sp; break;
                case OpCode::GT_I:  stack_[sp - 2] = VMVal::make_bool(stack_[sp - 2].i >  stack_[sp - 1].i); --sp; break;
                case OpCode::GTE_I: stack_[sp - 2] = VMVal::make_bool(stack_[sp - 2].i >= stack_[sp - 1].i); --sp; break;

                case OpCode::EQ_F:  stack_[sp - 2] = VMVal::make_bool(stack_[sp - 2].d == stack_[sp - 1].d); --sp; break;
                case OpCode::NEQ_F: stack_[sp - 2] = VMVal::make_bool(stack_[sp - 2].d != stack_[sp - 1].d); --sp; break;
                case OpCode::LT_F:  stack_[sp - 2] = VMVal::make_bool(stack_[sp - 2].d <  stack_[sp - 1].d); --sp; break;
                case OpCode::LTE_F: stack_[sp - 2] = VMVal::make_bool(stack_[sp - 2].d <= stack_[sp - 1].d); --sp; break;
                case OpCode::GT_F:  stack_[sp - 2] = VMVal::make_bool(stack_[sp - 2].d >  stack_[sp - 1].d); --sp; break;
                case OpCode::GTE_F: stack_[sp - 2] = VMVal::make_bool(stack_[sp - 2].d >= stack_[sp - 1].d); --sp; break;

                case OpCode::EQ_S:  { bool r = (str_heap_[stack_[sp - 2].id].val == str_heap_[stack_[sp - 1].id].val); release(stack_[sp - 2]); release(stack_[sp - 1]); --sp; stack_[sp - 1] = VMVal::make_bool(r); break; }
                case OpCode::NEQ_S: { bool r = (str_heap_[stack_[sp - 2].id].val != str_heap_[stack_[sp - 1].id].val); release(stack_[sp - 2]); release(stack_[sp - 1]); --sp; stack_[sp - 1] = VMVal::make_bool(r); break; }
                case OpCode::LT_S:  { bool r = (str_heap_[stack_[sp - 2].id].val <  str_heap_[stack_[sp - 1].id].val); release(stack_[sp - 2]); release(stack_[sp - 1]); --sp; stack_[sp - 1] = VMVal::make_bool(r); break; }
                case OpCode::LTE_S: { bool r = (str_heap_[stack_[sp - 2].id].val <= str_heap_[stack_[sp - 1].id].val); release(stack_[sp - 2]); release(stack_[sp - 1]); --sp; stack_[sp - 1] = VMVal::make_bool(r); break; }
                case OpCode::GT_S:  { bool r = (str_heap_[stack_[sp - 2].id].val >  str_heap_[stack_[sp - 1].id].val); release(stack_[sp - 2]); release(stack_[sp - 1]); --sp; stack_[sp - 1] = VMVal::make_bool(r); break; }
                case OpCode::GTE_S: { bool r = (str_heap_[stack_[sp - 2].id].val >= str_heap_[stack_[sp - 1].id].val); release(stack_[sp - 2]); release(stack_[sp - 1]); --sp; stack_[sp - 1] = VMVal::make_bool(r); break; }

                case OpCode::EQ_B:  stack_[sp - 2] = VMVal::make_bool(stack_[sp - 2].b == stack_[sp - 1].b); --sp; break;
                case OpCode::NEQ_B: stack_[sp - 2] = VMVal::make_bool(stack_[sp - 2].b != stack_[sp - 1].b); --sp; break;
                case OpCode::NOT:   stack_[sp - 1].b = !stack_[sp - 1].b; break;

                case OpCode::JUMP: pc = ins.a; break;
                case OpCode::JUMP_IF_FALSE: if (!stack_[--sp].b) pc = ins.a; break;
                case OpCode::JUMP_IF_FALSE_KEEP: if (!stack_[sp - 1].b) pc = ins.a; break;
                case OpCode::JUMP_IF_TRUE_KEEP: if (stack_[sp - 1].b) pc = ins.a; break;

                case OpCode::STR_CONCAT: {
                    uint32_t cnt = ins.a;
                    std::string out;
                    for (uint32_t i = 0; i < cnt; ++i) {
                        VMVal v = stack_[sp - cnt + i];
                        out += str_heap_[v.id].val;
                        release(v);
                    }
                    sp -= cnt;
                    stack_[sp++] = VMVal::make_str(alloc_str(std::move(out)));
                    break;
                }
                case OpCode::STR_LEN: {
                    VMVal v = stack_[sp - 1];
                    int64_t len = static_cast<int64_t>(str_heap_[v.id].val.size());
                    release(v);
                    stack_[sp - 1] = VMVal::make_int(len);
                    break;
                }
                case OpCode::SB_LEN: {
                    VMVal v = stack_[sp - 1];
                    int64_t len = static_cast<int64_t>(str_heap_[v.id].val.size());
                    release(v);
                    stack_[sp - 1] = VMVal::make_int(len);
                    break;
                }
                case OpCode::STR_UPPER: {
                    VMVal v = stack_[sp - 1];
                    std::string s = str_heap_[v.id].val;
                    release(v);
                    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                    stack_[sp - 1] = VMVal::make_str(alloc_str(std::move(s)));
                    break;
                }
                case OpCode::STR_LOWER: {
                    VMVal v = stack_[sp - 1];
                    std::string s = str_heap_[v.id].val;
                    release(v);
                    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    stack_[sp - 1] = VMVal::make_str(alloc_str(std::move(s)));
                    break;
                }
                case OpCode::STR_SLICE: {
                    VMVal sv = stack_[sp - 3];
                    const std::string& s = str_heap_[sv.id].val;
                    int64_t a = stack_[sp - 2].i, b = stack_[sp - 1].i;
                    if (a < 0 || b < a || static_cast<size_t>(b) > s.size()) throw RuntimeError("String slice out of bounds");
                    std::string sub = s.substr(static_cast<size_t>(a), static_cast<size_t>(b - a));
                    release(sv);
                    sp -= 2;
                    stack_[sp - 1] = VMVal::make_str(alloc_str(std::move(sub)));
                    break;
                }
                case OpCode::STR_CONTAINS: {
                    VMVal sv = stack_[sp - 2], subv = stack_[sp - 1];
                    bool found = str_heap_[sv.id].val.find(str_heap_[subv.id].val) != std::string::npos;
                    release(sv); release(subv); --sp;
                    stack_[sp - 1] = VMVal::make_bool(found);
                    break;
                }
                case OpCode::STR_REPLACE: {
                    VMVal sv = stack_[sp - 3], ov = stack_[sp - 2], nv = stack_[sp - 1];
                    std::string s = str_heap_[sv.id].val;
                    const std::string& old_s = str_heap_[ov.id].val;
                    const std::string& new_s = str_heap_[nv.id].val;
                    if (!old_s.empty()) {
                        size_t pos = 0;
                        while ((pos = s.find(old_s, pos)) != std::string::npos) {
                            s.replace(pos, old_s.size(), new_s);
                            pos += new_s.size();
                        }
                    }
                    release(sv); release(ov); release(nv); sp -= 2;
                    stack_[sp - 1] = VMVal::make_str(alloc_str(std::move(s)));
                    break;
                }
                case OpCode::INT_TO_STR:
                    stack_[sp - 1] = VMVal::make_str(alloc_str(std::to_string(stack_[sp - 1].i)));
                    break;
                case OpCode::FLOAT_TO_STR: {
                    std::ostringstream oss; oss << stack_[sp - 1].d;
                    stack_[sp - 1] = VMVal::make_str(alloc_str(oss.str()));
                    break;
                }
                case OpCode::SB_NEW:
                    stack_[sp++] = VMVal::make_sbuf(alloc_str(std::string{}));
                    break;
                case OpCode::SB_PUSH: {
                    VMVal sb = stack_[sp - 2], sv = stack_[sp - 1];
                    str_heap_[sb.id].val += str_heap_[sv.id].val;
                    release(sv); release(sb);
                    sp -= 1;
                    stack_[sp - 1] = VMVal::make_void();
                    break;
                }
                case OpCode::SB_PUSH_LIT: {
                    VMVal sb = stack_[sp - 1];
                    str_heap_[sb.id].val += str_heap_[ins.a].val;
                    break;
                }
                case OpCode::SB_PUSH_ARG: {
                    VMVal arg = stack_[--sp];
                    VMVal sb = stack_[sp - 1];
                    append_vmval_to_buf(str_heap_[sb.id].val, arg, ins.a, str_heap_);
                    release(arg);
                    break;
                }
                case OpCode::SB_STR: {
                    VMVal sb = stack_[sp - 1];
                    std::string copy = str_heap_[sb.id].val;
                    release(sb);
                    stack_[sp - 1] = VMVal::make_str(alloc_str(std::move(copy)));
                    break;
                }
                case OpCode::SB_MOVE_STR:
                    stack_[sp - 1].tag = VTag::Str;
                    break;

                case OpCode::ARR_NEW: {
                    int64_t sz = stack_[sp - 2].i, init = stack_[sp - 1].i;
                    if (sz < 0) throw RuntimeError("Negative array size");
                    --sp;
                    stack_[sp - 1] = VMVal::make_arr(alloc_arr(static_cast<size_t>(sz), init));
                    break;
                }
                case OpCode::ARR_GET: {
                    VMVal av = stack_[sp - 2];
                    const auto& arr = arr_heap_[av.id].val;
                    int64_t idx = stack_[sp - 1].i;
                    if (idx < 0 || static_cast<size_t>(idx) >= arr.size()) throw RuntimeError("Array index out of bounds");
                    int64_t val = arr[static_cast<size_t>(idx)];
                    release(av); --sp;
                    stack_[sp - 1] = VMVal::make_int(val);
                    break;
                }
                case OpCode::ARR_SET: {
                    VMVal av = stack_[sp - 3];
                    auto& arr = arr_heap_[av.id].val;
                    int64_t idx = stack_[sp - 2].i, val = stack_[sp - 1].i;
                    if (idx < 0 || static_cast<size_t>(idx) >= arr.size()) throw RuntimeError("Array index out of bounds");
                    arr[static_cast<size_t>(idx)] = val;
                    release(av); sp -= 2;
                    stack_[sp - 1] = VMVal::make_bool(true);
                    break;
                }
                case OpCode::ARR_LEN: {
                    VMVal av = stack_[sp - 1];
                    int64_t len = static_cast<int64_t>(arr_heap_[av.id].val.size());
                    release(av);
                    stack_[sp - 1] = VMVal::make_int(len);
                    break;
                }
                case OpCode::CALL: {
                    uint32_t fn_id = ins.a, argc = ins.b;
                    size_t child_base = sp - argc;
                    VMVal res = exec_func(funcs_[fn_id], child_base, depth + 1);
                    sp = child_base;
                    stack_[sp++] = res;
                    break;
                }
                case OpCode::PRINT: {
                    VMVal v = stack_[sp - 1];
                    std::cout << str_heap_[v.id].val << "\n";
                    release(v);
                    stack_[sp - 1] = VMVal::make_bool(true);
                    break;
                }
                case OpCode::FAIL_CONTRACT:
                    throw ContractError(messages_[ins.a]);
                case OpCode::RETURN: {
                    VMVal ret = stack_[sp - 1];
                    retain(ret);
                    for (uint32_t s : fn.heap_slots) {
                        release(stack_[base + s]);
                        stack_[base + s] = VMVal::make_int(0);
                    }
                    release(ret);
                    guard.committed = true;
                    return ret;
                }
            }
        }
    }

public:
    explicit BytecodeVM(const JsonValue& prog) : prog_(prog) {
        stack_.resize(8192);
        compile_all();
    }

    Val call_fn(const std::string& name, const std::vector<Val>& args, int depth = 0) {
        uint32_t id = fn_ids_.at(name);
        for (size_t i = 0; i < args.size(); ++i) stack_[i] = from_val(args[i]);
        VMVal ret = exec_func(funcs_[id], 0, depth);
        Val out = to_val(ret);
        release(ret);
        return out;
    }

    void print_mem_stats() const {
        std::cout << "[VM MEM] Str(alloc=" << alloc_str_cnt_ << ", free=" << free_str_cnt_
                  << ", peak_live=" << peak_strs_ << ", leaked=" << live_strs_ << ", pool_cap=" << str_heap_.size() << ") "
                  << "Arr(alloc=" << alloc_arr_cnt_ << ", free=" << free_arr_cnt_
                  << ", peak_live=" << peak_arrs_ << ", leaked=" << live_arrs_ << ", pool_cap=" << arr_heap_.size() << ")\n";
    }

    bool run_tests() {
        if (!prog_.has("tests")) return true;
        bool all_ok = true;
        for (const auto& tc : prog_.get("tests").as_array()) {
            const std::string& tname = tc.get("name").as_string();
            std::vector<Val> args;
            if (tc.has("args")) {
                for (const auto& a : tc.get("args").as_array()) {
                    VMVal v = eval_const_expr(a);
                    args.push_back(to_val(v));
                    release(v);
                }
            }
            VMVal ev = eval_const_expr(tc.get("expect"));
            Val expected = to_val(ev);
            release(ev);
            Val actual = call_fn(tc.get("call").as_string(), args, 0);
            bool ok = (actual == expected);
            if (std::holds_alternative<double>(actual) && std::holds_alternative<double>(expected)) {
                ok = std::abs(std::get<double>(actual) - std::get<double>(expected)) <= 1e-9;
            } else if (std::holds_alternative<IntArrPtr>(actual) && std::holds_alternative<IntArrPtr>(expected)) {
                ok = (*std::get<IntArrPtr>(actual) == *std::get<IntArrPtr>(expected));
            }
            std::cout << "[TEST] " << (ok ? "PASS" : "FAIL") << ": " << tname
                      << " (actual=" << val_repr(actual) << ", expected=" << val_repr(expected) << ")\n";
            if (!ok) all_ok = false;
        }
        return all_ok;
    }
};

} // namespace ailang
