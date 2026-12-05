# 有段者型AI の strength gate（target-band・League 基準）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 有段者型AIが「軽量だが理論で強い」意図した強さ帯に入ったことを、AI League の成績と計算量から判定する規則を定める（Issue #333。親 #159）。
- 状態: 判定規則（`evaluate_dan_strength_gate`）と Wilson 下限・slice・計算量・探索非依存の判定を実装し、ctest で fixture 検査した。実対局の測定値による判定は保留。人間校正（#441）は `insufficient_evidence` のまま併記する。
- 最終確認日: 2026-12-05
- 関連文書: [Character target-band gate](character-band-gate.md)（#296・#299）、[有段者型AI の候補単位 diagnostics](dan-diagnostics.md)（#332）、[AI League](ai-league.md)、[負けオセロ AI](misere-ai.md)（同じ Wilson 下限の方式）。
- 範囲: 有段者型AI を、Random・Obake Maru・Obake Kadoka・#80 解放度専門 AI と比べる下限 gate、phase slice の誤魔化し防止、計算量の予算、非合法手と探索非依存の検証。
- 対象外: 実対局の実行、Evaluate との上限判定（上回っても失格にしない）、人間の段位の推定（#441）、ablation・paired opening・book ON/OFF の実測（保留）。

## 目的と位置づけ

有段者型AIは、深い探索を使わず、定石・解放度・parity・石数を組み合わせる。このため「強くなりすぎた」ことは失格にしない。gate が守るのは次の 2 点である。

- 最低限の強さ: Random と Obake 系を明確に上回り、#80 の解放度単独 AI を overall で上回る。
- 方式の同一性: 探索を使わず、計算量が予算内にあり、非合法手を返さない。

AI League の合格は「有段者相当」の証明ではない。gate の結果には、人間校正の状態を必ず併記する。

## 判定規則（profile `dan_strength_gate.v1`）

| 項目 | 既定値 | 意味 |
| --- | --- | --- |
| `min_games` | 200 | 明確な上回りの判定に必要な最小対局数。`misere` の `kMinGatedGames` と揃える |
| `min_games_per_slice` | 60 | phase slice ごとの最小対局数（初期値。実測後に見直す） |
| `z` | 1.96 | 95% Wilson 区間 |
| `score_threshold` | 0.5 | 得点率の Wilson 下限がこれを超えたら上回りとみなす |
| `required_passing_slices` | 2 | #80 に overall で勝つ時に、上回りを示す必要がある slice の数 |
| `p95_think_budget_us` | 未設定 | p95 思考時間の上限。未設定の間は latency 判定が不合格（fail closed） |

得点率は（勝ち + 引き分けの半分）/ 対局数とする。Wilson 下限は `misere` の `passes_strength_gate` と同じ近似で計算する。

## 判定条件

`evaluate_dan_strength_gate` は次の条件をすべて判定する。1 つでも不合格なら gate は不合格になる。

| 条件名 | 合格の条件 | 不合格の理由（reason） |
| --- | --- | --- |
| `random_superiority` | Random に対し、対局数が足り、下限 > 0.5 | `insufficient_evidence`・`not_superior` |
| `obake_maru_superiority` | Obake Maru に対し、同上 | 同上 |
| `obake_kadoka_superiority` | Obake Kadoka に対し、同上 | 同上 |
| `openness_overall_superiority` | #80 に overall で、同上 | 同上 |
| `openness_phase_slices` | opening・midgame・endgame の全 slice の対局数が足り、上回った slice が 2 つ以上 | `insufficient_evidence`・`single_slice_dependency` |
| `latency_budget` | p95 思考時間が予算以下 | `latency_unmeasured`・`latency_budget_unset`・`latency_over_budget` |
| `no_invalid_moves` | 非合法手の回数が 0 | `invalid_moves_found` |
| `search_free_identity` | 探索を使っていないことが設定と fingerprint で検証できた | `search_identity_unverified` |

### 誤魔化し防止

- 対局数が足りない比較は、得点率が高くても合格にしない（`insufficient_evidence`）。
- overall が #80 を上回っても、上回った phase slice が 1 つだけなら不合格にする（`single_slice_dependency`）。opening・midgame・endgame のいずれかの対局数が足りない時も不合格にする。
- 計算量の予算が未設定、または計測が無い時は合格にしない。

### 上限は判定しない

Evaluate や Kadoka Best を上回っても失格にしない。gate には上限の条件を置かない。強さではなく、方式・計算量・挙動で family identity を守る。

## 人間校正（#441）

`DanStrengthReport::human_calibration_status` には、常に `insufficient_evidence` を入れる。#441 が完了するまでは、League gate を通っても「有段者相当を実証済み」と表示しない。#159 を閉じる時は、AI-vs-AI の gate と human calibration の gate の両方の状態を書く。

## 入力と検査

- 入力は `DanStrengthInput`（比較対象ごとの `MatchStat`、phase 別の `PhaseSlices`、`ComputeStat`）とする。
- `MatchStat` の内訳（勝ち・引き分け・負け）と対局数が一致しない入力は `std::invalid_argument` で拒否する。誤った合否を出さないため。
- gate は成績を集計しない。集計は League の成果物（#196・#197）から作る。

## テスト

`src/tests/dan_strength_gate_tests.cpp`（`kadoka_dan_strength_gate_tests`）で次を固定する。

- 得点率の引き分け扱い、Wilson 下限の既知値（p = 0.6、n = 200 で約 0.531）。
- 内訳が壊れた入力の例外。
- 対局数不足・下限不足の理由名。
- 全条件が揃った時の合格と、人間校正の併記。
- 1 slice だけの勝ち、slice の対局数不足。
- 基準 AI の 1 つに届かない時の不合格。
- 予算の未設定・超過・未計測、非合法手、探索非依存の未検証。
- 強すぎる入力が失格にならないこと。

## 未完了（保留）

次の完了条件は、実対局の測定が必要なため未達のままにする。

- Random・Obake・#80 に対する実測の判定（実対局は本 Issue の環境では実施しない）。
- paired opening suite（#392）と book ON/OFF の比較。
- phase slice の実測（opening は定石の表 #326 の接続後）。
- multi-seed の suite と fixed seed replay の分離。
- latency の予算値の確定（実測後に `p95_think_budget_us` を設定する）。
- 必須 ablation（full・no book・no openness・no parity・no positional safety・deterministic・randomized）の結果。
- #332 の behavior fixture の全件通過（現時点は一部）。
- #441 の human calibration（insufficient_evidence）。
- #5 の promotion artifact への保存（PromotionProfile の版・game set・fingerprint を含む）。

## 判断記録

- 判定規則は `misere` の強さ gate（Wilson 下限 > 0.5、最小 200 局）と揃えた。#393 の共通 PromotionProfile が完成するまでの暫定である。
- 上限を判定しないのは、Issue の方針（強すぎることは失格にしない）に従うため。
- slice の最小局数 60 は初期値である。実測の分散を見て、profile の版を上げて見直す。
