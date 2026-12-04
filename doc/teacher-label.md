# Teacher Label（教師品質・派生値・昇格履歴）

## 目的と状態

- 目的: relabel 記録から、教師の品質（T0〜T4）・候補ごとの regret / policy / rank を派生し、より強い教師への昇格を履歴付きで残す。
- 状態: 実装済み（第1単位: 教師品質・派生値・昇格。第2単位: 候補 coverage の選択）。T1 の割り当て、D4 canonical family、exact holdout 評価、budget と resume、危険手の hard negative は未実装。
- 最終確認日: 2026-12-04
- 関連文書: `doc/multi-engine-relabeling.md`（親ページ）、`doc/confidence-uncertainty.md`、`doc/dataset-pool.md`

## 要約

`RelabelRecord`（`kadoka.relabel_record.v1`）は、engine 別の結果と exact 結果を保存する。この文書の `TeacherLabel`（`kadoka.teacher_label.v1`）は、その記録を教師として使う形へ派生する。

- 品質は T0〜T4 で表し、完全読みを最優先する。
- 候補ごとに、評価元の平均値・不一致（標準偏差）・regret・policy 目標・rank を持つ。
- 昇格は親より強い品質へだけ許し、版番号・親 ID・履歴を残す。T0 を下位のラベルで上書きしない。

派生の処理は AI Creator / Dataset Tooling 側に置く。Game Runtime の `think()` hot path には依存させない。

## 品質階層

| 品質 | 値 | 割り当て条件 | 状態 |
| --- | --- | --- | --- |
| T0 Exact | `T0_exact` | exact が完了し、候補がある | 実装済み |
| T1 Strong deterministic | `T1_strong_deterministic` | 完了深さ・PV・安定性が必要 | 未割り当て（結果型に深さの安定性がないため） |
| T2 Strong ensemble | `T2_strong_ensemble` | 合法なエンジン結果が2件以上 | 実装済み |
| T3 Single engine | `T3_single_engine` | 合法なエンジン結果が1件 | 実装済み |
| T4 Outcome only | `T4_outcome_only` | 合法なエンジン結果が0件 | 実装済み（候補なし） |

小さい値ほど強い教師である。`TeacherQuality` の順序で昇格可否を判定する。

## 派生ルール

1. exact が完了していれば、exact の候補だけを使う（T0）。exact が未完了なら、エンジン結果へ戻る。
2. エンジン結果は `selected_move_legal` が真のものだけを数える。不正な提案は票にも候補にもしない。
3. 評価値は、最初に見つかった有限の評価値の「意味・視点・尺度」に合うものだけを採用する。合わないもの・NaN は捨て、`excluded_value_count` に数える。
4. 手ごとに評価元の平均を取る。`engine_count` は評価元の数、`value_stddev` は2件以上のときの母集団標準偏差とする。
5. 最善値と同点の手を `teacher_best_set` に全部残す。`selected_move` は、exact の最善手が含まれればそれ、無ければ先頭とする。
6. `regret = 最善値 - value`、`rank` は値の降順（同値は同順位、1始まり）とする。
7. `policy_target` は、評価元の平均方策を候補の中で合計1に正規化する。方策が無い、または合計が0なら作らない。

## 候補 coverage（評価する手の選択）

`select_candidate_coverage()`（`kadoka.candidate_coverage.v1`）は、1局面で評価する手を決める純粋関数である。盤面を持たず、合法手・棋譜の着手・点数・budget・seed だけで決まる。RelabelRecord の形式は変えない。

### 決定

| 条件 | モード | 決定理由 | 選ぶ手 |
| --- | --- | --- | --- |
| 合法手が0 | `none` | `no_legal_move` | 無し |
| 合法手 ≤ `max_candidates` | `full` | `within_budget` | 全合法手（理由 `full`） |
| 合法手 > `max_candidates` | `partial` | `budget_limited` | 下記の順で選ぶ |

### 部分選択の順序（partial）

