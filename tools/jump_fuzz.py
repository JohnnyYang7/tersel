#!/usr/bin/env python3
"""Jump-expression fuzzer for Tersel (VM vs AOT).

Tests (? e), (do (break) v), and (do (continue) v) across all value positions:
- arithmetic/comparison left & right, and/or left & right
- function & constructor args (some, ok, make, tup, vec_lit, enum)
- if/cond/when/while conditions, for start/end
- match target, arm, and guard
- fmt args, vec_push/map_put args, with target/value
- defer scopes
- 2-level nested combinations
- side-effect ordering via !(mut) log Vec visible to the caller after early exit

Usage:
    python3 tools/jump_fuzz.py --bin <path/to/tersel.exe> [--quick] [--workers 2]
"""

from __future__ import annotations

import argparse
import concurrent.futures
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
import time
from collections import Counter, defaultdict
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Tuple

DEFAULT_BIN = "./tersel"
MAX_WORKERS = 2
TIMEOUT_SEC = 5
AOT_BUILD_TIMEOUT_SEC = 45
BATCH_SIZE = 40

HEADER = """(mod jf
  (struct P (x i64) (y i64))
  (enum E (A i64) (B))
  (fn opt_v ((ok_flag bool) (log (Vec i64)) (tag i64)) (Opt i64) !(mut)
    (vec_push log tag)
    (if ok_flag (some 10) (none i64)))
  (fn res_v ((ok_flag bool) (log (Vec i64)) (tag i64)) (Res i64 str) !(mut)
    (vec_push log tag)
    (if ok_flag (ok 10) (err "boom")))
  (fn opt_b ((ok_flag bool) (log (Vec i64)) (tag i64)) (Opt bool) !(mut)
    (vec_push log tag)
    (if ok_flag (some true) (none bool)))
  (fn res_b ((ok_flag bool) (log (Vec i64)) (tag i64)) (Res bool str) !(mut)
    (vec_push log tag)
    (if ok_flag (ok true) (err "boom")))
  (fn opt_s ((ok_flag bool) (log (Vec i64)) (tag i64)) (Opt str) !(mut)
    (vec_push log tag)
    (if ok_flag (some "hi") (none str)))
  (fn res_s ((ok_flag bool) (log (Vec i64)) (tag i64)) (Res str str) !(mut)
    (vec_push log tag)
    (if ok_flag (ok "hi") (err "boom")))
  (fn opt_p ((ok_flag bool) (log (Vec i64)) (tag i64)) (Opt P) !(mut)
    (vec_push log tag)
    (if ok_flag (some (make P 3 4)) (none P)))
  (fn res_p ((ok_flag bool) (log (Vec i64)) (tag i64)) (Res P str) !(mut)
    (vec_push log tag)
    (if ok_flag (ok (make P 3 4)) (err "boom")))
  (fn bump ((log (Vec i64)) (tag i64) (v i64)) i64 !(mut)
    (vec_push log tag)
    v)
  (fn bump_b ((log (Vec i64)) (tag i64) (v bool)) bool !(mut)
    (vec_push log tag)
    v)
  (fn bump_s ((log (Vec i64)) (tag i64) (v str)) str !(mut)
    (vec_push log tag)
    v)
  (fn add2 ((a i64) (b i64)) i64 (+ a b))
  (fn fmt_vec ((v (Vec i64))) str
    (var parts (vec_lit str))
    (for i 0 (len v) (vec_push parts (int_to_str (at v i))))
    (cat "[" (cat (join parts ",") "]")))
"""


@dataclass(frozen=True)
class Case:
    id: str
    position: str
    jump_kind: str  # opt_pass | opt_exit | res_pass | res_exit | break | continue
    mode: str       # opt | res | loop_brk | loop_cont
    expr: str       # expression returning i64 (or void if is_void=True)
    has_defer: bool = False
    is_void: bool = False
    raw_fn: Optional[str] = None


@dataclass
class ProbeResult:
    case: Case
    status: str  # accepted | rejected | bug_crash | bug_timeout
    detail: str = ""


@dataclass
class Mismatch:
    kind: str  # aot_build_err | value_mismatch | err_vs_ok | vm_crash | aot_crash | timeout | both_runtime_err
    case: Case
    vm_out: str
    aot_out: str
    detail: str = ""


def is_crash_rc(rc: int) -> bool:
    if rc == -999:
        return False
    return rc < 0 or rc >= 0x80000000


def jump_i64(mode: str, ok_flag: str, tag: int) -> str:
    if mode == "opt":
        return f"(? (opt_v {ok_flag} log {tag}))"
    if mode == "res":
        return f"(? (res_v {ok_flag} log {tag}))"
    if mode == "loop_brk":
        return f"(do (vec_push log {tag}) (break) 10)"
    if mode == "loop_cont":
        return f"(do (vec_push log {tag}) (continue) 10)"
    raise ValueError(mode)


def jump_bool(mode: str, ok_flag: str, tag: int) -> str:
    if mode == "opt":
        return f"(? (opt_b {ok_flag} log {tag}))"
    if mode == "res":
        return f"(? (res_b {ok_flag} log {tag}))"
    if mode == "loop_brk":
        return f"(do (vec_push log {tag}) (break) true)"
    if mode == "loop_cont":
        return f"(do (vec_push log {tag}) (continue) true)"
    raise ValueError(mode)


