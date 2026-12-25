# Hyper Fast の差分盤面 runtime（incremental board と合法手キャッシュ）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: Hyper Fast 向けに、候補手ごとの盤面の差分更新（コピーを増やさない）と、合法手キャッシュの差分更新を行う runtime を定める（Issue #98）。
- 状態: 差分盤面（`IncrementalBoard`）、取り消し、合法手キャッシュ、固定長の候補バッファ（`CandidateBuffer`・`collect_candidates`）、1手読みの直接選択、割り当て 0 回の検査、fixture と benchmark を実装済み。既定の挙動（既存の盤面・合法手の関数）は変えていない。
- 最終確認日: 2026-12-25
- 関連文書: [mobility 評価](mobility-features.md)（相手の合法手数の基準）、[Hyper Fast 系の親 Issue #78](ai-family-catalog.md)、[Kadoka Othello AI Architecture](architecture.md)。
- 範囲: 一辺が 4〜10 の偶数の正方盤（6・8・10 を主対象とする）。実装は `src/kadoka_othello/hyper_fast_runtime.{hpp,cpp}`、検査は `src/tests/hyper_fast_runtime_tests.cpp`。
- 対象外: 探索（深さ付きの読み）、学習済み評価との接続、AI 本体（IAIEngine）への接続、子 Issue #244〜#246 の内容（差分の feature 更新、pass/reset、fuzz、free list、package）、速度の最適化の完了。

## 背景と範囲

- 解決する問題: 既存の `rules::flips_for_move` や `mobility::move_mobility` は、候補手ごとに盤面を copy して結果を求める。copy は heap の確保を伴い、latency を重視する Hyper Fast では 1手ごとの割り当てが問題になる。
- 対象: 盤面の差分更新、取り消し、合法手のキャッシュ、1手ごとの割り当て回数の確認、rules との一致の検査。
- 対象外: 盤面の copy を全面的に置き換える既存 API の変更。既存の `Board` と `rules::` の関数は変更しない。

## 設計

### 構成要素と責務

| 要素 | 責務 |
| --- | --- |
| `IncrementalBoard` | マスの状態を固定長配列（最大 10x10）で持つ。着手・取り消し・合法手問い合わせを行う |
| `UndoRecord` | 1手分の置いたマス・側・裏返したマスを固定長で持つ。取り消しに使う |
| `RuntimeCounters` | 着手・取り消し・キャッシュ再計算の延べ数を数える（整数の加算だけ） |
| `CandidateBuffer` | 1 側の合法手を固定長配列に行優先で持つ。`collect_candidates` が一度の走査で埋める |
| `DirectChoice` | 1手読みの直接選択の結果（手と相手の合法手数） |
| `PlayoutStep` と `make_playout` | seed から決まる対局の手順。benchmark と再現テストの fixture |

### 差分更新の方法

1. 着手では、8 方向それぞれについて挟める相手の石を固定長の配列へ集める。閉じない方向は捨てる。
2. 置いたマスと裏返したマスだけを盤面と石数へ反映する。石数は加減算で更新し、盤面を走査しない。
3. 取り消しは、置いたマスを空に戻し、裏返したマスを相手の色へ戻す。同じ方法でキャッシュを直す。
4. 合法手キャッシュは、変わったマス（置いたマスと裏返したマス）から 8 方向へ盤端まで進み、通った空きマスだけを再計算する。同じマスは世代番号で一度だけ数える。

### 不変条件

- マスの合法性は、そのマスから出る 8 方向の石だけで決まる。変わったマスと同じ直線上にないマスは再計算しなくてよい。直線上の空きマスを多めに数えても結果は変わらない（安全側）。
- 合法手の並びは行優先で、`rules::legal_moves` と同じ順。
- 不正な着手（埋まったマス・盤外・挟めないマス）は盤面を変えずに false を返す。
- 全ての保持領域は生成時に確保する。着手・取り消し中は heap を確保しない。

### 1手読みの直接選択

`choose_min_opp_mobility` は、`collect_candidates` で手番側の候補を固定長の `CandidateBuffer` へ一度の走査で写し、候補ごとに打って相手の合法手数を読み、取り消す。候補の読み出しは走査 1 回で済み（以前は `candidate_at` を候補ごとに呼んでいた）、heap は使わない。相手の合法手数が最小の手を選ぶ（同数なら行優先で先の手）。値は `mobility::move_mobility` の `opp_mobility_after` と一致することをテストで確かめる。探索ではなく、学習済みの値は使わない。

## 計測（hot path）

- 割り当て回数: テストの実行ファイルで `operator new` を数え、着手・取り消し・候補の読みの区間で 0 回であることを確かめる。
- 1手あたりの時間: `benchmark` 行に、差分更新（着手と取り消し）と、比較用の全件再計算（`rules::legal_moves` の両側の数え直し）の時間を出す。時間は環境で変わるため、テストの合否には使わない。
- 参考値（Release、この作業環境の 1 回の計測。期待値ではない）: 6 の盤面で差分 2303 ns・全件再計算 1854 ns、8 の盤面で 3315 ns・3134 ns、10 の盤面で 4266 ns・4646 ns（1手あたり）。6・8 では差分更新は全件再計算と同程度か、やや重い。10 ではわずかに速い。
- 現状の見方: 差分更新の利得はまだ小さい。直線上の再計算を減らす最適化は後続で行う（子 Issue #243〜#246 の対象）。

## Issue #243 の完了条件との対応

Issue #243（compact board/candidate state と差分 apply の I/F）の完了条件を、既存の実装とテストで確かめた結果です。

| 完了条件 | 根拠 |
| --- | --- |
| canonical state との correctness parity | `playout_parity` が対局ごとに盤面・石数・合法手（並び）を `rules` と比べる |
| no hidden allocation | `counters_and_allocation_free_hot_path` が着手・取り消し区間の `operator new` 呼び出しを 0 回と確かめる。benchmark 行でも `allocations=0` |
| unit tests | `src/tests/hyper_fast_runtime_tests.cpp` の 9 件（`kadoka_hyper_fast_runtime_tests`） |
| microbenchmark | `benchmark` 行（6・8・10 の盤面、差分と全件再計算の 1 手あたり時間。合否には使わない） |

実装の I/F は `apply`・`undo`・`candidate_count`・`candidate_at`・`is_legal`・`choose_min_opp_mobility` で、6/8/10 の benchmark fixture を含む。終局（両側パス）の判定と変更マスの公開 I/F は、この Issue の範囲では追加していない（`make_playout` が両側パス・手数上限で止まる）。

## インターフェース

- 呼び出し元: テストと、将来の Hyper Fast の探索（未接続）。
- 呼び出し先: `Board`（生成と書き出し）、`rules` と `mobility`（比較用。本体の計算では使わない）。
- 互換性: 既存の `Board`・`rules`・`mobility` の API は変えない。CMake は `kadoka_othello_runtime` に 1 ファイル追加し、テスト `kadoka_hyper_fast_runtime_tests` を 1 つ追加する。

## 失敗時・運用

- 盤面の一辺が範囲外・奇数・10 を超える時は `std::invalid_argument` を投げる（コンストラクタ、`from_board`）。
- 着手の失敗は例外にせず false を返す。取り消す手が無い時も false を返す。
- 計測値は整数の加算だけで、ログ出力はしない。

## 検証

- 対局の一致: 6・8・10（と 4）の盤面で、固定 seed の対局を差分盤面と `rules::apply_move` の両方へ適用し、着手ごとに盤面・石数・両側の合法手（並び）・マスごとの合法判定が一致することを確かめる。
- 取り消しの一致: 対局の各段の盤面を控え、取り消しの各段で一致することと、初期盤面へ戻ることを確かめる。
- 候補バッファの一致: `candidate_buffer_matches_rules` が、6・8・10 の固定 seed の対局で `collect_candidates` の結果を `rules::legal_moves` と `candidate_at` の並びと比べる。同じ区間で `choose_min_opp_mobility` を呼び、割り当てが 0 回であることも確かめる。
- 1手読みの一致: 各局面で `choose_min_opp_mobility` の結果を `mobility::move_mobility` の結果から作った基準と比べ、呼び出し前後で盤面が変わらないことを確かめる。
- 割り当て: 着手・取り消し区間の `operator new` 呼び出しが 0 回であることを確かめる。
- 異常系: 範囲外の一辺、埋まったマス、盤外、挟めないマスへの着手。
- 完了条件（Issue #98）: 候補手ごとの割り当ての可視化（上の計測）、直接の 1手読み（`choose_min_opp_mobility`）、rules との一致、benchmark fixture（`make_playout` と `benchmark` 行）を満たす。

## 関連資料

- 実装: `src/kadoka_othello/hyper_fast_runtime.hpp`、`src/kadoka_othello/hyper_fast_runtime.cpp`
- 検査: `src/tests/hyper_fast_runtime_tests.cpp`（CTest 名 `kadoka_hyper_fast_runtime_tests`）
- 既存の基準: `src/kadoka_othello/rules.cpp`、`src/kadoka_othello/mobility_features.cpp`
