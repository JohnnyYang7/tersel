# Tersel 言語仕様書

対象: v0.8.5

[English](../../SPEC.md) | 日本語

Tersel（初期試作名：AILang）は、AI エージェントのために設計された、決定論的・省トークン・静的型付けプログラミング言語です。
決定論的参照カウントを備えた Bytecode VM（`tersel run`）上で動作し、ネイティブ C++17 バイナリへ事前コンパイル（`tersel build`）できます。

ソースファイルの拡張子は `.tsl` です（後方互換のため `.ail` および `.compact.ail` も受理します）。

## 1. 中核設計原則

1. **正準 S式 / JSON AST**: 演算子優先順位の罠やインデントエラーを排除。`tersel fmt` により任意のモジュールを 1 トークン正準 S式フォームへ正規化できます。
2. **厳格な静的型付け**: `i64` (`Int`), `f64` (`Float`), `str` (`Str`), `bool` (`Bool`), `void` (`Void`), `sbuf` (`StrBuf`), `IntArr` をサポート。暗黙の数値型変換はありません（`to_float` / `to_int` が必須）。
3. **純粋デフォルトと明示的エフェクト**: エフェクト指定のない関数は純粋関数となります。副作用を持つ関数のみ `!(io)`（または `(eff io)`）を宣言します。
4. **契約による設計（`pre` / `post`）**: 関数ごとに事前条件（`pre`）と事後条件（`post`、`result` を参照可能）を記述できます。
5. **統合テスト（`test`）**: 単体テストをモジュール内に直接埋め込み、`run` 実行前や `build` 時に自動検証します。

## 2. 構文と制御フロー

### 正準 S式構文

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

### 束縛とフラットブロック
- `(do stmt1 stmt2 ... last_expr)` — フラット逐次ブロック
- **本体** *(since v0.8.1)*: `fn`・`when`・`while`・`for`・`forr` の本体、`cond` の枝、`match` の腕、`lam` *(since v0.8.3)* には、`do` なしで複数の式を並べられる。`if` の両枝は 1 つの式なので、並べるときは `(do ...)` を使う。
- `(val name expr)` / `(var name expr)` — `do` ブロック内のローカル束縛（`(let name val body)` も互換）
- `(guard cond fallback)` — `cond` が成り立てば続ける。成り立たなければ、この本体の残りを飛ばして `fallback` を本体の値にする。関数本体の直下なら `fallback` を返すことになり、入れ子の本体ではその本体だけが終わる
- `(= name expr)` — 変数再代入（`set`）
- `(+= x v)`, `(-= x v)`, `(*= x v)`, `(/= x v)`, `(%= x v)` — 数値複合代入
- `(&= x v)`, `(|= x v)`, `(^= x v)` — 整数ビット複合代入
- `(defer expr)` — 確定的後始末 *(since v0.5)*

### 制御構文
- `(if cond then_expr else_expr)`
- `(when cond body...)` — 単一分岐条件（戻り値 `void`）
- `(cond (c1 body...) (c2 body...) ... (_ default...))` — 多分岐条件。枝が文（`void`）なら `_` は省ける
- `(while cond body...)`
- `(for i start end body...)` — 有界昇順ループ（`start <= i < end`）
- `(forr i start end step body...)` — ステップ指定ループ（`step >= 0` なら `<= end`、`step < 0` なら `>= end`）
- `(break)` / `(continue)` — ループ制御
- **`put`, `=`, `while` の戻り値を `void` に統一** *(since v0.7.2)*: `(put arr idx val)`、`(= name expr)`、`(while cond ...)` はすべて `void` を返す（`+=`・`for`・`when`・`vec_push`・`map_put`・`set_add` 等と統一され、`if` の両枝に自由に混在可能）。

## 3. 型システムと複合データ型

