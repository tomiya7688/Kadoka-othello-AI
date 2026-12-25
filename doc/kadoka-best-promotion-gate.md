# Kadoka Best の総合最強 promotion gate

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: Kadoka Best が主要 AI の Champion すべてを同じ時間 budget で上回り、Hall of Fame に退行せず、既存の個別 gate も全部通ったことを、1 つの判定にまとめる（Issue #112。親 #82・関連 #73・#5）。
- 状態: 判定関数 `evaluate_kadoka_best_promotion_gate` と判定規則 `kadoka_best_promotion_gate.v1` を実装し、合成の成績で ctest を通した。実対局の測定による合否は保留。
- 最終確認日: 2026-12-25
- 関連文書: [有段者型AI の strength gate](dan-strength-gate.md)（#333・Wilson 下限の式を共用）、[防御型AI の regression gate](defensive-regression-gate.md)、[Randomizer AI の promotion gate](randomizer-promotion-gate.md)、[AI League](ai-league.md)。
- 範囲: 相手ごとの上回り・退行・Glicko 優位・phase と slice の弱点・時間 profile の一致・既存 gate の合否の束ね。
- 対象外: 実対局の実行、個別 gate の計算そのもの（呼び出し側が結果の合否を渡す）、強すぎることの失格（上限は判定しない）、Kadoka Best 本体の探索器との接続（#82 側の保留）。

## 目的と位置づけ

Kadoka Best の「最強」を、個別の gate の合格ではなく、主要な相手全体で保証するために置く。個別 gate（昇格・強さ・防御・Randomizer など）は、それぞれ別の関数で計算する。この gate はその結果を束ねるだけで、次の点を守る。

- 上回りは点推定ではなく Wilson 下限で示す。対局数が足りない相手は合格にしない。
- 相手の時間 profile が基準と違う比較は、上回りの証拠にしない。
- 全体で勝っても、序盤・中盤・終盤や色・盤面サイズの一部で大きく負けていれば不合格にする。
- 個別 gate が 1 つでも不合格、または個別 gate の結果が無い時は不合格にする（fail closed）。

## 判定規則（profile `kadoka_best_promotion_gate.v1`）

| 項目 | 既定値 | 意味 |
| --- | --- | --- |
| `min_games` | 200 | 相手ごとの overall の最小対局数 |
| `min_games_per_slice` | 60 | phase・slice ごとの最小対局数 |
| `z` | 1.96 | 95% Wilson 区間 |
| `champion_score_threshold` | 0.5 | Champion の得点率の Wilson 下限がこれを超えれば上回り |
| `hall_of_fame_floor` | 0.5 | Hall of Fame の得点率の点推定がこれ以上なら退行なし |
| `major_regression_upper` | 0.4 | phase・slice の得点率の Wilson 上限がこれ未満なら重大な弱点 |

## 判定条件

`evaluate_kadoka_best_promotion_gate` は次の条件をすべて判定する。1 つでも不合格なら gate は不合格になる。途中で止めず、全条件の結果を報告に残す。

| 条件名 | 合格の条件 | 不合格の理由（reason） |
| --- | --- | --- |
| `suite:champion_present` | Champion が 1 つ以上ある | `missing_champion` |
| `suite:hall_of_fame_present` | Hall of Fame が 1 つ以上ある | `missing_hall_of_fame` |
| `time_profile:<相手>` | 相手の時間 profile が基準と一致する | `time_profile_mismatch` |
| `champion:<相手>` | 対局数が 200 以上で、Wilson 下限が 0.5 を超える | `insufficient_evidence`・`not_superior` |
| `hall_of_fame:<相手>` | 対局数が 200 以上で、得点率が 0.5 以上 | `insufficient_evidence`・`regression` |
| `glicko:<相手>` | 全体の Glicko 優位が正 | `non_positive_glicko` |
| `phase:<相手>:<opening・midgame・endgame>` | 60 局以上で、Wilson 上限が 0.4 以上 | `insufficient_evidence`・`major_weakness` |
| `slice:<相手>:<label>` | 60 局以上で、Wilson 上限が 0.4 以上（色・盤面サイズ） | `insufficient_evidence`・`major_weakness` |
| `components:present` | 個別 gate の結果が 1 件以上ある | `no_components` |
| `component:<名前>` | 個別 gate が合格 | 個別 gate が返した理由 |

個別 gate の例は、昇格（promotion gate）、有段者型の strength gate、防御型の regression gate（major-blunder・latency・exact を含む）、Randomizer の promotion gate である。個別 gate の計算は呼び出し側で行い、合否と理由を `ComponentVerdict` として渡す。

## 入力と検査

- 入力は `KadokaBestPromotionInput`。相手ごとの `OpponentResult`（役割・時間 profile・overall・phase・slice・Glicko 優位）と、個別 gate の `ComponentVerdict` の一覧を持つ。
- 成績の内訳と対局数が一致しない時は `std::invalid_argument` を投げる（誤った合否を出さないため）。それ以外の不足は例外にせず、不合格として報告する。
- 上限（強すぎること）は判定しない。相手に勝つことは失格にしない。

## テスト

`kadoka_best_promotion_gate_tests`（`src/tests/kadoka_best_promotion_gate_tests.cpp`）は合成の成績だけを使う。合格する入力、Champion の上回り不足・対局数不足、時間 profile の不一致、Hall of Fame の退行、Glicko 優位の欠如、終盤と盤面サイズ別の重大な弱点、slice の対局数不足、個別 gate の不合格と空、Champion の欠如、強すぎる場合、内訳の不一致、Wilson 上限の既知値を検査する。

## 未完了（保留）

- 実対局の測定による Champion suite の判定（同 budget の実測と confidence 付きの結果）。
- Kadoka Best 本体の探索器・routing（#82・#109・#110）への接続。現リポジトリには Kadoka Best の探索器が無いため、個別 gate の結果はまだ実際には生成されない。
- Hall of Fame の実データの読み込みと、Glicko の実測値の取り込み。

## 判断記録

- 個別 gate を作り直さず、結果の合否を束ねる関数だけを追加した（既存 gate の再実装を避けるため）。
- Wilson 下限の式は `dan_gate::wilson_lower_bound` を共用し、上限だけを新たに置いた。
- 欠けた入力は合格にしない（相手ゼロ、Champion ゼロ、個別 gate ゼロ）。
