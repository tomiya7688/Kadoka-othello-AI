# SearchBudget / SearchDeadline

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

`SearchBudget` は探索・モンテカルロの作業量上限、`SearchDeadline` は停止期限とキャンセルの状態を表す共有型である。停止理由は `CompletionStatus` で表し、途中で止まった結果を exact（完全）として扱わないことを型と判定関数で保証する。実装は `src/kadoka_othello/search_budget.hpp` と `src/search_budget.cpp` にある（#454）。外部バックエンド（外部 AI プロセス）へは壁時計を送らず、`SearchDeadline` から求めた残り時間（ミリ秒）だけを `deadline_ms` として伝える。期限切れの時は外部へ要求を送らない。

## 目的

Evaluate 探索、Pure/Selective MC、Kadoka Best の台帳、外部バックエンドで停止の意味が食い違うと、同じ予算でも結果の扱いが変わる。停止条件を一か所の型と判定関数に集め、各探索はその判定結果だけに従う。

## 型

| 型 | 役割 |
| --- | --- |
| `SearchBudget` | 上限 `max_nodes` / `max_simulations` / `max_time_ms`（すべて任意） |
| `SearchDeadline` | 停止時刻 `deadline`（任意）と協調的キャンセル `cancelled` |
| `CompletionStatus` | `Complete` / `Deadline` / `NodeLimit` / `SimulationLimit` / `Cancelled` / `Error` |
| `SearchWorkCounts` | 消費したノード数 `nodes` とシミュレーション数 `simulations` |
| `SearchOutcome` | 停止理由 `status`、完了した反復の深さ `completed_depth`、作業量 `work` |

## 規則

- 時刻は `std::chrono::steady_clock`（monotonic clock）でのみ比較する。壁時計の時刻は Runtime へ保存・直列化しない。
- 外部境界（external protocol）では時刻ではなく**残り時間**（ミリ秒）で伝える。受信側は `deadline_from_remaining_ms` で自分の monotonic clock の期限へ変換する。送信側の時刻は使わない。
- 上限の `0` は「その作業を一切行わない」を表す。`max_nodes = 0` と `max_simulations = 0` は消費 0 の時点で到達扱いになる。`max_time_ms = 0` は予算の判定ではなく、期限として渡された時に効く。
- 停止理由の優先順位は `Cancelled` > `Deadline` > `NodeLimit` > `SimulationLimit` > `Complete` とする。
- `SearchOutcome::is_exact()` は `Complete` の時だけ真になる。部分結果（`Deadline` / `NodeLimit` / `SimulationLimit` / `Cancelled` / `Error`）は exact として扱わない。
- 期限の判定は `now` を引数で受け取る純粋関数で行う。テストでは fake clock（任意の時刻を直接渡す）で境界を確認する。
- 合法手の fallback を返す責務は探索側が持つ（上限 0 でも合法手が無いことにはしない）。

## 操作

| 関数 | 役割 |
| --- | --- |
| `decide_completion` | 上限・期限・キャンセルと消費量から停止理由を決める |
| `remaining_time_ms` | 期限までの残り時間（ミリ秒、切り捨て）を返す。期限後は 0、期限なしは `nullopt` |
| `remaining_time_for_deadline` | `SearchDeadline` 版の残り時間。キャンセル済みは 0、それ以外は `remaining_time_ms` と同じ（期限ちょうど以降は 0、期限なしは `nullopt`） |
| `deadline_from_remaining_ms` | 受信した残り時間を、受信時点の monotonic clock の期限へ変換する。桁あふれは最大値へクランプする |
| `to_string(CompletionStatus)` | 停止理由を境界用の識別子へ変換する |

## 外部バックエンドへの変換（#454）

