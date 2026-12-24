# Batched Neural Search（breadth-first の波と batch 推論）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

Batched Neural Search は、policy/value 推論が探索の律速になる構成で、1 葉ずつ推論する PUCT の代わりに、葉を「波」として同時に集めて 1 回の batch 推論にまとめる探索です（Issue #167、研究の参考は RMCTS の breadth-first 探索）。1 波は、PUCT 形の式で `wave_size` 個の葉を選び（同じ波の中では仮想訪問で同じ葉を避ける）、終局でない葉をまとめて推論し、展開と逆伝播を行います。実装は `src/kadoka_othello/batched_search.hpp` と `src/kadoka_othello/batched_search.cpp`、テストは `src/tests/batched_search_tests.cpp`（CTest 名 `kadoka_batched_search_tests`）です。推論器は合成の固定関数（`SyntheticPolicyValueNetwork`）だけを使い、学習は行いません。batch で推論しても 1 件ずつ推論しても、同じ探索は同じ結果になることをテストで確かめています。強さの比較（同じ network・同じ wall-clock での対局）と盤面ごとの実験は未了です。

## 状態

| 項目 | 状態 |
| --- | --- |
| batch 推論の境界（`PolicyValueNetwork`：batch・上限・fingerprint） | 実装・テスト済み |
| 合成の固定推論器（学習なし、呼び出し回数と局面数を数える） | 実装・テスト済み |
| posterior policy（prior × exp(4 · Q) の正規化） | 実装・テスト済み |
| breadth-first の波（選択・推論・展開・逆伝播） | 実装・テスト済み |
| 波の中の仮想訪問と衝突の計数 | 実装・テスト済み |
| 連続したノード格納（contiguous node storage）と子の連続配置 | 実装・テスト済み |
| deadline・cancel（波の境界で確認） | 実装・テスト済み |
| メモリ上限（`max_nodes`、超える展開の前に止める） | 実装・テスト済み |
| batch と 1 件ずつの推論で結果が一致する | テスト済み（6・8・10） |
| 推論の呼び出し回数の比較（wave 1 と wave 16） | テスト済み（合成データ） |
| PUCT（`wave_size = 1` 相当）との同じ時間での強さの比較 | **未了**（実対局が要る） |
| 6x6・8x8・10x10 での実験（計測） | **未了**（大規模な計測は範囲外） |
| 盤面の hardware profile ごとの採否記録 | **未了**（計測の後に記録する） |
| 学習済みの policy/value の接続 | 未実装（範囲外） |

最終確認日: 2026-12-24

## 範囲

- 範囲: 波の探索の仕組み、推論器の境界、posterior policy、deadline・cancel・メモリ上限、計測値、決定性。
- 範囲外: 学習データ、学習済みモデル、実対局による強さの測定、時間制御の本体、hardware ごとの採否。

## 構成

| 型・関数 | 役割 |
| --- | --- |
| `run_batched_search` | 探索の入口。盤面・手番・推論器・設定から、選んだ手と結果を返す |
| `PolicyValueNetwork` | batch で policy/value を返す推論器の境界（`evaluate_batch`・`max_batch_size`・`fingerprint`） |
| `SyntheticPolicyValueNetwork` | 盤面と手番のハッシュから決まる合成の固定関数。呼び出し回数と局面数を数える |
| `BatchedSearchConfig` | 試行上限・波の幅・探索係数・ノード上限・deadline・cancel |
| `BatchedSearchResult` | 選んだ手・根の合法手ごとの成績・計測値・止まった理由・推論器の版 |
| `BatchedSearchMetrics` | 試行数・衝突・波の数・推論回数・推論局面数・終局の葉・深さ・ノード数 |

## 探索の流れ

1. 根を 1 回推論して展開します（この推論も推論回数に数えます）。
2. 1 波で、試行を `wave_size` 回まで選択します。選択は `U = c · P · √N_親 / (1 + N_子)` を含む点数で、最大の子へ降ります。同じ波で選んだ経路には仮想訪問を入れ、価値の和には入れません（同じ葉を避けるため）。
3. 同じ波で同じ葉を選んだ試行は衝突として数え、逆伝播しません。
4. 終局の葉は推論せず、石差から手番側の価値（勝ち 1・引き分け 0.5・負け 0）にします。それ以外の葉は、波の全葉をまとめて 1 回の推論にします（推論器の上限を超えるなら chunk に分けます）。
5. 推論の結果で葉を展開します。子は合法手の順に連続して作り、prior は合法手の中で正規化します。子の手番は、相手に合法手があれば相手、無ければ同じ側（パス）です。
6. 葉の価値を経路の全ノードへ逆伝播し、仮想訪問を戻します。
7. 試行の上限・deadline・cancel・メモリ上限のいずれかで止まります。

