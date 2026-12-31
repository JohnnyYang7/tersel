# Tersel

English | [日本語](Document/jp/README_jp.md)

**A deterministic, token-minimized, statically typed programming language of AI agents, by AI agents, for AI agents — targeting native C++ speed.**

Tersel (derived from *Terse* + *Expression Language*, prototyped as AILang) is designed from the ground up for LLM code generation, automated self-verification, and zero-overhead execution. Instead of sacrificing semantic structure to assembly-like numbering, Tersel combines **canonical 1-token S-expression syntax**, **pure-by-default effect tracking**, **built-in contracts & unit tests**, a **deterministic reference-counted Bytecode VM**, and a **C++17 AOT compiler**.

---

## Why Tersel?

| Goal | How Tersel Achieves It |
| :--- | :--- |
| **Fewer LLM Tokens** | Flat `do`/`var` blocks, 1-token canonical vocabulary (`i64`, `f64`, `str`, `vec`, `at`, `put`, `len`, `fmt`, `+=`), pure-by-default functions, and `tersel fmt` normalization. |
| **Native Execution Speed** | Ahead-of-time C++17 compilation (`tersel build`) generates flat loops and statements matching hand-written C++ (`-O2`). |
| **Fast, Leak-Free VM** | 16-byte trivially-copyable `VMVal` stack VM with deterministic reference counting + freelist reuse (`leaked=0`, no GC pauses). |
| **Built-in Verification** | Strict static types (no implicit coercion, no `null`), explicit effects (`!(io)`), `pre`/`post` contracts, and embedded `(test ...)` cases verified before execution. |

---

## Example: Spigot Pi to 10,000 Digits (`examples/pi_10000_v04.ail`)

Even **including** static types, `pre`/`post` contracts, effect declarations, and unit tests, Tersel v0.4 uses **fewer tokens than plain Python** (logic-only):

```lisp
(mod pi_10000_v04
  (fn compute_pi ((digits i64)) str
    (pre (>= digits 4) (== (% digits 4) 0))
    (post (== (len result) digits))
    (do
      (var n (* (/ digits 4) 14))
      (var r (vec (+ n 1) 2000))
      (var e 0)
      (var out (sbuf))
      (forr c n 1 -14
        (var d 0)
        (forr i c 1 -1
          (+= d (* (at r i) 10000))
          (var b (- (* 2 i) 1))
          (put r i (% d b))
          (/= d b)
          (when (> i 1) (*= d (- i 1))))
        (sb_fmt out "%04d" (+ e (/ d 10000)))
        (= e (% d 10000)))
      (sb_str out)))

  (fn main () i64 !(io)
    (post (== result 10000))
    (let s (compute_pi 10000)
      (do
        (print (fmt "Pi (len={}): {}...{}" (len s) (slice s 0 20) (slice s 9980 10000)))
        (len s))))

  (test pi_20 (compute_pi 20) "31415926535897932384")
  (test pi_40 (compute_pi 40) "3141592653589793238462643383279502884197")
  (entry main))
```

### Benchmark Highlights (`pi_10000`, ~43.75M inner-loop iterations)

| Format / Runtime | Bytes | Lines | Approx. Tokens | Notes |
| :--- | :---: | :---: | :---: | :--- |
| Standard Python (`pi_10000.py`) | 864 | 40 | 384 | Logic only (no contracts/tests); ~4,733 ms |
| Hand-written C++ (`pi_10000_native.cpp`) | 1,193 | 45 | 486 | Logic only; ~184 ms (`g++ -O2`) |
| Tersel v0.3 (`pi_10000.compact.ail`) | 1,813 | 48 | 598 | With contracts & tests; VM `Str(alloc=5284, leaked=0)`, AOT ~185 ms |
| **Tersel v0.4 (`pi_10000_v04.ail`)** | **908** | **31** | **374** | **With contracts & tests (-37.5% tokens); VM `Str(alloc=9, leaked=0)`** |

---

## Quick Start

### Download a Prebuilt Binary

