#pragma once
// AILang v0.4: Bytecode Compiler & Deterministic Stack VM (VMVal 16 bytes)

#include "ast.hpp"
#include "big_stack.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <memory>
#include <random>
#include <regex>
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
    WADD_I, WSUB_I, WMUL_I, DIVMOD_I, POPCNT_I, CLZ_I,
    WRAP_I, WRAP_F,
    INC_LOCAL_I, ADD_LOCAL_STEP_I,
    I_TO_F, F_TO_I,
    EQ_I, NEQ_I, LT_I, LTE_I, GT_I, GTE_I,
    EQ_F, NEQ_F, LT_F, LTE_F, GT_F, GTE_F,
    EQ_S, NEQ_S, LT_S, LTE_S, GT_S, GTE_S,
    EQ_B, NEQ_B, EQ_ANY, NEQ_ANY,
    NOT,
    JUMP, JUMP_IF_FALSE, JUMP_IF_FALSE_KEEP, JUMP_IF_TRUE_KEEP,
    STR_CONCAT, STR_LEN, STR_UPPER, STR_LOWER, STR_SLICE, STR_CONTAINS, STR_REPLACE,
    INT_TO_STR, FLOAT_TO_STR,
    SB_NEW, SB_PUSH, SB_PUSH_LIT, SB_PUSH_ARG, SB_STR, SB_MOVE_STR, SB_LEN,
    ARR_NEW, ARR_GET, ARR_SET, ARR_LEN,
    BUILTIN,
    CALL, PRINT, FAIL_CONTRACT, RETURN
};

enum class BuiltinId : uint16_t {
    CLAMP_I, CLAMP_F,
    SIN_F, COS_F, TAN_F, EXP_F, LOG_F, FLOOR_F, CEIL_F, ROUND_F,
    TRIM_S,
    VEC_NEW, VEC_LIT, VEC_PUSH, VEC_POP, VEC_GET, VEC_SET, VEC_LEN,
    SLICE_OF, STRV_OF, SLICE_GET, SLICE_LEN, STR_AT,
    OBJ_NEW, OBJ_GET, OBJ_SET_COW,
    SUM_NEW, SUM_TAG, SUM_FIELD,
    MAP_NEW, MAP_GET, MAP_PUT, MAP_HAS, MAP_DEL, MAP_MADD, MAP_LEN,
    SET_NEW, SET_ADD, SET_HAS, SET_DEL, SET_LEN,
    SCAN_LINES, FIELDS_S, SPLIT_S, JOIN_S,
    RE_MATCH, RE_FIND, RE_SUB,
    BYTES_NEW, BYTES_LEN, BYTES_GET, BYTES_SET, PACK_B, UNPACK_B,
    READ_TEXT, WRITE_TEXT, READ_BYTES, WRITE_BYTES, FILE_EXISTS,
    HASH_ANY, SORT_VEC,
    CMP_ANY, HEAP_PUSH, HEAP_POP, SORT_BY_KEYS, KEYS_VEC, PARSE_INT
};

struct Instr {
    OpCode op;
    uint32_t a = 0;
    uint32_t b = 0;
};

enum class VTag : uint8_t {
    Int, Float, Bool, Str, IntArr, StrBuf, Void,
    Vec, Map, Set, Obj, Sum, Slice, Bytes
};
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
    static VMVal make_vec(uint32_t id) { VMVal x; x.tag = VTag::Vec; x.id = id; return x; }
    static VMVal make_map(uint32_t id) { VMVal x; x.tag = VTag::Map; x.id = id; return x; }
    static VMVal make_set(uint32_t id) { VMVal x; x.tag = VTag::Set; x.id = id; return x; }
    static VMVal make_obj(uint32_t id) { VMVal x; x.tag = VTag::Obj; x.id = id; return x; }
    static VMVal make_sum(uint32_t id) { VMVal x; x.tag = VTag::Sum; x.id = id; return x; }
    static VMVal make_slice(uint32_t id) { VMVal x; x.tag = VTag::Slice; x.id = id; return x; }
    static VMVal make_bytes(uint32_t id) { VMVal x; x.tag = VTag::Bytes; x.id = id; return x; }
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

struct StrSlot { std::string val; uint32_t rc = 0; };
struct ArrSlot { std::vector<int64_t> val; uint32_t rc = 0; };
struct VecSlot { std::vector<VMVal> val; uint32_t rc = 0; };
// Shift amounts outside 0..63 are undefined in C++, so they are an error in the VM and in AOT code
inline int64_t shift_amount(int64_t n) {
    if (n < 0 || n > 63) throw RuntimeError("Shift amount out of range (0..63)");
    return n;
}
inline int64_t wrapping_pow(int64_t a, int64_t b) {
    uint64_t r = 1, x = static_cast<uint64_t>(a);
    for (; b > 0; b >>= 1, x *= x) if (b & 1) r *= x;
    return static_cast<int64_t>(r);
}
inline size_t pack_size(const std::string& fmt) {
    if (fmt == "u8" || fmt == "i8") return 1;
    if (fmt == "u16" || fmt == "i16") return 2;
    if (fmt == "u32" || fmt == "i32") return 4;
    if (fmt == "u64" || fmt == "i64") return 8;
    throw RuntimeError("pack/unpack: unknown format '" + fmt + "'");
}

class BytecodeVM;
// v0.8: Map/Set keep their keys in the total order of BytecodeVM::vmval_cmp, like std::map/std::set in AOT code
struct VMLess {
    const BytecodeVM* vm = nullptr;
    inline bool operator()(const VMVal& a, const VMVal& b) const;
};
using VMMap = std::map<VMVal, VMVal, VMLess>;
using VMSet = std::set<VMVal, VMLess>;
struct MapSlot { VMMap val; uint32_t rc = 0; };
struct SetSlot { VMSet val; uint32_t rc = 0; };
struct ObjSlot { std::vector<VMVal> val; uint32_t rc = 0; };
struct SumSlot { int32_t tag = 0; std::vector<VMVal> val; uint32_t rc = 0; };
struct SliceSlot { uint32_t target_id = 0; VTag target_tag = VTag::IntArr; size_t start = 0; size_t len = 0; uint32_t rc = 0; };
struct BytesSlot { std::vector<uint8_t> val; uint32_t rc = 0; };

// A growing array whose elements never move, so a reference to one slot stays valid while others are
// allocated (std::vector would leave it dangling when it reallocates).
template <typename SlotT>
class SlotHeap {
    static constexpr size_t BITS = 9, CHUNK = size_t(1) << BITS;
    std::vector<std::unique_ptr<SlotT[]>> chunks_;
    size_t size_ = 0;
public:
    size_t size() const { return size_; }
    SlotT& operator[](size_t i) { return chunks_[i >> BITS][i & (CHUNK - 1)]; }
    const SlotT& operator[](size_t i) const { return chunks_[i >> BITS][i & (CHUNK - 1)]; }
    void push_back(SlotT&& s) {
        if (size_ == chunks_.size() * CHUNK) chunks_.push_back(std::make_unique<SlotT[]>(CHUNK));
        (*this)[size_++] = std::move(s);
    }
};

class BytecodeVM {
    friend struct VMLess;
    const JsonValue& prog_;
    std::vector<VMVal> constants_;
    SlotHeap<StrSlot> str_heap_;
    SlotHeap<ArrSlot> arr_heap_;
    SlotHeap<VecSlot> vec_heap_;
    SlotHeap<MapSlot> map_heap_;
    SlotHeap<SetSlot> set_heap_;
    SlotHeap<ObjSlot> obj_heap_;
    SlotHeap<SumSlot> sum_heap_;
    SlotHeap<SliceSlot> slice_heap_;
    SlotHeap<BytesSlot> bytes_heap_;

    std::vector<uint32_t> free_strs_, free_arrs_, free_vecs_, free_maps_, free_sets_, free_objs_, free_sums_, free_slices_, free_bytes_;
    size_t live_strs_ = 0, peak_strs_ = 0, alloc_str_cnt_ = 0, free_str_cnt_ = 0;
    size_t live_arrs_ = 0, peak_arrs_ = 0, alloc_arr_cnt_ = 0, free_arr_cnt_ = 0;
    size_t live_ext_ = 0, alloc_ext_cnt_ = 0, free_ext_cnt_ = 0;
    size_t cow_inplace_cnt_ = 0, cow_copy_cnt_ = 0;

    std::vector<std::string> messages_;
    std::vector<BytecodeFunc> funcs_;
    std::map<std::string, uint32_t> fn_ids_;
    std::map<std::string, std::string> fn_returns_;
    std::map<std::string, std::string> aliases_;
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> struct_fields_;
    std::map<std::string, std::vector<std::pair<std::string, std::vector<std::string>>>> enum_variants_;
    std::vector<VMVal> stack_;
    static constexpr int MAX_DEPTH = TERSEL_MAX_DEPTH;
    static constexpr uint32_t PINNED_RC = UINT32_MAX;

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

    template <typename SlotT, typename... Args>
    uint32_t alloc_ext(SlotHeap<SlotT>& heap, std::vector<uint32_t>& freelist, Args&&... args) {
        uint32_t id;
        if (!freelist.empty()) {
            id = freelist.back();
            freelist.pop_back();
            heap[id] = SlotT{std::forward<Args>(args)...};
            heap[id].rc = 1;
        } else {
            id = static_cast<uint32_t>(heap.size());
            heap.push_back(SlotT{std::forward<Args>(args)...});
            heap[id].rc = 1;
        }
        ++live_ext_;
        ++alloc_ext_cnt_;
        return id;
    }

    static bool is_scalar(VTag t) { return t == VTag::Int || t == VTag::Float || t == VTag::Bool || t == VTag::Void; }

    // Every instruction that moves a value goes through these two, so the scalar case stays inline
    inline void retain(VMVal v) { if (!is_scalar(v.tag)) retain_ref(v); }
    inline void release(VMVal v) { if (!is_scalar(v.tag)) release_ref(v); }

    [[gnu::noinline]] void retain_ref(VMVal v) {
        switch (v.tag) {
            case VTag::Str:
            case VTag::StrBuf:
                if (str_heap_[v.id].rc != PINNED_RC) ++str_heap_[v.id].rc;
                break;
            case VTag::IntArr:
                if (arr_heap_[v.id].rc != PINNED_RC) ++arr_heap_[v.id].rc;
                break;
            case VTag::Vec:    ++vec_heap_[v.id].rc; break;
            case VTag::Map:    ++map_heap_[v.id].rc; break;
            case VTag::Set:    ++set_heap_[v.id].rc; break;
            case VTag::Obj:    ++obj_heap_[v.id].rc; break;
            case VTag::Sum:    ++sum_heap_[v.id].rc; break;
            case VTag::Slice:  ++slice_heap_[v.id].rc; break;
            case VTag::Bytes:  ++bytes_heap_[v.id].rc; break;
            default: break;
        }
    }

