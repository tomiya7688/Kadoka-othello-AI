# 兄弟プロジェクト連携方針

> 状態: 最新 / 最終確認日: 2026-12-23 / 関連文書: [兄弟手法の移植履歴](sibling-method-provenance.md)、[Family Model Metadata](family-model-metadata.md)
>
> 要約: 3つの Kadoka AI は別ゲームの別実装として、思想・境界・再利用できる手法だけを共有します。ゲーム固有の最適化は共通化しません。適用範囲は、この repository から確認できる Othello 側の方針です。

Kadoka Othello AI / Kadoka Shougi AI / Kadoka Tetris AIは兄弟プロジェクト。

ゲーム固有実装を最低共通分母へ押し込まず、実証済みの開発手法・境界・AI研究基盤を相互利用する。

- `tomiya7688/Kadoka-othello-AI`
- `tomiya7688/Kadoka-shougi-ai`
- `tomiya7688/kadoka_tetris_ai`

## 文書言語

Othello側の仕様・設計・運用文書は**日本語を正本**とする。

兄弟から英語文書・実装方針を取り込む場合も、Othello側へ採用した仕様は日本語正本へ記録する。

詳細: `doc/document-language-policy.md`

## 共通Invariant

### Authoritative Core

AI outputはproposalでありauthoritative stateではない。

Game/rules Coreがproposalを検証し、canonical state transitionを所有する。

character AIが意図的に弱い/illegal actionを提案してもrule validationを迂回しない。

### Runtimeを小さく保つ

match-time Runtimeにはgame/inference実行に必要なものだけ置く。

training、model creation、conversion、rich analysis、report、大規模Dataset processingはCreator/tooling。

Runtimeから上位toolingへ依存しない。

### Correctness before strength

search/model strengthよりrule correctnessとdeterministic reproductionを先に守る。

canonical stateを壊す、またはdebug再現できない高速AIを成功とみなさない。

### Deterministic seam

random behaviorは可能な限りexplicit seedを受ける。

benchmark/AI比較はfixed input/seed + bounded runtimeを使う。

### Semantic action boundary

human/AIはいずれも最終的に同じauthoritative game-action validationへ到達する。

UI/protocol transportを第2 rules engineにしない。

### Hot-path flexibility

責務分離がdefault。

ただしmove generation、search、evaluation、rollout等でabstraction overheadが実測上問題なら局所最適化を許可する。

performance exceptionでもlayer dependency directionは壊さない。

## 共通AI backend vocabulary

概念名を可能な範囲で共有する。

- `native`
- `dynamic_library`
- `external_process`
- `script`
- `network`

game state/action typeは各ゲーム固有。

backendはaction/resultをproposalし、authoritative Game Coreが適用する。

Othelloのpackage interface `python` は互換名で、概念上はshared `script` category。

external/process/script transportをCoreへ入れない。

high-throughput pathはper-move process startよりpersistent / in-process / nativeを優先する。

## 兄弟から採用したもの

### Kadoka Shougi AI

- correctness-before-strength
- engine resultはCore validationまでnon-authoritative
- C++ `.clang-format` / `.clang-tidy`
- narrow engine/runtime/core dependency
- native/process/script/network等のbackend vocabulary
- BoardState / GameAux分離型Game Record

### Kadoka Tetris AI

- deterministic seed/input
- Headless-first test
- source CIとWindows artifact validationを別evidenceとする
- one-command build
- 実施していないGUI/artifact検証を成功扱いしない

### Kadoka Othello AI

- Runtime / Creator分離
- context reduction / task routing
- compact mechanical rule checker
- model/package assetとexecution toolingの分離
- canonical JSON stateとnative typed hot pathの意味論統一

## Cross-project adoption

project-wide workflow、CI、checker、model/package convention、major runtime boundaryを追加/変更する前に兄弟実装を短く確認する。

採用条件:

1. 同じ問題が存在する。
2. このゲームのsemantics/performanceを維持できる。
3. maintenance costが妥当。
4. このrepositoryでlocal validationできる。

