# Tersel Language Specification

Target: v0.8.4

English | [日本語](Document/jp/SPEC_jp.md)

Tersel (formerly prototyped as AILang) is a deterministic, token-minimized, statically typed programming language designed for AI agents.
It executes on a deterministic reference-counted Bytecode VM (`tersel run`) and compiles ahead-of-time to native C++17 binaries (`tersel build`).

Source files use `.tsl` (with `.ail` and `.compact.ail` supported for backward compatibility).

## 1. Core Design Principles

1. **Canonical S-expr / JSON AST**: No operator precedence traps, no indentation errors. `tersel fmt` normalizes any module to its canonical 1-token S-expr form.
2. **Strict Static Typing**: `i64` (`Int`), `f64` (`Float`), `str` (`Str`), `bool` (`Bool`), `void` (`Void`), `sbuf` (`StrBuf`), `IntArr`. No implicit numeric coercion (`to_float` / `to_int` required).
3. **Pure-by-Default & Explicit Effects**: Functions without an effect list are pure. Side-effecting functions declare `!(io)` (or `(eff io)`).
4. **Design by Contract (`pre` / `post`)**: Functions can declare preconditions (`pre`) and postconditions (`post`, referencing `result`).
5. **Integrated Verification (`test`)**: Unit tests are embedded in the module and executed before `run` or during `build`.

## 2. Syntax & Control Flow

### Canonical S-expr Syntax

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

### Bindings & Flat Blocks
- `(do stmt1 stmt2 ... last_expr)` — flat sequential block
- **Bodies** *(since v0.8.1)*: the body of `fn`, `when`, `while`, `for`, `forr`, a `cond` branch, a `match` arm and a `lam` *(since v0.8.3)* may hold several items, with no `do`. `if` branches take one expression each: use `(do ...)` there.
- `(val name expr)` / `(var name expr)` — local binding inside `do` (or `(let name val body)`)
- `(guard cond fallback)` — go on if `cond` holds; otherwise skip the rest of this body and make `fallback` its value. At the top of a function body that returns `fallback`; in a nested body only that body ends
- `(= name expr)` — variable reassignment (`set`)
- `(+= x v)`, `(-= x v)`, `(*= x v)`, `(/= x v)`, `(%= x v)` — numeric compound assignments
- `(&= x v)`, `(|= x v)`, `(^= x v)` — integer bitwise compound assignments
- `(defer expr)` — deterministic cleanup *(since v0.5)*

### Control Flow
- `(if cond then_expr else_expr)`
- `(when cond body...)` — single-branch conditional returning `void`
- `(cond (c1 body...) (c2 body...) ... (_ default...))` — multi-branch conditional; leave out `_` when the branches are statements (`void`)
- `(while cond body...)`
- `(for i start end body...)` — bounded ascending loop `start <= i < end`
- `(forr i start end step body...)` — stepped loop (`<= end` if `step >= 0`, `>= end` if `step < 0`)
- `(break)` / `(continue)` — loop control
- **`put`, `=`, `while` return `void`** *(since v0.7.2)*: `(put arr idx val)`, `(= name expr)`, and `(while cond ...)` all return `void` (matching `+=`, `for`, `when`, `vec_push`, `map_put`, `set_add`), so any statement form can be freely mixed in `if` branches.

## 3. Type System & Composite Data

- **Fixed-Width Types & Casts** *(since v0.5)*: `i8`, `i16`, `i32`, `i64`, `u8`, `u16`, `u32`, `u64`, `f32`, `f64`, `(as Type expr)`
- **Composite Data** *(since v0.5)*: `(type Alias Target)`, `(struct Name (field Type)...)` + `make` / `.` / `with` (CoW when `rc == 1`), `(enum Name (Variant T...)...)` + `Enum::Variant`, `(Tuple T...)` (`tup`, `tup_get`)
- **Arrays (`IntArr`)**: `(vec size init)` (`arr_new`), `(at arr idx)` (`arr_get`), `(put arr idx val)` (`arr_set`), `(len arr)` (`arr_len`)
- **Containers & Views** *(since v0.5)*: `(Vec T)` (`vec_new`, `vec_lit`, `vec_push`, `vec_pop`), `(Arr T N)` (`arr_fixed`), `(Slice T)` (`slice_of`), `strv`
- **Associative Containers** *(since v0.5)*: `(Map K V)` (`map_new`, `map_get`, `map_put`, `map_has`, `map_del`, `madd`), `(Set T)` (`set_new`, `set_add`, `set_has`, `set_del`), `keys`
- **Ordered types** *(since v0.8)*: numbers, `str`, `bool`, and any `Tuple` / `Opt` / `struct` / `enum` made only of ordered types. They compare field by field, left to right; enum variants follow declaration order; `none` < `(some x)`. Only ordered types work with `<` `<=` `>` `>=`, `sort`, `sort_by` keys, heaps, `Map` keys and `Set` elements.
  - As a key or inside a composite, `f64` has a total order: `-0.0` equals `0.0`, and NaN sorts last and equals itself. Plain `f64` operators stay IEEE.
