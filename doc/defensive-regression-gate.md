# 防御型AI の regression gate（major-blunder 低減と過剰防御の検査）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 「悪手率は下がったが弱くなった」「勝率は高いが致命手が増えた」防御型モデルを昇格させない（Issue #283。親 Issue #122 の gate 条件を満たす判定規則）。
- 状態: 判定規則（閾値・比較対象・slice）と判定・JSON 報告は実装済み（`kadoka_defensive_regression_gate_tests`）。exact・teacher holdout と対戦の実測値を集める runner、#5 の promotion decision artifact への書き出しは未実装。
- 最終確認日: 2026-12-06
- 関連文書: [Confidence / Uncertainty](confidence-uncertainty.md)（risk 校正・防御選択）、[有段者型 AI の strength gate](dan-strength-gate.md)（対戦の得点率と Wilson 下限を再利用する）。
- 範囲: 6x6・8x8・10x10 の盤面ごとの防御指標、比較対象との対戦、over-defense slice、latency を入力にして、昇格の可否と機械可読な理由を返す純粋関数。
- 対象外: holdout の抽出と実測、対戦の実行（League 側の仕事）、昇格先の書き込み（#5）。

## 判定の入力

盤面サイズ（6・8・10）ごとに `BoardEvidence` を1つ渡す。

| 項目 | 内容 |
|---|---|
| `candidate` | 判定対象の防御指標（`DefensiveMetrics`）。大悪手率・壊滅率・false-safe 率・false-risk 率・best-set recall・平均 regret・exact endgame accuracy（任意。未計測は空） |
| `baselines` | 比較対象ごとの防御指標。既定は `normal_evaluate`・`evaluate_learning`・`defensive_champion`・`classical_strong_search` |
| `paired_games` | 比較対象ごとの対戦成績（候補の視点、`dan_gate::MatchStat`） |
| `over_defense_candidate` / `over_defense_reference` | over-defense slice ごとの過剰防御率（候補と normal Evaluate） |
| `p95_think_us` | 候補の p95 思考時間。未計測なら空 |

slice は `winning_positions`・`safe_x_c_moves`・`forced_tactical_concessions`・`parity_endgame`・`low_mobility_sacrifice`。

## 判定規則

`DefensiveGateProfile` の既定値（版 `defensive_regression_gate.v1`）。

1. **coverage**: 必須の盤面の証拠が揃い、局面数が `min_samples`（200）以上、比較対象と slice の証拠が揃う。足りなければ `insufficient_evidence`。
2. **blunder_reduction**: 比較対象ごとに、候補の大悪手率が基準の `(1 - min_blunder_reduction)` 倍（既定 10% 低減）以下。基準が 0 の時は増えないことだけを求める。
3. **catastrophe_not_worse**: 壊滅的な手の率が比較対象より増えない（collapse の非増加）。
4. **false_safe_guard**: false-safe 率が絶対上限 `max_false_safe_rate`（既定 0.05）以下。比較対象に依らない。
5. **strength_floor**: 比較対象との対戦の得点率が `0.5 - strength_margin`（既定 0.02）以上。点推定で非劣性を判定し、Wilson 下限は報告の detail に残す。対局数が `min_paired_games`（200）未満なら `insufficient_evidence`。
6. **exact_accuracy**: 比較対象ごとに、候補の exact endgame accuracy が比較対象から `max_exact_accuracy_regression`（既定 0、つまり下がらないこと）を超えて下がらない。候補か比較対象の値が空なら `insufficient_evidence`（`exact_accuracy_coverage`）。
7. **over_defense**: slice ごとに、normal Evaluate からの過剰防御率の増加が `max_over_defense_regression`（既定 0.02）以下。
8. **latency**: p95 思考時間が `max_p95_think_us` 以下。上限が未設定、または未計測なら不合格（計測前は通さない）。

1 条件でも不合格なら `promotable` は false になる（hard fail）。

## 機械可読な理由

`failed` には次の理由コードを重複なく入れる。

- `insufficient_evidence`
- `blunder_not_reduced`
- `catastrophe_increased`
- `false_safe_exceeded`
- `strength_below_floor`
- `exact_accuracy_regressed`
- `over_defense_regressed`
- `latency_over_budget`
- `latency_unmeasured`

`defensive_gate_report_to_json()` は `kadoka.defensive_regression_gate.v1` の JSON を作る。`format`・`profile_version`・`promotable`・`failed`・`checks`（条件ごとの名前・盤面・比較対象・合否・理由・内訳）を固定の順序で出す。

## 完了条件への対応

- blunder/collapse 低減: `blunder_reduction` と `catastrophe_not_worse`。
- false-safe guard: `false_safe_guard`。
- strength floor（overall score の許容下限）: `strength_floor`（点推定の非劣性）。
- exact endgame accuracy: `exact_accuracy`（比較対象からの退行を `max_exact_accuracy_regression` 以内に抑える）。
- over-defense slice: `over_defense`（5 slice）。
- 6x6/8x8/10x10: `required_boards` で必須化。
- paired evaluation: `paired_games` と比較対象ごとの `paired_evaluation` 条件。
- fail reason machine-readable: 上の理由コードと JSON。
- #5 promotion decision artifact: 未実装。本報告の JSON を #5 の成果物へ添付する作業は #5 の範囲で行う。

## テスト

`kadoka_defensive_regression_gate_tests` は次を確かめる。合格する証拠は昇格できる。大悪手の低減が不足すると `blunder_not_reduced`。基準が 0 の時は増加だけを拒否する。壊滅率の増加、false-safe の上限超過、強さの非劣性違反、exact endgame accuracy の退行（上限内は合格、超過は `exact_accuracy_regressed`、欠落は `insufficient_evidence`）、過剰防御の増加、latency の超過と未計測、上限未設定の fail-closed、盤面の欠落と件数不足の `insufficient_evidence`、範囲外の割合の例外、JSON の理由コード。
