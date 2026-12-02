# Tersel (v0.7) — Strict `!(mut)` Isolation & Minimal C ABI FFI (`extern` / `link`)

English | [日本語](jp/05_v07_mut_ffi_jp.md)

## 1. Summary

Following the refined Phase 4 staged roadmap in [03_language_spec_plan.md](03_language_spec_plan.md), **v0.7 (Stage 4.1)** introduces two foundational capabilities needed before high-level library wrappers and data-parallel execution:

1. **Whitelist-Based `!(mut)` Effect Isolation**:
   - In-place container mutations (`put`, `vec_push`, `vec_pop`, `sb_push`, `sb_fmt`, `map_put`, `map_del`, `madd`, `set_add`, `set_del`, `bytes_set`, `sort`) on any non-local container statically require the `!(mut)` effect.
   - Containers freshly allocated within a function (`vec`, `vec_new`, `vec_lit`, `arr_fixed`, `sbuf`, `map_new`, `set_new`, `bytes_new`, `pack`, `scan_lines`, `fields`, `split`) remain **pure** (localized mutability), preserving 100% backward compatibility with existing examples (`pi_10000_v04.ail`, etc.).
   - Calling a `!(mut)` Tersel function with exclusively fresh local containers does **not** force `!(mut)` onto the caller, keeping localized mutation composable.
   - Reassignment (`set`), loop-body reassignment, struct field containers (`. b items`), nested containers (`at vv 0`), and aliased function returns are all conservatively treated as non-local to close aliasing loopholes.
2. **Minimal C ABI FFI (`!(ffi)`, `extern`, `link`) — AOT-Only**:
   - Modules declare external C functions via `(extern name ((arg Type)...) RetType [!(ffi ...)])` and link targets via `(link "file_or_lib")` (merged across `(use ...)` imports).
   - `tersel build` emits `extern "C"` prototypes (`Str` crosses as `const char*`, copied immediately on return via `ail_from_cstr`), compiles `.c` files separately with `g++ -x c -O2 -c`, validates link tokens against shell injection, and supports CLI `--link` / `-l` / `-L` flags.
   - `BytecodeVM` (`tersel run` / `tersel test`) fails fast with a clear AOT-only diagnostic message when loading modules that declare `extern` functions.

---

## 2. Implemented Features

| Area | Details | Files |
| :--- | :--- | :--- |
| **AST & Type Helpers** | `is_ref_container_type`, `is_ffi_safe_type` (`i8`–`u64`, `f32`/`f64`, `Bool`, `Str`, `Void` return) | `cpp/ast.hpp` |
| **Parser & Formatter** | Top-level `(link ...)` and `(extern ...)` parsing (auto-attaching `ffi` effect), `use` merging, canonical `tersel fmt` output | `cpp/parser.hpp` |
| **Static Type & Effect Checker** | `valid_effects_ = {"io", "fs", "mut", "ffi"}`, whitelist `local_owned_` tracking with loop/alias closure, local-only `!(mut)` call exemption, reserved/conflicting `extern` symbol checks (`main`, `abs`, `div`, `fn_`/`ail_`/`v_`/`st_`/`en_`/`__`) | `cpp/typecheck.hpp` |
| **AOT Codegen & Linker** | `extern "C"` prototype emission, `gen_call()` with `.c_str()` / `ail_from_cstr()`, separate C compilation (`-x c -c`), link token sanitization, CLI `--link` / `-l` / `-L` | `cpp/codegen.hpp`, `cpp/ailang.cpp` |
| **VM Guard** | Explicit AOT-only error (`extern (FFI) functions are AOT-only; use \`tersel build\``) on `run`/`test` | `cpp/vm.hpp` |
| **Tests & CI** | `examples/ffi_helper.c`, `examples/test_v07_ffi.ail`, `examples/test_v07_mut.ail`, `examples/test_v07_mut_reject.ail`, updated GitHub Actions CI | `examples/`, `.github/workflows/ci.yml` |

> [!NOTE]
> **FFI String Ownership Rule**: `extern` functions returning `Str` (`const char*`) must return a borrowed or static pointer (or `NULL`, converted to `""`). Tersel copies the string immediately via `ail_from_cstr()` and does **not** `free()` the returned pointer.

---

## 3. Verification Results

Verified with `g++ -O2 -std=c++17 -Wall -Wextra` (0 warnings), `AILANG_MEM_STATS=1`, and Python test suite:

| Suite / Check | VM (`tersel run`) | VM Memory (`leaked`) | AOT (`tersel build`) |
| :--- | :--- | :--- | :--- |
| `examples/math_and_text.ail.json` | 3/3 PASS | `leaked=0` | — |
| `examples/primes_1000.compact.ail` | 6/6 PASS, `168` | `leaked=0` | — |
| `examples/pi_10000_v04.ail` | 2/2 PASS, `10000` | `Str(alloc=9, leaked=0)` | PASS |
| `examples/test_v04_features.ail` | 8/8 PASS, `146` | `leaked=0` | PASS |
| `examples/test_v05_phase2.ail` | 7/7 + 2/2 `prop` PASS, `291` | `Ext(alloc=28, leaked=0)` | PASS |
| `examples/test_v06_phase3.ail` | 4/4 PASS, `123628` | `Str/Ext leaked=0` | PASS |
| `examples/test_v07_mut.ail` | 3/3 PASS, `124` | `Str(8)/Ext(17) leaked=0` | PASS, `124` |
| `examples/test_v07_mut_reject.ail` | `check` rejects (non-local `put` without `!(mut)`) | — | — |
| `examples/test_v07_ffi.ail` | `check` PASS; `run`/`test` fail fast with AOT-only error | — | PASS, `179` |
| Aliasing & Reserved-Name Edge Cases | `set` alias, struct field, nested `Vec`, fn-return alias, `extern abs` all rejected; local-to-`!(mut)` call accepted | — | — |
| `test_ailang.py` | 6/6 PASS | — | — |

---

## 4. Next Steps (v0.8 — Stage 4.2)

- Build thin 1-token Tersel wrapper modules over C ABI libraries for CSV/table aggregation and numerical kernels.
- Benchmark **Python (`pandas`) vs. Tersel (AOT + C ABI)** on token count, execution speed, and memory usage.
