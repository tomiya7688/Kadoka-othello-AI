# 蒸留目標（DistillTarget）：探索・exact の結果を policy・Q・value の教師へ変換する

## 目的と状態

- 目的: 教師ラベル（TeacherLabel）の候補ごとの値（評価値・Q・regret・方策）を、学習器へ渡せる policy・Q・value の目標に変換する。探索・exact の結果を毎回捨てず、盤面 ML の教師として残す経路を作る（Issue #170）。
- 状態: 実装済み（変換・検査・JSON 書き出し・合成データによるテスト）。大規模な学習、distill なし baseline との ablation、E2E 世代更新、#5 への昇格は未対応（下の「未対応と残り」）。
- 最終確認日: 2026-12-25
- 関連文書: [teacher-label.md](teacher-label.md)（親ページ。教師の品質・候補の派生値）、[training-sample.md](training-sample.md)（1例の契約。policy と value の検査）、[multi-engine-relabeling.md](multi-engine-relabeling.md)

## 要約

`build_distill_target()` は、1つの `TeacherLabel` と `DistillRecipe`（作り方の規則）から `DistillTarget` を作る純粋関数である。盤面は使わず、盤面サイズ（6・8・10）だけを検査する。

- policy は規則の `policy_source` で決める。教師の方策（`teacher_policy`）・Q の softmax（`q_softmax`）・探索の訪問数（`visits`）・同点の最善手の一様分布（`teacher_best_uniform`）の4つ。作れない時は理由（`unavailable_reason`）を残し、確率は全て 0 にする。
- Q は候補の `q` を優先し、無ければ `value` を使う。Q は policy とは別のフィールドで持つ。
- value は、根の評価値（`best_value`）と終局の石数差（T0 のみ）を `value_scale` で [-1, 1] へ写し、`root_value_weight` で混ぜる。
- 代替手（alternative moves）は、選んだ手以外で regret が `alternative_regret_threshold` 以下の手。
- 出所（exact か、探索の完了深さ・ノード数・安定深さ数、評価元の数、評価値の標準偏差）を持つ。
- 出力の JSON は規則（`recipe_id` と各値）を含み、同じ入力と規則なら同じ文字列になる。

## 規則（DistillRecipe）

| 項目 | 既定 | 意味 |
| --- | --- | --- |
| `recipe_id` | `distill-default-v1` | 規則の識別子。空は不可 |
| `policy_source` | `q_softmax` | policy 目標の元 |
| `q_temperature` | 1.0 | softmax の温度（0 より大きいこと）。小さいほど最善手へ集中する |
| `value_scale` | 64.0 | 評価値・石数差を割る数（0 より大きいこと）。8x8 の石数 64 に合わせた既定 |
| `root_value_weight` | 1.0 | value の根の評価値の重み（0〜1）。残りは終局の石数差 |
| `alternative_regret_threshold` | 0.0 | 代替手の regret の上限（0 以上） |

## 変換の規則

1. 候補の手は重複させない（重複はエラー）。盤面サイズが 6・8・10 以外なら拒否する。
2. policy:
   - `teacher_policy`: 候補の `policy_target` を合計 1 に再正規化する。無ければ `no_policy_target`。
   - `q_softmax`: Q（無ければ value）の最大値を引いてから `exp((Q - max) / 温度)` を正規化する。Q が1つも無ければ `no_q`。
   - `visits`: 呼び出し側の訪問数を候補ごとに合算して正規化する。候補に無い手はエラー。合計 0 なら `no_visits`。
   - `teacher_best_uniform`: `teacher_best_set` のうち候補にある手へ一様に割る。無ければ `no_teacher_best`。
3. value: 根の評価値を `best_value / value_scale` で [-1, 1] へ丸める。石数差（T0）は `final_disc_difference / value_scale` で同様に写す。両方あれば `root_value_weight` で混ぜ、片方だけならその値を使う。どちらも無ければ value は空。
4. 代替手: 選んだ手（`selected_move`）以外で、regret が閾値以下の手。
5. 作った目標は `validate_distill_target()` で検査してから返す（盤内・重複なし・確率の合計 1（許容誤差 1e-6）・範囲・代替手の整合）。

## JSON の書式（1行）

`distill_target_to_json()` は `kadoka.distill_target.v1` の1行を書く。主なキーは `recipe_id`・`board_size`・`teacher_quality`・`target_source`・`exact`・`selected_move`・`policy`（source・available・unavailable_reason）・`actions`（候補ごとの row・col・policy・q・regret・teacher_best・alternative）・`alternative_moves`・`value`（root・terminal・target）・`provenance`（engine_count・value_stddev・search_depth・search_nodes・stable_depth_count・excluded_value_count）。数値は 17 桁で書く。

## 検証（テスト）

`kadoka_distill_target_tests`（`src/tests/distill_target_tests.cpp`）は合成の教師ラベルだけを使う。確かめること:

- 規則の既定値は有効で、温度・尺度・重み・閾値・識別子の不正を拒否する
- Q の softmax は既知の値（exp の正規化）と一致し、温度で集中度が変わる
- 教師の policy は合計 1 に正規化され、同点の最善手は一様になる
- 訪問数は合算・正規化され、候補外の手と合計 0 を扱う
- value は根の評価値と石数差を重みで混ぜ、石数差が無ければ根の評価値だけになる
- 代替手は選んだ手を除き、閾値以下の手だけになる
- Q は q を優先し、無ければ value を使う
- T1 の探索記録（完了深さ・ノード数・安定深さ・評価元の数）が写る
- 候補の無い T4 は policy と value が無く、出所は terminal になる
- 盤面サイズ 6・8・10 は通り、それ以外と不正な合計は拒否する
- 同じ入力の JSON は同じ文字列になる

## 未対応と残り

- 目標の JSON からの読み込み（`distill_target_from_json`）は未実装。書き出しだけを持つ。
- 探索の訪問数は呼び出し側が渡す。MCTS・PUCT 側から訪問数を自動で集める経路は未接続。
- 大規模な relabel・学習データへの適用、distill なし baseline との ablation、E2E 世代更新、#5 への昇格は、子 Issue（#372〜#375）の単位で扱う。