    [[gnu::noinline]] void release_ref(VMVal v) {
        switch (v.tag) {
            case VTag::Str:
            case VTag::StrBuf: {
                auto& slot = str_heap_[v.id];
                if (slot.rc != PINNED_RC && --slot.rc == 0) {
                    slot.val.clear();
                    free_strs_.push_back(v.id);
                    --live_strs_;
                    ++free_str_cnt_;
                }
                break;
            }
            case VTag::IntArr: {
                auto& slot = arr_heap_[v.id];
                if (slot.rc != PINNED_RC && --slot.rc == 0) {
                    slot.val.clear();
                    free_arrs_.push_back(v.id);
                    --live_arrs_;
                    ++free_arr_cnt_;
                }
                break;
            }
            case VTag::Vec: {
                auto& slot = vec_heap_[v.id];
                if (--slot.rc == 0) {
                    for (auto& el : slot.val) release(el);
                    slot.val.clear();
                    free_vecs_.push_back(v.id);
                    --live_ext_; ++free_ext_cnt_;
                }
                break;
            }
            case VTag::Map: {
                auto& slot = map_heap_[v.id];
                if (--slot.rc == 0) {
                    for (auto& kv : slot.val) { release(kv.first); release(kv.second); }
                    slot.val.clear();
                    free_maps_.push_back(v.id);
                    --live_ext_; ++free_ext_cnt_;
                }
                break;
            }
            case VTag::Set: {
                auto& slot = set_heap_[v.id];
                if (--slot.rc == 0) {
                    for (auto& el : slot.val) release(el);
                    slot.val.clear();
                    free_sets_.push_back(v.id);
                    --live_ext_; ++free_ext_cnt_;
                }
                break;
            }
            case VTag::Obj: {
                auto& slot = obj_heap_[v.id];
                if (--slot.rc == 0) {
                    for (auto& el : slot.val) release(el);
                    slot.val.clear();
                    free_objs_.push_back(v.id);
                    --live_ext_; ++free_ext_cnt_;
                }
                break;
            }
            case VTag::Sum: {
                auto& slot = sum_heap_[v.id];
                if (--slot.rc == 0) {
                    for (auto& el : slot.val) release(el);
                    slot.val.clear();
                    free_sums_.push_back(v.id);
                    --live_ext_; ++free_ext_cnt_;
                }
                break;
            }
            case VTag::Slice: {
                auto& slot = slice_heap_[v.id];
                if (--slot.rc == 0) {
                    VMVal tgt; tgt.tag = slot.target_tag; tgt.id = slot.target_id;
                    release(tgt);
                    free_slices_.push_back(v.id);
                    --live_ext_; ++free_ext_cnt_;
                }
                break;
            }
            case VTag::Bytes: {
                auto& slot = bytes_heap_[v.id];
                if (--slot.rc == 0) {
                    slot.val.clear();
                    free_bytes_.push_back(v.id);
                    --live_ext_; ++free_ext_cnt_;
                }
                break;
            }
            default: break;
        }
    }

    // Deep value equality. `tol` is 0 for `==` (exact) and 1e-9 for embedded tests.
    bool vmval_eq(VMVal a, VMVal b, double tol = 0.0) const {
        if (a.tag != b.tag) return false;
        auto all_eq = [&](const std::vector<VMVal>& x, const std::vector<VMVal>& y) {
            if (x.size() != y.size()) return false;
            for (size_t i = 0; i < x.size(); ++i) if (!vmval_eq(x[i], y[i], tol)) return false;
            return true;
        };
        switch (a.tag) {
            case VTag::Int: return a.i == b.i;
            case VTag::Float: return a.d == b.d || std::abs(a.d - b.d) <= tol;
            case VTag::Bool: return a.b == b.b;
            case VTag::Void: return true;
            case VTag::Str:
            case VTag::StrBuf: return str_heap_[a.id].val == str_heap_[b.id].val;
            case VTag::IntArr: return arr_heap_[a.id].val == arr_heap_[b.id].val;
            case VTag::Bytes: return bytes_heap_[a.id].val == bytes_heap_[b.id].val;
            case VTag::Vec: return all_eq(vec_heap_[a.id].val, vec_heap_[b.id].val);
            case VTag::Obj: return all_eq(obj_heap_[a.id].val, obj_heap_[b.id].val);
            case VTag::Sum: return sum_heap_[a.id].tag == sum_heap_[b.id].tag && all_eq(sum_heap_[a.id].val, sum_heap_[b.id].val);
            case VTag::Map: {
                const auto& x = map_heap_[a.id].val;
                const auto& y = map_heap_[b.id].val;
                return x.size() == y.size() && std::equal(x.begin(), x.end(), y.begin(), [&](const auto& p, const auto& q) {
                    return vmval_eq(p.first, q.first, tol) && vmval_eq(p.second, q.second, tol);
                });
            }
            case VTag::Set: {
                const auto& x = set_heap_[a.id].val;
                const auto& y = set_heap_[b.id].val;
                return x.size() == y.size() && std::equal(x.begin(), x.end(), y.begin(), [&](VMVal p, VMVal q) { return vmval_eq(p, q, tol); });
            }
            case VTag::Slice: {
                const auto& x = slice_heap_[a.id];
                const auto& y = slice_heap_[b.id];
                if (x.len != y.len || x.target_tag != y.target_tag) return false;
                for (size_t i = 0; i < x.len; ++i) {
                    size_t xi = x.start + i, yi = y.start + i;
                    bool same = (x.target_tag == VTag::IntArr) ? arr_heap_[x.target_id].val[xi] == arr_heap_[y.target_id].val[yi]
                              : (x.target_tag == VTag::Vec) ? vmval_eq(vec_heap_[x.target_id].val[xi], vec_heap_[y.target_id].val[yi], tol)
                              : str_heap_[x.target_id].val[xi] == str_heap_[y.target_id].val[yi];
                    if (!same) return false;
                }
                return true;
            }
        }
        return false;
    }

    // v0.8: total order over ordered types (the type checker admits nothing else).
    // f64: -0.0 equals 0.0 and NaN sorts last, equal to itself. Must match ail_cmp in codegen.hpp.
    int vmval_cmp(VMVal a, VMVal b) const {
        auto cmp3 = [](auto x, auto y) { return x < y ? -1 : (y < x ? 1 : 0); };
        switch (a.tag) {
            case VTag::Int: return cmp3(a.i, b.i);
            case VTag::Bool: return cmp3(a.b, b.b);
            case VTag::Float:
                if (a.d < b.d) return -1;
                if (a.d > b.d) return 1;
                return static_cast<int>(std::isnan(a.d)) - static_cast<int>(std::isnan(b.d));
            case VTag::Str: return str_heap_[a.id].val.compare(str_heap_[b.id].val);
            case VTag::Obj:
            case VTag::Sum: {
                if (a.tag == VTag::Sum && sum_heap_[a.id].tag != sum_heap_[b.id].tag) return cmp3(sum_heap_[a.id].tag, sum_heap_[b.id].tag);
                const auto& x = (a.tag == VTag::Obj) ? obj_heap_[a.id].val : sum_heap_[a.id].val;
                const auto& y = (a.tag == VTag::Obj) ? obj_heap_[b.id].val : sum_heap_[b.id].val;
                for (size_t i = 0; i < x.size(); ++i) if (int c = vmval_cmp(x[i], y[i])) return c;
                return 0;
            }
            default: throw RuntimeError("values of this type have no order");
        }
    }

    std::string vmval_repr(VMVal v) const {
        switch (v.tag) {
            case VTag::Int: return std::to_string(v.i);
            case VTag::Float: { std::ostringstream oss; oss << v.d; return oss.str(); }
            case VTag::Bool: return v.b ? "True" : "False";
            case VTag::Str:
            case VTag::StrBuf: return "'" + str_heap_[v.id].val + "'";
            case VTag::IntArr: return "IntArr(len=" + std::to_string(arr_heap_[v.id].val.size()) + ")";
            case VTag::Vec: {
                std::string s = "[";
                const auto& vec = vec_heap_[v.id].val;
                for (size_t i = 0; i < vec.size(); ++i) { if (i > 0) s += ", "; s += vmval_repr(vec[i]); }
                return s + "]";
            }
            case VTag::Obj: {
                std::string s = "(";
                const auto& fs = obj_heap_[v.id].val;
                for (size_t i = 0; i < fs.size(); ++i) { if (i > 0) s += ", "; s += vmval_repr(fs[i]); }
                return s + ")";
            }
            case VTag::Sum: {
                const auto& sm = sum_heap_[v.id];
                std::string s = "Tag#" + std::to_string(sm.tag) + "(";
                for (size_t i = 0; i < sm.val.size(); ++i) { if (i > 0) s += ", "; s += vmval_repr(sm.val[i]); }
                return s + ")";
            }
            case VTag::Map: return "Map(len=" + std::to_string(map_heap_[v.id].val.size()) + ")";
            case VTag::Set: return "Set(len=" + std::to_string(set_heap_[v.id].val.size()) + ")";
            case VTag::Slice: return "Slice(len=" + std::to_string(slice_heap_[v.id].len) + ")";
            case VTag::Bytes: return "Bytes(len=" + std::to_string(bytes_heap_[v.id].val.size()) + ")";
            case VTag::Void: return "void";
        }
        return "?";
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
            default: return false;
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
        int32_t stack = 0;  // operands on the stack when the loop starts
        size_t defers = 0;  // defers active outside the loop
    };

    struct CompileCtx {
        BytecodeFunc func;
        std::string cur_ret_type;
        std::map<std::string, std::pair<uint32_t, std::string>> env;
        std::vector<LoopCtx> loops;
        std::vector<std::pair<JsonValue, std::map<std::string, std::pair<uint32_t, std::string>>>> active_defers;  // with their variables
        uint32_t next_slot = 0;
        int32_t cur_stack = 0;

        static bool is_heap_type(const std::string& type) {
            return type == "Str" || type == "StrBuf" || type == "IntArr" ||
                   type == "Bytes" || type == "StrView" ||
                   (!type.empty() && type[0] == '(') ||
                   (!is_numeric_type(type) && type != "Bool" && type != "Void");
        }

        uint32_t alloc_slot(const std::string& name, const std::string& type) {
            uint32_t s = next_slot++;
            if (next_slot > func.num_locals) func.num_locals = next_slot;
            if (is_heap_type(type)) func.heap_slots.push_back(s);
            env[name] = {s, type};
            return s;
        }
        uint32_t alloc_temp_slot(const std::string& type = "Int") {
            uint32_t s = next_slot++;
            if (next_slot > func.num_locals) func.num_locals = next_slot;
            if (is_heap_type(type)) func.heap_slots.push_back(s);
            return s;
        }
        uint32_t alloc_temp_int() { return alloc_temp_slot("Int"); }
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
                case OpCode::WADD_I: case OpCode::WSUB_I: case OpCode::WMUL_I: case OpCode::DIVMOD_I:
                case OpCode::ADD_F: case OpCode::SUB_F: case OpCode::MUL_F: case OpCode::DIV_F: case OpCode::POW_F:
                case OpCode::MIN_I: case OpCode::MAX_I: case OpCode::MIN_F: case OpCode::MAX_F:
                case OpCode::BIT_AND: case OpCode::BIT_OR: case OpCode::BIT_XOR: case OpCode::SHL: case OpCode::SHR:
                case OpCode::EQ_I: case OpCode::NEQ_I: case OpCode::LT_I: case OpCode::LTE_I: case OpCode::GT_I: case OpCode::GTE_I:
                case OpCode::EQ_F: case OpCode::NEQ_F: case OpCode::LT_F: case OpCode::LTE_F: case OpCode::GT_F: case OpCode::GTE_F:
                case OpCode::EQ_S: case OpCode::NEQ_S: case OpCode::LT_S: case OpCode::LTE_S: case OpCode::GT_S: case OpCode::GTE_S:
                case OpCode::EQ_B: case OpCode::NEQ_B: case OpCode::EQ_ANY: case OpCode::NEQ_ANY:
                case OpCode::STR_CONTAINS: case OpCode::ARR_NEW: case OpCode::ARR_GET: case OpCode::SB_PUSH:
                    return -1;
                case OpCode::STR_SLICE: case OpCode::STR_REPLACE: case OpCode::ARR_SET:
                    return -2;
                case OpCode::STR_CONCAT:
                    return 1 - static_cast<int32_t>(a);
                case OpCode::BUILTIN:
                    return 1 - static_cast<int32_t>(b);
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

