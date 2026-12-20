# State / Dataset Format

## Canonical Core state

authoritative state exchangeは `kadoka.core_state.v1`。

詳細は `doc/core-api.md`。

Core stateに含むのはboard / side-to-move / timeのみ。

含めない:

- legal moves
- history
- evaluation
- search diagnostics
- training labels

## JSON 文字列の書き出し

独自の JSON writer は、文字列の中身を `src/kadoka_othello/json_escape.hpp` の `json_escape_string` で書く。各 writer に escape を複製しない（#24）。

- 引用符とバックスラッシュは `\"` と `\\` にする。
- `\n`・`\r`・`\t`・`\b`・`\f` は短縮形にする。
- 残りの U+0000〜U+001F は `\u00XX`（小文字の16進2桁）にする。生の制御文字は JSON として読めない。
- 通常の文字と UTF-8 の多バイト文字は変換せず、そのまま出す。

検証は `src/tests/json_escape_tests.cpp` が行う（全制御文字の往復を厳密な読み取りで確認する）。

## Game Record v1

実対局履歴は2本のJSON Linesへ分離する。

- `kadoka.board_state` version 1
- `kadoka.game_aux` version 1

BoardStateはcanonical position sequence + `game_id + ply`。

GameAuxはaccepted move、illegal attempt、invalid-move notification、pass、terminal + `event_index`。

`game_id + ply` でjoinする。

詳細は `doc/game-record-v1.md`。

## Transitional Headless state output

旧Headless single-output JSONL引数はcompatibilityのため当面残す。

現在はaccepted move後のcanonical `kadoka.core_state.v1` のみ出力する。

実対局履歴を必要とする新consumerはGame Record v1を使用する。Game Recordには次がある。

- initial position
- pass state
- illegal attempt / notification
- terminal result
- stable game ID / ply

## Dataset enrichment

Dataset metadata / analysisはCore state / Game Recordと分離する。

例:

- dataset/provenance ID
- boardから派生したlegal moves
- evaluation / candidate ranking
- search statistics
- result/relabel label
- league rating context

League/Dataset toolingはGame Record IDを参照できるが、これらをCore state schemaへ追加しない。

## Compression

JSONがexchange上の正。

fixed-length binary、compressed record、tensor、feature vectorはAI Creator / Dataset Toolingがtraining/performance用途に生成してよい。

それらを第2のGame Core APIにしない。


## Dataset Pool / Recipe

Game Recordや外部データを学習素材として管理する段階では `kadoka.dataset_entry.v1` Registryへ登録する。

各AIは `kadoka.dataset_recipe.v1` により使用Datasetとratioを個別指定する。

training / validation / benchmark / league_evaluationはusage fieldで分離し、Recipe解決時に異なるusageの混入をrejectする。

複数Datasetに同じ `game_id` が含まれていても、resolved Recipeでは1 gameだけ残す。

詳細: `doc/dataset-pool.md`


## Confidence sample

再評価優先度に使用するanalysis dataは `kadoka.confidence_sample.v1` としてCore state/Game Recordから分離する。

保存するのは `game_id + ply + board_size` とextensibleなnumeric factor map。

confidence値そのものよりraw factorを優先して保存し、後からcalculatorを差し替え可能にする。

詳細: `doc/confidence-uncertainty.md`


## Relabel record

再評価結果は `kadoka.relabel_record.v2`（v1 は読み込みのみ）としてCore state/Game Recordから分離する。

主な内容:

- game_id / ply / board_size
- source Dataset
- before label
- confidence before
- Othello派生analysis
- legal moves
- engine別selected move / candidate value / policy / Q / search metrics
- disagreement
- exact endgame result
- after label
- provenance

exact結果と推定engine結果を同一fieldへ潰さない。

詳細: `doc/multi-engine-relabeling.md`
