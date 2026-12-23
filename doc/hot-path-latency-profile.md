# Hot path の latency profile と p95 regression gate

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: Hyper Fast の「速い」を、再現できる profile として固定する（Issue #99）。hot path（position_mobility と frontier feature）の latency（p50・p95・p99・max）と throughput を、固定 benchmark corpus の局面で測り、基準の profile に対する p95 の相対比で regression を判定する。
- 状態: latency（p50・p95・p99・max・平均）と throughput（評価回数 ÷ 合計時間）、cold（初回）と warm（繰り返し）の区別、盤サイズ・評価対象ごとの行、hardware metadata、基準との相対比の判定（上限比は引数、既定 `kDefaultP95MaxRatio` = 1.5）、判定の JSON、終了コード 3 による gate を実装済み。
- 最終確認日: 2026-12-23
- 関連文書: [固定 benchmark corpus](benchmark-corpus.md)（局面の集合）、[探索の ablation と nodes/latency benchmark runner](search-ablation-benchmark.md)（同じ百分位の考え方）、[regression 10x10](regression-10x10.md)（latency の絶対上限の別系統）、[防御の回帰ゲート](defensive-regression-gate.md)。
- 範囲: 一辺 6・8・10 の盤の corpus 全体（88 局面）。評価対象は `position_mobility` と `frontier`。段階は cold と warm。
- 対象外: games/sec（対局の速度）は未実装（下の「未実装と次の作業」）。時間の絶対値の期待値化、CI での絶対時間の判定、評価器の速度改善そのもの。

## 計測の定義

- 対象: 既存の hot path（`position_mobility`・`make_frontier_feature` の `evaluate`）。既存の `measure_hot_path`（#175・#176）と評価の仕方は同じで、計測の集計だけを増やす。既存の `kadoka_hot_path_benchmark_tool` の出力と既定の挙動は変えない。
- cold: 各局面について、ウォームアップより前の初回の 1 回ずつの時間。局面数と同じ件数になる。初回の割り当てや分岐予測の冷えた状態を含む。
- warm: 各局面について 1 回ウォームアップしてから、`repeat` 回の時間。件数は局面数 × `repeat`。
- 集計: 盤サイズ・評価対象・段階ごとに、標本を昇順に並べ、最近傍順位法で p50・p95・p99 を求める（順位は `ceil(p × n)`）。max は最大値、mean は平均。
- throughput（`evaluations_per_sec`）: 標本の件数 ÷ 標本の合計時間（秒）。時計の分解能より短い合計時間は 0 とする。
- 値の扱い: 時間は実行環境に依存する参考値であり、期待値ではない。テストは件数・段階ごとの標本数・順序（p50 ≦ p95 ≦ p99 ≦ max）・有限性だけを検査する。
- 行の並び: 盤サイズ・評価対象・段階の順（固定）。

## hardware metadata

- `hardware_concurrency`（論理 CPU の数）・`platform`（OS 名）・`compiler`（コンパイラの名前と版）・`build_type`（`release` または `debug`、`NDEBUG` の有無）を JSON の `hardware` に書く。
- 基準と現在の hardware が違う時、絶対時間の比較は意味を持たない。CI の判定は、同じ runner で作った基準との相対比で行う。

## JSON 形式

- 形式名 `kadoka.hot_path_latency_profile`、版 1、`data_role` は `benchmark`。
- `rows` の 1 行: `board_size`・`metric`・`phase`（cold または warm）・`samples`・`p50_us`・`p95_us`・`p99_us`・`max_us`・`mean_us`・`evaluations_per_sec`。
- 判定の JSON は形式名 `kadoka.hot_path_regression`、版 1。`max_ratio`・`passed`・行ごとの `baseline_p95_us`・`current_p95_us`・`ratio`・`passed`、欠けた行の説明 `missing`。

## p95 regression の判定

- 比較するのは warm の p95 だけ。cold は初回の揺らぎが大きいため、判定に使わない。
- 現在の各行について、同じ盤サイズ・評価対象の基準の行と比べ、`ratio = 現在の p95 ÷ 基準の p95` を求める。`ratio` が上限比以下なら合格。
- 基準の行が無い行、または現在の計測に無い基準の行は、`missing` に書き、不合格にする（黙って通さない）。
- 基準の p95 が 0 以下の時は比べられないため、例外にする。上限比は 1 より大きく有限である必要がある。
- 絶対値の閾値は持たない。上限比だけが閾値であり、既定は `kDefaultP95MaxRatio`（1.5）。

## 使い方

```
kadoka_hot_path_latency_tool <corpus.json> <repeat> <profile.json> [<baseline.json> [<max_ratio>]]
```

- `corpus.json`: `evaluation/benchmark-corpus/benchmark_corpus_v1.json`。
- `repeat`: 1 局面あたりの warm の回数（1 以上）。
- `profile.json`: 作った profile の出力先。
- `baseline.json` を付けると、同じ runner で作った基準の profile と比べ、判定の JSON を標準出力へ書く。
- `max_ratio` を省略すると 1.5。
- 終了コード: 0 は成功（基準があれば全行合格）、1 以上は引数・入出力の誤り、3 は p95 の regression による不合格。

## 検査

- `ctest -j1 -R kadoka_hot_path_benchmark_tests` で、件数・段階ごとの標本数・順序・有限性・形式、判定の合格・不合格（固定の p95 値の合成報告）、欠けた行の検出、形式違いと不正な上限比の拒否、ツールの終了コード（基準なし 0・極小の基準で 3）を検査する。
- 時間の大小は検査しない（環境依存のため）。

## 未実装と次の作業

- games/sec（対局の速度）: 未実装。本 Issue の throughput は評価回数の毎秒で代える。対局の速度は、対局の生成と探索の計測の仕組みに依存するため、後続の Issue で扱う。Issue #99 の子 Issue #247 の内容は本作業では確認していない。
- 固定の局面 corpus は既存の `benchmark_corpus_v1.json` を使う。新しい corpus は作らない。
- 基準の profile（runner ごとの参照値）は、学習データや外部データと同じく、コミットしない。CI で同じ runner が作った基準との比で判定する。
