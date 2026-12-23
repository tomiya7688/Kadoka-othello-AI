# 根並列の反復深化探索（root parallel・Issue #164）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: multi-core で、同じ思考時間あたりの探索量を増やす。値（根の最善手・根の値・PV・完了した反復）は逐次探索と一致させる。
- 状態: 根並列（root parallel）の baseline を実装済み。既定は逐次（`root_threads = 1`）。
  - [x] root-parallel baseline（根の全合法手を複数スレッドで読み、順序どおりに畳む）
  - [ ] YBWC-like split 実験
  - [ ] shared TT safety（共有置換表はまだ使わない。並列時は置換表なしの時だけ並列にする）
  - [ ] cancellation / deadline の並列対応（期限・キャンセルがある時は並列にしない）
  - [ ] thread-count benchmark（speedup・nodes/sec・duplicate work の計測）
  - [x] deterministic correctness suite（逐次と並列の一致テスト `test_root_parallel_matches_sequential`）
  - [ ] same-time League gate

## 目的

同じ思考時間で探索量を増やすため、根の候補を複数スレッドで読む。並列化で値が変わると強さの比較が意味を失うため、結果は逐次と一致することを最優先にする。

## 要件

- `root_threads` が 1 の時は従来の逐次探索と同じ。既定は逐次。
- 並列にしても、根の値・根の最善手・PV・完了した反復の列は逐次と一致する。同点の決め方も逐次と同じ（手の並びの先頭を優先）。
- 並列の対象は、全窓・置換表なし・ノード上限なし・期限なしの探索だけ。それ以外は逐次に戻る（ノード上限の途中打ち切りは、並列では逐次と同じ位置で止められないため）。
- スレッドは標準ライブラリの `std::thread` だけを使う。外部依存は追加しない。

## 設計

### 構成要素と責務

- `StrongSearchOptions::root_threads`（既定 1）: 根の手を並列に読むスレッド数。
- `search_root_moves_parallel`（無名名前空間）: 根の手の添字を `std::atomic` で配り、各スレッドが自分専用の `SearchCounter` と `OrderingStats` で読む。共有するのは読み取り専用の盤面・手の並び・設定だけ。
- `run_iterative_deepening`: 並列にできる時は、結果を手の並びの順に畳んで根の値と最善手を決める。

### 並列の条件

- `root_threads > 1`、`use_pvs` と `aspiration_window` が無効（全窓）、`table == nullptr`、`max_nodes == kUnlimitedNodes`、`deadline == nullptr`。
- 条件を外れた時は従来の逐次の経路を通る。

### 正しさ

- 全窓・置換表なしの子の読みは、手ごとに独立で、読む順序と読むスレッドに依存しない。そのため各手の値と PV は逐次と同じ。
- 根の値の畳み込みは、手の並び（`ordered_root_moves`）の順に行う。`value > best_value` で更新するので、同点は先に出た手が残る（逐次と同じ）。
- 並べ替え統計とノード数は、スレッドごとに持って最後に合計する。共有の書き込みは無い。
- スレッドの例外は最初の1つを保持し、全スレッドを待ってから投げ直す。途中の結果は確定値にしない。

## 動作フロー

1. 並列にできる条件を判定する。
2. 反復ごとに、手の並びを作る。
3. 並列の時は、スレッドを起こして全手を読み、終わってから順序どおりに畳む。
4. 逐次の時は、従来どおり根の手を順に読む。

## インターフェース

- `StrongSearchOptions::root_threads`（`std::uint32_t`、既定 1）。
- 戻り値 `StrongSearchTrace` の形は変えない。

## 検証

- `src/tests/strong_search_tests.cpp`
  - `test_root_parallel_matches_sequential`: 3つの局面・2/4/8 スレッドで、逐次と各反復の完了・最善手・PV・根の手の並び・根の値・境界が一致する。既定の `root_threads` が 1 であることも確かめる。
- 時間は比べない（決定的な結果だけを比べる）。

## 失敗時・運用

- 失敗パターン: 共有の統計や置換表を複数スレッドから書くと、値や統計が競合で変わる。このため今の baseline は共有の書き込みを持たない。
- 並列は既定で無効。呼び出し側が `root_threads` を指定した時だけ使う。
- 未実装: 置換表の共有、期限・キャンセルの並列対応、YBWC、計測（speedup・TT contention）、League gate。これらは上の状態の欄に未完了として残す。

## 未解決事項

- 利用可能なコア数に応じた自動の `root_threads`（available-core auto）と、hardware 依存の profile の記録。
- 期限つきの探索での並列化（期限の判定と未完了結果の扱いを逐次と揃える必要がある）。

## 関連資料

- 実装: `src/kadoka_othello/strong_search.hpp`、`src/kadoka_othello/strong_search.cpp`
- テスト: `src/tests/strong_search_tests.cpp`（CMake の `kadoka_strong_search_tests`）
- 関連: [反復深化探索（PVS / NegaScout・aspiration window）](iterative-deepening.md)、[置換表（Zobrist hash と Transposition Table）](transposition-table.md)
