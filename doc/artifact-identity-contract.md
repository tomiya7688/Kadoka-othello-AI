# Artifact Identity Contract

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 成果物（Dataset・Model・Book・学習 run・リーグ記録・判定・ベンチマークなど）の同一性・系譜・昇格・保持・実行環境の契約を、1つの地図にまとめる。個々の詳細は各設計書に置く。
- 状態: 下の契約はすべて実装とテストがある。フルエンジンは同一性・envelope・宣言の往復（`parse_full_engine_manifest`）・パッケージとの整合（`require_full_engine_package`）まで。エンジン本体の組み立てとの接続は未完了（#354・#355 の子 Issue）。
- 最終確認日: 2026-12-09

## 原則

- 同一性は内容の fingerprint で決まる。場所（locator）・表示名・作成日時・ライセンスは含めない。
- 生成済みの成果物は変えない。役割（champion・candidate）は fingerprint への別名として切り替える。
- 親は必ず先に登録されている。親が欠けた系譜や循環は拒否する。

## 契約の地図

| 契約 | 役割 | 実装 | テスト |
| --- | --- | --- | --- |
| envelope と fingerprint | 同一性 | `artifact_envelope.hpp` | `artifact_envelope_tests` |
| 系譜の問い合わせ・報告 | 親を辿る | `provenance_lineage`・`provenance_report` | `artifact_envelope_tests` |
| 規則の混在の拒否 | Standard と Misère を混ぜない | `check_rules_compatibility` | `artifact_envelope_tests` |
| 世代の鎖・教師の固定 | 学習の由来 | `check_generation_chain`・`require_teacher_pin` | `artifact_envelope_tests` |
| 登録簿と役割 | 不変の成果物と別名 | `ArtifactRegistry` | `artifact_registry_tests` |
| 昇格の2相・排他・CAS | チャンピオンの切り替え | `PromotionTransaction`・`ChampionLock`・`compare_and_swap_champion` | `promotion_transaction_tests` |
| 保持と削除 | 回収の候補 | `protected_artifacts`・`retention_roots`・`collect` | `artifact_envelope_tests`・`artifact_registry_tests` |
| 世代の確定 | 途中で止まらない書き込み | `write_generation_atomically` | `artifact_generation_tests` |
| 入力契約・手の表現 | 学習と実行の一致 | `InputContract`・`MoveEncoding` | `input_contract_tests`・`move_encoding_tests` |
| 指標・比較 | 単位と家族 | `MetricDescriptor`・`comparability_problem` | `metric_registry_tests` |
| 実行環境 | 結果の比べやすさ | `ExecutionEnvironment` | `artifact_adapter_tests` |
| 設定の段 | 上書きの順序 | `resolve_config`・`resolve_config_strict` | `config_layers_tests` |
| AI の実体の段階 | 対局ごとの状態 | `AIInstanceLifecycle` | `ai_instance_lifecycle_tests` |
| 昇格の判定（統合） | 対象・系譜・隔離・環境を1つの報告にまとめる | `evaluate_promotion_gate` | `promotion_gate_tests` |
| フルエンジン | 同一性・宣言の往復・パッケージの親と整合 | `full_engine.hpp` | `full_engine_tests` |
| データの役割 | 学習・調整・ベンチマーク・最終検証の隔離 | `check_role_disjoint`・`inherited_role`・`check_final_holdout_isolated` | `data_roles_tests` |
| 依存の向き | 基盤が上位に依存しない | `tools/check_layers.py` | ゲート |

## 残りの作業

- モデル・Book・フルエンジンを1つの昇格としてまとめるテスト。
- Mine・Defense・Evaluate Learning への入力契約の適用（#406）。
- 外部 AI の応答の再利用の扱い（#452）。

## 関連

- [doc/artifact-envelope.md](artifact-envelope.md): envelope・系譜・登録簿・昇格の詳細
- [doc/model-data.md](model-data.md): 記録の形式と同一性
- [doc/ai-league.md](ai-league.md): リーグの記録・指標・実行環境
- [doc/input-contract.md](input-contract.md): 入力契約
- [doc/move-encoding.md](move-encoding.md): 手の表現
- [doc/config-precedence.md](config-precedence.md): 設定の段
- [doc/ai-instance-lifecycle.md](ai-instance-lifecycle.md): AI の実体
- [doc/seed-context.md](seed-context.md): 乱数の文脈
- [doc/position-identity.md](position-identity.md): 局面の同一性
- [doc/architecture.md](architecture.md): 依存の向き