def jump_str(mode: str, ok_flag: str, tag: int) -> str:
    if mode == "opt":
        return f"(? (opt_s {ok_flag} log {tag}))"
    if mode == "res":
        return f"(? (res_s {ok_flag} log {tag}))"
    if mode == "loop_brk":
        return f"(do (vec_push log {tag}) (break) \"hi\")"
    if mode == "loop_cont":
        return f"(do (vec_push log {tag}) (continue) \"hi\")"
    raise ValueError(mode)


def jump_p(mode: str, ok_flag: str, tag: int) -> str:
    if mode == "opt":
        return f"(? (opt_p {ok_flag} log {tag}))"
    if mode == "res":
        return f"(? (res_p {ok_flag} log {tag}))"
    if mode == "loop_brk":
        return f"(do (vec_push log {tag}) (break) (make P 3 4))"
    if mode == "loop_cont":
        return f"(do (vec_push log {tag}) (continue) (make P 3 4))"
    raise ValueError(mode)


def position_templates(mode: str, ok_flag: str) -> List[Tuple[str, str, bool]]:
    """Returns list of (position_name, expr_str, is_void)."""
    ji1 = jump_i64(mode, ok_flag, 1)
    ji2 = jump_i64(mode, ok_flag, 2)
    jb1 = jump_bool(mode, ok_flag, 1)
    js1 = jump_str(mode, ok_flag, 1)
    jp1 = jump_p(mode, ok_flag, 1)
    bi1 = "(bump log 11 5)"
    bi2 = "(bump log 12 7)"
    bb1 = "(bump_b log 11 true)"
    bb2 = "(bump_b log 12 false)"
    bs1 = '(bump_s log 11 "x")'

    return [
        # Arithmetic
        ("arith_add_l", f"(+ {ji1} {bi2})", False),
        ("arith_add_r", f"(+ {bi1} {ji2})", False),
        ("arith_add_both", f"(+ {ji1} {ji2})", False),
        ("arith_sub_l", f"(- {ji1} {bi2})", False),
        ("arith_sub_r", f"(- {bi1} {ji2})", False),
        ("arith_mul_r", f"(* {bi1} {ji2})", False),
        # Comparison
        ("cmp_eq_l", f"(if (== {ji1} {bi2}) 1 2)", False),
        ("cmp_eq_r", f"(if (== {bi1} {ji2}) 1 2)", False),
        ("cmp_lt_l", f"(if (< {ji1} {bi2}) 1 2)", False),
        ("cmp_lt_r", f"(if (< {bi1} {ji2}) 1 2)", False),
        ("cmp_ge_r", f"(if (>= {bi1} {ji2}) 1 2)", False),
        # Logical and/or
        ("and_l", f"(if (and {jb1} {bb2}) 1 2)", False),
        ("and_r", f"(if (and {bb1} {jb1}) 1 2)", False),
        ("or_l", f"(if (or {jb1} {bb1}) 1 2)", False),
        ("or_r", f"(if (or {bb2} {jb1}) 1 2)", False),
        # Function call args
        ("fn_arg1", f"(add2 {ji1} {bi2})", False),
        ("fn_arg2", f"(add2 {bi1} {ji2})", False),
        ("fn_both", f"(add2 {ji1} {ji2})", False),
        # Constructors
        ("ctor_some", f"(match (some (+ {ji1} {bi2})) ((some v) v) (none 0))", False),
        ("ctor_ok", f"(match (ok (+ {ji1} {bi2})) ((ok v) v) ((err _) 0))", False),
        ("ctor_make_f1", f"(. (make P {ji1} {bi2}) x)", False),
        ("ctor_make_f2", f"(. (make P {bi1} {ji2}) y)", False),
        ("ctor_tup_1", f"(tup_get (tup {ji1} {bi2}) 0)", False),
        ("ctor_tup_2", f"(tup_get (tup {bi1} {ji2}) 1)", False),
        ("ctor_veclit_1", f"(at (vec_lit i64 {ji1} {bi2}) 0)", False),
        ("ctor_veclit_2", f"(at (vec_lit i64 {bi1} {ji2}) 1)", False),
        ("ctor_enum", f"(match (E::A {ji1}) ((E::A v) v) ((E::B) 0))", False),
        # Control flow conditions
        ("if_cond", f"(if {jb1} {bi1} {bi2})", False),
        ("if_then", f"(if {bb1} {ji1} {bi2})", False),
        ("if_else", f"(if {bb2} {bi1} {ji2})", False),
        ("cond_c1", f"(cond ({jb1} {bi1}) (_ {bi2}))", False),
        ("cond_c2", f"(cond ({bb2} 1) ({jb1} {bi1}) (_ {bi2}))", False),
        ("cond_arm", f"(cond ({bb1} {ji1}) (_ {bi2}))", False),
        ("when_cond", f"(do (when {jb1} (vec_push log 99)) {bi2})", False),
        ("while_cond", f"(do (var k 0) (while (and (< k 1) (do (+= k 1) {jb1})) (vec_push log 99)) k)", False),
        # for start / end
        ("for_start", f"(do (var s 0) (for i {ji1} (+ {bi2} 6) (+= s i)) s)", False),
        ("for_end", f"(do (var s 0) (for i {bi1} {ji2} (+= s i)) s)", False),
        # match target / arm / guard
        ("match_target", f"(match {ji1} (10 100) (_ 200))", False),
        ("match_arm", f"(match (some {bi1}) ((some v) (+ v {ji2})) (none 0))", False),
        ("match_guard", f"(match (some {bi1}) ((some v) (when {jb1}) v) (_ 0))", False),
        # fmt args
        ("fmt_arg1", f'(len (fmt "{{}}-{{}}" {js1} {bs1}))', False),
        ("fmt_arg2", f'(len (fmt "{{}}-{{}}" {bs1} {ji2}))', False),
        # vec_push / map_put args
        ("vec_push_val", f"(do (var tmp (vec_lit i64 {bi1})) (vec_push tmp {ji2}) (len tmp))", False),
        ("map_put_val", f"(do (var m (map_new str i64)) (map_put m {bs1} {ji2}) (len (keys m)))", False),
        ("map_put_key", f"(do (var m (map_new str i64)) (map_put m {js1} {bi2}) (len (keys m)))", False),
        # with target / value
        ("with_target", f"(. (with {jp1} x {bi2}) x)", False),
        ("with_val", f"(. (with (make P {bi1} 2) x {ji2}) x)", False),
        # set (=) and += RHS
        ("set_rhs", f"(do (var x {bi1}) (= x {ji2}) x)", False),
        ("compound_add_rhs", f"(do (var x {bi1}) (+= x {ji2}) x)", False),
    ]


