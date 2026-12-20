# 反復深化探索（PVS / NegaScout・aspiration window）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 同じ探索量（ノード上限・期限）で、より深い反復へ到達する。探索の値（根の最善手と根の値）は変えない。
- 状態: 実装済み（PVS・根の窓・aspiration window・期限の打ち切り・テスト・計測）。既定の探索は従来どおりで、PVS と窓は `StrongSearchOptions` で有効にする。
  - [x] iterative deepening（深さ1から、完了した反復の最善手と PV を持つ）
  - [x] PVS / NegaScout（2つ目以降の子を null-window で読む）
  - [x] null-window / re-search（窓の内側で上がった時だけ広げて読み直す）
  - [x] aspiration on/off（`aspiration_window` が 0 なら使わない）
  - [x] fail-low / fail-high 処理（窓の外の根の値は境界にして、全窓で読み直す）
  - [x] completed-depth fallback（未完了の反復を完了として書かず、完了した反復へ戻る）
  - [x] alpha-beta 一致 test（根の最善手・根の値・境界の整合）
  - [x] deadline tests（キャンセル済み・偽の時計による途中打ち切り）
  - [x] node / time benchmark（下の計測。一時プログラムで測った値で、リポジトリには入れていない）

## 目的

`negamax_fixed_depth` は全窓の固定深さ alpha-beta で、holdout の参照教師と共有している。そのため、探索を速くする変更を既存の関数へ直接入れると参照教師の値まで変わる。このため、PVS は同じ値を返す別の関数（`negamax_pvs_fixed_depth`）として切り出し、反復深化だけがそれを使う。

## 要件

- 同じ固定深さでは、PVS・窓つきの探索と窓なしの alpha-beta の根の最善手と根の値が一致する。
- 最善手の値は厳密に一致する。窓の外に出た候補の値は境界（`lower_bound`・`upper_bound`）として書き、厳密な値と矛盾しない。
- 未完了の反復を最終確定値にしない。最後に完了した反復の結果へ戻る。
- 既定の挙動（`use_pvs = false`、`aspiration_window = 0`）は従来と同じ。根の全候補の値は厳密なまま。

## 設計

### 構成要素と責務

- `negamax_pvs_fixed_depth`（公開）: 値は `negamax_fixed_depth` と同じ。内部では `negamax_impl` を `use_pvs = true` で呼ぶ。
- `negamax_impl`（無名名前空間）: 両者の本体。`use_pvs` が偽なら従来の alpha-beta、真なら PVS。置換表・終局・パス・PV・ノード上限・期限の扱いは共通。
- `run_iterative_deepening`: 深さ1から反復する。`use_pvs` か `aspiration_window` が有効な時は、根も窓つきで読む。

### PVS

- 最初の子は窓のまま読む。2つ目以降は null-window `(alpha, alpha+1)` で読む。
- null-window の結果 `v` が `alpha < v < beta` の時だけ、窓 `(alpha, beta)` で読み直す。`v >= beta` は下限として打ち切る。
- 窓の外の値は境界として返す（fail-soft）。PV は最善の手の筋で、窓の内側の値に対してだけ正確である。

### 根の窓と aspiration window

- 根の alpha は、これまでの最善値（窓の下限との大きい方）とする。候補の値が窓の内側なら厳密、`<= alpha` なら上限、`>= beta` なら下限として書く。
- `aspiration_window = w` で、前に完了した反復の値 `v` の周り `(v - w, v + w)` の窓で読む。深さ1と前の反復が無い時は全窓。
- 最善値が窓の外（`<= v - w` または `>= v + w`）なら、全窓で読み直す。読み直した結果は窓なしと同じ根の値になる。
- 窓の上限に届いた時点で、その反復は窓の外と分かるので以降の候補は読まない。

### 期限

- `StrongSearchOptions::deadline` を渡すと、`SearchCounter` へ渡して子の探索で期限・キャンセルを見る（判定の間隔は `kDeadlineCheckInterval`）。
- 期限・キャンセルで止まった反復は `completed = false` で書き、そこで止める。根の値・PV は空。

## 動作フロー

