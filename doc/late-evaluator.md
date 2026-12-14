# 終盤評価器（late evaluator: 石差・確定石・強制列と終局の exact 結果）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 有段者型AIの最終盤でだけ、石差・確定石・parity・実終局情報の比重を増やす軽量な評価器を定める（Issue #330）。中盤から石数を追わない。
- 状態: 石差（late ramp）、確定石（proven stable の最小実装）、parity の継続、強制列の追跡（分岐で止まる・上限付き）、終局の exact な勝敗と石差、score の semantic 区別、診断、設定の fingerprint は実装済み。full solver と分岐探索は対象外。
- 最終確認日: 2026-12-05
- 関連文書: [Phase Profile](phase-profile.md)（late_weight を渡す側）、[偶数理論 / parity evaluator](parity-evaluator.md)（parity_score を使う）、[中盤評価器](midgame-evaluator.md)、[ScoreValue](score-value.md)。
- 範囲: 8x8 盤面で、手番側の合法手ごとに late の raw feature・寄与・強制列の結果・ScoreValue と診断を純粋関数で出すこと。
- 対象外: full solver、分岐のある深い探索（Minimax）、WDL 確率の推定（非終局の heuristic を WDL と偽装しない）、weight の最終調整（#333）、#394 の stable primitive の正式版、#384 の score semantics の正式化、IAIEngine への接続。

## 入口と基本フロー

```text
root position（盤面・手番・phase の late_weight = alpha）
  -> alpha が 0 なら late 評価を呼ばない（late_evaluation_enabled）
  -> 手番側の合法手ごとに
       board の copy に手を適用し、石差 disc_diff_after と確定石差 proven_stable_delta を取る
       parity は #329 の parity_score を使う（alpha で減らさない）
       候補適用後の局面から強制列（選択肢 1 つの手と pass）だけを追う
       終局に達したら exact な勝敗と石差で score を作る（heuristic は加えない）
       非終局なら heuristic_score を作る（±500 に収める）
  -> late_score の最大の候補を選ぶ（同点は先頭）
```

## 入力と late activation

- alpha は #327 の `PhaseBlend::late_weight` をそのまま使う。既定の profile では 10 空きで alpha が 0、6 空きで 1 になる ramp で、11 空き以上では disc 寄与が完全に off になる。
- disc と stable の寄与は alpha を掛けて使う。parity の寄与は alpha で減らさない。
- `late_evaluation_enabled(alpha, config)` は alpha が 0 より大きい時だけ true を返す。呼び出し側は false の時に late 評価を呼ばず、中盤・parity の評価へ任せる。

## raw feature

| 名前 | 定義 | 視点 |
|------|------|------|
| `disc_diff_after` | 候補適用後の手番側の石数 - 相手の石数 | 手番側 |
| `proven_stable_delta` | 候補適用後の手番側の確定石数 - 相手の確定石数 | 手番側 |
| `parity_score` | #329 の parity_score（候補の着手前の盤面で計算） | 手番側 |

## proven stable（確定石）

- 推測の安定石は使わない。確実に反転しない石だけを数える（`count_proven_stable`）。
- 角は常に確定石とする。石は 4 本の線（横・縦・斜め 2 本）の各々で、片側が盤外か、同色の確定石が隣にあれば確定とみなし、増えなくなるまで繰り返す（最小不動点）。
- 健全性: 隣の同色の確定石は反転しないので、同じ線上で石を挟んで反転させることはできない（帰納で示せる）。そのため false positive は作らない。
- #394 の stable primitive が入った後は、その結果へ差し替える。本 Issue の実装は最小限で、metadata には推測の値を混ぜない。

## parity の継続

- late でも parity を捨てない。`parity_component = parity_weight * parity_score` を alpha に依らず加える。
- `parity::evaluate_parity_candidate` は phase の parity weight で止めず、late 評価が呼ばれた時は必ず計算する（10 空き以下では parity weight が 0 になる phase の値に従うと、parity が消えるため）。

## 終局と exact な結果

- 候補適用後（強制列を含む）に、両者とも合法手が無い時だけ終局とみなす。終局の勝敗は root の手番側から見て決める。
- 石差は、残りの空きを勝者の石として数える（終局の標準的な数え方）。引き分けは 0。
- exact 終局の score は `ScoreValue` で `semantic = DiscDifference`、`certainty = Exact`、`scale_id = late.exact_terminal.v1` とする。非終局は `semantic = Heuristic`、`certainty = Estimated`、`scale_id = late.heuristic.v1` とし、exact と表示しない（#384）。
- 終局の late_score は `rank * 1000 + exact_final_disc_diff` とする（Win = 2、Draw = 1、Loss = -1）。非終局の heuristic は ±500 に収めるので、Draw は非終局のどの候補よりも優先され、Loss はどの非終局よりも下になる。

