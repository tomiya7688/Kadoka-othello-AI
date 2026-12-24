# 非学習の手の並べ替え（Move Ordering）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 反復深化探索（`strong_search`）の alpha-beta で、良い手を先に読んで枝刈りを早く効かせ、読むノード数を減らす。並べ替えは学習済みの値を使わず、盤面と手番だけから決める。
- 状態: 実装済み（置換表の最善手・前の反復の PV・角・相手のパス・相手の合法手数の少なさ・history heuristic・killer heuristic（どちらも既定は無効の optional）、合成の ML prior 接続（`use_prior`、既定は無効）、浅すぎる置換表の件の最善手を除外する stale filter（`stale_tt_filter`、既定は無効）、設定の切り替え、統計、テスト）。並べ替え全体の既定は無効。探索の値・根の最善手は有効・無効、history・killer・prior・stale filter の有無で変わらない。X/C の文脈判定と MC prior は未実装。学習済みの ML prior は接続していない（合成の固定関数だけ）。
- 最終確認日: 2026-12-24
- 親ページ: [設計書の目次](README.md)
- 関連機能・ADR: [置換表](transposition-table.md)、[mobility 特徴量](mobility-features.md)、[強い教師（反復深化探索）](teacher-label.md)。Issue #184（親 #93・根 #76）

## 背景と範囲

- 解決する問題: alpha-beta は、最初に読んだ手で枝刈りが起きるほど速い。手の並びが悪いと、枝刈りまでに多くの手を読んでしまう。
- 対象: `strong_search` の固定深さ alpha-beta（`negamax_fixed_depth`）の内側のノード（根の手の並びは変えない）。盤面の一辺が 6・8・10 の盤面。
- 対象外: X/C マスの文脈判定、学習済みの重み、`EvaluatorAI` への接続、時間制御との統合。

## 要件

- 利用者が達成すること: 並べ替えの有無で、各深さの根の値・根の最善手が変わらない。読むノード数だけが減る。
- 機能要件:
  - 並べ替えの設定（有効・置換表の最善手・PV・角・相手のパス・相手の合法手数）を切り替えられる。既定は無効。
  - 置換表の最善手、無ければ前の反復の PV の手を、合法手にある時だけ先頭に置く（衝突・古い件の手は使わない）。
  - 残りの手は、角・相手のパス・着手後の相手の合法手の少なさの点数で、高い順に読む。同点は生成順。
  - 枝刈りの統計（枝刈りの回数・最初の手での枝刈り・読んだ順の番号の合計）と、並べ替えの計算量（点数を求めた手の数）を取れる。
  - history heuristic と killer heuristic を、既定無効の optional として切り替えられる（`use_history`・`use_killer`）。どちらも並べ替え全体の `enabled` が真の時だけ効く。
  - history・killer の状態は1回の探索の中だけで持つ。永続的な学習 parameter は作らない。
- 品質要件・制約:
  - 永続的な学習 parameter を作らない。並べ替えの点数は局面評価の値（`weighted_static_evaluation`）と別物にする。
  - 並べ替えは探索量だけを変える。根の値・根の最善手は変えない（根の並びは従来のまま）。
  - 無効時は従来と同じノード数・同じ結果になる。

## 設計

### 構成要素と責務

| 要素 | 場所 | 責務 |
|---|---|---|
| `MoveOrderingConfig` | `src/kadoka_othello/move_ordering.hpp` | 並べ替えの有効化と要素ごとの切り替え |
| `OrderingStats` | 同上 | 点数計算の回数と枝刈りの統計 |
| `order_moves` | `src/kadoka_othello/move_ordering.cpp` | 置換表・PV の手を先頭にし、残りを点数順に並べる |
| `record_cutoff` | 同上 | 枝刈りが起きた時の統計を書く |
| `negamax_fixed_depth` / `run_iterative_deepening` | `src/kadoka_othello/strong_search.*` | 並べ替えを内側のノードに適用し、PV の手順を子へ渡す |