def generate_cases(quick: bool, seed: int) -> List[Case]:
    rng = random.Random(seed)
    cases: List[Case] = []

    if quick:
        modes = [
            ("opt", "opt_pass", "true"),
            ("opt", "opt_exit", "false"),
            ("res", "res_exit", "false"),
            ("loop_brk", "break", "false"),
            ("loop_cont", "continue", "false"),
        ]
    else:
        modes = [
            ("opt", "opt_pass", "true"),
            ("opt", "opt_exit", "false"),
            ("res", "res_pass", "true"),
            ("res", "res_exit", "false"),
            ("loop_brk", "break", "false"),
            ("loop_cont", "continue", "false"),
        ]

    idx = 0
    for mode, jkind, ok_flag in modes:
        tmpls = position_templates(mode, ok_flag)
        if quick:
            # Representative subset covering all categories
            keep = {
                "arith_add_l", "arith_add_r", "cmp_lt_r", "and_r", "or_r",
                "fn_arg2", "ctor_some", "ctor_ok", "ctor_make_f2", "ctor_tup_2",
                "ctor_veclit_2", "ctor_enum", "if_cond", "cond_c1", "when_cond",
                "while_cond", "for_end", "match_target", "match_arm", "match_guard",
                "fmt_arg2", "vec_push_val", "map_put_val", "with_target", "with_val",
            }
            tmpls = [t for t in tmpls if t[0] in keep]
        for pname, expr, is_void in tmpls:
            cases.append(Case(f"c{idx}", pname, jkind, mode, expr, has_defer=False, is_void=is_void))
            idx += 1

    # defer variants (verify defer runs on early exit / break / continue)
    defer_positions = ["arith_add_r", "ctor_some", "fn_arg2", "if_cond", "match_target", "vec_push_val", "with_val"]
    for mode, jkind, ok_flag in modes:
        if quick and jkind in ("opt_pass", "res_pass"):
            continue
        tmpls = dict((p, (e, v)) for p, e, v in position_templates(mode, ok_flag))
        for pname in defer_positions:
            e, v = tmpls[pname]
            cases.append(Case(f"c{idx}", f"defer+{pname}", jkind, mode, e, has_defer=True, is_void=v))
            idx += 1

    # 2-level nested combinations
    def build_nested(mode: str, ok_flag: str) -> List[Tuple[str, str]]:
        ji1 = jump_i64(mode, ok_flag, 1)
        ji2 = jump_i64(mode, ok_flag, 2)
        jb1 = jump_bool(mode, ok_flag, 1)
        jp1 = jump_p(mode, ok_flag, 1)
        return [
            ("nest_some_add", f"(match (some (+ {ji1} (bump log 12 3))) ((some v) v) (none 0))"),
            ("nest_ok_fn", f"(match (ok (add2 (bump log 11 2) {ji2})) ((ok v) v) ((err _) 0))"),
            ("nest_if_add_cmp", f"(if (< (+ (bump log 11 1) {ji2}) 20) (add2 {ji1} 5) 0)"),
            ("nest_tup_veclit", f"(tup_get (tup (at (vec_lit i64 (bump log 11 1) {ji2}) 1) {ji1}) 0)"),
            ("nest_make_with", f"(. (with (make P {ji1} (bump log 12 2)) y {ji2}) y)"),
            ("nest_fmt_add", f'(len (fmt "{{}}" (+ (bump log 11 1) {ji2})))'),
            ("nest_match_if", f"(match (if {jb1} (some {ji1}) (none i64)) ((some v) v) (none 0))"),
            ("nest_match_guard_add", f"(match (some (+ (bump log 11 1) {ji2})) ((some v) (when {jb1}) v) (_ 0))"),
            ("nest_and_cmp", f"(if (and (bump_b log 11 true) (< (bump log 12 1) {ji2})) 1 2)"),
            ("nest_for_match", f"(do (var s 0) (for i 0 (match {ji1} (10 3) (_ 1)) (+= s i)) s)"),
            ("nest_with_match", f"(. (with {jp1} x (match {ji2} (10 7) (_ 8))) x)"),
            ("nest_vec_push_tup", f"(do (var tv (vec_lit (Tuple i64 i64))) (vec_push tv (tup (bump log 11 1) {ji2})) (len tv))"),
        ]

    for mode, jkind, ok_flag in modes:
        nlist = build_nested(mode, ok_flag)
        if quick:
            nlist = rng.sample(nlist, min(6, len(nlist)))
        for pname, expr in nlist:
            cases.append(Case(f"c{idx}", pname, jkind, mode, expr, has_defer=False))
            idx += 1

    # --- v0.8.4 extended cases (defer nesting/shadowing, lambdas, 10k loops, defer-with-jump) ---
    extra_defs: List[Tuple[str, str, str, str]] = [
        # Nested defer scopes exited via break / continue / ?
        ("defer_nested_opt_exit", "opt_exit", "opt", """(fn {fn} ((log (Vec i64))) (Opt i64) !(mut)
    (defer (vec_push log 100))
    (var inner (do
      (defer (vec_push log 200))
      (when true
        (defer (vec_push log 300))
        (val v (? (opt_v false log 1)))
        (vec_push log v))
      42))
    (some inner))"""),
        ("defer_nested_res_exit", "res_exit", "res", """(fn {fn} ((log (Vec i64))) (Res i64 str) !(mut)
    (defer (vec_push log 100))
    (var inner (do
      (defer (vec_push log 200))
      (when true
        (defer (vec_push log 300))
        (val v (? (res_v false log 1)))
        (vec_push log v))
      42))
    (ok inner))"""),
        ("defer_nested_brk", "break", "loop_brk", """(fn {fn} ((log (Vec i64))) i64 !(mut)
    (defer (vec_push log 100))
    (var i 0)
    (while (< i 3)
      (+= i 1)
      (defer (vec_push log 200))
      (when true
        (defer (vec_push log 300))
        (vec_push log i)
        (break)))
    i)"""),
        ("defer_nested_cont", "continue", "loop_cont", """(fn {fn} ((log (Vec i64))) i64 !(mut)
    (defer (vec_push log 100))
    (var i 0)
    (while (< i 3)
      (+= i 1)
      (defer (vec_push log 200))
      (when (== i 2)
        (defer (vec_push log 300))
        (vec_push log 99)
        (continue))
      (vec_push log i))
    i)"""),
        # Defer after shadowing a variable with the same name
        ("defer_shadow_opt", "opt_exit", "opt", """(fn {fn} ((log (Vec i64))) (Opt i64) !(mut)
    (var x 10)
    (defer (vec_push log x))
    (do
      (var x 20)
      (defer (vec_push log x))
      (val v (? (opt_v false log 1)))
      (vec_push log v))
    (some x))"""),
        ("defer_shadow_res", "res_exit", "res", """(fn {fn} ((log (Vec i64))) (Res i64 str) !(mut)
    (var x 10)
    (defer (vec_push log x))
    (do
      (var x 20)
      (defer (vec_push log x))
      (val v (? (res_v false log 1)))
      (vec_push log v))
    (ok x))"""),
        ("defer_shadow_brk", "break", "loop_brk", """(fn {fn} ((log (Vec i64))) i64 !(mut)
    (var x 10)
    (defer (vec_push log x))
    (var i 0)
    (while (< i 2)
      (+= i 1)
      (var x 20)
      (defer (vec_push log x))
      (= x (+ x i))
      (break))
    x)"""),
        ("defer_shadow_cont", "continue", "loop_cont", """(fn {fn} ((log (Vec i64))) i64 !(mut)
    (var x 10)
    (defer (vec_push log x))
    (var i 0)
    (while (< i 2)
      (+= i 1)
      (var x 20)
      (defer (vec_push log x))
      (= x (+ x i))
      (when (== i 1) (continue))
      (vec_push log 77))
    x)"""),
        # ? inside sort_by key and |> lam
        ("sort_by_key_try_opt", "opt_exit", "opt", """(fn {fn} ((log (Vec i64))) (Opt i64) !(mut)
    (vec_push log 1)
    (var xs (vec_lit i64 3 1 2))
    (sort_by xs (lam (x) (+ x (? (if (> x 10) (some x) (none i64))))))
    (some (at xs 0)))"""),
        ("sort_by_key_try_res", "res_exit", "res", """(fn {fn} ((log (Vec i64))) (Res i64 str) !(mut)
    (vec_push log 1)
    (var xs (vec_lit i64 3 1 2))
    (sort_by xs (lam (x) (+ x (? (if (> x 10) (ok x) (err "boom"))))))
    (ok (at xs 0)))"""),
        ("pipe_lam_try_opt", "opt_exit", "opt", """(fn {fn} ((log (Vec i64))) (Opt i64) !(mut)
    (val xs (vec_lit i64 1 2 3))
    (val s (|> xs (map (lam (x) (+ x (? (opt_v false log x))))) (sum)))
    (some s))"""),
        ("pipe_lam_try_res", "res_exit", "res", """(fn {fn} ((log (Vec i64))) (Res i64 str) !(mut)
    (val xs (vec_lit i64 1 2 3))
    (val s (|> xs (map (lam (x) (+ x (? (res_v false log x))))) (sum)))
    (ok s))"""),
        # 10,000-iteration loops repeatedly exiting via jump exprs (leak check)
        ("loop_10k_opt_exit", "opt_exit", "opt", """(fn {fn} ((log (Vec i64))) (Opt i64) !(mut)
    (var i 0)
    (var s 0)
    (while (< i 10000)
      (+= i 1)
      (val r (match (do (val a (cat "x" (int_to_str i))) (val v (vec_lit i64 i)) (if (< i 0) (some (len v)) (none i64))) ((some n) n) (none 1)))
      (+= s r))
    (vec_push log s)
    (some s))"""),
        ("loop_10k_try_opt_fn", "opt_exit", "opt", """(fn {fn} ((log (Vec i64))) (Opt i64) !(mut)
    (var i 0)
    (var total 0)
    (while (< i 10000)
      (+= i 1)
      (val dummy (vec_lit i64 i))
      (val tmp (if (== (% i 2) 0)
        (match (opt_v true dummy 1) ((some v) v) (none 0))
        (match (opt_v false dummy 2) ((some v) v) (none 3))))
      (+= total tmp))
    (vec_push log total)
    (some total))"""),
        ("loop_10k_brk_expr", "break", "loop_brk", """(fn {fn} ((log (Vec i64))) i64 !(mut)
    (var outer 0)
    (var acc 0)
    (while (< outer 10000)
      (+= outer 1)
      (var j 0)
      (while (< j 2)
        (+= j 1)
        (defer (do (val _s (cat "d" (int_to_str outer))) (+= acc (len _s))))
        (val v (+ (len (cat "a" (int_to_str outer))) (do (break) 99)))
        (+= acc v)))
    (vec_push log outer)
    acc)"""),
        ("loop_10k_cont_expr", "continue", "loop_cont", """(fn {fn} ((log (Vec i64))) i64 !(mut)
    (var i 0)
    (var acc 0)
    (while (< i 10000)
      (+= i 1)
      (defer (do (val _s (cat "c" (int_to_str i))) (+= acc (len _s))))
      (val v (+ (len (cat "b" (int_to_str i))) (do (continue) 99)))
      (+= acc v))
    (vec_push log i)
    acc)"""),
        # defer containing jump (expected check reject)
        ("defer_body_try_opt", "opt_exit", "opt", """(fn {fn} ((log (Vec i64))) (Opt i64) !(mut)
    (defer (? (opt_v false log 1)))
    (some 1))"""),
        ("defer_body_brk", "break", "loop_brk", """(fn {fn} ((log (Vec i64))) i64 !(mut)
    (var i 0)
    (while (< i 2)
      (+= i 1)
      (defer (break)))
    i)"""),
        ("defer_body_cont", "continue", "loop_cont", """(fn {fn} ((log (Vec i64))) i64 !(mut)
    (var i 0)
    (while (< i 2)
      (+= i 1)
      (defer (continue)))
    i)"""),
    ]
    for pname, jkind, mode, tmpl in extra_defs:
        cases.append(Case(f"c{idx}", pname, jkind, mode, pname, raw_fn=tmpl))
        idx += 1

    return cases


