# 責任の割り当て（blame assignment）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 目的と状態

- 目的: 崩壊（大きな評価の悪化）が起きた時、直前の手だけでなく、崩壊の原因になった前段の手へ責任を割り当てる（Issue #119）。
- 状態: 合成の軌跡から、blame horizon 別の責任ラベル・根拠（basis）・出所・信頼度を作る純粋関数を実装済み（`kadoka_blame_assignment_tests`）。実対局の軌跡の抽出、探索による反実仮想の計算、学習への接続は未実装（子 Issue #277 で扱う）。
- 最終確認日: 2026-12-24
- 関連文書: [防御型ラベル](defensive-label.md)（閾値・信頼度の基準値・出所を再利用）、[Teacher Label](teacher-label.md)（教師の品質 T0〜T4）、[Confidence / Uncertainty](confidence-uncertainty.md)。
- 範囲: 1つの軌跡（ルート局面からの手の列）を入力とする。盤面は使わず、評価値・代替手の評価・品質だけで判断する。

## 要約

- 崩壊の手: ルートの評価から collapse の閾値（防御型ラベルの既定値）以上下がった最初の手。崩壊が無い軌跡からは行を作らない。
- 原因候補: 崩壊の手までの手。手数 `j` の手の punishment depth は `c - j + 1`（崩壊の手は 1）。
- blame horizon `h`（1〜`kBlameHorizonMax` = 4）: 「この手から h 手以内に崩壊が起きるか」の枠。depth `d` の手は `h >= d` の枠にだけ行を持つ。
- 責任の目標: `blame = severity ÷ d`。severity は regret ÷ collapse の閾値を 1 で頭打ちにした値。深い（前段の）手ほど責任が小さくなる。
- 根拠と信頼度: 代替手の評価が無ければ差分の近似（`delta_proxy`）、あれば反実仮想（`counterfactual`）、完全読みの ground truth なら `exact`。信頼度は品質の基準値（T0〜T3）で、差分の近似は係数 0.5 を掛ける。

## 入力

`BlameTrajectory` は次の項目を持つ。

| 項目 | 内容 |
|---|---|
| `trajectory_id` | 軌跡の ID（ラベルに残す） |
| `board_size` | 6・8・10 のみ |
| `quality` | 評価の教師の品質。T4 は不可 |
| `exact` | 完全読みなら真。真は T0 の時だけ |
| `root_eval` | ルート局面の評価（有限値） |
| `plies[]` | 手数 0 から連続。各手に座標（盤内）、着手後の評価（有限値）、任意で代替手の評価（有限値） |

評価はすべてルート局面の手番側の視点で、大きいほどルートの手番側に有利とする。

## 計算

1. 検査（`validate_blame_trajectory`）: 盤面サイズ・品質と exact の対応・手数の連続・座標・有限性を確かめる。違反は `invalid_argument`。
2. 崩壊（`find_collapse_ply`）: `root_eval - eval_after[i] >= collapse` になる最初の `i` を `c` とする。
3. regret（負は 0）:
   - 代替手の評価がある手: `best_alternative_eval - eval_after`（反実仮想）
   - 無い手: 前の手の後の評価（ルートなら `root_eval`）- `eval_after`（差分の近似）
4. severity = `min(1, regret / collapse)`。
5. 手数 `j <= c` で `d = c - j + 1 <= kBlameHorizonMax` の手について、`h` を `d` から `kBlameHorizonMax` まで行を作る。`blame = severity / d`。

## 根拠（basis）と出所

| 根拠 | 条件 | `exact` | 信頼度 |
|---|---|---|---|
| `exact` | 代替手あり・軌跡が完全読み（T0・exact） | 真 | 1.00 |
| `counterfactual` | 代替手あり・軌跡が完全読みでない | 偽 | 品質の基準値（T1 0.90・T2 0.75・T3 0.50） |
| `delta_proxy` | 代替手なし | 偽 | 品質の基準値 × 0.5 |

出所（`label_source`）は防御型ラベルの対応表（`defensive_label_source_for_quality`）をそのまま使う。

## 合成の fixture（テスト）

8x8（collapse の閾値 16）の軌跡。ルート評価 0、手数 0〜5 の着手後の評価は 0・-2・-6・-12・-20・-25。
崩壊は手数 4（-20）。代替手の評価は手数 1〜5 で -2・-4・-10・-18・-24 とし、regret は手数 2・3・4 で 2。

- 行数: 手数 1（深さ 4）は h=4 の1行、手数 2（深さ 3）は h=3〜4 の2行、手数 3（深さ 2）は h=2〜4 の3行、手数 4（深さ 1）は h=1〜4 の4行。合計 10 行。手数 0（深さ 5）は枠外。
- 責任: 手数 4 は severity 2/16 で、どの h でも blame は 2/16。手数 3 は同じ severity を深さ 2 で割り、h=2 以上で 1/16。
- 根拠: 完全読み（T0・exact）は `exact`・信頼度 1.0。反実仮想（T2）は `counterfactual`・0.75。代替手が無い T2 は `delta_proxy`・0.375（差分の悪化 8 から手数 4 の severity は 0.5）。
- 崩壊が無い軌跡は行を作らない。6・8・10 の各盤面で、閾値ちょうどの崩壊を検出する。
- 不正な入力（盤面 7、T4、exact と品質の不一致、手数の欠け、座標の範囲外、NaN・無限大）は拒否する。

## 残件

- 盤面やエンジンから、実対局の評価の軌跡と代替手の評価を作る接続（#277 の範囲）。
- 反実仮想の代替手の評価を、探索（`strong_search`）や exact から計算すること。
- 複数の崩壊を含む軌跡の扱い（現在は最初の崩壊だけを見る）。
- 行の JSON Lines への書き出しと、学習データ（Dataset Pool）への接続。
- 深さ（blame horizon の上限）と減衰（`1 / d`）は暫定の既定値。実データでの校正は #277 で行い、変えたら本文書とテストを同時に更新する。
