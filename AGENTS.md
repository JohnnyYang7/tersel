# Tersel — Project Development Rules & Design Guidelines

English | [日本語](Document/jp/AGENTS_JP.md)

Every language specification addition, VM/compiler change, and sample program must be evaluated against the goals and checklist below.

## 1. Core Goals

**Tersel** (initially prototyped as `AILang`) is a programming language optimized for **AI (LLM) code generation, automated self-verification, and native-speed execution**, rather than human manual readability. Every design decision must satisfy these three pillars:

1. **Efficiency & Native Speed**
   - AOT compilation (`tersel build`) must maintain **execution speed on par with or faster than hand-written native C++**.
   - The Bytecode VM (`tersel run` / `BytecodeVM`) must preserve the compact 16-byte trivially-copyable `VMVal` representation and deterministic reference counting + freelist reuse (**minimal memory footprint, `leaked=0`, high throughput**).
   - Never introduce runtime mechanisms that cause unpredictable latency or overhead, such as GC, dynamic typing, implicit lazy evaluation, virtual method tables, or exception stack unwinding.

2. **Token Minimization for LLM Code Generation**
   - Minimize both output token count (cost/latency) and generation error rates.
   - Adopt **BPE 1-token canonical vocabulary** (`i64`, `f64`, `str`, `vec`, `at`, `put`, `len`, `fmt`, `+=`, etc.), **immutable & pure-by-default semantics (0 tokens)**, and **flat control-flow constructs** (`do`, `var`, `for`, `guard`, `|>` stream fusion) to curb nesting and closing-parenthesis bloat.
   - Enforce **One Feature, One Canonical Form**. Avoid extreme low-level symbolization such as sequential variable numbering (`v0`, `v1`) with `goto` flattening, as it degrades LLM semantic attention and destroys compiler optimization metadata (SIMD, bounds elimination, parallelization).
   - Minimize multi-turn repair tokens via function/AST-node local patching (`tersel patch`) and contract-driven property testing (`prop`).

3. **Deterministic Safety & Integrated Self-Verification**
   - Enforce strict static typing (no implicit numeric coercion, no `null`), explicit effect tracking (`io`, `mut`, `fs`, etc.), `pre`/`post` contracts, and embedded `test`/`prop` cases so defects are caught at compile time or immediately before execution.

## 2. Design Gate Checklist (Required for New Features)

Before adding any syntax, opcode, or built-in:

- [ ] **No Duplication / Canonical Consistency**: Does it duplicate an existing AST node, opcode, or built-in? Is it merely human-oriented syntactic sugar (TIMTOWTDI)?
- [ ] **Token Efficiency**: Does it measurably reduce generated token count (`compare_tokens.py`)?
- [ ] **VM & AOT Parity + Speed**: Does it work on both `BytecodeVM` and `CppCodegen` without bloating `VMVal` (>16 bytes) or breaking `leaked=0` under `AILANG_MEM_STATS=1`?
- [ ] **Optimizer-Friendly**: Does it preserve loop bounds, purity, and ownership facts needed for AOT inlining, SIMD vectorization, and multicore/NPU offloading?
- [ ] **Docs & Tests Synced**: Are [SPEC.md](SPEC.md), unit tests, and benchmark comparisons updated?

## 3. Repository Documents

| Path | Role |
|---|---|
| [README.md](README.md) | Project overview, benchmarks, quick start ([日本語](Document/jp/README_jp.md)) |
| [CHANGELOG.md](CHANGELOG.md) | Changes per version ([日本語](Document/jp/CHANGELOG_jp.md)) |
| [SPEC.md](SPEC.md) | Tersel language specification (target: v0.8.5) ([日本語](Document/jp/SPEC_jp.md)) |
| [GUIDE.md](GUIDE.md) | Short guide for models that write Tersel, printed by `tersel guide`. After a change run `python tools/gen_guide.py` and rebuild |
| [Document/01_primes_1000.md](Document/01_primes_1000.md) | Report #1: S-expr & C++ AOT baseline ([日本語](Document/jp/01_primes_1000_jp.md)) |
| [Document/02_pi_10000.md](Document/02_pi_10000.md) | Report #2: `BytecodeVM` & deterministic RC ([日本語](Document/jp/02_pi_10000_jp.md)) |
| [Document/03_language_spec_plan.md](Document/03_language_spec_plan.md) | Report #3: 10-language survey & v0.4–v1.0 roadmap ([日本語](Document/jp/03_language_spec_plan_jp.md)) |
| [Document/04_phase2_3_v06.md](Document/04_phase2_3_v06.md) | Report #4: Phase 2 (v0.5) & Phase 3 (v0.6) implementation ([日本語](Document/jp/04_phase2_3_v06_jp.md)) |
| [Document/05_v07_mut_ffi.md](Document/05_v07_mut_ffi.md) | Report #5: Stage 4.1 (v0.7) strict `!(mut)` & C ABI FFI ([日本語](Document/jp/05_v07_mut_ffi_jp.md)) |
| [Document/06_v08_containers.md](Document/06_v08_containers.md) | Report #6: v0.8 ordered types, heap, `sort_by`, `keys` & VM/AOT parity ([日本語](Document/jp/06_v08_containers_jp.md)) |
| `cpp/` | C++17 reference implementation (`ast.hpp`, `parser.hpp`, `typecheck.hpp`, `vm.hpp`, `codegen.hpp`, `indent_fix.hpp`, `big_stack.hpp`, `ailang.cpp`) |
| `compare_tokens.py` | Byte, line, and approximate LLM token counter |
| `examples/` | Sample programs and benchmarks |

## 4. Commit Attribution (AI Agents)

When an AI agent creates a git commit, append the corresponding `Co-Authored-By` trailer at the end of the commit message so commit ratios are visible on GitHub Insights (both use `type: User` GitHub accounts):

- **Gemini (Antigravity)**: `Co-Authored-By: Gemini <200291788+gemini-code-assist@users.noreply.github.com>`
- **Claude**: `Co-Authored-By: Claude <noreply@anthropic.com>` (or model-qualified name such as `Claude Opus 5.5 <noreply@anthropic.com>`)
