# 特定定石 AI の relabel・提案・学習・bundle（パイプライン）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 特定定石 AI（#15）の book を、frontier 局面の relabel から提案・学習・bundle・昇格までつなぐ設計と実装の範囲を定める（Issue #286〜#290）。
- 状態: relabel の候補スコア bundle（#286）、Book 提案の適格性・衝突・差分（#287）、fallback 学習の Recipe・分割・metadata（#288）を実装済み。bundle の manifest と atomic 切替・rollback（#289）、段階実行の orchestration（#290）も実装済み。 1 周の流れ（Issue #71）として、前段の中身を次段へ渡す collect→aggregate→mine→relabel→audit→propose→train→build_bundle→gate→promote を合成データで通せるようにした。fallback model の実学習（学習器の本体と GPU 実行）は本リポジトリに学習器が無いため未実装。数時間規模の relabel と学習は、この作業では実施しない。
- 最終確認日: 2026-12-25
- 関連文書: [特定定石 book の schema と lookup](custom-opening-book.md)（#284・#285）、[Multi-engine relabeling](multi-engine-relabeling.md)、[Teacher label](teacher-label.md)、[防御型 regression gate](defensive-regression-gate.md)。
- 範囲: frontier 局面の複数 engine 評価を bundle にまとめる、Book の提案を作る、提案を Champion から分けて扱う。
- #68 の範囲: frontier 局面の再評価（bundle）から固定応答候補（accept・hold・reject）を作り、accept の候補だけから差分 Book の材料を作る（`fixed_response_candidate`）。外部 engine は使わず、合成の評価で検証する。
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

## #68: frontier 局面の固定応答候補と差分 Book

実装は `src/kadoka_othello/fixed_response_candidate.{hpp,cpp}`。テストは `kadoka_fixed_response_candidate_tests`（合成の評価だけで動く）。既存部品（#286 の bundle、#287 の提案、#284 の runtime book）を再利用し、この部品は「bundle から Book の候補 entry を作る経路」だけを足す。

- 入口は `build_fixed_response_candidate(bundle, source, policy)`。`source` は route・候補の版・由来の dataset と game の識別子・正準形の局面を持つ。局面キーと正準形の局面が一致しなければ例外にする。
- exact の完全読み（`complete` かつ `exact`）があれば、その最善手（同点は位置が小さい方）を提案手にする。`confidence` は 1、`regret_margin` は exact の 1 位と 2 位の値の差。exact を推定の多数決より優先する。
- exact が無ければ bundle の consensus を提案手にする。判定の規則は次の通り。
  - `unresolved` は reject（`bundle_unresolved`）。`partial` は `allow_partial` が偽なら hold（`partial_bundle`）。
  - consensus が無ければ hold（`no_consensus`）。consensus が合法手の一覧に無ければ reject（`illegal_move`）。
  - `agreement` が下限未満なら hold（`low_confidence`）。`disagreement` が上限超なら hold（`high_disagreement`）。engine 間の食い違いは多数決で消さず、閾値で判定する。
  - 提案手の engine ごとの最大 regret が上限超なら hold（`regret_over_limit`）。
  - 2 位の手（regret の中央値が最小の他の手）との差が下限未満なら hold（`small_regret_margin`）。2 位が無い時は判定しない。
- 既定の閾値（`CandidatePolicy`）は暫定。`min_confidence` 0.8・`max_disagreement` 0.25・`max_regret` 0.5・`min_regret_margin` 0.05・`allow_partial` 偽。
- `score` は順位ベースの値（評価した engine ごとの 1 / 順位 の平均）。生の評価値の平均は使わない。
- `build_diff_book_plan(candidates, champion, parent_book_version, generation)` は accept の候補だけから差分 Book の entry を作る。
  - Champion に同じ局面で別の手の entry があれば上書きせず `conflicts` に入れる。同じ手なら変更なし。
  - 同じ局面で accept 候補の手が割れたら、勝者を選ばず `skipped` に入れる。
  - entry の origin は `promoted`、trust は exact なら `exact`、それ以外は `searched`。作った entry は `compile_runtime_book` で合法性と局面キーの重複を検査する。
- `fixed_response_candidate_to_json()` は `kadoka.fixed_response_candidate.v1` の JSON を作る（キーの順序は固定。同じ入力なら同じ文字列）。
- 候補は Champion を変えない。昇格は #70 の gate と #289 の atomic promotion の範囲。

