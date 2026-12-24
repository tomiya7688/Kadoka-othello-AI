# hard-example 再学習ループ（Issue #140）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: Mine が間違えやすい局面を掘り、予算を集中して再評価し、データを更新して候補を作り、holdout で gate する1周のループを定める。計算資源を全局面へ均等に使わない。
- 状態: 合成データで「選ぶ→再評価→データ更新→候補→gate」の1周を動かす処理を実装済み（`kadoka_hard_example_loop_tests`）。大規模な実行と NN の再学習は未了。
- 最終確認日: 2026-12-24
- 関連文書: [Confidence / Uncertainty / 再評価優先度](confidence-uncertainty.md)（理由付きの再評価選択 `plan_reanalysis_queue`）、[防御型ラベル](defensive-label.md)（#118）、[リスク校正（#280）](confidence-uncertainty.md)、[多 engine の relabel](multi-engine-relabeling.md)（#136 の計画器 `plan_relabel_position`）。
- 範囲: hard-example の採点・理由・混合比率・適応的な再評価段階・1周の流れと gate を、`src/kadoka_othello/hard_example_loop.{hpp,cpp}` の純粋な関数と、差替え可能な再評価の口（`IHardExampleReevaluator`）で定める。
- 対象外: 実際の engine 呼び出しによる再評価、NN の再学習、学習データ・棋譜の読み込み（学習データはリポジトリに入れない）、大規模な ablation、#463（regret head・prioritized regret buffer）。

## 既存部品の確認と再利用

Issue 本文の項目のうち、次は既に実装済みだったため新規に作らず再利用した。

| 項目 | 既存の実装 | 扱い |
| --- | --- | --- |
| model uncertainty・confidence | `confidence.hpp`（`ConfidenceFactors`、`BaselineConfidenceCalculator`） | 入力として使う |
| 理由付きの選択・予算・quota・provenance | `plan_reanalysis_queue`、`ReanalysisPlan`、`reanalysis_plan_to_json` | 理由の考え方を参照する。本モジュールは別の採点を持つ |
| risk calibration（#280） | `risk_calibration.hpp`、`decide_risk_filter` | 本モジュールの対象外（危険手の判定は #280 の規則を使う） |
| defensive label（#118） | `defensive_label.hpp` | 本モジュールの対象外（再評価の出力の一つとして接続予定） |
| 再評価の予算計画（#136・#205） | `relabel_planner.hpp`、`plan_relabel_position` | 段階ごとの見積もりに使う（`relabel_units_for_tier`） |
| holdout の隔離 | `promotion_gate.hpp`（`final_holdout_games`） | 方針を合わせる。本モジュールは game 単位の hash で分ける |

既存の部品に無かったのは、hard-example の**採点の定義**、**複数理由での掘り出し**、**混合 replay の比率**、**再評価の段階を予算へ結びつける規則**、**1周の流れと holdout gate** の5点である。これを本モジュールで定める。

## 採点（hard-example score）

各シグナルを 0〜1 の値にし、重みを掛けて和にする。閾値以上のシグナルを理由として記録する。

| 理由（`HardExampleReason`） | 値の作り方 | 既定の重み |
| --- | --- | --- |
| `uncertainty` | 不確実性をそのまま使う | 1.0 |
| `teacher_disagreement` | 教師どうしの不一致をそのまま使う | 1.0 |
| `high_regret` | regret ÷ `regret_scale` を 1 で丸める | 1.0 |
| `model_search_mismatch` | 真なら 1、偽なら 0 | 0.5 |
| `value_error` | 値の誤差 ÷ `value_error_scale` を 1 で丸める | 1.0 |
| `rare_route` | 真なら 1、偽なら 0 | 0.25 |
| `recent_failure` | 真なら 1、偽なら 0 | 0.25 |

- 理由の閾値は `reason_threshold`（既定 0.5）。1局面が複数の理由を持てる。
- 既定の重みと閾値は差替え可能な初期値であり、正しい定義ではない。実データでの校正は未了。

## 適応的な再評価の段階

得点から段階を決め、段階ごとに `plan_relabel_position` で見積もった予算単位を使う。

| 得点 | 段階（`RelabelBudgetTier`） | 教師 | 予算の見積もり |
| --- | --- | --- | --- |
| `medium_threshold` 未満 | `none` | 再評価しない | 0 |
| `medium_threshold` 以上・`deep_threshold` 未満 | `medium` | T3（単一 engine） | engine 1 回ぶん |
| `deep_threshold` 以上 | `deep` | T2（強い ensemble・engine 2） | engine 2 回ぶん |
| `deep_threshold` 以上かつ exact 対象 | `exact` | T0（exact） | exact の nodes の見込み |

- 計画が `OverBudget` の段階は実行しない（予算単位を無限大とみなす）。
- 1周で使う合計は `relabel_unit_budget` を超えない。超えた候補は再評価されず、古い教師のまま残る。

