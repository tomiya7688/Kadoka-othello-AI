# External AI Protocol

## 要約

- 外部AIとの通信は stdin/stdout の行単位の framing で行う。通常は persistent transport を使う。
- protocol v1（従来）は `request` / `result` で盤面（CoreState）を送り、`move` だけの AI も有効である。v1 の framing と判断の書式は変えない。
- protocol v2 は `start_game`・`think`・`inspect`・`end_game` の lifecycle を持つ。対局の開始は ACK を必須にし、`think` は判断（DecisionResult）と標準の計測値だけを返す。`inspect` は候補と診断も返す。
- 子プロセスの寿命は `process_per_match`（1対局1プロセス）と `reusable_with_reset`（終了後もプロセスを残し、ACK でリセットを確かめて再利用）から選ぶ。`reusable_with_reset` は v2 でだけ使える。
- `deadline_ms` は壁時計の時刻ではなく残り時間（ミリ秒）である。各プロセスが自分の monotonic clock で判定する。期限切れ（残り 0）の判断は外部 AI へ送らない（#454、`doc/search-budget.md`）。
- 失敗は、時間切れ（Timeout）、子プロセスの終了（Error の `process_exit`）、不正な応答（Error の `invalid_response`）に分けて Runtime へ返す。提案された手は Core へ渡し、Core が不正な手を `InvalidMove` として扱う。

AI CreatorはPython scriptやexternal executableをKadoka AI packageとしてimportできる。

通常実行はpersistent sessionを使用する。旧temp-file方式は `legacy_oneshot` compatibilityのみ。

## Import

```bat
kadoka_othello_ai_creator.exe import python my_ai.py packages\my_ai my.ai "My AI"
```

```bat
kadoka_othello_ai_creator.exe import external_process my_ai.exe packages\my_ai my.ai "My AI"
```

sourceはpackage directoryへcopyされ、`manifest.json` を生成する。

## 標準transport: persistent

manifest:

```json
{
  "interface": "external_process",
  "entry": "my_ai.exe",
  "transport": "persistent",
  "timeout_ms": 5000
}
```

起動後はstdin/stdoutを同一processで再利用する。

Request:

```text
request 1
state {"format":"kadoka.core_state.v1","board_size":8,"cells":[...],"side_to_move":"black","time":{"black_remaining_ms":null,"white_remaining_ms":null,"move_limit_ms":null}}
end
```

Core stateはboard / side-to-move / time / rulesのみ。legal move listは送らない。

- 標準規則（Standard）の状態は `kadoka.core_state.v1` で送る（既存の外部AIとの互換）。
- 標準以外の規則（ミゼール）の状態は `kadoka.core_state.v2` で送る。`rules` に `variant` と `rules_version` を含む。
- v2 を解釈できない外部AIは、その状態を処理できないものとして扱う。v1 へ落として規則を失わせない。

Response:

```text
result 1
move 2 3
diag source=my_ai
candidate 2 3 0.42 0.70 0.38
end
```

必須:

- request IDと一致する `result <id>`
- 判断（次のどれか1つだけ）
  - `move <row> <col>`: 手を指す
  - `pass`: パスを指す（合法手が無く、パスできる時だけ有効）
  - `error <code>`: 安定した失敗コードで、手を指せないことを伝える。`code` は空白を含まない1語
- `end`

判断の種類の追加（`pass` と `error`）は v2 の応答である。版の番号は応答に持たせない。`move` だけを返す従来の AI は、そのまま有効である。判断が2つ以上ある応答と、判断の無い応答は不正な応答として扱う。

応答の形は次の規約で厳密に検査する（違反は `ExternalAIProtocolError` の不正な応答）。

- `result <id>` の後ろに余剰の項目を置かない。`move`・`pass` の後ろにも余剰の項目を置かない。`error <code>` の後ろも同様である。
- `move` の座標は10進の数字だけで書く（符号・小数は拒否する）。盤面の1辺の大きさ未満の範囲だけを受理する。
- `candidate` の `value`・`policy` は有限数の全体が読めることを要求する（`nan`・`inf`・末尾に文字の付いた値は拒否する）。
- `diag` は `key=value` の1項目だけを受理する。key と value の一方でも空なら拒否する。

optional:

