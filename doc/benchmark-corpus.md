# 固定 benchmark corpus（benchmark corpus）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: Evaluate の回帰と ablation だけに使う、固定の局面集（benchmark corpus）を定める。局面の分類・期待 feature・期待 move 集合・exact annotation を、盤から再計算して一致することまで検査する（Issue #187）。
- 状態: 生成（seed 固定の random playout）、分類の定義、期待値の再計算、exact annotation（一辺 8 以下・空きマス 12 以下）、機械可読な JSON、ctest での検査、training 投入の除外（DataRole::Benchmark）と、軽量な学習レシピ（10x10 の Dataset Recipe）からの除外（盤と手番の一致・識別子の一致で拒否）を実装済み。
- 最終確認日: 2026-12-23
- 関連文書: [standard ExactSolver 契約](exact-solver.md)（exact annotation の値）、[中盤評価器](midgame-evaluator.md)（評価の比較対象）、[データ役割（DataRole）](artifact-envelope.md)（Benchmark 役割の定義）。
- 範囲: 一辺 6・8・10 の盤で、分類ごとに 2 局面（一辺 10 は exact 分類を除く 14 分類）。合計 88 局面。
- 対象外: 外部の棋譜・実対局の局面（コミットしない）、学習データ、weight の調整、10x10 の exact 値、分類の閾値の最終調整。

## 局面の作り方

- 盤は標準の開始局面から、seed 固定の random playout で作る。seed は `kCorpusSeed`（一辺ごとに派生させる）。乱数は SplitMix64 を使い、同じ seed なら環境に依らず同じ列になる。
- playout の各局面について、`compute_tags` で分類を求める。まだ枠が空いている最初の分類に入れる。枠は盤サイズと分類ごとに 2 件。
- 同じ盤と手番の局面は 1 度だけ使う。枠が `kMaxPlayouts`（20000）までに埋まらなければ生成は失敗する。
- 出典は `generated` 固定。playout の seed・番号・手数を provenance に残す。

## 分類と定義

分類の定義は `compute_tags` だけが持つ。下表は盤と手番（side）から決まる。

| 分類 | 定義（要点） | 一辺 10 |
| --- | --- | --- |
| opening_representative | 空きマスが 70% 以上 | 有 |
| mobility_trap | 手番側の合法手が 1 か 2 | 有 |
| potential_mobility | 相手の石に隣接する空きマスが一辺以上 | 有 |
| frontier_heavy_midgame | 空きマス 25% 以上 70% 未満、石の 2/3 以上が空きマスに接する | 有 |
| corner_access | 手番側に隅への合法手がある | 有 |
| corner_sacrifice | 手番側の合法手が 1 つ以上あり、すべて空き隅の X/C 打ち | 有 |
| x_square_safe / x_square_unsafe | X 打ちの合法手があり、対応する隅が埋まっている / 空いている | 有 |
| c_square_safe / c_square_unsafe | C 打ちの合法手があり、対応する隅が埋まっている / 空いている | 有 |
| edge_structure | 隅以外の辺に石が 4 つ以上 | 有 |
| stable_edge | 埋まった隅と、その隅の両隣の辺の 1 マスが同じ色 | 有 |
| forced_pass | 手番側に合法手が無く、相手には有る | 有 |
| multi_region_parity | 空きマスが 4 近傍で 2 つ以上の領域に分かれる | 有 |
| exact_small_empties | 一辺 8 以下で空きマスが 12 以下 | 無 |

## 期待 feature と安全手

- `feature`: 手番側と相手の合法手数（相手は手番を替えて数える）、隅の石の数、`relation`（`side_ahead`・`opponent_ahead`・`even`）。
- `move_split`: 手番側の合法手を、安全手と危険手に分ける。危険手は「空いたままの隅に対する X 打ち・C 打ち」だけ。隅への手と、それ以外の手は安全手とする。この定義は静的な簡略化であり、実際の戦術的な安全性（読みの結果）とは区別する。

## exact annotation