- **固定幅数値型・明示キャスト** *(since v0.5)*: `i8`, `i16`, `i32`, `i64`, `u8`, `u16`, `u32`, `u64`, `f32`, `f64`, `(as Type expr)`
- **複合データ型** *(since v0.5)*: `(type Alias Target)`, `(struct Name (field Type)...)` + `make` / `.` / `with`（`rc == 1` 時 CoW）, `(enum Name (Variant T...)...)` + `Enum::Variant`, `(Tuple T...)` (`tup`, `tup_get`)
- **配列（`IntArr`）**: `(vec size init)` (`arr_new`), `(at arr idx)` (`arr_get`), `(put arr idx val)` (`arr_set`), `(len arr)` (`arr_len`)
- **コンテナ・ゼロコピービュー** *(since v0.5)*: `(Vec T)` (`vec_new`, `vec_lit`, `vec_push`, `vec_pop`), `(Arr T N)` (`arr_fixed`), `(Slice T)` (`slice_of`), `strv`
- **連想コンテナ** *(since v0.5)*: `(Map K V)` (`map_new`, `map_get`, `map_put`, `map_has`, `map_del`, `madd`), `(Set T)` (`set_new`, `set_add`, `set_has`, `set_del`), `keys`
- **順序のある型** *(since v0.8)*: 数値・`str`・`bool` と、それだけでできた `Tuple` / `Opt` / `struct` / `enum`。左のフィールドから順に比べ、`enum` は宣言順、`none` < `(some x)`。`<` `<=` `>` `>=`・`sort`・`sort_by` のキー・ヒープ・`Map` のキー・`Set` の要素に使えるのは順序のある型だけ。
  - キーや複合型の中の `f64` は全順序になる。`-0.0` は `0.0` と等しく、NaN は最後に並び、NaN どうしは等しい。`f64` どうしの演算子は IEEE のまま。
- **エラー処理と網羅的マッチ** *(since v0.5)*: `(Opt T)` (`some`, `none`), `(Res T E)` (`ok`, `err`), `(? expr)`, `(match target (pat (when guard)? body)...)`（静的網羅性検査付き）
- **単相化ジェネリクス** *(since v0.6)*: `(fn name (type_params T...) ...)`, `(struct Name (type_params T...) ...)`, `(call_t fn (T...) args...)`

## 4. 演算・文字列・パイプライン

### 数値・ビット演算
- 算術演算（同一数値型 `i64` または `f64`）：`+`, `-`, `*`, `/`, `pow`, `abs`, `min`, `max`
- **`+` / `*` の可変長化** *(since v0.7.3)*: `(+ a b c ...)` と `(* a b c ...)` が 2 引数以上を受理（`f64` の丸めを既存の 2 引数入れ子と一致させるため左結合 `(+ (+ a b) c)` に展開し、`tersel fmt` ではフラットに出力）。`-` と `/` は 2 引数のみ。
- 整数のみ：`%` (`mod`), `&`, `|`, `^`, `~`, `<<`, `>>`。シフト量が 0〜63 の外なら実行時エラー *(since v0.8.3)*
- 浮動小数点のみ：`sqrt`
- 型変換：`to_float` (`i64 -> f64`), `to_int` (`f64 -> i64`)
- **ラッピング・ビット・数学演算** *(since v0.5)*: `+%`, `-%`, `*%`, `divmod`, `popcnt`, `clz`, `clamp`, `sin`, `cos`, `tan`, `exp`, `log`, `floor`, `ceil`, `round`。`(clamp x lo hi)` は `(max lo (min x hi))` と同じ

### 比較・論理・I/O
- `==`, `!=`（`void` 以外の同一型 -> `bool`）：コンテナの中身まで値で厳密に比べる
- `<`, `<=`, `>`, `>=`（同一の順序のある型 -> `bool`）
- `and`, `or`（可変長：2 個以上の `bool` 引数、右結合・短絡評価）, `not`
  - **`and` / `or` の可変長化** *(since v0.7.2)*: `(and a b c ...)` および `(or a b c ...)` が 2 個以上の `bool` 引数を受理（パーサが右結合に展開し、`tersel fmt` はフラットな形に正規化）。
- `(print str)` — `!(io)` エフェクトが必須

### 文字列と `StrBuf`
- `(fmt "pattern" args...)` — コンパイル時解析フォーマット（`{}` および `{:0Nd}` / `%0Nd`）
- `(sbuf)` — 可変文字列バッファ（`sbuf`）を生成
- `(sb_push sb str)` — `sbuf` へ文字列を追記（`void`）
- `(sb_fmt sb "pattern" args...)` — `sbuf` へフォーマット済み値を追記（`void`）
- `(sb_str sb)` — `sbuf` から `str` を抽出
- `(len x)` — `str`, `IntArr`, `sbuf` の長さを取得
- `(cat s1 s2 ...)`, `(slice s start end)`, `(str_contains s sub)`, `(str_replace s old new)`, `(str_upper s)`, `(str_lower s)`, `(int_to_str n)`, `(float_to_str x)`

### テキスト・正規表現・バイナリ操作 *(since v0.6)*
- `scan_lines`, `fields`, `split`, `join`, `trim`, `re_match`, `re_find`, `re_sub`, `bytes` (`bytes_new`, `bytes_len`, `bytes_get`, `bytes_set`, `pack`, `unpack`), `hash`, `sort`, `sort_by`, `parse_int`

