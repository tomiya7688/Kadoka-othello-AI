# Selective Monte Carlo（初期均等 sampling と候補絞り込み）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 候補手を早く観測し、有望な手へ計算資源を寄せる選択層を、Pure Monte Carlo の配分方式として実装する（#89。親は #75）。
- 方式: まず全合法手へ均等に `initial_visits` 回ずつ playout する（初期均等 sampling）。その後、残った候補へ段階ごとに playout を足し、絞り込み policy（`TopK` か `ConfidenceBound`）で候補を減らす。
- adaptive 配分（#90）: `selective_adaptive` を有効にすると、絞り込みの各段階で残った候補へ与える playout 数を、探索の最低保証・最良に近い候補への追加・1候補への誤集中の guard で決める。既定は無効（従来どおり全残存候補へ `initial_visits` 回ずつ）。
- 既定: 無効。`PureMonteCarloConfig::allocation` の既定は `RoundRobin` のままで、既存の挙動は変えない。
- 決定性: `seed` と `max_simulations` が同じなら、同じ候補別の成績と同じ手になる。
- 状態: 実装済み（`src/selective_allocation.cpp`、`src/pure_monte_carlo.cpp`）。テストは `kadoka_pure_monte_carlo_tests` にある。
- 最終確認日: 2026-12-25

## 目的と位置付け

純粋モンテカルロ（`doc/pure-monte-carlo.md`）は、全合法手へ round-robin で同じ数だけ playout する。Selective MC は、この配分の代わりに次の二段で配分する。

1. 初期均等 sampling：全合法手を最低1回は観測する。
2. 絞り込み：残った候補へ playout を足し、成績の悪い候補を段階的に捨てる。

playout 基盤（`playout::run_random_playout`、`PlayoutStats`）と、最良手の選択（`select_best_candidate`）は既存のものを使う。新しく作るのは、絞り込みの判断（`selective_allocation`）と、段階の進め方（`PureMonteCarloAI::search` の分岐）だけである。

## 設定

| フィールド | 既定 | 意味 |
| --- | --- | --- |
| `allocation` | `RoundRobin` | `SelectiveNarrowing` にすると Selective MC を使う |
| `selective_policy` | `TopK` | 絞り込み方式（`TopK` か `ConfidenceBound`） |
| `selective_initial_visits` | 4 | 初期均等 sampling で各候補へ与える playout 数。各段階でも残った候補へ同じ数を与える。1 以上 |
| `selective_min_survivors` | 2 | 残す候補数の下限。1 以上 |
| `selective_confidence_z` | 1.96 | `ConfidenceBound` の信頼区間の係数。0 以上の有限値 |
| `selective_adaptive` | `false` | `true` にすると、段階ごとの割り当てを adaptive に決める（下記「adaptive 配分」） |
| `selective_exploration_floor` | 1 | adaptive の時、残った候補へ段階ごとに必ず与える最低 playout 数。1 以上 |
| `selective_close_extra` | 2 | adaptive の時、最良に近い候補（上限が残りの最良の下限以上）へ追加する playout 数。0 以上 |
| `selective_max_share` | 0.5 | adaptive の時、1段階の合計に対して1候補が占めてよい割合の上限。0 より大きく 1 以下 |

不正な値（`selective_initial_visits` か `selective_min_survivors` が 0、`selective_confidence_z` が負か非有限）は、`SelectiveNarrowing` の時だけ `std::invalid_argument` で拒否する。`selective_adaptive` が有効な時は、`selective_exploration_floor` が 0、または `selective_max_share` が (0, 1] の外なら同様に拒否する。

## 処理の流れ

1. 合法手が1つなら playout を省略する（既存の規則と同じ）。
2. 試行上限（`max_simulations`）が候補数未満なら、全合法手の最低観測を保てないので round-robin へ戻す。
3. 初期均等 sampling：全候補を round-robin で `initial_visits` 回ずつ打つ。期限が早ければ途中で止まる。
4. 絞り込み（段階）：残った候補へ `initial_visits` 回ずつ playout を足す。その後、`selective_allocation::narrow_survivors` で残す候補を決める。残す数が下限を下回る時は絞らず、次の段階へ進む。残った数が下限以下になったら絞り込みを止める。
5. 残った候補で残りの予算（期限か試行上限）を使い切る。
6. 最後に残った候補の中から `select_best_candidate` で手を選ぶ。

## adaptive 配分（#90）

`selective_adaptive` が有効な時、絞り込みの各段階で残った候補へ与える playout 数を `selective_allocation::adaptive_stage_visits` で決める。