    static uint32_t int_wrap_code(const std::string& t) {
        if (t == "i8") return 1;
        if (t == "i16") return 2;
        if (t == "i32") return 3;
        if (t == "u8") return 4;
        if (t == "u16") return 5;
        if (t == "u32") return 6;
        return 0;
    }

    static void emit_wrap_if_needed(const std::string& t, CompileCtx& ctx) {
        uint32_t wc = int_wrap_code(t);
        if (wc != 0) ctx.emit(OpCode::WRAP_I, wc);
        else if (t == "f32") ctx.emit(OpCode::WRAP_F);
    }

    // Code that drops the operands above `stack` and runs the defers from the innermost to number `defers`:
    // for a jump out of a loop or function from the middle of an expression
    void compile_leave(CompileCtx& ctx, int32_t stack, size_t defers) {
        while (ctx.cur_stack > stack) ctx.emit(OpCode::POP);
        for (size_t i = ctx.active_defers.size(); i-- > defers;) {
            auto defer = ctx.active_defers[i];
            ctx.env.swap(defer.second);  // swap: callers hold references into ctx.env
            compile_expr(defer.first, ctx);
            ctx.emit(OpCode::POP);
            ctx.env.swap(defer.second);
        }
    }

    // Every expression leaves exactly one value. Jumps out of an expression rely on this count, so a wrong one
    // would corrupt the stack at run time: stop here instead.
    std::string compile_expr(const JsonValue& expr, CompileCtx& ctx) {
        const int32_t before = ctx.cur_stack;
        std::string type = compile_expr_op(expr, ctx);
        if (ctx.cur_stack != before + 1) {
            throw std::runtime_error("internal error: operand count after '" + expr.get("op").as_string() + "' is off by " +
                                     std::to_string(ctx.cur_stack - before - 1));
        }
        return type;
    }