完了条件への対応（#68）:
- frontier 局面から固定応答候補を作る: `build_fixed_response_candidate`（テストあり）。
- 候補生成は再現可能: 同じ入力で JSON が一致することをテストで確かめる。
- 評価差を単純多数決で消さない: 一致の割合と不一致の閾値で判定する（2 engine の 1 対 1 は hold）。
- confidence 不足時は reject・保留: `hold`（`low_confidence` ほか）と `reject`（`bundle_unresolved`・`illegal_move`）。
- 候補が合法手であることの検証: consensus・exact の手を bundle の合法手と照合し、差分 Book の作成時は `compile_runtime_book` で再検査する。
- 既存 Book entry を無条件に上書きしない: `conflicts` に入れて差分から外す。
- candidate artifact から差分 Book を作れる: `build_diff_book_plan` の entry を `compile_runtime_book` に渡して runtime book にする（テストあり）。

未了: 実データの frontier 局面の抽出と engine の実行（外部 engine は使わない方針のため対象外）、候補の永続化（#290 の orchestration の範囲）。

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

## #289: Book と fallback の bundle manifest と atomic 切替

実装は `src/kadoka_othello/opening_bundle.{hpp,cpp}`。テストは `kadoka_opening_bundle_tests`。

- 配布単位は `SpecializedOpeningBundle`（manifest）。Book と fallback model の checksum、`fallback_book_checksum`、seed の checksum、互換性方針（初期は `exact_book_checksum` のみ）を持つ。
- 公開（`publish_bundle()`）は staging に書き、読み直しの検査（checksum・互換性）に通ったものだけ `bundles/<id>@<version>` へ rename する。同じ `id@version` は再公開できない（不変）。検査に失敗した時は何も残さない（partial update の禁止）。
- Champion は `champion.json`（pointer）だけで決まる。`promote_champion()` は bundle を検査してから、履歴（`history.json`）と pointer を一時ファイル経由の rename で切り替える。Book と model を個別に上書きしない。
- `load_champion()` は pointer の bundle を検査し、manifest の fingerprint が pointer と一致することを確かめる。欠落・改ざん・非互換は拒否し、別の model へは fallback しない。
- `rollback_champion()` は履歴の直前の pointer を検査してから戻す。

完了条件への対応: incompatible pair reject（`fallback_book_checksum` の不一致を公開時に拒否）、atomic bundle（pointer の切替だけで champion が変わる）、rollback（履歴から戻す）、package load（`load_bundle_dir` が manifest・両 asset・checksum を読んで検査する）。

## #290: collect→mine→relabel→propose→train→gate の orchestration

実装は `src/kadoka_othello/opening_generation.{hpp,cpp}`。テストは `kadoka_opening_generation_tests`。

- 段階の順序は collect → aggregate → mine → relabel → worst_reply_audit → propose → train（任意）→ build_bundle → benchmark → gate → promote（任意）。promote は最後でなければ拒否する。
- 段階の識別子は `stage_id = sha256(段階の種類 | 入力の checksum | 設定の hash | コードの版)`。同じ stage_id の成功済みの出力があれば再実行せず再利用する（二重登録・二重 proposal の防止）。
- 状態は pending・running・succeeded・failed・blocked・skipped。前段が failed なら以降は blocked（`upstream_failed`）。途中で落ちた世代は、同じ store で再実行すると成功済みの段階を飛ばして続きから進む。
- promote は直前の gate が promotable の時だけ実行する。gate が無ければ `gate_missing`、不合格なら `gate_rejected`（decision は rejected）。dry-run は promote を skipped にし、最後まで計画を評価する。
- build_bundle の seed が設定の seed と違えば `seed_route_changed` で失敗し、昇格しない。
- mine が frontier を 0 件と数えても audit は実行する。その時の coverage は `unverified` とし、「データが無い＝完全」とは判定しない。
- champion の pointer を変えるのは promote の executor だけ（#289 の `promote_champion`）。どの段階で失敗しても pointer は変わらない。
- `generation_run_to_json()` は `kadoka.generation_manifest.v1` の JSON を作る（世代 ID・decision・champion_changed・frontier 数・coverage・段階の記録）。

完了条件への対応: one E2E generation（全段階を通すテスト）、interrupted resume（途中失敗後の再実行で成功済みを再利用）、rejected candidate path（gate 不合格で昇格しない）、seed route remains fixed（seed の不一致を失敗にする）。

