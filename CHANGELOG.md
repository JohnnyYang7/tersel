# Changelog

English | [日本語](Document/jp/CHANGELOG_jp.md)

All notable changes to Tersel are recorded here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).
Versions before 1.0 may change the language between minor versions. Full details of each language feature are in [SPEC.md](SPEC.md).

Prebuilt binaries are attached to [GitHub Releases](https://github.com/JohnnyYang7/tersel/releases) from v0.7.3 on.

## [0.8.5] - 2027-01-02

Fixes a VM bug that came with 0.8.4. If you use 0.8.4, please upgrade.

### Fixed
- VM: `break` or `continue` in a `forr`, and `?`, `break` or `continue` at any place after a `forr` in the same function, dropped one value too many from the operand stack. Programs could loop forever, stop with `vector::_M_range_check`, or go wrong in other ways. 0.8.3 and AOT builds are not affected.

### Changed
- The VM compiler checks that every expression leaves exactly one value, and stops with an internal error otherwise. A mistake of this kind can no longer reach a running program.
- `tools/jump_fuzz.py` also jumps out of `for` and `forr`, and puts a `forr` before each `?`. It used only `while` before, so it missed this bug.

## [0.8.4] - 2026-12-31

`?`, `break` and `continue` work at every place in an expression, in the VM and in AOT. Upgrading is recommended: the VM bug in `with` can give wrong results in correct programs.

repairbench on 16 new tasks (3 trials, n=48 per cell, `tersel guide` as the prompt): all 96 first replies in Tersel were correct (Haiku 48, Sonnet 48), and every program gave the same results in the VM and AOT. Python is still much shorter for the models to write: total output was 2285 ± 209 tokens against 485 ± 50 (Haiku) and 862 ± 84 against 280 ± 26 (Sonnet). Most of the gap is thinking.

### Added
- AOT: `?`, `break` and `continue` anywhere in an expression, as in `(some (+ (? a) (? b)))`. The build failed before.
- `tools/jump_fuzz.py`: puts `?`, `break` and `continue` at every place in an expression and compares the VM with AOT, side effects and memory included.
- `tools/aot_check.sh` and `tests/programs`: 48 programs written by models, run in the VM and as native binaries. Part of CI and of the release check.

### Changed
- `check` rejects a `defer` that would leave its block with `?`, `break` or `continue`.
- An error in the call of a `test` names the test and shows the form to write.

### Fixed
- VM: `with` on a struct that nothing else refers to released a local variable once too often. A container could become empty or change while in use.
- VM: `break` and `continue` skipped the `defer`s of the blocks they left; AOT ran them. A `defer` that ran because of `?` could see a later variable of the same name.
- VM: leaving a function or loop from the middle of an expression left operands on the stack, which leaked memory.

## [0.8.3] - 2026-12-31

A short guide for models replaces the specification in the prompt, and code that models naturally write is accepted. Fixes crashes and differences between the VM and AOT, found by a new type and value fuzzer.

repairbench on eight new tasks, used only for this comparison (6 trials, n=48 per cell, run side by side, both with v0.8.3 before the last fixes): giving the model `tersel guide` (6 KB) instead of SPEC.md (18 KB) cut the input of a request from about 9,900 to 4,200 tokens. Claude Sonnet wrote 254 ± 40 fewer output tokens (929 → 675); its first replies passed 46 of 48 times (48 with SPEC). Claude Haiku passed at the first try 48 of 48 times (38 with SPEC), with no clear change in output (1917 → 1730, -187 ± 123). All 192 trials ended correct. On the 20 older tasks Sonnet gained as much, but Haiku's output rose by 327 ± 129 on nine of them: with the short text it thinks before nearly every reply.

### Added
- `tersel guide` prints [GUIDE.md](GUIDE.md), the short language guide for prompts.
- `(at s i)` on a `str` gives the byte at `i` as a 1-byte `str`, so pipelines over a `str` work too. It passed `check` before and then crashed the VM.
- `tools/type_fuzz.py`: calls every built-in with combinations of argument types and values, and compares the results of the VM and AOT.

### Changed
- Changing a container inside a local container, as in `(vec_push (at g i) x)`, needs no `!(mut)` when the function allocated everything it stored there.
- The body of a `lam` may hold several items, and any body may consist of a single `val` / `var`.
- `<<` and `>>` by an amount outside 0..63 is a runtime error. The result differed between the VM and AOT.
- `(clamp x lo hi)` is `(max lo (min x hi))` in AOT too when `lo > hi`. `pow` on integers wraps on overflow and takes logarithmic time.
- `check` rejects an `entry` function that takes parameters. `run` called it with missing arguments.
- An unknown format in `pack` / `unpack` is a runtime error. It was read as 8 bytes.
- Clearer errors for `(- x)`, a bare `none`, and `val` / `var` in an `if` branch. AOT programs report runtime errors in the words of the VM.

### Fixed
- AOT: `bytes_set` and `unpack` did not check bounds and could write or read outside the buffer.
- AOT: a program with several `sort_by` calls could fail to build with g++ on x86-64, because a generated name (`__k8`) is a macro there. `at` on a `strv` or on a slice of a `(Vec str)` did not build.
- AOT: a function with a local variable called `result` could return 0 instead of its value, and one with a parameter called `result` did not build.
- AOT: names with characters that C++ does not allow, such as `leap?` or `day-no`, build.
- AOT: `break`, `continue` and `?` work inside a `match` and inside the value of `val`, `var` and `=`.
- A `void` expression inside a value, such as `(tup (put v 0 1) 2)` or `(some (sort v))`, is an error in `check`. It broke the AOT build.
- `slice_of` on `bytes` or on another slice is an error in `check`. It crashed the VM or read the wrong container.

## [0.8.2] - 2026-12-22

Bug fixes in the VM and AOT, found by having models solve nine new tasks. Upgrading is recommended: two of the bugs give wrong results or crash correct programs.

In that run (45 trials per model and prompt), 15 of the 18 first replies that failed test cases were correct; the VM was wrong. The earlier repairbench numbers are not affected: none of their failures passes with this version. The run also confirms the examples in SPEC §10 on tasks that were not used to choose them: with Claude Haiku total output fell from 2922 to 2112 tokens (-810 ± 216). Three more examples brought no further gain, so SPEC keeps two.

### Fixed
- **VM: `split` and `scan_lines` could read freed memory** while allocating the parts, and then fail with a `basic_string::substr` error or return wrong text, depending on how many strings were alive. Objects on the VM heap no longer move.
- **AOT: operands and arguments are evaluated from left to right**, as in the VM. C++ leaves the order open, so `(f (vec_pop v) (vec_pop v))` or `(/ (vec_pop v) (vec_pop v))` could swap its arguments in `tersel build`.
- `tersel build` works when MinGW g++ is installed under a path with a space, such as a Windows user profile.
- A function reached through `use` wins over a built-in of the same name, as one defined in the module does.

### Changed
- Defining a function, parameter, struct, enum, type or extern twice is an error. The last definition won silently in a module, and the first one across modules. The entry function of an imported module may still share its name with one of yours.
- Recursion may go 10,000 calls deep, up from 200, in the VM and AOT.
- AOT: `at` no longer copies the element when it is only read. A Game of Life on nested `Vec`s went from 1.09 s to 0.16 s of CPU time; summing a million CSV rows by key, also helped by a faster `split`, from 1.20 s to 0.94 s (medians of 5 runs on a loaded PC).
- VM: moving a number no longer goes through the reference counting code. 3,000 digits of pi went from 0.72 s to 0.62 s of CPU time (medians of 11 runs); programs dominated by containers are unchanged.
- SPEC documents `read_text` / `write_text`, evaluation order and the recursion limit.

## [0.8.1] - 2026-12-22

Less thinking per program: `)` at line ends are repaired by a tool, and code that models naturally write is accepted.

repairbench (11 tasks, 5 trials, n=55 per cell, v0.8.0 → v0.8.1 run side by side, `tersel fix` run by the harness on compile errors): total output tokens fell by 762 ± 118 with Claude Haiku (2386 → 1624), nearly all of it thinking (1745 → 1050). With Claude Sonnet thinking fell by 72 ± 23 (524 → 451) and total output by 102 ± 50 (1038 → 935). First-try passes (47 → 49 and 50 → 54 of 55) and code length did not change beyond noise. All 220 trials ended correct. SPEC is about 18% longer, so each request reads about 1,100 more input tokens. In a separate run that changed only the instructions, more than half of the saving came from the two complete examples now in SPEC §10.

### Added
- `tersel fix <file>`: repairs missing or extra `)` at line ends from the indentation. It writes the file only if the result passes `check`, and prints each changed line. `check` stays strict; its error carries a `[HINT]` when `fix` would work.
- A body may hold several items without `do`: `fn`, a `cond` branch and a `match` arm (as `when` and the loops already allowed). `if` branches still take one expression each.
- `cond` without `(_ ...)` when its branches are statements.
- A body may end with `val` / `var`; its value is `void`.
- SPEC §10 "Writing Tersel": layout rules and two complete examples.

### Changed
- The result of a function that always returns a container it allocated counts as local, so `(= xs (without xs k))` no longer makes a later `vec_push` need `!(mut)`.
- The `if branches mismatch` error says what to do when one branch is a statement.
- Source files with CRLF line endings are read the same way on every platform.

### Fixed
- **Effect check hole**: a local rebound to a parameter inside a nested `do` still counted as local, so a function without `!(mut)` could change its caller's container. This is now a `check` error; such functions need `!(mut)`.
- SPEC 0.8.0 said `(guard cond fallback)` returns from the function. It ends only the body it is in, whose value becomes `fallback`; at the top of a function body the two are the same. The behavior has not changed.
- SPEC listed `collect` without its type argument: it is `(collect T)`.

## [0.8.0] - 2026-12-22

Standard containers, and one meaning for them in the VM and AOT.

repairbench (11 tasks, 5 trials, n=55 per cell, v0.7.3 → v0.8.0 run side by side): finished code is shorter, by 20 ± 8 approximate tokens with Claude Haiku (286 → 266) and 26 ± 7 with Claude Sonnet (251 → 226). Total output tokens (2544 → 2652 and 1035 → 971) and first-try passes (49 → 44 and 54 → 52 of 55) did not change beyond noise. All 220 trials ended correct. Design notes: [Document/06_v08_containers.md](Document/06_v08_containers.md).

### Added
- **Ordered types**: `<` `<=` `>` `>=` and `sort` now work on `str`, `bool`, and `Tuple` / `Opt` / `struct` / `enum` made of ordered types, with one documented total order (`f64` keys: `-0.0` equals `0.0`, NaN last).
- `heap_push` / `heap_pop`: a binary min-heap on a plain `(Vec T)`.
- `(sort_by v (lam (x) key))` or `(sort_by v fn)`: stable sort by a pure key, computed once per element.
- `(keys m)`: the keys of a `Map` or elements of a `Set`, ascending. There was no way to list a `Map` before.
- `(parse_int s)` → `(Opt i64)`.

### Changed
- `Map` keys and `Set` elements must be ordered types; anything else is now a `check` error. Such programs already failed to compile, or compared by address, in `tersel build`.
- `Map` / `Set` in the VM are balanced trees instead of linear scans: 20,000 inserts plus 20,000 lookups went from 1.33 s to 0.05 s of CPU time.
- `==` on composites containing `f64` is exact in the VM, as in AOT. The 1e-9 tolerance now applies only to embedded `test` cases, at any depth, in both.
- A function defined in a module wins over a built-in of the same name, so existing programs that define `parse_int` or `keys` keep working. (Calling such a function from *another* module through `use` now reaches the built-in; rename it.)
- `split` with an empty separator is a runtime error. The VM returned an empty `Vec` and AOT split on whitespace; use `fields` for whitespace.

### Fixed
- VM: `sort` on a `Vec` of tuples, structs or enums ordered elements by internal ids.
- VM: `f64` `Map` keys closer than 1e-9 were merged.
- AOT: `==` on `Vec` / `Map` / `Set` compared addresses, and nested containers in embedded tests did too.
- AOT: struct keys did not compile; a struct holding a struct or enum that sorts after it by name did not compile.
- `(test t (== (f) 1) true)` reported `map::at`; the message now says what form a test takes.
- SPEC now says which way `(guard cond fallback)` goes: the result is `fallback` when `cond` is false.
- `tersel fmt` prints the shortest `f64` literal that reads back exactly (`0.1`, not `0.10000000000000001`).

## [0.7.3] - 2026-12-04

### Added
- `+` and `*` accept 2 or more operands: `(+ a b c)`, `(* a b c d)`. They fold left-associatively (`(+ (+ a b) c)`), so `f64` rounding matches the nested binary form. `-` and `/` stay binary.
- Bracket diagnostics point at the likely mistake. An unclosed `(` reports its line and leading tokens and, from indentation, the innermost list that is probably missing its `)`:
  `unclosed '(' opened at line 4: (val b ... (probably missing ')' before line 5)`.
  If the module closes early, the error names the `)` that closed it.
- Prebuilt binaries for Linux (x64, arm64), macOS (arm64, x64) and Windows (x64, arm64), built and tested by GitHub Actions on every `v*` tag, with `SHA256SUMS.txt`.
- `tools/fmt_roundtrip.sh` and a CI gate: for every example, `fmt` output passes `check`, `fmt` is idempotent, and `test` / `run` output is unchanged.

### Fixed
- `tersel fmt` no longer drops code. `match`, `write_text` / `write_bytes`, `set_*`, `map_has` / `map_del`, `re_*`, `pack` / `unpack`, struct / enum / tuple constructors, `call_t` and top-level `use` / `type` / `struct` / `enum` / `prop` / `type_params` were missing, so `fmt` broke `test_v05_phase2`, `test_v06_phase3` and `test_v07_mut`. Unknown AST nodes now make `fmt` fail instead of printing `(op)`.
- `tersel fmt` formats the file as written. It used to format the program after `use` resolution and monomorphization, which copied imported functions into the file and replaced generics with their instances (`Pair__Int__Str`).
- `tersel build` on macOS: AOT binaries link dynamically there (macOS has no static C runtime). The missing-compiler message now covers macOS.
- `examples/pi_10000.compact.ail` failed `check` since v0.7.2 (`if` branches Void vs Bool).

## [0.7.2] - 2026-12-03

Driven by repairbench (LLM code generation + repair loop, Python vs Tersel, 11 tasks, n=55 per cell): output tokens -29% (Claude Haiku) / -39% (Claude Sonnet), first-try passes 33 → 46 / 31 → 54 of 55.

### Added
- `and` / `or` accept 2 or more operands.
- SPEC: built-in signature tables and common pitfalls (section 9).

### Changed
- `put`, `=` and `while` return `void` like other statements, so statement forms can be mixed in `if` branches.

### Fixed
- `fmt` keeps the element type and items of `vec_lit` / `arr_fixed`.
- AOT embedded tests compare containers by value instead of by pointer identity.

## [0.7.1] - 2026-12-03

### Added
- `tersel --version` (`tersel 0.7.1 (commit)`) and `tersel --help`. Running with no arguments prints usage to stderr and exits non-zero.
- `tersel build` checks for the C++ compiler first (`g++`, or `TERSEL_CXX`) and stops with install guidance. VM commands never need a compiler.

## [0.7.0] - 2026-12-02

### Added
- Strict `!(mut)` effect: in-place container mutation (`put`, `vec_push`, `map_put`, `sort`, ...) needs `!(mut)` unless the target is a fresh local container.
- Minimal C ABI FFI, AOT-only: `(extern name ((arg Type)...) Ret)` with the `ffi` effect, and `(link "file.c" | "lib" | "-lfoo")` plus `tersel build --link / -l / -L`. Running a module with `extern` on the VM fails with an AOT-only message.

## [0.6.0] - 2026-11-30

### Added
- Monomorphized generics: `type_params` on functions and structs, `call_t`.
- Stream fusion pipelines: `(|> src (filter ...) (map ...) (take n) (sum | count | fold | any | all | collect | each))`, fused into one loop at compile time.
- Text, regex and binary primitives: `scan_lines`, `fields`, `split`, `join`, `trim`, `re_match`, `re_find`, `re_sub`, `bytes_*`, `pack`, `unpack`, `hash`, `sort`.
- Filesystem I/O with the `!(fs)` effect (`read_text`, `write_text`, `read_bytes`, `write_bytes`, `file_exists`) and modules with `(use "module.ail")`.

## [0.5.0] - 2026-11-30

Released together with 0.6.0 (same commit, no separate tag).

### Added
- Fixed-width numeric types (`i8` … `u64`, `f32`, `f64`) and `(as Type expr)`.
- Wrapping and bit/math operations: `+%`, `-%`, `*%`, `divmod`, `popcnt`, `clz`, `clamp`, `sin`, `cos`, `exp`, `log`, `floor`, `ceil`, `round`, ...
- Containers: `Vec`, `Arr`, `Slice`, `strv`, `Map`, `Set`; `type` aliases, `struct` (`make`, `.`, `with`), `enum`, `Tuple`.
- `Opt` / `Res`, `?`, exhaustive `match` with guards, `defer`, `prop` property tests, `tersel patch`.

## [0.4.0] - 2026-11-30

First public release.

### Added
- Canonical compact S-expression syntax (`mod`, `fn`, `do`, `val`, `var`, `when`, `guard`, `cond`, `for`, `forr`, compound assignment), pure-by-default functions with `!(eff)` effects, `pre` / `post` contracts and embedded `test` cases.
- Bytecode VM with a 16-byte `VMVal` and deterministic reference counting (`leaked=0`), and a C++17 AOT compiler (`tersel build`).
- `StrBuf` / `fmt`, `tersel fmt`.

[0.8.5]: https://github.com/JohnnyYang7/tersel/compare/v0.8.4...v0.8.5
[0.8.4]: https://github.com/JohnnyYang7/tersel/compare/v0.8.3...v0.8.4
[0.8.3]: https://github.com/JohnnyYang7/tersel/compare/v0.8.2...v0.8.3
[0.8.2]: https://github.com/JohnnyYang7/tersel/compare/v0.8.1...v0.8.2
[0.8.1]: https://github.com/JohnnyYang7/tersel/compare/v0.8.0...v0.8.1
[0.8.0]: https://github.com/JohnnyYang7/tersel/compare/v0.7.3...v0.8.0
[0.7.3]: https://github.com/JohnnyYang7/tersel/compare/v0.7.2...v0.7.3
[0.7.2]: https://github.com/JohnnyYang7/tersel/compare/v0.7.1...v0.7.2
[0.7.1]: https://github.com/JohnnyYang7/tersel/compare/v0.7.0...v0.7.1
[0.7.0]: https://github.com/JohnnyYang7/tersel/compare/v0.6.0...v0.7.0
[0.6.0]: https://github.com/JohnnyYang7/tersel/compare/v0.4.0...v0.6.0
[0.5.0]: https://github.com/JohnnyYang7/tersel/compare/v0.4.0...v0.6.0
[0.4.0]: https://github.com/JohnnyYang7/tersel/releases/tag/v0.4.0
