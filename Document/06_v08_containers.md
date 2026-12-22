# Tersel (v0.8) — Ordered Types, Heap, `sort_by`, `keys` & VM/AOT Container Parity

English | [日本語](jp/06_v08_containers_jp.md)

## 1. Summary

repairbench showed that finished Tersel programs were about twice as long as the Python ones. Reading the generated code, much of the difference was hand-written insertion sorts, linear minimum searches, parallel key/value vectors and digit parsers. v0.8 adds the missing containers. While probing them, we also found that the VM and AOT disagreed on what a container *means*, so v0.8 first defines one order and one equality, then builds everything on it.

## 2. What was wrong in v0.7.3

Small probe programs, run on both backends:

| Program | VM | AOT |
|---|---|---|
| `sort` a `Vec` of tuples | wrong order (compared internal ids) | correct |
| `Map` with `f64` keys `1.0` and `1.0000000001` | merged into one key | two keys |
| `Map` with struct keys | works | C++ compile error |
| `Map` with `(Vec i64)` keys | compared by value | compared by address |
| `(== (vec_lit i64 1 2) (vec_lit i64 1 2))` | `true` | `false` |
| `(split "x" "")` | empty `Vec` | split on whitespace |
| struct `Aa` holding struct `Zz` | works | C++ compile error (declared in name order) |
| `(< "a" "b")` | `check` error | `check` error |
| 20,000 `map_put` + 20,000 `map_has` | 13.3 s (linear scan) | not measured |

## 3. Design

- **Ordered types.** Numbers, `str`, `bool`, and `Tuple` / `Opt` / `struct` / `enum` made only of those. One rule decides what may be compared with `<`, sorted, pushed on a heap, or used as a `Map` key or `Set` element. The type checker enforces it (`is_ordered_type` in `ast.hpp`).
- **One total order, implemented twice.** `vmval_cmp` (VM) and `ail_cmp` (AOT runtime). `f64` needs a decision here: with IEEE `<`, a NaN key makes `std::map` undefined behaviour. As a key or inside a composite, NaN sorts last and equals itself, and `-0.0` equals `0.0`. Plain `f64` operators stay IEEE.
- **One equality.** `==` is deep and exact in both backends. The 1e-9 tolerance exists only for embedded `test` cases.
- **Heap without a new type.** `heap_push` / `heap_pop` work on `(Vec T)`, like Python's `heapq`. `len`, `at` and `|>` keep working, and there is nothing new to construct. The cost is that popping from an unordered `Vec` is not caught; SPEC says the order is then unspecified.
- **`sort_by` without closures.** The key is expanded inline into a loop that fills a key vector, followed by one stable sort. The key is type-checked with no effects and no local containers, so it cannot change the `Vec` being sorted.
- **`keys` as the only way to iterate a map.** It returns a sorted `Vec`, which every existing loop and pipeline accepts.
- **Module functions win over built-ins.** LLM-written programs already define their own `parse_int` (seen in repairbench runs). Without this rule, the new built-in would have broken them.

## 4. Results

VM `run` time, v0.7.3 → v0.8.0, runs interleaved on a shared machine:

| Program | v0.7.3 median (s) | v0.8.0 median (s) | runs each |
|---|---|---|---|
| `pi_10000_v04.ail` | 8.975 | 8.768 | 3 |
| `primes_1000.compact.ail` | 0.046 | 0.052 | 7 |
| 2,000,000 `madd` on 8 `i64` keys | 0.215 | 0.178 | 5 |
| 2,000,000 `madd` on 8 `str` keys | 0.313 | 0.340 | 5 |
| 20,000 `map_put` + 20,000 `map_has` | 13.3 | 0.20 | 1 |

Only the last row is a clear change; the others are within what a busy machine produces.

Reference solutions (approximate tokens, whitespace excluded; all pass 13/13 cases):

| Task | Python | v0.7.3 | v0.8.0 | change |
|---|---|---|---|---|
| dijkstra_shortest | 210 | 274 | 179 | -35% |
| eval_rpn_tokens | 144 | 304 | 118 | -61% |
| lru_cache | 154 | 388 | 208 | -46% |
| merge_intervals | 108 | 256 | 160 | -38% |
| topological_sort | 182 | 221 | 207 | -6% |
| **total** | **798** | **1443** | **872** | **-40%** |

These are hand-written, and the five tasks were chosen because they need containers. Some of the gain is simply better code: the old `lru_cache` solution did not use `Map` although it could have. They show what is possible, not what an LLM will write; that needs a repairbench run.

## 5. Alternatives not taken

- **A `Heap` type**: needs its own constructor, `len`, peek and iteration for the same job.
- **Sorted array for the VM `Map`**: lookups are fast, but each insert moves half the array on average. A balanced tree also gives the VM the same structure as AOT.
- **Excluding `f64` from keys**: simpler, but `(Tuple f64 i64)` is the natural priority-queue element.
- **Deque**: a queue is already `(at q head)` plus `(+= head 1)`. `pop_front` would save about 9 approximate tokens per queue loop, too little for a new container.

## 6. Known limits

- `u64` values of 2^63 and above compare as negative in the VM. This is older than v0.8.
- If an imported module defines a function named like a built-in, calls from the importing module reach the built-in.
- A struct or enum that contains itself by value now gets a clear `build` error; hold it in a `Vec`.
