#pragma once
// Generated from GUIDE.md by tools/gen_guide.py. Do not edit.
namespace ailang {
inline constexpr const char* guide_text = R"GUIDE(# Tersel guide

Tersel is a small, statically typed language written as S-expressions: `(op arg ...)`. Think of the program as you would in Python, then write it down in the forms below. Every form you need is listed here.

## Rules that prevent most errors

- Assignments, `put`, `vec_push`, `when`, loops and other statements have type `void`. Both branches of an `if`, and all branches of a `cond`, must have one type. When the branches are statements, write `cond` without `_`, or `when` instead of `if`.
- `if` takes exactly one form per branch; group several with `(do ...)`. Every other body takes any number of forms.
- An empty `Vec` and `none` name their type: `(vec_lit i64)`, `(none i64)`.
- `for` stops before its end, `forr` includes its end: `(for i 0 n ...)`, `(forr i (- n 1) 0 -1 ...)`.
- `guard` states what must hold for the function to go on: `(guard (> n 0) 0)` returns 0 when `n` is not positive. It is the opposite of "if c, return".
- Reading outside a `Vec` or `str` stops the program. `and` / `or` skip the rest once decided, so test the index first.

## Module

```tersel
(mod name
  (struct P (x i64) (y i64))
  (enum Shape (Circle i64) (Empty))
  (fn add ((a i64) (b i64)) i64 (+ a b))
  (test t1 (add 1 2) 3))
```

- A function body is a sequence of forms; the last one is the result. There is no `return`.
- Functions are defined only at module level. There are no closures; pass what a helper needs.
- `(test name (f args...) expected)` calls one function of the module.
- A function that changes a container passed to it is marked: `(fn fill ((v (Vec i64))) void !(mut) ...)`. Containers it created itself, and what they hold, can be changed without a mark.

## Types

`i64` `f64` `str` `bool` `void`, `(Vec T)` `(Map K V)` `(Set T)` `(Opt T)` `(Tuple A B)`, structs, enums. No implicit conversion: `(to_float n)`, `(to_int x)`. Containers are references; structs and tuples are values.

## Statements (all of them have type `void`)

| Form | Meaning |
|---|---|
| `(val x e)` / `(var x e)` | new constant / variable, visible to the end of this body |
| `(= x e)`, `(+= x e)` `-=` `*=` `/=` `%=` | assignment |
| `(when c body...)` | `if` without `else` |
| `(for i a b body...)` | `i` from `a` up to `b - 1` |
| `(forr i a b step body...)` | `i` from `a` to `b` inclusive, any step |
| `(while c body...)`, `(break)`, `(continue)` | |

## Choice

- `(if c a b)`: an expression.
- `(cond (c1 body...) (c2 body...) (_ body...))`.
- `(match opt ((some v) body...) (none body...))`, `(match shape ((Shape::Circle r) ...) ((Shape::Empty) ...))`.
- `(guard c value)`: use it at the top of a function; goes on if `c` holds, otherwise returns `value`.

## Operators

- `+` `*` `and` `or` take 2 or more arguments; `-` `/` `%` `==` `!=` `<` `<=` `>` `>=` take 2; `(not b)`.
- `/` and `%` on `i64` truncate toward zero. Negative literals are `-1`; negate with `(- 0 x)`.
- `min` `max` take 2; `abs`, `pow`; `sqrt` on `f64`.
- `==` compares any values deeply. `<` also works on `str`, tuples and structs, field by field.

## Containers

| Form | Result |
|---|---|
| `(vec_lit i64 1 2 3)`, empty `(vec_lit i64)`, `(vec_new i64 n 0)` | new `Vec` |
| `(at v i)`, `(len v)` | element, length; `v` is a `Vec` or a `str` (then `at` gives a 1-byte `str`) |
| `(put v i x)`, `(vec_push v x)`, `(vec_pop v)` | change `v`; `vec_pop` returns the last element |
| `(sort v)`, `(sort_by v (lam (x) key))` | sort in place, ascending, stable; key `(tup (- 0 a) b)` for several criteria |
| `(heap_push v x)`, `(heap_pop v)` | min-heap in a `Vec`; items such as `(tup cost node)` |
| `(map_new str i64)`, `(map_put m k v)`, `(map_get m k)` | `map_get` gives an `Opt` |
| `(map_has m k)`, `(map_del m k)`, `(madd m k d)` | `madd` adds `d` to the number at `k`, starting from 0 |
| `(set_new i64)`, `(set_add s x)`, `(set_has s x)`, `(set_del s x)` | |
| `(keys m)` | new `Vec` of keys (or `Set` elements), ascending |
| `(tup a b)`, `(tup_get t 0)` | tuple |
| `(make P 1 2)`, `(. p x)`, `(with p x 10)` | struct: new, field, changed copy |
| `(some x)`, `(none i64)` | `Opt` values |

## Strings

| Form | Result |
|---|---|
| `(cat a b ...)`, `(fmt "{}={}" k v)`, `(int_to_str n)` | `str` |
| `(slice s from to)` | bytes `from` to `to - 1`; `len`, `at` and `slice` count bytes, which are characters in ASCII text |
| `(split s ",")`, `(fields s "")` | `Vec` of parts; `fields` with `""` splits on runs of whitespace and drops empty parts |
| `(join v ",")`, `(trim s)`, `(str_upper s)`, `(str_lower s)`, `(str_replace s old new)` | `str` |
| `(str_contains s part)` | `bool` |
| `(parse_int s)` | `Opt`; `none` unless all of `s` is a decimal integer, `-` allowed |
| `(sbuf)`, `(sb_push b s)`, `(sb_str b)` | build a long string piece by piece |

## Pipelines

`(|> xs (filter (lam (x) ...)) (map (lam (x) ...)) (take n) (sum))`. The last step is one of `(sum)` `(count)` `(any (lam (x) ...))` `(all (lam (x) ...))` `(collect T)` `(each (lam (x) body...))`. `xs` is a `Vec` or a `str`.

## Layout

Indent children deeper than their parent and siblings equally. Do not count the `)` at the end of a block; `tersel fix` corrects them from the indentation.

## Examples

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
)GUIDE";
}
