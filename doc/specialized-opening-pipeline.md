# 特定定石 AI の relabel・提案・学習・bundle（パイプライン）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 特定定石 AI（#15）の book を、frontier 局面の relabel から提案・学習・bundle・昇格までつなぐ設計と実装の範囲を定める（Issue #286〜#290）。
- 状態: relabel の候補スコア bundle（#286）、Book 提案の適格性・衝突・差分（#287）、fallback 学習の Recipe・分割・metadata（#288）を実装済み。bundle の manifest と atomic 切替・rollback（#289）、段階実行の orchestration（#290）も実装済み。fallback model の実学習（学習器の本体と GPU 実行）は本リポジトリに学習器が無いため未実装。数時間規模の relabel と学習は、この作業では実施しない。
- 最終確認日: 2026-12-06
- 関連文書: [特定定石 book の schema と lookup](custom-opening-book.md)（#284・#285）、[Multi-engine relabeling](multi-engine-relabeling.md)、[Teacher label](teacher-label.md)、[防御型 regression gate](defensive-regression-gate.md)。
- 範囲: frontier 局面の複数 engine 評価を bundle にまとめる、Book の提案を作る、提案を Champion から分けて扱う。
- 対象外: 外部データ（人間の定石・実戦データ）の利用、Champion の変更、数時間規模の計算。

## #286: 候補スコア bundle（relabel の結果）

実装は `src/kadoka_othello/candidate_score_bundle.{hpp,cpp}`。テストは `kadoka_candidate_score_bundle_tests`。

- engine の結果は、手ごとの値（AI 手番視点）と provenance（`engine_id`・`engine_version`・`search_config`・`seed`・`sampler_seed`）を持つ。provenance が欠けた結果は拒否する。
- 生の値は平均しない。engine ごとに値の大きい順に順位を付け、各手の regret（最善値 - 値、0 以上）を作り、手ごとに regret の最大・中央値・90 パーセンタイルと評価した engine の数を持つ。
- 使える engine（失敗が無く値がある engine）の最善手の多数決を `consensus_move` にし、`agreement`（一致した割合）と `disagreement`（1 - agreement）を作る。同点は位置が小さい方。
- exact endgame の結果は `exact_result` に別に入れ、推定の regret には混ぜない。
- 完成度は `complete`（全 engine が全合法手を評価）、`partial`（一部の engine または手が欠ける）、`unresolved`（使える engine が 0）の 3 段階。理由は `unresolved_reasons`（`engine_failed:<id>`・`missing_moves:<id>`・`no_values:<id>`・`no_complete_engine`）に残す。
- `run_relabel_batch()` は局面キーの昇順に処理する（入力の順序に依らない）。engine が例外を投げた時と、不正な値（非合法手・非有限・重複）を返した時は、その engine の失敗として記録し、bundle を壊さない。
- `candidate_score_bundle_to_json()` は `kadoka.candidate_score_bundle.v1` の JSON を作る。

engine の実行（Edax・内蔵の評価器など）と、局面の抽出は呼び出し側が `NamedEngine` として渡す。本モジュールは評価器の中身を知らない。

## #287: Book 提案（Champion とは別の artifact）

実装は `src/kadoka_othello/book_proposal.{hpp,cpp}`。テストは `kadoka_book_proposal_tests`。

- `make_proposal()` は bundle から `BookProposal` を 1 件作る。Champion は読み取り専用で、変更しない。
- 提案の種類は `add`（Champion に無い局面）・`supersede`（別の手の entry がある局面）・`retire`（予約。現在は作らない）。
- 適格性は `eligible`・`hold`・`reject`。`eligible` は理由が 1 つも無い時だけ。
  - `reject`: seed の entry と衝突（`seed_locked_conflict`）、bundle が unresolved（`bundle_unresolved`）。
  - `hold`: `no_consensus`・`unchanged`・`supersede_flow_pending`（#483 の手続きまで採用しない）・`partial_over_limit`・`unevaluated`・`regret_over_limit`・`low_agreement`・`disagreement_over_limit`・`worst_reply_risk`（#480 の監査）・`stale_base`（bundle の版が Champion の checksum と違う）。
- `ProposalProfile` の閾値は既定で厳しめに置く（`min_agreement` 0.8・`max_regret` 0.5・`max_disagreement` 0.25・`max_unresolved_reasons` 1）。頻出局面だからといって緩めない。
- `resolve_conflicts()` は勝者を選ばない。同じ局面で手が割れる提案は全て `conflicting_proposals` で hold にする。同じ局面・同じ手の重複は 1 件にする。局面の中で base の版が違う提案は `stale_base` で hold にする。
- `diff_against_champion()` は eligible な提案だけで差分（added・changed・retired・untouched）を作る。`proposal_diff_to_json()` で `kadoka.book_proposal.v1` の JSON にする。

## 完了条件への対応（#286・#287）

- #286 batch run: `run_relabel_batch`（テストあり）。
- #286 engine provenance: 必須項目の検査と bundle への保存。
- #286 partial label status: `complete`・`partial`・`unresolved` と理由。
- #286 artifact: `candidate_score_bundle_to_json`。永続化（保存先・書き出し）は #290 の orchestration で扱う。未実装。
- #286 exact の分離: `exact_result` に別保存（テストあり）。
- #287 no automatic Champion mutation: `make_proposal` は Champion を const で受け取り、変更手段が無い。
- #287 seed protected: `seed_locked_conflict` で reject。
- #287 conflict diagnostics: `conflicting_proposals`・`stale_base`・`supersede_flow_pending` の理由。
- #287 proposal artifact: `BookProposal` と差分の JSON。永続化は #290 の範囲。

## #288: fallback 学習の Recipe と分割（学習器本体は未実装）

実装は `src/kadoka_othello/fallback_recipe.{hpp,cpp}`。テストは `kadoka_fallback_recipe_tests`。

- route は model の入力に入れない。`validate_model_input_spec()` は入力の名前に route・history・game_id・move_history が含まれれば拒否する。route は分割と評価の slice にだけ使う。
- 学習グループは `frontier_distance_0`・`post_exit`・`high_frequency_frontier`・`hard_case`・`newly_promoted_neighborhood`・`global_anchor` の 6 種類。
- 分割は `frontier_group_id` 単位で行う。first-exit 局面とその子孫は同じグループとして同じ側に入る（leakage の防止）。割り当ては `split_seed` 付きの決定的な hash で、入力の順序に依らない。
- holdout route のサンプルは、そのグループごと `route_holdout` に入れ、train と validation には入れない。
- train に占める `global_anchor` の割合（重み付き）が `global_anchor_min_ratio` に届かなければ例外にする。0 固定にしない。
- model metadata は Recipe の内容を固定の順序の文字列にした sha256（`training_config_hash`）と、`book_checksum`・`recipe_id`・`recipe_version`・dataset・code_version・seed を持つ。`is_compatible_with_book()` は book の checksum と一致する時だけ対応すると判定する（#289 の bundle でも使う）。
- `report_run_delta()` は frontier の改善量と global の変化量を同じ報告にし、global の退行が上限を超えたら印を付ける。

未実装: 学習器の本体（value・policy・ranking の目的関数、checkpoint、GPU 実行）と、off-book 性能の実測。学習は本リポジトリに学習基盤が無く、数時間規模の計算になるため、この作業では実施しない。

