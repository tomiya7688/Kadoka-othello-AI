# 時間 profile と計算資源の配分（Kadoka Best）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

Kadoka Best を「5sec」「fast」「strongest/offline」の profile ごとに運用するための、時間 profile（`TimeProfile`）と、1手の時間予算を探索・モンテカルロ・完全読み（exact）へ割り振る純粋関数を定める（Issue #111）。実装は `src/kadoka_othello/time_allocation.hpp` と `src/kadoka_othello/time_allocation.cpp` にあり、検査は `src/tests/time_allocation_tests.cpp`（`kadoka_time_allocation_tests`）で行う。実時間は測らず、同じ入力には同じ配分を返す。5 秒契約（1手の期限は 5000ms を超えない）は、最悪ケースの対局を通した回帰テストで確かめる。Kadoka Best 本体への接続と、実時間での超過の計測は未実装である。

## 目的

Kadoka Best は、同じ AI を profile ごとに別の強さの設定で動かす。profile の identity（何の時間設定か）と、時間予算をどの計算資源に配るかを一か所に決めないと、探索ごとに時間の扱いが食い違い、超過や未使用の時間が生まれる。この文書は、その決め方を定める。

## 設計

### profile

`TimeProfile` は次の項目を持つ。

| 項目 | 意味 |
| --- | --- |
| `id` | profile の識別子（英数字と `_`・`-` だけ） |
| `nominal_ms` | 1手の計画上の時間。序盤の節約と持ち越しの基準 |
| `hard_ms` | 1手の決定期限の上限。契約として超えない。0 は壁時計を使わない（offline） |
| `carry_cap_ms` | 序盤で節約して後の手へ持ち越せる時間の上限 |
| `opening_use_permille` | 序盤の1手で使う割合（千分率、1 ～ 1000） |
| `endgame_reserve_ms` | 終盤で完全読みに確保する時間 |

同梱の profile は次のとおり（`builtin_time_profiles()`）。

| id | nominal | hard | carry 上限 | 序盤の割合 | 終盤の exact |
| --- | --- | --- | --- | --- | --- |
| `fast` | 300ms | 500ms | 0 | 100% | 100ms |
| `5sec` | 4000ms | 5000ms | 1000ms | 50% | 1500ms |
| `strongest_offline` | 0 | 0（壁時計なし） | 0 | — | — |

`validate_time_profile` は、`1 <= nominal_ms <= hard_ms <= 3600000`、`carry_cap_ms <= nominal_ms`、`endgame_reserve_ms <= hard_ms`、`opening_use_permille` が 1 ～ 1000 であることを求める。offline は時間の項目をすべて 0 にする。違反は `std::invalid_argument` で拒否する（fail closed）。

`time_profile_fingerprint` は、全項目と段階の境界の定数を固定の順に並べた canonical 文字列を作り、`fingerprint_bytes` で fingerprint にする。振る舞いを変える値が変わると、fingerprint も変わる。

### 段階と配分

`allocate_move_budget(profile, empties, carry_ms)` は、空きマス数から段階を決める。

- 序盤（`Opening`）: 空きマス 48 以上（手数 12 以下）
- 終盤（`Endgame`）: 空きマス 14 以下
- 中盤（`Midgame`）: それ以外

期限（`deadline_ms`）は次のように決める。

- 序盤: `nominal_ms * opening_use_permille / 1000`。持ち越しは使わない。
- 中盤・終盤: `min(hard_ms, nominal_ms + min(carry_ms, carry_cap_ms))`。持ち越しは上限まで、期限は hard で頭打ちにする。

期限を次のように割る。合計は必ず期限と一致する（`search_ms + mc_ms + exact_ms == deadline_ms`）。

| 段階 | exact | 探索 | MC |
| --- | --- | --- | --- |
| 序盤 | 0 | 30% | 残り（70%） |
| 中盤 | 0 | 50% | 残り（50%） |
| 終盤 | `min(endgame_reserve_ms, 期限)` | 残りの 50% | 残り |

offline は `unbounded` を返し、期限と配分を空にする。

### 持ち越しと超過

`next_carry_ms` は、次の手へ持ち越す時間を決める。持ち越しから使った分を引き、`nominal_ms` より早く終わった分を足し、結果を `carry_cap_ms` で頭打ちにする。offline は 0 を返す。

`is_deadline_overrun` は、使った時間が期限を超えたかを判定する。期限ちょうどは超過にしない。

`to_move_budgets` は、配分を探索・MC・exact の `SearchBudget`（`max_time_ms`）へ変換する。既存の `SearchBudget` と `SearchDeadline` の規約（[SearchBudget / SearchDeadline](search-budget.md)）に従う。

## 検査

`kadoka_time_allocation_tests` は、合成の入力だけで次を確かめる。

- 同梱の profile が契約を満たし、検索できること。
- 契約違反の profile（空の id、不正な文字、`nominal_ms` が 0 や `hard_ms` を超える、持ち越し上限の超過など）が拒否されること。
- fingerprint が同じ設定で同じ値になり、設定が違えば別の値になること。
- 段階の境界（48・47・15・14）が正しいこと。空きマス 61 は拒否されること。
- 5sec・fast の代表的な配分の値が固定であること。
- 全ての空きマス数（0 ～ 60）と持ち越しの値で、期限が `hard_ms` を超えず、配分の合計が期限と一致すること。
- offline が壁時計を使わず、配分も持ち越しも無制限・空になること。
- 5sec の対局を最悪ケース（毎手ちょうど期限まで使う）で通しても、どの手の期限も 5000ms を超えず、期限ちょうどは超過にならず 1ms 超えると超過になること（時間超過の回帰）。
- 序盤の節約が上限 1000ms で止まり、中盤の期限が hard（5000ms）で頭打ちになること。

実時間の計測は行わない。実際の 5 秒契約の確認は、Kadoka Best へ接続した後の計測で行う。

## 未実装・対象外

- Kadoka Best（#82）の本体への接続。現在のリポジトリには Kadoka Best の探索器が無く、この配分は純粋関数として先に定めている。
- 実時間での計測、超過時の扱い（`TimeoutPolicy`）の適用。対局の時間制御は [対局の時間制御](match-time-control.md) を参照する。
- 配分の値の強さによる最終調整。profile の値は初期値であり、強さの比較（#112 の系統）で決める。
- 既存の Pure Monte Carlo の時間 profile（`kadoka.pure_monte_carlo.<ms>ms`、#87）は変えない。`mc_ms` は、その time limit に渡す値として使える。
