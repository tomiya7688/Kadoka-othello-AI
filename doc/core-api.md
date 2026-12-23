# Canonical Core API

Kadoka Othello AIのCore boundaryでは1つのauthoritative state contractを使う。

## State format

canonical exchange formatはJSON。

```text
format = kadoka.core_state.v1
```

含むもの:

- board size + row-major cells
- side to move
- time

例:

```json
{
  "format": "kadoka.core_state.v1",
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

cell:

- `0`: empty
- `1`: black
- `2`: white

timeはmillisecond。`null` は現在のtime-control policyが値を提供しないことを示す。

## 盤面サイズの契約（#35）

- 盤面の一辺は偶数で、4 以上 32 以下だけを受理する（`kBoardSizeMin`・`kBoardSizeMax`、`src/kadoka_othello/board_size.hpp`）。
- `Board`・core state（v1/v2）・BoardState の読み込みと書き出しは、同じ判定（`is_valid_board_size`）を使う。
- 読み込みは JSON の `board_size` を uint64 のまま範囲確認してから `size_t` へ変換する。範囲外の大きな値（例: 2^32+6）は変換で切り捨てられず拒否される。
- マス数は `square_cell_count` で求める。範囲を確かめてから二乗するので、`size * size` は overflow しない。例外を投げられない場面は `saturating_square_cell_count`（overflow 時は最大値）を使う。
- `Board` は vector を確保する前に寸法を検証する。範囲外の寸法は確保せずに `invalid_argument` で拒否される。

## v2: 規則の識別子（#442）

`kadoka.core_state.v2` は、規則の識別子 `rules` を必ず持つ。

```json
{"format":"kadoka.core_state.v2","board_size":8,"cells":[...],"side_to_move":"black",
 "rules":{"variant":"standard","rules_version":1},
 "time":{"black_remaining_ms":null,"white_remaining_ms":null,"move_limit_ms":null}}
