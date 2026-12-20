# 探索の ablation と nodes/latency benchmark runner

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 固定 benchmark corpus（[固定 benchmark corpus](benchmark-corpus.md)）の各局面を、探索の機能のオン・オフ（ablation）で読み、「同じ深さの正しさ」と「同じ条件での実利（ノード数・経過時間）」を分けて比べる（Issue #189）。
- 状態: 3つの計測条件（fixed_depth・fixed_node・fixed_time）、置換表（TT）の on/off の比較、ノード数と経過時間の集計（p50/p95/p99 を含む）、機械可読な JSON 報告、回帰の閾値の判定、ctest での決定的な検査を実装済み。その他の比較対象（PVS・手の並べ替え など）は未実装で、報告に「未実装」として残す。Champion との比較 report は未実装。
- 最終確認日: 2026-12-20
- 関連文書: [固定 benchmark corpus](benchmark-corpus.md)（局面の集合）、[探索予算](search-budget.md)（ノード数・時間の上限）、[置換表](transposition-table.md)（TT の統計）。探索の根の入口は `search_root_fixed_depth`（`search_core`）を再利用する。
- 範囲: 一辺 6・8・10 の盤の corpus 全体（合計 88 局面）。TT の on/off、fixed_depth・fixed_node・fixed_time の3条件。
- 対象外: PVS・手の並べ替え・aspiration・parity ordering・exact threshold の比較（search_core に未実装）、Champion との強さの比較、学習・重み調整への接続、時間の値による正しさの検査。

## 計測条件

| 条件 | 上限 | 何を比べるか | 検査するか |
|---|---|---|---|
| fixed_depth | 深さ `depth` を1回読む | 同じ深さの値・最善手・ノード数 | 値と最善手が TT の有無で一致すること、ノード数が基準の倍率以内であること |
| fixed_node | 総ノード数 `max_nodes` の中で深さ1から反復深化 | 同じノード数で到達した完了深さ | 総ノード数が上限を超えないこと、平均完了深さの低下が閾値以内であること |
| fixed_time | 1局面の時間 `max_time_ms` の中で深さ1から反復深化 | 同じ時間で到達した完了深さ | 完了深さが上限の深さを超えないこと（時間の値は検査しない） |

- 反復深化は、各深さの完了した結果だけを採る。途中で止まった深さの値は使わない。
- fixed_node の残りのノード数は、完了した深さの使用量を引いて次の深さに渡す。
- fixed_depth と fixed_node は決定的（同じ入力なら同じノード数）。fixed_time だけは時計で結果が変わる。

## 集計と報告

- 局面ごとに `completed_depth`・`value`・`best_move`・`nodes`・置換表の参照数（`tt_probes`・`tt_hits`・`tt_cutoffs`）・繰り返しごとの経過時間（`latency_ns`）を残す。
- 条件ごとに、ノード数の総和と平均、`nodes_per_sec`（報告用）、経過時間の p50・p95・p99、TT のヒット率と打ち切り率、平均完了深さ、exact 解決数、exact annotation を持つ局面での最善手一致数を出す。
- 置換表が無い条件では、TT のヒット率・打ち切り率は空（null）にする。
- 未実装の比較対象は `unsupported_switches` に並べる。結果は作らず、偽の値を出さない。
- 報告の形式名は `kadoka.search_ablation_report`、版は 1。盤サイズごとの局面数を `positions_by_board_size` に書く。

## 閾値（回帰の判定）

- `max_nodes_ratio`（既定 1.05）: fixed_depth で、候補（tt_on）のノード数の総和が基準（tt_off）の何倍まで許されるか。
- `max_depth_drop`（既定 0.25）: fixed_node・fixed_time で、平均完了深さが基準より何深さまで下がってよいか。
- どちらもツールの引数（`--max-nodes-ratio`・`--max-depth-drop`）で変えられる。閾値を超えたら、ツールは終了コード 1 を返す。

## 使い方

```text
kadoka_search_ablation_tool --mode fixed_depth --depth 3 --out report.json
```

- `--mode` を省くと3条件すべてを走らせる。`--depth`・`--max-nodes`・`--max-time-ms`・`--repeats`・`--tt-entries` で条件を変える。
- 既定値は depth 3、max-nodes 200000、max-time-ms 50、repeats 3、tt-entries 65536。
- 出力は JSON。標準出力、または `--out` で指定したファイルへ書く。
- 報告ファイルは生成物として扱い、リポジトリにはコミットしない。

## 現時点の結果（参考）

既定の条件（depth 3・max-nodes 200000・全88局面）での集計。時間の値は環境で変わるため、ここでは掲げない。

| 条件 | 計測 | ノード数の総和 | 平均完了深さ |
|---|---|---|---|
| tt_off | fixed_depth | 50478 | 3.0 |
| tt_on | fixed_depth | 50476 | 3.0 |
| tt_off | fixed_node | 60202 | 3.0 |
| tt_on | fixed_node | 49702 | 3.0 |

- fixed_depth では、TT の有無で値と最善手は一致した（正しさの検査を通過）。TT のヒット率は 0.01% 程度で、この深さでは削減がほぼ無い。
- fixed_node では、同じノード数で TT ありの方が深い完了深さに届きやすい。ただし平均完了深さは両方とも 3.0 で、この corpus・この上限では差は深さに出ない。

## 検査

- `test_fixed_depth_is_deterministic`: 同じ入力で、ノード数・値・最善手が一致する。
- `test_tt_ablation_keeps_values`: TT の有無で値と最善手が一致し、TT ありだけ参照が起きる。
- `test_fixed_node_budget`: 上限0なら何も完了しない。上限内で総ノード数が上限を超えない。
- `test_fixed_time_runs`: 時間の条件でも件数と完了深さの上限を検査する（時間の値は見ない）。
- `test_report_format`: 報告の形式名・版・条件名・未実装の機能・局面ごとの欄を含む。
- `test_regression_threshold`: 閾値の境界を判定する。

## 未実装と次の作業

- PVS・手の並べ替え・iterative deepening の on/off・aspiration・exact threshold・parity ordering の比較は、対応する探索機能の実装後に `AblationSwitch` と `unsupported_switches` を更新する。
- Champion との強さの比較 report は、対戦結果の入力が定まってから作る。
- re-search count・alpha-beta の cutoff rate は、PVS や cutoff の統計を探索側が出すようになってから報告に加える。現在は報告に出していない。
