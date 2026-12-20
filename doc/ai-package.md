# AI Package仕様

## 要約

- package は読み込み時に宣言（manifest）と factory を持つ。実体（`IAIEngine`）は持たない（#444）。
- 対局ごとに `create_match_instance(MatchAIContext)` で実体を作る。乱数・記憶・外部プロセスは実体ごとに分かれ、対局の間で漏れない。
- 組み込み AI のモデル設定と評価器の読み込み元は、読み込み時に一度だけ読み、読み取り専用で共有する。
- league は package をリーグ全体で一度だけ読み、対局ごとに実体を作って、対局の終わりに `end_game` を呼ぶ。
- 乱数 stream の導出（`SeedContext` と `derive_seed`）は `doc/seed-context.md` を参照する（#455）。

## 目的

built-in / external AIを共通package contractで扱う。

Game-facing入力:

- current board
- side to move
- time

legal move listは含まない。

出力:

- selected move proposal

development toolは追加でinspection dataを要求できる。

## 標準package

```text
my_ai/
  manifest.json
  metadata.json
  model.json | model.bin | model-specific files
  optional runtime files
  optional assets/
```

- `manifest.json`: package entry point
- `model`: separate model dataが不要なengineではoptional
- `metadata`: legacy/internalではoptional、新規distribution modelでは推奨

例:

```json
{
  "id": "kadoka.obake_kadoka",
  "name": "Obake Kadoka",
  "version": "0.1.0",
  "protocol_version": 1,
  "board_sizes": [6, 8, 10],
  "interface": "native",
  "entry": "builtin:kadoka.obake_kadoka",
  "model": "model.json",
  "metadata": "metadata.json",
  "capabilities": ["move", "inspection", "dataset_generation"]
}
```

## Required manifest fields

- `id`
- `name`
- `version`
- `protocol_version`
- `board_sizes`
- `interface`
- `entry`

読み込み時の検証（fail closed）:

- 必須項目の欠落・型不正は拒否する。欠落を既定値で埋めて成功扱いにしない
- `protocol_version` は対応する版（`1` と `2`）だけを受け入れる。`0`・`3` 以上・小数・文字列は拒否する
- `interface` は既知の値だけを受け入れる。`entry` は空文字を拒否する
- v1 の `board_sizes` は必須で、空を拒否する。各要素は偶数・4以上・64以下の整数で、重複を拒否する
- 呼び出し側（リーグなど）は、manifest に宣言された盤面以外へ暗黙に広げない

Optional:

- `model`
- `metadata`
- `capabilities`
- external/script用 `transport`, `executable`, `timeout_ms`

任意項目 `time_control` で、その AI に対局の時間制御を希望として書ける。形は `{"move_ms": <整数>, "bank_ms": <整数>, "on_timeout": "loss" | "auto_move"}`（単位はミリ秒、`move_ms` と `bank_ms` は同時に指定できず、`on_timeout` の既定は `loss`）。項目が無ければ無制限。ヘッドレスの CLI が時間制御を指定した時は CLI が優先され、指定が無い時だけ各対局者の値がその対局者に適用される。不正な値は読み込みで拒否する。版は上げない。詳細は [対局の時間制御](match-time-control.md) を参照。

旧manifestの `adapter` keyはcompatibility上unknown fieldとして無視可能だが、現行manifest fieldではない。

## Manifest v2（#445）

manifestは厳密なJSONとして読む（余分な文字・重複キーは拒否する）。`schema_version` が無いものは v1 とみなし、`1` と `2` だけを受け付ける。

v2 は盤面・規則・役割を構造化した `capability` を持つ。

```json
{
  "schema_version": 2,
  "id": "kadoka.sample",
  "name": "Sample",
  "version": "1.0.0",
  "protocol_version": 1,
  "interface": "external_process",
  "entry": "run.sh",
  "transport": "persistent",
  "timeout_ms": 2000,
  "capability": {
    "capability_version": 1,
    "supported_board_sizes": [8, 10],
    "player_selectable_board_sizes": [8],
    "supported_variants": ["standard", "misere"],
    "roles": ["player", "benchmark"]
  },
  "capabilities": ["move"],
  "extensions": {}
}
```

