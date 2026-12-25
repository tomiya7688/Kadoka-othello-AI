# Tree の exact 連携と探索内部 Dataset 出力（Issue #116）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

Pure Tree（`doc/pure-tree.md`）の木のうち、空きマスが少ない終盤のノードを exact solver で引き、厳密な結果を学習の例（`TrainingSample`、`doc/training-sample.md`）として書き出す経路を定めます。投入の判定は既存の `decide_exact_handoff`（#207）、solver は既存の `ExactSolver` 契約（`doc/exact-solver.md`）を使い、新しい読み方は作りません。木の走査・盤面の再生・JSON Lines への書き出しだけを新しく足します。出力は creator 側の部品だけに置き、Core API には出しません。

## 状態

| 項目 | 状態 |
| --- | --- |
| 終盤ノードの判定（空きマス閾値・訪問数の下限・分岐・予算） | 実装・テスト済み（`decide_exact_handoff` を再利用） |
| exact 結果の取得（WDL・石差・最善手集合・ノード数） | 実装・テスト済み（`ExactSolver` を再利用。打ち切りは exact として扱わない） |
| exact と完全読み（`solve_root`・`solve_small_root`）の一致 | テスト済み（6・8 の合成局面） |
| 学習の例（exact 出所・T0）の作成と検査 | 実装・テスト済み（`validate_training_sample` を通す） |
| 木の走査・盤面の再生・予算の会計 | 実装・テスト済み（合成の木） |
| JSON Lines への書き出しと読み直し | 実装・テスト済み |
| 盤サイズ 10 の exact | 対象外（bitboard 版は一辺 8 以下。判定理由 `board_too_large_for_bitboard` で投入しない） |
| 実際の対局の木からの大量収集・学習への投入 | 未了（学習データは作らず、合成データだけで確かめた） |

最終確認日: 2026-12-25

## 範囲

- 範囲: 終盤ノードの exact 投入の判定、exact 結果の学習の例への変換、木の走査による収集、JSON Lines への書き出し。
- 範囲外: 投入方針の実測による校正（`decide_exact_handoff` の v1 の固定式のまま）、Tuned Tree の探索中に exact 値を使うこと、学習データの生成と学習の実行、盤サイズ 10 の exact。

## 構成

| 型・関数 | 役割 |
| --- | --- |
| `TreeExactPolicy` | 空きマス閾値・訪問数の下限・1 局面のノード上限・収集全体の予算・置換表の状態 |
| `lookup_tree_exact` | 1 局面について判定し、投入するなら `ExactSolver` で厳密な値を引く |
| `training_sample_from_exact_lookup` | 厳密な結果から `TrainingSample`（exact・T0）を作る。厳密でなければ作らない |
| `collect_tree_exact_samples` | 木の添字の昇順に走査し、終盤ノードを引いて学習の例の列と集計を返す |
| `tree_exact_samples_to_jsonl` | 学習の例を JSON Lines（1 行 1 例）にする |
| `decide_exact_handoff`（再利用） | 空き・分岐・奇数の空き領域・予算から投入するかを決める |
| `ExactSolver` / `BitboardExactSolver`（再利用） | 完全読みの契約と、一辺 8 以下の盤のビットボード版 |
| `relabel_internal::count_odd_empty_regions`（再利用） | 奇数の空き領域の数 |

ファイル: `src/kadoka_othello/tree_exact_bridge.hpp` と `.cpp`（creator 側の部品。runtime の CMake の対象には入れない）。テスト: `src/tests/tree_exact_bridge_tests.cpp`（`kadoka_tree_exact_bridge_tests`）。

## 投入の流れ

1. 木の各ノードについて、訪問数が `min_visits` 未満なら対象外にします。
2. 根からの辺の着手を `rules::apply_move` で再生し、盤面を復元します。着手者は親ノードに保存された手番を使います。
3. 空きマスが `empty_threshold` を超えるノードは対象外にします（集計では `skipped_by_threshold`）。
4. 残り予算が 0 なら投入しません（`skipped_by_budget`）。
5. `lookup_tree_exact` で判定します。判定が投入しないなら `skipped_by_decision` です。
6. 投入した局面は、使ったノード数を予算から引きます。exact が偽（ノード上限で打ち切り）なら学習の例は作りません。

## 学習の例の中身

| フィールド | 値 |
| --- | --- |
| `target_source` / `teacher_quality` | `exact` / `T0Exact` |
| `policy` | 最善手集合の一様分布。pass と終局では空 |
| `value` | 手番側視点の WDL。勝ち 1・引き分け 0・負け -1 |
| `final_disc_difference` | 手番側視点の最終石差 |
| `label_id` | `pure-tree-node-<ノードの添字>`（同じ木の中で一意） |
| `game_id` | 呼び出し側が渡す文字列 |
| `ply` | 盤の石の数から 4 を引いた値（初期局面は 0） |

## 決定性と検査

- 木の走査は添字の昇順です。exact solver は決定的なので、同じ木・同じ方針なら結果も書き出しも一致します。
- 根の盤面の盤サイズと手番が木と一致しない時は、例外で収集を止めます。
- 作った学習の例は、必ず `validate_training_sample` を通します。

## 関連

- 木: [Pure Tree](pure-tree.md)、[Tuned Tree](tuned-tree.md)
- exact: [standard ExactSolver 契約](exact-solver.md)
- 学習の例: [TrainingSample](training-sample.md)
