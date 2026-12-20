# AI Creator

## 目的

`kadoka_othello_ai_creator` はGUIを介さずAI packageを解析・比較・benchmark・importする開発CLI。

Game Runtimeは通常 `think()` のmove proposalだけを使う。

AI Creatorは `inspect()` を利用し、candidate evaluation、policy/value、timing、diagnostics等の開発情報を取得できる。

## 局面入力（#150）

AI Creator の正規の局面入力は canonical な `kadoka.core_state.v1` JSON（`core-api.md` の CoreState）である。

- `analyze` / `compare` / `benchmark` / batch は同じ経路で読む（`parse_creator_position_text`）。
- JSON は `parse_core_state_json` で読み、盤面・手番・規則・時間（`time`）を `CreatorPosition` に保つ。
- JSON には手数が無いので、`CreatorPosition::ply` は 0 になる。Game Record の BoardState から作る時は（`creator_position_from_board_state`）その record の ply を入れる。
- 旧い text 形式（`size player ply` と盤面の行）は legacy の import adapter（`import_legacy_position_text`）として残す。text は一度 CoreState に正規化してから局面にし、第2の正規形式にはしない。

```text
samples/position_8x8.core.json   canonical（正規）
samples/position_8x8.txt         legacy（import adapter で読む）
```

## Commands

### 1 AIの解析

```bat
build\Release\kadoka_othello_ai_creator.exe analyze src\packages\random\manifest.json
```

position指定:

```bat
build\Release\kadoka_othello_ai_creator.exe analyze src\packages\random\manifest.json samples\position_8x8.core.json
```

出力:

- selected move
- inference time
- candidate move/value/policy
- diagnostics

### 複数AI比較

```bat
build\Release\kadoka_othello_ai_creator.exe compare samples\position_8x8.txt manifest_a.json manifest_b.json
```

各AIは同じboard / side-to-moveを受ける。

legal movesはCore APIから渡さず、必要なengineがCore rulesから派生する。

用途:

- model comparison
- regression check
- disagreement抽出

### Benchmark

```bat
build\Release\kadoka_othello_ai_creator.exe benchmark src\packages\random\manifest.json 10000 samples\position_8x8.txt
```

出力:

- iterations
- total_us
- average_us
- min_us
- max_us

Hyper Faster等のlatency-sensitive AI開発に利用できる。

### 推論の状態の扱い（#49）

Obake Kadoka / Maru のように `inspect()` が乱数や記憶を進める AI（stateful AI）は、前の局面の呼び出しで結果が変わる。Creator は次の2つを区別し、同じ実体を局面の間で使い回さない。

| 処理 | 実体の作り方 | seed | 対応する関数 |
| --- | --- | --- | --- |
| 単体解析（`analyze`） | 1 回作る | 指定値 | `run_creator_inference` |
| batch（独立局面） | 局面ごとに新しく作る | 全局面で同じ値 | `run_batch_analysis` |
| benchmark（cold） | 反復ごとに新しく作る。作成は計測の外 | 全反復で同じ値 | `benchmark_creator_ai` |

- batch は局面の並び順を変えても各局面の結果が変わらず、単体解析と同じ局面は同じ結果になる。
- benchmark の計測は、初回と同じ条件での inspect の時間になる。記憶や乱数の持ち越しは含まない。
- 状態を局面の間で持ち越す session 解析は、この処理では行わない（必要になった時に別の mode として追加する）。
- 作成数は batch で局面数、benchmark で反復回数と一致する。テスト `kadoka_creator_position_tests` で確認する。
- benchmark は反復ごとに実体を作るため、実体の作成が重い package（モデルを読むものなど）では全体の所要時間が「反復回数 × 作成時間」になる。計測値（平均・最小・最大）は作成時間を含まない。

### Format mapping一覧

```bat
build\Release\kadoka_othello_ai_creator.exe formats
```

Kadoka ModelRecord変換用のstatic mappingを表示する。

## AI import（copy_source）

要約: `import_ai_package()` は外部 AI 実体を package directory に `manifest.json` として宣言する。`copy_source` で source の扱いを決め、どちらでも生成 manifest の `entry` は load 時に必ず解決する。

- `copy_source=true`（既定）: source を package directory へ copy し、`entry` は basename（manifest 基準の相対 path）を書く。package directory を移動・配布しても entry は解決する。
- `copy_source=false`: source を copy せず、`entry` に source の絶対 path を書く。元の場所に source が残っている間だけ解決する。package directory だけを移動すると解決できず、source ごと移動・配布する場合は別途 copy が必要。
- どちらの場合も、source が無い・通常ファイルでない時は例外で止まり、manifest は作らず path も返さない。

確認: `src/tests/package_import_tests.cpp`（`kadoka_package_import_tests`）が両分岐の entry 解決と拒否条件を固定する。

## Position file

先頭行:

```text
<board_size> <black|white> <ply>
```

続けて `board_size` 行。

- `B`: black
- `W`: white
- `.`: empty

例:

```text
8 black 0
........
........
........
...WB...
...BW...
........
........
........
```

AI Creatorはboard/playerからCore rulesでlegal movesを必要時に再計算する。

## Inspection contract

`AIInspection`:

- selected move
- candidate list
  - move
  - value
  - policy
  - optional Q
- diagnostics

AIごとに全candidate情報を提供する義務はない。

Random AIはlegal setを内部生成し、uniform policyをminimal exampleとして返す。

## Runtimeとの分離

Game:

```text
CoreStateView
  -> AI think()
  -> move proposal
  -> Game validation
```

Creator:

```text
CoreStateView
  -> AI inspect()
  -> move
  -> candidates
  -> diagnostics
  -> benchmark data
```

通常Game pathへCreator analysisを混ぜない。

## 今後

Issueに従って追加する候補:

- selectable output codec
- conversion execution拡張
- candidate visualization export
- disagreement extraction
- dynamic-library loading
- per-stage timing
- candidate visualization exportの拡張


## Dataset Tool

Dataset Pool / RecipeはCreator Support側に置く。

```text
kadoka_dataset_tool validate <registry.jsonl>
kadoka_dataset_tool plan <registry.jsonl> <recipe.json>
kadoka_dataset_tool attach-recipe <metadata.json> <recipe.json> <output.json>
```

- `validate`: Dataset Registryとparent provenanceを検証
- `plan`: usage分離・game_id重複排除後の学習planを表示
- `attach-recipe`: 学習済みmodel metadataへRecipe snapshotを埋め込む

詳細: `doc/dataset-pool.md`


## Relabel Tool

Multi-engine RelabelingはCreator Support側に置く。

```text
kadoka_relabel_tool \
  <board-state.jsonl> <game-aux.jsonl|-> \
  <confidence.jsonl> <output.jsonl> \
  <source-dataset-id|-> \
  <max-positions> <max-engine-calls> \
  <max-exact-nodes> <max-elapsed-ms> \
  <all|top-k> <top-k> <sampler-seed> \
  [manifest[,rating,rd,seed,search-config] ...]
```

BoardState / Confidenceは `game_id + ply` でjoinする。

GameAux指定時は次のaccepted moveを元labelとして復元できる。

複数engine結果は個別に保存し、必要な終盤だけCreator-side exact solverへ回す。

詳細: `doc/multi-engine-relabeling.md`