- `candidate row col value policy [q]`（`value`・`policy`・`q` は有限数。`policy` は 0 以上 1 以下の確率。`q` は省略できるが、書く時は有限数1個だけ。余剰の項目も不正な応答）
- `diag key=value`（標準の計測値 `nodes`・`simulations`・`depth` は非負の整数、`search_effort` は有限の数。値が読めなければ不正な応答。それ以外の key は保持するだけで、意味は解釈しない）

末尾 `q` はoptional。従来の4数値candidateも有効。

v2 の変更（#450）は、受理する行の形と意味を変えない。`candidate` の数値は `ScoreValue` として読めるが、その尺度と視点は仕様で定義しておらず、既定値（Heuristic / SideToMove）を仮定として使う。未知の `diag` は診断として保持する。`schema_version` は Runtime 内部の値で、応答には載らない。

Game Runtimeがauthorityとしてmoveを検証する。

## protocol v2: lifecycle

manifest の `protocol_version` が 2 以上の package は v2 で通信する。`protocol_version` が 1 の従来の package は v1 のまま動き、lifecycle の frame は送られない。

### 対局の開始: start_game

```text
start_game 7 match-1
end
```

応答は ACK である。対局の識別子 `game_id` は空白と制御文字を含まない空でない文字列とする。

```text
ack 7
end
```

ACK が時間内に来なければ時間切れとして扱い、対局は始まらない。`reusable_with_reset` の再開始でも ACK を必須にし、リセットの完了を確かめる。

### 判断: think / inspect

```text
think 8 match-1
deadline_ms 5000
state {"format":"kadoka.core_state.v2",...}
end
```

- ヘッダは `think` または `inspect`、要求 ID、対局の識別子。
- `deadline_ms` はこの判断に許される**残り時間**（ミリ秒）。壁時計の時刻は送らない。AI が探索量を決めるための情報で、超過の判定は Runtime が行う。
- 呼び出し側が `SearchDeadline` を持つ時（`think_with_deadline`）は、`min(残り時間, response_timeout)` を送る。期限なしは `response_timeout` を送る。従来の `think` / `inspect` は `response_timeout` を送る（変更なし）。
- 残りが 0（期限ちょうどを含む）またはキャンセル済みの時は、要求を送らず、`Timeout`（キャンセル済みは `Cancelled`）の判断結果をその場で返す。例外にはしない。要求 ID も消費しない。
- 状態は CoreState v2 で送る。

応答は `result <request_id>` で始め、判断（`move` / `pass` / `error` のどれか1つ）と、`diag`・`candidate` を続けて `end` で閉じる。

- `think` は判断と標準の計測値（`nodes`・`simulations`・`depth`・`search_effort`）だけを使う。`candidate` と標準以外の `diag` は受け取っても使わない。
- `think` の経路では候補と診断の配列を作らない（#148）。構文と値の検証は `inspect` と同じく行うため、不正な `candidate` は `think` でも拒否する。標準の計測値は `think` の出力へ反映する。
- legacy oneshot（`LegacyOneshotExternalProcessAI`）も同じ原則。`think` は `inspect` を呼ばず、候補と診断を集めない。
- `inspect` は判断・候補・診断をすべて返す。

`think` と `inspect` の応答の書式は同じである。候補の有無だけが違う。

### 終了: end_game

```text
end_game 9 match-1
end
```

- `process_per_match`: `end_game` は送らず、stdin を閉じて子プロセスを終了させる。以後その session では新しい対局を始められない。
- `reusable_with_reset`: `end_game` を送り、ACK を受けてからプロセスを残す。次の `start_game` は再び ACK を必要とする。

### session の寿命（capability）

| mode | 用途 | end_game 後 |
| --- | --- | --- |
| `process_per_match` | 既定。1対局1プロセス | プロセスを終了する |
| `reusable_with_reset` | 起動の費用が大きい AI | プロセスを残し、ACK でリセットを確かめる |

`reusable_with_reset` は v2 でだけ使える。v1 の AI は ACK を返せないので、この mode を指定すると session の作成で拒否する。

現在の実装では、package loader は `process_per_match` で起動し、対局は最初の `think` / `inspect` の前に `start_game` で開始する（識別子はプロセス内の連番から作る）。manifest からの `session_mode` の指定と、Runtime が対局の開始・終了を明示する口は、次の作業で追加する。

### 応答の大きさの安全装置