- **Error Handling & Exhaustive Match** *(since v0.5)*: `(Opt T)` (`some`, `none`), `(Res T E)` (`ok`, `err`), `(? expr)`, `(match target (pat (when guard)? body)...)` with static exhaustiveness checking
- **Monomorphized Generics** *(since v0.6)*: `(fn name (type_params T...) ...)`, `(struct Name (type_params T...) ...)`, `(call_t fn (T...) args...)`

## 4. Operations & Pipelines

### Numeric & Bitwise Operations
- Arithmetic (same numeric type `i64` or `f64`): `+`, `-`, `*`, `/`, `pow`, `abs`, `min`, `max`
- **Variadic `+` and `*`** *(since v0.7.3)*: `(+ a b c ...)` and `(* a b c ...)` accept 2 or more arguments, folded left-associatively (`(+ (+ a b) c)`) to preserve binary `f64` rounding, and formatted flat by `tersel fmt`. (`-` and `/` remain binary.)
- Integer only: `%` (`mod`), `&`, `|`, `^`, `~`, `<<`, `>>`. A shift amount outside 0..63 is a runtime error *(since v0.8.3)*
- Float only: `sqrt`
- Conversions: `to_float` (`i64 -> f64`), `to_int` (`f64 -> i64`)
- **Wrapping & Bit/Math Ops** *(since v0.5)*: `+%`, `-%`, `*%`, `divmod`, `popcnt`, `clz`, `clamp`, `sin`, `cos`, `tan`, `exp`, `log`, `floor`, `ceil`, `round`. `(clamp x lo hi)` is `(max lo (min x hi))`

### Comparison, Logic & I/O
- `==`, `!=` (same non-void type -> `bool`): deep, exact comparison by value, containers included
- `<`, `<=`, `>`, `>=` (same ordered type -> `bool`)
- `and`, `or` (variadic: 2 or more `bool` args, right-associative short-circuiting), `not`
  - **Variadic `and` / `or`** *(since v0.7.2)*: `(and a b c ...)` and `(or a b c ...)` accept 2 or more boolean arguments (expanded right-associatively by the parser and formatted flat by `tersel fmt`).
- `(print str)` — requires `!(io)` effect

### Strings & `StrBuf`
- `(fmt "pattern" args...)` — compile-time parsed formatting (`{}` and `{:0Nd}` / `%0Nd`)
- `(sbuf)` — create mutable string buffer (`sbuf`)
- `(sb_push sb str)` — append string to `sbuf` (`void`)
- `(sb_fmt sb "pattern" args...)` — append formatted values to `sbuf` (`void`)
- `(sb_str sb)` — extract `str` from `sbuf`
- `(len x)` — length of `str`, `IntArr`, or `sbuf`
- `(cat s1 s2 ...)`, `(slice s start end)`, `(str_contains s sub)`, `(str_replace s old new)`, `(str_upper s)`, `(str_lower s)`, `(int_to_str n)`, `(float_to_str x)`

### Text, Regex & Binary Primitives *(since v0.6)*
- `scan_lines`, `fields`, `split`, `join`, `trim`, `re_match`, `re_find`, `re_sub`, `bytes` (`bytes_new`, `bytes_len`, `bytes_get`, `bytes_set`, `pack`, `unpack`), `hash`, `sort`, `sort_by`, `parse_int`

### Stream Fusion Pipelines *(since v0.6)*
- `(|> src (filter ...) (map ...) (take n) (sum | count | fold | any | all | collect | each))` — fused at compile time into a single zero-allocation loop

## 5. Effects & Verification

