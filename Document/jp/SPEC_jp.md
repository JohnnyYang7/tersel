# Tersel v0.4 言語仕様書

[English](../../SPEC.md) | 日本語

Tersel（初期試作名：AILang）は、AI エージェントのために設計された、決定論的・省トークン・静的型付けプログラミング言語です。
決定論的参照カウントを備えた Bytecode VM（`tersel run`）上で動作し、ネイティブ C++17 バイナリへ事前コンパイル（`tersel build`）できます。

ソースファイルの拡張子は `.tsl` です（後方互換のため `.ail` および `.compact.ail` も受理します）。

## 中核設計原則

1. **正準 S式 / JSON AST**: 演算子優先順位の罠やインデントエラーを排除。`tersel fmt` により任意のモジュールを 1 トークン正準 S式フォームへ正規化できます。
2. **厳格な静的型付け**: `i64` (`Int`), `f64` (`Float`), `str` (`Str`), `bool` (`Bool`), `void` (`Void`), `sbuf` (`StrBuf`), `IntArr` をサポート。暗黙の数値型変換はありません（`to_float` / `to_int` が必須）。
3. **純粋デフォルトと明示的エフェクト**: エフェクト指定のない関数は純粋関数となります。副作用を持つ関数のみ `!(io)`（または `(eff io)`）を宣言します。
4. **契約による設計（`pre` / `post`）**: 関数ごとに事前条件（`pre`）と事後条件（`post`、`result` を参照可能）を記述できます。
5. **統合テスト（`test`）**: 単体テストをモジュール内に直接埋め込み、`run` 実行前や `build` 時に自動検証します。

## コンパクト S式構文（v0.4 正準形）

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

## サポートされる演算・構文

### 束縛とフラットブロック
- `(do stmt1 stmt2 ... last_expr)` — フラット逐次ブロック
- `(val name expr)` / `(var name expr)` — `do` ブロック内のローカル束縛（`(let name val body)` も互換）
- `(guard cond fallback)` — `do` ブロック内の早期フォールバック
- `(= name expr)` — 変数再代入（`set`）
- `(+= x v)`, `(-= x v)`, `(*= x v)`, `(/= x v)`, `(%= x v)` — 数値複合代入
- `(&= x v)`, `(|= x v)`, `(^= x v)` — 整数ビット複合代入

### 制御構文
- `(if cond then_expr else_expr)`
- `(when cond body...)` — 単一分岐条件（戻り値 `void`）
- `(cond (c1 e1) (c2 e2) ... (_ default))` — 多分岐条件
- `(while cond body...)`
- `(for i start end body...)` — 有界昇順ループ（`start <= i < end`）
- `(forr i start end step body...)` — ステップ指定ループ（`step >= 0` なら `<= end`、`step < 0` なら `>= end`）
- `(break)` / `(continue)` — ループ制御

### 数値・ビット演算
- 算術演算（同一数値型 `i64` または `f64`）：`+`, `-`, `*`, `/`, `pow`, `abs`, `min`, `max`
- 整数のみ：`%` (`mod`), `&`, `|`, `^`, `~`, `<<`, `>>`
- 浮動小数点のみ：`sqrt`
- 型変換：`to_float` (`i64 -> f64`), `to_int` (`f64 -> i64`)

### 文字列と `StrBuf`
- `(fmt "pattern" args...)` — コンパイル時解析フォーマット（`{}` および `{:0Nd}` / `%0Nd`）
- `(sbuf)` — 可変文字列バッファ（`sbuf`）を生成
- `(sb_push sb str)` — `sbuf` へ文字列を追記（`void`）
- `(sb_fmt sb "pattern" args...)` — `sbuf` へフォーマット済み値を追記（`void`）
- `(sb_str sb)` — `sbuf` から `str` を抽出
- `(len x)` — `str`, `IntArr`, `sbuf` の長さを取得
- `(cat s1 s2 ...)`, `(slice s start end)`, `(str_contains s sub)`, `(str_replace s old new)`, `(str_upper s)`, `(str_lower s)`, `(int_to_str n)`, `(float_to_str x)`

### 配列（`IntArr`）
- `(vec size init)` (`arr_new`), `(at arr idx)` (`arr_get`), `(put arr idx val)` (`arr_set`), `(len arr)` (`arr_len`)

### 比較・論理・I/O
- `==`, `!=`（`void` 以外の同一型 -> `bool`）
- `<`, `<=`, `>`, `>=`（同一数値型 -> `bool`）
- `and`, `or`, `not`
- `(print str)` — `!(io)` エフェクトが必須

## CLI コマンド

