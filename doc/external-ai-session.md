# Persistent External AI Session

## 要約

external/script AI を、子プロセスの stdin/stdout で長く再利用する session として扱います。応答待ちの上限は応答全体（最初の行から `end` まで）の合計時間です。上限を超えたら `ExternalAITimeoutError` を送出します。行を少しずつ送り続けても、上限を超えて待ち続けません（#454）。

応答の大きさにも上限があります（Issue #34）。上限を超えた応答は `ExternalAIProtocolError` にし、子プロセスを `stop()` で止めて回収します。止めた後の要求は `ExternalAIProcessExitError` になります。

## 応答の上限

応答1回（最初の行から `end` まで）に次の上限を置きます。値は `kadoka_othello/external_ai_session.hpp` の定数です。

| 項目 | 既定値 | 数え方 | 定数 |
| --- | --- | --- | --- |
| 総バイト数 | 1 MiB（1,048,576 バイト） | 改行を含む。`end` と、読み捨てた遅れた応答の行も数える | `kExternalAIMaxResponseBytes` |
| 行数 | 4096 行 | `end` を除く。ヘッダも数える。読み捨てた遅れた応答の行も上限で数える | `kExternalAIMaxResponseLines` |
| 1行の長さ | 64 KiB（65,536 バイト） | 改行を除く。改行が届く前の未完成の行も同じ上限で打ち切る | `kExternalAIMaxLineBytes` |

- 上限ちょうどの応答は成功します。1つでも超えたら、その時点で読むのを止めます。
- 超過は `ExternalAIProtocolError`（文言に `limit` を含む）で伝えます。子プロセスは上の「子プロセスの停止時間」の経路（`stop()`）で止めて回収します。
- 止めた session へ次の要求を送ると、`ExternalAIProcessExitError` を送出します（送らずに失敗するので、閉じた fd への書き込みと区別できます）。
- 上限内の正常な応答は変わりません。

- 状態: 実装済み（応答全体の合計時間の上限。応答の大きさの上限は Issue #34）。
- 最終確認日: 2026-12-20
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

## 子プロセスの停止時間（#29）

`stop()`（session 破棄・`close_child` の共通経路）は、子プロセスを有限時間で必ず停止し、回収（zombie を残さない）します。既定値は次のとおりです。

| 段階 | POSIX | Windows | 既定値 |
| --- | --- | --- | --- |
| 1. 通常終了を待つ（stdin の EOF で自分で終わる） | `waitpid(WNOHANG)` を 10ms 間隔で確かめる | `WaitForSingleObject` | 100ms |
| 2. 終わらなければ強制終了を要求する | `SIGTERM` | `TerminateProcess`。Windows だけ、その前に 1000ms 待つ（下の補足） | Windows の猶予 1000ms |
| 3. 強制終了後の待ち | `SIGTERM` の後に 10ms 間隔で確かめる（上限を超えたら `SIGKILL`） | `WaitForSingleObject` | 1000ms |
| 4. 回収 | `SIGKILL` 後に `waitpid` で回収する（SIGKILL は無視できないため有限時間で戻る） | ハンドルを閉じる | — |

- 停止時間の方針は POSIX と Windows で共通にします（通常終了 100ms、強制終了後 1000ms）。
- Windows の `TerminateProcess` は即座に止まるため、POSIX の `SIGTERM` 後の 1000ms の待ちと総時間を揃えるように、強制終了の前に 1000ms 待ちます（SIGTERM を無視する子と同じ約 1.1 秒で戻る）。
- SIGTERM を無視し、stdin が閉じても終わらない子でも、`stop()` と破棄は約 1.1 秒で戻ります。
- 正常終了（stdin の EOF で子が終わる）の経路は、従来どおり 100ms 以内の確認で回収し、SIGTERM を送りません。
- POSIX の数値は `ExternalAISession::Impl` の `kStopNormalGrace`・`kStopTerminateGrace` に置きます。Windows の `stop()` は同じ値（100・1000）を直接の引数として使います。
- 制限時間の超過は、子の停止と回収の内部処理であり、呼び出し元への例外は送出しません（`stop()` は `noexcept`）。
- 検証: `src/tests/external_ai_session_test.cpp` が、SIGTERM を無視する子（`--mode=stubborn`）の破棄が 1 秒以上 5 秒未満で戻ることと、正常終了の子が 1 秒未満で戻ることを確かめます。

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

## Headless benchmark での計測（#148）

