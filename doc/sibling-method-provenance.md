# 兄弟手法の移植履歴

> 状態: 最新 / 最終確認日: 2026-12-20 / 関連文書: [兄弟プロジェクト連携方針](sibling-project-alignment.md)、[Family Model Metadata](family-model-metadata.md)

## 要約

この文書は、兄弟プロジェクト（Kadoka Shougi AI・Kadoka Tetris AI）由来の手法・設計を Othello 側で採用・検討した経緯を記録します。採用の判断は [兄弟プロジェクト連携方針](sibling-project-alignment.md) の「AI手法の相互導入レビュー」に従います。

対象は、この repository で確認できる範囲です。兄弟側の Issue は本文にリンクだけを書き、この文書から兄弟側を開いたり変更したりはしません。

## 記録の項目

| 項目 | 意味 |
| --- | --- |
| 手法 | 移植または参照した手法・設計の名前 |
| 移植元 | 兄弟プロジェクト名（将棋・Tetris）、または外部の参考資料 |
| Othello 側 Issue | 採用・検討を扱う Othello 側の Issue 番号 |
| 設計書 | Othello 側で正本となる文書 |
| 状態 | 採用・検討中・保留・不採用のいずれか |
| 理由 | 採用または不採用の理由（不採用は必須） |

## 移植履歴

| 手法 | 移植元 | Othello 側 Issue | 設計書 | 状態 | 理由・補足 |
| --- | --- | --- | --- | --- | --- |
| Champion / Candidate 昇格ゲート（SPRT 等） | 将棋 | #5 | [AI League](ai-league.md) | 採用（設計） | 同 budget の対局比較で昇格を判定します。 |
| AI League / Elo / Glicko-2 | 将棋 | #1 | [AI League](ai-league.md) | 採用（設計） | paired evaluation と rating uncertainty を扱います。 |
| calibrated confidence / uncertainty | 将棋 | #2 | [Confidence / Uncertainty](confidence-uncertainty.md) | 採用（設計） | 再評価の優先度を決めます。 |
| Multi-engine Relabeling（teacher 階層） | 将棋 | #3 | [Multi-engine Relabeling](multi-engine-relabeling.md) | 採用（設計） | teacher 品質を階層で扱います。 |
| Dataset Pool / provenance / leakage guard | 将棋 | #4 | [Dataset Pool / Dataset Recipe](dataset-pool.md) | 採用（設計） | D4 dedup を含めて leakage を防ぎます。 |
| PVS / MPC と UCT / PUCT の公平比較 | 将棋 | #6 | [Tree AI](../doc/current-state.md) | 検討中 | 同 budget での公平比較が前提です。 |
| teacher regret ベースの bad-move / risk learning | 将棋 | #7 | [Teacher Label](teacher-label.md) | 検討中 | teacher regret を学習信号に使います。 |
| Dynamic Node Budget | Tetris | 未起票 | [SearchBudget / SearchDeadline](search-budget.md) | 未着手 | Othello 探索への適用実験を、Issue として別途起票します。 |
| Observation / Observed・Belief 分離 | Tetris | 未起票 | [AI Runtime / AI Creator境界](runtime-creator-boundary.md) | 保留 | 内蔵 Runtime は ground truth を直接持つため、外部画面認識 AI など必要な経路だけに適用します。 |
| seed・設定・操作履歴による再現性 | Tetris | — | [SeedContext と Seed 導出](seed-context.md) | 採用済み | 既存の seed 設計に含まれます。 |
| semantic action と入力 Adapter の分離 | Tetris | — | [External AI Protocol](external-ai-protocol.md) | 採用済み | 既存の Adapter 設計に含まれます。 |
| Headless-first test、配布ビルドの smoke test | Tetris | — | [Build](build.md) | 一部採用 | CI の build / test は採用済みです。配布 artifact の正式扱いは未定です。 |
| C++ `.clang-format` / `.clang-tidy` | 将棋 | — | [Coding Rules](coding-rules.md) | 採用済み | 設定ファイルを repository に置きます。 |
| native / process / script / network の backend 分類 | 将棋 | — | [AI Protocol](ai-protocol.md) | 採用済み | 概念名を共有します。Othello の `python` は互換名として `script` に対応させます。 |
| Raw / Integrated / Full 階層評価 | 将棋 | — | 未整理 | 未整理 | Othello の Top AI へ適用できるかを、別途判断します。 |

## 不採用の記録

今のところ、不採用と判断した手法はありません。不採用にした場合は、理由と日付をこの表に追記します。

## 更新ルール

- 兄弟手法を採用・検討・不採用とした作業と同じ作業で、この表を更新します。
- 古い行は書き換えず、状態の変化を新しい行か理由の欄に追記します。
- 兄弟側の Issue 番号は、本文へのリンクとして書いてもかまいません。ただし、兄弟側の内容を理由なしに複製しないでください。