- **Strict `!(mut)` Effect Isolation** *(since v0.7)*:
  - In-place container mutations (`put`, `vec_push`, `vec_pop`, `sb_push`, `sb_fmt`, `map_put`, `map_del`, `madd`, `set_add`, `set_del`, `bytes_set`, `sort`, `sort_by`, `heap_push`, `heap_pop`) require `!(mut)` unless the target is provably a freshly allocated local container (`vec`, `vec_new`, `vec_lit`, `arr_fixed`, `sbuf`, `map_new`, `set_new`, `bytes_new`, `pack`, `scan_lines`, `fields`, `split`, `keys`, or a call to a function that always returns a container it allocated *(since v0.8.1)*).
  - Calling a `!(mut)` Tersel function with only fresh local containers does not require `!(mut)` on the caller.
  - The containers inside a local `Vec`, `Arr` or `Map` are local too, when the function allocated everything it stored there: `(vec_push (at g i) x)` *(since v0.8.3)*. This holds for one level of nesting; storing a container of the caller anywhere in the function turns it off for that variable.
- **Deterministic Cleanup & Verification** *(since v0.5)*: `(defer expr)`, `(prop name ((x Type)...) body)`, `tersel patch <file> <fn> <patch>`

## 6. Modules, Filesystem I/O & C ABI FFI

- **Filesystem I/O & Modules** *(since v0.6)*: `!(fs)` effect (`read_text`, `write_text`, `read_bytes`, `write_bytes`, `file_exists`), `(use "module.ail")`
- **Minimal C ABI FFI (`!(ffi)`, `extern`, `link`) — AOT-Only** *(since v0.7)*:
  - `(link "file.c" | "lib" | "-lfoo")` — links C/C++/object files or libraries in `tersel build` (also supports CLI `--link`, `-l`, `-L`).
  - `(extern name ((arg Type)...) RetType [!(ffi ...)])` — declares a C ABI function (`ffi` effect is auto-attached; allowed types: fixed-width numerics, `Bool`, `Str` as `const char*`, and `Void` return). Reserved/conflicting C/codegen names (`main`, `abs`, `div`, `fn_*`, `ail_*`, `v_*`, `st_*`, `en_*`, `__*`) are rejected.
  - **String ownership**: `extern` functions returning `Str` must return a static or borrowed `const char*` (or `NULL`, converted to `""`); Tersel copies the string immediately and never calls `free()`.
  - **VM guard**: Running or testing a module with `extern` declarations on `BytecodeVM` fails fast with an AOT-only diagnostic directing users to `tersel build`.

## 7. CLI Commands

```text
tersel check <file>
tersel test  <file>
tersel run   <file>
tersel build <file> <output_exe>
tersel fmt   <file>
tersel fix   <file>
tersel guide
tersel patch <file> <fn> <patch>
```

## 8. Formatting & Diagnostics *(since v0.7.3)*

- **Complete `tersel fmt` Roundtrip**: `format_expr()` and `format_canonical_module()` cover all AST ops and top-level declarations (`use`, `type`, `struct`, `enum`, `prop`, `type_params`). Unknown AST ops fail fast with an error instead of emitting truncated output.
- **Bracket Diagnostics**: Unclosed `(` / `!(` and unexpected `)` report the line number and leading tokens (e.g., `unclosed '(' opened at line 12: (fn dijkstra ...`).
  When a new form starts at or left of the indentation of a still-open list, the innermost such list is reported as the likely culprit: `unclosed '(' opened at line 4: (val b ... (probably missing ')' before line 5)`. If the module closes early, the error names the `)` that closed it (`the module was closed by ')' at line 5; extra ')' there?`).
- **`tersel fix <file>`** *(since v0.8.1)*: when a file fails `check`, repairs the `)` at line ends from the indentation and writes the file only if the result passes `check`. It prints each changed line. Lists opened on a line must close before a line indented the same or less; lines at the same indent share a parent. `check` stays strict and names the repair in a `[HINT]`. Tools that run generated code should call `fix` first.
- **`tersel fmt` formats the file as written**: imported modules (`use`) are not inlined and generic declarations keep their `type_params` (the resolved, monomorphized program is still type-checked first).
- **`tersel guide`** *(since v0.8.3)*: prints [GUIDE.md](GUIDE.md), a short guide for models that write Tersel. Give a model the guide, not this specification, unless the program needs FFI, files, byte buffers or other parts the guide leaves out.

## 9. Built-in Signatures & Quick Reference