```text
tersel check <file>
tersel test  <file>
tersel run   <file>
tersel build <file> <output_exe>
tersel fmt   <file>
```


## 5. Phase 2 拡張仕様（v0.5）

- **固定幅数値型・明示キャスト**: `i8`, `i16`, `i32`, `i64`, `u8`, `u16`, `u32`, `u64`, `f32`, `f64`, `(as Type expr)`
- **ラッピング・ビット・数学演算**: `+%`, `-%`, `*%`, `divmod`, `popcnt`, `clz`, `clamp`, `sin`, `cos`, `tan`, `exp`, `log`, `floor`, `ceil`, `round`
- **コンテナ・ゼロコピービュー**: `(Vec T)` (`vec_new`, `vec_lit`, `vec_push`, `vec_pop`), `(Arr T N)` (`arr_fixed`), `(Slice T)` (`slice_of`), `strv`
- **複合データ型**: `(type Alias Target)`, `(struct Name (field Type)...)` + `make` / `.` / `with`（`rc == 1` 時 CoW）, `(enum Name (Variant T...)...)` + `Enum::Variant`, `(Tuple T...)` (`tup`, `tup_get`)
- **連想コンテナ**: `(Map K V)` (`map_new`, `map_get`, `map_put`, `map_has`, `map_del`, `madd`), `(Set T)` (`set_new`, `set_add`, `set_has`, `set_del`)
- **エラー処理と網羅的マッチ**: `(Opt T)` (`some`, `none`), `(Res T E)` (`ok`, `err`), `(? expr)`, `(match target (pat (when guard)? body)...)`（静的網羅性検査付き）
- **後始末・検証・局所パッチ**: `(defer expr)`, `(prop name ((x Type)...) body)`, `tersel patch <file> <fn> <patch>`

## 6. Phase 3 拡張仕様（v0.6）

- **単相化ジェネリクス**: `(fn name (type_params T...) ...)`, `(struct Name (type_params T...) ...)`, `(call_t fn (T...) args...)`
- **ストリーム融合パイプライン**: `(|> src (filter ...) (map ...) (take n) (sum | count | fold | any | all | collect | each))` — コンパイル時に中間配列ゼロの単一ループへ融合
- **テキスト・正規表現・バイナリ操作**: `scan_lines`, `fields`, `split`, `join`, `trim`, `re_match`, `re_find`, `re_sub`, `bytes` (`bytes_new`, `bytes_len`, `bytes_get`, `bytes_set`, `pack`, `unpack`), `hash`, `sort`
- **ファイル I/O とモジュール**: `!(fs)` エフェクト（`read_text`, `write_text`, `read_bytes`, `write_bytes`, `file_exists`）, `(use "module.ail")`

## 7. Phase 4 / Stage 4.1 拡張仕様（v0.7）

- **厳格な `!(mut)` エフェクト分離**:
  - 破壊的コンテナ操作（`put`, `vec_push`, `vec_pop`, `sb_push`, `sb_fmt`, `map_put`, `map_del`, `madd`, `set_add`, `set_del`, `bytes_set`, `sort`）は、対象が関数内で新規生成されたローカルコンテナ（`vec`, `vec_new`, `vec_lit`, `arr_fixed`, `sbuf`, `map_new`, `set_new`, `bytes_new`, `pack`, `scan_lines`, `fields`, `split`）であることが静的に証明できない限り `!(mut)` エフェクトを必須とする。
  - `!(mut)` 関数を呼び出す際、参照コンテナ引数がすべてローカル新規生成であれば呼び出し元に `!(mut)` を要求しない。
- **C ABI FFI 最小版（`!(ffi)`, `extern`, `link`）— AOT 専用**:
  - `(link "file.c" | "lib" | "-lfoo")` — `tersel build` 時に C/C++/オブジェクトファイルまたはライブラリをリンク（CLI の `--link`, `-l`, `-L` も対応）。
  - `(extern name ((arg Type)...) RetType [!(ffi ...)])` — C ABI 外部関数を宣言（`ffi` エフェクトは自動付与。許可型：固定幅数値、`Bool`、`Str`（`const char*`）、戻り値のみ `Void`）。予約名・接頭辞衝突（`main`, `abs`, `div`, `fn_*`, `ail_*`, `v_*`, `st_*`, `en_*`, `__*`）は型検査で拒否。
  - **文字列所有権**: `Str` を返す `extern` 関数は静的または借用 `const char*`（または `NULL` → `""`）を返す前提とし、Tersel は即座にコピーして `free()` は行わない。
  - **VM ガード**: `extern` を含むモジュールを `tersel run` / `tersel test` で実行すると、AOT 専用（`tersel build` を使用）である旨のエラーで即座に終了する。