## 混合 replay（balanced replay）

学習に入れる局面は、次の4つの pool から比率で取る（`HardExampleRecipe`）。

| pool | 入る条件（優先順） | 並べ方 | 既定の比率 |
| --- | --- | --- | --- |
| `hard` | 段階が `none` 以外 | 得点の降順 | 0.3 |
| `recent` | 直近の失敗（`recent_failure`） | 得点の降順 | 0.1 |
| `rare` | 出現の少ない経路（`rare_route`） | 得点の降順 | 0.1 |
| `base` | 上のどれでもない局面 | seed と局面 ID の hash の順 | 残り（0.5） |

- 比率の合計は 1（誤差 1e-9 以内）。端数と空いた枠は `hard`・`recent`・`rare`・`base` の順に残りで埋める。
- 同じ `sample_id`（`game_id@ply`）は `max_duplicates_per_position`（既定 1）件まで。同じ局面の大量重複による過学習を防ぐ。
- holdout の局面は選ばれない。

## 1周の流れ（`run_hard_example_cycle`）

1. champion の holdout 誤差を測る（`holdout_error_before`）。理由別の件数を数える。
2. `select_hard_examples` で局面を選ぶ。
3. 段階ごとの見積もりが `relabel_unit_budget` に収まるものだけ、`IHardExampleReevaluator::reevaluate` を呼ぶ。holdout は呼ばない。
4. 再評価の値で局面の教師の値・世代・段階を更新する（データ更新）。
5. holdout を除いた局面から候補（世代は champion + 1）を作り、holdout 誤差を測る（`holdout_error_after`）。
6. 候補の誤差が champion より `gate_min_improvement` を超えて小さく、holdout が 1 件以上の時だけ champion を候補へ置き換える。それ以外は champion を変えない（gate 失敗時の不変）。

- データ更新は gate の結果に関係なく残る。データの改善を捨てず、champion の差し替えだけを止める。
- 候補の学習器は `SliceMeanModel`（slice ごとの平均値）である。NN の再学習ではなく、ループの gate と世代管理を検証するための代用品である。

### 報告（provenance）

`HardExampleCycleReport` と `hard_example_cycle_to_json` が次を残す。

- 世代（`generation`）、局面数、holdout 数、掘られた局面数（`mined_count`）、理由別の件数（`reason_counts`）
- 選ばれた局面ごとの得点・理由・pool・段階・見積もりの予算単位・再評価したか
- 再評価の件数と使った予算単位、holdout 誤差（昇格前後）、昇格したか、周の終了後の champion の世代

## 完了条件への対応（Issue #140）

| 完了条件 | 状態 |
| --- | --- |
| hard-example score 定義 | 実装済み（`score_hard_example`）。既定の重みは暫定 |
| 複数 reason で mine 可能 | 実装済み（7 理由。1局面が複数の理由を持つ） |
| adaptive relabel budget | 実装済み（`choose_relabel_tier`・`relabel_units_for_tier`・予算上限） |
| #136 の教師 relabel へ接続 | 見積もりは `plan_relabel_position` を使う。実際の engine 呼び出しへの接続は未了（`IHardExampleReevaluator` の実装が必要） |
| balanced replay Recipe | 実装済み（`HardExampleRecipe`・`select_hard_examples`） |
| generation provenance | 実装済み（報告と JSON。世代と理由・段階を残す） |
| fixed holdout を学習へ混ぜない | 実装済み（holdout は選択・再評価・学習から除く。テストで確認） |
| gate 失敗時 champion 不変 | 実装済み（テストで確認） |
| 最低 1 回 E2E cycle | 合成データで 1 周を実行するテストで確認（昇格する場合と失敗する場合の両方） |
| 世代間で精度改善の傾向を追跡可能 | 世代・holdout 誤差・champion の世代を報告に残す。大規模な世代列の実行は未了 |

## 検証

- 合成データだけを使う（`src/tests/hard_example_loop_tests.cpp`、`kadoka_hard_example_loop_tests`）。学習データは使わず、リポジトリに入れない。
- 確かめる内容: 複数理由の採点、閾値と段階、holdout の game 単位の分割、holdout を選ばず再評価しないこと、重複の上限、混合比率（6・2・2・10 の件数）、同じ seed の再現、予算 0 で再評価しないこと、gate 失敗時に champion が変わらないこと、2 周の世代の追跡。

## 未了

- 実際の engine による再評価（`IHardExampleReevaluator` の本番実装）と、#136 の relabel runner への接続。
- NN の再学習と、候補の学習データの読み込み。
- 既定の重み・閾値・比率の校正（実データと ablation が必要）。
- 再訪による regret の減衰（mastery decay）と regret head・prioritized regret buffer（#463）。
- 大規模な実行（複数世代の E2E と、精度改善の統計的な確認）。