language/game-specific detailを機械的にcopyしない。

## CI baseline

```text
static / policy check
  -> source build / unit test
  -> deterministic / Headless smoke
  -> distribution影響時はplatform/artifact build
```

OthelloはLinux CMake build/testとWindows developer artifact CIを持つ。

portable distribution境界を定義・smoke testするまではWindows artifactを正式distributionと呼ばない。

## 実装原則の対応（Issue #13）

Issue #13 の「共通実装原則」を、Othello側でどの文書が担うかを次の表で示します。ここには要約だけを書き、詳細は各文書を正本とします。

| Issue #13 の原則 | Othello側の正本 |
| --- | --- |
| Game Coreはルール・状態・合法操作・状態遷移・終局判定に集中する | [Canonical Core API](core-api.md) |
| GUI / 学習 / Dataset / 外部Transport / 画面認識をCoreへ混ぜない | [AI Runtime / AI Creator境界](runtime-creator-boundary.md) |
| AIは読み取り用State/Observationを受け取り、Move/Actionを返す | [AI Protocol](ai-protocol.md) |
| AI出力はGame Core側で必ず検証する | 本書「共通Invariant」の Authoritative Core |
| 内蔵AI / 外部AI / Python / C++ / 他言語をAdapterで吸収する | [External AI Protocol](external-ai-protocol.md)、[Script Evaluator](script-evaluator.md) |
| RuntimeからCreator/Training/Analysisへ逆依存しない | [AI Runtime / AI Creator境界](runtime-creator-boundary.md) |
| seed / config / model version / search conditionを保存し、再現可能にする | [SeedContext と Seed 導出](seed-context.md)、[Family Model Metadata](family-model-metadata.md) |

## 共通化するもの・しないもの

兄弟プロジェクト間で共有するのは、思想・境界・再利用できる手法です。ゲーム固有のルール、探索特性、ホットパスは各プロジェクトで最適化します。

| 区分 | 対象 | 扱い |
| --- | --- | --- |
| 共有する（思想・境界） | Core / Runtime / Creator の依存方向、Adapter による外部AI吸収、Headless 実行、deterministic seed | 文書と検査で揃えます |
| 共有する（語彙・メタデータ） | backend 分類（`native` など）、model/package metadata の項目名と意味 | 項目名と意味を揃えます。バイナリ形式は揃えません |
| 共有する（研究基盤） | Dataset Pool、provenance、League、Champion/Candidate ゲート、confidence、relabel | 概念と検査項目を揃えます。閾値や実装は各ゲームで決めます |
| 共有しない（ゲーム固有） | ルール、合法手生成、評価関数、盤面表現、探索のホットパス | 各プロジェクトで最適化します |
| 共有しない（Othello 固有契約） | 下記「Othello固有Core API」 | 兄弟の都合で変更しません |

## Othello固有Core API

兄弟間で State / Observation 境界の考え方は共有しますが、Othello の正規 Core API は次の内容に固定します。

- JSON が正規の交換形式です。
- 状態入力は盤面・手番・時間情報だけです。
- 合法手一覧は Core API に含めません。
- 違法手は盤面と手番を変えず、invalid-move event を返します。
- 圧縮・binary・tensor などは AI Creator / Dataset Tooling 側で扱います。

この契約は Othello 固有です。兄弟との共通化を理由に、合法手付きの I/F や別の binary Core API へ戻しません。詳細は [Canonical Core API](core-api.md) を参照してください。

## Othelloから兄弟へ提供する設計

Othello で先行している次の設計を、兄弟プロジェクトが参照できる候補として扱います。

