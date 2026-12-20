# 設計書 目次

> 状態: 最新 / 最終確認日: 2026-12-20 / 正本: `doc/`（日本語）

この目次は設計書の入口です。設計書の本文は `doc/` にあり、このページはそこへのリンクだけを置きます。

## このページの使い方

- まず読む: [ビルド手順](../doc/build.md)、[現在実装](../doc/current-state.md)、[アーキテクチャ](../doc/architecture.md)
- 機能を変更する: 下の「文書一覧」から該当行を選ぶ。
- 読む範囲を絞る: [Context Routing](../doc/context-routing.md)
- 文書言語: [文書言語ポリシー](../doc/document-language-policy.md)

## 正本と更新ルール

- 設計の正本は `doc/`。このページは要約とリンクだけを置く。
- 設計を変えたら、同じ作業で該当文書を更新し、最終確認日を直す。
- 設計書のルール: `.claude/cloud-rules/DESIGN_DOCS_RULES.md`

## 文書一覧

| 文書 | 何が分かるか |
| --- | --- |
| [AI Creator](../doc/ai-creator.md) | AI Creatorの役割と仕様 |
| [AI League](../doc/ai-league.md) | AI Leagueの仕様 |
| [AI Package仕様](../doc/ai-package.md) | AIパッケージの仕様 |
| [AI Protocol](../doc/ai-protocol.md) | AIのプロトコル |
| [Build](../doc/build.md) | ビルド手順、CI（LeakSanitizer確認） |
| [Coding Rules](../doc/coding-rules.md) | コーディング規約 |
| [Confidence / Uncertainty](../doc/confidence-uncertainty.md) | 信頼度・不確実性・再評価優先度 |
| [Context Routing](../doc/context-routing.md) | AI支援変更で読む範囲の索引 |
| [Canonical Core API](../doc/core-api.md) | コアAPIの仕様 |
| [プロジェクト入口（README）の設計](../doc/project-entry.md) | README を初見利用者向けの入口として再構成する方針と構成 |
| [現在実装](../doc/current-state.md) | 現在の実装状態の索引 |
| [Model Data Conversion](../doc/data-conversion.md) | モデルデータの変換 |
| [State / Dataset Format](../doc/data-format.md) | 状態・データセット形式 |
| [Dataset Pool / Dataset Recipe](../doc/dataset-pool.md) | データセットプール・レシピ |
| [Feature Ablation](../doc/feature-ablation.md) | handcrafted feature の ablation runner と比較 report |
| [文書言語ポリシー](../doc/document-language-policy.md) | 設計書の言語方針 |
| [External AI Protocol](../doc/external-ai-protocol.md) | 外部AIのプロトコル |
| [Persistent External AI Session](../doc/external-ai-session.md) | 外部AIセッションの仕様 |
| [Kadoka AI Family Model Metadata](../doc/family-model-metadata.md) | ファミリーモデルのメタデータ |
| [Game Record v1](../doc/game-record-v1.md) | 対局記録 v1 |
| [学習の実行環境と運用](../doc/training-execution.md) | 学習を回す資源の予算、長時間ジョブ、成果物の置き場所 |
| [Kadoka Model Record v1](../doc/model-data.md) | モデル記録 v1 |
| [Kadoka Model Format](../doc/model-format.md) | モデル形式 |
| [Multi-engine Relabeling](../doc/multi-engine-relabeling.md) | 複数エンジンによる再ラベル付けと再評価 |
| [Obake Kadoka AI](../doc/obake-kadoka.md) | Obake Kadoka AI |
| [Obake Maru AI](../doc/obake-maru.md) | Obake Maru AI |
| [AI Runtime / AI Creator境界](../doc/runtime-creator-boundary.md) | 実行系とAI Creatorの境界 |
| [Pure Monte Carlo AI](../doc/pure-monte-carlo.md) | 評価関数なしの一様 playout 勝率 AI（`kadoka.pure_monte_carlo`）と共通 playout 基盤 |
| [Script Evaluator](../doc/script-evaluator.md) | Script Evaluatorの仕様 |
| [Script Evaluator Runtime](../doc/script-evaluator-runtime.md) | Script Evaluatorの実行系 |
| [兄弟プロジェクト連携方針](../doc/sibling-project-alignment.md) | 兄弟プロジェクトとの連携方針 |
| [兄弟手法の移植履歴](../doc/sibling-method-provenance.md) | 兄弟由来の手法の採用・検討の経緯 |
