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


## 5. Phase 2 Extensions (v0.5)

- **Fixed-Width Types & Casts**: `i8`, `i16`, `i32`, `i64`, `u8`, `u16`, `u32`, `u64`, `f32`, `f64`, `(as Type expr)`
- **Wrapping & Bit/Math Ops**: `+%`, `-%`, `*%`, `divmod`, `popcnt`, `clz`, `clamp`, `sin`, `cos`, `tan`, `exp`, `log`, `floor`, `ceil`, `round`
- **Containers & Views**: `(Vec T)` (`vec_new`, `vec_lit`, `vec_push`, `vec_pop`), `(Arr T N)` (`arr_fixed`), `(Slice T)` (`slice_of`), `strv`
- **Composite Data**: `(type Alias Target)`, `(struct Name (field Type)...)` + `make` / `.` / `with` (CoW when `rc == 1`), `(enum Name (Variant T...)...)` + `Enum::Variant`, `(Tuple T...)` (`tup`, `tup_get`)
- **Associative Containers**: `(Map K V)` (`map_new`, `map_get`, `map_put`, `map_has`, `map_del`, `madd`), `(Set T)` (`set_new`, `set_add`, `set_has`, `set_del`)
- **Error Handling & Exhaustive Match**: `(Opt T)` (`some`, `none`), `(Res T E)` (`ok`, `err`), `(? expr)`, `(match target (pat (when guard)? body)...)` with static exhaustiveness checking
- **Deterministic Cleanup & Verification**: `(defer expr)`, `(prop name ((x Type)...) body)`, `tersel patch <file> <fn> <patch>`

## 6. Phase 3 Extensions (v0.6)

- **Monomorphized Generics**: `(fn name (type_params T...) ...)`, `(struct Name (type_params T...) ...)`, `(call_t fn (T...) args...)`
- **Stream Fusion Pipelines**: `(|> src (filter ...) (map ...) (take n) (sum | count | fold | any | all | collect | each))` — fused at compile time into a single zero-allocation loop
- **Text, Regex & Binary Primitives**: `scan_lines`, `fields`, `split`, `join`, `trim`, `re_match`, `re_find`, `re_sub`, `bytes` (`bytes_new`, `bytes_len`, `bytes_get`, `bytes_set`, `pack`, `unpack`), `hash`, `sort`
- **Filesystem I/O & Modules**: `!(fs)` effect (`read_text`, `write_text`, `read_bytes`, `write_bytes`, `file_exists`), `(use "module.ail")`

## 7. Phase 4 / Stage 4.1 Extensions (v0.7)

- **Strict `!(mut)` Effect Isolation**:
  - In-place container mutations (`put`, `vec_push`, `vec_pop`, `sb_push`, `sb_fmt`, `map_put`, `map_del`, `madd`, `set_add`, `set_del`, `bytes_set`, `sort`) require `!(mut)` unless the target is provably a freshly allocated local container (`vec`, `vec_new`, `vec_lit`, `arr_fixed`, `sbuf`, `map_new`, `set_new`, `bytes_new`, `pack`, `scan_lines`, `fields`, `split`).
  - Calling a `!(mut)` Tersel function with only fresh local containers does not require `!(mut)` on the caller.
- **Minimal C ABI FFI (`!(ffi)`, `extern`, `link`) — AOT-Only**:
  - `(link "file.c" | "lib" | "-lfoo")` — links C/C++/object files or libraries in `tersel build` (also supports CLI `--link`, `-l`, `-L`).
  - `(extern name ((arg Type)...) RetType [!(ffi ...)])` — declares a C ABI function (`ffi` effect is auto-attached; allowed types: fixed-width numerics, `Bool`, `Str` as `const char*`, and `Void` return). Reserved/conflicting C/codegen names (`main`, `abs`, `div`, `fn_*`, `ail_*`, `v_*`, `st_*`, `en_*`, `__*`) are rejected.
  - **String ownership**: `extern` functions returning `Str` must return a static or borrowed `const char*` (or `NULL`, converted to `""`); Tersel copies the string immediately and never calls `free()`.
  - **VM guard**: Running or testing a module with `extern` declarations on `BytecodeVM` fails fast with an AOT-only diagnostic directing users to `tersel build`.
