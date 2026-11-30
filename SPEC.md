# Tersel v0.4 Specification

English | [日本語](Document/jp/SPEC_jp.md)

Tersel (formerly prototyped as AILang) is a deterministic, token-minimized, statically typed programming language designed for AI agents.
It executes on a deterministic reference-counted Bytecode VM (`tersel run`) and compiles ahead-of-time to native C++17 binaries (`tersel build`).

Source files use `.tsl` (with `.ail` and `.compact.ail` supported for backward compatibility).

## Core Design Principles

1. **Canonical S-expr / JSON AST**: No operator precedence traps, no indentation errors. `ailang fmt` normalizes any module to its canonical 1-token S-expr form.
2. **Strict Static Typing**: `i64` (`Int`), `f64` (`Float`), `str` (`Str`), `bool` (`Bool`), `void` (`Void`), `sbuf` (`StrBuf`), `IntArr`. No implicit numeric coercion (`to_float` / `to_int` required).
3. **Pure-by-Default & Explicit Effects**: Functions without an effect list are pure. Side-effecting functions declare `!(io)` (or `(eff io)`).
4. **Design by Contract (`pre` / `post`)**: Functions can declare preconditions (`pre`) and postconditions (`post`, referencing `result`).
5. **Integrated Verification (`test`)**: Unit tests are embedded in the module and executed before `run` or during `build`.

## Compact S-expr Syntax (Canonical v0.4)

```lisp
(mod example_module
  (fn add1 ((x i64)) i64
    (pre (>= x 0))
    (post (> result x))
    (+ x 1))

  (fn main () i64 !(io)
    (do
      (var s (add1 41))
      (print (fmt "val={}" s))
      s))

  (test add1_zero (add1 0) 1)
  (entry main))
```

## Supported Operations

### Bindings & Flat Blocks
- `(do stmt1 stmt2 ... last_expr)` — flat sequential block
- `(val name expr)` / `(var name expr)` — local binding inside `do` (or `(let name val body)`)
- `(guard cond fallback)` — early fallback inside `do`
- `(= name expr)` — variable reassignment (`set`)
- `(+= x v)`, `(-= x v)`, `(*= x v)`, `(/= x v)`, `(%= x v)` — numeric compound assignments
- `(&= x v)`, `(|= x v)`, `(^= x v)` — integer bitwise compound assignments

### Control Flow
- `(if cond then_expr else_expr)`
- `(when cond body...)` — single-branch conditional returning `void`
- `(cond (c1 e1) (c2 e2) ... (_ default))` — multi-branch conditional
- `(while cond body...)`
- `(for i start end body...)` — bounded ascending loop `start <= i < end`
- `(forr i start end step body...)` — stepped loop (`<= end` if `step >= 0`, `>= end` if `step < 0`)
- `(break)` / `(continue)` — loop control

### Numeric & Bitwise Operations
- Arithmetic (same numeric type `i64` or `f64`): `+`, `-`, `*`, `/`, `pow`, `abs`, `min`, `max`
- Integer only: `%` (`mod`), `&`, `|`, `^`, `~`, `<<`, `>>`
- Float only: `sqrt`
- Conversions: `to_float` (`i64 -> f64`), `to_int` (`f64 -> i64`)

### Strings & `StrBuf`
- `(fmt "pattern" args...)` — compile-time parsed formatting (`{}` and `{:0Nd}` / `%0Nd`)
- `(sbuf)` — create mutable string buffer (`sbuf`)
- `(sb_push sb str)` — append string to `sbuf` (`void`)
- `(sb_fmt sb "pattern" args...)` — append formatted values to `sbuf` (`void`)
- `(sb_str sb)` — extract `str` from `sbuf`
- `(len x)` — length of `str`, `IntArr`, or `sbuf`
- `(cat s1 s2 ...)`, `(slice s start end)`, `(str_contains s sub)`, `(str_replace s old new)`, `(str_upper s)`, `(str_lower s)`, `(int_to_str n)`, `(float_to_str x)`

### Arrays (`IntArr`)
- `(vec size init)` (`arr_new`), `(at arr idx)` (`arr_get`), `(put arr idx val)` (`arr_set`), `(len arr)` (`arr_len`)

### Comparison, Logic & I/O
- `==`, `!=` (same non-void type -> `bool`)
- `<`, `<=`, `>`, `>=` (same numeric type -> `bool`)
- `and`, `or`, `not`
- `(print str)` — requires `!(io)` effect

## CLI Commands

```text
tersel check <file>
tersel test  <file>
tersel run   <file>
tersel build <file> <output_exe>
tersel fmt   <file>
```