未実装: 各段階の実処理（collect の対局収集、relabel の engine 実行、学習、benchmark）は呼び出し側が `StagePlan` として渡す。本モジュールは段階の順序・識別子・再開・昇格の条件だけを持つ。generation manifest のファイルへの保存と、#70 の gate との接続は実際の runner で行う。Book の昇格 gate の判定規則は [Book の昇格 gate](book-promotion-gate.md)（#70）を参照。


## #71: 1 周の実行（collect → mine → relabel → train → promote）

実装は `src/kadoka_othello/opening_cycle.{hpp,cpp}`。テストは `kadoka_opening_cycle_tests`。#290 の `run_generation` を使い、段階の順序・識別子・再開・昇格の条件はそのまま再利用する。

- 1 回の呼び出し（`run_opening_cycle`）が 1 周を実行する。入力は観測の一覧（`Observation`）、開始時の正式版（`ChampionBook`）、設定（`CycleOptions`）。
- 段階の中身は `CyclePayload` として、成果物の checksum を鍵に `CyclePayloadStore` へ保存する。次の段階は前段の checksum から中身を読むので、段階の結果が次の段階へ渡る。
- 同じ `ArtifactStore` と `CyclePayloadStore` を渡して再実行すると、成功済みの段階は中身を読むだけにし、engine を呼び直さない。途中で落ちた周は正式版を変えない。
- 段階の内容:
  - collect: off-book の観測だけを残す。合法手の無い観測は除く。
  - aggregate: 局面キーごとに頻度を合計し、不確かさは最大、route を連結する。
  - mine: 頻度と不確かさの積で順位を付け、`min_frequency` 以上を `max_frontier`（budget）の件数まで選ぶ。
  - relabel: `run_relabel_batch`（#286）で engine に評価させる。
  - worst_reply_audit: 危険フラグを frontier の局面に対応させる。監査の結果が無い局面は危険扱い（安全側）。
  - propose: `make_proposal`（#287）と `resolve_conflicts` で提案を作る。
  - train: 呼び出し側の `TrainFunction` で fallback model を作る。学習関数が無ければ train が failed になる。
  - build_bundle: seed の checksum を確かめる（#290 の `seed_route_changed`）。
  - gate: eligible が 1 件以上、holdout の改善が `min_holdout_gain` 以上、global の退行が `max_global_regression` 以下の時だけ合格。
  - promote（任意）: gate が合格の時だけ、eligible の提案を次の正式版にする。世代は 1 つ進む。
- coverage は frontier のうち正式版に entry がある割合を、周の前後で比べる。
- 報告は `kadoka.opening_cycle_report.v1` の JSON（`opening_cycle_report_to_json`）。book_version の前後・frontier 件数・coverage の前後・提案の件数・model の holdout 精度と global の退行・gate の理由・段階の記録を含む。

合成データのテスト（`opening_cycle_tests.cpp`）:

- 1 周の E2E: frontier の 2 局面が eligible になり、正式版が 1 段だけ広がる（世代 0 → 1、coverage 0 → 1）。
- gate 不合格（global の退行が上限超え）と監査の欠落（未監査は hold）では、正式版は変わらない。
- 学習関数が無い時は failed になり、promote は実行されない。
- 途中失敗からの再開: 成功済みの段階（mine・relabel・propose）は再利用され、engine は呼び直されない。
- 完了済みの周の再実行: 二重登録せず、同じ正式版を返す。
- dry-run は promote を飛ばす。全 engine が失敗した局面（unresolved）は reject され、正式版へ入らない。

未実装（この作業の範囲外）:

- 学習器の本体（fallback model の学習・GPU 実行）と、実際の holdout・global の benchmark。`TrainFunction` を呼び出し側が渡す形にしてあり、合成の学習関数だけで検証している。
- 対局の収集（collect の実データ）と、実 engine での relabel。実対局データは使わず、リポジトリにも入れない。
- route 別の coverage（全体の coverage だけを出す）と、1 周の manifest ファイルの読み込み（現在は関数の引数で 1 周を指定する）。
- 「実対局データを追加するだけで次の改善対象が自動抽出される」は、collect の入力に観測を渡せば mine までの経路が動くところまでを満たす。実データの取り込み口は後続。
