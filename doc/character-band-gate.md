# Character target-band gate

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: character AI（Obake Maru・Obake Kadoka）の強さが、狙った帯の中にあるかを rating で判定する gate を定める（Parent #84・#85）。
- 状態: 判定関数（`check_maru_kadoka_evaluate_band`・`check_random_neighborhood_below_kadoka`）と固定の fixture テストを実装した。実際の League 測定値による判定は保留。
- 最終確認日: 2026-12-05

## 目的

character は「強いが特定の弱点を持つ」ように作るため、強さの帯を外れたものを reject する必要がある。帯は参照 AI の rating で定め、判定は rating の数値だけで行う。

## 判定の定義

参照 AI の rating は `CharacterRatings`（Random・Maru・Kadoka・Evaluate）で渡す。単位は League の rating と同じ尺度。

### Maru < target < Evaluate（#296・Obake Kadoka）

| 条件 | 理由の名前 |
| --- | --- |
| target が Maru より大きい | `too_weak_for_band` |
| target が Evaluate より小さい（超過は reject） | `over_strength` |
| Maru < Kadoka < Evaluate の順序が成り立つ | `reference_order_broken` |

### Random 近傍かつ Kadoka 未満（#299・Obake Maru）

| 条件 | 理由の名前 |
| --- | --- |
| target が Kadoka 未満 | `over_strength` |
| target が Random - 半径 以上 | `too_weak` |
| target が Random + 半径 以下 | `outside_random_neighborhood` |

半径の既定値は 50 rating。判定の結果は必ず `distance_from_random`（target と Random の差の絶対値）を記録する。

## 盤面の大きさ

`board_size` は 6・8・10 だけを受け付ける。他の値は `unsupported_board_size` で不合格にする。10x10 の character slice は、`board_size` を 10 にして同じ関数を呼ぶ入口とする。測定は保留。

## テスト

`src/tests/character_band_tests.cpp`（`kadoka_character_band_tests`）で次を固定する。

- 合格する target と、Random との距離が記録されること。
- 下限・上限・順序の崩れ・盤面の大きさの各理由が、正しい名前で出ること。
- 10x10 の入口が同じ判定を使うこと。

## 未完了（保留）

- 実際の League 測定値で帯を決めること（character fixture の実測）は保留する。
- 「Random 近傍」の半径 50 rating は仮の値で、測定の後に見直す。

## 10x10 の測定（#317）

10x10 の suite（[regression-10x10.md](regression-10x10.md)）が、Random・Maru・Kadoka・Simple Learning の総当たり（6 組 × 256 対）から rating を作り、この gate の関数へ渡します。実測では Maru 1479.9・Kadoka 1501.4・Random 1560.9・Simple Learning 1689.8 で、Maru の帯と Kadoka の帯の判定は合格でした。一方、直接対戦では Kadoka が Maru を上回らず（Kadoka の score は 0.4375、上限 0.4741）、Maru < Kadoka の順序の検査は不合格です。Random 近傍の半径（±120）と、Kadoka の Random + 400 の上限は、この測定から決めた暫定値です。

## 複数の比較（#393）

- 同時に複数の判定を行う時は、全体の有意水準を比較の回数で割った値を1回の比較に使います（Bonferroni）。`multiple_comparison_alpha` がその値を返します。
- 全体の有意水準は 0 より大きく 1 未満、比較の回数は 1 以上でなければ拒否します。
- 証拠が足りない（対局数が min_games 未満など）時は合格にしません（insufficient_evidence）。

