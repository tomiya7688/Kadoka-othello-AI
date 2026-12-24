# 候補手ランカーと uncertainty gating（learned move-ranker）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: handcrafted・ML・MC・探索の各 score を固定重みで足す（[fixed weighted fusion](advanced-model-distribution.md)、#152）だけでなく、「どの component をどの局面で信用するか」を教師データから学習する（Issue #165）。
- 状態: 入力 feature の並び、学習記録の schema（`kadoka.move_ranker_record.v1`）、教師 regret の出所、group 単位の train/holdout 分割、ridge 回帰による regret 予測器、固定重み baseline、calibration curve（ECE）、信頼度による経路の振り分け（uncertainty gating）、feature ablation、holdout での選択成績を実装済み。学習は合成データだけでテストし、実データは使わない。
- 最終確認日: 2026-12-24
- 関連文書: [Confidence / Uncertainty / 再評価優先度](confidence-uncertainty.md)（routing の入口）、[リスク校正](confidence-uncertainty.md#リスク校正と閾値profile280)（#280）、[候補手の randomizer](candidate-randomizer.md)（#331）、[責任の割り当て](blame-assignment.md)（#119）、[防御型ラベル](defensive-label.md)（#118）、家系の分割（`src/kadoka_othello/family_split.hpp` の `assign_family_splits`）。
- 範囲: 候補手 1 件ごとの入力 feature から regret（最善手との差）を予測し、局面群ごとに最小 regret の手を選ぶ純粋な関数群。実装は `src/kadoka_othello/move_ranker.hpp` と `src/kadoka_othello/move_ranker.cpp`。
- 対象外: 実データの学習と大きな計算、pairwise ranker（A/B 比較）、phase 別の hand-tuned baseline、same-budget League gate（対局による比較）、探索本体への接続（未接続）。

## 入口と基本フロー

```text
候補手ごとの RankerRecord（feature・教師 regret・group_id）
  -> validate_ranker_record（有限性・regret >= 0 を検査。fail closed）
  -> split_records_by_group（group_id 単位で train / holdout。同じ局面群は必ず同じ側）
  -> fit_regret_model（feature を平均・標準偏差で正規化し、ridge 回帰で regret を予測）
  -> predict_regret（候補ごとの予測 regret。小さいほど良い）
  -> group_confidence（最善と次善の予測差 / (差 + residual_scale)）
  -> route_by_confidence（CheapPath・SelectiveMc・DeepVerification・ExactHandoff）
```

## 入力 feature（RankerFeature）

並びは固定する。並びを変えると保存済みの記録とモデルの意味が変わるため、版を上げる。

| 位置 | 名前 | 意味 |
| --- | --- | --- |
| 0 | `handcrafted_score` | handcrafted 評価の値（大きいほど良い） |
| 1 | `policy_prior` | policy の事前確率 |
| 2 | `learned_value` | 学習済み value / Q |
| 3 | `model_uncertainty` | モデルの不確かさ（大きいほど不確か） |
| 4 | `mc_win_rate` | MC の勝率 |
| 5 | `mc_variance` | MC の分散 |
| 6 | `component_disagreement` | component 間の不一致 |
| 7 | `empties_ratio` | 空きマスの割合 |

raw の値を保存し、正規化は学習側で行う（[ScoreValue](score-value.md) の尺度を混ぜない）。

## 教師 regret と出所

- regret は「教師の最善手の値 - この手の値」で、0 以上。
- 出所（TargetSource）は優先順位の高い順に exact、strong search、multi-engine agreement、high-budget MC、terminal。記録には出所を残す。

## 分割（leakage 防止）

- `split_records_by_group` は group_id を家系の分割（`src/kadoka_othello/family_split.hpp`）の `assign_family_splits` に渡し、同じ group を同じ側に入れる。
- group_id には「同一対局・同一対称局面」を入れる。対称局面を同じ ID にそろえる作業は呼び出し側の責任である。
- 同じ seed と同じ group の集合なら分割は同じになる。

## 予測器（RegretModel）

- 学習: feature を平均と標準偏差（0 の時は 1）で正規化し、regret の平均を bias にして `(XᵀX + λI) w = Xᵀy` を Gauss 消去法で解く。
- 推論: `bias + w・z`。小さい regret を良い手とみなす。
- `residual_scale` は学習記録上の RMSE（0 の時は 1）で、信頼度の分母に使う。

## Baseline

| 方式 | 実装 | 状態 |
| --- | --- | --- |
| fixed weighted fusion | `fixed_fusion_score`（固定重みの加重和。小さいほど良い） | 実装済み（#152 の代わりの最小版） |
| learned fusion（ridge 回帰） | `fit_regret_model` と `predict_regret` | 実装済み |
| learned fusion + uncertainty routing | `group_confidence` と `route_by_confidence` | 部品のみ実装。探索への接続は未実装 |
| phase-based hand-tuned fusion | なし | 未実装 |

固定重み（`fixed_fusion_score`）は次の値を使う。順序は RankerFeature と同じ。

```text
[-0.4, -0.2, -0.3, 0.1, -0.2, 0.05, 0.1, 0.0]
```

## Calibration と confidence

- `calibration_curve` は予測 regret の小さい順に、件数が等しい区間へ分け、区間ごとの予測平均と実測平均を出す。ECE は区間の |予測 - 実測| を件数で重み付けした平均。
- `group_confidence` は `gap / (gap + residual_scale)` で 0〜1 の値を作る。候補が 1 件だけなら 1。

## Uncertainty gating（経路の振り分け）

`route_by_confidence` は次の順に判定する（閾値は `RoutingThresholds`）。

1. confidence が `high_confidence`（既定 0.8）以上なら `CheapPath`（追加の計算をしない）。
2. confidence が `low_confidence`（既定 0.4）以上なら `SelectiveMc`（迷う手だけ MC を追加する）。
3. それ未満で空きマスが `exact_handoff_max_empties`（既定 14）以下なら `ExactHandoff`。
4. それ以外は `DeepVerification`（深い探索で検証する）。

閾値は暫定の既定値であり、実データの校正（calibration curve）で決める。

## 評価と ablation

- `evaluate_selection` は group_id ごとに最小の score の手を選び、その教師 regret の平均（`mean_chosen_regret`）と、教師 regret が 0 だった割合（`top1_agreement`）を出す。
- `ablate_feature` は 1 つの feature を学習と holdout の両方で 0 にして学習し直し、holdout の平均絶対誤差の増分（`mae_increase`）を出す。増分が大きい feature ほど予測に効いている。

## テスト方針

- テストは `src/tests/move_ranker_tests.cpp` にあり、合成データ（乱数で作った feature と regret）だけを使う。学習データや実データは使わず、リポジトリにも入れない。
- 合成データでは、固定重みと逆向きに効く feature を真の regret に入れ、学習器が固定 fusion より悪い手を選ばないことを確かめる。

## 完了条件の対応（Issue #165）

- [x] training record schema（`RankerRecord`・`ranker_record_to_json`）
- [x] rank / regret target（regret は最善手との差。`TargetSource` の優先順位つき）
- [x] grouped holdout（`split_records_by_group`）
- [x] calibration curve（`calibration_curve`・ECE）
- [x] confidence-aware routing（`group_confidence`・`route_by_confidence`）
- [x] feature ablation（`ablate_feature`）
- [ ] fixed fusion 超えの same-budget League gate（対局による比較は未実施。合成データでの選択成績の比較は済み）

## 未了と後続

- 実データの教師（exact・strong search など）の記録への接続と、実データでの学習は行わない。
- pairwise ranker（A/B 比較）と phase-based hand-tuned baseline は未実装。
- 探索本体（MC の追加・deep verification・exact handoff）への接続は未実装。子 Issue #367〜#369 で扱う。