def wrap_fn(c: Case, fn_name: str) -> str:
    if c.raw_fn is not None:
        return "  " + c.raw_fn.format(fn=fn_name) + "\n"
    defer_stmt = "    (defer (vec_push log 90))\n" if c.has_defer else ""
    if c.mode == "opt":
        return (
            f"  (fn {fn_name} ((log (Vec i64))) (Opt i64) !(mut)\n"
            f"{defer_stmt}"
            f"    (forr __z 1 1 1 (vec_push log 70))\n"  # a loop before the jump (v0.8.4 miscounted after forr)
            f"    (some {c.expr}))\n"
        )
    if c.mode == "res":
        return (
            f"  (fn {fn_name} ((log (Vec i64))) (Res i64 str) !(mut)\n"
            f"{defer_stmt}"
            f"    (forr __z 1 1 1 (vec_push log 70))\n"  # a loop before the jump (v0.8.4 miscounted after forr)
            f"    (ok {c.expr}))\n"
        )
    if c.mode in ("loop_brk", "loop_cont"):
        return (
            f"  (fn {fn_name} ((log (Vec i64))) i64 !(mut)\n"
            f"{defer_stmt}"
            f"    (var __i 0)\n"
            f"    (var __r 0)\n"
            f"    (while (< __i 2)\n"
            f"      (+= __i 1)\n"
            f"      (val __v {c.expr})\n"
            f"      (+= __r __v))\n"
            f"    (for __j 0 2\n"
            f"      (val __v {c.expr})\n"
            f"      (+= __r __v))\n"
            f"    (forr __k 2 1 -1\n"
            f"      (val __v {c.expr})\n"
            f"      (+= __r __v))\n"
            f"    __r)\n"
        )
    raise ValueError(c.mode)