### 点数（非学習）

- 先頭の手: 置換表の最善手（`use_tt_move`）、無ければ前の反復の PV の先頭の手（`use_pv_move`）。合法手にある時だけ使う。
- 残りの手の点数（高いほど先）:
  - 角（四隅）: +10000（`use_corner`）
  - 着手後に相手の合法手が 0（相手をパスさせる）: +5000（`use_forced_pass`）
  - 着手後の相手の合法手数: `(マス数 - 相手の合法手数) × 10`（`use_mobility`）。相手の選択肢が少ない手ほど高い。
- 相手の合法手数は `mobility::move_mobility`（`mobility_features`）から得る。定義を重複させない。
- 同点は生成順（安定な順序）。並べ替えは同じ入力に対して同じ結果になる。

### history・killer heuristic（optional、既定は無効）

- 状態 `SearchHeuristics`（`strong_search::SearchCounter::heuristics` に持つ）。1回の探索（1つの worker・根の手ごと）の中だけで使い、他のスレッドと共有しない。
- 更新（枝刈りを起こした手に対して、`record_cutoff_heuristics`）:
  - history: その手のマスの履歴点に、残り深さの2乗を足す。履歴点が `kHistoryLimit`（4096）を超えたら、全マスの履歴点を半分にする（固定の上限で減衰）。整数だけで計算する。
  - killer: 残り深さごとに直近2個を覚える（`kMaxKillerDepth` = 64 未満の深さだけ）。先頭と同じ手なら変えず、違えば先頭を2番目へ送って、この手を先頭にする。
- 加点（残りの手の点数に足す。先頭の手〔置換表・PV〕は変えない）:
  - history（`use_history`）: 履歴点 / 8。最大 512。
  - killer（`use_killer`）: 同じ残り深さの killer の手なら +3000。角（+10000）・相手のパス（+5000）より小さい。
- 有効にしても根の値・根の最善手は変わらない（並べ替えは探索量だけを変える）。`enabled` が偽の時は、`use_history`・`use_killer` を真にしても従来と同じノード数になる。

### ML prior（合成・接続の経路のみ、既定は無効）

- 目的: 将来の学習済み prior を差し込む経路を先に作る。今回の値は学習済みの重みではなく、盤面と手だけから決まる固定の関数 `synthetic_prior_score` である。
- 点数（残りの手の点数に加える。先頭の手〔置換表・PV〕は変えない）:
  - 辺（角以外）の手: +300。
  - 角の隣の斜め（X 打ち）の手: -300。
  - それ以外: 0。
- 切り替え: `MoveOrderingConfig::use_prior`（既定は偽）。`enabled` が偽なら効かない。
- 学習データは使わず、リポジトリにも学習の重みを入れない。

### stale TT filter（浅すぎる置換表の件の手を使わない、既定は無効）

- 置換表の件の深さ `d_entry` が、今回の探索の残り深さ `d_search` より浅すぎる時、その件の最善手を並べ替えの先頭に使わない。
- 判定: `stale_tt_filter` が真で、`d_search > d_entry + stale_tt_depth_gap`（既定 4）の時だけ除外する。偽なら従来どおり。判定は `is_tt_move_trusted`。
- 用途の分離: 置換表の値による打ち切りは、従来どおり残り深さが一致する件だけで行う。この filter は並べ替えの手だけに効き、打ち切りには関係しない。

### PV の受け渡し

- 前の反復（深さ d-1）の PV を `previous_pv` として保持する。
- 根の手が PV の先頭と一致する時、その子の節へ PV の残りを渡す。子の節では、同じ手が一致する時だけさらに下へ渡す（一致しなくなったら渡さない）。
- 渡した PV は並べ替えの先頭の手にだけ使い、値の計算には使わない。

## 動作フロー

