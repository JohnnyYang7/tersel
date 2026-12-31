#!/usr/bin/env python3
"""Type-checker & VM/AOT value fuzzer for Tersel.

- Extracts built-in ops mechanically from cpp/typecheck.hpp and cpp/parser.hpp
  and reports any coverage diff against BUILTIN_SPECS.
- Probes every generated expression once with a sentinel return type (__Probe)
  to decide check pass/reject AND recover its exact inferred type.
- Adds edge values (negative, 0, i64 min/max, empty str/containers, OOB indices,
  Japanese UTF-8 str, nested Vec/Opt/Tuple) and 2-level composed expressions.
- Batches accepted expressions (default 60/module) to compare VM vs AOT printed
  values, bisecting any batch that fails to build or errors at runtime.

Standard library only. At most 4 concurrent worker processes.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import os
import random
import re
import subprocess
import sys
import tempfile
import time
from collections import Counter, defaultdict
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Set, Tuple

ROOT = Path(__file__).resolve().parent.parent
def default_tersel_bin() -> str:
    exe = ROOT / "tersel.exe"
    return str(exe if exe.is_file() else ROOT / "tersel")
DEFAULT_BIN = default_tersel_bin()
TIMEOUT_SEC = 10
AOT_BUILD_TIMEOUT_SEC = 30
MAX_WORKERS = 4
BATCH_SIZE = 60

# Base type values for single-argument type fuzzing.
TYPE_VALUES: Dict[str, str] = {
    "i64": "1",
    "i64_zero": "0",
    "i64_neg": "-7",
    "i64_max": "9223372036854775807",
    "i64_min": "-9223372036854775808",
    "f64": "1.5",
    "bool": "true",
    "str": '"ab"',
    "str_empty": '""',
    "str_jp": '"あいう"',
    "sbuf": "(sbuf)",
    "void": "(when false 0)",
    "IntArr": "(vec 2 1)",
    "IntArr_empty": "(vec 0 0)",
    "Vec": "(vec_lit i64 1 2)",
    "Vec_empty": "(vec_lit i64)",
    "VecStr": '(vec_lit str "a" "b")',
    "VecVec": "(vec_lit (Vec i64) (vec_lit i64 1 2) (vec_lit i64))",
    "Map": "(map_new str i64)",
    "Set": "(set_new i64)",
    "Opt": "(some 1)",
    "OptVecStr": '(some (vec_lit str "a"))',
    "Res": "(ok 1)",
    "Tuple": '(tup 1 "a")',
    "TupleVec": "(tup 1 (vec_lit i64 1 2))",
    "Slice": "(slice_of (vec_lit i64 1 2) 0 1)",
    "strv": '(strv "ab" 0 1)',
    "bytes": "(bytes_new 2)",
    "bytes_empty": "(bytes_new 0)",
    "struct": '(make S 1 "a")',
    "enum": "(E::A 1)",
    "u8": "(as u8 1)",
    "i32": "(as i32 1)",
    "f32": "(as f32 1.5)",
}

# Compact subset for --quick mode (<1 min).
QUICK_TYPE_VALUES: Dict[str, str] = {
    "i64": "1",
    "f64": "1.5",
    "bool": "true",
    "str": '"ab"',
    "void": "(when false 0)",
    "Vec": "(vec_lit i64 1 2)",
    "bytes": "(bytes_new 2)",
    "struct": '(make S 1 "a")',
}

NON_CALL_OPS: Set[str] = {
    "lit", "void_lit", "var", "let", "defer_scope", "seq", "call",
    "set", "cset", "do", "when", "cond", "for", "forr", "while",
    "if", "break", "continue", "match", "pipe", "call_t", "variant",
    "type", "struct", "enum", "fn", "test", "entry", "mod", "use",
    "pre", "post", "prop", "extern", "link", "eff", "lam",
    "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=",
}

# Void-returning mutating ops: when printing result, mutate a local variable and render it.
MUTATING_VOID_OPS: Set[str] = {
    "put", "vec_push", "heap_push", "map_put", "madd", "set_add",
    "sort", "sort_by", "sb_push", "sb_fmt", "bytes_set",
}


@dataclass(frozen=True)
class BuiltinSpec:
    surface: str
    ast_op: str
    default_args: Tuple[str, ...]
    expr_slots: Tuple[int, ...]
    can_vary_arity: bool = True
    ret_hint: str = "Int"


BUILTIN_SPECS: List[BuiltinSpec] = [
    # Arithmetic / numeric
    BuiltinSpec("+", "add", ("1", "2"), (0, 1), ret_hint="Int"),
    BuiltinSpec("-", "sub", ("5", "2"), (0, 1), ret_hint="Int"),
    BuiltinSpec("*", "mul", ("2", "3"), (0, 1), ret_hint="Int"),
    BuiltinSpec("/", "div", ("6", "2"), (0, 1), ret_hint="Int"),
    BuiltinSpec("%", "mod", ("7", "3"), (0, 1), ret_hint="Int"),
    BuiltinSpec("+%", "wadd", ("1", "2"), (0, 1), ret_hint="Int"),
    BuiltinSpec("-%", "wsub", ("5", "2"), (0, 1), ret_hint="Int"),
    BuiltinSpec("*%", "wmul", ("2", "3"), (0, 1), ret_hint="Int"),
    BuiltinSpec("divmod", "divmod", ("7", "3"), (0, 1), ret_hint="Tuple"),
    BuiltinSpec("pow", "pow", ("2", "3"), (0, 1), ret_hint="Int"),
    BuiltinSpec("min", "min", ("2", "3"), (0, 1), ret_hint="Int"),
    BuiltinSpec("max", "max", ("2", "3"), (0, 1), ret_hint="Int"),
    BuiltinSpec("abs", "abs", ("-3",), (0,), ret_hint="Int"),
    BuiltinSpec("clamp", "clamp", ("5", "0", "10"), (0, 1, 2), ret_hint="Int"),
    # Bitwise
    BuiltinSpec("&", "bit_and", ("5", "3"), (0, 1), ret_hint="Int"),
    BuiltinSpec("|", "bit_or", ("5", "3"), (0, 1), ret_hint="Int"),
    BuiltinSpec("^", "bit_xor", ("5", "3"), (0, 1), ret_hint="Int"),
    BuiltinSpec("~", "bit_not", ("5",), (0,), ret_hint="Int"),
    BuiltinSpec("<<", "shl", ("1", "2"), (0, 1), ret_hint="Int"),
    BuiltinSpec(">>", "shr", ("8", "1"), (0, 1), ret_hint="Int"),
    BuiltinSpec("popcnt", "popcnt", ("7",), (0,), ret_hint="Int"),
    BuiltinSpec("clz", "clz", ("7",), (0,), ret_hint="Int"),
    # Float math & conversions
    BuiltinSpec("sqrt", "sqrt", ("4.0",), (0,), ret_hint="Float"),
    BuiltinSpec("sin", "sin", ("0.0",), (0,), ret_hint="Float"),
    BuiltinSpec("cos", "cos", ("0.0",), (0,), ret_hint="Float"),
    BuiltinSpec("tan", "tan", ("0.0",), (0,), ret_hint="Float"),
    BuiltinSpec("exp", "exp", ("0.0",), (0,), ret_hint="Float"),
    BuiltinSpec("log", "log", ("1.0",), (0,), ret_hint="Float"),
    BuiltinSpec("floor", "floor", ("1.5",), (0,), ret_hint="Float"),
    BuiltinSpec("ceil", "ceil", ("1.5",), (0,), ret_hint="Float"),
    BuiltinSpec("round", "round", ("1.5",), (0,), ret_hint="Float"),
    BuiltinSpec("to_float", "to_float", ("3",), (0,), ret_hint="Float"),
    BuiltinSpec("to_int", "to_int", ("3.5",), (0,), ret_hint="Int"),
    BuiltinSpec("as", "cast", ("i32", "1"), (1,), can_vary_arity=False, ret_hint="Int"),
    # Compare & logic
    BuiltinSpec("==", "eq", ("1", "1"), (0, 1), ret_hint="Bool"),
    BuiltinSpec("!=", "neq", ("1", "2"), (0, 1), ret_hint="Bool"),
    BuiltinSpec("<", "lt", ("1", "2"), (0, 1), ret_hint="Bool"),
    BuiltinSpec("<=", "lte", ("1", "2"), (0, 1), ret_hint="Bool"),
    BuiltinSpec(">", "gt", ("2", "1"), (0, 1), ret_hint="Bool"),
    BuiltinSpec(">=", "gte", ("2", "1"), (0, 1), ret_hint="Bool"),
    BuiltinSpec("and", "and", ("true", "false"), (0, 1), ret_hint="Bool"),
    BuiltinSpec("or", "or", ("true", "false"), (0, 1), ret_hint="Bool"),
    BuiltinSpec("not", "not", ("true",), (0,), ret_hint="Bool"),
    # Strings & sbuf
    BuiltinSpec("cat", "str_concat", ('"a"', '"b"'), (0, 1), ret_hint="Str"),
    BuiltinSpec("len", "len", ('"ab"',), (0,), ret_hint="Int"),
    BuiltinSpec("str_len", "str_len", ('"ab"',), (0,), ret_hint="Int"),
    BuiltinSpec("str_upper", "str_upper", ('"ab"',), (0,), ret_hint="Str"),
    BuiltinSpec("str_lower", "str_lower", ('"AB"',), (0,), ret_hint="Str"),
    BuiltinSpec("trim", "trim", ('" a "',), (0,), ret_hint="Str"),
    BuiltinSpec("slice", "str_slice", ('"abcd"', "0", "2"), (0, 1, 2), ret_hint="Str"),
    BuiltinSpec("str_contains", "str_contains", ('"abcd"', '"bc"'), (0, 1), ret_hint="Bool"),
    BuiltinSpec("str_replace", "str_replace", ('"abcd"', '"b"', '"x"'), (0, 1, 2), ret_hint="Str"),
    BuiltinSpec("int_to_str", "int_to_str", ("42",), (0,), ret_hint="Str"),
    BuiltinSpec("float_to_str", "float_to_str", ("1.5",), (0,), ret_hint="Str"),
    BuiltinSpec("parse_int", "parse_int", ('"42"',), (0,), ret_hint="Opt"),
    BuiltinSpec("sbuf", "sbuf", (), (), ret_hint="StrBuf"),
    BuiltinSpec("sb_push", "sb_push", ("(sbuf)", '"x"'), (0, 1), ret_hint="Void"),
    BuiltinSpec("sb_str", "sb_str", ("(sbuf)",), (0,), ret_hint="Str"),
    BuiltinSpec("sb_fmt", "sb_fmt", ("(sbuf)", '"{}"', "1"), (0, 2), ret_hint="Void"),
    BuiltinSpec("fmt", "fmt", ('"{}"', "1"), (1,), ret_hint="Str"),
    # Arrays, Vec, Heap, Slice, StrView
    BuiltinSpec("vec", "arr_new", ("2", "1"), (0, 1), ret_hint="IntArr"),
    BuiltinSpec("arr_len", "arr_len", ("(vec 2 1)",), (0,), ret_hint="Int"),
    BuiltinSpec("at", "arr_get", ("(vec_lit i64 1 2)", "0"), (0, 1), ret_hint="Int"),
    BuiltinSpec("put", "arr_set", ("(vec_lit i64 1 2)", "0", "9"), (0, 1, 2), ret_hint="Void"),
    BuiltinSpec("vec_new", "vec_new", ("i64", "2", "1"), (1, 2), can_vary_arity=False, ret_hint="Vec"),
    BuiltinSpec("vec_lit", "vec_lit", ("i64", "1", "2"), (1, 2), can_vary_arity=False, ret_hint="Vec"),
    BuiltinSpec("arr_fixed", "arr_fixed", ("i64", "1", "2"), (1, 2), can_vary_arity=False, ret_hint="Arr"),
    BuiltinSpec("vec_push", "vec_push", ("(vec_lit i64 1)", "2"), (0, 1), ret_hint="Void"),
    BuiltinSpec("vec_pop", "vec_pop", ("(vec_lit i64 1)",), (0,), ret_hint="Int"),
    BuiltinSpec("heap_push", "heap_push", ("(vec_lit i64 1)", "2"), (0, 1), ret_hint="Void"),
    BuiltinSpec("heap_pop", "heap_pop", ("(vec_lit i64 1)",), (0,), ret_hint="Int"),
    BuiltinSpec("slice_of", "slice_of", ("(vec_lit i64 1 2)", "0", "1"), (0, 1, 2), ret_hint="Slice"),
    BuiltinSpec("strv", "strv", ('"abcd"', "0", "2"), (0, 1, 2), ret_hint="StrView"),
    # Struct, Tuple, Opt, Res, Try
    BuiltinSpec("make", "struct_new", ("S", "1", '"a"'), (1, 2), can_vary_arity=False, ret_hint="S"),
    BuiltinSpec(".", "field_get", ('(make S 1 "a")', "x"), (0,), can_vary_arity=False, ret_hint="Int"),
    BuiltinSpec("with", "field_set", ('(make S 1 "a")', "x", "2"), (0, 2), can_vary_arity=False, ret_hint="S"),
    BuiltinSpec("tup", "tup_new", ("1", '"a"'), (0, 1), ret_hint="Tuple"),
    BuiltinSpec("tup_get", "tup_get", ('(tup 1 "a")', "0"), (0,), can_vary_arity=False, ret_hint="Int"),
    BuiltinSpec("some", "opt_some", ("1",), (0,), ret_hint="Opt"),
    BuiltinSpec("none", "opt_none", ("i64",), (), can_vary_arity=False, ret_hint="Opt"),
    BuiltinSpec("ok", "res_ok", ("1",), (0,), ret_hint="Res"),
    BuiltinSpec("err", "res_err", ('"e"',), (0,), ret_hint="Res"),
    BuiltinSpec("?", "try_unwrap", ("(some 1)",), (0,), ret_hint="Int"),
    # Map & Set
    BuiltinSpec("map_new", "map_new", ("str", "i64"), (), can_vary_arity=False, ret_hint="Map"),
    BuiltinSpec("map_get", "map_get", ("(map_new str i64)", '"k"'), (0, 1), ret_hint="Opt"),
    BuiltinSpec("map_has", "map_has", ("(map_new str i64)", '"k"'), (0, 1), ret_hint="Bool"),
    BuiltinSpec("map_del", "map_del", ("(map_new str i64)", '"k"'), (0, 1), ret_hint="Bool"),
    BuiltinSpec("map_put", "map_put", ("(map_new str i64)", '"k"', "1"), (0, 1, 2), ret_hint="Void"),
    BuiltinSpec("madd", "madd", ("(map_new str i64)", '"k"', "1"), (0, 1, 2), ret_hint="Void"),
    BuiltinSpec("set_new", "set_new", ("i64",), (), can_vary_arity=False, ret_hint="Set"),
    BuiltinSpec("set_add", "set_add", ("(set_new i64)", "1"), (0, 1), ret_hint="Void"),
    BuiltinSpec("set_has", "set_has", ("(set_new i64)", "1"), (0, 1), ret_hint="Bool"),
    BuiltinSpec("set_del", "set_del", ("(set_new i64)", "1"), (0, 1), ret_hint="Bool"),
    BuiltinSpec("keys", "keys", ("(map_new str i64)",), (0,), ret_hint="Vec"),
    # Text, regex, bytes, fs, hash, sort, print
    BuiltinSpec("scan_lines", "scan_lines", ('"a\\nb"',), (0,), ret_hint="Vec"),
    BuiltinSpec("fields", "fields", ('"a b"', '""'), (0, 1), ret_hint="Vec"),
    BuiltinSpec("split", "split", ('"a,b"', '","'), (0, 1), ret_hint="Vec"),
    BuiltinSpec("join", "join", ('(vec_lit str "a" "b")', '","'), (0, 1), ret_hint="Str"),
    BuiltinSpec("re_match", "re_match", ('"abc"', '"a.*"'), (0, 1), ret_hint="Bool"),
    BuiltinSpec("re_find", "re_find", ('"abc"', '"b"'), (0, 1), ret_hint="Opt"),
    BuiltinSpec("re_sub", "re_sub", ('"abc"', '"b"', '"x"'), (0, 1, 2), ret_hint="Str"),
    BuiltinSpec("bytes_new", "bytes_new", ("4",), (0,), ret_hint="Bytes"),
    BuiltinSpec("bytes_len", "bytes_len", ("(bytes_new 4)",), (0,), ret_hint="Int"),
    BuiltinSpec("bytes_get", "bytes_get", ("(bytes_new 4)", "0"), (0, 1), ret_hint="Int"),
    BuiltinSpec("bytes_set", "bytes_set", ("(bytes_new 4)", "0", "1"), (0, 1, 2), ret_hint="Void"),
    BuiltinSpec("pack", "pack", ('"u32"', "42", "0"), (0, 1, 2), ret_hint="Bytes"),
    BuiltinSpec("unpack", "unpack", ('"u32"', "(bytes_new 4)", "0"), (0, 1, 2), ret_hint="Int"),
    BuiltinSpec("read_text", "read_text", ('"__nonexistent_dir__/x"',), (0,), ret_hint="Res"),
    BuiltinSpec("read_bytes", "read_bytes", ('"__nonexistent_dir__/x"',), (0,), ret_hint="Res"),
    BuiltinSpec("file_exists", "file_exists", ('"__nonexistent_dir__/x"',), (0,), ret_hint="Bool"),
    BuiltinSpec("write_text", "write_text", ('"__nonexistent_dir__/x"', '"hi"'), (0, 1), ret_hint="Res"),
    BuiltinSpec("write_bytes", "write_bytes", ('"__nonexistent_dir__/x"', "(bytes_new 1)"), (0, 1), ret_hint="Res"),
    BuiltinSpec("hash", "hash", ('"abc"',), (0,), ret_hint="Int"),
    BuiltinSpec("sort", "sort", ("(vec_lit i64 2 1)",), (0,), ret_hint="Void"),
    BuiltinSpec("sort_by", "sort_by", ("(vec_lit i64 2 1)", "(lam (x) x)"), (0,), can_vary_arity=False, ret_hint="Void"),
    BuiltinSpec("print", "print", ('"ok"',), (0,), ret_hint="Bool"),
]



@dataclass
class Case:
    builtin: str
    label: str
    expr: str
    source: str = "single"  # single | oob | composed
    # Optional void mutation info: (target_expr, call_template_with_{target})
    void_mut: Optional[Tuple[str, str]] = None


@dataclass
class ProbeResult:
    case: Case
    status: str  # rejected | accepted | bug_crash | bug_timeout
    ret_type: str = ""
    detail: str = ""


@dataclass
class ValueMismatch:
    kind: str  # value_mismatch | err_vs_ok | aot_build_err | bug_crash | bug_timeout | both_runtime_err
    case: Case
    ret_type: str
    vm_out: str
    aot_out: str
    detail: str = ""


# --- Header extraction ---

def extract_ops_from_headers() -> Tuple[Set[str], Set[str], Dict[str, str]]:
    tc = (ROOT / "cpp" / "typecheck.hpp").read_text(encoding="utf-8")
    ps = (ROOT / "cpp" / "parser.hpp").read_text(encoding="utf-8")
    tc_ops = set(re.findall(r'\bop\s*==\s*"([^"]+)"', tc))
    ps_ops = set(re.findall(r'\bop\s*==\s*"([^"]+)"', ps))
    for set_name in ("bin_ops", "un_ops", "cset_ops"):
        sm = re.search(rf'const\s+std::set<std::string>\s+{set_name}\s*=\s*\{{([^}}]+)\}}', ps, re.S)
        if sm:
            ps_ops.update(re.findall(r'"([^"]+)"', sm.group(1)))
    aliases: Dict[str, str] = {}
    am = re.search(r'static std::string map_op_alias\(.*?\n    \}', ps, re.S)
    if am:
        for k, v in re.findall(r'if\s*\(s\s*==\s*"([^"]+)"\)\s*return\s*"([^"]+)"', am.group(0)):
            aliases[k] = v
    return tc_ops, ps_ops, aliases


# --- Type parsing & rendering expression builder ---

def split_top_level(s: str) -> List[str]:
    parts: List[str] = []
    depth = 0
    cur: List[str] = []
    for ch in s.strip():
        if ch == "(":
            depth += 1
            cur.append(ch)
        elif ch == ")":
            depth -= 1
            cur.append(ch)
        elif ch.isspace() and depth == 0:
            if cur:
                parts.append("".join(cur))
                cur = []
        else:
            cur.append(ch)
    if cur:
        parts.append("".join(cur))
    return parts


def parse_type(t: str) -> Tuple[str, List[str]]:
    t = t.strip()
    if t.startswith("(") and t.endswith(")"):
        parts = split_top_level(t[1:-1])
        if parts:
            return parts[0], parts[1:]
    return t, []


def render_expr(var_name: str, t: str, depth: int = 0) -> str:
    """Build a pure Tersel expression returning Str representing `var_name` of type `t`."""
    if depth > 3:
        return '"<deep>"'
    head, args = parse_type(t)
    if head in ("Int", "i64", "i32", "i16", "i8", "u64", "u32", "u16", "u8"):
        return f"(int_to_str (as i64 {var_name}))"
    if head in ("Float", "f64", "f32"):
        return f"(float_to_str (as f64 {var_name}))"
    if head == "Bool":
        return f'(if {var_name} "true" "false")'
    if head == "Str":
        return var_name
    if head == "StrBuf":
        return f"(sb_str {var_name})"
    if head == "StrView":
        return f'(fmt "strv:len={{}}" (len {var_name}))'
    if head == "Bytes":
        return (
            f'(if (> (len {var_name}) 0) '
            f'(fmt "bytes:{{}}:{{}}" (len {var_name}) (as i64 (bytes_get {var_name} 0))) '
            f'"bytes:0")'
        )
    if head == "IntArr":
        return (
            f'(if (> (len {var_name}) 0) '
            f'(fmt "iarr:{{}}:{{}}" (len {var_name}) (at {var_name} 0)) '
            f'"iarr:0")'
        )
    if head in ("Vec", "Arr", "Slice") and len(args) >= 1:
        elem_t = args[0]
        lv = f"__re_{depth}"
        elem_str = render_expr(lv, elem_t, depth + 1)
        return (
            f'(if (> (len {var_name}) 0) '
            f'(let {lv} (at {var_name} 0) (cat (fmt "{head.lower()}:{{}}:" (len {var_name})) {elem_str})) '
            f'"{head.lower()}:0")'
        )
    if head in ("Map", "Set") and len(args) >= 1:
        kv = f"__rk_{depth}"
        ks = f"__rks_{depth}"
        k_str = render_expr(kv, args[0], depth + 1)
        return (
            f'(let {ks} (keys {var_name}) '
            f'(if (> (len {ks}) 0) '
            f'(let {kv} (at {ks} 0) (cat (fmt "{head.lower()}:{{}}:" (len {ks})) {k_str})) '
            f'"{head.lower()}:0"))'
        )
    if head == "Opt" and len(args) == 1:
        ov = f"__ro_{depth}"
        inner = render_expr(ov, args[0], depth + 1)
        return f'(match {var_name} ((some {ov}) (cat "some:" {inner})) (none "none"))'
    if head == "Res" and len(args) == 2:
        rv = f"__rr_{depth}"
        ev = f"__re2_{depth}"
        ok_s = render_expr(rv, args[0], depth + 1)
        err_s = render_expr(ev, args[1], depth + 1)
        return f'(match {var_name} ((ok {rv}) (cat "ok:" {ok_s})) ((err {ev}) (cat "err:" {err_s})))'
    if head == "Tuple" and args:
        pieces = []
        for idx, at in enumerate(args):
            tv = f"__rt_{depth}_{idx}"
            pieces.append(f"(let {tv} (tup_get {var_name} {idx}) {render_expr(tv, at, depth + 1)})")
        if len(pieces) == 1:
            return pieces[0]
        inner = ' "," '.join(pieces)
        return f'(cat "(" {inner} ")")'
    if head == "S":
        return f'(fmt "S({{}},{{}})" (. {var_name} x) (. {var_name} y))'
    if head == "E":
        return f'(match {var_name} ((E::A _ea) (cat "E::A:" (int_to_str _ea))) ((E::B) "E::B"))'
    if head == "Void":
        return '"void"'
    return f'"{head}"'


def normalize_printed(val: str) -> str:
    """Normalize minor formatting differences (float trailing zeros, quotes)."""
    s = val.strip()
    if s.startswith('"') and s.endswith('"') and len(s) >= 2:
        s = s[1:-1]
    # Normalize e.g. 1.500000 -> 1.5
    def _norm_float(m: re.Match[str]) -> str:
        num = m.group(0)
        if "." in num and "e" not in num.lower():
            num = num.rstrip("0").rstrip(".")
            if num == "-0":
                num = "0"
        return num
    s = re.sub(r"-?\d+\.\d+", _norm_float, s)
    return s


# --- Case generation ---

def generate_cases(quick: bool, compose_count: int, seed: int) -> List[Case]:
    rng = random.Random(seed)
    tvals = QUICK_TYPE_VALUES if quick else TYPE_VALUES
    cases: List[Case] = []
    seen_expr: Set[str] = set()

    def add_case(c: Case) -> None:
        if c.expr in seen_expr:
            return
        seen_expr.add(c.expr)
        cases.append(c)

    # 1. Single built-in type & arity matrix
    for spec in BUILTIN_SPECS:
        for slot in spec.expr_slots:
            for tname, tval in tvals.items():
                args = list(spec.default_args)
                args[slot] = tval
                call = f"({spec.surface}" + ("" if not args else " " + " ".join(args)) + ")"
                vm_mut: Optional[Tuple[str, str]] = None
                if spec.surface in MUTATING_VOID_OPS and slot != 0 and len(args) >= 1:
                    target = args[0]
                    mut_args = ["__t"] + args[1:]
                    vm_mut = (target, f"({spec.surface} " + " ".join(mut_args) + ")")
                elif spec.surface in MUTATING_VOID_OPS and slot == 0 and tname in ("Vec", "Map", "Set", "IntArr", "sbuf", "bytes"):
                    target = args[0]
                    mut_args = ["__t"] + args[1:]
                    vm_mut = (target, f"({spec.surface} " + " ".join(mut_args) + ")")
                add_case(Case(spec.surface, f"arg{slot}:{tname}", call, "single", vm_mut))

        if spec.can_vary_arity:
            if len(spec.default_args) >= 1:
                short_args = list(spec.default_args[:-1])
                add_case(Case(spec.surface, "arity_short", f"({spec.surface}" + ("" if not short_args else " " + " ".join(short_args)) + ")", "single"))
            add_case(Case(spec.surface, "arity_extra", f"({spec.surface} " + " ".join(list(spec.default_args) + ["1"]) + ")", "single"))

    # 2. Explicit out-of-bounds / edge cases
    oob_exprs = [
        ("at", "oob:str_hi", '(at "abc" 99)', None),
        ("at", "oob:str_neg", '(at "abc" -1)', None),
        ("at", "oob:str_empty", '(at "" 0)', None),
        ("at", "oob:str_jp", '(at "あいう" 0)', None),
        ("at", "oob:vec_hi", "(at (vec_lit i64 1 2) 99)", None),
        ("at", "oob:vec_neg", "(at (vec_lit i64 1 2) -1)", None),
        ("at", "oob:vec_empty", "(at (vec_lit i64) 0)", None),
        ("at", "oob:iarr_hi", "(at (vec 2 1) 5)", None),
        ("at", "oob:strv_hi", '(at (strv "abc" 0 2) 5)', None),
        ("at", "oob:bytes_hi", "(at (bytes_new 2) 5)", None),
        ("slice", "oob:str_rev", '(slice "abc" 2 1)', None),
        ("slice", "oob:str_hi", '(slice "abc" 0 99)', None),
        ("slice", "oob:str_neg", '(slice "abc" -1 2)', None),
        ("slice_of", "oob:vec_hi", "(slice_of (vec_lit i64 1 2) 0 99)", None),
        ("slice_of", "oob:vec_rev", "(slice_of (vec_lit i64 1 2) 2 1)", None),
        ("bytes_get", "oob:hi", "(bytes_get (bytes_new 2) 5)", None),
        ("bytes_get", "oob:neg", "(bytes_get (bytes_new 2) -1)", None),
        ("bytes_set", "oob:hi", "(bytes_set (bytes_new 2) 5 1)", ("(bytes_new 2)", "(bytes_set __t 5 1)")),
        ("put", "oob:vec_hi", "(put (vec_lit i64 1 2) 5 9)", ("(vec_lit i64 1 2)", "(put __t 5 9)")),
        ("vec_pop", "oob:empty", "(vec_pop (vec_lit i64))", None),
        ("heap_pop", "oob:empty", "(heap_pop (vec_lit i64))", None),
        ("/", "edge:div_zero", "(/ 1 0)", None),
        ("%", "edge:mod_zero", "(% 1 0)", None),
        ("divmod", "edge:divmod_zero", "(divmod 1 0)", None),
        ("divmod", "edge:neg", "(divmod -7 3)", None),
        ("+", "edge:i64_max_1", "(+ 9223372036854775807 1)", None),
        ("+%", "edge:wrap_max", "(+% 9223372036854775807 1)", None),
        ("-%", "edge:wrap_min", "(-% -9223372036854775808 1)", None),
        ("abs", "edge:i64_min", "(abs -9223372036854775808)", None),
        ("split", "edge:empty_delim", '(split "abc" "")', None),
        ("fields", "edge:jp", '(fields "あ い う" "")', None),
        ("parse_int", "edge:neg", '(parse_int "-42")', None),
        ("parse_int", "edge:overflow", '(parse_int "999999999999999999999")', None),
        ("parse_int", "edge:bad", '(parse_int "12a")', None),
        ("str_upper", "edge:empty", '(str_upper "")', None),
        ("trim", "edge:jp", '(trim "  あいう  ")', None),
        ("cat", "edge:empty_jp", '(cat "" "あ" "い")', None),
        ("sqrt", "edge:neg", "(sqrt -1.0)", None),
        ("to_int", "edge:neg", "(to_int -3.7)", None),
        ("vec_new", "edge:zero", "(vec_new i64 0 0)", None),
        ("vec_new", "edge:neg", "(vec_new i64 -1 0)", None),
        ("<<", "edge:neg_shift", "(<< 1 -1)", None),
        ("<<", "edge:big_shift", "(<< 1 64)", None),
    ]
    for bi, lab, ex, vm in oob_exprs:
        add_case(Case(bi, lab, ex, "oob", vm))

    # 3. Two-level composed expressions (seeded random)
    # Build pool of valid inner expressions grouped by approximate return hint
    inner_by_hint: Dict[str, List[str]] = defaultdict(list)
    all_inners: List[str] = []
    for sp in BUILTIN_SPECS:
        if sp.surface in ("read_text", "read_bytes", "write_text", "write_bytes", "print", "?"):
            continue
        call = f"({sp.surface}" + ("" if not sp.default_args else " " + " ".join(sp.default_args)) + ")"
        inner_by_hint[sp.ret_hint].append(call)
        all_inners.append(call)
    # Add edge literals into inner pools
    inner_by_hint["Int"].extend(["0", "-7", "9223372036854775807"])
    inner_by_hint["Str"].extend(['""', '"あいう"'])
    inner_by_hint["Vec"].extend(["(vec_lit i64)", "(vec_lit (Vec i64) (vec_lit i64 1))"])

    composable_outer = [
        sp for sp in BUILTIN_SPECS
        if sp.expr_slots and sp.surface not in ("read_text", "read_bytes", "write_text", "write_bytes", "print")
    ]
    attempts = 0
    made = 0
    while made < compose_count and attempts < compose_count * 6:
        attempts += 1
        outer = rng.choice(composable_outer)
        slot = rng.choice(outer.expr_slots)
        # 50% random inner (type fuzzing), 50% same-ish type bias (more accepted value checks)
        if rng.random() < 0.5:
            inner = rng.choice(all_inners)
        else:
            # pick hint matching typical arg
            hint = rng.choice(["Int", "Str", "Bool", "Float", "Vec", "Opt", "Tuple", "Map", "Set", "IntArr", "Bytes"])
            pool = inner_by_hint.get(hint) or all_inners
            inner = rng.choice(pool)
        args = list(outer.default_args)
        args[slot] = inner
        call = f"({outer.surface} " + " ".join(args) + ")"
        if call in seen_expr:
            continue
        add_case(Case(outer.surface, f"cmp2:arg{slot}", call, "composed"))
        made += 1

    return cases


# --- Module builders & runners ---

MOD_HEADER = (
    "(mod fz\n"
    "  (struct __Probe (z i64))\n"
    "  (struct S (x i64) (y str))\n"
    "  (enum E (A i64) (B))\n"
)


def is_crash_rc(rc: int) -> bool:
    return rc < 0 or rc >= 0x80000000 or rc not in (0, 1)


PROBE_TYPE_RE = re.compile(r"return type mismatch: expected __Probe, got (.+)$", re.M)


def probe_case(case: Case, bin_path: str, tmp_dir: str, idx: int) -> ProbeResult:

    code = (
        MOD_HEADER
        + "  (fn main () __Probe !(io fs mut)\n"
        + f"    {case.expr})\n"
        + "  (entry main))\n"
    )
    src = os.path.join(tmp_dir, f"p_{idx}.tsl")
    with open(src, "w", encoding="utf-8") as f:
        f.write(code)
    try:
        r = subprocess.run(
            [bin_path, "check", src],
            capture_output=True, text=True, encoding="utf-8", errors="replace",
            timeout=TIMEOUT_SEC, cwd=tmp_dir,
        )
    except subprocess.TimeoutExpired:
        return ProbeResult(case, "bug_timeout", detail=f"check timeout>{TIMEOUT_SEC}s")
    finally:
        try:
            os.remove(src)
        except OSError:
            pass

    out = (r.stdout + "\n" + r.stderr).strip()
    if is_crash_rc(r.returncode):
        return ProbeResult(case, "bug_crash", detail=f"check rc=0x{r.returncode & 0xFFFFFFFF:08X} {out[:160]}")

    m = PROBE_TYPE_RE.search(out)
    if m:
        return ProbeResult(case, "accepted", ret_type=m.group(1).strip())
    if r.returncode == 0:
        return ProbeResult(case, "accepted", ret_type="__Probe")
    return ProbeResult(case, "rejected", detail=out.splitlines()[-1][:160] if out else "")


def build_fn_body(pr: ProbeResult, fn_name: str) -> str:
    c = pr.case
    t = pr.ret_type
    if t == "Void" and c.void_mut:
        target, call_with_t = c.void_mut
        # Determine target type from container literal pattern simply by falling back to "void" if complex.
        return (
            f"  (fn {fn_name} () str !(io fs mut)\n"
            f"    (var __t {target})\n"
            f"    {call_with_t}\n"
            f"    (cat \"mut:\" (fmt \"{{}}\" (len __t))))\n"
        )
    if t == "Void":
        return (
            f"  (fn {fn_name} () str !(io fs mut)\n"
            f"    {c.expr}\n"
            f"    \"void\")\n"
        )
    r_expr = render_expr("__v", t)
    return (
        f"  (fn {fn_name} () str !(io fs mut)\n"
        f"    (val __v {c.expr})\n"
        f"    {r_expr})\n"
    )


def build_batch_module(items: List[ProbeResult], mode_void_safe: bool = True) -> str:
    lines = [MOD_HEADER]
    for i, pr in enumerate(items):
        lines.append(build_fn_body(pr, f"cf_{i}"))
    lines.append("  (fn main () i64 !(io fs mut)")
    for i in range(len(items)):
        lines.append(f'    (print (cat "{i}=" (cf_{i})))')
    lines.append("    0)")
    lines.append("  (entry main))")
    return "\n".join(lines) + "\n"


def extract_indexed_lines(stdout: str, prefix_strip: Tuple[str, ...]) -> Dict[int, str]:
    out: Dict[int, str] = {}
    for line in stdout.splitlines():
        if any(line.startswith(p) for p in prefix_strip):
            continue
        m = re.match(r"^(\d+)=(.*)$", line)
        if m:
            out[int(m.group(1))] = m.group(2)
    return out


def run_batch_vm(items: List[ProbeResult], bin_path: str, tmp_dir: str, tag: str) -> Tuple[int, str, str]:
    code = build_batch_module(items)
    work_dir = os.path.join(tmp_dir, f"wvm_{tag}")
    os.makedirs(work_dir, exist_ok=True)
    src = os.path.join(work_dir, f"bvm_{tag}.tsl")
    with open(src, "w", encoding="utf-8") as f:
        f.write(code)
    try:
        r = subprocess.run(
            [bin_path, "run", src],
            capture_output=True, text=True, encoding="utf-8", errors="replace",
            timeout=TIMEOUT_SEC * 2, cwd=work_dir,
        )
        return r.returncode, r.stdout, r.stderr
    except subprocess.TimeoutExpired:
        return -999, "", "timeout"
    finally:
        import shutil
        shutil.rmtree(work_dir, ignore_errors=True)


def run_batch_aot(items: List[ProbeResult], bin_path: str, tmp_dir: str, tag: str) -> Tuple[str, int, str, str]:
    """Returns (phase, rc, stdout, stderr) where phase in ('build', 'run', 'timeout')."""
    code = build_batch_module(items)
    work_dir = os.path.join(tmp_dir, f"waot_{tag}")
    os.makedirs(work_dir, exist_ok=True)
    src = os.path.join(work_dir, f"baot_{tag}.tsl")
    exe = os.path.join(work_dir, f"baot_{tag}.exe")
    with open(src, "w", encoding="utf-8") as f:
        f.write(code)
    try:
        b = subprocess.run(
            [bin_path, "build", src, exe],
            capture_output=True, text=True, encoding="utf-8", errors="replace",
            timeout=AOT_BUILD_TIMEOUT_SEC, cwd=work_dir,
        )
        if b.returncode != 0:
            return "build", b.returncode, b.stdout, b.stderr
        r = subprocess.run(
            [exe],
            capture_output=True, text=True, encoding="utf-8", errors="replace",
            timeout=TIMEOUT_SEC * 2, cwd=work_dir,
        )
        return "run", r.returncode, r.stdout, r.stderr
    except subprocess.TimeoutExpired:
        return "timeout", -999, "", "timeout"
    finally:
        import shutil
        shutil.rmtree(work_dir, ignore_errors=True)


def split_vm_ok_err(
    items: List[ProbeResult],
    bin_path: str,
    tmp_dir: str,
    tag: str,
    vm_ok_out: List[Tuple[ProbeResult, str]],
    vm_err_out: List[Tuple[ProbeResult, str, str]],
    mismatches: List[ValueMismatch],
    stats: Counter[str],
    depth: int = 0,
) -> None:
    """Fast VM-only pass: bisect batches until every item is classified as ok (with printed value) or runtime_err."""
    if not items:
        return
    vm_rc, vm_out, vm_err = run_batch_vm(items, bin_path, tmp_dir, f"v_{tag}_d{depth}")
    if vm_rc == 0:
        vm_map = extract_indexed_lines(vm_out, ("[CHECK]", "[TEST]", "[RUN]"))
        for i, pr in enumerate(items):
            vm_ok_out.append((pr, vm_map.get(i, "<missing>")))
            stats["vm_ok"] += 1
        return
    if len(items) == 1:
        pr = items[0]
        if vm_rc == -999:
            stats["vm_timeout"] += 1
            mismatches.append(ValueMismatch("bug_timeout", pr.case, pr.ret_type, "timeout", ""))
        elif is_crash_rc(vm_rc):
            stats["vm_crash"] += 1
            mismatches.append(ValueMismatch("bug_crash", pr.case, pr.ret_type, f"rc=0x{vm_rc & 0xFFFFFFFF:08X}", ""))
        else:
            stats["vm_runtime_err"] += 1
            vm_err_out.append((pr, vm_out, vm_err))
        return
    mid = len(items) // 2
    split_vm_ok_err(items[:mid], bin_path, tmp_dir, f"{tag}L", vm_ok_out, vm_err_out, mismatches, stats, depth + 1)
    split_vm_ok_err(items[mid:], bin_path, tmp_dir, f"{tag}R", vm_ok_out, vm_err_out, mismatches, stats, depth + 1)


def compare_aot_ok_batch(
    pairs: List[Tuple[ProbeResult, str]],
    bin_path: str,
    tmp_dir: str,
    tag: str,
    mismatches: List[ValueMismatch],
    stats: Counter[str],
    depth: int = 0,
) -> None:
    """Compile & run a batch of VM-passing expressions with AOT; bisect on build/runtime failure."""
    if not pairs:
        return
    items = [p[0] for p in pairs]
    phase, a_rc, a_out, a_err = run_batch_aot(items, bin_path, tmp_dir, f"a_{tag}_d{depth}")
    if phase == "run" and not is_crash_rc(a_rc) and a_rc == 0:
        ao_map = extract_indexed_lines(a_out, ("[CHECK]", "[TEST]", "[AOT RUN]"))
        for i, (pr, vv) in enumerate(pairs):
            av = ao_map.get(i, "<missing>")
            if normalize_printed(vv) == normalize_printed(av):
                stats["both_ok_match"] += 1
            else:
                stats["value_mismatch"] += 1
                mismatches.append(ValueMismatch("value_mismatch", pr.case, pr.ret_type, vv[:160], av[:160]))
        return
    if len(pairs) == 1:
        pr, vv = pairs[0]
        if phase == "build":
            stats["aot_build_err"] += 1
            mismatches.append(ValueMismatch("aot_build_err", pr.case, pr.ret_type, vv[:160], (a_out + a_err).strip()[:240]))
        elif phase == "timeout":
            stats["aot_timeout"] += 1
            mismatches.append(ValueMismatch("bug_timeout", pr.case, pr.ret_type, vv[:120], "aot timeout"))
        elif is_crash_rc(a_rc):
            stats["aot_crash"] += 1
            mismatches.append(ValueMismatch("bug_crash", pr.case, pr.ret_type, vv[:120], f"aot rc=0x{a_rc & 0xFFFFFFFF:08X}"))
        else:
            stats["err_vs_ok"] += 1
            mismatches.append(ValueMismatch("err_vs_ok", pr.case, pr.ret_type, f"ok:{vv[:120]}", (a_out + a_err).strip()[:160]))
        return
    mid = len(pairs) // 2
    compare_aot_ok_batch(pairs[:mid], bin_path, tmp_dir, f"{tag}L", mismatches, stats, depth + 1)
    compare_aot_ok_batch(pairs[mid:], bin_path, tmp_dir, f"{tag}R", mismatches, stats, depth + 1)


def check_aot_err_one(
    entry: Tuple[ProbeResult, str, str],
    bin_path: str,
    tmp_dir: str,
    tag: str,
) -> Tuple[Counter[str], List[ValueMismatch]]:
    pr, vm_out, vm_err = entry
    st: Counter[str] = Counter()
    mm: List[ValueMismatch] = []
    phase, a_rc, a_out, a_err = run_batch_aot([pr], bin_path, tmp_dir, f"ae_{tag}")
    if phase == "build":
        st["aot_build_err"] += 1
        mm.append(ValueMismatch("aot_build_err", pr.case, pr.ret_type, (vm_out + vm_err).strip()[:160], (a_out + a_err).strip()[:240]))
    elif phase == "timeout":
        st["aot_timeout"] += 1
        mm.append(ValueMismatch("bug_timeout", pr.case, pr.ret_type, (vm_out + vm_err).strip()[:120], "aot timeout"))
    elif is_crash_rc(a_rc):
        st["aot_crash"] += 1
        mm.append(ValueMismatch("bug_crash", pr.case, pr.ret_type, (vm_out + vm_err).strip()[:120], f"aot rc=0x{a_rc & 0xFFFFFFFF:08X}"))
    elif a_rc == 0:
        st["err_vs_ok"] += 1
        mm.append(ValueMismatch("err_vs_ok", pr.case, pr.ret_type, (vm_out + vm_err).strip()[:160], a_out.strip()[:160]))
    else:
        st["both_runtime_err"] += 1
        v_msg = (vm_out + vm_err).strip().splitlines()[-1][:100] if (vm_out + vm_err).strip() else ""
        a_msg = (a_out + a_err).strip().splitlines()[-1][:100] if (a_out + a_err).strip() else ""
        if v_msg != a_msg:
            mm.append(ValueMismatch("both_runtime_err", pr.case, pr.ret_type, v_msg, a_msg))
    return st, mm


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", default=os.environ.get("TERSEL_BIN", DEFAULT_BIN))
    ap.add_argument("--quick", action="store_true", help="Fast mode (<1 min, no AOT, smaller matrix)")
    ap.add_argument("--compose", type=int, default=None, help="2-level composed expr count (default 3000, 300 in --quick)")
    ap.add_argument("--batch-size", type=int, default=BATCH_SIZE)
    ap.add_argument("--seed", type=int, default=42)
    ap.add_argument("--workers", type=int, default=MAX_WORKERS)
    args = ap.parse_args()
    args.bin = os.path.abspath(args.bin)

    workers = max(1, min(MAX_WORKERS, args.workers))
    compose_count = args.compose if args.compose is not None else (200 if args.quick else 3000)
    do_aot = not args.quick

    if not os.path.isfile(args.bin):
        print(f"ERROR: TERSEL_BIN not found: {args.bin}", file=sys.stderr)
        return 1

    t0 = time.time()

    # 1. Header extraction coverage
    tc_ops, ps_ops, aliases = extract_ops_from_headers()
    spec_ast_ops = {s.ast_op for s in BUILTIN_SPECS}
    spec_surfaces = {s.surface for s in BUILTIN_SPECS}
    tc_uncovered = sorted(tc_ops - spec_ast_ops - NON_CALL_OPS)
    ps_uncovered = sorted(ps_ops - spec_ast_ops - spec_surfaces - NON_CALL_OPS)
    extra_in_spec = sorted(spec_ast_ops - tc_ops)

    print("=== Header Extraction Coverage ===")
    print(f"typecheck.hpp ops: {len(tc_ops)}, parser.hpp ops: {len(ps_ops)}, aliases: {len(aliases)}, BUILTIN_SPECS: {len(BUILTIN_SPECS)}")
    print(f"tc_ops uncovered: {tc_uncovered}")
    print(f"ps_ops uncovered: {ps_uncovered}")
    print(f"spec ast_op not in tc_ops: {extra_in_spec}")

    # 2. Generate cases
    cases = generate_cases(quick=args.quick, compose_count=compose_count, seed=args.seed)
    src_counts = Counter(c.source for c in cases)
    print(f"\nGenerated {len(cases)} unique cases ({dict(src_counts)}), quick={args.quick}, aot={do_aot}, workers={workers}", flush=True)
    print(f"Binary: {args.bin}", flush=True)

    with tempfile.TemporaryDirectory(prefix="tersel_fuzz_") as td:
        # 3. Probe phase
        t_probe = time.time()
        probe_results: List[ProbeResult] = []
        with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as ex:
            futs = [ex.submit(probe_case, c, args.bin, td, i) for i, c in enumerate(cases)]
            for fut in concurrent.futures.as_completed(futs):
                probe_results.append(fut.result())

        p_counts = Counter(r.status for r in probe_results)
        print(f"\n=== Probe Summary ({time.time() - t_probe:.1f}s) ===")
        print(dict(p_counts))

        probe_bugs = [r for r in probe_results if r.status in ("bug_crash", "bug_timeout")]
        for r in probe_bugs:
            print(f"- {r.status} | {r.case.builtin} ({r.case.label}): {r.detail} | expr={r.case.expr}")

        accepted = [r for r in probe_results if r.status == "accepted"]
        # Sort for deterministic batching
        accepted.sort(key=lambda r: (r.case.builtin, r.case.label, r.case.expr))

        # 4. Separate void-mut cases whose target isn't trivially typed from batch, or handle them safely.
        # Ensure void_mut target expression matches container type by testing `void_mut` only on single valid target.
        runnable: List[ProbeResult] = []
        for pr in accepted:
            if pr.ret_type == "Void" and pr.case.void_mut:
                # Validate only non-nested mutating call where target is known container.
                runnable.append(pr)
            else:
                runnable.append(pr)

        # 5. Fast VM-only split (ok vs runtime_err), then parallel AOT value check
        # Isolate fs-touching ops into size-1 batches so write_* never affects read_*/file_exists in the same work_dir.
        t_val = time.time()
        fs_ops = {"read_text", "read_bytes", "write_text", "write_bytes", "file_exists"}
        non_fs = [r for r in runnable if r.case.builtin not in fs_ops]
        fs_only = [r for r in runnable if r.case.builtin in fs_ops]
        batches = [non_fs[i : i + args.batch_size] for i in range(0, len(non_fs), args.batch_size)]
        batches.extend([[r] for r in fs_only])
        print(f"\nPhase 2a: VM-checking {len(runnable)} accepted exprs in {len(batches)} batches (size={args.batch_size}, fs isolated) ...", flush=True)

        all_mismatches: List[ValueMismatch] = []
        stats: Counter[str] = Counter()
        vm_ok_pairs: List[Tuple[ProbeResult, str]] = []
        vm_err_entries: List[Tuple[ProbeResult, str, str]] = []

        for bidx, batch in enumerate(batches):
            split_vm_ok_err(batch, args.bin, td, f"b{bidx}", vm_ok_pairs, vm_err_entries, all_mismatches, stats)

        print(f"Phase 2a done in {time.time() - t_val:.1f}s: vm_ok={len(vm_ok_pairs)}, vm_runtime_err={len(vm_err_entries)}", flush=True)

        if do_aot:
            t_aot = time.time()
            ok_batches = [vm_ok_pairs[i : i + args.batch_size] for i in range(0, len(vm_ok_pairs), args.batch_size)]
            print(f"Phase 2b: AOT value-checking {len(vm_ok_pairs)} ok exprs in {len(ok_batches)} batches + {len(vm_err_entries)} err exprs (workers={workers}) ...", flush=True)

            def _run_ok_batch(args_tuple: Tuple[int, List[Tuple[ProbeResult, str]]]) -> Tuple[Counter[str], List[ValueMismatch]]:
                bidx, pairs = args_tuple
                st: Counter[str] = Counter()
                mm: List[ValueMismatch] = []
                compare_aot_ok_batch(pairs, args.bin, td, f"ok{bidx}", mm, st)
                return st, mm

            with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as ex:
                ok_futs = [ex.submit(_run_ok_batch, (i, b)) for i, b in enumerate(ok_batches)]
                done_n = 0
                for fut in concurrent.futures.as_completed(ok_futs):
                    st, mm = fut.result()
                    stats.update(st)
                    all_mismatches.extend(mm)
                    done_n += 1
                    print(f"  [AOT ok batch {done_n}/{len(ok_batches)}] elapsed={time.time()-t_aot:.1f}s", flush=True)

            if vm_err_entries:
                with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as ex:
                    err_futs = [ex.submit(check_aot_err_one, e, args.bin, td, f"{i}") for i, e in enumerate(vm_err_entries)]
                    for fut in concurrent.futures.as_completed(err_futs):
                        st, mm = fut.result()
                        stats.update(st)
                        all_mismatches.extend(mm)

            print(f"Phase 2b done in {time.time() - t_aot:.1f}s", flush=True)

        print(f"\n=== Value Check Summary ({time.time() - t_val:.1f}s) ===")
        print(dict(stats))

        # Group mismatches by (kind, builtin)
        by_kind: Dict[Tuple[str, str], List[ValueMismatch]] = defaultdict(list)
        for mm in all_mismatches:
            by_kind[(mm.kind, mm.case.builtin)].append(mm)

        err_diffs = {k: v for k, v in by_kind.items() if k[0] == "both_runtime_err"}
        real_bugs = {k: v for k, v in by_kind.items() if k[0] != "both_runtime_err"}

        if real_bugs:
            print(f"\n=== Bugs / Mismatches ({sum(len(v) for v in real_bugs.values())} total, 1 minimal repro per (kind, builtin)) ===")
            for (kind, bi), items in sorted(real_bugs.items()):
                rep = items[0]
                print(f"- {kind} | {bi} | count={len(items)} | ret={rep.ret_type} | label={rep.case.label}")
                print(f"  expr: {rep.case.expr}")
                print(f"  VM : {rep.vm_out}")
                print(f"  AOT: {rep.aot_out}")
        else:
            print("\n=== Bugs / Mismatches ===\nNone found.")

        if err_diffs:
            print(f"\n=== Runtime Error Message Diffs (both errored, {sum(len(v) for v in err_diffs.values())} total) ===")
            for (_, bi), items in sorted(err_diffs.items()):
                rep = items[0]
                print(f"- {bi} (count={len(items)}): expr={rep.case.expr}")
                print(f"  VM : {rep.vm_out}")
                print(f"  AOT: {rep.aot_out}")

    print(f"\nTotal Elapsed: {time.time() - t0:.1f}s")
    if probe_bugs or real_bugs:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
