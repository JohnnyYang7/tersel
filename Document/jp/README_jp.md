# Tersel

[English](../../README.md) | 日本語

**AI エージェントの、AI エージェントによる、AI エージェントのための、決定論的・省トークン・静的型付けプログラミング言語 — ネイティブ C++ 同等の実行速度を目指して。**

Tersel（*Terse* + *Expression Language* に由来、初期試作名 AILang）は、LLM によるコード生成・自動自己検証・ゼロオーバーヘッド実行を前提にゼロから設計された言語です。意味構造を失う低水準記号化ではなく、**1 トークン正準 S式構文**、**純粋デフォルトのエフェクト管理**、**組み込み契約・単体テスト**、**決定論的参照カウント Bytecode VM**、そして **C++17 AOT コンパイラ** を統合しています。

---

## Tersel の特徴

| 目的 | Tersel における実現手法 |
| :--- | :--- |
| **LLM トークン削減** | フラットな `do`/`var` ブロック、1 トークン正準語彙（`i64`, `f64`, `str`, `vec`, `at`, `put`, `len`, `fmt`, `+=`）、純粋デフォルト関数、`tersel fmt` による正規化。 |
| **ネイティブ実行速度** | 事前 C++17 コンパイル（`tersel build`）により、手書き C++（`-O2`）と同等のフラットなループ・文を生成。 |
| **高速・リークゼロ VM** | 16 バイトの trivially-copyable `VMVal` スタック VM と決定論的参照カウント＋フリーリスト再利用（`leaked=0`、GC 停止なし）。 |
| **組み込み自己検証** | 厳格な静的型検査（暗黙変換なし・`null` 排除）、エフェクト明示（`!(io)`）、`pre`/`post` 契約、および実行前に自動検証される組み込み `(test ...)`。 |

---

## 実例：円周率 10,000 桁算出（`examples/pi_10000_v04.ail`）

静的型・`pre`/`post` 契約・エフェクト宣言・単体テストを **すべて含めた状態でも**、Tersel v0.4 は **通常の Python（ロジックのみ）より少ないトークン数** で記述できます。

```lisp
(mod pi_10000_v04
  (fn compute_pi ((digits i64)) str
    (pre (>= digits 4) (== (% digits 4) 0))
    (post (== (len result) digits))
    (do
      (var n (* (/ digits 4) 14))
      (var r (vec (+ n 1) 2000))
      (var e 0)
      (var out (sbuf))
      (forr c n 1 -14
        (var d 0)
        (forr i c 1 -1
          (+= d (* (at r i) 10000))
          (var b (- (* 2 i) 1))
          (put r i (% d b))
          (/= d b)
          (when (> i 1) (*= d (- i 1))))
        (sb_fmt out "%04d" (+ e (/ d 10000)))
        (= e (% d 10000)))
      (sb_str out)))

  (fn main () i64 !(io)
    (post (== result 10000))
    (let s (compute_pi 10000)
      (do
        (print (fmt "Pi (len={}): {}...{}" (len s) (slice s 0 20) (slice s 9980 10000)))
        (len s))))

  (test pi_20 (compute_pi 20) "31415926535897932384")
  (test pi_40 (compute_pi 40) "3141592653589793238462643383279502884197")
  (entry main))
```

### ベンチマーク比較（`pi_10000`、内側ループ計約 4,375 万回）

| フォーマット / ランタイム | バイト数 | 行数 | 概算トークン数 | 備考 |
| :--- | :---: | :---: | :---: | :--- |
| 通常の Python (`pi_10000.py`) | 864 | 40 | 384 | ロジックのみ（契約・テストなし）、約 4,733 ms |
| 手書き C++ (`pi_10000_native.cpp`) | 1,193 | 45 | 486 | ロジックのみ、約 184 ms（`g++ -O2`） |
| Tersel v0.3 (`pi_10000.compact.ail`) | 1,813 | 48 | 598 | 契約・テスト込み、VM `Str(alloc=5284, leaked=0)`、AOT 約 185 ms |
| **Tersel v0.4 (`pi_10000_v04.ail`)** | **908** | **31** | **374** | **契約・テスト込み（-37.5% トークン）、VM `Str(alloc=9, leaked=0)`** |

---

## クイックスタート

### ビルド済みバイナリのダウンロード

