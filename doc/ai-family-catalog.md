# AI family の一覧（親子 Issue・強さの profile）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 全 AI family・親子 Issue・強さの profile を、GitHub の Issue 検索に頼らず、このリポジトリの日本語文書から一覧できるようにする（Parent #73・Issue #126）。
- 状態: 一覧の骨格と、Issue から確かめた親子関係・状態を書いた。強さ・時間・学習の欄は、確かめた値だけを書き、確かめられない欄は「未確認」とした。
- 最終確認日: 2026-12-25（Issue の状態は GitHub の REST で確かめた値）

## 読み方

- 「Champion profile」（#5 の Champion 採用記録）は、リポジトリに family ごとの記録が無いため、この表では欄を設けず、扱いは未確認とする。記録が見つかった時に欄を足す。
- 10x10 で通常対局に選べる family は #153 の方針に従う（Evaluate Learning・簡易学習型・Obake Kadoka・Obake Maru）。

- 1 行が 1 family（AI の系統）。`family ID` は league の participant の名前の接頭辞（例: `kadoka.obake_kadoka`）。
- 「親 Issue」は family の本体（`[AI]` の Issue）。「子 Issue」は実装の単位。
- 「未確認」は、このリポジトリの文書と Issue 本文から確かめられなかった欄。推測では埋めない。
- Issue の状態（open・closed）は作成時点の値。完了したら Issue の状態と合わせて、この表も更新する（下の運用）。

## family 一覧

| family ID・表示名 | 役割 | 親 Issue | 子 Issue | 強さの位置（分かっている範囲） | 時間・latency | 学習 | 現在の実装 | 基準（baseline） |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `kadoka.random`・Random | 一様な合法手の基準 | #83（closed） | — | 基準（最弱の参照） | 未確認 | なし | 実装済み（[random-ai.md](random-ai.md)） | — |
| `kadoka.obake_kadoka`・Obake Kadoka | キャラ性のある弱い AI（Maru より強く Evaluate より弱い帯） | #84（open） | #296・#294・#295・#317 ほか | Maru より強く、Simple Learning より弱い（10x10 で校正・#124） | 未確認 | なし（手書き） | 実装済み（[obake-kadoka.md](obake-kadoka.md)） | 10x10 で Maru 対 0.6045 |
| `kadoka.obake_maru`・Obake Maru | Kadoka より弱い weak-character 帯 | #85（open） | #299 ほか | Kadoka より弱く、Random の近傍（10x10 で合格・#125） | 未確認 | なし（手書き） | 実装済み（[obake-maru.md](obake-maru.md)） | 10x10 で Random 対 0.4258 |
| `kadoka.simple_learning`・Simple Learning | 10x10 向けの軽量学習モデル（mlp10） | #155（open・10x10 の軽量学習 baseline） | — | 10x10 で Kadoka・Maru より強い（rating 1689.8） | latency 中央値 約 32 マイクロ秒 | あり（固定の重み・学習済みではない） | 実装済み（10x10 のみ） | Kadoka 対 0.578 |
| 負けオセロ AI（Misère） | 石が少ない側が勝つ規則の専用 AI | 未確認 | 未確認 | 未確認 | 未確認 | 未確認 | 文書あり（[misere-ai.md](misere-ai.md)） | 未確認 |
| 防御型 AI | 悪手学習・危険手回避 | #7（open） | 未確認 | 未確認 | 未確認 | 未確認 | 文書あり（[defensive-regression-gate.md](defensive-regression-gate.md)） | 未確認 |
| Pure Tree / Tuned Tree 系 AI | 木探索の系統 | #6（open） | 未確認 | 未確認 | 未確認 | 未確認 | 未確認 | 未確認 |
| 特定定石 AI | 牛・飛び出し牛・野うさぎから独自定石を延長 | #15（open） | 未確認 | 未確認 | 未確認 | 未確認 | 文書あり（[custom-opening-book.md](custom-opening-book.md)） | 未確認 |
| `[AI] 有段者型` | 定石 → 解放度 + 簡易評価 → 偶数理論で打つ人間型 heuristic（8x8・human dan-like gate を目指す） | #159（open） | 未確認 | 未確認（人間段位は #441 で別 calibration） | 未確認 | なし（手書き） | 文書あり（[dan-strength-gate.md](dan-strength-gate.md)、[dan-diagnostics.md](dan-diagnostics.md)） | 未確認 |
| スライム AI | 魔素（mana）の記憶による AI | 未確認（[slime-memory.md](slime-memory.md) を参照） | #300〜#309 ほか | Maru < Kadoka < Slime の帯（判定は undetermined・#124 の校正後） | 未確認 | なし | 実装済み（Core と league） | 未確認 |
| `[AI] Pure Monte Carlo` | 時間予算だけで探索する純粋モンテカルロ | #74（open） | 未確認 | 未確認 | 未確認 | なし | 未確認 | 未確認 |
| `[AI] Selective Monte Carlo` | 有望候補へ計算資源を集中する選択的モンテカルロ | #75（open） | 未確認 | 未確認 | 未確認 | なし | 未確認 | 未確認 |
| `[AI] Evaluate` | 手書き評価関数 + 軽探索の標準 baseline | #76（open） | 未確認 | 未確認 | 未確認 | なし | 未確認 | 未確認 |
| `[AI] Evaluate Learning` | 評価関数へ学習成分を統合する標準学習 AI | #77（open） | 未確認 | 未確認 | 未確認 | あり | 未確認（10x10 版の package は無い） | 未確認 |
| `[AI] Hyper Fast` | latency-first の高速 AI | #78（open） | 未確認 | 未確認 | 未確認（latency が主目標） | 未確認 | 未確認 | 未確認 |
| `[AI] Mine Learning` | 推論と学習を同時進行する自己学習 AI | #79（open） | 未確認 | 未確認 | 未確認 | あり | 未確認 | 未確認 |
| `[AI] 解放度理論型` | mobility・openness を中核にする専門 AI | #80（open） | 未確認 | 未確認 | 未確認 | 未確認 | 部分（解放度を使う中盤評価器: [midgame-evaluator.md](midgame-evaluator.md)） | 未確認 |
| `[AI] 評価値 + Randomizer` | 強さと多様性を調整できる評価 AI | #81（open） | 未確認 | 未確認 | 未確認 | なし | 部分（候補の randomizer: [candidate-randomizer.md](candidate-randomizer.md)） | 未確認 |
| `[AI] Kadoka Best` | 時間予算内で最強を狙う実用の混成 AI | #82（open） | 未確認 | 未確認 | 未確認 | 未確認 | 未確認 | 未確認 |
| `[AI] Evaluate + Monte Carlo` | 評価関数で候補を絞るハイブリッド AI | #405（open） | #460・#461・#418・#421・#419・#423・#425・#427 | 未確認 | 未確認 | 未確認 | 未確認（子 Issue は全て open） | 未確認 |