| 設計 | Othello 側の文書 |
| --- | --- |
| AI Runtime / AI Creator の分離 | [AI Runtime / AI Creator境界](runtime-creator-boundary.md) |
| `AIPackage` 的なパッケージ概念 | [AI Package仕様](ai-package.md) |
| `manifest.json -> model descriptor -> assets` の構成 | [AI Package仕様](ai-package.md)、[Kadoka Model Format](model-format.md) |
| native 高速経路と外部 Transport 経路の分離 | [AI Protocol](ai-protocol.md)、[External AI Protocol](external-ai-protocol.md) |
| 通常推論と解析用 API の分離 | [Canonical Core API](core-api.md) |
| Runtime に必要な asset interpreter と Creator 専用変換の分離 | [Model Data Conversion](data-conversion.md) |
| Adapter / Loader による外部 AI 吸収 | [External AI Protocol](external-ai-protocol.md) |
| exact solver など専門 solver への段階 handoff | [standard ExactSolver 契約](exact-solver.md) |

Headless Runner は [Build](build.md) と [Coding Rules](coding-rules.md) の方針に従います。

## 将棋からOthelloへ取り込む候補

将棋側の設計は、Othello では次の文書で具体化しています。

| 候補 | Othello 側の文書 |
| --- | --- |
| Dataset Pool / Dataset Recipe、provenance、dataset 分離 | [Dataset Pool / Dataset Recipe](dataset-pool.md) |
| AI League / Elo / Glicko / rating uncertainty | [AI League](ai-league.md) |
| Champion / Candidate 昇格ゲート | [AI League](ai-league.md) |
| confidence / uncertainty | [Confidence / Uncertainty](confidence-uncertainty.md) |
| Multi-engine Relabeling / Active Re-evaluation | [Multi-engine Relabeling](multi-engine-relabeling.md) |
| Raw / Integrated / Full 階層評価 | 未整理です。Othello の Top AI 設計へ適用できるか、別途判断します。 |
| checkpoint / pause / resume | [Training Execution](training-execution.md) |
| Orchestrator による計算予算管理、推論モード | [SearchBudget / SearchDeadline](search-budget.md) |
| 過去世代 / Hall of Fame 再利用 | [AI League](ai-league.md) |
| Dataset 多様性の維持・生成元偏りの監視 | [Dataset Pool / Dataset Recipe](dataset-pool.md) |

## Tetrisからオセロへ取り込む候補

| 候補 | Othello 側の扱い |
| --- | --- |
| Observation 境界 | 外部画面認識 AI など、必要な経路だけに適用します。内蔵 Runtime は盤面の ground truth を直接持つため、Observed / Belief の分離は必要な経路だけに限ります。 |
| Observed / Internal(Belief) / Predicted State の分離 | 上と同じ条件で適用します。 |
| semantic action と入力 Adapter の分離 | [External AI Protocol](external-ai-protocol.md) |
| seed・設定・操作履歴による再現性 | [SeedContext と Seed 導出](seed-context.md) |
| Dynamic Node Budget | 未実装です。Othello 探索へ適用する実験を、Issue として別途起票します。 |
| Decision / Search / Execution / Vision 等の分離 | [AI Runtime / AI Creator境界](runtime-creator-boundary.md) |
| 配布ビルドの smoke test を CI で維持する | [Build](build.md) |

## AI手法の相互導入レビュー

兄弟プロジェクトのいずれかが新しい汎用 AI 手法を採用したら、Othello 側でも採用可能性をレビューします。

1. 対象手法を、探索・評価・学習・データ・評価統計のどれに当たるかで分類します。
2. Othello で同じ問題が存在するかを確かめます。
3. 採用条件を確かめます。teacher 品質、calibration、leakage guard、統計評価、同 budget 比較を含めます。
4. 採用するなら Issue を起票して実験対象に入れます。不採用なら、理由を該当文書か Issue に残します。
5. 採用が決まったら、移植履歴 [兄弟手法の移植履歴](sibling-method-provenance.md) に記録します。

対象になりやすい手法の例は次のとおりです。