- `capability` は必須。`capability_version` は 1
- `player_selectable_board_sizes` は `supported_board_sizes` の部分集合
- `supported_variants` は `standard`・`misere`、`roles` は `player`・`benchmark`・`teacher`・`relabeler`・`trainer_support`
- 盤面の一辺は偶数・4以上・64以下
- `extensions` はオブジェクトなら無視する（未知の拡張の受け皿）
- v2 では未知のトップレベルキーを拒否する（fail closed）
- `artifacts` は成果物への参照の配列（省略可）。各要素は `type`・`path`・`fingerprint` だけを持つ
  - `type` は `model`・`book`・`tree` のいずれか
  - `path` は manifest のフォルダからの相対パス。絶対パスと `..` は拒否する
  - `fingerprint` は `fnv1a64:` と小文字の16進数16桁。形式は `artifact_fingerprint.hpp` の `fingerprint_file` が作る値と同じ
  - 読み込み時に成果物の内容を計算し、一致しなければ宣言全体を拒否する（fail closed）。成果物が無い・読めない場合も拒否する
  - 同じパスの重複は拒否する

fingerprint は FNV-1a 64 bit であり、参照の取り違えと破損の検出が目的。改ざんに対する暗号学的な保証はない。

### 有効な設定の同一性（effective_manifest_identity）

既定値を適用した後の宣言から `fnv1a64:` の同一性を作る。リーグの参加者 ID の一部になる。

- 含む: `id`・`version`・`protocol_version`・`interface`・`entry`・`model`・`transport`・`executable`・`timeout_ms`・`capability`（順序は無視）・`artifacts`（順序は無視）
- 含まない: `name`・`metadata`・`capabilities`（表示用・自由形式）と、manifest の置かれた場所
- 値は長さを付けて書くため、区切り文字を含む値でも別の宣言と混ざらない

### v1 からの移行

`migrate_ai_manifest_v1_to_v2()` が v1 を v2 の JSON へ変換する。移行規則は次のとおり。

- 対応盤面と選択可能盤面は v1 の `board_sizes` と同じ
- 対応規則は標準規則だけ（v1 にはミゼールの宣言が無いため）
- 役割は全役割を許可する（v1 には役割の宣言が無いため）

読み込み時の検証で、`board_sizes` が偶数・4以上でない v1 は移行せず拒否する。

## Factoryと対局単位の実体（#444）

### 役割の分離

```text
LoadedAIPackage
  - manifest（読み込み後は変えない）
  - factory（shared_ptr<const IAIEngineFactory>）
      create_match_instance(MatchAIContext) -> unique_ptr<IAIEngine>
```

- `LoadedAIPackage` は実体を持たない。以前の `engine` と `view()` は撤去した。
- 実体が必要な呼び出し側は `create_match_instance` で作り、`AIPackage{engine.get()}` で渡す。
- 実体は作った呼び出し側が持つ。対局が終わったら破棄する。

### MatchAIContext

| フィールド | 意味 |
|---|---|
| `game_id` | 対局の識別子。外部プロセスの対局識別に使う。空なら実体が作る |
| `participant_id` | 参加者の識別子。動作には使わない |
| `seed` | この対局専用の乱数 seed |

盤面・規則・時間は `AIInput` で手ごとに渡すため、文脈には含めない。

### 実体の lifecycle

`IAIEngine` は `start_game(MatchAIContext)` と `end_game()` を持つ。既定の実装は何もしない。

- 外部プロセスの実体（persistent）は、`start_game` で子プロセスを起動し、`end_game` で終了させる。
- `start_game` が失敗しても例外は投げず、次の `think` が `Error` の判断結果を返す。
- 対局の状態を持たない実体（Random など）は、既定の実装のままでよい。
- factory で毎回新しい実体を作るため、`reset` は必須にしない。

### interface ごとの factory

