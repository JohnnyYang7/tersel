# Tersel Language Specification Survey & Implementation Roadmap (v0.4 – v1.0)

English | [日本語](jp/03_language_spec_plan_jp.md)

## 1. Summary

Building on the validated foundation from Reports #1 ([01_primes_1000.md](01_primes_1000.md)) and #2 ([02_pi_10000.md](02_pi_10000.md)), we surveyed 10 established programming languages (C#, TypeScript, Python, AWK, C++, Rust, Haskell, Swift, PHP, Perl) to select and adapt features for **Tersel** across versions **v0.4 through v1.0**.

1. **Core Philosophy (Zero Human-Sugar Bloat, Preserved Semantics)**:
   * Reject features designed solely for human readability or dynamic flexibility that hurt speed or determinism (implicit coercions, inheritance/vtable hierarchies, GC, `null`, `any`, backtracking regex).
   * Equally reject assembly-like numbering (`v0, v1`) and `goto`-flattened control flow, which degrade LLM semantic attention and prevent AOT loop-bounds and SIMD optimizations.
   * Tersel targets the sweet spot: **native C++ execution speed**, **1-token canonical vocabulary familiar from LLM pretraining**, and **built-in static verification + local patching**.
2. **Measured Token Reduction (`pi_10000`)**: Adding flat `do`/`var` blocks, pure-by-default functions, 1-token vocabulary (`i64`, `vec`, `at`, `put`, `len`, `fmt`, `sbuf`), compound assignments (`+=`), and bounded `for`/`forr` loops cuts `pi_10000` from **598 tokens (v0.3) to 374 tokens (v0.4, -37.5%)** — **fewer tokens than logic-only Python (384)** while retaining full static types, contracts, and unit tests.
3. **Speed & Repair-Loop Synergy**: The same constructs (`for`, `StrBuf`, `|>` stream fusion, value `struct`/`Vec<T>`, `rc==1` in-place CoW, `!(mut)` isolation) directly unlock AOT bounds-check elimination, SIMD vectorization, zero-allocation pipelines, and safe multicore/NPU offloading.

---

## 2. Technical Design Principles for an AI-Native Language

1. **Flat S-Expression AST Preserving Loop & Branch Structure**: Eliminates operator-precedence and indentation bugs while retaining high-level control-flow semantics for AOT optimization.
2. **Pretraining-Aligned 1-Token Canonical Vocabulary**: Uses short, standard keywords/symbols (`fn`, `for`, `var`, `i64`, `+=`, `match`) under a strict **one-feature, one-canonical-form** rule enforced by `tersel fmt`.
3. **Bidirectional Normalization, Local Patching & Property Testing**: Supports `tersel fmt` normalization, function/AST-node patching (`tersel patch`), and contract-driven property tests (`prop`) to minimize multi-turn repair tokens.
4. **Hardware-Ready Extensions**: `Tensor<T>` primitives, purity-guided parallelism, and binary AST exchange (`.tslb`) in later phases.

---

## 3. Feature Selection from 10 Reference Languages

| Language | Adopted / Adapted for Tersel | Rejected & Why |
| :--- | :--- | :--- |
| **Rust** | Immutable default + `var`/`!(mut)`, fixed-width ints/floats, value `struct`/`enum`/tuples, `Opt<T>`, `Res<T,E>`, `?`, exhaustive `match`, zero-copy `Slice<T>`, bounded `for`. | Explicit lifetime annotations `'a` (high token/reasoning cost; replaced by scoped borrowing + escape analysis), complex `macro_rules!`. |
| **C++** | Contiguous `Vec<T>`/`Arr<T,N>`, monomorphized generics, compile-time `const`/`constexpr`, SIMD alignment, C ABI `extern`. | Class inheritance/`virtual` vtables, raw pointer arithmetic, implicit conversions, header/source split, `goto`. |
| **Haskell** | Pure-by-default functions + effect tracking, algebraic data types, pattern matching with guards, fused `map`/`filter`/`fold`. | Implicit lazy evaluation (thunk allocation & unpredictable memory/latency), automatic currying. |
| **C#** | LINQ-style pipelines (`\|>`) fused into single loops, `Span<T>`-style views, explicit wrapping arithmetic (`+%`, `*%`), data parallelism (`par_for`, `par_map`). | Heavy OOP (`abstract`, `partial`, `event`/`delegate`), `dynamic`, ubiquitous nullable references, GC. |
| **Swift** | Early exit `guard`, deterministic `defer`, **RC=1 Copy-on-Write in-place mutation**, tuple destructuring. | Mandatory call-site argument labels (token bloat), reference `class` + `weak`/`unowned`, property observers. |
| **TypeScript** | Lightweight `type` aliases, `void` (`Unit`) & `never` (`!`) types, discriminated unions. | `any`, dual `null`/`undefined`, structural subtyping overhead, unsafe `as` casts. |
| **Python** | Bitwise ops (`&`, `\|`, `^`, `~`, `<<`, `>>`), `divmod`, compound assignments (`+=`, etc.), `fmt` formatting, slice syntax, tensor aggregations. | Indentation blocks, dynamic typing, boxed arbitrary-precision ints by default, `eval`/`exec`, `global`/`nonlocal`. |
| **AWK** | Zero-copy line/field scanning (`scan_lines`, `fields`), 1-op map increment (`madd m k delta`). | Implicit zero/empty variable creation, 1-based indexing, implicit string-number coercion. |
| **Perl** | Precompiled linear-time regex (`re_match`, `re_find`, `re_sub`), binary `pack`/`unpack` (`Bytes`). | Context-dependent `wantarray`, sigils (`$`, `@`, `%`), implicit `$_`, backtracking regex. |
| **PHP** | High-density standard I/O/utility built-ins (`read_text`, `write_text`, `json_parse`, `sort`) under explicit effects. | Loose `==` juggling, conflated array/map type (kept strictly separate as `Vec` and `Map`), variable variables `$$x`. |

