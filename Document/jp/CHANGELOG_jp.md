# 変更履歴

[English](../../CHANGELOG.md) | 日本語

Tersel の主な変更をここに記録します。形式は [Keep a Changelog](https://keepachangelog.com/ja/1.1.0/) に従います。
1.0 より前は、マイナー版の間で言語が変わることがあります。各機能の詳細は [SPEC_jp.md](SPEC_jp.md) を参照してください。

v0.7.3 からは、ビルド済みのバイナリを [GitHub Releases](https://github.com/JohnnyYang7/tersel/releases) に添付しています。

## [0.8.2] - 2026-12-22

VM と AOT の不具合修正。AI に新しい課題 9 題を解かせて見つけた。うち 2 件は、正しいプログラムの結果が変わったり止まったりするので、更新をすすめる。

その計測（モデルと説明文の組ごとに 45 試行）では、1 回目にテストで落ちた 18 件のうち 15 件は AI の答えが正しく、VM が間違っていた。以前の repairbench の数字には影響しない（この版で合格に変わる失敗はない）。SPEC §10 の完成例は、例を選ぶときに使っていない課題でも効いた。Claude Haiku の総出力は 2922 → 2112 トークン（-810 ± 216）。例を 3 本増やしても差がなかったので、SPEC の例は 2 本のままにした。

### 修正
- **VM: `split` と `scan_lines` が、部分文字列を確保する途中で解放済みのメモリを読むことがあった**。生きている文字列の数によって、`basic_string::substr` のエラーになるか、違う文字列を返した。VM のヒープ上の値が動かないようにした。
- **AOT: 演算の対象と引数を、VM と同じく左から右へ評価する**。C++ では順番が決まっていないので、`(f (vec_pop v) (vec_pop v))` や `(/ (vec_pop v) (vec_pop v))` の引数が `tersel build` で入れ替わることがあった。
- MinGW の g++ が空白を含むパス（Windows のユーザーフォルダーなど）にあっても、`tersel build` が動く。
- `use` で読み込んだ関数も、モジュール内の関数と同じく、同名の組み込みより優先される。

### 変更
- 関数・引数・構造体・列挙・型・extern を 2 回定義するとエラーにした。これまでは、モジュール内では後の定義が、モジュールをまたぐと先の定義が、黙って使われていた。読み込んだモジュールの entry の関数だけは、自分の関数と同じ名前でよい。
- 再帰の上限を、VM と AOT の両方で 200 段から 10,000 段にした。
- AOT: 読むだけの `at` は要素をコピーしない。入れ子の `Vec` のライフゲームは CPU 時間 1.09 秒から 0.16 秒、100 万行の CSV のキー別集計は、`split` の高速化と合わせて 1.20 秒から 0.94 秒になった（負荷のある PC で各 5 回の中央値）。
- VM: 数値の移動では、参照カウントの処理を通らないようにした。円周率 3,000 桁は CPU 時間 0.72 秒から 0.62 秒（11 回の中央値）。コンテナーが中心のプログラムは変わらない。
- SPEC に `read_text` / `write_text`、評価の順番、再帰の上限を書いた。

## [0.8.1] - 2026-12-22

1 本のプログラムを書くための思考を減らした。行末の `)` は道具が直し、AI が自然に書くコードを受け付ける。

repairbench（11 課題 × 5 回、各条件 n=55、v0.8.0 と v0.8.1 を同時に実行。コンパイルエラーのときは計測側が `tersel fix` を実行）: 総出力トークンは Claude Haiku で 762 ± 118 減り（2386 → 1624）、ほとんどが思考の分だった（1745 → 1050）。Claude Sonnet では思考が 72 ± 23（524 → 451）、総出力が 102 ± 50（1038 → 935）減った。1 回目で正解した数（55 中 47 → 49、50 → 54）とコードの長さには、誤差を超える変化がなかった。220 試行すべてが最終的に正解した。SPEC は約 18% 長くなり、1 回の依頼で読む入力は約 1,100 トークン増える。説明文だけを変えた別の計測では、減った分の半分以上は SPEC §10 に載せた 2 本の完成例によるものだった。

### 追加
- `tersel fix <file>`: 行末の `)` の過不足を字下げから直す。結果が `check` を通るときだけ書き込み、直した行を表示する。`check` は厳密なままで、`fix` で直せるときはエラーに `[HINT]` を付ける。
- 本体に `do` なしで複数の式を並べられる。`fn`・`cond` の枝・`match` の腕が対象（`when` とループは以前から可能）。`if` の両枝は 1 つの式のまま。
- 枝が文の `cond` では `(_ ...)` を省ける。
- 本体の最後に `val` / `var` を書ける。値は `void`。
- SPEC §10「Tersel の書き方」: 字下げの規則と、完成したプログラム 2 本。

### 変更
- 自分で確保したコンテナを必ず返す関数の結果を、ローカルとして扱う。`(= xs (without xs k))` のあとの `vec_push` に `!(mut)` が要らなくなった。
- `if branches mismatch` のエラーが、片方の枝が文のときの直し方を示す。
- 改行が CRLF のソースを、どの環境でも同じように読む。

### 修正
- **エフェクト検査の穴**: 入れ子の `do` の中で引数を代入し直したローカル変数が、ローカルのまま扱われていた。`!(mut)` のない関数が、呼び出し元のコンテナを書き換えられた。`check` のエラーにしたので、そうした関数には `!(mut)` が要る。
- 0.8.0 の SPEC は `(guard cond fallback)` が関数から戻ると書いていた。実際に終わるのは `guard` のある本体だけで、その値が `fallback` になる。関数本体の直下では同じ意味になる。動作は変えていない。
- SPEC の `collect` に型引数が抜けていた。正しくは `(collect T)`。

## [0.8.0] - 2026-12-22

標準コンテナ。VM と AOT でコンテナの意味も 1 つにそろえた。

repairbench（11 課題 × 5 回、各条件 n=55、v0.7.3 と v0.8.0 を同時に実行）: 完成したコードは短くなった。概算トークンで Claude Haiku は 20 ± 8（286 → 266）、Claude Sonnet は 26 ± 7（251 → 226）の減少。総出力トークン（2544 → 2652、1035 → 971）と 1 回目で正解した数（55 中 49 → 44、54 → 52）には、誤差を超える変化がなかった。220 試行すべてが最終的に正解した。設計の記録: [06_v08_containers_jp.md](06_v08_containers_jp.md)。

### 追加
- **順序のある型**: `<` `<=` `>` `>=` と `sort` が、`str`・`bool` と、順序のある型だけでできた `Tuple` / `Opt` / `struct` / `enum` で使える。全順序を 1 つに決めて仕様に書いた（`f64` のキーは `-0.0` と `0.0` が等しく、NaN は最後）。
- `heap_push` / `heap_pop`: 普通の `(Vec T)` の上の最小ヒープ。
- `(sort_by v (lam (x) key))` または `(sort_by v fn)`: 純粋なキーによる安定ソート。キーは要素ごとに 1 回だけ計算する。
- `(keys m)`: `Map` のキーや `Set` の要素を昇順で返す。これまで `Map` を列挙する方法がなかった。
- `(parse_int s)` → `(Opt i64)`。

### 変更
- `Map` のキーと `Set` の要素は順序のある型に限り、それ以外は `check` のエラーにした。そうしたプログラムは `tersel build` ではもともとコンパイルできないか、アドレスで比べていた。
- VM の `Map` / `Set` を線形探索から平衡木にした。2 万件の追加と 2 万件の検索が CPU 時間で 1.33 秒から 0.05 秒になった。
- `f64` を含む複合型の `==` は、VM でも AOT と同じく厳密に比べる。1e-9 の許容は埋め込みの `test` だけで、両方とも入れ子の中まで効く。
- モジュール内で定義した関数は、同名の組み込みより優先される。`parse_int` や `keys` を自分で定義している既存のプログラムはそのまま動く。（`use` で読み込んだ**別の**モジュールのそうした関数を呼ぶと、組み込みが呼ばれる。名前を変えること。）
- `split` に空の区切りを渡すと実行時エラー。VM は空の `Vec` を返し、AOT は空白で分けていた。空白で分けるには `fields` を使う。

### 修正
- VM: タプル・構造体・列挙の `Vec` の `sort` が、内部の番号で並べていた。
- VM: 差が 1e-9 以内の `f64` のキーが、`Map` で同じものになっていた。
- AOT: `Vec` / `Map` / `Set` の `==` がアドレスを比べていた。埋め込みテストの入れ子のコンテナも同じ。
- AOT: 構造体のキーがコンパイルできなかった。名前順で後ろの構造体や列挙を持つ構造体もコンパイルできなかった。
- `(test t (== (f) 1) true)` のエラーが `map::at` だった。テストの正しい書き方を示すようにした。
- SPEC に `(guard cond fallback)` の向きを書いた。`cond` が偽のときに、値が `fallback` になる。
- `tersel fmt` が、読み戻すと同じ値になる最短の `f64` リテラルを出す（`0.10000000000000001` ではなく `0.1`）。

## [0.7.3] - 2026-12-04

### 追加
- `+` と `*` が 2 つ以上の引数を受け付ける: `(+ a b c)`、`(* a b c d)`。左結合（`(+ (+ a b) c)`）で展開するので、`f64` の丸めは 2 引数の入れ子と同じ。`-` と `/` は 2 引数のまま。
- 括弧のエラーが間違いの場所を指す。閉じていない `(` について行番号と先頭のトークンを出し、インデントから `)` を忘れていそうな一番内側のリストを示す:
  `unclosed '(' opened at line 4: (val b ... (probably missing ')' before line 5)`。
  モジュールが途中で閉じた場合は、閉じた `)` の行を示す。
- Linux（x64、arm64）、macOS（arm64、x64）、Windows（x64、arm64）向けのビルド済みバイナリ。`v*` のタグを push するたびに GitHub Actions がビルドとテストを行い、`SHA256SUMS.txt` と一緒に添付する。
- `tools/fmt_roundtrip.sh` と CI のゲート: すべての例について、`fmt` の出力が `check` を通り、`fmt` を繰り返しても変わらず、`test` / `run` の出力が変わらないことを確かめる。

### 修正
- `tersel fmt` がコードを落とさなくなった。`match`、`write_text` / `write_bytes`、`set_*`、`map_has` / `map_del`、`re_*`、`pack` / `unpack`、構造体・列挙・タプルの生成、`call_t`、トップレベルの `use` / `type` / `struct` / `enum` / `prop` / `type_params` が抜けていたため、`test_v05_phase2`・`test_v06_phase3`・`test_v07_mut` が `fmt` で壊れていた。知らない AST ノードは `(op)` と出さずにエラーにする。
- `tersel fmt` は書かれたままのファイルを整形する。以前は `use` の解決と単相化の後のプログラムを整形していたため、読み込んだ先の関数がファイルに書き込まれ、ジェネリクスが具体化された名前（`Pair__Int__Str`）に置き換わっていた。
- macOS での `tersel build`: macOS には静的な C ランタイムがないため、AOT のバイナリは動的リンクにした。コンパイラがないときの案内に macOS を追加。
- `examples/pi_10000.compact.ail` が v0.7.2 から `check` を通らなかった（`if` の分岐が Void と Bool）。

## [0.7.2] - 2026-12-03

repairbench（LLM によるコード生成と修正の往復、Python と Tersel の比較、11 課題、各条件 n=55）の結果をもとにした修正。出力トークン -29%（Claude Haiku）/ -39%（Claude Sonnet）、1 回目で正解 33 → 46 / 31 → 54（55 中）。

### 追加
- `and` / `or` が 2 つ以上の引数を受け付ける。
- SPEC: 組み込み関数のシグネチャ表とよくある間違い（第 9 節）。

### 変更
- `put`・`=`・`while` が他の文と同じく `void` を返す。`if` の分岐に文を混ぜられる。

### 修正
- `fmt` が `vec_lit` / `arr_fixed` の要素型と要素を保つ。
- AOT の埋め込みテストが、コンテナをポインタではなく値で比べる。

## [0.7.1] - 2026-12-03

### 追加
- `tersel --version`（`tersel 0.7.1 (commit)`）と `tersel --help`。引数なしで実行すると使い方を標準エラーに出して 0 以外で終わる。
- `tersel build` が最初に C++ コンパイラ（`g++` または `TERSEL_CXX`）を確かめ、ないときは導入方法を出して止まる。VM のコマンドはコンパイラを必要としない。

## [0.7.0] - 2026-12-02

### 追加
- 厳格な `!(mut)` エフェクト: コンテナをその場で書き換える操作（`put`、`vec_push`、`map_put`、`sort` など）は、対象が新しく作ったローカルのコンテナでない限り `!(mut)` が必要。
- 最小の C ABI FFI（AOT 専用）: `ffi` エフェクトつきの `(extern name ((arg Type)...) Ret)`、`(link "file.c" | "lib" | "-lfoo")` と `tersel build --link / -l / -L`。`extern` を含むモジュールを VM で実行すると、AOT 専用である旨のエラーになる。

## [0.6.0] - 2026-11-30

### 追加
- 単相化ジェネリクス: 関数と構造体の `type_params`、`call_t`。
- ストリーム融合パイプライン: `(|> src (filter ...) (map ...) (take n) (sum | count | fold | any | all | collect | each))` をコンパイル時に 1 つのループへ融合。
- テキスト・正規表現・バイナリ: `scan_lines`、`fields`、`split`、`join`、`trim`、`re_match`、`re_find`、`re_sub`、`bytes_*`、`pack`、`unpack`、`hash`、`sort`。
- `!(fs)` エフェクトによるファイル入出力（`read_text`、`write_text`、`read_bytes`、`write_bytes`、`file_exists`）と、`(use "module.ail")` によるモジュール。

## [0.5.0] - 2026-11-30

0.6.0 と同時に公開（同じコミットで、個別のタグはない）。

### 追加
- 固定幅の数値型（`i8` … `u64`、`f32`、`f64`）と `(as Type expr)`。
- ラップ演算とビット・数学演算: `+%`、`-%`、`*%`、`divmod`、`popcnt`、`clz`、`clamp`、`sin`、`cos`、`exp`、`log`、`floor`、`ceil`、`round` など。
- コンテナ: `Vec`、`Arr`、`Slice`、`strv`、`Map`、`Set`。`type` 別名、`struct`（`make`、`.`、`with`）、`enum`、`Tuple`。
- `Opt` / `Res`、`?`、ガードつきの網羅的 `match`、`defer`、`prop` によるプロパティテスト、`tersel patch`。

## [0.4.0] - 2026-11-30

最初の公開版。

### 追加
- 正準のコンパクトな S 式構文（`mod`、`fn`、`do`、`val`、`var`、`when`、`guard`、`cond`、`for`、`forr`、複合代入）、純粋がデフォルトの関数と `!(eff)` エフェクト、`pre` / `post` の契約、埋め込みの `test`。
- 16 バイトの `VMVal` と決定論的な参照カウント（`leaked=0`）のバイトコード VM と、C++17 の AOT コンパイラ（`tersel build`）。
- `StrBuf` / `fmt`、`tersel fmt`。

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