1. `run_iterative_deepening` が深さ d ごとに、根の手を従来の並び（前の最善手を先頭）で読む。根の手ごとに、PV の一致する手順を子へ渡す。
2. `negamax_fixed_depth` で、並べ替えが有効なら、置換表の件（残り深さが一致しない件でも最善手は使う）と PV の手から先頭を決め、残りを点数順に並べる。
3. alpha-beta で読む。枝刈りが起きたら、読んだ順の番号を統計に書く。
4. 深さごとの結果（根の値・最善手・PV・ノード数）を従来どおり記録する。

## インターフェース

```cpp
struct MoveOrderingConfig { bool enabled; bool use_tt_move; bool use_pv_move; bool use_corner; bool use_forced_pass; bool use_mobility; bool use_history; bool use_killer; bool use_prior; bool stale_tt_filter; uint32_t stale_tt_depth_gap; };
struct OrderingStats { uint64_t scored_moves, ordered_nodes, cutoff_nodes, first_move_cutoffs, cutoff_index_sum; };
struct SearchHeuristics { size_t board_size; vector<long long> history; vector<array<optional<Position>, 2>> killers; };
std::vector<Position> order_moves(board, side, legal, config, tt_move, pv_move, stats*, const SearchHeuristics* heuristics = nullptr, size_t depth = 0);
void record_cutoff_heuristics(SearchHeuristics* heuristics, board, move, depth);
long long synthetic_prior_score(board, move);   // 合成 prior（固定関数）
bool is_tt_move_trusted(config, entry_depth, search_depth);   // stale filter の判定
strong_search::StrongSearchOptions::ordering   // 既定は無効
strong_search::run_iterative_deepening(state, options, table*, ordering_stats*);
```

- 統計を渡せば、並べ替えが無効でも枝刈りの統計は数える（比較の基準を取るため）。

## 計測

- 指標: 根の並び（変えない）、最初の手での枝刈り率（`first_move_cutoffs / cutoff_nodes`）、枝刈りの位置（`cutoff_index_sum / cutoff_nodes`）、読んだノード数の削減率、並べ替えの計算量（`scored_moves`）と時間。
- 計測の仕方: 固定 seed の合成局面（標準初期局面から乱数で 40 手進めた局面）6 局を、深さ 3 と深さ 4 で反復深化する。

## ベンチ（測定の記録）

測定は合成局面 6 局（seed 11〜16、40 手目まで）で行った。時間は環境の影響を受けるため、比較はノード数を主に見る。

| 深さ | 置換表 | 並べ替え | 総ノード数 | 最初の手の枝刈り率 | 枝刈りの平均位置 | 並べ替えの点数計算 | 時間(ms) |
|---|---|---|---|---|---|---|---|
| 3 | なし | 無効 | 4237 | 41.6%（190/457） | 2.61 | 0 | 29.8 |
| 3 | なし | 有効 | 3413 | 56.3%（269/478） | 1.14 | 6595 | 80.8 |
| 3 | あり | 無効 | 3797 | 46.5%（234/503） | 2.15 | 0 | 21.5 |
| 3 | あり | 有効 | 3237 | 56.8%（287/505） | 1.06 | 6546 | 71.1 |
| 4 | なし | 無効 | 23424 | 53.1%（1085/2044） | 1.93 | 0 | 82.0 |
| 4 | なし | 有効 | 17621 | 62.7%（1197/1910） | 0.87 | 32073 | 268.1 |
| 4 | あり | 無効 | 15160 | 65.2%（1132/1735） | 1.25 | 0 | 49.2 |
| 4 | あり | 有効 | 13567 | 71.3%（1189/1667） | 0.65 | 25458 | 184.1 |

- ノード数の削減: 深さ 3 で 19%（置換表なし）・15%（あり）、深さ 4 で 25%（なし）・11%（あり）。
- history・killer（置換表なし。並べ替えの有効（enabled）を基準にした増減。合成局面 6 局、seed 11〜16、40 手目まで）:

