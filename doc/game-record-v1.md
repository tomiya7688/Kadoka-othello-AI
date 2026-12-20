# Game Record v1

Game Record v1は実際のOthello対局を2本のUTF-8 JSON Linesへ分離保存する。

- **BoardState JSONL**: canonical position sequence
- **GameAux JSONL**: action / illegal attempt / pass / terminal等

`game_id + ply` でjoinし、同一plyの複数eventは `event_index` で順序付けする。

任意項目として、GameAux の指し手に `auto_move: true`（時間超過の auto_move で打たれた手の印、#454）を足せる。版は上げない。

## 規則の識別子（#442）

Game Record v1 は標準規則（Standard）だけを表す。ミゼールの BoardState を v1 として書き出すことは禁止する（書き出しは拒否する）。規則の識別子を含む BoardState は v2 で書き出す（`version` が 2 で、`rules` を持つ）。v2 の BoardState は v1 と同じ `kadoka.board_state` スキーマを使い、読み込みは v1 と v2 の両方を受け付ける（v1 は標準規則として読む）。GameAux と Record 全体の v2 化、decision outcome の記録は後続（#448 の残り）。

## BoardState JSONL

```text
schema = kadoka.board_state
version = 1
```

例:

```json
{
  "schema": "kadoka.board_state",
  "version": 1,
  "game_id": "01ARZ3NDEKTSV4RRFFQ69G5FAV",
  "ply": 0,
  "board_size": 8,
  "cells": [0, 0, 0, 0],
  "side_to_move": "black",
  "time": {
    "black_remaining_ms": null,
    "white_remaining_ms": null,
    "move_limit_ms": null
  }
}
```

board fieldの意味は `kadoka.core_state.v1` と同じ。

書くタイミング:

- initial position: `ply=0`
- accepted move後
- accepted pass後

illegal proposalでは新BoardStateを書かない。

legal moves / evaluation / search diagnostics / rating / training labelは含めない。

## GameAux JSONL

```text
schema = kadoka.game_aux
version = 1
```

accepted move例:

```json
{
  "schema": "kadoka.game_aux",
  "version": 1,
  "game_id": "01ARZ3NDEKTSV4RRFFQ69G5FAV",
  "ply": 1,
  "event_index": 0,
  "event_type": "accepted_move",
  "actor": "black",
  "action": {"type": "move", "row": 2, "col": 3},
  "result": {"status": "accepted", "reason": null},
  "terminal": null
}
```

illegal proposalは1回につき1 Aux recordだけを書く（#151）。

```json
{
  "event_type": "illegal_move",
  "ply": 0,
  "action": {"type": "move", "row": 0, "col": 0},
  "result": {"status": "illegal", "reason": "illegal_move"}
}
```

Core の `InvalidMove` 通知は Runtime の event 通知であり、対局履歴へ別の record として複製しない。`invalid_move_notification` は書かない。以前の v1 記録に残っていても、読む側は通常の出来事として扱い、指し手の数には数えない。

いずれもBoardStateを追加しない。

### Pass

```json
{
  "event_type": "pass",
  "action": {"type": "pass"},
  "result": {"status": "accepted", "reason": null}
}
```

passは1手番を正常消化するため `ply + 1`。

対応BoardStateはcells不変で `side_to_move` が次手番へ変わる。

### Terminal

```json
{
  "event_type": "terminal",
  "actor": null,
  "action": null,
  "result": null,
  "terminal": {
    "winner": "black",
    "black_discs": 35,
    "white_discs": 29
  }
}
```

### Runner の出来事（#448）

Core の出来事（`accepted_move`・`illegal_move`・`pass`・`terminal`）と、Runner の出来事を区別する。同じ事象は一度だけ書く（#151）。

| event_type | 書く条件 | actor | result.status | result.reason |
| --- | --- | --- | --- | --- |
| `ai_decision` | AI の判断が Core に受理されなかった時（Error・Timeout・Cancelled・指せないパス） | 判断した側 | `error`・`timeout`・`cancelled`・`rejected` | `ai_error`・`ai_timeout`・`ai_cancelled`・`pass_not_allowed` |
| `forfeit` | 再試行の上限を超え、側が投了した時 | 投了した側 | `forfeited` | `invalid_attempt_limit` |