def wrap_caller(c: Case, fn_name: str, call_name: str) -> str:
    if c.mode == "opt":
        return (
            f"  (fn {call_name} () str !(mut)\n"
            f"    (var log (vec_lit i64))\n"
            f"    (val res ({fn_name} log))\n"
            f'    (val rstr (match res ((some v) (cat "some:" (int_to_str v))) (none "none")))\n'
            f'    (fmt "{{}}|{{}}" rstr (fmt_vec log)))\n'
        )
    if c.mode == "res":
        return (
            f"  (fn {call_name} () str !(mut)\n"
            f"    (var log (vec_lit i64))\n"
            f"    (val res ({fn_name} log))\n"
            f'    (val rstr (match res ((ok v) (cat "ok:" (int_to_str v))) ((err e) (cat "err:" e))))\n'
            f'    (fmt "{{}}|{{}}" rstr (fmt_vec log)))\n'
        )
    return (
        f"  (fn {call_name} () str !(mut)\n"
        f"    (var log (vec_lit i64))\n"
        f"    (val v ({fn_name} log))\n"
        f'    (fmt "val:{{}}|{{}}" v (fmt_vec log)))\n'
    )


def build_module(cases: List[Case], with_main: bool = True) -> str:
    lines = [HEADER]
    for i, c in enumerate(cases):
        lines.append(wrap_fn(c, f"f_{i}"))
        if with_main:
            lines.append(wrap_caller(c, f"f_{i}", f"run_{i}"))
    if with_main:
        lines.append("  (fn main () i64 !(io mut)")
        for i in range(len(cases)):
            lines.append(f'    (print (cat "{i}=" (run_{i})))')
        lines.append("    0)")
        lines.append("  (entry main)")
    lines.append(")")
    return "\n".join(lines) + "\n"