- Alpha-Beta、NegaMax、Beam、Best-first、MCTS、UCT、PUCT
- move ordering、transposition、iterative deepening
- Dynamic budget、confidence routing
- Policy / Value / Q、Expert Iteration、search distillation
- self-play、league training、specialist、exploiter
- bad-move / risk learning、path-aware learning
- Pure Tree / Tuned Tree、randomizer、deterministic mode
- opponent modeling、active relabeling、auto tuning

## 共通モデル metadata

model / package の共通項目は [Family Model Metadata](family-model-metadata.md) で定めます。Issue #13 の候補項目（`model_name`、`model_version`、`architecture`、`format_version`、`game`、`runtime_requirements`、`search_config`、`training_recipe`、`dataset_provenance`、seed / deterministic 設定、`benchmark_results`、`license`、`created_at`）は、そこで意味を揃えます。

バイナリ形式の完全共通化は必須にしません。兄弟横断の Model Hub は将来の目標とし、現時点では実装しません。

## 開発体験の統一

C++ 系は、可能な範囲で次を揃えます。

- CMake、`build.bat`、headless path、automated tests
- `.clang-format`、`.clang-tidy`
- CI の build / test / static analysis
- README 以外の詳細設計は `doc/` に置く
- 機能単位の変更
- 実装エージェント向けの短い作業ルール（`AGENTS.md` は必要資料へのリンクだけ）

ディレクトリ名やクラス名までは揃えません。

## ライセンスと provenance

- MIT 側コードの再利用は MIT 条件を守ります。
- キャラクター名・見た目などの別ライセンス領域を Core / AI 実装へ混ぜません。
- 外部由来の手法は、アルゴリズムとコードのライセンスを分けて判断します。
- 移植元プロジェクト・元 Issue・参考資料を、[兄弟手法の移植履歴](sibling-method-provenance.md) に記録します。

## 同期の運用（対象・方法・頻度・記録）

兄弟プロジェクトとの方針のずれを防ぐため、次の手順で同期します。

### 対象

- 共通実装原則（この文書の「共通Invariant」「共通化するもの・しないもの」）
- AI手法の採用・検討・不採用（[兄弟手法の移植履歴](sibling-method-provenance.md)）
- 共通モデル metadata（[Family Model Metadata](family-model-metadata.md)）

### 方法

1. 兄弟側の該当文書（設計・Issue 本文）を読み、Othello 側の文書と項目ごとに照合します。
2. 食い違いがあれば、Othello 側の文書を正本として修正します。兄弟側は、この repository から変更しません。
3. 兄弟側へ提案する内容は、兄弟側の Issue に本文リンクとして書きます。兄弟側の内容を理由なしに複製しません。
4. 採用・不採用の判断は、「AI手法の相互導入レビュー」の手順に従います。

### 頻度

- 「Review trigger」に該当する変更を行った時は、その作業の中で照合します。
- 上記以外は、四半期ごとに Issue #13 の完了条件を見直し、残件を確認します。

### 記録の形式

- 採用・検討・不採用の変化は、[兄弟手法の移植履歴](sibling-method-provenance.md) の表に追記します。
- 照合の結果（日付・対象文書・一致または修正内容）は、Issue #13 の進捗コメントに書きます。
- 記録には個人情報・認証情報を含めません。

### この環境の制約

この作業環境から兄弟 repository（Kadoka Shougi AI・Kadoka Tetris AI）の内容は取得していません。そのため、次の項目は未確認です。

- 兄弟側から Othello 側へのリンクの有無
- 兄弟側の文書・Issue と本文書の照合結果
- 兄弟側との方針すり合わせ

これらは、兄弟 repository を読める環境で上記の手順に従って確認します。

## Review trigger

次を変更するとき兄弟repositoryを再確認する。

- CI/build/release
- common AI/engine protocol
- Runtime/Creator、runtime/tooling boundary
- deterministic benchmark method
- package/model format
- dependency checker / coding-policy automation
- distribution/artifact validation
- Dataset / provenance / Champion-Candidate等の共通研究基盤
- 文書運用のようなproject-wide policy

目標はshared learningであり、実装を強制的に同一化することではない。