- 送信側は `remaining_time_for_deadline(deadline, now)` で残り時間（ミリ秒、切り捨て）を求め、`deadline_ms` として送る。壁時計の時刻・`steady_clock` の生の値は送らない。
- 期限切れの判定は `is_expired` と同じ `>=` 判定です。期限ちょうどの残り時間は 0 になります。
- 残り 0 またはキャンセル済みの時は、外部 AI へ要求を送りません。例外にはせず、手の無い判断結果（`Timeout`、キャンセル済みは `Cancelled`）を返します。
- 期限なし（無制限）の時は、従来どおり `response_timeout` を `deadline_ms` に使います。残り時間が `response_timeout` より長い時は `response_timeout` に丸めます（Runtime の応答待ちを超えて伝えないため）。
- 受信側（外部 AI）は `deadline_from_remaining_ms` で自分の monotonic clock の期限に変換します。
- 実装は `external_decision_deadline_ms`（変換）と `ExternalAISession::think_with_deadline`（入口）です。詳細は `doc/external-ai-protocol.md` を参照してください。

## 適用状況

### misère 探索（`src/misere/search.hpp` / `search.cpp`）

- `SearchResult` に `status`（`CompletionStatus`）を追加し、停止理由を共有型で報告します。既定値は `Complete` です。
- 既存の `timed_out` は「時間またはノード数の上限で途中で止まったか」の意味のまま残します。停止理由の区別は `status` で行います。
- 停止した時だけ `decide_completion` で判定します。上限ちょうどで完了した探索は `Complete` のままです。
- 上限の 0 の扱いは次のとおりです。
  - `SearchOptions::node_budget = 0` は無制限です（従来どおり）。`SearchBudget::max_nodes` に渡さず `nullopt` にします。
  - `SearchOptions::time_budget = 0` は無制限です。期限を作らず `nullopt` にします。即時停止にはしません。
- 期限の判定間隔（256 ノードごと）は変えません。
- 期限の判定は `SearchDeadline::is_expired(now)` を使います（#385）。境界では `now >= deadline` で期限切れとします。従来の厳密な「より後」判定から変わり、ちょうど期限の時刻でも停止します。
- 影響: misère は教師経路（`strong_search` / `holdout_eval`）にも記録経路にも属しません。このため既存の記録や教師データは変わりません。
- 未配線（対象外として明示）: relabel の経過時間上限は、まだ `SearchDeadline` に配線していません。別の作業単位で扱います。
- 外部 AI の決定期限（#454、暫定）: 外部パッケージの `ExternalAIEngine::think` は、今から `timeout_ms` 後を期限とし、`ExternalAISession::think_with_deadline` を呼びます。送る `deadline_ms` は残り時間と `response_timeout` の小さい方です。`timeout_ms` が 0 の時は期限切れとして外部 AI へ送りません。
- 決めた理由: 対局の予算は `AIInput` にまだ無いため、応答待ちの上限を決定期限として使います。対局ごとの予算を `AIInput` で受け取る形（案A）は、全エンジンに影響するため別の作業単位で扱います。
- 既存の挙動との差: 送る `deadline_ms` は、直前の経過時間の分だけ（ミリ秒未満は切り捨て）小さくなることがあります。

### standard 完全読み（`src/kadoka_othello/bitboard_exact.*`）

- `exact_completion_status(const BitboardExactResult&)` で、完全読みの結果を `CompletionStatus` に写します（#382 の最初の単位）。
- 写像は次のとおりです。`completed` が真なら `Complete`、偽なら `NodeLimit` です。`budget_exhausted` は見ません。
- 上限 0 の読みは `budget_exhausted` が真で `NodeLimit` になります。十分な上限の完了した読みは `Complete` になります。
- 教師と記録の出力は変わりません。`ExactRootResult`（relabel と holdout_eval が使う）、`kExactSolverName` と `kExactSolverVersion` は変更していません。
- 影響: 写像は停止理由を共有型で表すための対応だけです。`solve_root` と予算の処理は変えていません。

### 探索核の入口 search_core（#181）