*(Note: Formerly section 9; section numbering is preserved for CHANGELOG link stability.)*

### Common Pitfalls
- **Both branches of `if` must return the exact same type**: all statement forms (`put`, `=`, `+=`–`^=`, `while`, `for`, `when`, `vec_push`, `map_put`, `set_add`, etc.) return `void`; for single-branch side effects, `(when cond stmt...)` also returns `void`.
- **No implicit numeric coercion**: use `(to_float n)`, `(to_int x)`, or `(as Type expr)`.
- **Empty `Vec`**: always specify the element type, e.g. `(vec_lit i64)` or `(vec_lit str)`.
- **`do` blocks**: evaluate statements sequentially and return the value of the **last** expression.
- **`test` expressions**: `(test name (solve arg...) expected)` compares directly; do not wrap in `(== ...)`.
- **Names**: a function defined in the module, or reached through `use`, wins over a built-in of the same name *(since v0.8; `use` since v0.8.2)*. Defining a name twice is an error, also across modules; only the entry function of an imported module may share its name.
- **Evaluation order**: operands and arguments are evaluated from left to right.
- **Recursion** is limited to 10,000 nested calls *(since v0.8.2; 200 before)*.
- **Iterating a `Map` / `Set`**: `(|> (keys m) (each (lam (k) ...)))`, in ascending key order.

### Containers (`Vec`, `Map`, `Set`)
| Function | Signature | Notes |
|---|---|---|
| `vec_new` | `(vec_new T size:i64 init:T) -> (Vec T)` | Allocates `size` elements initialized to `init` |
| `vec_lit` | `(vec_lit T e1 e2 ...) -> (Vec T)` | Empty: `(vec_lit T)` |
| `vec_push` | `(vec_push v:(Vec T) x:T) -> void` | Appends `x` |
| `vec_pop` | `(vec_pop v:(Vec T)) -> T` | Pops and returns last element |
| `at` | `(at v:(Vec T) idx:i64) -> T` | Bounds-checked read. On a `str`: the byte at `idx` as a 1-byte `str`, i.e. the character for ASCII text *(since v0.8.3)*. `len` and `slice` count bytes too |
| `put` | `(put v:(Vec T) idx:i64 val:T) -> void` | In-place update (returns `void`) |
| `len` | `(len x) -> i64` | Works on `Vec`, `str`, `sbuf`, `IntArr` |
| `sort` | `(sort v:(Vec T)) -> void` | In-place ascending sort; `T` ordered |
| `sort_by` | `(sort_by v:(Vec T) (lam (x) key)) -> void` | Stable ascending sort by a pure key, computed once per element; a function name also works. Descending: `(- 0 key)` |
| `heap_push` | `(heap_push h:(Vec T) x:T) -> void` | `h` is a min-heap in a plain `Vec`: smallest at `(at h 0)`. Priority queue: `(heap_push h (tup cost item))` |
| `heap_pop` | `(heap_pop h:(Vec T)) -> T` | Removes and returns the smallest. Use only on a `Vec` that is empty, sorted, or built by `heap_push` (otherwise the result order is unspecified) |
| `map_new` | `(map_new K V) -> (Map K V)` | Empty map |
| `map_put` | `(map_put m:(Map K V) k:K v:V) -> void` | Insert or overwrite |
| `map_get` | `(map_get m:(Map K V) k:K) -> (Opt V)` | Returns `(some v)` or `none` |
| `map_has` | `(map_has m:(Map K V) k:K) -> bool` | Membership check |
| `map_del` | `(map_del m:(Map K V) k:K) -> bool` | Delete key |
| `madd` | `(madd m:(Map K N) k:K delta:N) -> void` | Increment numeric value (inserts `delta` if absent) |
| `set_new` | `(set_new T) -> (Set T)` | Empty set |
| `set_add` | `(set_add s:(Set T) x:T) -> void` | Insert element |
| `set_has` | `(set_has s:(Set T) x:T) -> bool` | Membership check |
| `set_del` | `(set_del s:(Set T) x:T) -> bool` | Remove element |
| `keys` | `(keys m:(Map K V)) -> (Vec K)` | New `Vec` of the keys (or `Set` elements), ascending |

