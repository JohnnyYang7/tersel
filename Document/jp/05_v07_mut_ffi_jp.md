# Tersel (v0.7) — 厳格な `!(mut)` エフェクト分離と C ABI FFI (`extern` / `link`) 最小版 実装レポート

[English](../05_v07_mut_ffi.md) | 日本語

## 1. 概要

[03_language_spec_plan_jp.md](03_language_spec_plan_jp.md) で段階分割した Phase 4 ロードマップに従い、**v0.7（Stage 4.1）** として、今後の高レベルライブラリ連携およびデータ並列化の土台となる 2 機能を実装・検証しました。

1. **ホワイトリスト方式による厳格な `!(mut)` エフェクト分離**:
   - 非ローカルなコンテナに対する破壊的操作（`put`, `vec_push`, `vec_pop`, `sb_push`, `sb_fmt`, `map_put`, `map_del`, `madd`, `set_add`, `set_del`, `bytes_set`, `sort`）には静的に `!(mut)` エフェクトを必須化しました。
   - 関数内で新規生成されたローカルコンテナ（`vec`, `vec_new`, `vec_lit`, `arr_fixed`, `sbuf`, `map_new`, `set_new`, `bytes_new`, `pack`, `scan_lines`, `fields`, `split`）の変更は**局所可変性として純粋扱い**とし、既存のサンプル（`pi_10000_v04.ail` 等）と 100% 後方互換を維持しています。
   - `!(mut)` 関数を呼ぶ場合でも、参照コンテナ引数がすべてローカル新規生成であれば呼び出し元に `!(mut)` を要求しないため、局所的な可変操作を純粋関数の部品として合成できます。
   - `set` による再代入・ループ内再代入・構造体フィールド内コンテナ（`. b items`）・入れ子コンテナ（`at vv 0`）・関数戻り値経由の別名はいずれも非ローカル扱いとし、すり抜けを塞いでいます。
2. **C ABI FFI 最小版（`!(ffi)`, `extern`, `link`）— AOT 専用**:
   - `(extern name ((arg Type)...) RetType [!(ffi ...)])` と `(link "file_or_lib")`（`use` インポート経由のマージ対応）を導入しました。
   - `tersel build` は `extern "C"` プロトタイプを出力し（`Str` は `const char*` として受け渡し、戻り値は `ail_from_cstr` で即コピー）、`.c` ファイルは `g++ -x c -O2 -c` で別コンパイル、リンク文字列は安全な文字集合のみ許可、CLI の `--link` / `-l` / `-L` にも対応します。
   - `BytecodeVM`（`tersel run` / `tersel test`）は `extern` を含むモジュール実行時に黙って落ちず、`extern (FFI) functions are AOT-only; use \`tersel build\`` の明確なエラーで終了コード 1 を返します。

---

## 2. 実装内容

| 領域 | 内容 | 対象ファイル |
| :--- | :--- | :--- |
| **AST・型ヘルパ** | `is_ref_container_type`, `is_ffi_safe_type`（`i8`〜`u64`, `f32`/`f64`, `Bool`, `Str`, 戻り値のみ `Void`） | `cpp/ast.hpp` |
| **パーサ・フォーマッタ** | `(link ...)` / `(extern ...)` パース（`ffi` 自動付与）、`use` マージ、`tersel fmt` 正規出力 | `cpp/parser.hpp` |
| **静的型・エフェクト検査** | `valid_effects_ = {"io", "fs", "mut", "ffi"}`、ホワイトリスト `local_owned_` 追跡、ローカル専用 `!(mut)` 呼び出し免除、予約名・接頭辞衝突禁止（`main`, `abs`, `div`, `fn_`/`ail_`/`v_`/`st_`/`en_`/`__`） | `cpp/typecheck.hpp` |
| **AOT コード生成・リンク** | `extern "C"` 宣言、`gen_call()`（`.c_str()` / `ail_from_cstr()`）、`.c` 別コンパイル（`-x c -c`）、リンク文字検証、CLI `--link` / `-l` / `-L` | `cpp/codegen.hpp`, `cpp/ailang.cpp` |
| **VM ガード** | `extern` 存在時の AOT 専用エラー送出（`run` / `test` 双方） | `cpp/vm.hpp` |
| **テスト・CI** | `examples/ffi_helper.c`, `examples/test_v07_ffi.ail`, `examples/test_v07_mut.ail`, `examples/test_v07_mut_reject.ail`、GitHub Actions CI 更新 | `examples/`, `.github/workflows/ci.yml` |

> [!NOTE]
> **FFI 文字列所有権の前提**: `Str`（`const char*`）を返す `extern` 関数は、静的バッファまたは借用ポインタ（あるいは `NULL` → `""` に変換）を返す前提です。Tersel 側は `ail_from_cstr()` で即座にコピーし、返却ポインタを `free()` しません。

---

## 3. 検証結果

`g++ -O2 -std=c++17 -Wall -Wextra`（警告 0）、`AILANG_MEM_STATS=1`、および Python テストで検証済み：

| スイート / 検証項目 | VM (`tersel run`) | VM メモリ (`leaked`) | AOT (`tersel build`) |
| :--- | :--- | :--- | :--- |
| `examples/math_and_text.ail.json` | 3/3 PASS | `leaked=0` | — |
| `examples/primes_1000.compact.ail` | 6/6 PASS (`168`) | `leaked=0` | — |
| `examples/pi_10000_v04.ail` | 2/2 PASS (`10000`) | `Str(alloc=9, leaked=0)` | PASS |
| `examples/test_v04_features.ail` | 8/8 PASS (`146`) | `leaked=0` | PASS |
| `examples/test_v05_phase2.ail` | 7/7 + 2/2 `prop` PASS (`291`) | `Ext(alloc=28, leaked=0)` | PASS |
| `examples/test_v06_phase3.ail` | 4/4 PASS (`123628`) | `Str/Ext leaked=0` | PASS |
| `examples/test_v07_mut.ail` | 3/3 PASS (`124`) | `Str(8)/Ext(17) leaked=0` | PASS (`124`) |
| `examples/test_v07_mut_reject.ail` | `check` が正しく拒否（`!(mut)` なしの非ローカル変更） | — | — |
| `examples/test_v07_ffi.ail` | `check` PASS、`run`/`test` は AOT 専用エラーで終了 | — | PASS (`179`) |
| エイリアス・予約名エッジケース | `set` 別名・構造体フィールド・入れ子 `Vec`・関数戻り値別名・`extern abs` すべて拒否、ローカル引数での `!(mut)` 呼び出しは許可 | — | — |
| `test_ailang.py` | 6/6 PASS | — | — |

---

## 4. 次のステップ（v0.8 — Stage 4.2）

- C ABI ライブラリの上に、CSV/テーブル集計・数値計算向けの薄い 1 トークン語彙ラッパーモジュール（`.ail`）を試作する。
- **Python (`pandas`) vs. Tersel (AOT + C ABI)** でトークン数・実行速度・メモリ使用量を実測比較する。
