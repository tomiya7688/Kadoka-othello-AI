# 相手の選択肢を減らす mobility 評価（mobility features）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 「相手へ選択肢を与えない」評価の中核として、合法手数（mobility）と潜在 mobility、pass 強制、強制手の圧力を、盤面から派生する純粋関数で求める（Issue #175）。
- 状態: 局面の mobility・潜在 mobility の差、候補手ごとの着手後の相手の選択肢、pass 強制、強制手の圧力を raw 値と正規化値で実装済み。重み付けと score breakdown への接続は #174 の共通 I/F が本リポジトリに無いため未接続。hot path の計算コストは下の「計測（hot path）」節を参照（環境依存の参考値で、期待値ではない）。
- 最終確認日: 2026-12-23
- 関連文書: [中盤評価器](midgame-evaluator.md)（同じ潜在 mobility の定義を使う）、[ScoreValue](score-value.md)、[Canonical Core API](core-api.md)。
- 範囲: 一辺が 4 以上の偶数の正方盤（6x6・8x8・10x10 を検査）。手番側の合法手と、候補手を 1 手打った後の局面。
- 対象外: 重みと総合 score（#174 の score breakdown で扱う）、探索、学習済みの値・統計、合法手一覧を入力として受け取る I/F。

## 入力と出力

```text
board + side_to_move（候補手は受け取らない）
  -> position_mobility: 手番側・相手の合法手数、潜在 mobility、pass risk、正規化値
  -> move_mobility(board, side_to_move, move): 候補手を copy に適用し、着手後の相手の選択肢を求める
```

- 合法手一覧は呼び出し側から受け取らず、`rules::legal_moves` で盤面から派生する。
- 候補手は盤面上で合法であることを要求する。合法でない候補手は `std::invalid_argument`（fail closed）。

## 特徴量の定義

| 名前 | 定義 | 向き |
| --- | --- | --- |
| `own_mobility` | 手番側の合法手数 | 大きいほど良い |
| `opp_mobility` | 相手の合法手数 | 小さいほど良い |
| `mobility_diff` | `own_mobility - opp_mobility` | 大きいほど良い |
| `*_normalized` | raw 値を盤面のマス数（一辺の二乗）で割った値 | raw と同じ向き |
| `own_potential` | 相手の石に 8 近傍で接する空きマスの unique 数 | 大きいほど良い |
| `opp_potential` | 手番側の石に 8 近傍で接する空きマスの unique 数 | 小さいほど良い |
| `potential_diff` | `own_potential - opp_potential` | 大きいほど良い |
| `own_pass_risk` | 手番側の合法手が 0 | 真なら手番を失う |
| `opp_pass_risk` | 相手の合法手が 0 | 真なら相手が pass する |

候補手ごとの値（`move_mobility`）は着手後の局面で同じ定義を使い、次を加える。

| 名前 | 定義 |
| --- | --- |
| `opp_mobility_after` / `_normalized` | 着手後の相手の合法手数 |
| `own_mobility_after` | 着手後の盤面で手番側の合法手数（相手が pass した時に続けて打てるかの確認用） |
| `forced_move_pressure` | 着手後の相手の合法手がちょうど 1 手 |
| `opp_pass_after` | 着手後の相手の合法手が 0 |
| `pass_forcing` | `opp_pass_after` かつ `own_mobility_after > 0`（相手を pass させて手番を取り戻す） |
| `flipped_count` | 返した石数。参考値で、この評価の寄与には使わない |

- `pass_forcing` は `opp_pass_after` より狭い。盤が埋まって双方とも打てない手は `opp_pass_after` だけが真になる。両者を別の観測項目にして、pass 強制を他の mobility 項目から分けて見られるようにする。
- 潜在 mobility は、実際の合法手数と逆転しうるため、両方を別の項目として持つ。

## 正規化

- 正規化は raw 値を盤面のマス数（`size * size`）で割る。6x6 は 36、8x8 は 64、10x10 は 100 で割る。
- 同じ mobility の差でも盤が大きいほど小さく見えるため、盤面サイズをまたぐ比較は正規化値で行う。

## 再現性と制約

- 同じ盤面と手番に対して同じ結果を返す（乱数・時刻・探索状態に依存しない）。
- 入力の盤面は変更しない（候補手の適用は copy で行う）。
- 学習済みの重み・統計・checkpoint は使わない。

## evaluator_core への接続（Issue #175）

