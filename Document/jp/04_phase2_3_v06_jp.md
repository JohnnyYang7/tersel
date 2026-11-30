# Tersel (v0.6) — Phase 2 (v0.5) & Phase 3 (v0.6) 実装レポート

[English](../04_phase2_3_v06.md) | 日本語

## 1. 結論（サマリー）

[03_language_spec_plan_jp.md](03_language_spec_plan_jp.md) のロードマップに従い、**Phase 2（v0.5）および Phase 3（v0.6）** の全機能を C++17 リファレンス実装（`cpp/`）へ統合し、`BytecodeVM`（`leaked=0`）および `CppCodegen`（AOT ネイティブ実行ファイル）の双方で動作検証および GitHub Actions CI 統合を完了した。

1. **`VMVal` 16 バイト制約の厳守**: `VMVal` は引き続き **16 bytes trivially copyable**（`static_assert` 検証済み）を維持。新規の複合型（`Vec`, `Arr`, `Slice`, `Map`, `Set`, `Obj`, `Sum`, `Bytes`）はすべてフリーリスト付きの専用アリーナプールへ格納し、再帰的 `retain`/`release` によりリークゼロ（`leaked=0`）を保証した。
2. **コンパイル時ゼロオーバーヘッド変換**:
   - **単相化ジェネリクス（`monomorphize_program`）**: `type_params` を持つジェネリック関数・構造体をコンパイル時に具象型（`id__Int`, `Pair__Int__Str` 等）へ展開し、VM・AOT ともに実行時ボクシングを排除した。
   - **ストリーム融合（`desugar_pipe`）**: `|>` パイプライン（`filter`, `map`, `take`, `fold`, `sum`, `count`, `any`, `all`, `collect`, `each`）をコンパイル時に単一 `for` ループへ融合展開し、中間配列アロケーションをゼロ化した。
3. **安全性・契約・局所修復の強化**:
   - `Opt<T>`, `Res<T, E>`, `Bool`, `enum`, リテラルに対する静的網羅性検査付き `match`（ガード `when` を考慮）。
   - 決定論的 `defer` スコープ（VM スタック解放および AOT `AilDefer` RAII）。
   - 決定論的 PRNG による `prop` プロパティテスト自動実行、および型検査・正規化付きの関数単位パッチ `tersel patch`。

---

## 2. 実装機能一覧

### 2.1 Phase 2（v0.5）

| 領域 | 実装仕様 | VM / AOT 実装方式 |
| :--- | :--- | :--- |
| **固定幅数値型** | `i8`, `i16`, `i32`, `i64`, `u8`, `u16`, `u32`, `u64`, `f32`, `f64`, `(as T expr)` | VM `WRAP_I`/`WRAP_F`、AOT ネイティブ `int8_t`〜`uint64_t` / `float` / `double` |
| **ビット・数値演算** | `+%`, `-%`, `*%`, `divmod`, `popcnt`, `clz`, `clamp`, `sin`〜`round` | `OpCode::WADD_I`/`DIVMOD_I`/`POPCNT_I`/`CLZ_I`・`BuiltinId`、AOT `<cmath>`/`std::clamp` |
| **コンテナ・ビュー** | `(Vec T)`, `(Arr T N)`, `(Slice T)`, `strv` | アリーナ `VecSlot`/`SliceSlot`、AOT `std::shared_ptr<std::vector<T>>` / `AilSlice<T>` |
| **複合型・直和型** | `type`, `struct`（`make`, `.`, `with`）, `enum`, `(Tuple T...)` | `ObjSlot`（`with` 時 `rc == 1` In-place CoW）・`SumSlot`、AOT 値型 `st_*` / `en_*` |
| **連想コンテナ** | `(Map K V)`（`map_new`, `map_get`, `map_put`, `map_has`, `map_del`, `madd`）, `(Set T)` | `MapSlot`/`SetSlot`、AOT `std::map` / `std::set` |
| **エラー処理・マッチ** | `(Opt T)`, `(Res T E)`, `(? expr)`, `when` ガード付き網羅的 `match` | AOT `std::optional<T>` / `AilRes<T,E>`、`TypeChecker` による網羅性検査 |
| **後始末・検証・修復** | `defer`, `prop`（20 ケース PRNG）, `tersel patch` | VM `active_defers`・AOT `AilDefer` RAII、`tersel patch` による型検証＋整形 |

### 2.2 Phase 3（v0.6）

| 領域 | 実装仕様 | 実装方式 |
| :--- | :--- | :--- |
| **ジェネリクス** | `(fn name (type_params T...) ...)`, `(struct Name (type_params T...) ...)`, `(call_t ...)` | `parser.hpp` でのコンパイル時単相化展開 |
| **ストリーム融合** | `\|>` + `filter`, `map`, `take`, `fold`, `sum`, `count`, `any`, `all`, `collect`, `each` | 単一ループ AST 融合（`desugar_pipe`） |
| **テキスト・正規表現** | `scan_lines`, `fields`, `split`, `join`, `trim`, `re_match`, `re_find`, `re_sub` | `BuiltinId`・AOT `<regex>` / 文字列ヘルパー |
| **バイナリ・FS I/O** | `bytes`, `pack`/`unpack`, `!(fs)`（`read_text`, `write_text`, `read_bytes`, `write_bytes`, `file_exists`）, `hash`, `sort` | `BytesSlot`・`<fstream>`、`TypeChecker` による `!(fs)` エフェクト検査 |
| **モジュール** | `(use "module.ail")` | 相対パス解決・循環参照検出付き再帰統合（`resolve_uses_rec`） |

---

## 3. 検証結果

`g++ -O2 -std=c++17 -Wall -Wextra`（警告ゼロ）、`AILANG_MEM_STATS=1`、および Linux CI（`ubuntu-latest`）にて以下をすべて通過した：

| 検証対象 | VM 実行結果 | VM メモリ統計（`leaked`） | AOT（`tersel build`） |
| :--- | :--- | :--- | :--- |
| `examples/test_v04_features.ail` | 8/8 テスト通過、`main() => 146` | `Str leaked=0`, `Arr leaked=0`, `Ext leaked=0` | 通過、`main() => 146` |
| `examples/pi_10000_v04.ail` | 2/2 テスト通過、`main() => 10000` | `Str(alloc=9, leaked=0)`, `Arr(alloc=3, leaked=0)` | 通過、`main() => 10000` |
| `examples/test_v05_phase2.ail` | 7/7 テスト + 2/2 `prop`（各20回）通過、`main() => 291` | `Str leaked=0`, `Ext(alloc=28, free=28, leaked=0)` | 通過、`main() => 291` |
| `examples/test_v06_phase3.ail` | 4/4 テスト通過、`main() => 123628` | `Str(alloc=16, leaked=0)`, `Ext(alloc=14, leaked=0)` | 通過、`main() => 123628` |
| `test_ailang.py` | 6/6 テスト通過 | — | — |
| `tersel patch` | 関数差し替え → `check` 通過 | — | — |