### Strings & `StrBuf`
| Function | Signature | Notes |
|---|---|---|
| `cat` | `(cat s1:str s2:str ...) -> str` | Concatenate 2+ strings |
| `slice` | `(slice s:str start:i64 end:i64) -> str` | Substring `[start, end)` |
| `str_contains` / `str_replace` | `(str_contains s sub) -> bool`, `(str_replace s old new) -> str` | Substring check / replace all |
| `str_upper` / `str_lower` / `trim` | `(op s:str) -> str` | Case / whitespace |
| `split` / `fields` | `(split s delim) -> (Vec str)`, `(fields s sep) -> (Vec str)` | `fields` with `""` splits on whitespace; `split` with `""` is an error |
| `join` / `scan_lines` | `(join xs:(Vec str) sep) -> str`, `(scan_lines s) -> (Vec str)` | Join / split lines |
| `int_to_str` / `float_to_str` | `(int_to_str n:i64) -> str` | Number to string |
| `parse_int` | `(parse_int s:str) -> (Opt i64)` | Whole string must be `-?[0-9]+` and fit `i64`, else `none` |
| `read_text` / `write_text` | `(read_text path) -> (Res str str)`, `(write_text path s) -> (Res bool str)` | Need `!(fs)`. `(match (read_text p) ((ok s) s) ((err e) ""))` |
| `fmt` | `(fmt "pat {}" args...) -> str` | `{}` or `{:0Nd}` / `%0Nd` |
| `sbuf` / `sb_push` / `sb_fmt` / `sb_str` | `(sbuf)->sbuf`, `(sb_push sb s)->void`, `(sb_str sb)->str` | String builder |

### Struct, Enum, Opt, Res, Match, Tuple, Pipelines
- **Struct**: `(struct S (x i64) (y i64))` -> `(make S 1 2)`, `(. s x)`, `(with s x 10)`
- **Enum & Match** (exhaustive): `(match opt ((some v) v) (none 0))`, `(match cmd ((Cmd::Add x) x) ((Cmd::Reset) 0))`
- **Result & `?`**: `(ok v)`, `(err e)`, `(? res_expr)` (propagates `err` in `(Res T E)` functions; the same for `none` with `Opt`). It may stand at any place in an expression, as in `(some (+ (? a) (? b)))`, but not inside a `defer`
- **Tuple / `divmod`**: `(divmod a b) -> (Tuple i64 i64)` with `(tup_get dm 0)` (quotient) and `(tup_get dm 1)` (remainder)
- **Stream Fusion (`|>`)**: `(|> xs (filter (lam (x) (> x 0))) (map (lam (x) (* x 2))) (sum))` — terminals: `sum`, `count`, `fold`, `any`, `all`, `(collect T)` (a new `(Vec T)`), `each`.

## 10. Writing Tersel

Indent children deeper than the line that opens their list, and siblings at the same column. Close lists that begin and end on one line yourself. For the `)` that end a block at the end of a line, do not spend effort counting: `tersel fix` corrects them from the indentation.

Most frequent words, ties in alphabetical order:

```tersel
(mod example
  (fn top_words ((text str) (k i64)) (Vec str)
    (var count (map_new str i64))
    (|> (fields text "") (each (lam (w) (madd count w 1))))
    (var ws (keys count))
    (sort_by ws (lam (w) (match (map_get count w) ((some c) (- 0 c)) (none 0))))
    (|> ws (take k) (collect str)))
  (test t1 (top_words "b a b c a b" 2) (vec_lit str "b" "a")))
```

Size of the largest group of 1s in a `w`-wide grid (4 neighbours, flat row-major input):

```tersel
(mod example
  (fn largest_group ((grid (Vec i64)) (w i64)) i64
    (guard (> w 0) 0)
    (val n (len grid))
    (var seen (vec_new bool n false))
    (var best 0)
    (for start 0 n
      (when (and (== (at grid start) 1) (not (at seen start)))
        (var stack (vec_lit i64 start))
        (var size 0)
        (put seen start true)
        (while (> (len stack) 0)
          (val p (vec_pop stack))
          (+= size 1)
          (for q 0 n
            (val dx (abs (- (% q w) (% p w))))
            (val dy (abs (- (/ q w) (/ p w))))
            (when (and (== (+ dx dy) 1) (== (at grid q) 1) (not (at seen q)))
              (put seen q true)
              (vec_push stack q))))
        (= best (max best size))))
    best)
  (test t1 (largest_group (vec_lit i64 1 1 0 0 1 0 1 0 0) 3) 3))
```
