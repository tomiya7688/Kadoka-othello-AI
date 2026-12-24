# 手書き評価の weight schema（全 feature の接続と検査）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 既存の手書き feature（#175〜#179 の adapter と #178 の安定石）を 1 つの weight schema に接続し、6x6・8x8・10x10 で同じ検査を通す評価器を作る（Issue #92）。
- 状態: 実装済み（`src/kadoka_othello/handwritten_evaluator.{hpp,cpp}`、テスト `kadoka_handwritten_evaluator_tests`）。feature の実装は作り直さず、`evaluator_features` と `make_stable_feature` を使う。weight は人間が決めた固定値で、設定は `evaluator_core` の検査と hash に通す。
- 最終確認日: 2026-12-24
- 関連文書: [非学習 Evaluator の共通基盤](evaluator-core.md)、[前線石・露出の評価](frontier-features.md)、[mobility 評価](mobility-features.md)、[隅・X/C・辺の評価器](edge-corner-evaluator.md)、[安定石評価](stable-evaluator.md)、[tempo・石差の評価器](tempo-disc-evaluator.md)、[手動 weight 調整](manual-weight-tuning.md)。
- 範囲: 盤面サイズ 6・8・10。14 個の feature（後述）と、mobility × corner_access の interaction 1 個。
- 対象外: weight の自動探索・fitting（禁止。自動で探し始める場合は #77 の責務）、学習済み parameter・checkpoint・Dataset の読み込み（禁止）、探索への接続（#93）、benchmark（#94）、weight の最終的な採否。

## 非学習の制約

- 設定は `build_handwritten_config()` がコードに書いた固定値だけを返す。ファイル・棋譜・学習結果を読まない。
- `handwritten_evaluator.{hpp,cpp}` は学習・Dataset・checkpoint の名前を include しない（テスト `no_learned_source` が include 行を検査する）。
- weight の表（`weight_table`）は人間が理論と局面を見て決めた初期値である。値を変えたら `evaluator_revision` を上げる。

## schema の内容

| 項目 | 値 |
| --- | --- |
| `evaluator_id` | `handwritten_v1` |
| `evaluator_revision` | 1 |
| `phase_detector` | `empties`（空きマス数） |
| feature | 14 個（識別子の昇順、版 1、有効） |
| profile | 6・8・10 の 3 個。各 profile は knot を 3 行（空き 0・面積の半分・面積） |
| interaction | `mobility-x-corner_access`（`mobility` × `corner_access`、固定 weight 0.25） |

feature の一覧と由来:

| 識別子 | 由来 |
| --- | --- |
| `mobility`・`potential_mobility`・`pass_pressure` | [mobility 評価](mobility-features.md)（#175） |
| `frontier`・`frontier_ratio`・`exposure` | [前線石・露出の評価](frontier-features.md)（#176） |
| `corner`・`corner_access`・`xc_risk`・`edge` | [隅・X/C・辺の評価器](edge-corner-evaluator.md)（#177） |
| `stable` | [安定石評価](stable-evaluator.md)（#178） |
| `region_parity`・`empty_parity`・`late_disc` | [tempo・石差の評価器](tempo-disc-evaluator.md)（#179） |

## 基本フロー

```text
build_handwritten_config()（手書きの weight 表 -> EvaluatorConfig、validate 済み）
build_handwritten_features()（adapter 14 個、識別子の昇順）
  -> Evaluator（構築時に feature の欠落・版・検出器を照合）
盤面 + side -> evaluate: 盤面サイズの profile -> 空き数の座標 -> weight の線形補間
  -> 寄与の総和（features の順 → interactions の順）-> ScoreBreakdown
evaluate_candidates: 合法手ごとに着手後の盤面を着手側の視点で評価
```

## 検査の方法

| 確かめること | テスト |
| --- | --- |
| 6・8・10 の profile、14 個の feature、検査の通過 | `config_covers_three_sizes` |
| 行形式の round-trip と hash（weight を変えると hash も変わる） | `config_text_round_trip` |
| 内訳の総和（`breakdown_total_matches` と手作業の和）、決定性 | `component_sum_and_determinism` |
| 転置・色反転（色と視点を同時に入れ替える）で score が変わらない | `symmetry_and_color_inversion` |
| 候補手ごとの内訳の件数と内容 | `candidate_breakdowns` |
| 設定にないサイズ（4）は例外 | `unsupported_size_rejected` |
| 学習関連の include が無い | `no_learned_source` |

テストは合成の局面だけを使う。局面は決定的な乱数で合法手を選んで作る。学習データ・棋譜は使わない。

## 設計判断の記録

- 既存の adapter を作り直さず、設定だけを新しく置いた。理由: 各 feature の値と既存テストを変えずに、全体の weight を 1 箇所で管理するため。
- weight は 3 点（終盤・中盤・序盤）の手書き表にした。理由: 人が見て意味を追える粒度に保ち、自動の fitting を入れる余地を作らないため。
- interaction は 1 個だけにした。理由: 交互作用は調整の自由度が大きいので、最初は手設計の 1 組に絞るため。
- 未対応のサイズは評価しない（例外）。理由: 別サイズの weight を流用して score を比べる誤りを防ぐため。

## 完了条件の状況（Issue #92）

- 実装子 Issue #174〜#180 の接続: 手書き weight schema に全 adapter を接続済み。
- 学習済み parameter を読まない: テストで確かめる（`no_learned_source`）。
- 3 盤面サイズ・決定的な静的評価・候補ごとの内訳・総和の検査・対称性と色反転: 上の検査で確かめる。
