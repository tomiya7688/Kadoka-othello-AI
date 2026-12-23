# 隅・X/C・辺の評価器（edge-corner evaluator）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 角・X/C・辺を固定マスの表で決めず、盤面の文脈を持つ手の feature として候補ごとに評価する（Issue #177）。
- 状態: 隅のアクセス（取得・譲渡・拒否・脅し）、文脈付き X/C の安全性、辺の分類・連結・空き（gap）・危険な辺の石・相手の辺への手、診断、他の評価へ渡す interaction 入力、単体テストを実装済み。weight の最終値は評価による調整で決める。
- 最終確認日: 2026-12-20
- 関連文書: [中盤評価器](midgame-evaluator.md)（隅・X・C の既存の寄与。本評価器とは独立）、[偶数理論 / parity evaluator](parity-evaluator.md)（同じ I/F の書式の参考）、[ScoreValue](score-value.md)、[有段者型AI の候補単位 diagnostics](dan-diagnostics.md)。
- 範囲: 8x8 盤面で、手番側の合法手ごとに raw feature・寄与・ScoreValue・診断を純粋関数で出すこと。
- 対象外: 棋譜からの pattern table の学習（禁止）、探索、盤の大きさが 8 以外の評価（一辺 10 以上は参照実装へ振り分ける。#382）、weight の最終調整、midgame / parity / late への組み込み（interaction 入力の利用は後続）。

## 目的と基本の考え方

角・X・C・辺は、「隅が空か」「隅を誰が持つか」「着手後に相手が隅へ打てるか」で意味が変わる。本評価器は、その文脈を 1 手分の盤面から数える。

- 人間が意味を定義した少数の区分（隅・X・C・辺のその他・内側）だけを使う。棋譜から手の表を学習しない。
- 探索はしない。相手の応手は着手後の盤面で合法手を 1 手分だけ見る。
- 相手と手番側の隅のアクセスは、着手前後の合法手から取る（相手の応手を挟まない近似）。

```text
root position（盤面・手番）
  -> 手番側の合法手ごとに
       着手前の盤面で、相手が打てる隅を数える
       board の copy に手を適用する
       着手後の盤面で、相手・手番側が打てる隅を数え、譲渡・拒否・脅しを求める
       X/C なら対応する隅の状態から安全性を判定する
       着手後の盤面で、隅から連続する辺の石・辺の空き・危険な辺の石・相手の辺への手を数える
       寄与を weight で作り、raw_score と ScoreValue にする
```

## 区分

| 区分（EdgeCategory） | マス | 例 |
| --- | --- | --- |
| `Corner` | 四隅 | (0,0)、(0,7)、(7,0)、(7,7) |
| `XSquare` | 隅の斜め隣 | (1,1)、(1,6)、(6,1)、(6,6) |
| `CSquare` | 隅の辺方向の隣 | (0,1)、(1,0)、(0,6)、(1,7) など 8 マス |
| `EdgeOther` | 上記以外の辺のマス | (0,2)、(3,7) など |
| `None` | 内側のマス | (3,3) など |

## 隅（corner）の feature

隅のアクセスは、「その側が隅へ合法に打てるか」で決める。隅が空でない時は打てないものとする。

| 項目 | 意味 |
| --- | --- |
| `corner_gain` | 今回の手で隅を取ったか（0 か 1） |
| `opp_corner_access_before` / `opp_corner_access_after` | 相手が打てる隅の数（着手前・着手後） |
| `own_corner_access_after` | 着手後に手番側が打てる隅の数 |
| `corner_concession` | 着手前には相手が打てず、着手後に打てる隅の数（隅の譲渡） |
| `corner_denial` | 着手前には相手が打てたが、着手後に打てない隅の数（拒否） |
| `corner_forcing` | 着手後に手番側だけが打てる隅の数（脅し） |
| `own_corners_after` / `opp_corners_after` | 着手後の隅の所有数 |

隅の石は反転しないため、隅を取った石は安定した石として扱う。ただし辺の安定の証明はこの評価器では行わない。

## X/C の feature

X と C の手は、対応する隅（`associated_corner`）を持つ。

- `is_xc`: 候補手が X か C か。
- `associated_corner_owner_after`: 対応する隅の着手後の所有（空き・手番側・相手）。
- `xc_unsafe`: 対応する隅が着手前に空きで、着手後に相手がその隅へ打てる時に真。
- `xc_safe`: `xc_unsafe` でない時に真。隅が既に埋まる場合や、相手が隅へ打てない場合を含む。安全な X/C を固定の悪手にはしない。

対応する隅は、X は斜めの隅、C は辺に沿った隅とする（例: (0,1) と (1,0) は (0,0)）。

## 辺（edge）の feature

| 項目 | 意味 |
| --- | --- |
| `corner_connected_own` / `corner_connected_opp` | 隅から辺に沿って、同じ色の石が途切れるまでの石数（隅は含まない）。両端の隅が同じ色で辺が埋まる時も二重に数えない |
| `edge_gap_count` | 辺の上で、両隣が埋まった空きマスの数（隅を両端に含む辺で数える） |
| `dangerous_edge_count` | 手番側の石のうち、`EdgeOther` にあり、隅から連続せず、辺に沿った隣に空きがあるもの |
| `edge_takeover_opp_moves` | 着手後に相手が打てる手のうち、隅を除く辺の上のもの |