### #405（Evaluate + Monte Carlo）の子 Issue

| 子 Issue | 内容 | 状態 |
| --- | --- | --- |
| #460 | engine・config schema・model package 登録 | open |
| #461 | guide・MC 共通の deadline と段階別 budget reservation | open |
| #418 | Evaluate score による候補の事前選抜（preselection） | open |
| #421 | playout policy adapter と非学習の heuristic-biased rollout | open |
| #419 | 生き残り候補向けの deadline-safe な MC budget scheduler | open |
| #423 | Evaluate score と MC の証拠の final fusion policy | open |
| #425 | 候補の淘汰と MC の誤推定を分ける diagnostics | open |
| #427 | Evaluate・Pure MC・Selective MC の比較 ablation と強さの promotion gate | open |

## 強さの比べ方（分かっている範囲）

- 10x10 の character 測定（[regression-10x10.md](regression-10x10.md)）: Simple Learning 1689.8 > Kadoka 1551.7 > Maru 1459.2（Random は基準）。
- 6 盤面の league（[slime-memory.md](slime-memory.md) の band）: Kadoka は Maru より強い方向だが、200 局の標本では判定が揺れる（undetermined）。
- 8 盤面の測定は未了。

## 完了時の運用

- family の Issue を閉じる時、この表の「状態」列を更新し、完了の根拠（文書・測定）へのリンクを書く。
- 新しい family を追加した時は、行を足し、親 Issue を `Parent:` で結ぶ。
- 未確認の欄は、確かめた時点で埋める。推測で埋めない。
