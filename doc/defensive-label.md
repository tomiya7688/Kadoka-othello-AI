# 防御型ラベル（badness / risk / collapse の教師生成）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 「負けた手」ではなく、再評価で危険度を教師化する。候補の合法手ごとに、悪さ（badness）・危険（risk）・壊滅（collapse）の目標と、その信頼度と出所（provenance）を残す（Issue #118）。
- 状態: 教師ラベルからの行の生成・検査・JSON Lines の往復は実装済み（`kadoka_defensive_label_tests`）。盤面由来の特徴量（corner・X/C・mobility・frontier・stable・parity）は [盤面由来の防御型特徴量](defensive-board-features.md) で候補ごとに作る（#275、合成の盤面で検証済み）。ラベル行への書き込みと、実データの relabel への接続は未実装（#276）。
- 最終確認日: 2026-12-25
- 関連文書: [Teacher Label](teacher-label.md)（教師の品質 T0〜T4 と regret）、[学習の例（TrainingSample）](training-sample.md)（盤面サイズ 6・8・10 と JSON の書式）、[Confidence / Uncertainty](confidence-uncertainty.md)（risk 校正と防御的な候補選択）、[防御型AI の regression gate](defensive-regression-gate.md)。
- 範囲: 1つの `TeacherLabel` から、候補ごとの `DefensiveLabelRow` を作る純粋関数。盤面は使わず、教師の regret・評価の分散・エンジン数・品質だけを入力にする。
- 対象外: 盤面からの特徴量抽出（#275）、強い教師を実際に走らせる relabel runner と CLI への配線、学習の実行、学習データの読み込み。

## 入力と出力

入力は `TeacherLabel`（`kadoka.teacher_label.v1`）である。使う項目は次のとおり。

| 項目 | 使い方 |
|---|---|
| `board_size` | 6・8・10 のみ受け付け、盤面ごとの閾値を選ぶ |
| `quality` | 出所と信頼度の基準値を決める。T4（候補なし）は作らない |
| `exact` | T0 の時だけ真でなければならない（完全読みの provenance） |
| `candidates[].regret` | `eval_drop` になる。無い候補は作らず、件数だけ数える |
| `candidates[].value_stddev` | 2件以上の評価の時だけ有効。確率と信頼度に使う |
| `candidates[].engine_count` | 候補の評価に使ったエンジン数。provenance として残す |

出力は `DefensiveLabelBuild`（行の列と、regret が無くて飛ばした候補の数）である。

## 出所（provenance）

教師の品質から出所を決める。エンジン数と分散の扱いも品質に従う。

| 教師の品質 | 出所（`label_source`） | `exact` | 信頼度の基準値 | 検査 |
|---|---|---|---|---|
| T0 Exact | `exact` | 真 | 1.00 | `exact` は T0 の時だけ真 |
| T1 Strong deterministic | `strong_search` | 偽 | 0.90 | エンジン数の制約なし |
| T2 Strong ensemble | `multi_engine` | 偽 | 0.75 | 候補のエンジン数は1以上 |
| T3 Single engine | `single_engine` | 偽 | 0.50 | 候補のエンジン数は1以下 |
| T4 Outcome only | 作らない | — | — | 候補が無いので拒否する |

`value_stddev` は評価が2件以上（`engine_count >= 2`）の候補だけに持てる。1件の評価からは分散を作らない。

## ラベルの定義

閾値は盤面サイズごとに持つ（`defensive_label_thresholds()`）。`eval_drop` は候補の regret で、負の値（丸め誤差）は 0 とする。

| 目標 | 定義 |
|---|---|
| `eval_drop` | regret（0 以上） |
| `badness` | `min(1, eval_drop / collapse)`。0〜1 の連続値 |
| `risk` | `eval_drop >= risk`（0/1 の判定） |
| `risk_probability` | 分散があれば `Φ((eval_drop - risk) / σ)`。無ければ `risk` と同じ 0/1 |
| `collapse` | `eval_drop >= collapse`（0/1 の判定） |
| `collapse_probability` | 分散があれば `Φ((eval_drop - collapse) / σ)`。無ければ `collapse` と同じ 0/1 |
| `confidence` | 品質の基準値 ÷ `(1 + σ / risk)`。分散が無ければ基準値そのもの。0〜1 に収める |

既定の閾値（暫定。#280 の校正で見直す。単位は教師の評価値）:

| 盤面 | risk | collapse |
|---|---|---|
| 6x6 | 2.0 | 8.0 |
| 8x8 | 4.0 | 16.0 |
| 10x10 | 6.0 | 24.0 |

## Dataset schema（`kadoka.defensive_label.v1`）

1行が1候補の JSON 文字列である（JSON Lines）。項目は次のとおり。`format` を先頭に置き、順序は固定である。

| 項目 | 型 | 内容 |
|---|---|---|
| `format` | 文字列 | `kadoka.defensive_label.v1` 固定 |
| `schema_version` | 整数 | 1 固定 |
| `label_id` / `game_id` | 文字列 | 元の教師ラベルと対局の ID |
| `ply` | 整数 | 局面の手数 |
| `board_size` | 整数 | 6・8・10 のいずれか |
| `move` | オブジェクト | `{"row", "col"}`（盤内） |
| `teacher_quality` | 文字列 | `T0_exact` など（T4 は不可） |
| `label_source` | 文字列 | `exact`・`strong_search`・`multi_engine`・`single_engine` |
| `exact` | 真偽 | T0 の時だけ真 |
| `engine_count` | 整数 | 候補の評価に使ったエンジン数 |
| `criterion` | 文字列 | `teacher_regret:v1` |
| `eval_drop` | 数値 | 0 以上 |
| `value_stddev` | 数値または null | 評価2件以上の時だけ |
| `risk_threshold` / `collapse_threshold` | 数値 | 盤面の既定値と一致すること |
| `badness` | 数値 | 0〜1 |
| `risk` / `collapse` | 真偽 | 閾値との比較と一致すること |
| `risk_probability` / `collapse_probability` | 数値 | 0〜1 |
| `confidence` | 数値 | 0〜1 |