[GitHub Releases](https://github.com/JohnnyYang7/tersel/releases) に、Linux（x64、arm64）、macOS（arm64、x64）、Windows（x64、arm64）向けのアーカイブがあります。GitHub Actions でビルドとテストを行ったもので、`SHA256SUMS.txt` も付いています。展開して `tersel --help` を実行してください。Windows では署名のない exe に SmartScreen の警告が出ることがあります。「詳細情報」→「実行」で開けます。版ごとの変更点は [CHANGELOG_jp.md](CHANGELOG_jp.md) にあります。

### ソースからのビルド（外部依存ゼロ）

C++17 対応コンパイラ（`g++`, `clang++`, MSVC）のみでビルドできます。

```bash
# Linux / macOS / MinGW-w64
g++ -O2 -std=c++17 -pthread cpp/ailang.cpp -o tersel

# 配布用の単体バイナリ（Windows で MinGW のランタイム DLL が不要になる）
g++ -O2 -std=c++17 -static -pthread cpp/ailang.cpp -o tersel
```

### C++ コンパイラが必要な場面

- `check` / `test` / `run` / `fmt` / `fix` / `patch` は内蔵 VM で動くため、C++ コンパイラは**不要**です。
- `build`（AOT）には実行時に C++17 コンパイラが必要です。既定は `g++` で、環境変数 `TERSEL_CXX` で別のものを指定できます（例: `TERSEL_CXX=clang++`、または `g++` のフルパス）。見つからないときは、ファイルを書き出す前に導入方法を表示して停止します。

### 実行・検証・整形・AOT コンパイル

```bash
# バージョン・使い方の表示
./tersel --version
./tersel --help

# 静的型・エフェクト・契約の検証
./tersel check examples/test_v04_features.ail

# Bytecode VM 上で組み込みテストとエントリポイントを実行
./tersel run examples/pi_10000_v04.ail

# VM の決定論的メモリ統計を表示
AILANG_MEM_STATS=1 ./tersel run examples/pi_10000_v04.ail

# 正準 S式フォーマットへ正規化
./tersel fmt examples/pi_10000.compact.ail

# ネイティブ実行ファイルへ AOT コンパイル
./tersel build examples/pi_10000_v04.ail pi_10000_v04
./pi_10000_v04

# Phase 2 (v0.5) / Phase 3 (v0.6) / Stage 4.1 (v0.7) 機能テストスイートの実行
./tersel run examples/test_v05_phase2.ail
./tersel run examples/test_v06_phase3.ail
./tersel run examples/test_v07_mut.ail
./tersel build examples/test_v07_ffi.ail test_v07_ffi && ./test_v07_ffi

# 関数単位の局所パッチ適用＋型検証＋正規化
./tersel patch <file> <fn_name> <patch_file_or_sexpr>

# 行末の `)` の過不足を字下げから直す（生成されたコードには最初に使う）
./tersel fix <file>

# モデルのプロンプトに入れる短い手引きを表示する
./tersel guide
```

---

## リポジトリ構成

- [SPEC_jp.md](SPEC_jp.md) — Tersel 言語仕様書（対象: v0.8.3）（[English](../../SPEC.md)）
- [GUIDE.md](../../GUIDE.md) — Tersel を書くモデル向けの短い手引き（英語。`tersel guide`）
- [AGENTS_JP.md](AGENTS_JP.md) — 開発ルール・設計指針（[English](../../AGENTS.md)）
- `cpp/` — C++17 リファレンス実装（`ast.hpp`, `parser.hpp`, `typecheck.hpp`, `vm.hpp`, `codegen.hpp`, `ailang.cpp`）
- `examples/` — サンプルコード・ベンチマーク（`test_v04_features.ail`, `test_v05_phase2.ail`, `test_v06_phase3.ail`, `test_v07_mut.ail`, `test_v07_ffi.ail`, `pi_10000_v04.ail` 等）
- [Document/](../) — 設計資料・比較実験レポート（`01`〜`05`）・ロードマップ（英語正本＋`Document/jp/`）

---

## ロードマップ

- **v0.4（完了）**: フラット `do`/`var` ブロック、`for`/`forr`、`break`/`continue`、`when`/`guard`/`cond`、複合代入、ビット演算、`StrBuf`/`fmt`、`tersel fmt`、フラット C++ AOT 出力。
- **v0.5（完了）**: 固定幅数値型（`i8`〜`u64`, `f32`）、汎用 `Vec<T>`・`Arr<T,N>`・`Map<K,V>`・`Set<T>`、値型 `struct`/`enum`/`Tuple`、`Opt`/`Res`/`?` エラー伝播、網羅的 `match`、`defer`、プロパティテスト `prop`、関数単位パッチ `tersel patch`、RC=1 In-place CoW 最適化。
- **v0.6（完了）**: 単相化ジェネリクス、`|>` ストリーム融合、ゼロコピー `Slice<T>`/`StrView`、`scan_lines`/`fields`/`split`/`join`、正規表現 `re_*`、バイナリ `Bytes`（`pack`/`unpack`）、`!(fs)` I/O、`(use ...)` モジュール。（詳細: [04_phase2_3_v06_jp.md](04_phase2_3_v06_jp.md)）
- **v0.7（完了 / Stage 4.1）**: ホワイトリスト方式の厳格な `!(mut)` エフェクト分離（ローカル新規コンテナは純粋扱い）、`!(ffi)` エフェクト、C ABI 最小版 `extern` / `link`（AOT 専用、VM ガード付き）。（詳細: [05_v07_mut_ffi_jp.md](05_v07_mut_ffi_jp.md)）
- **v0.8（完了・現在 / Stage 4.2）**: 順序のある型、`Vec` 上の二分ヒープ、`sort_by`、`keys`、`parse_int`。VM と AOT でコンテナの意味を統一。（詳細: [06_v08_containers_jp.md](06_v08_containers_jp.md)）
- **v0.9（計画 / Stage 4.3）**: CSV/テーブル集計・数値計算向けの薄い 1 トークン語彙 FFI ラッパーと、Python (`pandas`) vs. Tersel (AOT + C ABI) ベンチマーク比較。
- **v0.10（計画 / Stage 4.4a）**: 構造化データ並列 `par_for`/`par_map`/`par_reduce`、`Tensor<T>` / AVX2 SIMD ベクトル化。
- **v1.0（計画 / Stage 4.4b）**: DirectML/OpenVINO NPU オフロード、バイナリ AST（`.tslb`）、v1.0 仕様凍結。

---

## ライセンス

[MIT License](../../LICENSE)