---

## 4. Phased Implementation Roadmap

```mermaid
flowchart LR
    P1["Phase 1 (v0.4 - Done)<br>Flat do/var, for/forr<br>StrBuf/fmt, tersel fmt"] --> P2["Phase 2 (v0.5 - Done)<br>Vec/Map/struct/enum<br>Opt/Res/?, match, prop"]
    P2 --> P3["Phase 3 (v0.6 - Done)<br>Monomorphized generics<br>Stream fusion (|>)<br>Zero-copy I/O & Bytes"]
    P3 --> P41["v0.7 (Stage 4.1 - Done)<br>Strict !(mut) isolation<br>!(ffi), extern & link"]
    P41 --> P42["v0.8 (Stage 4.2 - Done)<br>Ordered types, heap<br>sort_by, keys"]
    P42 --> P43["v0.9 (Stage 4.3)<br>1-token FFI wrappers<br>pandas vs Tersel bench"]
    P43 --> P44["v0.10 (Stage 4.4a)<br>par_for/map/reduce<br>Tensor/AVX2 SIMD"]
    P44 --> P45["v1.0 (Stage 4.4b)<br>NPU offload, .tslb<br>Spec freeze"]
```

### Phase 1 (v0.4 — Completed)
* Modularized `cpp/` into `ast.hpp`, `parser.hpp`, `typecheck.hpp`, `vm.hpp`, `codegen.hpp`, `ailang.cpp`; fixed AOT `Float` test tolerance (`1e-9` + `setprecision(17)`).
* Added `mod`, `do`, `val`/`var`, `void`, `when`, `guard`, `cond`, compound assignments (`=`, `+=`–`^=`), pure-by-default `!(eff)`, 1-token aliases (`i64`, `f64`, `bool`, `str`, `sbuf`, `vec`, `at`, `put`, `len`, `slice`, `cat`), `for`/`forr`/`break`/`continue`, bitwise ops, `min`/`max`/`sqrt`, `StrBuf`/`fmt`, `tersel fmt`, and flat C++ AOT statement emission.
* Verified on `pi_10000_v04.ail`: **374 tokens** (-37.5% vs v0.3) and **`Str(alloc=9, free=9, leaked=0)`** (-99.8% string allocations).

### Phase 2 (v0.5 — Completed)
* Fixed-width primitives (`i8`–`u64`, `f32`), generic `Vec<T>`, `Arr<T,N>`, `Slice<T>`/`strv`, value `struct`/`enum`/`Tuple` (`divmod`), `Map<K,V>`/`Set<T>` + `madd`.
* `Opt<T>`/`Res<T,E>` + `?`, exhaustive `match`, `defer`, `prop` property tests, `tersel patch`.
* VM `rc==1` in-place CoW optimization (`with` / `put`); AOT value `struct`/`enum`/`std::optional`/`AilRes` emission. (See [04_phase2_3_v06.md](04_phase2_3_v06.md))

### Phase 3 (v0.6 — Completed)
* Monomorphized generics (`type_params`, `call_t`), `|>` stream fusion (`map`/`filter`/`take`/`fold`/`sum`/`count`/`any`/`all`/`collect`/`each` lowered to single loops).
* `!(fs)` I/O, `scan_lines`/`fields`/`split`/`join`/`trim`, regex `re_*`, binary `Bytes` `pack`/`unpack`, `hash`, `sort`, `use` modules. (See [04_phase2_3_v06.md](04_phase2_3_v06.md))

### Phase 4 — Staged Roadmap (v0.7 – v1.0)
* **v0.7 (Stage 4.1 — Completed)**: Whitelist-based `!(mut)` effect isolation (local fresh containers stay pure; non-local mutations require `!(mut)`), `!(ffi)` effect, minimal C ABI `extern` & `link` (AOT-only, explicit VM error). (See [05_v07_mut_ffi.md](05_v07_mut_ffi.md))
* **v0.8 (Stage 4.2 — Completed)**: Ordered types, binary heap on `Vec`, `sort_by`, `keys`, `parse_int`, and VM/AOT container parity. Inserted ahead of the FFI wrappers because repairbench showed missing containers dominating the length of generated code. (See [06_v08_containers.md](06_v08_containers.md))
* **v0.9 (Stage 4.3 — Planned)**: Thin 1-token Tersel wrapper modules over C ABI libraries (CSV/table aggregation & numerical kernels) and **Python (`pandas`) vs. Tersel (AOT + C ABI)** token/speed/memory benchmarks.
* **v0.10 (Stage 4.4a — Planned)**: Structured data parallelism (`par_for`/`par_map`/`par_reduce`) backed by `!(mut)` purity guarantees, plus `Tensor<T>` with AVX2/SIMD vectorization.
* **v1.0 (Stage 4.4b — Planned)**: DirectML/OpenVINO NPU offload, binary AST (`.tslb`), and v1.0 specification freeze.
