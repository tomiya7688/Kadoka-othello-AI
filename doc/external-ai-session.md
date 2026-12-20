# Persistent External AI Session

## 要約

external/script AI を、子プロセスの stdin/stdout で長く再利用する session として扱います。応答待ちの上限は応答全体（最初の行から `end` まで）の合計時間です。上限を超えたら `ExternalAITimeoutError` を送出します。行を少しずつ送り続けても、上限を超えて待ち続けません（#454）。

- 状態: 実装済み（応答全体の合計時間の上限）。
- 最終確認日: 2026-12-16
- 関連文書: `doc/external-ai-protocol.md`、`doc/match-time-control.md`

## 目的

external/script AIは既定でlong-lived stdin/stdout sessionを使用する。

package load時にchild processを1回起動し、複数decisionで再利用する。

旧方式:

```text
temp request作成
-> process起動
-> temp response作成
-> parse
-> temp file削除
```

標準方式:

```text
package load
-> child processを1回起動
-> pipe上でrequest/result
-> 同じprocessでrequest/result
-> ...
-> package破棄 / stdin close
```

transportはRuntime責務。CreatorはRuntime経由で利用できるがRuntimeからCreatorへ依存しない。

## Manifest

external executable:

```json
{
  "interface": "external_process",
  "entry": "my_ai.exe",
  "transport": "persistent",
  "timeout_ms": 5000
}
```

script:

```json
{
  "interface": "python",
  "entry": "my_ai.py",
  "transport": "persistent",
  "executable": "python",
  "timeout_ms": 5000
}
```

`persistent` がdefault。

旧temp-file transportはcompatibility用:

```json
{"transport":"legacy_oneshot"}
```

新packageでは使用しない。

## Process lifetime

external executable:

```text
<entry> --kadoka-session
```

script:

```text
<executable> <entry> --kadoka-session
```

childはstdinを読み続ける。package/session破棄時のstdin EOFがnormal shutdown signal。

EOF後も終了しないchildはRuntimeがterminateできる。

crash済みchildへshutdown commandを書き込む方式は使わない。

## Request

request IDはsession内で単調増加。

```text
request 1
state {"format":"kadoka.core_state.v1","board_size":8,"cells":[...],"side_to_move":"black","time":{"black_remaining_ms":null,"white_remaining_ms":null,"move_limit_ms":null}}
end
```

state payloadはcanonical Core JSON。

legal-move listは送らない。必要なexternal AIがboard + side-to-moveから生成する。

6x6 / 8x8 / 10x10で同じcontractを使う。

## Response

```text
result 1
move 2 3
diag source=my_ai
candidate 2 3 1.25 0.80 1.05
candidate 3 2 1.10 0.20
end
```

必須:

- matching `result <request_id>`
- 1つの `move <row> <col>`
- terminating `end`

optional:

- `diag key=value`
- `candidate row col value policy [q]`

`q` はoptional。

unknown/malformed recordは黙って受理せずrejectする。

## Failure

次をRuntime errorにする。

- processを開始できない
- response完了前にprocess exit
- timeout
- response ID mismatch
- malformed response
- moveなし

POSIXではchildがstdinを閉じた後のwriteを通常の `EPIPE` errorとして扱い、`SIGPIPE` でgame process全体を終了させない。

external AIはcanonical boardを所有しない。moveはproposalで、Game Coreがlegality/state transitionを検証する。

illegal proposalではboard / side / ply不変 + invalid-move event。

## Protocol v2 lifecycle

protocol v2（manifest の `protocol_version` 2 以上）では、request の前後に lifecycle を持つ。

- `start_game <id> <game_id>` は ACK（`ack <id>`）を必須とする。
- `think` / `inspect` は `deadline_ms` を載せ、状態は CoreState v2 で送る。`think` は判断と標準の計測値だけを受け取る。`think_with_deadline` は `SearchDeadline` の残り時間を `deadline_ms` にし、期限切れなら送らずに `Timeout` を返す（#454）。
- 応答待ちの上限（応答全体の合計時間）: `think_with_deadline` は、送る `deadline_ms` と同じ値（残り時間と `response_timeout` の小さい方）を応答待ちの上限にする。期限が無い（無制限）時は `response_timeout`。上限は応答の冒頭で1つの締切にし、その締切を遅れた応答の読み捨てを含む全ての行で使う。締切の残りが 0 以下になったら、読まずに `ExternalAITimeoutError` を送出する（#454）。`think` と `inspect` も同じ仕組みで、合計が `response_timeout` を超えない。1行ごとに数え直さないため、子プロセスが行を少しずつ送り続けても上限を超えて待たない。
- `end_game` は `process_per_match` では stdin を閉じて終了させ、`reusable_with_reset` では ACK を受けてプロセスを残す。

子プロセスが応答の完了前に終了した場合は `ExternalAIProcessExitError` として区別する。詳細と framing は `doc/external-ai-protocol.md` の「protocol v2: lifecycle」を正とする。

## Performance boundary

persistent transportは毎手process launch/temp fileを除去するが、serialization + pipe I/Oは残る。

```text
native / native_in_process
-> dynamic_library
-> persistent external_process / script
-> legacy_oneshot
```

native AIをこのprotocolへ迂回させない。

## Think と Inspect の境界（#148）

通常対局（Headless / League / self-play）の `think` は、手の提案に必要な処理だけを行います。候補（`candidate`）の配列と診断（`diag`）の配列は作りません。`inspect` だけが候補と診断を集めて返します。

- `think`: 判断（選んだ手・Pass・Error）と標準の計測値（nodes・simulations・depth・search_effort）を返す。`inspect` を呼ばない。
- `inspect`: 上記に加えて候補と診断を返す（Creator・分析用の明示的な経路）。
- 構文と値の検証は `think` と `inspect` で同じく行う。不正な `candidate`・計測値・座標は、どちらでも専用の型で拒否する。
- 対象: persistent（V2）・V1 の `request` 応答・legacy oneshot。いずれも `think` は候補と診断を保持しない。
- 同じ原則の EvaluatorAI 側（`think` で `inspect` を呼ばない）は #44 の範囲です。

確認: `kadoka_external_ai_session_test` が V1 と V2 の `think` で不正応答の拒否と、`inspect` との手の一致を確かめます。`kadoka_legacy_oneshot_tests` が legacy の `think` の検証を確かめます。

## Parallel Dataset generation

`ExternalAISession` は1 child processを所有し、global shared sessionにしない。

Dataset workerごとに独立package/sessionを持たせ、simulation hot pathのglobal lockとfailure共有を避ける。

## Tests

`kadoka_external_ai_session_test`:

- 同一processを2 requestで再利用
- canonical JSONからexternal helper自身がlegal moveを生成
- illegal proposalでcanonical state不変
- malformed response reject
- process exit検出
- timeout検出

helper: `kadoka_external_ai_session_helper`