## 強制列の追跡（forced-line resolver）

- 深い探索の代わりに、選択肢の無い手だけを 1 本の列として追う（Minimax ではない）。
- 1 step は「手 1 つの適用」または「pass」。手番側に合法手が 1 つなら適用し、0 なら相手に打てる時だけ pass し、2 以上なら分岐として止める。両者とも 0 なら終局。
- 上限 `max_forced_plies`（既定 8、最大 `kMaxForcedPliesLimit` = 64）に達したら止める。`forced_line_enabled = false` の時は上限を 0 とし、即時の終局判定だけを行う。
- 計算量は、step 数（上限以下）× 盤面の走査。候補ごとに 1 回だけ追う。

## heuristic のスコア

```text
late_score（非終局）= clamp(alpha * (disc_weight * disc_diff_after + stable_weight * proven_stable_delta) + parity_weight * parity_score, -500, 500)
late_score（exact 終局）= rank * 1000 + exact_final_disc_diff
```

- 初期 weight（`LateWeights`）: `disc_weight = 1.0`、`stable_weight = 2.0`、`parity_weight = 1.0`。最終値は #333 で決める。
- 非終局では wdl を作らない。WDL 確率の推定は本 Issue の対象外。
- greedy への退行防止: alpha が 0 の間は disc と stable の寄与が 0 で、parity だけが残る。残り 10 空きの時点で石数の最大化にならないことをテストで確認する。

## 設定と fingerprint

`LateConfig` は `profile_id`、`profile_version`、`forced_line_enabled`、`max_forced_plies`、`weights` を持つ。`canonical_late_config` は次の固定書式にする。

```text
kadoka.late.v1|profile_id=...|profile_version=...|forced_line_enabled=...|max_forced_plies=...|disc_weight=...|stable_weight=...|parity_weight=...
```

`late_config_fingerprint` はこの文字列を `fingerprint_bytes` へ渡した値。強制列の有効条件・上限・weight のどれかが変わると fingerprint も変わる。

## 診断

`late_diagnostics` は次のキーを `late.*` の名前で出す。

- `late.late_alpha`、`late.disc_diff_after`、`late.proven_stable_delta`、`late.parity_component`、`late.heuristic`、`late.heuristic_clamped`
- `late.forced_line_plies`、`late.forced_line_status`、`late.forced_line_terminal`
- `late.terminal_wdl`（none・win・draw・loss）、`late.exact_final_disc_diff`（終局の時だけ数。他は none）
- `late.late_score`

## テスト

`src/tests/late_evaluator_tests.cpp`（`kadoka_late_evaluator_tests`）で次を確認する。

- ramp: 11 空き以上で alpha が 0、10 → 6 空きで単調に増え、6 空きで 1。
- alpha が 0 の時は disc と stable が寄与せず、parity だけが残る（alpha の 0 と 1 で parity の寄与が同じ）。
- 強制列: 白の pass の後に黒の唯一の手で盤が埋まる連鎖が exact な勝ちの終局になる。強制列を切ると heuristic になる。
- 上限 cap: `max_forced_plies` で途中に止まり、終局を主張しない。
- 分岐: 合法手が 2 つ以上の手番では、強制列が 1 step も進まずに止まる。
- 引き分け: 32 対 32 の終局が exact な Draw になり、非終局より優先される。
- 確定石: 角と同色の連続する辺の石だけを数え、斜めや離れた石は数えない（false positive の防止）。
- 色反転: 色と手番を入れ替えた局面で、石差・確定石差・late_score が同じになる。
- 設定: 不正な profile_id や上限超過を拒否し、強制列の有効条件と上限が fingerprint に入る。

## 完了条件の対応（Issue #330）

| 項目 | 状態 |
|------|------|
| late disc ramp | 実装済み（phase の late_weight に従う） |
| proven stable | 最小実装（最小不動点・false positive 防止）。#394 の正式版へは差し替え予定 |
| parity 継続 | 実装済み（alpha で減らさない） |
| terminal exact WDL/disc | 実装済み（終局の勝敗と石差。残りの空きは勝者へ数える） |
| bounded forced-line resolver | 実装済み（分岐で停止・上限 64 以下） |
| no branching exact solve | 実装済み（分岐探索なし） |
| #384 semantic | exact と heuristic を ScoreValue の semantic・certainty で区別。正式化は #384 へ委ねる |
| compute cap | 実装済み（`max_forced_plies` と `kMaxForcedPliesLimit`） |
| regression fixtures | テストで確認（上記） |
| diagnostics | 実装済み |