- `src/kadoka_othello/search_core.hpp` / `search_core.cpp` に、固定深さの根の入口 `search_root_fixed_depth` を置きます。後続の PVS・置換表・手の並べ替え・完全読みが依存する基準実装です。
- 木の再帰は既存の `strong_search::negamax_fixed_depth`（alpha-beta・パス・二重パス終局・置換表対応）を再利用し、重複させません。`search_core` は根の手の列挙・fast path・上限の適用・完了／未完了の区別だけを足します。
- `SearchContext` は `SearchBudget`（`max_nodes`・`max_time_ms`）、`SearchDeadline`（期限・キャンセル）、時計関数 `now_fn`（テスト用の偽の時計）を束ねます。`max_time_ms` は開始時刻に足して期限にし、`deadline.deadline` があれば早い方を使います。
- `strong_search::SearchCounter` に任意の `deadline` / `now_fn` を足しました。`deadline` が null の時の挙動は従来と同じで、参照教師（`run_iterative_deepening`・`holdout_eval`）の値と最善手は変わりません。
- 期限は 64 ノードごと、キャンセルは毎ノードで確認します。期限ちょうどは期限切れ（`is_expired` と同じ `>=`）です。上限 0（ノード 0・キャンセル済み・期限到達済み）は何も読まずに未完了を返します。
- 停止理由は `Cancelled` > `Deadline` > `NodeLimit` の順で `SearchResult::status` に入ります。`Complete` の時だけ `is_exact()` が真で、`value`・`best_move`・`root_moves` が全手そろいます。
- 未完了の時は `value` と `best_move` を空にします（未初期化の値・部分木の値を exact として返さない）。完了済みの根の手の厳密な値は `root_moves` に、最良の手は参考として `provisional_move` に入ります。打ち切った節は置換表へ格納しません（`negamax_fixed_depth` が打ち切りで早期に返るため）。
- 根が終局の時は `terminal`、手番側に合法手が無くパスの時は `passed`（どちらも手は空、値だけ）、合法手が 1 つの時は `forced`（手は探索せず確定し、値は読めた時だけ入る）で区別します。深さ 0 の根は静的評価だけを返します。
- 同点の最善手は生成順で先の手です。同じ入力なら値・手・ノード数が再現します（`test_matches_brute_force_on_three_sizes`）。
- テスト: `src/tests/search_core_tests.cpp`（4・6・8 の 3 盤面での全探索との一致、深さ 0/1、終局・パス、1 合法手、ノード上限の境界、期限・キャンセル、置換表との一致、打ち切り後の再探索）。

### 対象外（参照用の教師経路）

- `src/kadoka_othello/strong_search.*` と `holdout_eval.*` は参照教師です。`SearchCounter` への任意項目の追加（#181）以外は変更せず、値・最善手は変わりません。

## 未完了（#454 の完了条件）

- [x] shared budget types
- [x] fake clock（時刻を引数で渡す判定関数で代替）
- [ ] Evaluate search（misère 探索は `CompletionStatus` を報告済み。Evaluate 本体は未適用）
- [ ] Pure/Selective MC
- [ ] relabel の経過時間上限を `SearchDeadline` に配線（未配線・対象外として明示）
- [ ] 外部 AI の期限ループを `SearchDeadline` に配線（未配線・対象外として明示）
- [ ] Kadoka Best ledger
- [x] external backend conversion（変換と入口 `think_with_deadline`。既存の呼び出し元への配線は未実施で、外部 AI の期限ループの配線の項目に含める）
- [x] boundary/zero budget tests
- [x] misère の期限判定を `SearchDeadline::is_expired`（>= 判定）へ配線（#385）

Evaluate 探索・MC・Kadoka Best 台帳・外部バックエンドへの適用は、それぞれの Issue（#412, #419, #427, #452）で行う。

### standard 完全読み（#382）の未完了

#382 の次の項目は、まだ行っていません。`exact_completion_status` は最初の単位だけです。

- standard ExactSolver の I/F
- WDL / final disc diff の規約の固定
- pass / double-pass の契約
- solver の provenance と version の共通化
- #185 / #207 / #274 / #163 による共通 contract の利用
- misère utility の混入防止
- known-result の cross-consumer テスト

family 固有の threshold と order は adapter 側に残す方針です。

教師経路（`strong_search` / `holdout_eval`）は参照用のため、この文書の完了条件には含めません。