    std::string compile_expr_op(const JsonValue& expr, CompileCtx& ctx) {
        const std::string& op = expr.get("op").as_string();

        if (op == "void_lit") {
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_void()));
            return "Void";
        }
        if (op == "lit") {
            const std::string t = resolve_t(expr.get("type").as_string());
            const auto& v = expr.get("value");
            VMVal val;
            if (is_int_type(t)) val = VMVal::make_int(wrap_int_to_type(v.as_int(), t));
            else if (is_float_type(t)) val = VMVal::make_float(wrap_float_to_type(v.as_double(), t));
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
        if (op == "defer_scope") {
            ctx.active_defers.emplace_back(expr.get("defer"), ctx.env);
            std::string rt = compile_expr(expr.get("body"), ctx);
            uint32_t tmp = ctx.alloc_temp_slot(rt);
            ctx.emit(OpCode::STORE_LOCAL, tmp);
            JsonValue def_expr = ctx.active_defers.back().first;
            ctx.active_defers.pop_back();
            compile_expr(def_expr, ctx);
            ctx.emit(OpCode::POP);
            ctx.emit(OpCode::LOAD_LOCAL, tmp);
            return rt;
        }
        if (op == "set") {
            const std::string& name = expr.get("name").as_string();
            compile_expr(expr.get("value"), ctx);
            ctx.emit(OpCode::STORE_LOCAL, ctx.env.at(name).first);
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_void()));
            return "Void";
        }
        if (op == "cset") {
            const std::string& name = expr.get("name").as_string();
            const std::string& kind = expr.get("kind").as_string();
            const auto& entry = ctx.env.at(name);
            ctx.emit(OpCode::LOAD_LOCAL, entry.first);
            compile_expr(expr.get("value"), ctx);
            if (is_int_type(entry.second)) {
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
            emit_wrap_if_needed(entry.second, ctx);
            ctx.emit(OpCode::STORE_LOCAL, entry.first);
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_void()));
            return "Void";
        }
        if (op == "cast") {
            std::string tt = resolve_t(expr.get("type").as_string());
            std::string at = compile_expr(expr.get("arg"), ctx);
            if (is_int_type(at) && is_float_type(tt)) ctx.emit(OpCode::I_TO_F);
            else if (is_float_type(at) && is_int_type(tt)) ctx.emit(OpCode::F_TO_I);
            emit_wrap_if_needed(tt, ctx);
            return tt;
        }
        if (op == "add" || op == "sub" || op == "mul" || op == "div" || op == "mod" || op == "pow" || op == "min" || op == "max") {
            std::string lt = compile_expr(expr.get("left"), ctx);
            compile_expr(expr.get("right"), ctx);
            if (is_int_type(lt)) {
                if (op == "add") ctx.emit(OpCode::ADD_I);
                else if (op == "sub") ctx.emit(OpCode::SUB_I);
                else if (op == "mul") ctx.emit(OpCode::MUL_I);
                else if (op == "div") ctx.emit(OpCode::DIV_I);
                else if (op == "mod") ctx.emit(OpCode::MOD_I);
                else if (op == "pow") ctx.emit(OpCode::POW_I);
                else if (op == "min") ctx.emit(OpCode::MIN_I);
                else ctx.emit(OpCode::MAX_I);
                emit_wrap_if_needed(lt, ctx);
                return lt;
            } else {
                if (op == "add") ctx.emit(OpCode::ADD_F);
                else if (op == "sub") ctx.emit(OpCode::SUB_F);
                else if (op == "mul") ctx.emit(OpCode::MUL_F);
                else if (op == "div") ctx.emit(OpCode::DIV_F);
                else if (op == "pow") ctx.emit(OpCode::POW_F);
                else if (op == "min") ctx.emit(OpCode::MIN_F);
                else ctx.emit(OpCode::MAX_F);
                emit_wrap_if_needed(lt, ctx);
                return lt;
            }
        }
        if (op == "wadd" || op == "wsub" || op == "wmul") {
            std::string lt = compile_expr(expr.get("left"), ctx);
            compile_expr(expr.get("right"), ctx);
            ctx.emit(op == "wadd" ? OpCode::WADD_I : (op == "wsub" ? OpCode::WSUB_I : OpCode::WMUL_I));
            emit_wrap_if_needed(lt, ctx);
            return lt;
        }
        if (op == "divmod") {
            std::string lt = compile_expr(expr.get("left"), ctx);
            compile_expr(expr.get("right"), ctx);
            ctx.emit(OpCode::DIVMOD_I);
            return "(Tuple " + lt + " " + lt + ")";
        }
        if (op == "bit_and" || op == "bit_or" || op == "bit_xor" || op == "shl" || op == "shr") {
            std::string lt = compile_expr(expr.get("left"), ctx);
            compile_expr(expr.get("right"), ctx);
            if (op == "bit_and") ctx.emit(OpCode::BIT_AND);
            else if (op == "bit_or") ctx.emit(OpCode::BIT_OR);
            else if (op == "bit_xor") ctx.emit(OpCode::BIT_XOR);
            else if (op == "shl") ctx.emit(OpCode::SHL);
            else ctx.emit(OpCode::SHR);
            emit_wrap_if_needed(lt, ctx);
            return lt;
        }
        if (op == "bit_not") {
            std::string t = compile_expr(expr.get("arg"), ctx);
            ctx.emit(OpCode::BIT_NOT);
            emit_wrap_if_needed(t, ctx);
            return t;
        }
        if (op == "popcnt") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::POPCNT_I); return "Int"; }
        if (op == "clz") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::CLZ_I); return "Int"; }
        if (op == "abs") {
            std::string t = compile_expr(expr.get("arg"), ctx);
            ctx.emit(is_int_type(t) ? OpCode::ABS_I : OpCode::ABS_F);
            return t;
        }
        if (op == "clamp") {
            std::string vt = compile_expr(expr.get("val"), ctx);
            compile_expr(expr.get("lo"), ctx);
            compile_expr(expr.get("hi"), ctx);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(is_int_type(vt) ? BuiltinId::CLAMP_I : BuiltinId::CLAMP_F), 3);
            return vt;
        }
        if (op == "sqrt" || op == "sin" || op == "cos" || op == "tan" || op == "exp" ||
            op == "log" || op == "floor" || op == "ceil" || op == "round") {
            std::string t = compile_expr(expr.get("arg"), ctx);
            if (op == "sqrt") ctx.emit(OpCode::SQRT_F);
            else {
                BuiltinId bid = BuiltinId::SIN_F;
                if (op == "cos") bid = BuiltinId::COS_F;
                else if (op == "tan") bid = BuiltinId::TAN_F;
                else if (op == "exp") bid = BuiltinId::EXP_F;
                else if (op == "log") bid = BuiltinId::LOG_F;
                else if (op == "floor") bid = BuiltinId::FLOOR_F;
                else if (op == "ceil") bid = BuiltinId::CEIL_F;
                else if (op == "round") bid = BuiltinId::ROUND_F;
                ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(bid), 1);
            }
            emit_wrap_if_needed(t, ctx);
            return t;
        }
        if (op == "to_float") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::I_TO_F); return "Float"; }
        if (op == "to_int") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::F_TO_I); return "Int"; }
        if (op == "eq" || op == "neq" || op == "lt" || op == "lte" || op == "gt" || op == "gte") {
            std::string lt = compile_expr(expr.get("left"), ctx);
            compile_expr(expr.get("right"), ctx);
            if (is_int_type(lt)) {
                if (op == "eq") ctx.emit(OpCode::EQ_I);
                else if (op == "neq") ctx.emit(OpCode::NEQ_I);
                else if (op == "lt") ctx.emit(OpCode::LT_I);
                else if (op == "lte") ctx.emit(OpCode::LTE_I);
                else if (op == "gt") ctx.emit(OpCode::GT_I);
                else ctx.emit(OpCode::GTE_I);
            } else if (is_float_type(lt)) {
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
            } else if (op == "eq" || op == "neq") {
                if (lt == "Bool") ctx.emit(op == "eq" ? OpCode::EQ_B : OpCode::NEQ_B);
                else ctx.emit(op == "eq" ? OpCode::EQ_ANY : OpCode::NEQ_ANY);
            } else {
                // Bool / Tuple / Opt / struct / enum: three-way compare against 0
                ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::CMP_ANY), 2);
                ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(0)));
                ctx.emit(op == "lt" ? OpCode::LT_I : op == "lte" ? OpCode::LTE_I : op == "gt" ? OpCode::GT_I : OpCode::GTE_I);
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
            ctx.loops.push_back(LoopCtx{{}, {}, ctx.cur_stack, ctx.active_defers.size()});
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
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_void()));
            return "Void";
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
            ctx.loops.push_back(LoopCtx{{}, {}, ctx.cur_stack, ctx.active_defers.size()});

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
                --ctx.cur_stack;  // the result of the other comparison is not on the stack here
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
            const int32_t saved_stack = ctx.cur_stack;
            compile_leave(ctx, ctx.loops.back().stack, ctx.loops.back().defers);
            ctx.loops.back().break_jumps.push_back(ctx.emit(OpCode::JUMP, 0));
            ctx.cur_stack = saved_stack;
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_void()));
            return "Void";
        }
        if (op == "continue") {
            const int32_t saved_stack = ctx.cur_stack;
            compile_leave(ctx, ctx.loops.back().stack, ctx.loops.back().defers);
            ctx.loops.back().continue_jumps.push_back(ctx.emit(OpCode::JUMP, 0));
            ctx.cur_stack = saved_stack;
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
            else if (t == "IntArr") ctx.emit(OpCode::ARR_LEN);
            else if (t == "Bytes") ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::BYTES_LEN), 1);
            else if (t == "StrView" || is_compound_of(t, "Slice")) ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SLICE_LEN), 1);
            else if (is_compound_of(t, "Map")) ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::MAP_LEN), 1);
            else if (is_compound_of(t, "Set")) ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SET_LEN), 1);
            else ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::VEC_LEN), 1);
            return "Int";
        }
        if (op == "trim") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::TRIM_S), 1); return "Str"; }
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
            std::string at = compile_expr(expr.get("arr"), ctx);
            compile_expr(expr.get("idx"), ctx);
            if (at == "IntArr") { ctx.emit(OpCode::ARR_GET); return "Int"; }
            if (at == "Str") { ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::STR_AT), 2); return "Str"; }
            if (at == "Bytes") { ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::BYTES_GET), 2); return "u8"; }
            if (at == "StrView" || is_compound_of(at, "Slice")) {
                ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SLICE_GET), 2);
                return (at == "StrView") ? "Str" : compound_args(at)[0];
            }
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::VEC_GET), 2);
            return compound_args(at)[0];
        }
        if (op == "arr_set") {
            std::string at = compile_expr(expr.get("arr"), ctx);
            compile_expr(expr.get("idx"), ctx);
            compile_expr(expr.get("val"), ctx);
            if (at == "IntArr") ctx.emit(OpCode::ARR_SET);
            else ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::VEC_SET), 3);
            return "Void";
        }
        if (op == "arr_len") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::ARR_LEN); return "Int"; }
        if (op == "vec_new") {
            std::string et = resolve_t(expr.get("elem_type").as_string());
            compile_expr(expr.get("size"), ctx);
            compile_expr(expr.get("init"), ctx);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::VEC_NEW), 2);
            return "(Vec " + et + ")";
        }
        if (op == "vec_lit" || op == "arr_fixed") {
            std::string et = resolve_t(expr.get("elem_type").as_string());
            const auto& items = expr.get("items").as_array();
            for (const auto& it : items) compile_expr(it, ctx);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::VEC_LIT), static_cast<uint32_t>(items.size()));
            if (op == "arr_fixed") return "(Arr " + et + " " + std::to_string(items.size()) + ")";
            return "(Vec " + et + ")";
        }
        if (op == "vec_push" || op == "heap_push") {
            compile_expr(expr.get("vec"), ctx);
            compile_expr(expr.get("val"), ctx);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(op == "vec_push" ? BuiltinId::VEC_PUSH : BuiltinId::HEAP_PUSH), 2);
            return "Void";
        }
        if (op == "vec_pop" || op == "heap_pop") {
            std::string vt = compile_expr(expr.get("arg"), ctx);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(op == "vec_pop" ? BuiltinId::VEC_POP : BuiltinId::HEAP_POP), 1);
            return compound_args(vt)[0];
        }
        if (op == "slice_of" || op == "strv") {
            std::string st = compile_expr(expr.get("src"), ctx);
            compile_expr(expr.get("start"), ctx);
            compile_expr(expr.get("end"), ctx);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(op == "strv" ? BuiltinId::STRV_OF : BuiltinId::SLICE_OF), 3);
            if (op == "strv") return "StrView";
            std::string et = (st == "IntArr") ? "Int" : compound_args(st)[0];
            return "(Slice " + et + ")";
        }
        if (op == "struct_new") {
            std::string sn = resolve_t(expr.get("type").as_string());
            const auto& args = expr.get("args").as_array();
            for (const auto& a : args) compile_expr(a, ctx);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::OBJ_NEW), static_cast<uint32_t>(args.size()));
            return sn;
        }
        if (op == "field_get" || op == "field_set") {
            std::string ot = compile_expr(expr.get("obj"), ctx);
            const std::string& fn = expr.get("field").as_string();
            const auto& fields = struct_fields_.at(ot);
            uint32_t fidx = 0;
            std::string ft;
            for (size_t i = 0; i < fields.size(); ++i) {
                if (fields[i].first == fn) { fidx = static_cast<uint32_t>(i); ft = fields[i].second; break; }
            }
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(fidx)));
            if (op == "field_get") {
                ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::OBJ_GET), 2);
                return ft;
            } else {
                compile_expr(expr.get("val"), ctx);
                ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::OBJ_SET_COW), 3);
                return ot;
            }
        }
        if (op == "tup_new") {
            const auto& items = expr.get("items").as_array();
            std::string res = "(Tuple";
            for (const auto& it : items) res += " " + compile_expr(it, ctx);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::OBJ_NEW), static_cast<uint32_t>(items.size()));
            return res + ")";
        }
        if (op == "tup_get") {
            std::string tt = compile_expr(expr.get("tup"), ctx);
            int64_t idx = expr.get("idx").as_int();
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(idx)));
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::OBJ_GET), 2);
            return compound_args(tt)[static_cast<size_t>(idx)];
        }
        if (op == "opt_some") {
            std::string et = compile_expr(expr.get("arg"), ctx);
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(1)));
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SUM_NEW), 2);
            return "(Opt " + et + ")";
        }
        if (op == "opt_none") {
            std::string et = resolve_t(expr.get("elem_type").as_string());
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(0)));
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SUM_NEW), 1);
            return "(Opt " + et + ")";
        }
        if (op == "res_ok" || op == "res_err") {
            std::string vt = compile_expr(expr.get("arg"), ctx);
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(op == "res_ok" ? 1 : 0)));
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SUM_NEW), 2);
            if (is_compound_of(ctx.cur_ret_type, "Res")) return ctx.cur_ret_type;
            return (op == "res_ok") ? "(Res " + vt + " Str)" : "(Res Int " + vt + ")";
        }
        if (op == "enum_new") {
            const std::string& en = expr.get("enum").as_string();
            const std::string& vn = expr.get("variant").as_string();
            const auto& vs = enum_variants_.at(en);
            int32_t tag = 0;
            for (size_t i = 0; i < vs.size(); ++i) if (vs[i].first == vn) { tag = static_cast<int32_t>(i); break; }
            const auto& args = expr.get("args").as_array();
            for (const auto& a : args) compile_expr(a, ctx);
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(tag)));
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SUM_NEW), static_cast<uint32_t>(args.size() + 1));
            return en;
        }
        if (op == "try_unwrap") {
            std::string t = compile_expr(expr.get("arg"), ctx);
            uint32_t tmp = ctx.alloc_temp_slot(t);
            ctx.emit(OpCode::STORE_LOCAL, tmp);
            ctx.emit(OpCode::LOAD_LOCAL, tmp);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SUM_TAG), 1);
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(1)));
            ctx.emit(OpCode::EQ_I);
            size_t j_ok = ctx.emit(OpCode::JUMP_IF_FALSE, 0);
            ctx.emit(OpCode::LOAD_LOCAL, tmp);
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(0)));
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SUM_FIELD), 2);
            size_t j_done = ctx.emit(OpCode::JUMP, 0);
            ctx.func.code[j_ok].a = static_cast<uint32_t>(ctx.func.code.size());
            const int32_t saved_stack = ctx.cur_stack;
            --ctx.cur_stack;  // the value of the other branch is not on the stack here
            compile_leave(ctx, 0, 0);
            ctx.emit(OpCode::LOAD_LOCAL, tmp);
            ctx.emit(OpCode::RETURN);
            ctx.cur_stack = saved_stack;
            ctx.func.code[j_done].a = static_cast<uint32_t>(ctx.func.code.size());
            return compound_args(t)[0];
        }
        if (op == "match") {
            std::string tt = compile_expr(expr.get("target"), ctx);
            uint32_t tslot = ctx.alloc_temp_slot(tt);
            ctx.emit(OpCode::STORE_LOCAL, tslot);
            const auto& arms = expr.get("arms").as_array();
            std::vector<size_t> end_jumps;
            std::string ret_t;
            int32_t saved_stack = ctx.cur_stack;
            for (const auto& arm : arms) {
                ctx.cur_stack = saved_stack;
                const auto& pat = arm.get("pat");
                const std::string& pkind = pat.get("kind").as_string();
                std::vector<std::pair<std::string, std::pair<uint32_t, std::string>>> saved_env;
                auto bind_pat = [&](const std::string& vname, const std::string& vtype, uint32_t fidx, bool from_sum) {
                    auto it = ctx.env.find(vname);
                    if (it != ctx.env.end()) saved_env.push_back({vname, it->second});
                    else saved_env.push_back({vname, {UINT32_MAX, ""}});
                    uint32_t sl = ctx.alloc_slot(vname, vtype);
                    ctx.emit(OpCode::LOAD_LOCAL, tslot);
                    if (from_sum) {
                        ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(fidx)));
                        ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SUM_FIELD), 2);
                    }
                    ctx.emit(OpCode::STORE_LOCAL, sl);
                };

                size_t jf_pat = SIZE_MAX;
                if (pkind == "_") {
                    // always matches
                } else if (pkind == "var") {
                    bind_pat(pat.get("name").as_string(), tt, 0, false);
                } else if (pkind == "none") {
                    ctx.emit(OpCode::LOAD_LOCAL, tslot);
                    ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SUM_TAG), 1);
                    ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(0)));
                    ctx.emit(OpCode::EQ_I);
                    jf_pat = ctx.emit(OpCode::JUMP_IF_FALSE, 0);
                } else if (pkind == "lit") {
                    ctx.emit(OpCode::LOAD_LOCAL, tslot);
                    std::string lt = resolve_t(pat.get("type").as_string());
                    const auto& pv = pat.get("value");
                    if (is_int_type(lt)) {
                        ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(pv.as_int())));
                        ctx.emit(OpCode::EQ_I);
                    } else if (lt == "Bool") {
                        ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_bool(pv.as_bool())));
                        ctx.emit(OpCode::EQ_B);
                    } else {
                        ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_str(alloc_str(pv.as_string(), true))));
                        ctx.emit(OpCode::EQ_S);
                    }
                    jf_pat = ctx.emit(OpCode::JUMP_IF_FALSE, 0);
                } else if (pkind == "ctor") {
                    const std::string& cname = pat.get("name").as_string();
                    const auto& binds = pat.get("binds").as_array();
                    int32_t want_tag = 0;
                    std::vector<std::string> btypes;
                    if (cname == "some") {
                        want_tag = 1; btypes.push_back(compound_args(tt)[0]);
                    } else if (cname == "ok") {
                        want_tag = 1; btypes.push_back(compound_args(tt)[0]);
                    } else if (cname == "err") {
                        want_tag = 0; btypes.push_back(compound_args(tt)[1]);
                    } else {
                        std::string vname = cname;
                        size_t sep = cname.find("::");
                        if (sep != std::string::npos) vname = cname.substr(sep + 2);
                        const auto& vs = enum_variants_.at(tt);
                        for (size_t vi = 0; vi < vs.size(); ++vi) {
                            if (vs[vi].first == vname) { want_tag = static_cast<int32_t>(vi); btypes = vs[vi].second; break; }
                        }
                    }
                    ctx.emit(OpCode::LOAD_LOCAL, tslot);
                    ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SUM_TAG), 1);
                    ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(want_tag)));
                    ctx.emit(OpCode::EQ_I);
                    jf_pat = ctx.emit(OpCode::JUMP_IF_FALSE, 0);
                    for (size_t bi = 0; bi < binds.size(); ++bi) {
                        bind_pat(binds[bi].as_string(), btypes[bi], static_cast<uint32_t>(bi), true);
                    }
                }
                size_t jf_guard = SIZE_MAX;
                if (arm.has("guard")) {
                    compile_expr(arm.get("guard"), ctx);
                    jf_guard = ctx.emit(OpCode::JUMP_IF_FALSE, 0);
                }
                ret_t = compile_expr(arm.get("body"), ctx);
                end_jumps.push_back(ctx.emit(OpCode::JUMP, 0));
                uint32_t next_pc = static_cast<uint32_t>(ctx.func.code.size());
                if (jf_pat != SIZE_MAX) ctx.func.code[jf_pat].a = next_pc;
                if (jf_guard != SIZE_MAX) ctx.func.code[jf_guard].a = next_pc;
                for (const auto& se : saved_env) {
                    if (se.second.first == UINT32_MAX) ctx.env.erase(se.first);
                    else ctx.env[se.first] = se.second;
                }
            }
            uint32_t done_pc = static_cast<uint32_t>(ctx.func.code.size());
            for (size_t ej : end_jumps) ctx.func.code[ej].a = done_pc;
            return ret_t;
        }
        if (op == "map_new") {
            std::string kt = resolve_t(expr.get("key_type").as_string());
            std::string vt = resolve_t(expr.get("val_type").as_string());
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::MAP_NEW), 0);
            return "(Map " + kt + " " + vt + ")";
        }
        if (op == "map_get" || op == "map_has" || op == "map_del") {
            std::string mt = compile_expr(expr.get("map"), ctx);
            compile_expr(expr.get("key"), ctx);
            BuiltinId bid = (op == "map_get") ? BuiltinId::MAP_GET : (op == "map_has" ? BuiltinId::MAP_HAS : BuiltinId::MAP_DEL);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(bid), 2);
            return (op == "map_get") ? "(Opt " + compound_args(mt)[1] + ")" : "Bool";
        }
        if (op == "map_put" || op == "madd") {
            compile_expr(expr.get("map"), ctx);
            compile_expr(expr.get("key"), ctx);
            compile_expr(op == "map_put" ? expr.get("val") : expr.get("delta"), ctx);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(op == "map_put" ? BuiltinId::MAP_PUT : BuiltinId::MAP_MADD), 3);
            return "Void";
        }
        if (op == "set_new") {
            std::string et = resolve_t(expr.get("elem_type").as_string());
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SET_NEW), 0);
            return "(Set " + et + ")";
        }
        if (op == "set_add" || op == "set_has" || op == "set_del") {
            compile_expr(expr.get("set"), ctx);
            compile_expr(expr.get("val"), ctx);
            BuiltinId bid = (op == "set_add") ? BuiltinId::SET_ADD : (op == "set_has" ? BuiltinId::SET_HAS : BuiltinId::SET_DEL);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(bid), 2);
            return (op == "set_add") ? "Void" : "Bool";
        }
        if (op == "scan_lines") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SCAN_LINES), 1); return "(Vec Str)"; }
        if (op == "fields") { compile_expr(expr.get("a"), ctx); compile_expr(expr.get("b"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::FIELDS_S), 2); return "(Vec Str)"; }
        if (op == "split") { compile_expr(expr.get("a"), ctx); compile_expr(expr.get("b"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SPLIT_S), 2); return "(Vec Str)"; }
        if (op == "join") { compile_expr(expr.get("a"), ctx); compile_expr(expr.get("b"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::JOIN_S), 2); return "Str"; }
        if (op == "re_match") { compile_expr(expr.get("a"), ctx); compile_expr(expr.get("b"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::RE_MATCH), 2); return "Bool"; }
        if (op == "re_find") { compile_expr(expr.get("a"), ctx); compile_expr(expr.get("b"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::RE_FIND), 2); return "(Opt Str)"; }
        if (op == "re_sub") { compile_expr(expr.get("a"), ctx); compile_expr(expr.get("b"), ctx); compile_expr(expr.get("c"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::RE_SUB), 3); return "Str"; }
        if (op == "bytes_new") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::BYTES_NEW), 1); return "Bytes"; }
        if (op == "bytes_len") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::BYTES_LEN), 1); return "Int"; }
        if (op == "bytes_get") { compile_expr(expr.get("a"), ctx); compile_expr(expr.get("b"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::BYTES_GET), 2); return "u8"; }
        if (op == "bytes_set") { compile_expr(expr.get("a"), ctx); compile_expr(expr.get("b"), ctx); compile_expr(expr.get("c"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::BYTES_SET), 3); return "Void"; }
        if (op == "pack") { compile_expr(expr.get("a"), ctx); compile_expr(expr.get("b"), ctx); compile_expr(expr.get("c"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::PACK_B), 3); return "Bytes"; }
        if (op == "unpack") { compile_expr(expr.get("a"), ctx); compile_expr(expr.get("b"), ctx); compile_expr(expr.get("c"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::UNPACK_B), 3); return "Int"; }
        if (op == "read_text") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::READ_TEXT), 1); return "(Res Str Str)"; }
        if (op == "write_text") { compile_expr(expr.get("a"), ctx); compile_expr(expr.get("b"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::WRITE_TEXT), 2); return "(Res Bool Str)"; }
        if (op == "read_bytes") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::READ_BYTES), 1); return "(Res Bytes Str)"; }
        if (op == "write_bytes") { compile_expr(expr.get("a"), ctx); compile_expr(expr.get("b"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::WRITE_BYTES), 2); return "(Res Bool Str)"; }
        if (op == "file_exists") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::FILE_EXISTS), 1); return "Bool"; }
        if (op == "hash") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::HASH_ANY), 1); return "Int"; }
        if (op == "sort") { compile_expr(expr.get("arg"), ctx); ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SORT_VEC), 1); return "Void"; }
        if (op == "sort_by") {
            // v = vec; keys = []; for i in 0..len(v): x = v[i]; keys.push(key(x)); then one stable sort by keys
            const std::string vt = compile_expr(expr.get("vec"), ctx);
            const bool ints = (vt == "IntArr");
            const std::string et = ints ? "Int" : compound_args(vt)[0];
            const std::string& var = expr.get("var").as_string();
            uint32_t vs = ctx.alloc_temp_slot(vt), ks = ctx.alloc_temp_slot("(Vec Int)"), is = ctx.alloc_temp_int();
            ctx.emit(OpCode::STORE_LOCAL, vs);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::VEC_LIT), 0);
            ctx.emit(OpCode::STORE_LOCAL, ks);
            ctx.emit(OpCode::LOAD_CONST, add_const(VMVal::make_int(0)));
            ctx.emit(OpCode::STORE_LOCAL, is);
            auto prev = ctx.env.find(var) != ctx.env.end() ? ctx.env[var] : std::pair<uint32_t, std::string>{UINT32_MAX, ""};
            uint32_t xs = ctx.alloc_slot(var, et);
            const uint32_t loop_start = static_cast<uint32_t>(ctx.func.code.size());
            ctx.emit(OpCode::LOAD_LOCAL, is);
            ctx.emit(OpCode::LOAD_LOCAL, vs);
            if (ints) ctx.emit(OpCode::ARR_LEN);
            else ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::VEC_LEN), 1);
            ctx.emit(OpCode::LT_I);
            size_t jf = ctx.emit(OpCode::JUMP_IF_FALSE, 0);
            ctx.emit(OpCode::LOAD_LOCAL, vs);
            ctx.emit(OpCode::LOAD_LOCAL, is);
            if (ints) ctx.emit(OpCode::ARR_GET);
            else ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::VEC_GET), 2);
            ctx.emit(OpCode::STORE_LOCAL, xs);
            ctx.emit(OpCode::LOAD_LOCAL, ks);
            compile_expr(expr.get("key"), ctx);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::VEC_PUSH), 2);
            ctx.emit(OpCode::POP);
            ctx.emit(OpCode::INC_LOCAL_I, is);
            ctx.emit(OpCode::JUMP, loop_start);
            ctx.func.code[jf].a = static_cast<uint32_t>(ctx.func.code.size());
            if (prev.first == UINT32_MAX) ctx.env.erase(var);
            else ctx.env[var] = prev;
            ctx.emit(OpCode::LOAD_LOCAL, vs);
            ctx.emit(OpCode::LOAD_LOCAL, ks);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::SORT_BY_KEYS), 2);
            return "Void";
        }
        if (op == "keys") {
            std::string at = compile_expr(expr.get("arg"), ctx);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::KEYS_VEC), 1);
            return "(Vec " + compound_args(at)[0] + ")";
        }
        if (op == "parse_int") {
            compile_expr(expr.get("arg"), ctx);
            ctx.emit(OpCode::BUILTIN, static_cast<uint32_t>(BuiltinId::PARSE_INT), 1);
            return "(Opt Int)";
        }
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
        uint32_t id = 0;
        for (const auto& [name, def] : fns) {
            fn_ids_[name] = id++;
            fn_returns_[name] = resolve_t(def.get("returns").as_string());
        }
        funcs_.resize(id);
        for (const auto& [name, def] : fns) {
            CompileCtx ctx;
            ctx.func.name = name;
            ctx.cur_ret_type = fn_returns_[name];
            if (def.has("params")) {
                const auto& ps = def.get("params").as_array();
                ctx.func.num_params = static_cast<uint32_t>(ps.size());
                for (const auto& p : ps) {
                    ctx.alloc_slot(p.get("name").as_string(), resolve_t(p.get("type").as_string()));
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

    static void append_vmval_to_buf(std::string& dst, VMVal v, uint32_t pad_width, const SlotHeap<StrSlot>& str_heap) {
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

    void exec_builtin(BuiltinId bid, uint32_t argc, size_t& sp) {
        auto arg = [&](uint32_t i) -> VMVal& { return stack_[sp - argc + i]; };
        auto pop_ret = [&](VMVal res) {
            for (uint32_t i = 0; i < argc; ++i) release(stack_[sp - argc + i]);
            sp = sp - argc + 1;
            stack_[sp - 1] = res;
        };
        auto pop_ret_keep = [&](VMVal res) {
            sp = sp - argc + 1;
            stack_[sp - 1] = res;
        };
        switch (bid) {
            case BuiltinId::CLAMP_I: {
                int64_t v = arg(0).i, lo = arg(1).i, hi = arg(2).i;
                pop_ret_keep(VMVal::make_int(std::max(lo, std::min(v, hi))));
                break;
            }
            case BuiltinId::CLAMP_F: {
                double v = arg(0).d, lo = arg(1).d, hi = arg(2).d;
                pop_ret_keep(VMVal::make_float(std::max(lo, std::min(v, hi))));
                break;
            }
            case BuiltinId::SIN_F:   arg(0).d = std::sin(arg(0).d); break;
            case BuiltinId::COS_F:   arg(0).d = std::cos(arg(0).d); break;
            case BuiltinId::TAN_F:   arg(0).d = std::tan(arg(0).d); break;
            case BuiltinId::EXP_F:   arg(0).d = std::exp(arg(0).d); break;
            case BuiltinId::LOG_F:   arg(0).d = std::log(arg(0).d); break;
            case BuiltinId::FLOOR_F: arg(0).d = std::floor(arg(0).d); break;
            case BuiltinId::CEIL_F:  arg(0).d = std::ceil(arg(0).d); break;
            case BuiltinId::ROUND_F: arg(0).d = std::round(arg(0).d); break;
            case BuiltinId::TRIM_S: {
                const std::string& s = str_heap_[arg(0).id].val;
                size_t b = 0, e = s.size();
                while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
                while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
                pop_ret(VMVal::make_str(alloc_str(s.substr(b, e - b))));
                break;
            }
            case BuiltinId::VEC_NEW: {
                int64_t sz = arg(0).i;
                if (sz < 0) throw RuntimeError("Negative vec size");
                std::vector<VMVal> v(static_cast<size_t>(sz), arg(1));
                for (size_t i = 0; i < v.size(); ++i) retain(v[i]);
                pop_ret(VMVal::make_vec(alloc_ext(vec_heap_, free_vecs_, std::move(v))));
                break;
            }
            case BuiltinId::VEC_LIT: {
                std::vector<VMVal> v;
                v.reserve(argc);
                for (uint32_t i = 0; i < argc; ++i) v.push_back(arg(i));
                sp -= argc;
                stack_[sp++] = VMVal::make_vec(alloc_ext(vec_heap_, free_vecs_, std::move(v)));
                break;
            }
            case BuiltinId::VEC_PUSH: {
                VMVal vv = arg(0), val = arg(1);
                retain(val);
                vec_heap_[vv.id].val.push_back(val);
                pop_ret(VMVal::make_void());
                break;
            }
            case BuiltinId::VEC_POP: {
                auto& v = vec_heap_[arg(0).id].val;
                if (v.empty()) throw RuntimeError("vec_pop on empty Vec");
                VMVal res = v.back();
                v.pop_back();
                pop_ret(res);
                break;
            }
            case BuiltinId::VEC_GET: {
                const auto& v = vec_heap_[arg(0).id].val;
                int64_t idx = arg(1).i;
                if (idx < 0 || static_cast<size_t>(idx) >= v.size()) throw RuntimeError("Vec index out of bounds");
                VMVal res = v[static_cast<size_t>(idx)];
                retain(res);
                pop_ret(res);
                break;
            }
            case BuiltinId::VEC_SET: {
                auto& slot = vec_heap_[arg(0).id];
                int64_t idx = arg(1).i;
                if (idx < 0 || static_cast<size_t>(idx) >= slot.val.size()) throw RuntimeError("Vec index out of bounds");
                if (slot.rc == 1) ++cow_inplace_cnt_;
                retain(arg(2));
                release(slot.val[static_cast<size_t>(idx)]);
                slot.val[static_cast<size_t>(idx)] = arg(2);
                pop_ret(VMVal::make_void());
                break;
            }
            case BuiltinId::VEC_LEN: {
                int64_t len = static_cast<int64_t>(vec_heap_[arg(0).id].val.size());
                pop_ret(VMVal::make_int(len));
                break;
            }
            case BuiltinId::SLICE_OF:
            case BuiltinId::STRV_OF: {
                VMVal src = arg(0);
                int64_t s = arg(1).i, e = arg(2).i;
                size_t total = (src.tag == VTag::Str) ? str_heap_[src.id].val.size()
                               : (src.tag == VTag::IntArr ? arr_heap_[src.id].val.size() : vec_heap_[src.id].val.size());
                if (s < 0) s = 0;
                if (e < s) e = s;
                if (static_cast<size_t>(e) > total) e = static_cast<int64_t>(total);
                retain(src);
                uint32_t sid = alloc_ext(slice_heap_, free_slices_, src.id, src.tag, static_cast<size_t>(s), static_cast<size_t>(e - s));
                pop_ret(VMVal::make_slice(sid));
                break;
            }
            case BuiltinId::SLICE_GET: {
                const auto& sl = slice_heap_[arg(0).id];
                int64_t idx = arg(1).i;
                if (idx < 0 || static_cast<size_t>(idx) >= sl.len) throw RuntimeError("Slice index out of bounds");
                size_t real_i = sl.start + static_cast<size_t>(idx);
                VMVal res;
                if (sl.target_tag == VTag::IntArr) res = VMVal::make_int(arr_heap_[sl.target_id].val[real_i]);
                else if (sl.target_tag == VTag::Vec) { res = vec_heap_[sl.target_id].val[real_i]; retain(res); }
                else { res = VMVal::make_str(alloc_str(std::string(1, str_heap_[sl.target_id].val[real_i]))); }
                pop_ret(res);
                break;
            }
            case BuiltinId::STR_AT: {
                const std::string& s = str_heap_[arg(0).id].val;
                int64_t idx = arg(1).i;
                if (idx < 0 || static_cast<size_t>(idx) >= s.size()) throw RuntimeError("String index out of bounds");
                pop_ret(VMVal::make_str(alloc_str(std::string(1, s[static_cast<size_t>(idx)]))));
                break;
            }
            case BuiltinId::SLICE_LEN: {
                int64_t len = static_cast<int64_t>(slice_heap_[arg(0).id].len);
                pop_ret(VMVal::make_int(len));
                break;
            }
            case BuiltinId::OBJ_NEW: {
                std::vector<VMVal> fs;
                fs.reserve(argc);
                for (uint32_t i = 0; i < argc; ++i) fs.push_back(arg(i));
                sp -= argc;
                stack_[sp++] = VMVal::make_obj(alloc_ext(obj_heap_, free_objs_, std::move(fs)));
                break;
            }
            case BuiltinId::OBJ_GET: {
                const auto& fs = obj_heap_[arg(0).id].val;
                size_t idx = static_cast<size_t>(arg(1).i);
                VMVal res = fs.at(idx);
                retain(res);
                pop_ret(res);
                break;
            }
            case BuiltinId::OBJ_SET_COW: {
                VMVal ov = arg(0);
                size_t idx = static_cast<size_t>(arg(1).i);
                VMVal nv = arg(2);
                auto& slot = obj_heap_[ov.id];
                if (slot.rc == 1) {
                    ++cow_inplace_cnt_;
                    release(slot.val[idx]);
                    slot.val[idx] = nv;  // takes over the reference of the operand
                    pop_ret_keep(ov);
                } else {
                    ++cow_copy_cnt_;
                    std::vector<VMVal> copy = slot.val;
                    for (auto& el : copy) retain(el);
                    retain(nv);
                    release(copy[idx]);
                    copy[idx] = nv;
                    uint32_t nid = alloc_ext(obj_heap_, free_objs_, std::move(copy));
                    pop_ret(VMVal::make_obj(nid));
                }
                break;
            }
            case BuiltinId::SUM_NEW: {
                int32_t tag = static_cast<int32_t>(arg(argc - 1).i);
                std::vector<VMVal> pl;
                for (uint32_t i = 0; i + 1 < argc; ++i) pl.push_back(arg(i));
                sp -= argc;
                stack_[sp++] = VMVal::make_sum(alloc_ext(sum_heap_, free_sums_, tag, std::move(pl)));
                break;
            }
            case BuiltinId::SUM_TAG: {
                int64_t tag = sum_heap_[arg(0).id].tag;
                pop_ret(VMVal::make_int(tag));
                break;
            }
            case BuiltinId::SUM_FIELD: {
                VMVal res = sum_heap_[arg(0).id].val.at(static_cast<size_t>(arg(1).i));
                retain(res);
                pop_ret(res);
                break;
            }
            case BuiltinId::MAP_NEW: {
                sp++;
                stack_[sp - 1] = VMVal::make_map(alloc_ext(map_heap_, free_maps_, VMMap(VMLess{this})));
                break;
            }
            case BuiltinId::MAP_GET: {
                const auto& m = map_heap_[arg(0).id].val;
                auto it = m.find(arg(1));
                std::vector<VMVal> payload;
                if (it != m.end()) { retain(it->second); payload.push_back(it->second); }
                int32_t tag = payload.empty() ? 0 : 1;
                pop_ret(VMVal::make_sum(alloc_ext(sum_heap_, free_sums_, tag, std::move(payload))));
                break;
            }
            case BuiltinId::MAP_HAS: {
                bool found = map_heap_[arg(0).id].val.count(arg(1)) > 0;
                pop_ret(VMVal::make_bool(found));
                break;
            }
            case BuiltinId::MAP_DEL: {
                auto& m = map_heap_[arg(0).id].val;
                auto it = m.find(arg(1));
                bool found = (it != m.end());
                if (found) {
                    VMVal k = it->first, v = it->second;
                    m.erase(it);
                    release(k); release(v);
                }
                pop_ret(VMVal::make_bool(found));
                break;
            }
            case BuiltinId::MAP_PUT: {
                VMVal k = arg(1), v = arg(2);
                auto [it, inserted] = map_heap_[arg(0).id].val.try_emplace(k, v);
                retain(v);
                if (inserted) retain(k);
                else { VMVal old = it->second; it->second = v; release(old); }
                pop_ret(VMVal::make_void());
                break;
            }
            case BuiltinId::MAP_MADD: {
                VMVal k = arg(1), d = arg(2);
                auto [it, inserted] = map_heap_[arg(0).id].val.try_emplace(k, d);
                if (inserted) retain(k);
                else if (d.tag == VTag::Float) it->second.d += d.d;
                else it->second.i += d.i;
                pop_ret(VMVal::make_void());
                break;
            }
            case BuiltinId::MAP_LEN: {
                int64_t len = static_cast<int64_t>(map_heap_[arg(0).id].val.size());
                pop_ret(VMVal::make_int(len));
                break;
            }
            case BuiltinId::SET_NEW: {
                sp++;
                stack_[sp - 1] = VMVal::make_set(alloc_ext(set_heap_, free_sets_, VMSet(VMLess{this})));
                break;
            }
            case BuiltinId::SET_ADD: {
                if (set_heap_[arg(0).id].val.insert(arg(1)).second) retain(arg(1));
                pop_ret(VMVal::make_void());
                break;
            }
            case BuiltinId::SET_HAS: {
                bool found = set_heap_[arg(0).id].val.count(arg(1)) > 0;
                pop_ret(VMVal::make_bool(found));
                break;
            }
            case BuiltinId::SET_DEL: {
                auto& st = set_heap_[arg(0).id].val;
                auto it = st.find(arg(1));
                bool found = (it != st.end());
                if (found) { VMVal k = *it; st.erase(it); release(k); }
                pop_ret(VMVal::make_bool(found));
                break;
            }
            case BuiltinId::SET_LEN: {
                int64_t len = static_cast<int64_t>(set_heap_[arg(0).id].val.size());
                pop_ret(VMVal::make_int(len));
                break;
            }
            case BuiltinId::KEYS_VEC: {
                std::vector<VMVal> out;
                if (arg(0).tag == VTag::Map) {
                    const auto& m = map_heap_[arg(0).id].val;
                    out.reserve(m.size());
                    for (const auto& kv : m) out.push_back(kv.first);
                } else {
                    const auto& st = set_heap_[arg(0).id].val;
                    out.assign(st.begin(), st.end());
                }
                for (VMVal k : out) retain(k);
                pop_ret(VMVal::make_vec(alloc_ext(vec_heap_, free_vecs_, std::move(out))));
                break;
            }
            case BuiltinId::CMP_ANY: {
                int r = vmval_cmp(arg(0), arg(1));
                pop_ret(VMVal::make_int(r));
                break;
            }
            // Min-heap in a plain Vec: the smallest element is at index 0
            case BuiltinId::HEAP_PUSH: {
                auto& v = vec_heap_[arg(0).id].val;
                retain(arg(1));
                v.push_back(arg(1));
                std::push_heap(v.begin(), v.end(), [&](const VMVal& x, const VMVal& y) { return VMLess{this}(y, x); });
                pop_ret(VMVal::make_void());
                break;
            }
            case BuiltinId::HEAP_POP: {
                auto& v = vec_heap_[arg(0).id].val;
                if (v.empty()) throw RuntimeError("heap_pop on empty Vec");
                std::pop_heap(v.begin(), v.end(), [&](const VMVal& x, const VMVal& y) { return VMLess{this}(y, x); });
                VMVal res = v.back();
                v.pop_back();
                pop_ret(res);
                break;
            }
            case BuiltinId::SORT_BY_KEYS: {
                const auto& ks = vec_heap_[arg(1).id].val;
                std::vector<uint32_t> idx(ks.size());
                for (size_t i = 0; i < idx.size(); ++i) idx[i] = static_cast<uint32_t>(i);
                std::stable_sort(idx.begin(), idx.end(), [&](uint32_t x, uint32_t y) { return VMLess{this}(ks[x], ks[y]); });
                auto permute = [&](auto& a) {
                    auto src = a;
                    for (size_t i = 0; i < idx.size(); ++i) a[i] = src[idx[i]];
                };
                if (arg(0).tag == VTag::IntArr) permute(arr_heap_[arg(0).id].val);
                else permute(vec_heap_[arg(0).id].val);
                pop_ret(VMVal::make_void());
                break;
            }
            case BuiltinId::PARSE_INT: {
                int64_t n = 0;
                std::vector<VMVal> payload;
                if (parse_int_text(str_heap_[arg(0).id].val, n)) payload.push_back(VMVal::make_int(n));
                int32_t tag = payload.empty() ? 0 : 1;
                pop_ret(VMVal::make_sum(alloc_ext(sum_heap_, free_sums_, tag, std::move(payload))));
                break;
            }
            case BuiltinId::SCAN_LINES: {
                const std::string& s = str_heap_[arg(0).id].val;
                std::vector<VMVal> out;
                size_t start = 0;
                while (start <= s.size()) {
                    size_t pos = s.find('\n', start);
                    if (pos == std::string::npos) {
                        if (start < s.size()) {
                            std::string line = s.substr(start);
                            if (!line.empty() && line.back() == '\r') line.pop_back();
                            out.push_back(VMVal::make_str(alloc_str(std::move(line))));
                        }
                        break;
                    }
                    std::string line = s.substr(start, pos - start);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    out.push_back(VMVal::make_str(alloc_str(std::move(line))));
                    start = pos + 1;
                }
                pop_ret(VMVal::make_vec(alloc_ext(vec_heap_, free_vecs_, std::move(out))));
                break;
            }
            case BuiltinId::FIELDS_S:
            case BuiltinId::SPLIT_S: {
                const std::string& s = str_heap_[arg(0).id].val;
                const std::string& sep = str_heap_[arg(1).id].val;
                std::vector<VMVal> out;
                if (bid == BuiltinId::SPLIT_S && sep.empty()) throw RuntimeError("split: empty separator (use fields for whitespace)");
                if (sep.empty()) {
                    std::istringstream iss(s);
                    std::string tok;
                    while (iss >> tok) out.push_back(VMVal::make_str(alloc_str(std::move(tok))));
                } else {
                    size_t start = 0;
                    while (true) {
                        size_t pos = s.find(sep, start);
                        if (pos == std::string::npos) { out.push_back(VMVal::make_str(alloc_str(s.substr(start)))); break; }
                        out.push_back(VMVal::make_str(alloc_str(s.substr(start, pos - start))));
                        start = pos + sep.size();
                    }
                }
                pop_ret(VMVal::make_vec(alloc_ext(vec_heap_, free_vecs_, std::move(out))));
                break;
            }
            case BuiltinId::JOIN_S: {
                const auto& vs = vec_heap_[arg(0).id].val;
                const std::string& sep = str_heap_[arg(1).id].val;
                std::string out;
                for (size_t i = 0; i < vs.size(); ++i) {
                    if (i > 0) out += sep;
                    out += str_heap_[vs[i].id].val;
                }
                pop_ret(VMVal::make_str(alloc_str(std::move(out))));
                break;
            }
            case BuiltinId::RE_MATCH: {
                std::regex re(str_heap_[arg(0).id].val);
                bool ok = std::regex_search(str_heap_[arg(1).id].val, re);
                pop_ret(VMVal::make_bool(ok));
                break;
            }
            case BuiltinId::RE_FIND: {
                std::regex re(str_heap_[arg(0).id].val);
                std::smatch m;
                VMVal out;
                if (std::regex_search(str_heap_[arg(1).id].val, m, re)) {
                    VMVal sv = VMVal::make_str(alloc_str(m[0].str()));
                    out = VMVal::make_sum(alloc_ext(sum_heap_, free_sums_, 1, std::vector<VMVal>{sv}));
                } else {
                    out = VMVal::make_sum(alloc_ext(sum_heap_, free_sums_, 0, std::vector<VMVal>{}));
                }
                pop_ret(out);
                break;
            }
            case BuiltinId::RE_SUB: {
                std::regex re(str_heap_[arg(0).id].val);
                std::string res = std::regex_replace(str_heap_[arg(1).id].val, re, str_heap_[arg(2).id].val);
                pop_ret(VMVal::make_str(alloc_str(std::move(res))));
                break;
            }
            case BuiltinId::BYTES_NEW: {
                int64_t sz = arg(0).i;
                if (sz < 0) throw RuntimeError("Negative bytes size");
                pop_ret(VMVal::make_bytes(alloc_ext(bytes_heap_, free_bytes_, std::vector<uint8_t>(static_cast<size_t>(sz), 0))));
                break;
            }
            case BuiltinId::BYTES_LEN: {
                int64_t len = static_cast<int64_t>(bytes_heap_[arg(0).id].val.size());
                pop_ret(VMVal::make_int(len));
                break;
            }
            case BuiltinId::BYTES_GET: {
                const auto& bs = bytes_heap_[arg(0).id].val;
                int64_t idx = arg(1).i;
                if (idx < 0 || static_cast<size_t>(idx) >= bs.size()) throw RuntimeError("Bytes index out of bounds");
                pop_ret(VMVal::make_int(bs[static_cast<size_t>(idx)]));
                break;
            }
            case BuiltinId::BYTES_SET: {
                auto& bs = bytes_heap_[arg(0).id].val;
                int64_t idx = arg(1).i;
                if (idx < 0 || static_cast<size_t>(idx) >= bs.size()) throw RuntimeError("Bytes index out of bounds");
                bs[static_cast<size_t>(idx)] = static_cast<uint8_t>(arg(2).i);
                pop_ret(VMVal::make_void());
                break;
            }
            case BuiltinId::PACK_B: {
                const std::string& fmt = str_heap_[arg(0).id].val;
                uint64_t val = static_cast<uint64_t>(arg(1).i);
                bool big = (arg(2).i != 0);
                size_t n = pack_size(fmt);
                std::vector<uint8_t> out(n);
                for (size_t i = 0; i < n; ++i) {
                    size_t shift = big ? (n - 1 - i) * 8 : i * 8;
                    out[i] = static_cast<uint8_t>((val >> shift) & 0xFF);
                }
                pop_ret(VMVal::make_bytes(alloc_ext(bytes_heap_, free_bytes_, std::move(out))));
                break;
            }
            case BuiltinId::UNPACK_B: {
                const std::string& fmt = str_heap_[arg(0).id].val;
                const auto& bs = bytes_heap_[arg(1).id].val;
                bool big = (arg(2).i != 0);
                size_t n = pack_size(fmt);
                if (bs.size() < n) throw RuntimeError("unpack: insufficient bytes");
                uint64_t val = 0;
                for (size_t i = 0; i < n; ++i) {
                    size_t shift = big ? (n - 1 - i) * 8 : i * 8;
                    val |= static_cast<uint64_t>(bs[i]) << shift;
                }
                int64_t res = static_cast<int64_t>(val);
                if (fmt == "i8") res = static_cast<int8_t>(val);
                else if (fmt == "i16") res = static_cast<int16_t>(val);
                else if (fmt == "i32") res = static_cast<int32_t>(val);
                pop_ret(VMVal::make_int(res));
                break;
            }
            case BuiltinId::READ_TEXT: {
                std::ifstream ifs(str_heap_[arg(0).id].val);
                VMVal out;
                if (!ifs) {
                    VMVal ev = VMVal::make_str(alloc_str("Cannot open file"));
                    out = VMVal::make_sum(alloc_ext(sum_heap_, free_sums_, 0, std::vector<VMVal>{ev}));
                } else {
                    std::ostringstream ss; ss << ifs.rdbuf();
                    VMVal sv = VMVal::make_str(alloc_str(ss.str()));
                    out = VMVal::make_sum(alloc_ext(sum_heap_, free_sums_, 1, std::vector<VMVal>{sv}));
                }
                pop_ret(out);
                break;
            }
            case BuiltinId::WRITE_TEXT: {
                std::ofstream ofs(str_heap_[arg(0).id].val);
                VMVal out;
                if (!ofs) {
                    VMVal ev = VMVal::make_str(alloc_str("Cannot write file"));
                    out = VMVal::make_sum(alloc_ext(sum_heap_, free_sums_, 0, std::vector<VMVal>{ev}));
                } else {
                    ofs << str_heap_[arg(1).id].val;
                    out = VMVal::make_sum(alloc_ext(sum_heap_, free_sums_, 1, std::vector<VMVal>{VMVal::make_bool(true)}));
                }
                pop_ret(out);
                break;
            }
            case BuiltinId::READ_BYTES: {
                std::ifstream ifs(str_heap_[arg(0).id].val, std::ios::binary);
                VMVal out;
                if (!ifs) {
                    VMVal ev = VMVal::make_str(alloc_str("Cannot open binary file"));
                    out = VMVal::make_sum(alloc_ext(sum_heap_, free_sums_, 0, std::vector<VMVal>{ev}));
                } else {
                    std::vector<uint8_t> data((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                    VMVal bv = VMVal::make_bytes(alloc_ext(bytes_heap_, free_bytes_, std::move(data)));
                    out = VMVal::make_sum(alloc_ext(sum_heap_, free_sums_, 1, std::vector<VMVal>{bv}));
                }
                pop_ret(out);
                break;
            }
            case BuiltinId::WRITE_BYTES: {
                std::ofstream ofs(str_heap_[arg(0).id].val, std::ios::binary);
                VMVal out;
                if (!ofs) {
                    VMVal ev = VMVal::make_str(alloc_str("Cannot write binary file"));
                    out = VMVal::make_sum(alloc_ext(sum_heap_, free_sums_, 0, std::vector<VMVal>{ev}));
                } else {
                    const auto& d = bytes_heap_[arg(1).id].val;
                    ofs.write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
                    out = VMVal::make_sum(alloc_ext(sum_heap_, free_sums_, 1, std::vector<VMVal>{VMVal::make_bool(true)}));
                }
                pop_ret(out);
                break;
            }
            case BuiltinId::FILE_EXISTS: {
                std::ifstream ifs(str_heap_[arg(0).id].val);
                pop_ret(VMVal::make_bool(ifs.good()));
                break;
            }
            case BuiltinId::HASH_ANY: {
                uint64_t h = 14695981039346656037ULL;
                VMVal v = arg(0);
                if (v.tag == VTag::Str) {
                    for (unsigned char c : str_heap_[v.id].val) { h ^= c; h *= 1099511628211ULL; }
                } else if (v.tag == VTag::Bytes) {
                    for (uint8_t c : bytes_heap_[v.id].val) { h ^= c; h *= 1099511628211ULL; }
                } else {
                    uint64_t x = static_cast<uint64_t>(v.i);
                    for (int i = 0; i < 8; ++i) { h ^= (x & 0xFF); h *= 1099511628211ULL; x >>= 8; }
                }
                pop_ret(VMVal::make_int(static_cast<int64_t>(h)));
                break;
            }
            case BuiltinId::SORT_VEC: {
                VMVal v = arg(0);
                if (v.tag == VTag::IntArr) {
                    auto& a = arr_heap_[v.id].val;
                    std::sort(a.begin(), a.end());
                } else if (v.tag == VTag::Vec) {
                    auto& a = vec_heap_[v.id].val;
                    std::sort(a.begin(), a.end(), VMLess{this});
                }
                pop_ret(VMVal::make_void());
                break;
            }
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
                    stack_[sp - 2].i = wrapping_pow(a, b); --sp; break;
                }
                case OpCode::ABS_I: stack_[sp - 1].i = std::abs(stack_[sp - 1].i); break;
                case OpCode::MIN_I: if (stack_[sp - 1].i < stack_[sp - 2].i) stack_[sp - 2].i = stack_[sp - 1].i; --sp; break;
                case OpCode::MAX_I: if (stack_[sp - 1].i > stack_[sp - 2].i) stack_[sp - 2].i = stack_[sp - 1].i; --sp; break;
                case OpCode::BIT_AND: stack_[sp - 2].i &= stack_[sp - 1].i; --sp; break;
                case OpCode::BIT_OR:  stack_[sp - 2].i |= stack_[sp - 1].i; --sp; break;
                case OpCode::BIT_XOR: stack_[sp - 2].i ^= stack_[sp - 1].i; --sp; break;
                case OpCode::BIT_NOT: stack_[sp - 1].i = ~stack_[sp - 1].i; break;
                case OpCode::SHL:     stack_[sp - 2].i = static_cast<int64_t>(static_cast<uint64_t>(stack_[sp - 2].i) << shift_amount(stack_[sp - 1].i)); --sp; break;
                case OpCode::SHR:     stack_[sp - 2].i >>= shift_amount(stack_[sp - 1].i); --sp; break;
                case OpCode::WADD_I:  stack_[sp - 2].i = static_cast<int64_t>(static_cast<uint64_t>(stack_[sp - 2].i) + static_cast<uint64_t>(stack_[sp - 1].i)); --sp; break;
                case OpCode::WSUB_I:  stack_[sp - 2].i = static_cast<int64_t>(static_cast<uint64_t>(stack_[sp - 2].i) - static_cast<uint64_t>(stack_[sp - 1].i)); --sp; break;
                case OpCode::WMUL_I:  stack_[sp - 2].i = static_cast<int64_t>(static_cast<uint64_t>(stack_[sp - 2].i) * static_cast<uint64_t>(stack_[sp - 1].i)); --sp; break;
                case OpCode::DIVMOD_I: {
                    int64_t a = stack_[sp - 2].i, b = stack_[sp - 1].i;
                    if (b == 0) throw RuntimeError("Division by zero");
                    --sp;
                    stack_[sp - 1] = VMVal::make_obj(alloc_ext(obj_heap_, free_objs_, std::vector<VMVal>{VMVal::make_int(a / b), VMVal::make_int(a % b)}));
                    break;
                }
                case OpCode::POPCNT_I: {
                    uint64_t u = static_cast<uint64_t>(stack_[sp - 1].i);
                    int64_t c = 0; while (u) { c += static_cast<int64_t>(u & 1ULL); u >>= 1; }
                    stack_[sp - 1].i = c;
                    break;
                }
                case OpCode::CLZ_I: {
                    uint64_t u = static_cast<uint64_t>(stack_[sp - 1].i);
                    if (u == 0) { stack_[sp - 1].i = 64; }
                    else { int64_t c = 0; while ((u & (1ULL << 63)) == 0) { ++c; u <<= 1; } stack_[sp - 1].i = c; }
                    break;
                }
                case OpCode::WRAP_I: {
                    int64_t v = stack_[sp - 1].i;
                    if (ins.a == 1) v = static_cast<int8_t>(v);
                    else if (ins.a == 2) v = static_cast<int16_t>(v);
                    else if (ins.a == 3) v = static_cast<int32_t>(v);
                    else if (ins.a == 4) v = static_cast<uint8_t>(v);
                    else if (ins.a == 5) v = static_cast<uint16_t>(v);
                    else if (ins.a == 6) v = static_cast<uint32_t>(v);
                    stack_[sp - 1].i = v;
                    break;
                }
                case OpCode::WRAP_F: stack_[sp - 1].d = static_cast<double>(static_cast<float>(stack_[sp - 1].d)); break;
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
                case OpCode::EQ_ANY: {
                    bool r = vmval_eq(stack_[sp - 2], stack_[sp - 1]);
                    release(stack_[sp - 2]); release(stack_[sp - 1]); --sp;
                    stack_[sp - 1] = VMVal::make_bool(r);
                    break;
                }
                case OpCode::NEQ_ANY: {
                    bool r = !vmval_eq(stack_[sp - 2], stack_[sp - 1]);
                    release(stack_[sp - 2]); release(stack_[sp - 1]); --sp;
                    stack_[sp - 1] = VMVal::make_bool(r);
                    break;
                }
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
                    stack_[sp - 1] = VMVal::make_void();
                    break;
                }
                case OpCode::ARR_LEN: {
                    VMVal av = stack_[sp - 1];
                    int64_t len = static_cast<int64_t>(arr_heap_[av.id].val.size());
                    release(av);
                    stack_[sp - 1] = VMVal::make_int(len);
                    break;
                }
                case OpCode::BUILTIN: {
                    exec_builtin(static_cast<BuiltinId>(ins.a), ins.b, sp);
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
        // v0.7: extern (C ABI) functions have no VM implementation; fail fast with a clear message
        if (prog_.has("externs") && prog_.get("externs").is_object() && !prog_.get("externs").as_object().empty()) {
            std::string names;
            for (const auto& kv : prog_.get("externs").as_object()) {
                if (!names.empty()) names += ", ";
                names += kv.first;
            }
            throw std::runtime_error("extern (FFI) functions are AOT-only; use `tersel build` (externs: " + names + ")");
        }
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

    std::string call_fn_repr(const std::string& name, const std::vector<Val>& args, int depth = 0) {
        uint32_t id = fn_ids_.at(name);
        for (size_t i = 0; i < args.size(); ++i) stack_[i] = from_val(args[i]);
        VMVal ret = exec_func(funcs_[id], 0, depth);
        std::string out = vmval_repr(ret);
        release(ret);
        return out;
    }

    void print_mem_stats() const {
        std::cout << "[VM MEM] Str(alloc=" << alloc_str_cnt_ << ", free=" << free_str_cnt_
                  << ", peak_live=" << peak_strs_ << ", leaked=" << live_strs_ << ", pool_cap=" << str_heap_.size() << ") "
                  << "Arr(alloc=" << alloc_arr_cnt_ << ", free=" << free_arr_cnt_
                  << ", peak_live=" << peak_arrs_ << ", leaked=" << live_arrs_ << ", pool_cap=" << arr_heap_.size() << ") "
                  << "Ext(alloc=" << alloc_ext_cnt_ << ", free=" << free_ext_cnt_
                  << ", leaked=" << live_ext_ << ", cow_inplace=" << cow_inplace_cnt_ << ", cow_copy=" << cow_copy_cnt_ << ")\n";
    }

    bool run_props() {
        if (!prog_.has("props")) return true;
        bool all_ok = true;
        std::mt19937_64 rng(42);
        for (const auto& pr : prog_.get("props").as_array()) {
            const std::string& pname = pr.get("name").as_string();
            const auto& params = pr.get("params").as_array();
            CompileCtx ctx;
            ctx.func.name = "__prop_" + pname;
            ctx.func.num_params = static_cast<uint32_t>(params.size());
            std::vector<std::string> ptypes;
            for (const auto& p : params) {
                std::string pt = resolve_t(p.get("type").as_string());
                ptypes.push_back(pt);
                ctx.alloc_slot(p.get("name").as_string(), pt);
            }
            compile_expr(pr.get("body"), ctx);
            ctx.emit(OpCode::RETURN);
            bool ok = true;
            constexpr int CASES = 20;
            for (int c = 0; c < CASES; ++c) {
                for (size_t i = 0; i < ptypes.size(); ++i) {
                    const std::string& pt = ptypes[i];
                    if (is_int_type(pt)) {
                        int64_t v = static_cast<int64_t>(rng() % 2001) - 1000;
                        if (is_unsigned_int_type(pt) && v < 0) v = -v;
                        stack_[i] = VMVal::make_int(wrap_int_to_type(v, pt));
                    } else if (is_float_type(pt)) {
                        double d = static_cast<double>(static_cast<int64_t>(rng() % 2001) - 1000) / 10.0;
                        stack_[i] = VMVal::make_float(wrap_float_to_type(d, pt));
                    } else if (pt == "Bool") {
                        stack_[i] = VMVal::make_bool((rng() & 1) != 0);
                    } else if (pt == "Str") {
                        stack_[i] = VMVal::make_str(alloc_str("p" + std::to_string(rng() % 100)));
                    } else {
                        stack_[i] = VMVal::make_int(0);
                    }
                }
                VMVal res = exec_func(ctx.func, 0, 0);
                bool b = (res.tag == VTag::Bool && res.b);
                release(res);
                if (!b) { ok = false; break; }
            }
            std::cout << "[PROP] " << (ok ? "PASS" : "FAIL") << ": " << pname << " (" << CASES << " cases)\n";
            if (!ok) all_ok = false;
        }
        return all_ok;
    }

    bool run_tests() {
        bool all_ok = true;
        if (prog_.has("tests")) {
            for (const auto& tc : prog_.get("tests").as_array()) {
                const std::string& tname = tc.get("name").as_string();
                const std::string& fn = tc.get("call").as_string();
                uint32_t fn_id = fn_ids_.at(fn);
                std::vector<VMVal> args;
                if (tc.has("args")) {
                    for (const auto& a : tc.get("args").as_array()) args.push_back(eval_const_expr(a));
                }
                for (size_t i = 0; i < args.size(); ++i) stack_[i] = args[i];
                VMVal actual = exec_func(funcs_[fn_id], 0, 0);
                VMVal expected = eval_const_expr(tc.get("expect"));
                bool ok = vmval_eq(actual, expected, 1e-9);
                std::cout << "[TEST] " << (ok ? "PASS" : "FAIL") << ": " << tname
                          << " (actual=" << vmval_repr(actual) << ", expected=" << vmval_repr(expected) << ")\n";
                release(actual);
                release(expected);
                if (!ok) all_ok = false;
            }
        }
        if (!run_props()) all_ok = false;
        return all_ok;
    }
};

inline bool VMLess::operator()(const VMVal& a, const VMVal& b) const {
    return (a.tag == VTag::Int) ? a.i < b.i : vm->vmval_cmp(a, b) < 0;
}

} // namespace ailang
