# External AI Protocol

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

optional:

- `candidate row col value policy [q]`（`value`・`policy`・`q` は有限数。`policy` は 0 以上 1 以下の確率。違反は不正な応答）
- `diag key=value`（標準の計測値 `nodes`・`simulations`・`depth` は非負の整数、`search_effort` は有限の数。値が読めなければ不正な応答。それ以外の key は保持するだけで、意味は解釈しない）

末尾 `q` はoptional。従来の4数値candidateも有効。

Game Runtimeがauthorityとしてmoveを検証する。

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

Runtime は `error` を Error の判断結果として返し、Headless は再試行の対象にする。不正な応答は `invalid_response` の Error として返す（時間切れは Timeout）。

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