def check_batch(cases: List[Case], bin_path: str, tmp_dir: str, tag: str) -> Tuple[int, str, str]:
    code = build_module(cases, with_main=False)
    src = os.path.join(tmp_dir, f"chk_{tag}.tsl")
    with open(src, "w", encoding="utf-8") as f:
        f.write(code)
    try:
        r = subprocess.run(
            [bin_path, "check", src],
            capture_output=True, text=True, encoding="utf-8", errors="replace",
            timeout=TIMEOUT_SEC,
        )
        return r.returncode, r.stdout, r.stderr
    except subprocess.TimeoutExpired:
        return -999, "", "timeout"


def filter_accepted(
    cases: List[Case],
    bin_path: str,
    tmp_dir: str,
    tag: str,
    accepted: List[Case],
    rejected: List[ProbeResult],
    bugs: List[ProbeResult],
    depth: int = 0,
) -> None:
    if not cases:
        return
    rc, out, err = check_batch(cases, bin_path, tmp_dir, f"{tag}_d{depth}")
    if rc == 0:
        accepted.extend(cases)
        return
    if rc == -999 and len(cases) == 1:
        bugs.append(ProbeResult(cases[0], "bug_timeout", "check timeout"))
        return
    if is_crash_rc(rc) and len(cases) == 1:
        bugs.append(ProbeResult(cases[0], "bug_crash", f"check rc=0x{rc & 0xFFFFFFFF:08X}"))
        return
    if len(cases) == 1:
        msg = (out + err).strip().splitlines()
        rejected.append(ProbeResult(cases[0], "rejected", msg[-1][:180] if msg else ""))
        return
    mid = len(cases) // 2
    filter_accepted(cases[:mid], bin_path, tmp_dir, f"{tag}L", accepted, rejected, bugs, depth + 1)
    filter_accepted(cases[mid:], bin_path, tmp_dir, f"{tag}R", accepted, rejected, bugs, depth + 1)


def extract_indexed(stdout: str) -> Dict[int, str]:
    out: Dict[int, str] = {}
    for line in stdout.splitlines():
        if line.startswith(("[CHECK]", "[TEST]", "[RUN]", "[AOT RUN]")):
            continue
        m = re.match(r"^(\d+)=(.*)$", line)
        if m:
            out[int(m.group(1))] = m.group(2)
    return out


def run_vm_batch(cases: List[Case], bin_path: str, tmp_dir: str, tag: str) -> Tuple[int, str, str]:
    code = build_module(cases, with_main=True)
    wdir = os.path.join(tmp_dir, f"vm_{tag}")
    os.makedirs(wdir, exist_ok=True)
    src = os.path.join(wdir, f"vm_{tag}.tsl")
    with open(src, "w", encoding="utf-8") as f:
        f.write(code)
    env = dict(os.environ)
    env["AILANG_MEM_STATS"] = "1"
    try:
        r = subprocess.run(
            [bin_path, "run", src],
            capture_output=True, text=True, encoding="utf-8", errors="replace",
            timeout=TIMEOUT_SEC * 2, cwd=wdir, env=env,
        )
        return r.returncode, r.stdout, r.stderr
    except subprocess.TimeoutExpired:
        return -999, "", "timeout"
    finally:
        shutil.rmtree(wdir, ignore_errors=True)


def check_mem_leaks(stdout: str, stderr: str) -> List[str]:
    text = stdout + "\n" + stderr
    leaks = re.findall(r"leaked=(\d+)", text)
    if not leaks:
        return []
    return [l for l in leaks if l != "0"]


def run_aot_batch(cases: List[Case], bin_path: str, tmp_dir: str, tag: str) -> Tuple[str, int, str, str]:
    code = build_module(cases, with_main=True)
    wdir = os.path.join(tmp_dir, f"aot_{tag}")
    os.makedirs(wdir, exist_ok=True)
    src = os.path.join(wdir, f"aot_{tag}.tsl")
    exe = os.path.join(wdir, f"aot_{tag}.exe")
    with open(src, "w", encoding="utf-8") as f:
        f.write(code)
    try:
        b = subprocess.run(
            [bin_path, "build", src, exe],
            capture_output=True, text=True, encoding="utf-8", errors="replace",
            timeout=AOT_BUILD_TIMEOUT_SEC, cwd=wdir,
        )
        if b.returncode != 0:
            return "build", b.returncode, b.stdout, b.stderr
        r = subprocess.run(
            [exe],
            capture_output=True, text=True, encoding="utf-8", errors="replace",
            timeout=TIMEOUT_SEC * 2, cwd=wdir,
        )
        return "run", r.returncode, r.stdout, r.stderr
    except subprocess.TimeoutExpired:
        return "timeout", -999, "", "timeout"
    finally:
        shutil.rmtree(wdir, ignore_errors=True)