| 深さ | 並べ替え | 総ノード数 | 並べ替え（enabled のみ）比 | 並べ替えなし比 |
|---|---|---|---|---|
| 3 | 有効（既定の要素） | 3413 | 基準 | -19.4% |
| 3 | + history | 3351 | -1.8% | -20.9% |
| 3 | + killer | 3158 | -7.5% | -25.5% |
| 3 | + history + killer | 3132 | -8.2% | -26.1% |
| 4 | 有効（既定の要素） | 17621 | 基準 | -24.8% |
| 4 | + history | 17054 | -3.2% | -27.2% |
| 4 | + killer | 16287 | -7.6% | -30.5% |
| 4 | + history + killer | 15748 | -10.6% | -32.8% |

- history・killer を足しても、各深さの根の値（全根の手の値）は並べ替えなしと一致した。この測定の数値は期待値ではなく、局面と深さでの記録である。時間は測っていない（点数計算の分だけ増える）。
- 時間は並べ替えの点数計算（各ノードで着手後の相手の合法手数を求める）の分だけ増える。並べ替えは既定で無効のため、既存の探索の速度は変わらない。点数計算の軽量化は未解決事項。

## 検証

- テスト: `src/tests/move_ordering_tests.cpp`（CMake の `kadoka_move_ordering_tests`）
  - 並べ替えは合法手の並べ替えで、合法な置換表の手を先頭にし、合法でない手を無視する。
  - 角だけの設定で、合法な角の手が先頭になる。
  - 相手のパスだけの設定、相手の合法手数だけの設定で、それぞれの性質を満たす手が先頭になる。
  - PV の手は、置換表の手が無い時に先頭になり、置換表の手がある時はそれが優先される。
  - 並べ替えの有無で、各反復の最善手と根の全手の値が一致する（置換表あり・なし）。
  - 並べ替えありの合計ノード数が並べ替えなし以下で、統計が記録される。
  - 無効の設定は既定と同じノード数・最善手になる。
  - killer は同じ深さの時だけ先頭に来る。history は記録した手が先頭になり、状態が無い時は生成順のまま。履歴点は上限を超えず、同じ記録の列は同じ状態になる。
  - history・killer を有効にしても、各深さの根の値・根の最善手が変わらない（置換表あり・なし）。
  - history・killer の設定を付けても `enabled` が偽なら、既定と同じノード数・最善手になる。
  - 合成 prior だけを有効にすると、点数が高い順（同点は生成順）に並ぶ。prior も他の加点も無ければ生成順のまま。同じ入力は同じ並びになる。
  - 合成 prior の値: 内側は0、辺は正、X 打ちは負。
  - stale filter の判定: 既定では常に信用し、有効なら深さの差が許容値を超えた件を信用しない。

## 失敗時・運用

- 並べ替えは既定で無効。有効化は呼び出し側が `MoveOrderingConfig::enabled` を立てる。
- 置換表の件の手・PV の手が合法手に無い時は使わない（衝突・古い件への対策）。

## 未解決事項

- MC（selective Monte Carlo）prior の接続は未実装。
- 学習済みの ML prior の接続は未実装（合成の固定関数だけを接続した）。
- 壁時計での強さ比較（no TT / TT only / TT + classical ordering / TT + ML prior / TT + ML + MC prior）は未実施。今回のテストはノード数と値の一致だけを確かめる。
- X/C マスの文脈判定（角の占有状況に応じた危険度）。
- 点数計算の軽量化（着手ごとの相手の合法手数の計算をまとめる、または葉に近い節では省く）。
- 並べ替えを既定で有効にするかどうか（時間の比較を見てから決める）。

## 関連資料

- 実装: `src/kadoka_othello/move_ordering.*`、`src/kadoka_othello/strong_search.*`
- テスト: `src/tests/move_ordering_tests.cpp`（CMake の `kadoka_move_ordering_tests`）、`src/tests/strong_search_tests.cpp`
- 関連: [置換表](transposition-table.md)、[mobility 特徴量](mobility-features.md)、[強い教師（反復深化探索）と教師の品質](teacher-label.md)