### ストリーム融合パイプライン *(since v0.6)*
- `(|> src (filter ...) (map ...) (take n) (sum | count | fold | any | all | collect | each))` — コンパイル時に中間配列ゼロの単一ループへ融合

## 5. エフェクトと検証

- **厳格な `!(mut)` エフェクト分離** *(since v0.7)*:
  - 破壊的コンテナ操作（`put`, `vec_push`, `vec_pop`, `sb_push`, `sb_fmt`, `map_put`, `map_del`, `madd`, `set_add`, `set_del`, `bytes_set`, `sort`, `sort_by`, `heap_push`, `heap_pop`）は、対象が関数内で新規生成されたローカルコンテナ（`vec`, `vec_new`, `vec_lit`, `arr_fixed`, `sbuf`, `map_new`, `set_new`, `bytes_new`, `pack`, `scan_lines`, `fields`, `split`, `keys`、または自分で確保したコンテナを必ず返す関数の呼び出し *(since v0.8.1)*）であることが静的に証明できない限り `!(mut)` エフェクトを必須とする。
  - `!(mut)` 関数を呼び出す際、参照コンテナ引数がすべてローカル新規生成であれば呼び出し元に `!(mut)` を要求しない。
  - ローカルな `Vec`・`Arr`・`Map` の中のコンテナも、そこへ入れたものをすべて自分で確保していればローカルとして扱う。例: `(vec_push (at g i) x)` *(since v0.8.3)*。入れ子は 1 段まで。関数のどこかで呼び出し元のコンテナを入れると、その変数では無効になる。
- **後始末・検証・局所パッチ** *(since v0.5)*: `(defer expr)`, `(prop name ((x Type)...) body)`, `tersel patch <file> <fn> <patch>`

## 6. モジュール・ファイル I/O・C ABI FFI

- **ファイル I/O とモジュール** *(since v0.6)*: `!(fs)` エフェクト（`read_text`, `write_text`, `read_bytes`, `write_bytes`, `file_exists`）, `(use "module.ail")`
- **C ABI FFI 最小版（`!(ffi)`, `extern`, `link`）— AOT 専用** *(since v0.7)*:
  - `(link "file.c" | "lib" | "-lfoo")` — `tersel build` 時に C/C++/オブジェクトファイルまたはライブラリをリンク（CLI の `--link`, `-l`, `-L` も対応）。
  - `(extern name ((arg Type)...) RetType [!(ffi ...)])` — C ABI 外部関数を宣言（`ffi` エフェクトは自動付与。許可型：固定幅数値、`Bool`、`Str`（`const char*`）、戻り値のみ `Void`）。予約名・接頭辞衝突（`main`, `abs`, `div`, `fn_*`, `ail_*`, `v_*`, `st_*`, `en_*`, `__*`）は型検査で拒否。
  - **文字列所有権**: `Str` を返す `extern` 関数は静的または借用 `const char*`（または `NULL` → `""`）を返す前提とし、Tersel は即座にコピーして `free()` は行わない。
  - **VM ガード**: `extern` を含むモジュールを `tersel run` / `tersel test` で実行すると、AOT 専用（`tersel build` を使用）である旨のエラーで即座に終了する。

## 7. CLI コマンド

```text
tersel check <file>
tersel test  <file>
tersel run   <file>
tersel build <file> <output_exe>
tersel fmt   <file>
tersel fix   <file>
tersel guide
tersel patch <file> <fn> <patch>
```

## 8. フォーマット・診断機能 *(since v0.7.3)*

- **`tersel fmt` の完全往復対応**: `format_expr()` と `format_canonical_module()` が全 AST op および全トップレベル宣言（`use`, `type`, `struct`, `enum`, `prop`, `type_params`）を網羅。未知の op は黙殺せずエラー終了する。
- **括弧診断の強化**: 閉じ忘れ `(` / `!(` や余分な `)` に対し、対応する開き括弧の行番号と先頭トークン（例: `unclosed '(' opened at line 12: (fn dijkstra ...`）を出力する。
  まだ閉じていないリストの行インデント以下から新しい式が始まった場合は、その一番内側のリストを閉じ忘れの候補として示す（`unclosed '(' opened at line 4: (val b ... (probably missing ')' before line 5)`）。モジュールが途中で閉じた場合は、閉じた `)` の行を示す（`the module was closed by ')' at line 5; extra ')' there?`）。