`kadoka_headless_benchmark` は manifest の `transport` で経路を選びます。CLI の引数は増やしていません（既定の挙動は変えていません）。

- `"transport": "legacy_oneshot"` の manifest: 1 手ごとに外部プロセスを起動する経路（legacy）を計測します。
- `"transport": "persistent"` の manifest: 子プロセスを 1 回だけ起動して再利用する経路（persistent）を計測します。

どちらの経路も、出力に次の値が出ます。

| 出力 | 意味 |
| --- | --- |
| `ai_calls` | 思考の呼び出し回数 |
| `average_think_us` / `max_think_us` | 1 手あたりの平均・最大の時間（マイクロ秒） |
| `invalid_attempts` / `turns_with_invalid_attempts` | invalid な提案の件数・それを含んだ手番の件数 |
| `average_invalid_per_turn` / `max_invalid_per_turn` | 1 手あたりの invalid の平均・最大 |
| `invalid_histogram` | 手番ごとの invalid 件数の分布（`件数:手番数`、無ければ `none`） |

確認: `tools/headless_benchmark_transport_check.sh`（CTest の `kadoka_headless_benchmark_transports`）が、合成の `/bin/sh` スクリプト（legacy）と `kadoka_external_ai_session_helper`（persistent）で 1 局ずつ計測し、上の出力の形式と件数を検査します。時間の値は環境依存のため期待値にしません。persistent の helper は合法手だけを返すので、`invalid_attempts=0` を検査します。

## Runtime hot-path 原則の範囲（#44 との対応）

「通常対局は move proposal に必要な処理だけを行い、候補と診断の収集は `inspect` の明示時だけに行う」という原則は、外部 AI（#148）と EvaluatorAI（#44）の両方に当てはめます。実装の事実は次のとおりです。

| 項目 | 外部 AI（persistent・legacy） | EvaluatorAI（#44） |
| --- | --- | --- |
| `think` が `inspect` を呼ぶか | 呼ばない（`exchange_v2("think")`、`run_oneshot(input, false)`） | 呼ばない（`evaluate(input, false)`） |
| 候補の配列 | `think` では作らない（応答の parse で保持しない。値の検証は行う） | `think` では作らない（`materialize_candidates = false`。値の検証は行う） |
| 診断の配列 | `think` では作らない（parse で保持しない） | `think` では作らない（`evaluate` が `materialize_candidates = false` の時は診断の文字列を組み立てず返す。`inspect` の時だけ `engine`・`evaluator_runtime`・`candidate_count` と選んだ候補の診断を追加する） |
| 手の選択・計測値 | `think` と `inspect` で同じ手・同じ標準の計測値 | `think` と `inspect` で同じ手 |
| 残っている通常経路の処理 | 応答の構文の読み取り・検証（bytes・lines の上限を含む） | legal move の作成、評価の case の作成、結果の照合用の配列（id を添字にした `vector`）の構築、全 candidate の検証 |

- 同じ点: 通常の `think` は候補の配列を作らず、明示の `inspect` だけが候補を返します。手の一致は両方で検査します。
- 違う点: 外部 AI は応答の parse 側で保持を止めています。EvaluatorAI は候補の配列と診断の文字列の組み立てを `think` では止めています。照合は hash map をやめ、id を添字にした配列で行います（結果の検証は `think` でも同じく行います）。評価の case の作成は評価器へ渡すために残ります。
- #44 の範囲: 手の選び方（最大の評価値を選ぶ規則と同点の扱い）は変えていません。`think` と `inspect` は同じ `evaluate` を通り、`kadoka_evaluator_ai_tests` の `test_think_matches_inspect_over_positions` が途中の局面で手の一致を確かめます。

確認: `kadoka_headless_benchmark_transports` が両経路の計測出力を検査します。EvaluatorAI の `think` と `inspect` の手の一致は `kadoka_evaluator_ai_tests` の `test_think_and_inspect_agree` と `test_think_matches_inspect_over_positions` が確かめます。`think` で候補・診断を作らないことは公開の戻り値から見えないため、コードの構造（`materialize_candidates` の分岐）で保ちます。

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
- 応答の上限の境界値（`bytes-exact` / `bytes-over`、`lines-exact` / `lines-over`、`line-exact` / `line-over`）。ちょうどの上限は成功し、超過は `ExternalAIProtocolError` になって、以後の要求が `ExternalAIProcessExitError` になる

helper: `kadoka_external_ai_session_helper`