def split_vm(
    cases: List[Case],
    bin_path: str,
    tmp_dir: str,
    tag: str,
    vm_ok: List[Tuple[Case, str]],
    vm_err: List[Tuple[Case, str, str]],
    mismatches: List[Mismatch],
    stats: Counter[str],
    depth: int = 0,
) -> None:
    if not cases:
        return
    rc, out, err = run_vm_batch(cases, bin_path, tmp_dir, f"{tag}_d{depth}")
    leaks = check_mem_leaks(out, err) if rc == 0 else []
    if rc == 0 and not leaks:
        mp = extract_indexed(out)
        for i, c in enumerate(cases):
            vm_ok.append((c, mp.get(i, "<missing>")))
            stats["vm_ok"] += 1
        return
    if rc == 0 and leaks:
        if len(cases) == 1:
            c = cases[0]
            stats["vm_mem_leak"] += 1
            mem_line = next((ln for ln in (out + "\n" + err).splitlines() if "[VM MEM]" in ln), f"leaked={leaks}")
            mp = extract_indexed(out)
            vm_ok.append((c, mp.get(0, "<missing>")))
            mismatches.append(Mismatch("vm_mem_leak", c, mem_line, ""))
            return
        mid = len(cases) // 2
        split_vm(cases[:mid], bin_path, tmp_dir, f"{tag}L", vm_ok, vm_err, mismatches, stats, depth + 1)
        split_vm(cases[mid:], bin_path, tmp_dir, f"{tag}R", vm_ok, vm_err, mismatches, stats, depth + 1)
        return
    if len(cases) == 1:
        c = cases[0]
        if rc == -999:
            stats["vm_timeout"] += 1
            mismatches.append(Mismatch("timeout", c, "vm timeout", ""))
        elif is_crash_rc(rc):
            stats["vm_crash"] += 1
            mismatches.append(Mismatch("vm_crash", c, f"rc=0x{rc & 0xFFFFFFFF:08X}", ""))
        else:
            stats["vm_runtime_err"] += 1
            vm_err.append((c, out, err))
        return
    mid = len(cases) // 2
    split_vm(cases[:mid], bin_path, tmp_dir, f"{tag}L", vm_ok, vm_err, mismatches, stats, depth + 1)
    split_vm(cases[mid:], bin_path, tmp_dir, f"{tag}R", vm_ok, vm_err, mismatches, stats, depth + 1)


def compare_aot_ok(
    pairs: List[Tuple[Case, str]],
    bin_path: str,
    tmp_dir: str,
    tag: str,
    mismatches: List[Mismatch],
    stats: Counter[str],
    depth: int = 0,
) -> None:
    if not pairs:
        return
    cases = [p[0] for p in pairs]
    phase, rc, out, err = run_aot_batch(cases, bin_path, tmp_dir, f"{tag}_d{depth}")
    if phase == "run" and not is_crash_rc(rc) and rc == 0:
        mp = extract_indexed(out)
        for i, (c, vv) in enumerate(pairs):
            av = mp.get(i, "<missing>")
            if vv == av:
                stats["both_ok_match"] += 1
            else:
                stats["value_mismatch"] += 1
                mismatches.append(Mismatch("value_mismatch", c, vv, av))
        return
    if len(pairs) == 1:
        c, vv = pairs[0]
        if phase == "build":
            stats["aot_build_err"] += 1
            msg = (out + err).strip().replace("\n", " | ")[:260]
            mismatches.append(Mismatch("aot_build_err", c, vv, msg))
        elif phase == "timeout":
            stats["aot_timeout"] += 1
            mismatches.append(Mismatch("timeout", c, vv, "aot timeout"))
        elif is_crash_rc(rc):
            stats["aot_crash"] += 1
            mismatches.append(Mismatch("aot_crash", c, vv, f"rc=0x{rc & 0xFFFFFFFF:08X}"))
        else:
            stats["err_vs_ok"] += 1
            msg = (out + err).strip().replace("\n", " | ")[:200]
            mismatches.append(Mismatch("err_vs_ok", c, f"ok:{vv}", msg))
        return
    mid = len(pairs) // 2
    compare_aot_ok(pairs[:mid], bin_path, tmp_dir, f"{tag}L", mismatches, stats, depth + 1)
    compare_aot_ok(pairs[mid:], bin_path, tmp_dir, f"{tag}R", mismatches, stats, depth + 1)