- **`tersel fix <file>`** *(since v0.8.1)*: `check` に落ちるファイルの行末の `)` を字下げから直し、結果が `check` を通るときだけ書き込む。直した行を表示する。ある行で開いたリストは、同じか浅い字下げの行の前で閉じる。同じ字下げの行は同じ親を持つ。`check` は厳密なままで、直せるときは `[HINT]` で知らせる。生成されたコードを動かすツールは、先に `fix` を呼ぶとよい。
- **`tersel fmt` は書かれたままのファイルを整形**: `use` した先の定義を取り込まず、ジェネリクスの `type_params` も保つ（型検査は従来どおり `use` 解決・単相化の後に行う）。
- **`tersel guide`** *(since v0.8.3)*: Tersel を書くモデル向けの短い手引き [GUIDE.md](../../GUIDE.md) を表示する。モデルには、この仕様書ではなく手引きを渡す。FFI・ファイル・バイト列など、手引きにない機能が必要なときだけ仕様書を使う。

## 9. 組み込み関数シグネチャ・クイックリファレンス

*(注: CHANGELOG 等からの参照互換のため第 9 章の番号を維持しています。)*

### よくある落とし穴
- **`if` の両枝は同一型が必要**: すべての文（`put`, `=`, `+=`〜`^=`, `while`, `for`, `when`, `vec_push`, `map_put`, `set_add` 等）は `void` を返す。単一分岐の副作用には `void` を返す `(when cond stmt...)` を使う。
- **暗黙の数値変換なし**: `(to_float n)`, `(to_int x)`, `(as Type expr)` を使う。
- **空の `Vec`**: 必ず要素型を指定する（例: `(vec_lit i64)`, `(vec_lit str)`）。
- **`do` ブロック**: 文を順に評価し、**最後の式**の値を返す。
- **`test` 式**: `(test name (solve arg...) expected)` は直接値比較を行うため `(== ...)` で包まない。
- **名前**: モジュール内で定義した関数と、`use` で読み込んだ関数は、同名の組み込みより優先される *(since v0.8、`use` は v0.8.2)*。同じ名前を 2 回定義するとエラー。モジュールをまたいでも同じ。例外は、読み込んだモジュールの entry の関数だけ。
- **評価の順番**: 演算の対象と引数は、左から右へ評価する。
- **再帰**は 10,000 段まで *(since v0.8.2。以前は 200 段)*。
- **`Map` / `Set` の列挙**: `(|> (keys m) (each (lam (k) ...)))`。キーの昇順。

### コンテナ（`Vec`, `Map`, `Set`）
| 関数 | シグネチャ | 備考 |
|---|---|---|
| `vec_new` | `(vec_new T size:i64 init:T) -> (Vec T)` | `init` で初期化した `size` 要素を確保 |
| `vec_lit` | `(vec_lit T e1 e2 ...) -> (Vec T)` | 空は `(vec_lit T)` |
| `vec_push` | `(vec_push v:(Vec T) x:T) -> void` | 末尾に `x` を追加 |
| `vec_pop` | `(vec_pop v:(Vec T)) -> T` | 末尾を取り出して返す |
| `at` | `(at v:(Vec T) idx:i64) -> T` | 境界検査付き読み取り。`str` では、`idx` の位置の 1 バイトを `str` で返す。ASCII なら 1 文字 *(since v0.8.3)*。`len` と `slice` もバイト単位 |
| `put` | `(put v:(Vec T) idx:i64 val:T) -> void` | インプレース更新（戻り値 `void`） |
| `len` | `(len x) -> i64` | `Vec`, `str`, `sbuf`, `IntArr` に対応 |
| `sort` | `(sort v:(Vec T)) -> void` | インプレース昇順ソート。`T` は順序のある型 |
| `sort_by` | `(sort_by v:(Vec T) (lam (x) key)) -> void` | 純粋なキーによる安定な昇順ソート。キーは要素ごとに 1 回だけ計算。関数名も渡せる。降順は `(- 0 key)` |
| `heap_push` | `(heap_push h:(Vec T) x:T) -> void` | `h` は普通の `Vec` 上の最小ヒープで、最小は `(at h 0)`。優先度付きキューは `(heap_push h (tup cost item))` |
| `heap_pop` | `(heap_pop h:(Vec T)) -> T` | 最小の要素を取り出す。空・整列済み・`heap_push` で作った `Vec` にだけ使う（それ以外は取り出す順が不定） |
| `map_new` | `(map_new K V) -> (Map K V)` | 空マップ生成 |
| `map_put` | `(map_put m:(Map K V) k:K v:V) -> void` | 挿入または上書き |
| `map_get` | `(map_get m:(Map K V) k:K) -> (Opt V)` | `(some v)` または `none` を返す |
| `map_has` | `(map_has m:(Map K V) k:K) -> bool` | キー存在確認 |
| `map_del` | `(map_del m:(Map K V) k:K) -> bool` | キー削除 |
| `madd` | `(madd m:(Map K N) k:K delta:N) -> void` | 数値加算（未登録時は `delta` を挿入） |
| `set_new` | `(set_new T) -> (Set T)` | 空集合生成 |
| `set_add` | `(set_add s:(Set T) x:T) -> void` | 要素追加 |
| `set_has` | `(set_has s:(Set T) x:T) -> bool` | 要素存在確認 |
| `set_del` | `(set_del s:(Set T) x:T) -> bool` | 要素削除 |
| `keys` | `(keys m:(Map K V)) -> (Vec K)` | キー（`Set` なら要素）を昇順に並べた新しい `Vec` |

