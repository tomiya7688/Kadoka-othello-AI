# 前線石・露出の評価（frontier features）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 序中盤で「多く取るほど良い」という誤評価を抑えるため、前線石（8 近傍に空きマスがある石）の数と露出を、盤面から派生する純粋関数で評価する（Issue #176）。
- 状態: 前線石の差・前線石の割合の差・手番側の露出を、[共通基盤](evaluator-core.md) の `IEvalFeature` として実装済み（`src/kadoka_othello/evaluator_features.{hpp,cpp}`）。重みと総合 score への寄与は evaluator_core の weight table で決める。
- 最終確認日: 2026-12-23
- 関連文書: [evaluator-core（feature I/F）](evaluator-core.md)、[mobility 評価](mobility-features.md)。
- 範囲: 一辺が偶数の正方盤（6x6・8x8・10x10 を検査）。値は手番側の視点。
- 対象外: flip-cost（返した石の数）の単独の成分、大量返しと露出の interaction の重み（候補手ごとの内訳で扱う）、学習済みの値。

## 定義

| 識別子 | raw | normalized |
| --- | --- | --- |
| `frontier` | 相手の前線石数 - 手番側の前線石数 | raw を盤面マス数で割り、[-1, 1] に丸める |
| `frontier_ratio` | 相手の割合 - 手番側の割合（割合 = 前線石数 / 石数、石が無ければ 0） | raw と同じ（[-1, 1]） |
| `exposure` | -（手番側の前線石数） | raw を盤面マス数で割り、[-1, 1] に丸める（0 以下） |

- 前線石は、その石の 8 近傍に空きマスが 1 つでもある石。手番側と相手の石を別々に数える。
- 版は全て 1。色反転（盤面の色と手番を入れ替える）では、`frontier` と `frontier_ratio` の符号が反転する。`exposure` は手番側の石の数だけで決まるため、両視点とも 0 以下である。

## 候補手の値（delta と flip-cost）

前線石の値は盤面だけから求めるので、候補手の before/after の差は `Evaluator::evaluate_candidates` が返す着手後の内訳と、根の内訳との差で得る。返した石の数（flip count）は着手後の石数の差から求まる。大量返しで前線が悪化した時だけ不利になる、という interaction は候補手の内訳を入力にして後続で定める（flip count 自体は正の報酬にしない）。

## テスト

`src/tests/evaluator_features_tests.cpp`（合成の局面のみ）。

- 黒の前線 3 石・白の前線 0 石の局面で、手計算の raw と normalized の値を確かめる（符号と割合を含む）
- 空きマスの無い局面で全成分が 0 になる（前線 0）
- 色反転に対する符号の反転（露出は両視点で 0 以下）
- 転置に対する対称性
- 6x6・8x8・10x10 の初期局面（中央 4 石は全て前線、露出は -2）

## 計測（hot path）

固定 corpus の各局面で frontier feature（`FrontierComponent::Frontier`）の `evaluate` を繰り返して測る。ツールと JSON の形式は [mobility 評価の計測節](mobility-features.md#計測hot-path) と同じ（`kadoka_hot_path_benchmark_tool`）。時間は環境依存の参考値で、期待値にはしない。

| 盤面 | 局面数 | frontier p50 / p95（マイクロ秒、repeat 200） |
| --- | --- | --- |
| 6x6 | 30 | 0.33 / 0.61 |
| 8x8 | 30 | 0.48 / 1.23 |
| 10x10 | 28 | 0.79 / 1.83 |

テストは `kadoka_hot_path_benchmark_tests`（件数と有限性のみ）。

## 未接続・未完了

- 候補手の delta・flip-cost の単独成分、大量返しと露出の interaction の重み: 未実装（上の方式で後続が扱う）。
- benchmark（hot path の計測）: 実施済み（下の「計測（hot path）」節）。時間は環境依存の参考値。
