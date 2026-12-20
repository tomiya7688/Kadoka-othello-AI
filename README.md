# Kadoka Othello AI

> 要約: Kadoka Othello AI は、C++17 で作るオセロの Core・AI 実行系・AI 作成ツールをまとめたプロジェクトです。6x6 / 8x8 / 10x10 に対応し、個性のあるキャラクター AI、外部 AI との接続、学習データと対局基盤の研究を含みます。現時点で動く経路は Headless 対局と CLI 中心です。GUI は未完成です。
>
> この README は、このリポジトリを初めて見る人が迷わないための入口です。詳しい仕様は [設計書の目次](doc/README.md) から辿ってください。
>
> この文書は日本語を正本とします。文書言語の方針は [文書言語ポリシー](doc/document-language-policy.md) を参照してください。

## 1. このプロジェクトは何か

Kadoka Othello AI は、オセロを題材にした C++ プロジェクトです。次の要素を含みます。

- **Othello Core**: 盤面、合法手、パス、終局判定を扱う中核。6x6 / 8x8 / 10x10 を同じ可変盤面実装で扱います。
- **AI Runtime**: AI パッケージを読み込み、手を提案させる実行系。AI の出力は「提案」であり、合法性と状態遷移は Core が決めます。
- **AI Creator**: AI の解析、比較、ベンチマーク、変換を行う作成・検証ツール。
- **Headless 実行**: 画面なしで対局を大量に回し、データを出力します。
- **Dataset / Game Record**: 対局記録と学習用データの形式、データセットの管理。
- **AI League**: 複数の AI を対局させ、レーティングで比べる基盤。

「強い AI を 1 つ作る」だけのプロジェクトではなく、AI を作る・比べる・記録する仕組みを一緒に育てているプロジェクトです。

## 2. 現在できること / まだできないこと

### できること（実装済み）

- 6x6 / 8x8 / 10x10 のオセロ Core（合法手、パス、終局判定）
- Headless 対局と、対局記録（Game Record v1）の JSONL 出力
- AI パッケージ（`manifest.json`）の読み込みと実行
- キャラクター AI: Obake Kadoka、Obake Maru（ともに空きマスを自分で評価し、重み付きの乱数を使います）
- 基準 AI: Random AI、純粋モンテカルロ AI
- Script Evaluator（Python プロセス、ネイティブプロセス、ネイティブのインプロセス実行）
- 外部 AI との接続（外部 AI プロトコル）
- AI League（Glicko によるレーティング、対戦スケジューラ、対局記録との接続）
- Dataset Pool / Recipe（データセットの出所と重複排除）
- 信頼度・不確実性、複数 AI による再評価（relabel）、教師品質の派生
- AI Creator（解析、比較、変換、パッケージ取り込み）

具体的な状態は [現在実装](doc/current-state.md) にまとめています。

### まだできないこと（未実装・未接続）

- GUI による対局（未完成）
- WASM 版 Script Evaluator（予約済みですが未実装）
- 本番のキャラクター AI への、ネイティブインプロセス Evaluator の接続
- Windows 開発者ビルドの正式な配布パッケージ化（現在は開発者向けの成果物です）
- 設計書に「設計・未実装」と書かれた機能（例: 対局の時間制御、一部の評価器の接続）

「設計書がある」ことは「実装済み」を意味しません。実装の有無は必ず [現在実装](doc/current-state.md) と各設計書の状態欄で確認してください。

## 3. どこに何があるか

| 場所 | 役割 |
| --- | --- |
| `src/` | C++ のソースコードと対応するヘッダ（本体） |
| `src/tests/` | CTest で実行されるテスト |
| `src/misere/`・`src/simple_learning/`・`src/kadoka_othello/` | 負けオセロ AI、10x10 の軽量モデル、オセロ本体の一部など、責務ごとの下位ディレクトリ |
| `doc/` | 仕様・設計書（正本） |
| `docs/` | 設計書の目次（入口） |
| `samples/` | サンプル入力、Evaluator の例、局面ファイル |
| `official/` | 公式プリセットと公式 AI（ライセンスが別） |
| `tools/` | 変換・検査・補助のツール（Python など） |
| `evaluation/` | 評価・レビューの基準 |
| `.github/` | CI 設定 |

`src/` の中身は責務ごとに整理を進めています（Core / Runtime / Creator / Dataset / Models など）。整理の方針と現在の構成は [アーキテクチャ](doc/architecture.md) を参照してください。

### 重要な入口

- [設計書の目次](doc/README.md): 機能ごとに何の文書があるかの一覧
- [現在実装](doc/current-state.md): いま実装されている範囲
- [アーキテクチャ](doc/architecture.md): 全体の構成と責務の境界
- [Canonical Core API](doc/core-api.md): 盤面・手番・時間の正準形
- [データ形式](doc/data-format.md): 状態・データセットの形式
- [Game Record v1](doc/game-record-v1.md): 対局記録の形式
- [AI Runtime / AI Creator 境界](doc/runtime-creator-boundary.md): 実行系と作成ツールの依存方向
- [AI パッケージ仕様](doc/ai-package.md): AI の配布単位

