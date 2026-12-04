# AI Package仕様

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

Optional:

- `model`
- `metadata`
- `capabilities`
- external/script用 `transport`, `executable`, `timeout_ms`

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
src/packages/obake_kadoka/
  manifest.json
  metadata.json
  model.json
  evaluator.json
  behavior.json
```

Obake Kadokaはnative modelなので、Dataset generationでper-move process startup / JSON serialization / temp-file I/Oを必要としない。
