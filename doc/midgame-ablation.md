# 中盤評価器の feature ablation と採否の判定

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 解放度理論（中盤評価器）の各 feature が、中盤の手の選択に実際に効いているかを、feature を 1 つずつ外して検証し、採否を決める仕組みを定める（Issue #105）。解放度（openness）を外した設定は、openness を使わない control を兼ねる。
- 状態: 実装済み（`src/kadoka_othello/midgame_ablation.{hpp,cpp}`、テスト `kadoka_midgame_ablation_tests`）。判定の仕組みと合成データでの検査までを対象にする。実対局による強さ測定は行わない。
- 最終確認日: 2026-12-25
- 関連文書: [中盤評価器（解放度中心の midgame evaluator）](midgame-evaluator.md)、[handcrafted feature の ablation](feature-ablation.md)、[有段者型AI の strength gate](dan-strength-gate.md)、[Phase Profile](phase-profile.md)。
- 範囲: 中盤評価器（8x8 のみ）の 19 項目の weight。判定は、与えられた局面集合と、その局面での参照手（正解）の一致だけで行う。
- 対象外: 対局の実行、League/Glicko 差、勝敗、nodes/sec、盤面サイズ 6・10（中盤評価器は 8x8 専用のため）、実際の midgame mobility corpus の読み込み、feature の最終的な weight の決定（#441 系）。

## 基本フロー

```text
中盤の局面集合（slice・盤面・手番・参照手）  ※ 合成データまたは呼び出し側が用意する
  -> baseline（既定の MidgameConfig）で局面ごとに mid_score 最大手を選び、参照手と一致したかを記録（full）
  -> feature ごとに weight を 0 にした設定で同じ選択をし、full との対を数える（ablation）
       wins   = full は正解、ablation は不正解
       losses = ablation は正解、full は不正解
  -> slice ごとの対の内訳を作る
  -> 符号検定（両側・正確）の p 値を求める
  -> per_comparison_alpha = family_alpha / feature 数（dan_gate の multiple_comparison_alpha）
  -> decide_feature_outcome で採否と根拠を決める
  -> MidgameAblationReport
```

## 判定規則（midgame_ablation.v1）

判定は上から順に行い、最初に当てはまった結論を採る。

| 順 | 条件 | verdict |
| --- | --- | --- |
| 1 | 局面数が `min_positions`（既定 200）未満 | `insufficient_evidence` |
| 2 | wins と losses が両方 0（対が無い） | `reject_no_effect` |
| 3 | 符号検定の p 値が per-comparison alpha より大きい | `reject_no_effect` |
| 4 | losses が wins より多い（外すと改善＝害） | `reject_negative` |
| 5 | 正方向の slice 数が `required_passing_slices`（既定 2）未満 | `reject_slice_dependency` |
| 6 | それ以外 | `adopt` |

- 正方向の slice は、局面数が `min_positions_per_slice`（既定 60）以上で、wins が losses より多い slice。1 つの slice だけで採用されないよう、既定で 2 つ以上を求める。
- `family_alpha`（既定 0.05）は feature 全体の誤判定の上限。19 項目を同時に比べるため、1 項目あたりは Bonferroni で割った値を使う。
- 既定の weight が 0 の feature（`disc_gain`・`disc_difference`・`frontier_normalized`・`exposure`・`flip_cost`）は、外しても選択が変わらないため `reject_no_effect` になる。観測専用の項目が採用されないことを示す。

## 採否の意味

- `adopt`: その feature は、外すと参照手の一致が有意に減り、複数の slice で正方向。既定の weight に残す根拠になる。
- `reject_*`: その feature は、この局面集合では判断を良くしていない。weight を 0 にするか、見直す根拠になる。最終的な採否は人が決める（報告の根拠として使う）。
- `insufficient_evidence`: 局面数が足りず、向きの結論を出さない。

## 合成データでの検査

テスト `src/tests/midgame_ablation_tests.cpp`（CTest 名 `kadoka_midgame_ablation_tests`）で次を検査する。学習データ・棋譜は使わず、乱数の seed から作る局面だけを使う。

- 符号検定の p 値（0 対 0 は 1、10 勝 0 敗は 2 / 2^10、3 対 1 は 0.625）。
- 判定の各分岐（局面数不足・採用・害・slice 依存・有意でない・対が無い・矛盾する入力の拒否）。
- feature の一覧が 19 件で、名前が一意で、`MidgameWeights` の各 weight を指す。
- 合成局面での runner の不変条件（slice 合計と全体の対が一致、判定が許された集合の中にある）。
- 参照手を既定の最善手にした時、full は全局面で正解、負方向の対は 0。
- 同じ入力から同じ判定と p 値が出る（決定的）。
- 空の局面集合・合法手でない参照手・不正な有意水準の拒否。

## 完了条件の状況（Issue #105）

| 完了条件 | 状況 |
| --- | --- |
| ablation で正方向 | 未確認。実局面（midgame mobility corpus）と実際の参照手が必要で、この作業では測定しない |
| midgame slice improvement | 未確認。判定規則（slice 数の条件）は実装済み。実測は後続 |
| 3 board size | 対象外の見込み。中盤評価器は 8x8 専用（6x6・10x10 は拒否）。3 サイズ化は評価器側の拡張（後続）が前提 |
| #5 接続 | 未着手。判定の結果を #5 へ渡す接続は後続 |

Gate の「same search budget」「Random/Obake baseline」「endgame 退行監視」は、この判定が探索を使わない（1 手の評価だけ）ため対象外とする。