- Move の判断が失敗した時は、Core の `illegal_move` だけを書く。`ai_decision` は書かない。
- `forfeit` の直後には必ず `terminal` が続く。勝者は相手側で、石数は投了時点の盤面から書く。
- `result.detail` は AI が報告した失敗コードを入れる任意の追加キー。理由の分岐には使わない。v1 の旧い記録には無いので、読むときは無くてもよい。
- `auto_move` は GameAux の最上位に置く任意項目で、時間制御の `auto_move` の超過処理で打たれた指し手（`accepted_move`）にだけ `true` で書く。通常の手と他の出来事には書かない（無いことが通常の手を意味する）。版は上げず、既存のフィールドも変えない。読む側は無くても読め、あれば `true` か `false` だけを受け付ける。指し手以外の出来事に付いた記録は検証で不正とする。

### 読む側の規約

- 指し手の事象は `accepted_move`（Core の受理）と `move`（外部取り込みの変換）の両方を指し手として読む（`is_move_event_type`）。書く側は `accepted_move` を正本として書き続ける。
- 取り込み（`import_game_record`）と holdout の再生（`replay_game_states`）は、この判定を使う。
- 事象の `ply` は、その事象を行った後の手数である。Recorder の `accepted_move`・`pass` と、外部取り込み（pgn 変換）の `move`・`pass` は同じ規約で書く。読む側は `ply` をそのまま局面の ply に使い、`ply + 1` のような加算をしない。
- 規約を統一したのは、Core の join 規則（GameAux と同じ `game_id + ply` の BoardState がある）に合わせるため。以前の pgn 変換は手の前の ply を書いていたため、その時期に変換した記録は変換し直す（同じ JSONL からは規約の違いを判別できないため、読む側で両方を扱わない）。

### 不変条件（`validate_game_record`）

- `game_id` は空でなく、全記録で同じである。
- GameAux の `event_index` は 0 から順に1ずつ増える。
- `ply` は BoardState と GameAux の中で増えない。
- `terminal` は高々1件で、最後の記録である。
- `forfeit` の直後には `terminal` が続く。
- 理由コードは既知の値だけを使う。
- `ai_decision` は `result` を持つ。

以下は #149 で追加した時系列の検査である。JSON として読めても、対局履歴として不正な記録は読み込みで拒否する（`read_game_records_jsonl` は game ごとに検査する）。

- BoardState の並びは ply 順で、ply は 0 から 1 ずつ増える。初期局面は `ply=0`。
- 1局の BoardState の `board_size` は全件で同じ。
- 指し手（`accepted_move`・`move`・`pass`）は現在の ply の次の ply を持つ。それ以外の出来事（`illegal_move`・`ai_decision`・`forfeit`・`terminal`）は現在の ply を持つ。
- 指し手と pass は、それぞれ BoardState に1対1で対応する。最後の BoardState の ply は、指し手と pass の数と一致する。
- `terminal` は最後の記録で、最終局面の ply を持つ。

書き出し（`write_game_record_jsonl`）も同じ検査で、不変条件を満たさない記録を拒否する。

## Index rule

- `game_id`: 26文字ULID
- initial BoardState: `ply=0`
- accepted move: `ply + 1`
- pass: `ply + 1`
- illegal: ply不変
- `event_index`: 0開始、GameAux recordごとに+1
- 全GameAuxは同じ `game_id + ply` のBoardStateへjoin可能
- terminalはfinal positionのplyを共有
- 識別子の組は `game_id + ply + event_index`。`event_index` は同じ `game_id` の中で一意で、記録の並びの順と一致する

## Runtime architecture

`Game` はauthoritative state transitionとlightweight typed eventだけを所有する。

`GameRecordRecorder` がeventを購読してRecordを構築する。

GameはJSON writerへ依存しない。

Recorder未接続の通常playではRecord serialization costを払わない。

Headlessはgame terminal後に2 streamを書き出す。

## Reader / Writer

- `board_state_record_to_json()`
- `game_aux_record_to_json()`
- 各record parser
- `write_game_record_jsonl()`
- `read_game_record_jsonl()`
- `read_game_records_jsonl()`

readerはv1 schema/versionとrequired fieldを検証し、unknown optional fieldを無視できる。

## Headless CLI

```text
kadoka_othello_headless \
  <games> <board-size> <legacy-state-output|-> <seed> \
  <black-manifest|-> <white-manifest|-> \
  <board-state.jsonl|-> <game-aux.jsonl|->
```

Record pathは2本同時指定する。

例:

```text
kadoka_othello_headless 100 8 - 12345 - - board-state.jsonl game-aux.jsonl
```

legacy state outputはcompatibilityのため当面残す。

Dataset Poolはtransitional streamを拡張せずRecord/provenanceを利用する。

## 非対象

- compressed/tensor training format
- AI search log
- legal move list
- evaluation
- rating
- relabel
- GUI presentation

これらはAI Creator / Dataset / Analysis責務。