`src/kadoka_othello/evaluator_features.{hpp,cpp}` の `make_mobility_feature(MobilityComponent)` が、本節の計算を [共通基盤](evaluator-core.md) の `IEvalFeature` として返す。

| 識別子 | 成分 | raw | normalized |
| --- | --- | --- | --- |
| `mobility` | 合法手数の差 | `mobility_diff`（手番側 - 相手） | `mobility_diff_normalized`（[-1, 1] に丸める） |
| `potential_mobility` | 潜在 mobility の差 | `potential_diff` | `potential_diff_normalized`（[-1, 1] に丸める） |
| `pass_pressure` | パス圧 | 相手がパス・手番側が打てる時 +1、逆は -1、同じは 0 | raw と同じ |

- 全成分の版は 1。値は手番側の視点で、色を入れ替えて視点を入れ替えると符号が反転する。
- pass 強制（`pass_forcing`）と強制手の圧力は候補手ごとの値である。`Evaluator::evaluate_candidates` が着手後の盤面を評価するため、候補手の値は着手後の成分の差として得られる。
- テスト: `kadoka_evaluator_features_tests`（合成の局面。値の一致、色反転、転置対称、6x6・8x8・10x10、無効な成分の寄与 0）。

## 未接続・未完了

- 重み付けと total score: #174 の共通 Evaluator I/F への接続は [evaluator_core 接続](#evaluator_core-への接続issue-175) で行った。weight の最終値と phase 別の調整は未実施。
- benchmark: 固定 corpus での計測は実装済み（下の「計測（hot path）」節）。時間は環境依存の参考値で、閾値にはしない。

| 盤面 | `position_mobility`（1 局面） | `move_mobility`（候補手 1 手） |
| --- | --- | --- |
| 6x6 | 約 14.5 µs | 約 18.4 µs |
| 8x8 | 約 37.9 µs | 約 34.8 µs |
| 10x10 | 約 63.6 µs | 約 53.1 µs |

- 計算量は合法手の派生（盤面の全マスの走査）が支配的。盤のマス数に比例して増える。
- 呼び出し経路（IAIEngine など）への接続は含まない。

## 計測（hot path）

`kadoka_hot_path_benchmark_tool`（`src/tools/hot_path_benchmark_tool.cpp`）が固定 corpus（`evaluation/benchmark-corpus/benchmark_corpus_v1.json`、88 局面）の各局面で `position_mobility` と frontier feature の評価を繰り返し、1 回あたりの時間を測る。

- 実行: `kadoka_hot_path_benchmark_tool <corpus.json> <repeat> [output.json]`。出力は `kadoka.hot_path_benchmark` の JSON（局面ごとの値と時間の中央値、盤サイズ・評価対象ごとの p50・p95）。
- 時間は実行環境に依存する。期待値や閾値にはしない。テストは件数（局面数と一致）と値の有限性だけを検査する（`kadoka_hot_path_benchmark_tests`）。
- 計測（この環境、repeat 200、局面ごとの 1 回の時間の分布。単位はマイクロ秒）:

| 盤面 | 局面数 | `position_mobility` p50 / p95 | frontier p50 / p95 |
| --- | --- | --- | --- |
| 6x6 | 30 | 2.13 / 3.79 | 0.33 / 0.61 |
| 8x8 | 30 | 4.27 / 7.06 | 0.48 / 1.23 |
| 10x10 | 28 | 6.67 / 10.72 | 0.79 / 1.83 |

- 計算量は合法手の派生（盤面の全マスの走査）が支配的で、盤のマス数に比例して増える。frontier は盤の走査 1 回なので mobility より小さい。
- 呼び出し経路（IAIEngine など）への接続は含まない。

## テスト

`src/tests/mobility_features_tests.cpp` で次を検査する（盤面は合成の局面のみ）。

- 初期配置を 6x6・8x8・10x10 で検査し、正規化が一辺の二乗に従うこと
- 実際の合法手数と潜在 mobility の優劣が逆になる 6x6 局面（差の符号が逆）
- 相手の合法手が 1 手だけの局面（強制手の圧力）
- 手番側が pass になる 4x4 局面、相手の合法手数の別観測
- pass 強制の真・偽の両方（盤が埋まる手と、手番を取り戻す手）
- 転置・180 度回転に対する対称性（局面と候補手）
- 黒白反転と手番の入れ替えに対する不変性（手番側から見た値は色に依存しない）
- 合法でない候補手・盤外の候補手の例外、入力盤面の不変性

期待値は Python の参照実装で求めた値に一致させた（手計算でも確認できる小さな局面を含む）。