1. 根の合法手を得る。合法手が無ければ反復を書かない。
2. 深さ `d` を1から `max_depth` まで、次を繰り返す。
   1. 窓を決める（aspiration が有効で前の反復が完了していれば、その値の周り）。
   2. 根の候補を、前の最善手を先頭にした順で読む。
   3. 最善値が窓の内側なら採用する。外なら全窓で読み直す。
   4. 期限・ノード上限で止まれば、その反復を未完了として書いて終える。
3. 完了した反復の最善手と値を、次の反復の先頭と窓に使う。

## インターフェース

- `StrongSearchOptions`: `use_pvs`（既定 false）、`aspiration_window`（既定 0 = 窓なし）、`deadline`（既定 null）、`now_fn`（既定 null = steady_clock）。
- `negamax_pvs_fixed_depth`: `negamax_fixed_depth` と同じ引数・戻り値。
- `run_iterative_deepening` の戻り値（`StrongSearchTrace`）の形は変えない。根の値は `lower_bound`・`upper_bound` で境界を表す。

## 計測

一時プログラム（リポジトリには入れていない）で、中盤の合成局面 4 つ（空き 16 マス以下、深さ 5、置換表なし）を測った。最善手は3つの方式で一致した。

| seed | 方式 | ノード数 | 時間（ms） |
| --- | --- | ---: | ---: |
| 3 | 窓なし（plain） | 15679 | 65.2 |
| 3 | PVS | 5873 | 30.6 |
| 3 | PVS + 窓 32 | 5848 | 18.5 |
| 11 | plain | 10311 | 23.2 |
| 11 | PVS | 7904 | 16.5 |
| 11 | PVS + 窓 32 | 7151 | 15.7 |
| 42 | plain | 5337 | 15.0 |
| 42 | PVS | 3681 | 12.4 |
| 42 | PVS + 窓 32 | 3130 | 7.7 |
| 7 | plain | 2056 | 6.4 |
| 7 | PVS | 737 | 0.8 |
| 7 | PVS + 窓 32 | 704 | 0.8 |

- 時間は 1 回の計測で、機械の負荷で変わる。ノード数は決定的である。
- 窓の幅 32 は一例で、最適値は測っていない。

## 検証

- `src/tests/strong_search_tests.cpp`
  - `test_pvs_matches_plain_fixed_depth`: 全窓の値が一致し、狭い窓では内側が一致、外側が境界の側にある。
  - `test_search_modes_match_plain_root`: 窓なし・PVS・窓つき・PVS+窓つきで、各反復の最善手と最善手の根の値が一致し、境界が厳密な値と矛盾しない。
  - `test_deadline_falls_back_to_completed_depth`: キャンセル済みの期限では完了した反復が無い。偽の時計で途中から期限を過ぎさせると、完了した反復だけが書かれ、最後の完了反復へ戻る。
- 既存の `test_matches_naive_full_search`・`test_full_depth_matches_exact_values`・`test_budget_records_incomplete_iteration` は変えずに通る。

## 失敗時・運用

- 失敗パターン: PVS の再探索を省くと、窓の外の値が誤って厳密な値として書かれる。テストで検出する。
- 既定は無効。呼び出し側が `use_pvs` や `aspiration_window` を指定した時だけ使う。
- 境界を読む側（判定・記録）は、`lower_bound`・`upper_bound` を見て厳密かどうかを判断する。`value.value` だけで厳密と扱わない。

## 未解決事項

- 置換表と PVS を組み合わせた時の計測（置換表は既存の `transposition_table` の計測と合わせて別に測る）。
- 計測を再現する小さなツールを CMake に入れるか（現状は一時プログラム）。
- 時間制限（`match-time-control`）の予算配分への接続は、この Issue の対象外。

## 関連資料

- 実装: `src/kadoka_othello/strong_search.hpp`、`src/kadoka_othello/strong_search.cpp`
- テスト: `src/tests/strong_search_tests.cpp`（CMake の `kadoka_strong_search_tests`）
- 関連: [置換表（Zobrist hash と Transposition Table）](transposition-table.md)、[SearchBudget / SearchDeadline](search-budget.md)、[強い教師（反復深化探索）と教師の品質](teacher-label.md)