```

- `variant` は `standard` または `misere`。`rules_version` は規則の版で、既定は1。
- v1 の入力は標準規則（Standard・版1）として読む。これは明示的な互換層で、`migrate_core_state_v1_to_v2` でも同じ結果になる。
- ミゼールの状態は v1 として書き出せない（書き出しは拒否する）。
- AI 入力（`AIInput`）は `rules` を持つ。Relabel は元の局面の規則をそのまま渡す。headless は `Game::ruleset()`、AI creator は `CreatorPosition::rules` から渡す。
- `Game` は規則の識別子を持つ。既定は Standard。`GameConfig`（盤面サイズと規則）で作れる。`reset()` は盤面と手順を初期化するが、設定（盤面サイズと規則）は保つ（#449）。
- 勝者は `decide_winner` で決める。標準規則は石数の多い側が勝ち、ミゼールは石数の少ない側が勝ち。同数は規則によらず引き分け。
- 規則の識別子は、CoreState v2・Game Record v2（BoardState）・外部プロトコル（非標準の状態は v2）へ伝わる。

## Core stateに含めないもの

- legal move list
- candidate/ranking
- evaluation
- mobility/openness
- search diagnostics
- training labels
- game history
- terminal result metadata

必要なAI / Runtime helper / AI Creator / Dataset toolingが派生する。

## Native fast path

JSONがpublic semantic source of truthだが、native Runtimeで毎move serialize/parseはしない。

`CoreStateView` が `kadoka.core_state.v1` と1対1の意味論を持つzero-copy typed view。

```text
Board reference + side_to_move + time
```

legal movesが必要なAIはboard + side-to-moveから生成する。

`core_state_to_json()` / `parse_core_state_json()` がexchange representationを定義・検証する。

`parse_core_state_json()` は共有の厳密な JSON reader（`parse_json_strict`、#445）で構文木を作ってから読む（Issue #23）。

- 文字列の中の引用符・波括弧は構造として扱わず、キーはルート・`time`・`rules` の直下だけを探す。入れ子の同名キーには一致しない。
- 必須フィールドは型を検証する。`board_size` と `rules_version` は符号なし整数、`cells` は 0・1・2 の要素の配列で `board_size` の二乗と長さが一致する必要がある。小数・指数・符号付きの数は拒否する。
- 構文が不正（区切り・末尾の余分な文字・重複キー・未閉じの文字列）な入力は拒否する。未知の余分なキーは前方互換のため無視する。
- 既存の正しい `kadoka.core_state.v1` / `v2` の JSON は従来どおり読める。

Game Record（`game_record.cpp`）の BoardState・GameAux の 1 行も、同じ `parse_json_strict` で構文木にしてから項目を読む（Issue #23 の移行）。項目の型・範囲・区切りの検証は core_state と同じ方針で、既存の正しい記録は従来どおり読める。League registry（`league_registry.cpp`）の 1 行も同様に移行した。

`parse_json_strict` は `\uXXXX` の非 ASCII escape を UTF-8 のバイト列へ直して受理する（以前は拒否していた）。サロゲート対は組としてだけ受理し、単独のサロゲートは拒否する。これにより、無関係な項目に非 ASCII の escape があっても core_state・Game Record の読み取りが失敗しない。書き出し側は UTF-8 をそのまま出すため、既存の出力は変わらない。

Model descriptor（`model_descriptor.cpp`の `load_model_root_descriptor`）と Script Evaluator 設定（`script_evaluator.cpp` の `load_script_evaluator_config`）も `parse_json_strict` で構文木にしてから、ルートの同じ階層の項目だけを読む（Issue #23 の移行）。文字列の中の引用符・波括弧や、入れ子の同名キーは取り違えない。項目の型（文字列・真偽値・配列・整数）と必須項目（asset の id・type・path）を検証し、`timeout_ms` は数値の字句として整数に読む（文字列・小数・末尾の余分な文字は拒否する）。JSON として不正な入力は `std::runtime_error` で拒否する。

Confidence sample（`confidence.cpp` の `parse_confidence_sample_json`）と Dataset Pool（`dataset_pool.cpp` の Dataset Entry・Dataset Recipe・`metadata_with_training_recipe`）も `parse_json_strict` で構文木にしてから読む（Issue #23 の移行）。項目は `json_member` で現在の階層だけから探し、型は `json_string_of`・`json_number_of`・`json_array_of`・`json_object_of`・`json_uint64` で検証する（`json_reader.hpp`）。factor の値は数値だけを受け、`ply`・`board_size`・件数は符号なし整数の字句として読む。モデルメタデータに `training_recipe` が既にあるかは、文字列の中ではなく構文木のルートの項目で判定する。

`package.cpp` は既に `parse_json_strict` を使っており、`promotion.cpp` は読み取りを持たない（書き出しのみ）。これで `src/` に検索ベースの JSON field 抽出は残っていない（書き出し側の文字列連結は対象外）。

bitboard / fixed buffer / tensor / compressed representationは内部表現。

## AI output / legality

AIはmove proposalを返す。authoritativeではない。

`Game::play()` がlegalityとstate transitionを決定する。

illegal move:

- board不変
- side-to-move不変
- ply不変
- normal legal history不変
- `GameEventType::InvalidMove` 発行

Headlessはretry limit内で同じstateを再問い合わせできる。

## Game event

Core event:

- `MoveAccepted`
- `InvalidMove`
- `Pass`
- `Terminal`

listenerはoptional。

### listenerの購読規則（#25）

- 通知は登録順に同期で呼び出す。
- 通知開始時点の購読をsnapshotとして走査するため、callback内の `add_event_listener()` / `remove_event_listener()` で走査が壊れない。
- 通知中に追加したlistenerは、同じ通知では呼ばれず次回以降の通知から呼ばれる。
- 通知中に解除したlistenerは、同じ通知の未呼び出し分も呼ばれない。解除したlistener自身が解除前に呼ばれた場合は、その呼び出しは完了する。
- callbackが例外を投げた場合は捕捉して `ObserverFailure` に記録し（#147）、後続のlistenerは同じ通知で呼ばれる。`play()` / `pass()` の戻り値と対局状態は変わらない。

通常state transitionはlogger/GUI/Game Record writerを必要としない。

### observer failure（#147）

- listener は observer であり、Core の state transition の一部ではない。
- 状態遷移（board・手番・ply・status・history）を完了した後に event を通知する。
- listener が例外を投げても `Game::play()` / `Game::pass()` の戻り値と Core state は変えない。合法着手は `true`、pass は `true` のまま返る。
- 例外は捕捉して `Game::observer_failures()` へ `ObserverFailure`（event の種類・ply・説明）として記録する。残りの listener への通知は続ける。
- `MoveAccepted` / `Pass` / `Terminal` の全てで同じ方針。違法手の `InvalidMove` も同じ。
- Game Record / GUI / logger の失敗は Core state を巻き戻す前提にしない。retry 側が同じ手を再送して二重処理することも起きない。
- 記録された failure は診断情報であり、呼び出し元の成否判定には使わない。reset しても消さない。

Game Record v1はこのevent contractを購読する。

## External/script

persistent sessionではtransport frame内にcanonical JSONを載せる。

```text
request 1
state {"format":"kadoka.core_state.v1",...}
end
```

legal-move recordは送らない。

## Training format

binary/compressed/tensor/feature-rich formatはalternate Core APIではない。

AI Creator / Dataset Toolingがcanonical state + separate provenance/analysisから生成する。

## 合法手の生成の一致（#390）

- `rules::legal_moves` は、参照実装（8 方向を直接調べる単純な実装）と、6・8・10 の盤面の途中の全局面（パスを含む）で一致します。テストは `kadoka_legal_move_parity_tests` です。
- 合法判定（`rules::is_legal_move`、`has_legal_move`、`legal_moves`）は、方向ごとの一時 vector を確保しません。挟める方向が1つでもあれば、その時点で合法と判定します（#22）。
- `rules::flips_for_move` は、裏返る石の位置を全方向分まとめて返します。同じ参照実装の結果と、全マスで順序まで一致することを `kadoka_legal_move_parity_tests` で確かめます。
- パス（合法手が無い時）は、手番を変えて合法手が無ければ終局です。