1. 残った候補の下限（`ConfidenceBound` と同じ正規近似）の最大値を基準にする。
2. 各残存候補へ `selective_exploration_floor` 回を与える（探索の最低保証）。
3. 上限が基準以上の候補（最良に近い候補）へ、さらに `selective_close_extra` 回を加える（近い候補への追加資源）。
4. 段階の合計の `selective_max_share` 割合（切り上げ）と、探索の最低保証の大きい方で、1候補の割り当てを頭打ちにする（1候補への誤集中の guard）。

割り当ては段階の上限として働き、期限と試行上限は従来どおり playout ごとに確認して止まる。そのため試行数の合計は、常に予算と一致する。初期均等 sampling は変えず、adaptive は絞り込みの段階だけに効く。

## 絞り込み policy

| 方式 | 残す候補 | 下限を割る時 |
| --- | --- | --- |
| `TopK` | 成績の順（勝率 → 平均石差 → 試行数 → 添字）で上位の半分（切り上げ） | 半分が下限を割るなら絞らない |
| `ConfidenceBound` | 勝率の上限が、残った候補の中の最大の勝率の下限以上である候補 | 残す数が下限を割るなら絞らない |

勝率の区間は正規近似を使う。標準誤差は `sqrt(p(1-p)/n)` で、下限は `max(0, p - z·se)`、上限は `min(1, p + z·se)` とする。試行数 0 の候補は、下限 0、上限 1 とする。

`TopK` の順序は `gumbel_allocation::halve_survivors` と共有する。

## 不変条件

- 初期均等 sampling が完了した場合、全合法手は `initial_visits` 回ずつ観測される。
- 試行数の合計は `total_playouts`、候補別の試行数の合計と一致する。
- `max_simulations` を指定した時、試行数の合計はその値と一致する（絞り込みの途中で尽きても超えない）。
- 最後に選ばれる手は、最後まで残った候補の中にある。

## 診断

`inspect` は `Selective` の時だけ次の診断を追加する。既定の round-robin の診断は変えない。

| キー | 値 |
| --- | --- |
| `allocation` | `selective_narrowing`。試行上限が候補数未満などで round-robin に戻した時は `round_robin_fallback` |
| `selective_policy` | `top_k` か `confidence_bound` |
| `selective_initial_visits` | 初期 playout 数 |
| `selective_min_survivors` | 残す候補数の下限 |
| `selective_stages` | 絞れた段階の数 |
| `selective_final_candidates` | 最後まで残った候補数 |
| `selective_adaptive` | `true` か `false` |
| `selective_exploration_floor` | adaptive の時の最低保証（adaptive の時だけ） |
| `selective_close_extra` | adaptive の時の追加分（adaptive の時だけ） |
| `selective_max_share` | adaptive の時の割合の上限（adaptive の時だけ） |
| `selective_max_stage_visits` | adaptive の時、1段階に1候補へ与えた playout 数の最大（guard の確認用） |

候補別の playout 数は、既存の `candidate` 診断（`playouts=`）で記録する。
## 検証

- 合成局面（6・8・10 の盤面）で、初期均等 sampling が全候補へ同じ回数を与えること。
- `TopK` が上位の半分を残し、下限を割る時は絞らないこと。
- `ConfidenceBound` が、上限が最良の下限を下回る候補だけを捨てること。
- 試行数の合計が上限と一致し、絞れた段階数と最後まで残った候補数が記録されること。
- 同じ seed と予算で、同じ結果になること。
- 試行上限が候補数未満の時は round-robin へ戻ること。
- 不正な設定を拒否すること。
- adaptive：残存候補へ floor を与え、最良に近い候補へ extra を与えること（`{3,1}` の例）。
- adaptive：1候補の割り当てが `max_share` で頭打ちになり、floor は残ること（`{7,1,1}` の例）。
- adaptive：試行数の合計が上限と一致し、同じ seed で同じ結果になること。
- adaptive：floor 0 と範囲外の `max_share` を拒否し、無効時は方針の値を見ないこと。

テストは `src/tests/pure_monte_carlo_tests.cpp` にある。

## 未了（本 Issue の範囲外）

- 子 Issue #229・#230 は本実装の対象外。
- 対局用の profile と CLI からの指定は、まだ用意しない（既定は無効のまま）。
- 時間制限のみの時は、段階の大きさが固定（`initial_visits` 回。adaptive でも割り当ての上限）のため、予算に比例した段階数にはならない。
- 期限は壁時計で測るため、テストは試行上限（`max_simulations`）を決定的な時計として使う。時計を差し替える仕組みは入れない。
- adaptive の既定値（floor 1、extra 2、max_share 0.5）は合成局面で動くことだけを確認した。強さの比較（対局評価）は、本 Issue の範囲外。

## 関連

- [Pure Monte Carlo AI](pure-monte-carlo.md)
- [SearchBudget / SearchDeadline](search-budget.md)