[GitHub Releases](https://github.com/JohnnyYang7/tersel/releases) has archives for Linux (x64, arm64), macOS (arm64, x64) and Windows (x64, arm64), built and tested by GitHub Actions, with `SHA256SUMS.txt`. Unpack one and run `tersel --help`. Windows may show a SmartScreen warning for the unsigned binary: choose "More info" → "Run anyway". Changes per version: [CHANGELOG.md](CHANGELOG.md).

### Build from Source (Zero External Dependencies)

Requires any C++17 compiler (`g++`, `clang++`, or MSVC).

```bash
# Linux / macOS / MinGW-w64
g++ -O2 -std=c++17 -pthread cpp/ailang.cpp -o tersel

# For a portable, self-contained binary (no MinGW runtime DLLs needed on Windows)
g++ -O2 -std=c++17 -static -pthread cpp/ailang.cpp -o tersel
```

### C++ Compiler Requirement

- `check` / `test` / `run` / `fmt` / `fix` / `patch` run on the built-in VM and need **no** C++ compiler.
- `build` (AOT) needs a C++17 compiler at run time: `g++` by default, or the one named in the `TERSEL_CXX` environment variable (e.g. `TERSEL_CXX=clang++`, or a full path to `g++`). If it is missing, `tersel build` stops with install guidance before writing any files.

### Run, Test, Format, and Compile

```bash
# Show version / usage
./tersel --version
./tersel --help

# Static type, effect, and contract validation
./tersel check examples/test_v04_features.ail

# Run embedded tests and entrypoint on the Bytecode VM
./tersel run examples/pi_10000_v04.ail

# Print VM deterministic memory statistics
AILANG_MEM_STATS=1 ./tersel run examples/pi_10000_v04.ail

# Normalize to canonical S-expr form
./tersel fmt examples/pi_10000.compact.ail

# Compile ahead-of-time to a native executable
./tersel build examples/pi_10000_v04.ail pi_10000_v04
./pi_10000_v04

# Run Phase 2 (v0.5), Phase 3 (v0.6), and Stage 4.1 (v0.7) feature suites
./tersel run examples/test_v05_phase2.ail
./tersel run examples/test_v06_phase3.ail
./tersel run examples/test_v07_mut.ail
./tersel build examples/test_v07_ffi.ail test_v07_ffi && ./test_v07_ffi

# Patch a single function and re-validate + normalize the module
./tersel patch <file> <fn_name> <patch_file_or_sexpr>

# Repair unbalanced `)` at line ends from the indentation (run this first on generated code)
./tersel fix <file>

# Print the short language guide to put in a model's prompt
./tersel guide
```

---

## Repository Layout

- [SPEC.md](SPEC.md) — Tersel language specification (target: v0.8.3) ([日本語](Document/jp/SPEC_jp.md))
- [GUIDE.md](GUIDE.md) — Short guide for models that write Tersel (`tersel guide`)
- [AGENTS.md](AGENTS.md) — Project design principles & development guidelines ([日本語](Document/jp/AGENTS_JP.md))
- [cpp/](cpp/) — C++17 reference implementation (`ast.hpp`, `parser.hpp`, `typecheck.hpp`, `vm.hpp`, `codegen.hpp`, `ailang.cpp`)
- [examples/](examples/) — Sample programs and benchmarks (`test_v04_features.ail`, `test_v05_phase2.ail`, `test_v06_phase3.ail`, `test_v07_mut.ail`, `test_v07_ffi.ail`, `pi_10000_v04.ail`, etc.)
- [Document/](Document/) — Design notes, benchmark reports (`01`–`05`), and roadmap (English; Japanese translations in `Document/jp/`)

---

## Roadmap

- **v0.4 (Completed)**: Flat `do`/`var` blocks, `for`/`forr`, `break`/`continue`, `when`/`guard`/`cond`, compound assignments, bitwise ops, `StrBuf`/`fmt`, `tersel fmt`, flat C++ AOT output.
- **v0.5 (Completed)**: Fixed-width primitives (`i8`–`u64`, `f32`), generic `Vec<T>`, `Arr<T,N>`, `Map<K,V>`, `Set<T>`, value `struct`/`enum`/`Tuple`, `Opt`/`Res`/`?` error propagation, exhaustive `match`, `defer`, `prop` property tests, `tersel patch`, RC=1 in-place CoW.
- **v0.6 (Completed)**: Monomorphized generics, `|>` stream fusion, zero-copy `Slice<T>`/`StrView`, `scan_lines`/`fields`/`split`/`join`, regex `re_*`, binary `Bytes` (`pack`/`unpack`), `!(fs)` I/O, `(use ...)` modules. (See [04_phase2_3_v06.md](Document/04_phase2_3_v06.md))
- **v0.7 (Completed / Stage 4.1)**: Strict whitelist-based `!(mut)` effect isolation (local fresh containers stay pure), `!(ffi)` effect, minimal C ABI `extern` & `link` (AOT-only, explicit VM guard). (See [05_v07_mut_ffi.md](Document/05_v07_mut_ffi.md))
- **v0.8 (Completed — Current / Stage 4.2)**: Ordered types, binary heap on `Vec`, `sort_by`, `keys`, `parse_int`, and one container semantics shared by the VM and AOT. (See [06_v08_containers.md](Document/06_v08_containers.md))
- **v0.9 (Planned / Stage 4.3)**: Thin 1-token FFI wrappers for CSV/table aggregation & numerical kernels, plus Python (`pandas`) vs. Tersel (AOT + C ABI) benchmarks.
- **v0.10 (Planned / Stage 4.4a)**: Structured data parallelism (`par_for`/`par_map`/`par_reduce`), `Tensor<T>` with AVX2/SIMD vectorization.
- **v1.0 (Planned / Stage 4.4b)**: DirectML/OpenVINO NPU offload, binary AST (`.tslb`), and v1.0 specification freeze.

---

## License

[MIT License](LICENSE)
