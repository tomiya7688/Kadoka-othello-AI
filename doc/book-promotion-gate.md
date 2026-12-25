# 特定定石 Book の Candidate → Champion 昇格 gate

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 解析で得た Book 候補を、固定の比較とholdout frontier の検査を通った変更だけ Champion へ昇格させる（Issue #70。親 Issue #15）。Book が長くなることではなく、強い固定応答だけが増えたことを確かめる。
- 状態: Book 昇格 gate の判定規則・判定・JSON 報告・#41 の reasons への変換を実装済み（`kadoka_book_promotion_gate_tests`）。実対局の集計と Book の実切替は呼び出し側（runner）の仕事で、本 gate は集計済みの証拠だけを受け取る。
- 最終確認日: 2026-12-25
- 関連文書: [Champion / Candidate と昇格判定（#5・#41・#216）](ai-league.md)、[特定定石 AI の relabel・提案・学習・bundle](specialized-opening-pipeline.md)（#286〜#290）、[特定定石 book の schema と lookup](custom-opening-book.md)（#64 の版の固定）、[防御型AI の regression gate](defensive-regression-gate.md)（同じ判定の形）。
- 範囲: Champion Book と Candidate Book の比較、route 別の成績、非命中の後（fallback が打つ対局）の成績、holdout frontier の paired A/B、global fallback benchmark、latency を入力に、昇格の可否と理由を返す純粋関数。
- 対象外: 実対局の実行、frontier の抽出、Book と fallback model の実切替（#289 の `promote_champion`）、学習。合成データだけでテストし、学習データは使わない。

## 比較単位

- Champion 側: Champion Book と Champion fallback model。
- Candidate 側: Candidate Book と、Candidate fallback model（Book だけを変えた時は Champion と同じ model id）。
- Book と model を同時に変えた世代も、両者の版（checksum と fallback id）を別々に記録する。どちらが改善・悪化の原因かを追えるようにするため。

## 判定の入力（`BookEvidence`）

| フィールド | 意味 |
|---|---|
| `pinned_*_checksum` / `loaded_*_checksum` | 比較の前に固定した Book の `content_checksum` と、評価で実際に読んだ値 |
| `*_fallback_id` | fallback model の識別子 |
| `champion_routes` / `candidate_routes` | route 名から `RouteStats` への対応（得点率・Book coverage・Book 内平均手数・first-offbook 率・非命中の後の対局数と得点率・大悪手率・平均石差） |
| `frontier_holdout` | holdout frontier 上の候補対 Champion の paired A/B（`MatchStat`） |
| `training_positions` / `holdout_positions` | 学習・調整に使った局面キーと、holdout frontier の局面キー |
| `global_benchmark` | global fallback benchmark の候補対 Champion |
| `p95_think_us` | 候補の p95 思考時間（未計測は空） |

## 判定規則（`BookGateProfile`）

既定の必須 route は **牛定石・飛び出し牛・野うさぎ・先行対牛**。閾値は profile に持ち、`validate_book_gate_profile` で有限値・範囲を検査する。

| 条件 | 判定 | 理由コード |
|---|---|---|
| version 固定 | 固定 checksum と読んだ checksum が一致し、空でない（Champion・Candidate の両方） | `version_unpinned` |
| fallback の記録 | 両側の fallback id が空でない | `fallback_unrecorded` |
| holdout の隔離 | holdout の局面が学習の局面と交わらない | `holdout_leaked` |
| route の揃い | 必須 route が両側にあり、対局数が `min_route_games` 以上 | `insufficient_evidence` |
| route の得点率 | 候補の得点率が Champion から `max_route_score_drop` 以上下がらない（route ごと） | `route_regressed` |
| 非命中の後の得点率 | 非命中の後の対局が `min_offbook_games` 以上あり、得点率が `max_offbook_score_drop` 以上下がらない（route ごと） | `offbook_regressed`・`insufficient_evidence` |
| route の大悪手率 | 大悪手率が `max_blunder_increase` より増えない（route ごと。既定 0） | `route_blunder_increased` |
| coverage のみの増加 | Book coverage が増え、holdout frontier の得点率が 0.5 を下回る時は不合格 | `coverage_without_score_gain` |
| holdout frontier の改善 | 対局数が `min_holdout_games` 以上あり、得点率が `0.5 + min_frontier_gain` 以上 | `frontier_not_improved`・`insufficient_evidence` |
| global の非劣性 | global benchmark の得点率が `0.5 - global_margin` 以上 | `global_regressed` |
| latency | p95 思考時間が `max_p95_think_us` 以下。上限の設定が無い・未計測は不合格 | `latency_over_budget`・`latency_unmeasured` |

## 設計上の決定

- **全体平均では route の劣化を隠さない。** route ごとの条件が 1 件でも失敗すれば昇格させない（重大な branch 退行は reject）。
- **coverage 増加だけでは昇格させない。** Book coverage が増えても、holdout frontier で勝率が上がらなければ reject する。
- **非命中の扱い。** Book に命中しない局面は fallback model が打つ。非命中の後の対局を別に数え、その得点率の退行を見る。件数が足りなければ判断せず insufficient_evidence にする。
- **holdout は学習と分ける。** 学習・調整の局面と交わる holdout は使わない。
- **安全側の既定値。** 閾値の既定値は初期値で、実測後に見直す時は `version` を上げる。上限の無い latency は通さない。
- **昇格理由と棄却理由を残す。** 報告の `failed` と `checks` を JSON（`kadoka.book_promotion_gate.v1`）に書く。`to_promotion_reasons` は #41 の `PromotionDecision.reasons` へ入れる文字列（`book_gate:<理由>`）を返す。

## 機械可読な理由

`failed` には、不合格の条件の理由コード（重複は除く）を入れる。コードは `version_unpinned`・`fallback_unrecorded`・`holdout_leaked`・`insufficient_evidence`・`route_regressed`・`offbook_regressed`・`route_blunder_increased`・`coverage_without_score_gain`・`frontier_not_improved`・`global_regressed`・`latency_over_budget`・`latency_unmeasured` の 12 種類。

## #5 の Promotion 基盤への接続

- gate の `promotable` は、#41 の `apply_decision` に渡す `PromotionDecision.promoted` の入力になる。`apply_decision` は渡された `promoted` を信じず、現在の Profile で再判定するため、gate の結果だけで昇格は起きない。
- 昇格の reasons には `to_promotion_reasons(report)` の結果を入れる。
- Book の実切替（Champion pointer の変更）は #289 の `promote_champion` が行い、本 gate は切り替えを行わない。

## 完了条件への対応（#70）

- Candidate Book を Champion と比較できる: `BookEvidence` の `pinned_*` と `champion_routes`・`candidate_routes` の対応（テスト: `test_passing_evidence_is_promotable`）。
- route 別の回帰を検出できる: route ごとの得点率・非命中の後の得点率・大悪手率（テスト: `test_route_regression_is_not_hidden_by_average`・`test_offbook_score_regression_is_rejected`・`test_route_blunder_increase_is_rejected`）。
- holdout frontier で改善を確認できる: paired A/B の得点率が `0.5 + min_frontier_gain` 以上（テスト: `test_frontier_must_improve`）。
- coverage 増加だけで勝率が下がった candidate を reject できる（テスト: `test_coverage_gain_without_score_gain_is_rejected`）。
- 昇格・棄却の理由が machine-readable に残る: `book_gate_report_to_json` と `to_promotion_reasons`（テスト: `test_json_and_reasons_are_machine_readable`）。
- #5 の共通 Promotion 基盤へ接続可能な I/F にする: `PromotionDecision.reasons` へ入れる文字列への変換（上の「接続」の節）。

## テスト

`kadoka_book_promotion_gate_tests` は合成の証拠だけを使う。実対局・学習データ・実際の定石データは使わない。合格例、version・fallback・holdout の隔離、route の退行・非命中の退行・大悪手の増加、coverage のみの増加、frontier の不足、対局数不足、必須 route の欠落、global の退行、latency（超過・未計測・上限未設定）、不正な profile と対戦成績の検査、JSON と理由の変換を確かめる。

## 未実装

- 実対局の集計（route 別の成績・非命中の後の成績・holdout frontier の抽出）。runner が `BookEvidence` を組み立てる。
- Book と fallback model の実切替と、昇格の保存先への書き込み（#289・#290 の runner）。