AI 支援で開発する場合は、[AI_CONTEXT.md](AI_CONTEXT.md)（短い入口）と [AGENTS.md](AGENTS.md)（作業ルールへの索引）から始めてください。

## 4. まず試す

現時点で一番早く動かせるのは、Headless 対局です。GUI はまだありません。

### Windows（開発者向けビルド）

リポジトリ直下で次を実行します。CMake 設定、規則検査、Release ビルド、CTest までを行います。

```bat
build.bat
```

ビルド後、次のように Headless 対局を実行できます。引数は `games board_size legacy_state_output seed` の順です。

```bat
build\Release\kadoka_othello_headless.exe 10000 8 dataset.jsonl 12345
```

Game Record v1 の BoardState と GameAux を出力する場合:

```bat
build\Release\kadoka_othello_headless.exe 100 8 - 12345 - - board-state.jsonl game-aux.jsonl
```

ビルドの詳細と必要な環境は [ビルド手順](doc/build.md) を参照してください。

### Linux（CMake + Ninja）

```bash
cmake -G Ninja -S . -B build
ninja -C build
```

CTest の実行方法、ビルドの前提条件、CI で行っている検証は [ビルド手順](doc/build.md) にまとめています。

## 5. AI の種類と入口

| AI | 種類 | 入口 |
| --- | --- | --- |
| Random AI | 基準（control） | [Random AI](doc/random-ai.md) |
| Pure Monte Carlo AI | 評価関数なしの基準 | [Pure Monte Carlo AI](doc/pure-monte-carlo.md) |
| Obake Kadoka AI | キャラクター AI | [Obake Kadoka AI](doc/obake-kadoka.md) |
| Obake Maru AI | キャラクター AI | [Obake Maru AI](doc/obake-maru.md) |
| Script Evaluator | 評価器の実行系 | [Script Evaluator](doc/script-evaluator.md) |
| 外部 AI | 外部プロセスの AI | [外部 AI プロトコル](doc/external-ai-protocol.md) |

AI の一覧と親子 Issue、強さの状況は [AI family の一覧](doc/ai-family-catalog.md) にあります。

## 6. 設計書への目次

設計書の一覧は次の 2 か所にあります。

- [設計書の目次（docs/README.md）](docs/README.md): 読みたい機能から文書を選ぶための入口
- [設計書の目次（doc/README.md）](doc/README.md): 機能ごとの親ページと状態の一覧

設計の正本は `doc/` にあります。`docs/` は目次だけを置きます。

## 7. 開発者向けの情報

ここから先は、開発・検証・貢献に関する情報です。

### ビルドと CI

- [ビルド手順](doc/build.md): ビルド、CTest、Headless smoke
- CI: Linux は CMake build、CTest、固定 seed の Headless smoke、Creator 無効の Runtime-only 検証を行います。Windows は `build.bat`、Headless smoke、開発者向けの成果物アップロードを行います。Windows の成果物は開発者向けビルドであり、正式な配布パッケージではありません。

### AI 支援開発

リポジトリ全体を先に読み込まず、[AI_CONTEXT.md](AI_CONTEXT.md) から始めてください。

```text
python tools/context_route.py --list
python tools/context_route.py script-evaluator
python tools/next_issue.py
```

- [AI_CONTEXT.md](AI_CONTEXT.md): AI 支援開発の短い入口
- [コンテキストルーティング](doc/context-routing.md): 作業内容から読むべき source / tests / docs を選ぶ索引
- [AGENTS.md](AGENTS.md): 実装エージェント向けの作業ルールへの索引

### コーディング規約

- [コーディング規約](doc/coding-rules.md): プロジェクト固有の規約と、Runtime hot path の例外
- C++ の書式と静的解析の基準は、兄弟プロジェクトと `.clang-format` / `.clang-tidy` を共有しています。

### 兄弟プロジェクト

Kadoka Shougi AI と Kadoka Tetris AI は兄弟プロジェクトです。CI、検証、コンテキスト・ルーティング、Runtime / Tooling の境界など、ゲーム固有の意味や hot path の性能を壊さずに使える手法を相互に取り入れています。詳細は [兄弟プロジェクト連携方針](doc/sibling-project-alignment.md) を参照してください。

### 文書の検査

```text
python3 tools/check_docs.py
python3 tools/check_links.py doc/*.md
```

## 8. ライセンスと素材

- コア部分、AI 作成ツール本体、ビルドスクリプト、通常の文書: Apache License 2.0（`LICENSE`。著作表示は `NOTICE`）
- 公式プリセット（random・slime）と公式 AI（obake_kadoka・obake_maru）: `official/` に分けています。個人利用は可能ですが、再配布は作者へ事前に相談してください（`official/LICENSE.md`）。
- Kadoka（かどか）/ Maru（まる）のキャラクター素材: Obake Character License v1.1（`CHARACTER_LICENSE.md`）
- その他の名前付き AI キャラクター、その設定・identity・専用素材: Kadoka AI Character License v1.0（`AI_CHARACTER_LICENSE.md`）
- モデルのアルゴリズム、学習済み重み、データセットは、明示されている場合に個別のライセンスを持つことがあります。