`corner_connected` は「安定する候補」の数であり、証明された安定石ではない。本リポジトリには証明済みの安定石 primitive が無いため、隅から連続する石だけを候補として数える。

## 寄与と interaction 入力

寄与は `EdgeCornerWeights` の weight を掛けて作り、raw_score は寄与の合計になる（符号は手番側から見た有利・不利）。

| 寄与 | 式 | 既定の weight |
| --- | --- | --- |
| `corner_gain` | +w × corner_gain | 8.0 |
| `corner_concession` | −w × corner_concession | 10.0 |
| `corner_denial` | +w × corner_denial | 4.0 |
| `corner_forcing` | +w × corner_forcing | 1.0 |
| `unsafe_xc` | −w（X/C が危険な時だけ） | 6.0 |
| `safe_xc` | +w（安全な X/C の時だけ） | 0.5 |
| `corner_connected_edge` | +w × (own − opp) | 0.5 |
| `edge_gap` | −w × edge_gap_count | 0.5 |
| `dangerous_edge` | −w × dangerous_edge_count | 0.5 |
| `edge_takeover` | −w × edge_takeover_opp_moves | 0.3 |

既定の weight は初期値であり、最終値は評価による調整で決める。`unsafe_xc` は `corner_concession` と同じ隅を指すため、危険な X/C には両方が効く。これは X/C 特有の危険を別に重くするための意図的な重複である。

`interaction`（他の評価と組み合わせる入力。weight は持たない）:

- `corner_race`: 着手後の手番側の隅アクセス数 − 相手の隅アクセス数。
- `xc_safety`: 危険なら −1、安全な X/C なら 1、X/C 以外は 0。
- `edge_stability`: `corner_connected_own` − `dangerous_edge_count`。

## API

| 関数 | 役割 |
| --- | --- |
| `validate_edge_corner_config` | 設定を検査する（profile_id・profile_version・weight の有限性）。不正なら例外 |
| `classify_edge_square` | マスの区分を返す |
| `evaluate_edge_corner_candidate` | 候補 1 手を評価する |
| `evaluate_edge_corner` | 手番側の全合法手を評価する |
| `select_best_edge_corner_candidate` | raw_score が最大の候補の添字（同点は先頭） |
| `edge_corner_diagnostics` | `edge_corner.*` のキーと値の組を返す |

ScoreValue は Heuristic・SideToMove・Estimated、scale は `edge_corner.v1` とする。

## 制約とエラー

- 盤面は 8x8 だけを受け付ける。他の大きさは `std::invalid_argument` にする（一辺 10 以上は参照実装へ振り分ける。#382）。
- 合法でない手は `std::invalid_argument` にする。
- raw_score が有限でない時は `std::domain_error` にする。
- 盤面は変更しない（着手後は複製で計算する）。

## テスト

テストは `src/tests/edge_corner_evaluator_tests.cpp`（ctest 名 `kadoka_edge_corner_evaluator_tests`）にあり、合成の局面だけを使う。

- 区分の分類（隅・X・C・辺・内側）。
- 隅の取得（corner_gain）。
- 危険な X の譲渡（corner_concession、unsafe X）と、安全な X（相手が隅へ打てない）。
- 危険な C と、安全な C。
- 隅から連続する辺の石と、危険な辺の石。
- 辺の空き（gap）。
- 対称性（8 通りの変換）と色の反転で raw_score が変わらないこと。
- 盤の大きさ（8 は受理、6 と 10 は拒否）。
- 不正な入力の拒否、最大の候補の選択、診断のキー。

## evaluator_core への接続（Issue #177）

`make_corner_edge_feature(CornerEdgeComponent)`（`src/kadoka_othello/evaluator_features.{hpp,cpp}`）が、盤面だけから決まる文脈を [共通基盤](evaluator-core.md) の `IEvalFeature` として返す。値は手番側の視点で、normalized は [-1, 1] に丸める。

| 識別子 | raw | normalized |
| --- | --- | --- |
| `corner` | 隅の石の差（手番側 - 相手） | raw / 4 |
| `corner_access` | 手番側が今打てる隅の数 - 相手が今打てる隅の数 | raw / 4 |
| `xc_risk` | 相手の危険な X/C - 手番側の危険な X/C | raw / 12 |
| `edge` | 辺（隅を除く）の石の差（手番側 - 相手） | raw / (4 * (一辺 - 2)) |

- X/C は、対応する隅が空きの時だけ危険とみなす。隅が埋まれば、その X/C は安全として数えない（安全な X/C を固定の悪手にしない）。
- 版は全て 1。テスト: `kadoka_evaluator_features_tests`（隅の値、打てる隅と危険な X/C、安全な X/C、辺の値、色反転、転置対称、6x6・8x8・10x10）。
- 候補手ごとの隅の獲得・譲渡・X/C 着手後の値は、`evaluate_candidates` の着手後の内訳との差で得る（この adapter は盤面の文脈だけを扱う）。辺の型の細かい分類と辺の interaction 入力は後続で扱う。

## 未了の項目

- weight の最終値の調整（評価による調整で決める）。
- midgame・parity・late への組み込みと、interaction 入力の利用。
- 盤面の 10x10 版（参照実装側の仕事）。
