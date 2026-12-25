# Character target-band gate

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: character AI（Obake Maru・Obake Kadoka）の強さが、狙った帯の中にあるかを rating で判定する gate を定める（Parent #84・#85）。
- 状態: 判定関数（`check_maru_kadoka_evaluate_band`・`check_random_neighborhood_below_kadoka`）と固定の fixture テストを実装した。10x10 の測定では Obake Kadoka の校正（#124）後に帯が合格。6・8 盤面の測定は未了。
- 最終確認日: 2026-12-25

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

### 帯の metadata（#124）

判定の結果（`CharacterBandReport`）は、合格か不合格かに関係なく、判定した帯の端を `band_lower`・`band_upper` に記録する。

| 判定 | `band_lower` | `band_upper` |
| --- | --- | --- |
| Maru < target < Evaluate | Maru の rating | Evaluate の rating |
| Random 近傍 | Random - 半径 | Random + 半径 |

これにより、結果の artifact を読んだ人が「どの帯で判定したか」を rating の数値だけで確かめられる。

## 盤面の大きさ

`board_size` は 6・8・10 だけを受け付ける。他の値は `unsupported_board_size` で不合格にする。10x10 の character slice は、`board_size` を 10 にして同じ関数を呼ぶ入口とする。測定は保留。
Maru–Evaluate の帯判定でも、6・8・10 は受け付け、9 などは `unsupported_board_size` で拒否する（合成の rating で検査）。

## テスト

`src/tests/character_band_tests.cpp`（`kadoka_character_band_tests`）で次を固定する。

- 合格する target と、Random との距離が記録されること。
- 下限・上限・順序の崩れ・盤面の大きさの各理由が、正しい名前で出ること。
- 10x10 の入口が同じ判定を使うこと。
- 帯の端（`band_lower`・`band_upper`）が合格・不合格の両方で記録されること。
- target が Maru と同じ rating のとき、「Maru より強い」条件で不合格になること（境界）。
- Maru–Evaluate の判定で盤面 6・8・10 を受け付け、9 を拒否すること。

これらの入力は合成の rating で、League の対局結果は使わない。
- 合成の勝敗（勝ち・引き分け・負けの対局数）から Elo の式で rating 差を求め、6・8・10 の各盤面で同じ合否になること（#125）。実対局は使わない。
- Random 近傍の固定 target 列（境界 950・1050 と Kadoka 1400 を含む）の合否一覧が変わらないこと（#125）。

## 未完了（保留）

- 6・8 盤面の League 測定で帯を確かめること（未了。10x10 だけ校正した）。Issue #125 の「6/8/10 rating」は、この測定が無いと完了にできない。
- Obake Maru の target band metadata は `metadata.json` に書かない（participant fingerprint が変わるため）。数値は gate の設定と本文に残す。
- 「Random 近傍」の半径と Kadoka の上限（Random + 400）は暫定値のままで、測定の後に見直す。

## 10x10 の測定（#317・校正 #124）

10x10 の suite（[regression-10x10.md](regression-10x10.md)）が、Random・Maru・Kadoka・Simple Learning の総当たり（6 組 × 256 対）から rating を作り、この gate の関数へ渡します。

- 校正の前（Kadoka の `randomizer_temperature` 1.65）は、直接対戦で Kadoka が Maru を上回らず（score 0.4375、上限 0.4741）、順序の検査が不合格でした。
- Kadoka の `randomizer_temperature` を 0.65 にした後は、Kadoka 対 Maru の score が 0.6045（下限 0.5668）、rating は Kadoka 1551.7・Maru 1459.2 になり、Maru の帯・Kadoka の帯・順序・fixture の検査がすべて合格です（gate は pass）。
- Random 近傍の半径（±120）と、Kadoka の Random + 400 の上限は、この測定から決めた暫定値のままです。

## 6・8 盤面の rating（未了）

6・8 盤面の rating は未測定です。現在の suite は 10x10 専用の開始局面（64 局面）を使うため、6・8 の gate は未対応です。校正の対象は 10x10 だけです。

## 複数の比較（#393）

- 同時に複数の判定を行う時は、全体の有意水準を比較の回数で割った値を1回の比較に使います（Bonferroni）。`multiple_comparison_alpha` がその値を返します。
- 全体の有意水準は 0 より大きく 1 未満、比較の回数は 1 以上でなければ拒否します。
- 証拠が足りない（対局数が min_games 未満など）時は合格にしません（insufficient_evidence）。

