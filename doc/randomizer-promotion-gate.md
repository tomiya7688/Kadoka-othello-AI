# Randomizer AI の promotion gate（多様性と大悪手の両立）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 候補手の多様性（randomizer）を上げても、大悪手（major blunder）を増やさず、目標の強さの帯に収まる候補だけを昇格させる（Issue #108）。弱化した Randomizer が単なる悪手 generator になるのを防ぐ。
- 状態: 判定規則（強さの帯・多様性の下限・大悪手率の上限と増加の上限・deterministic base との一致・色と盤面サイズ別の必須 slice）を純粋関数として実装済み。合成の勝敗と件数の fixture だけで検査する。実対局の測定は行っていない。
- 最終確認日: 2026-12-25
- 関連文書: [候補手の randomizer](candidate-randomizer.md)（選択方式と多様性の元）、[有段者型 AI の strength gate](dan-strength-gate.md)（Wilson 下限と対局数の規則を流用）、[防御型 regression gate](defensive-regression-gate.md)（大悪手率の考え方）、[ScoreValue](score-value.md)。
- 範囲: 1 つの候補について、slice（色と盤面サイズ）ごとの合否と、全条件の結果一覧を返す。
- 対象外: 実対局の実行、強さの最終調整（#333・#441）、#5 profile Champion、#266、#122 が扱う blunder gate（別の判定。この文書の大悪手条件とは独立）、IAIEngine への接続。

## 入口と判定の流れ

```text
slice ごとの判定材料（RandomizerSliceEvidence）
  -> 内訳・件数・名前の矛盾を検査（矛盾は std::invalid_argument。fail closed）
  -> 必須 slice が揃っているか（required_slice）
  -> slice ごとに 4 つの条件を全部検査（途中で止めない）
       strength_band        得点率の Wilson 区間が [band_low, band_high] に収まる
       diversity_minimum    diverse_positions ÷ positions >= min_diversity
       blunder_max          候補の大悪手率 <= max_major_blunder_rate
       blunder_not_increased 候補の率 - base の率 <= max_blunder_increase
       deterministic_base_match 多様性を切った時の一致率 >= min_deterministic_match
  -> 全条件が合格した時だけ passed = true
```

## 判定規則（profile）

| 項目 | 既定値 | 意味 |
|---|---|---|
| `required_slices` | `black_8x8`・`white_8x8` | 必須の色と盤面サイズ。欠けたら不合格 |
| `z` | 1.96 | Wilson 区間の z（両側 95%） |
| `band_low` / `band_high` | 0.40 / 0.65 | 目標の強さの帯。Wilson の下限と上限の両方を帯に入れる |
| `min_games` | 200 | 帯の判定に必要な対局数。未満は `insufficient_evidence` |
| `min_diversity` | 0.10 | 多様性（deterministic base と選択が異なった局面の割合）の下限 |
| `max_major_blunder_rate` | 0.05 | 候補の大悪手率の絶対上限 |
| `max_blunder_increase` | 0.0 | 候補の大悪手率が base より増えてよい量の上限。多様性を上げても悪化させないための条件 |
| `min_deterministic_match` | 1.0 | 多様性を切った時に deterministic base と一致する割合の下限 |

既定値は初期値であり、実測後に見直す時は `version` を上げる。

## 判定材料（RandomizerSliceEvidence）

- `strength`: 参照 AI に対する候補の対戦成績（候補の視点）。勝ち・引き分け・負けの内訳が対局数と一致しなければならない。
- `positions`: blunder と多様性を数えた局面数。
- `candidate_major_blunders` / `base_major_blunders`: 同じ局面で大悪手を選んだ数（候補と deterministic base）。
- `diverse_positions`: 候補の選択が deterministic base と異なった数。
- `deterministic_matches` / `deterministic_total`: 多様性を切った時に base と一致した数と検査数。

## 理由コード

| reason | 意味 |
|---|---|
| `insufficient_evidence` | 対局数または局面数が足りず、判定に使えない |
| `strength_out_of_band` | Wilson 区間が帯の外（強すぎる・弱すぎる） |
| `diversity_below_minimum` | 多様性が下限未満 |
| `blunder_over_max` | 候補の大悪手率が上限超え |
| `blunder_increased` | base より大悪手率が増えた（多様性を上げた代償を止める） |
| `deterministic_mismatch` | 多様性を切った時に base と一致しない |
| `slice_missing` | 必須 slice が入力に無い |

## 不変条件

- 判定は純粋関数。乱数・時刻・ファイルを使わず、同じ入力から同じ報告を出す。
- 矛盾した入力（対局の内訳不一致、件数が局面数超え、slice 名の重複や空、閾値の範囲外）は例外にし、誤った合否を出さない。
- 途中で止めず、全条件の結果を報告に残す。失敗理由を後から読めるようにするため。
- 多様性の条件だけでは通さない。多様性が上がっても大悪手が増えれば `blunder_increased` で不合格にする。

## テスト

- `src/tests/randomizer_promotion_gate_tests.cpp`（ctest 名 `kadoka_randomizer_promotion_gate_tests`）。合成の勝敗（220-0-180 など）と件数だけを使う。
- 検査内容: 合格入力、多様性不足、多様性を上げて大悪手が増えた場合の不合格、大悪手の絶対上限超え、帯の上下、対局数不足、必須 slice の欠落、deterministic 不一致、局面数 0、全条件の記録、矛盾入力の例外、報告の決定性。

## 残課題

- 実対局での測定と既定値の見直しは未実施（実測は別の作業）。
- 目標の強さ（#5 profile Champion）と #266 は未着手。
- #122 の blunder gate とは別の判定であり、統合は行わない。