## posterior policy

根の各手の posterior は、prior `P(a)` と平均価値 `Q(a)` から次で作り、合計 1 に正規化します。

```text
posterior(a) ∝ P(a) · exp(4 · Q(a))
```

`exp` は最大値を引いてから計算します。`Q` は根の手番側から見た平均価値で、未訪問の手は `0.5` として扱います。

## 止まった理由

| 値 | 意味 |
| --- | --- |
| `BudgetExhausted` | 試行の上限に達した |
| `Deadline` | 波の境界で deadline を過ぎていた |
| `Cancelled` | 波の境界でキャンセルが立っていた |
| `MemoryCap` | 展開で `max_nodes` を超えるため、その波の後で止めた（根の展開が入らない時も同じ） |
| `NoLegalMove` | 根に合法手が無く、探索しなかった |

## 決定性と batch の同値性

- 乱数は使いません。選択・展開・同点の扱いは、すべて合法手の順序とノードの追加順で決めます。
- 合成推論器は状態を持たず、同じ入力に同じ出力を返します。このため、batch で呼んでも 1 件ずつ呼んでも出力は一致します（テスト `test_batch_equals_sequential_outputs`）。
- 同じ波の幅の探索を、batch の推論器と 1 件ずつの推論器で走らせると、手・訪問数・価値・posterior・木の大きさが一致します（テスト `test_search_batch_matches_sequential_inference`）。推論回数だけが減ります。
- 波の幅を変えると探索は別のものになります（同じ試行数でも木の形が変わります）。基準の PUCT 相当は `wave_size = 1` です。

## 計測値

| 名前 | 意味 |
| --- | --- |
| `simulations` | 逆伝播まで済んだ試行数。根の訪問数と一致する |
| `collisions` | 同じ波で同じ葉を選んだ試行数（逆伝播しない） |
| `waves` | 波の数 |
| `inference_calls` | 推論器の `evaluate_batch` の呼び出し回数（根の展開を含む） |
| `inference_positions` | 推論器が評価した局面の総数 |
| `average_batch_size()` | `inference_positions ÷ inference_calls` |
| `terminal_leaves` | 終局の葉の数（推論していない） |
| `max_depth` | 選択が到達した最大の深さ |
| `node_count` | 木のノード数（根を含む） |

`simulations + collisions` は試行の上限と一致します（上限で止まった時）。根の子の訪問数の和は `simulations` と一致します。

## テスト

`src/tests/batched_search_tests.cpp` で次を確かめています（盤面は 6・8・10 の開始局面、推論器は合成データ）。

- batch と 1 件ずつの推論の出力が完全に一致する
- 合成推論器が同じ入力に同じ出力を返す
- batch と 1 件ずつの推論で、探索の結果と計測（推論回数を除く）が一致する
- 波の幅を広げると、推論回数が減り、平均 batch が 1 を超える
- 試行の数が合う（`simulations + collisions = 上限`、子の訪問数の和 = `simulations`）
- posterior と prior は合計 1、選ぶ手は訪問数が最大で合法手の中にある
- deadline・cancel は波の境界で止まり、根の推論だけが行われる
- メモリ上限で `MemoryCap` になり、ノード数は上限を超えない。上限が小さすぎる時は根を展開しない
- 合法手の無い根は推論せず `NoLegalMove` になる
- 不正な設定（試行 0・波 0・ノード上限 0）は `invalid_argument` で拒否する
- 同じ入力・設定なら結果が完全に一致する

## 未了

- PUCT（`wave_size = 1`）との同じ時間・同じ network・同じハードウェアでの対局比較。
- 6x6・8x8・10x10 での推論回数・nodes/sec・memory の計測と、hardware profile ごとの採否の記録。
- 推論器の実装（学習済みの policy/value）の接続。現状は合成の固定関数だけです。

## 関連

- Issue #167（本機能）。親は #152。関連は #115（Tuned Tree）・#96・#111・#112。
- `doc/tuned-tree.md`（PUCT 形の選択と Pure Tree の木の記憶）。
- `doc/pure-tree.md`（木の記憶と統計）。
- `doc/pure-monte-carlo.md`（`GumbelSequentialHalving` は #166、既定では無効）。