数値は 17 桁で書き、読み直しても同じ値になる。読み込みは厳密な JSON 読み取り（重複キー・末尾の余分な文字を拒否）を使い、検査（`validate_defensive_label_row`）に通らない行は読まない。

## relabel 記録からの書き出し（#276）

`defensive_label_export.hpp` の2関数が、relabel の出力から防御型ラベルを作って書き出す経路である。

1. `build_defensive_label_export(records)`: 記録ごとに `build_teacher_label` で教師ラベルを作り（label_id は `relabel:<game_id>:<ply>`）、`build_defensive_label_rows` で行を作る。教師が T4 の記録は行を作らず `skipped_t4` に数える。戻り値の `DefensiveLabelExport` は行の列と、飛ばした数（T4 の記録数・regret が無い候補数）を持つ。
2. `write_defensive_label_jsonl(path, rows)`: 行を JSON Lines として `path.tmp` に書き、成功時に `path` へ置き換える。行が検査に通らなければファイルを作る前に拒否する。`path` が空なら拒否する。

学習データは読まず、合成の relabel 記録だけでテストする（`kadoka_defensive_label_export_tests`）。確かめること: T0 の記録は出所 exact・信頼度 1.0 で4行になる、T2 の記録は出所 multi_engine・エンジン数 2・分散ありになる、候補の無い記録は T4 として数えるだけ、盤面 7 は拒否する、書き出した行は読み直して同じ JSON になる、一時ファイルは残らない、空の書き出し先は拒否する。

CLI（`kadoka_relabel_tool`）からの呼び出しは未配線である。今は関数として使い、実データの relabel への接続は残件とする。

## API

| 関数 | 役割 |
|---|---|
| `defensive_label_thresholds(board_size)` | 盤面の閾値。6・8・10 以外は拒否 |
| `defensive_label_source_for_quality(quality)` | 品質から出所を決める。T4 は拒否 |
| `build_defensive_label_rows(label)` | 教師ラベルから行を作る |
| `validate_defensive_label_row(row)` | 書式・provenance・閾値・判定・範囲の検査 |
| `build_defensive_label_export(records)` | relabel 記録の列から行を作る（T4 は数えるだけ）。`defensive_label_export.hpp` |
| `write_defensive_label_jsonl(path, rows)` | 行を JSON Lines として一時ファイル経由で書き出す |
| `defensive_label_row_to_json(row)` / `defensive_label_row_from_json(text)` | JSON Lines の1行への往復 |

## テスト

`kadoka_defensive_label_tests` は合成の教師ラベルだけを使う（学習データは読まない）。確かめること:

- 閾値は 6・8・10 だけにあり、collapse は risk 以上。7・4・12 は拒否する。
- 品質と出所の対応。T4 からは作らない。
- T0 の完全読みでは分散が無く、確率は 0/1、信頼度は 1.0、`exact` は真。
- T2 の分散付き評価では、平均が閾値に一致する時の超過確率が 0.5、信頼度は基準値を `1 + σ / risk` で割ったもの。collapse の確率は risk の確率以下。
- T3 の1件の評価では分散を持たず、信頼度は 0.5。
- regret が無い候補は行を作らず件数だけ数える。負の regret は 0 にする。
- exact と品質の不一致、T4、盤面 7 は拒否する。
- 6・8・10 それぞれで行を作り、JSON の往復で全項目が一致する。
- 書式版・出所・exact・エンジン数・閾値・判定・座標・分散の不整合を JSON の読み直しで拒否する。

## 完了条件への対応（Issue #118）

- multi-engine / exact provenance: `label_source`・`exact`・`engine_count` を行ごとに持ち、品質との対応を検査する。
- confidence: 品質の基準値と分散による割り引きを `confidence` として持つ。
- 3 board size: 6・8・10 の閾値と検査。ほかの盤面は拒否する。
- Dataset schema: 上の JSON Lines の書式と往復。

## 残件

- Othello 固有のラベル（eval drop 以外の corner concession・X/C risk・stable loss・parity damage・exact endgame loss・mobility damage・collapse の盤面由来の判定）は、盤面からの特徴量抽出（#275）の後で行を増やす。本文書の行は教師の regret だけから作る。
- 強い教師（strong search・exact）の relabel 記録から、この行を実データで生成する接続（CLI・runner への配線）は #276 の残件である。関数としての経路（relabel 記録 → 行 → JSON Lines）は実装済みで、合成の入力で確かめている。実データの閾値の校正は #280 の範囲である。
- 盤面由来の特徴量（corner concession・X/C risk・stable loss・parity damage・mobility damage）は [盤面由来の防御型特徴量](defensive-board-features.md) で作るが、ラベル行にはまだ入れない。行への書き込みは #276 で書式版を含めて決める。本文書の行は教師の regret だけから作る。exact endgame loss は未実装。
- 強い教師（strong search・exact）の relabel 記録から、この行を実データで生成する接続は #276 で行う。実データの閾値の校正は #280 の範囲である。
- 閾値の既定値は暫定である。変えた時は `criterion` の版（`teacher_regret:v1`）と検査の期待値を同時に更新する。