### 文字列と `StrBuf`
| 関数 | シグネチャ | 備考 |
|---|---|---|
| `cat` | `(cat s1:str s2:str ...) -> str` | 2 個以上の文字列を連結 |
| `slice` | `(slice s:str start:i64 end:i64) -> str` | 部分文字列 `[start, end)` |
| `str_contains` / `str_replace` | `(str_contains s sub) -> bool`, `(str_replace s old new) -> str` | 部分一致 / 全置換 |
| `str_upper` / `str_lower` / `trim` | `(op s:str) -> str` | 大文字・小文字・前後空白除去 |
| `split` / `fields` | `(split s delim) -> (Vec str)`, `(fields s sep) -> (Vec str)` | `fields` に `""` 指定で空白分割。`split` に `""` はエラー |
| `join` / `scan_lines` | `(join xs:(Vec str) sep) -> str`, `(scan_lines s) -> (Vec str)` | 結合 / 行分割 |
| `int_to_str` / `float_to_str` | `(int_to_str n:i64) -> str` | 数値を文字列化 |
| `parse_int` | `(parse_int s:str) -> (Opt i64)` | 文字列全体が `-?[0-9]+` で `i64` に収まるときだけ `some`、他は `none` |
| `read_text` / `write_text` | `(read_text path) -> (Res str str)`, `(write_text path s) -> (Res bool str)` | `!(fs)` が必要。`(match (read_text p) ((ok s) s) ((err e) ""))` |
| `fmt` | `(fmt "pat {}" args...) -> str` | `{}` または `{:0Nd}` / `%0Nd` |
| `sbuf` / `sb_push` / `sb_fmt` / `sb_str` | `(sbuf)->sbuf`, `(sb_push sb s)->void`, `(sb_str sb)->str` | 高速文字列ビルダー |

### 構造体・列挙型・`Opt`/`Res`・`match`・タプル・パイプライン
- **Struct**: `(struct S (x i64) (y i64))` -> `(make S 1 2)`, `(. s x)`, `(with s x 10)`
- **Enum & Match**（網羅性検査あり）: `(match opt ((some v) v) (none 0))`, `(match cmd ((Cmd::Add x) x) ((Cmd::Reset) 0))`
- **Result と `?`**: `(ok v)`, `(err e)`, `(? res_expr)`（`(Res T E)` 関数内で `err` を早期伝播。`Opt` の `none` も同じ）。`(some (+ (? a) (? b)))` のように式のどこにでも書けるが、`defer` の中には書けない
- **Tuple / `divmod`**: `(divmod a b) -> (Tuple i64 i64)`、`tup_get dm 0`（商）と `tup_get dm 1`（余り）
- **ストリーム融合（`|>`）**: `(|> xs (filter (lam (x) (> x 0))) (map (lam (x) (* x 2))) (sum))` — 終端：`sum`, `count`, `fold`, `any`, `all`, `(collect T)`（新しい `(Vec T)`）, `each`。

## 10. Tersel の書き方

子は、リストを開いた行より深く字下げし、兄弟は同じ列にそろえる。1 行の中で始まって終わるリストは、自分で閉じる。ブロックを閉じる行末の `)` は、数えなくてよい。`tersel fix` が字下げから直す。

よく出る単語（同数ならアルファベット順）:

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

幅 `w` のグリッドで、1 がつながった最大のかたまりの大きさ（上下左右、行優先の 1 次元入力）:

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
