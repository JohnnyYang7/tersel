# Tersel — プロジェクト開発ルール・設計指針

[English](../../AGENTS.md) | 日本語

今後の言語仕様追加・VM/コンパイラ改修・サンプル記述時は、必ず本ファイルの目的と原則を基準に判断すること。

## 1. プロジェクトの最上位目的（Core Goals）

**Tersel**（初期試作名：`AILang`）は、人間の手書き可読性ではなく **AI（LLM）によるコード生成・自己検証・高速実行** に特化したプログラミング言語である。すべての設計判断は以下の 3 大目的を満たさなければならない。

1. **効率性・高速性の最優先（Efficiency & Native Speed）**
   - AOT コンパイル（`tersel build`）では **手書きの純ネイティブ C++ と同等以上の実行速度** を維持する。
   - バイトコード VM（`tersel run` / `BytecodeVM`）でも `VMVal` 16 bytes のコンパクト表現と決定論的参照カウント＋フリーリスト再利用により、**極小メモリフットプリント・リークゼロ（`leaked=0`）・高速実行** を両立する。
   - GC（ガベージコレクション）、動的型付け、暗黙の遅延評価、仮想関数テーブル（vtable）、例外スタック巻き戻しなど、実行時オーバーヘッドや予測不能な遅延を生む機構は導入しない。

2. **コード生成時のトークン削減（Token Minimization）**
   - LLM の出力トークン数（コスト・レイテンシ）と誤生成率を同時に最小化する。
   - **BPE 1トークン正準語彙**（`i64`, `f64`, `str`, `vec`, `at`, `put`, `len`, `fmt`, `+=` 等）、**不変・純粋デフォルト（0トークン）**、**フラット制御構文**（`do`, `var`, `for`, `guard`, `|>` ストリーム融合）を採用し、ネストと閉じ括弧の増殖を抑える。
   - **「1機能＝1正準表現（Canonical Form）」** を徹底する。ただし連番変数（`v0, v1`）＋ `goto` ジャンプへ解体するような極端な低水準記号化は、LLM の意味的 Attention とコンパイラの最適化解析（SIMD・境界チェック除去・並列化）を破壊するため採用しない。
   - 初期生成時だけでなく、関数・AST ノード単位の局所パッチ更新（`tersel patch`）や契約連動プロパティテスト（`prop`）により、修正ループ全体の消費トークンも最小化する。

3. **決定論的安全性と自己検証の内包（Deterministic Self-Verification）**
   - 厳格な静的型検査（暗黙の型変換なし・`null` 排除）、エフェクト分離（純粋関数と `io` / `mut` / `fs` 等の分離）、契約（`pre` / `post`）、組み込みテスト（`test` / `prop`）を言語自体に統合し、コンパイル時および実行直前にバグを即時検出する。

## 2. 言語仕様・実装追加時のチェックリスト（Design Gate）

新機能や構文・オペコードを追加する際は、毎回以下を確認すること。

- [ ] **重複・一貫性確認**: 既存の AST・オペコード・組み込み関数と重複していないか。人間向けの見た目だけの糖衣構文（TIMTOWTDI）になっていないか。
- [ ] **トークン対効果**: その仕様により生成コードのトークン数が減るか（`compare_tokens.py` で計測）。
- [ ] **VM / AOT 両対応と速度維持**: `BytecodeVM` と `CppCodegen` の双方で動作し、`VMVal`（16 bytes trivially copyable）のサイズ制約や `AILANG_MEM_STATS=1` での `leaked=0` を破っていないか。
- [ ] **コンパイラ最適化親和性**: ループ境界や純粋性・所有権の情報が失われず、AOT 時のインライン展開・SIMD ベクトル化・将来のマルチコア/NPU オフロードを阻害しないか。
- [ ] **仕様書・テスト同期**: [SPEC.md](../../SPEC.md) および単体テスト・比較ベンチマークを更新したか。

## 3. 主要ドキュメント・構成ファイル

| パス | 役割 |
|---|---|
| [README_jp.md](README_jp.md) | 日本語版 README（[English](../../README.md)） |
| [SPEC_jp.md](SPEC_jp.md) | 日本語版 言語仕様書（対象: v0.8.5）（[English](../../SPEC.md)） |
| [GUIDE.md](../../GUIDE.md) | Tersel を書くモデル向けの短い手引き（英語）。`tersel guide` が表示する。直したら `python tools/gen_guide.py` を実行して再ビルドする |
| [01_primes_1000_jp.md](01_primes_1000_jp.md) | 第1回レポート（[English](../01_primes_1000.md)） |
| [02_pi_10000_jp.md](02_pi_10000_jp.md) | 第2回レポート（[English](../02_pi_10000.md)） |
| [03_language_spec_plan_jp.md](03_language_spec_plan_jp.md) | 第3回計画書（[English](../03_language_spec_plan.md)） |
| [04_phase2_3_v06_jp.md](04_phase2_3_v06_jp.md) | 第4回レポート：Phase 2/3 実装（[English](../04_phase2_3_v06.md)） |
| [05_v07_mut_ffi_jp.md](05_v07_mut_ffi_jp.md) | 第5回レポート：Stage 4.1 (v0.7) `!(mut)` 分離・C ABI FFI（[English](../05_v07_mut_ffi.md)） |
| [06_v08_containers_jp.md](06_v08_containers_jp.md) | 第6回レポート：v0.8 順序のある型・ヒープ・`sort_by`・`keys`・VM と AOT の一致（[English](../06_v08_containers.md)） |
| `cpp/` | C++17 リファレンス実装（`ast.hpp`, `parser.hpp`, `typecheck.hpp`, `vm.hpp`, `codegen.hpp`, `indent_fix.hpp`, `big_stack.hpp`, `ailang.cpp`） |
| `compare_tokens.py` | フォーマット別のバイト数・行数・概算トークン数計測スクリプト |
| `examples/` | 検証・ベンチマーク用サンプルコード群 |

## 4. コミット時の AI エージェント表記ルール

AI エージェントが git コミットを作成する際は、GitHub Insights でコミット比率を可視化するため、コミットメッセージ末尾に以下の `Co-Authored-By` トレーラーを必ず付与する（いずれも GitHub 上の `type: User` アカウント）。

- **Gemini (Antigravity)**: `Co-Authored-By: Gemini <200291788+gemini-code-assist@users.noreply.github.com>`
- **Claude**: `Co-Authored-By: Claude <noreply@anthropic.com>`（`Claude Opus 5.5 <noreply@anthropic.com>` 等のモデル名付きも可）