def check_aot_err_one(entry: Tuple[Case, str, str], bin_path: str, tmp_dir: str, tag: str) -> Tuple[Counter[str], List[Mismatch]]:
    c, vm_out, vm_err = entry
    st: Counter[str] = Counter()
    mm: List[Mismatch] = []
    phase, rc, out, err = run_aot_batch([c], bin_path, tmp_dir, f"ae_{tag}")
    if phase == "build":
        st["aot_build_err"] += 1
        mm.append(Mismatch("aot_build_err", c, (vm_out + vm_err).strip()[:160], (out + err).strip().replace("\n", " | ")[:260]))
    elif phase == "timeout":
        st["aot_timeout"] += 1
        mm.append(Mismatch("timeout", c, (vm_out + vm_err).strip()[:120], "aot timeout"))
    elif is_crash_rc(rc):
        st["aot_crash"] += 1
        mm.append(Mismatch("aot_crash", c, (vm_out + vm_err).strip()[:120], f"rc=0x{rc & 0xFFFFFFFF:08X}"))
    elif rc == 0:
        st["err_vs_ok"] += 1
        mm.append(Mismatch("err_vs_ok", c, (vm_out + vm_err).strip()[:160], out.strip()[:160]))
    else:
        st["both_runtime_err"] += 1
    return st, mm


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", default=DEFAULT_BIN)
    ap.add_argument("--quick", action="store_true", help="Smaller subset (<1 min)")
    ap.add_argument("--batch-size", type=int, default=BATCH_SIZE)
    ap.add_argument("--workers", type=int, default=MAX_WORKERS)
    ap.add_argument("--seed", type=int, default=42)
    args = ap.parse_args()

    args.bin = os.path.abspath(args.bin)
    workers = max(1, min(MAX_WORKERS, args.workers))
    if not os.path.isfile(args.bin):
        print(f"ERROR: bin not found: {args.bin}", file=sys.stderr)
        return 1

    t0 = time.time()
    cases = generate_cases(quick=args.quick, seed=args.seed)
    print(f"=== jump_fuzz ===")
    print(f"bin={args.bin}")
    print(f"generated={len(cases)}, quick={args.quick}, workers={workers}, batch_size={args.batch_size}", flush=True)

    with tempfile.TemporaryDirectory(prefix="tersel_jf_") as td:
        # Phase 1: check probe (batched bisect)
        t1 = time.time()
        accepted: List[Case] = []
        rejected: List[ProbeResult] = []
        probe_bugs: List[ProbeResult] = []
        chk_batches = [cases[i : i + args.batch_size] for i in range(0, len(cases), args.batch_size)]
        for bi, b in enumerate(chk_batches):
            filter_accepted(b, args.bin, td, f"cb{bi}", accepted, rejected, probe_bugs)
        print(f"\nPhase 1 (check): {time.time() - t1:.1f}s | accepted={len(accepted)} rejected={len(rejected)} probe_bugs={len(probe_bugs)}", flush=True)

        rej_by_reason: Dict[str, List[ProbeResult]] = defaultdict(list)
        for r in rejected:
            # Strip line/col numbers to group similar reasons
            key = re.sub(r"line \d+|col \d+|:\d+:\d+", "<loc>", r.detail)[:120]
            rej_by_reason[key].append(r)
        if rej_by_reason:
            print("Check-rejected summary (excluded):")
            for reason, items in sorted(rej_by_reason.items(), key=lambda kv: -len(kv[1])):
                sample = items[0].case
                print(f"  - [{len(items):3d}] {reason}  (e.g. {sample.mode}/{sample.position})")

        # Phase 2a: VM
        t2 = time.time()
        vm_ok: List[Tuple[Case, str]] = []
        vm_err: List[Tuple[Case, str, str]] = []
        mismatches: List[Mismatch] = []
        stats: Counter[str] = Counter()
        vm_batches = [accepted[i : i + args.batch_size] for i in range(0, len(accepted), args.batch_size)]
        for bi, b in enumerate(vm_batches):
            split_vm(b, args.bin, td, f"vb{bi}", vm_ok, vm_err, mismatches, stats)
        print(f"\nPhase 2a (VM): {time.time() - t2:.1f}s | vm_ok={len(vm_ok)} vm_err={len(vm_err)}", flush=True)

        # Phase 2b: AOT
        t3 = time.time()
        aot_batches = [vm_ok[i : i + args.batch_size] for i in range(0, len(vm_ok), args.batch_size)]
        print(f"Phase 2b (AOT): {len(aot_batches)} ok batches + {len(vm_err)} err cases (workers={workers})", flush=True)

        def _do_ok(arg: Tuple[int, List[Tuple[Case, str]]]) -> Tuple[Counter[str], List[Mismatch]]:
            bi, pairs = arg
            st: Counter[str] = Counter()
            mm: List[Mismatch] = []
            compare_aot_ok(pairs, args.bin, td, f"ab{bi}", mm, st)
            return st, mm

        with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as ex:
            futs = [ex.submit(_do_ok, (i, b)) for i, b in enumerate(aot_batches)]
            done = 0
            for fut in concurrent.futures.as_completed(futs):
                st, mm = fut.result()
                stats.update(st)
                mismatches.extend(mm)
                done += 1
                print(f"  [AOT batch {done}/{len(aot_batches)}] elapsed={time.time() - t3:.1f}s", flush=True)

        if vm_err:
            with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as ex:
                futs = [ex.submit(check_aot_err_one, e, args.bin, td, str(i)) for i, e in enumerate(vm_err)]
                for fut in concurrent.futures.as_completed(futs):
                    st, mm = fut.result()
                    stats.update(st)
                    mismatches.extend(mm)

        print(f"\n=== Summary ({time.time() - t0:.1f}s) ===")
        print(dict(stats))

        if probe_bugs:
            print(f"\n=== Check Crashes / Timeouts ({len(probe_bugs)}) ===")
            for pb in probe_bugs:
                print(f"- {pb.status} | {pb.case.position} ({pb.case.jump_kind}): {pb.detail}")
                print(f"  expr: {pb.case.expr}")

        real_mm = [m for m in mismatches if m.kind != "both_runtime_err"]
        if real_mm:
            by_group: Dict[Tuple[str, str], List[Mismatch]] = defaultdict(list)
            for m in real_mm:
                by_group[(m.kind, m.case.mode)].append(m)
            print(f"\n=== Bugs / Mismatches ({len(real_mm)} total) ===")
            for (kind, mode), items in sorted(by_group.items()):
                rep = items[0]
                positions = sorted({m.case.position for m in items})
                print(f"- {kind} | mode={mode} | count={len(items)} | positions={positions[:12]}{'...' if len(positions) > 12 else ''}")
                print(f"  sample: {rep.case.position} ({rep.case.jump_kind}, defer={rep.case.has_defer})")
                print(f"  expr  : {rep.case.expr}")
                print(f"  VM    : {rep.vm_out}")
                print(f"  AOT   : {rep.aot_out}")
            # Also print per-position list for full diagnostics
            print("\nAll failing cases:")
            for m in sorted(real_mm, key=lambda x: (x.kind, x.case.mode, x.case.position, x.case.jump_kind)):
                print(f"  {m.kind:15s} {m.case.mode:9s} {m.case.jump_kind:9s} defer={int(m.case.has_defer)} {m.case.position}")
        else:
            print("\n=== Bugs / Mismatches ===\nNone found.")

    return 1 if (probe_bugs or real_mm) else 0


if __name__ == "__main__":
    raise SystemExit(main())
