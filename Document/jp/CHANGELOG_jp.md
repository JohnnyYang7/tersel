# 変更履歴

[English](../../CHANGELOG.md) | 日本語

Tersel の主な変更をここに記録します。形式は [Keep a Changelog](https://keepachangelog.com/ja/1.1.0/) に従います。
1.0 より前は、マイナー版の間で言語が変わることがあります。各機能の詳細は [SPEC_jp.md](SPEC_jp.md) を参照してください。

v0.7.3 からは、ビルド済みのバイナリを [GitHub Releases](https://github.com/JohnnyYang7/tersel/releases) に添付しています。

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

[0.7.3]: https://github.com/JohnnyYang7/tersel/compare/v0.7.2...v0.7.3
[0.7.2]: https://github.com/JohnnyYang7/tersel/compare/v0.7.1...v0.7.2
[0.7.1]: https://github.com/JohnnyYang7/tersel/compare/v0.7.0...v0.7.1
[0.7.0]: https://github.com/JohnnyYang7/tersel/compare/v0.6.0...v0.7.0
[0.6.0]: https://github.com/JohnnyYang7/tersel/compare/v0.4.0...v0.6.0
[0.5.0]: https://github.com/JohnnyYang7/tersel/compare/v0.4.0...v0.6.0
[0.4.0]: https://github.com/JohnnyYang7/tersel/releases/tag/v0.4.0