| interface | factory の中身 | 対局ごとに作るもの |
|---|---|---|
| `native`（Random） | seed を受け取る | `RandomAI(seed)` |
| `native`（Obake Kadoka・Obake Maru） | 設定を読み、読み取り専用で共有する | 設定の値を受け取った実体 |
| `native`（モデル付き評価 AI） | `model.json` を読み、読み取り専用で共有する | `EvaluatorAI`（評価器の資産は対局ごとに読む） |
| `external_process` / `python` | 宣言を読み取り専用で共有する | 子プロセスを持つ実体（persistent） |

未知の組み込み AI と未実装の interface は、読み込み時に拒否する。

### 共有してよいものと、してはいけないもの

- 共有してよい: manifest、モデルの設定、評価器の読み込み元の値。どれも読み取り専用。
- 共有してはいけない: 乱数、直前の手の記憶、外部プロセス、セッション。すべて実体の中に置く。

### League での扱い

- `run_league_game` の前に、参加者ごとに `load_ai_package` を一度だけ呼ぶ。
- 対局ごとに `create_match_instance` で実体を作り、`start_game` の後に対局を行い、`end_game` で閉じる。
- seed は対局ごとに導出する（従来と同じ）。対局の記録は同じ値を残す。

### 検証

`src/tests/package_factory_tests.cpp` で次を確かめる。

- Random: 同じ seed の別の実体は、他の対局の乱数を使っても同じ手を返す。
- Obake Kadoka: 記憶を溜めた実体の影響は、新しい実体へ残らない。
- 外部プロセス: 対局ごとの実体は別のプロセスで、片方の `end_game` がもう片方を止めない。

### 残り（次の作業）

- Obake・評価 AI の大きな重みを、実体が `shared_ptr<const ...>` で受け取る形へ変える。現在は設定の値を複製する。
- 評価器の資産を factory で一度だけ読む。現在は対局ごとに読む（読み込みの回数だけが増える）。
- 対局の文脈へ盤面・規則・時間の capability を入れる。
- Slime・Tree の永続成果物の更新は、対局の後の段階へ分ける（別 Issue の範囲）。

## 外部プロセスの起動（#27）

旧 one-shot 外部 AI（`transport` が無い従来の package）も、要求・応答ファイルのパスを含めて、実行ファイルと引数の配列を `run_process_and_wait` へ渡して起動します。
shell の文字列連結と `std::system()` は使いません。
`executable` が空なら `python`（script の時）または `entry` 自体を起動します。
子プロセスの終了コードが 0 以外なら失敗として扱います。

## Model files

`model.json` はOthello model root descriptor。

evaluator、behavior、network、opening、search、script evaluator等をassetとして参照できる。

```text
manifest -> engine selection / runtime entry
manifest.model -> executable model/config/assets
manifest.metadata -> family identity/provenance/requirements/benchmark metadata
```

`metadata.json` は `kadoka.ai_metadata.v1`。詳細は `doc/family-model-metadata.md`。

## Interface

- `native`: in-process C++
- `dynamic_library`: separately distributed native engine用に予約
- `external_process`: executable persistent/legacy process
- `python`: Python script/process compatibility interface
- `network`: remote inference用に予約

high-throughput Dataset生成は `native` / 将来の `dynamic_library` を優先する。

## Core APIとの関係

packageへ渡るsemantic stateの正は `kadoka.core_state.v1`。

nativeは同値な `CoreStateView` を使い、external/scriptはcanonical JSONへserializeする。

合法手が必要なAIはboard + side-to-moveから内部生成する。

旧 `PassThroughAdapter` / `DropLegalMovesAdapter` は撤去済み。

## Obake Kadoka例

```text
official/packages/obake_kadoka/
  manifest.json
  metadata.json
  model.json
  evaluator.json
  behavior.json
```

Obake Kadokaはnative modelなので、Dataset generationでper-move process startup / JSON serialization / temp-file I/Oを必要としない。

## session_mode（#452）

- manifest の `session_mode` は、子プロセスの寿命を宣言します。既定は `process_per_match`（対局ごとに起動）です。
- `reusable_with_reset` は、対局の間で子プロセスを再利用します。protocol_version が 2 以上の時だけ許します。
- 未知の値は拒否します。寿命は同一性（effective manifest identity）に含めます。ただし既定の `process_per_match` の時は含めません。既存のパッケージの同一性を変えないためです。