- 応答は 1 行 64 KiB 以下、全体は 4096 行以下とする。超えた応答は不正な応答として扱う。
- 応答の時間切れは従来どおり `response_timeout`（manifest の `timeout_ms`）で判定する。

### 遅れた応答の扱い（時間切れの後）

- 応答が `response_timeout` までに届かなければ Timeout として返す。Timeout を返した要求の応答は、子プロセスがあとから書くことがある。
- 次の要求の応答を読む時、先頭の行が**より小さい要求 ID の `result` / `ack`** なら、時間切れで捨てた要求の遅れた応答とみなして `end` まで読み捨てる。読み捨てた後で、期待する要求の応答を読む。
- 要求 ID が一致しない行のうち、遅れた応答とみなせないもの（ID が大きい、ID が数でない、ヘッダが違う）は protocol error（`invalid_response`）にする。
- 読み捨てる行も `kExternalAIMaxResponseLines` の上限で数える。際限なく遅れた応答が届く子プロセスは、上限で止める（応答の上限は `doc/external-ai-session.md` の「応答の上限」）。
- 遅れた応答を捨てた後も、`reusable_with_reset` の session は同じ子プロセスで続けて使える。

### v1 互換の方針

- v1 の `request` / `result` の framing と、`move` だけの応答は変更しない。既存の AI はそのまま動く。
- v1 の package は lifecycle を持たず、Runtime は start_game・end_game を送らない。
- v2 は manifest の `protocol_version` で明示的に選ぶ。版の判定を応答の内容から推測しない。
- v1 の session の think は inspect と同じ応答を返す。ただし候補と診断の配列は作らない（#148）。

## legacy_oneshot

互換性用にtemp-file方式を残す。

manifest:

```json
{"transport":"legacy_oneshot"}
```

起動形:

```text
<entry> --kadoka-input <request-file> --kadoka-output <response-file>
```

request fileにはcanonical `kadoka.core_state.v1` JSONを1行で書く。

response fileの座標（`move` と `candidate` の行・列）は次を満たす必要がある（#148）。

- 十進の数字だけで書く。欠落・非数値・符号付き・小数は拒否する。
- 盤面の1辺の大きさより小さい。範囲外は拒否する。
- `candidate` の `value`・`policy` が読めない応答も拒否する。

違反した応答は transport の失敗として `std::runtime_error` を投げる（座標の欠落・非数値は `malformed`、範囲外は `out-of-range` のメッセージ）。手の提案が盤面の上で不正な場合（範囲内だが合法でない手）は、従来どおり Core が `InvalidMove` を発行する。

`think` は `inspect` を呼ばず、候補と診断を集めない（#148）。`inspect` は同じ応答を読み、候補と診断も返す。

旧 `KADOKA_AI_PROTOCOL 1` + `legal_count` 形式は現行contractではない。

新packageは `legacy_oneshot` を使用しない。

## Failure

Runtimeは次をerrorとして扱う。

- process start失敗
- timeout
- response完了前のprocess exit
- request ID mismatch
- malformed/unknown response record
- 判断欠落、または判断が2つ以上

illegal move proposalはtransport errorではない。`error` の判断は、AI が自分で手を指せないと申告したものなので、transport errorではない。

Runtime は `error` を Error の判断結果として返し、Headless は再試行の対象にする。不正な応答は `invalid_response` の Error として返す（時間切れは Timeout）。子プロセスが応答の完了前に終了した場合は `process_exit` の Error として返す。

| 失敗 | 判断結果 |
| --- | --- |
| 時間切れ（ACK を含む） | Timeout |
| 応答の完了前の子プロセス終了 | Error（`process_exit`） |
| 不正な応答（ヘッダ・判断の数・規約違反） | Error（`invalid_response`） |
| AI 自身の申告 | Error（申告のコード） |

手の提案が不正な場合は transport の失敗ではない。提案された手は Core へ渡し、Core が `InvalidMove` を発行する。

legacy_oneshot は `move` だけを扱う。`pass` と `error` は persistent の応答にだけ使える。

Game Coreがrejectし、board / side / plyを変えず `InvalidMove` eventを発行する。

## Performance

優先順の目安:

```text
native / native_in_process
-> dynamic_library
-> persistent external_process / script
-> legacy_oneshot
```

native AIをexternal protocol経由にしない。

詳細は `doc/external-ai-session.md`。