1. 棋譜の着手（合法な時だけ）を理由 `played` で入れる。
2. 負例の枠 `negative_quota` を先に確保する。目標は `合法手数 × negative_ratio_percent / 100` を切り上げた数で、残りの上限と合法手の残りを超えない。
3. 方策の点数がある手から、点数の高い順（同点は位置の昇順）に `policy_top_k` 手を理由 `policy_top` で入れる。
4. 並び順の点数（無ければ位置の昇順）の上位を理由 `top_k` で入れる。点数の無い手は後ろに回る。
5. 残りの手（上位以外）から、負例の枠の数だけを理由 `negative` で選ぶ。

負例は `SeedContext`（`purpose=sampling`、`component_id=candidate_coverage`、`game_id`・`ply`・`root_seed`）から作る乱数で選ぶ。乱数は `mt19937_64` の出力を剰余で使う部分 Fisher-Yates とし、標準ライブラリの分布実装に依存させない。同じ入力と `root_seed` なら同じ結果になる。

負例の枠を上位より先に確保するのは、上位だけで候補が埋まり「上位以外を一定割合で評価する」規則が崩れるのを防ぐためである。部分選択では、1手の理由は原則として最初に選ばれた1つになる（`full` と `played` の併記だけは例外）。

### 入力の不正

- 合法手に重複がある、`max_candidates` が 0、`negative_ratio_percent` が 100 を超える、点数が有限でない、方策が負。いずれも `std::invalid_argument`。
- 合法手でない手の点数は無視し、`ignored_score_count` に数える。棋譜の着手が合法手でなければ候補に入れず、`played_included` を false にする。

### 出力

- `candidates`: 選ばれた手を位置の昇順（`move_position_ascending:v1`）で並べ、`reasons`（`full`・`top_k`・`played`・`policy_top`・`negative`）を持つ。
- `decision`: `mode`・`decision_reason`・`branching`・使った budget・`negative_quota`・`played_included`・`ignored_score_count`・`seed_context`・`candidate_order`。

既定の budget は `max_candidates` 12、`top_k` 6、`policy_top_k` 2、`negative_ratio_percent` 20 である。

## 昇格

`upgrade_teacher_label(parent, stronger, label_id)` の規則:

- 昇格先の品質は親より強いこと。同格や下位は `std::invalid_argument`。
- 昇格先は親と同じ `game_id`・`ply`・`board_size` であること。
- `label_version` は親より1増える。`parent_label_id` は親の ID を指す。
- `history` は親の要約（版・ID・品質・exact・手）を古い順に追加する。

過去のラベルの全内容は、親ラベルの artifact（`label_id` で参照）に残す。履歴には要約だけを置く。

## JSON

`teacher_label_to_json()` は1行の `kadoka.teacher_label.v1` を返す。主なフィールドは次の通り。

- `format`, `label_id`, `label_version`, `parent_label_id`
- `game_id`, `ply`, `board_size`
- `teacher_quality`, `exact`, `selected_move`, `teacher_best_set`
- `best_value`（意味・視点・確からしさ・尺度を含む）, `final_disc_difference`
- `excluded_value_count`
- `candidates`（`move`, `engine_count`, `value`, `value_stddev`, `q`, `regret`, `policy_target`, `rank`）
- `history`

値が無い項目は `null` にする。NaN や無限大は書かない。

## 未実装（残件）

- T1 の割り当て（完了深さ・PV・安定性を `RelabelEngineResult` から取り出す設計が必要）。
- D4 canonical family（同一 family を train と validation へ跨がせない規則）。
- exact holdout による teacher 精度評価（best move match・regret MAE 等）。
- budget・checkpoint・resume（同じ work item を二重計上しない）。
- 危険そうな手の hard negative（危険判定の基準が未定義のため）。
- coverage の結果を relabel runner（`RelabelBudget::candidate_mode`）へ接続すること。本単位は選択の純粋関数だけを作った。
- 派生ラベルの保存先（Dataset Pool への書き出し）。

## 関連コード

- `src/kadoka_othello/teacher_label.hpp` / `src/teacher_label.cpp`
- `src/tests/teacher_label_tests.cpp`（`kadoka_teacher_label_tests`）
- `src/kadoka_othello/candidate_coverage.hpp` / `src/kadoka_othello/candidate_coverage.cpp`
- `src/tests/candidate_coverage_tests.cpp`（`kadoka_candidate_coverage_tests`）
- 入力: `src/kadoka_othello/relabel.hpp` の `RelabelRecord`