- 一辺 8 以下で、空きマスが `kExactEmptiesLimit`（12）以下の局面に必ず付ける。それ以外は `null`。
- `BitboardExactSolver` で解き、`exact` でなければ生成を失敗させる（ノード上限での打ち切りを corpus に入れない）。
- 値は手番側視点の `wdl`（win・draw・loss）と石差、最善手集合（盤のマス順）、solver 名と版（`kadoka-bitboard-exact` の版）。solver の版が上がれば、corpus を作り直す。

## ファイル形式

- 正本: `evaluation/benchmark-corpus/benchmark_corpus_v1.json`。1 局面を 1 行で書く JSON。
- 先頭に `format`（`kadoka.benchmark_corpus`）・`version`・`data_role`（`benchmark`）・`training_allowed`（`false`）・生成条件を書く。
- 局面の項目: `id`・`category`・`board_size`・`side`・`rows`（. 空き・B 黒・W 白）・`tags`・`feature`・`safe_moves`・`unsafe_moves`・`exact`・`provenance`・`reason`。
- ID は `bench-<一辺>x<一辺>-<分類>-<番号 2 桁>`（例: `bench-8x8-corner_access-01`）。
- 再生成: `kadoka_benchmark_corpus_tool evaluation/benchmark-corpus/benchmark_corpus_v1.json` で書き出す。

## データ分離

- 役割は `DataRole::Benchmark`。学習・調整（Training・Tuning）には投入しない。
- `benchmark_role_assignment` で ID の集合を作り、`check_role_disjoint` に渡すと、学習の対局と ID が重なった時に拒否される（テストで確かめる）。
- `training_allowed` が `true` の corpus は読まない。
- 学習レシピ（`src/misere/dataset_recipe.hpp` の `build_lightweight_dataset`）は、`make_benchmark_exclusion` で作った除外の集合を受け取る。入力の各局の盤サイズ・手番・盤面が benchmark の局面と一致すれば、または局の識別子（game_key）が benchmark の ID と一致すれば、`dataset.benchmark_leak` で拒否する。除外の集合を渡さない既定の呼び出しは、従来どおり除外しない。
- 盤の一致で判定するため、ID が違っても同じ局面は拒否される。手番が違う同じ盤は、別の局面として通す。

## 検査（ctest）

`kadoka_benchmark_corpus_tests` が次を確かめる。

1. 同じ seed から、同じ直列化結果になる（決定性）。
2. 固定ファイルが、生成結果と 1 バイトも違わない（ファイルの更新漏れを防ぐ）。
3. ファイルを読み直すと、直列化の結果が元に戻り、契約を満たす。
4. 盤サイズは 6・8・10 の 3 種で、exact annotation は一辺 8 以下・空きマス 12 以下の局面だけにある。
5. tags・feature・安全手・危険手・exact・ID・枠の件数を改ざんすると拒否される。
6. 学習に使えると書かれた corpus と、形式名の違う corpus を読まない。
7. corpus の ID を学習の対局に入れると、役割の検査で拒否される。
8. 学習レシピで、benchmark の局面（盤と手番）や識別子が入力に含まれると拒否される。無関係な benchmark（盤が 1 マス違う・手番だけ違う）では結果が変わらない（`kadoka_misere_dataset_recipe_tests`、合成データで決定的に確かめる）。

## 未実装・未完了

- 学習レシピ（軽量な Dataset Recipe）は、benchmark の局面・識別子を入力から外す検査を持つ（上記）。ただし、この検査は呼び出し側が除外の集合を渡したときに働く。既定の呼び出しでは除外を行わないため、学習の実行経路（CLI など）から必ず benchmark の集合を渡す接続は、別の作業で行う。
- 盤面の検査は 10x10 のレシピ（`misere` の軽量 Dataset）の入力だけに効く。6x6・8x8 の benchmark は、その盤サイズのレシピが無いため対象外。
- 10x10 の exact 値は求めない（標準 exact solver は一辺 8 まで）。
- 分類の閾値（70%・25%・4 個など）は初版の値であり、評価の回帰結果を見て見直す余地がある。
