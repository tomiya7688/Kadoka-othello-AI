# fast profile の速度と強さの複合 gate（Champion の判定）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: Hyper Fast の fast profile の候補を採用する時、速度の上限を満たした候補だけを強さの下限で判定する複合 gate を定める（Issue #100）。速度を落として勝率だけ上げた候補は、強くても不合格にする。
- 状態: 盤サイズ（6・8・10）ごとに、速度（基準の warm p95 に対する上限比）を先に見て、合格した時だけ強さの下限（`dan_strength_gate` の `evaluate_superiority` と同じ Wilson 下限の規則）を見る判定を実装済み。合成の計測値と合成の勝敗だけで検査している。
- 最終確認日: 2026-12-25
- 関連文書: [Hot path の latency profile と p95 regression gate](hot-path-latency-profile.md)（基準の p95 と上限比 1.5）、[有段者型AI の strength gate](dan-strength-gate.md)（Wilson 下限と対局数の規則）、[Hyper Fast の差分盤面 runtime](hyper-fast-runtime.md)（親 Issue #78 の構成要素）。
- 範囲: 判定の規則と入出力の形式。実装は `src/kadoka_othello/fast_profile_gate.{hpp,cpp}`、検査は `src/tests/fast_profile_gate_tests.cpp`（CTest 名 `kadoka_fast_profile_gate_tests`）。
- 対象外: 実測の速度と実対局の強さの測定、fast-profile Champion の確定（#5 の完了条件は未達のまま）、子 Issue #248 の内容、環境の一致の検査（#402 の `check_fast_profile_promotion` が担当する）。

## 背景と範囲

- 解決する問題: 速度だけで弱すぎる AI を採用しない（強さの下限）と、強さだけ上げて遅くなった候補を採用しない（速度の上限）を、同じ判定で両方満たすことを要求する。
- 対象: 盤サイズごとの速度比と強さの下限の合否、不合格の理由、入力の検査。
- 対象外: 測定そのもの（#99 の `measure_latency_profile`）、対局の実行（AI League）、昇格の手続き。

## 設計

### 構成要素と責務

| 要素 | 責務 |
| --- | --- |
| `FastProfileBoardInput` | 盤サイズ 1 つ分の基準の p95・現在の p95・strength floor の成績・Evaluate の成績 |
| `FastProfileGateProfile` | 判定規則（盤サイズの一覧、速度の上限比、最小対局数、z、閾値）と版 |
| `FastProfileBoardCheck` | 盤サイズ 1 つ分の判定結果（速度・強さ・理由・得点率・下限） |
| `FastProfileGateReport` | 全体の合否、版、盤サイズごとの結果、不合格の一覧 |
| `evaluate_fast_profile_gate` | 上の規則で全盤サイズを判定する |

### 判定の順序（盤サイズごと）

1. 速度: `current_p95 ÷ baseline_p95` が `max_p95_ratio`（既定 1.5、`hot_path_latency` の `kDefaultP95MaxRatio` と同じ値）以下なら合格。
2. 速度が不合格なら、強さは見ずに `speed_over_budget` とする。速度を落として勝率だけ上げた候補をここで止める。
3. 速度が合格の時だけ、strength floor の成績を `dan_gate::evaluate_superiority` で判定する。対局数が `min_games`（既定 200）未満なら `insufficient_evidence`、下限が閾値（既定 0.5）以下なら `not_superior`。
4. Evaluate に対する成績は得点率だけを記録し、合否には使わない。

### 全体の合否

- profile の盤サイズ（既定 6・8・10 の 3 つ）すべてで速度と強さの両方が合格の時だけ合格とする。
- 入力が無い盤サイズは `board_size_missing` で不合格にする。

### 不変条件

- 合否は入力だけで決まる（副作用なし、時間や環境に依らない）。
- 速度の比は基準の p95 が正の有限値であることを要求する。
- 入力の盤サイズは profile の範囲内で、重複しないこと。

## 例外と不合格の扱い

| 状況 | 扱い |
| --- | --- |
| 基準の p95 が 0 以下・有限でない、現在の p95 が有限でない | `std::invalid_argument` を投げる |
| 上限比が 1 以下・有限でない | `std::invalid_argument` を投げる |
| 盤サイズが範囲外・重複 | `std::invalid_argument` を投げる |
| 対戦成績の内訳と対局数が合わない | `std::invalid_argument` を投げる（`dan_strength_gate` と同じ） |
| 入力の盤サイズが無い | 不合格（`board_size_missing`）。例外は投げない |
| 対局数不足・下限不足・速度超過 | 不合格（理由を報告に残す）。例外は投げない |

## 検証

すべて合成の計測値と合成の勝敗で行う（実測や実対局は使わない）。`src/tests/fast_profile_gate_tests.cpp` で次を確かめる。

- 3 盤サイズがすべて速度と強さを満たせば合格し、失敗の一覧は空。
- 速度が上限を超えた盤は、強さが明確でも `speed_over_budget` で不合格になり、強さは見ない。
- 速度の上限比ちょうど（1.5 倍）は合格する。
- 速度を落として勝率だけ上げた候補（1.8 倍、強さ 95%）は、3 盤すべてで不合格になる。
- 対局数不足（`insufficient_evidence`）と下限不足（`not_superior`）が不合格になる。
- Evaluate に全敗しても、記録のみで合否に影響しない。
- 盤サイズ欠け、範囲外・重複の盤サイズ、不正な計測値・上限比・内訳の不一致は例外または不合格になる。

## 完了条件（Issue #100）との対応

| 完了条件 | 状況 |
| --- | --- |
| speed + strength composite gate | 判定規則と検査を実装済み（合成値で検査） |
| 3 board size | 6・8・10 を既定の判定対象にし、欠けた盤は不合格 |
| #5 fast-profile Champion | 未達。実測の速度と実対局の強さによる判定は、測定後に行う（本文書の範囲外） |

## インターフェース

- 呼び出し元: 将来の fast profile 昇格の手続き（未接続）。
- 呼び出し先: `dan_strength_gate`（`MatchStat`・`score_rate_of`・`evaluate_superiority`）。上限比の既定値は `hot_path_latency.hpp` の値を同じ数として持つ（別々に変えると不一致になるため、変更時は両方を確かめる）。
- 互換性: 既存の API は変えない。CMake は `kadoka_othello_runtime` に 1 ファイル追加し、テスト `kadoka_fast_profile_gate_tests` を 1 つ追加する。

## 失敗時・運用

- 不合格の理由（`speed_over_budget`・`insufficient_evidence`・`not_superior`・`board_size_missing`）を報告に残す。
- 判定規則を変えたら `kFastProfileGateVersion` を上げる。

## 関連資料

- 実装: `src/kadoka_othello/fast_profile_gate.hpp`、`src/kadoka_othello/fast_profile_gate.cpp`
- 検査: `src/tests/fast_profile_gate_tests.cpp`（CTest 名 `kadoka_fast_profile_gate_tests`）
- 既存の基準: `src/kadoka_othello/hot_path_latency.hpp`、`src/kadoka_othello/dan_strength_gate.hpp`
