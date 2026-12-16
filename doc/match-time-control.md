# 対局の時間制御（一手時間制・持ち時間制）

## 要約

対局の時間制御を Core で持ちます。方式は次の2つから選べます。

- **一手時間制（per-move）**: 1手ごとに制限時間を設けます。
- **持ち時間制（bank）**: 対局者ごとに持ち時間の総量を設け、手を指すたびに使った時間を引きます。

超過した時の扱いも対局ごとに選べます。

- **負け（loss）**: 超過した側を時間切れで負けにします。
- **自動で進める（auto_move）**: 超過した手を Core が決めた合法手で打ち切り、対局を続けます。

実装の状況: Core の `TimeControl`・判定関数・`AIInput` のスナップショット・外部 AI ラッパーの期限配線までを実装済みです。対局の進行（Headless）への組み込み（`loss` / `auto_move` の処理と持ち時間の消費）も実装済みです。CLI（ヘッドレス）からの指定口（第10引数）と、マニフェストの任意項目 `time_control` からの指定も実装済みです。自動で打った手の印（`game-record-v1` の任意項目 `auto_move: true`）も実装済みです。外部 AI の応答待ちは、決定期限があれば `min(残り時間, response_timeout)` で打ち切ります。期限が無い時は従来どおり `response_timeout` です。この上限は応答全体（最初の行から `end` まで）の合計時間です。1行ごとに数え直しません（#454）。

リーグの対局（`run_league_game`）も、各対局者のマニフェストの `time_control` をその対局者だけに適用します（CLI の指定は無いのでマニフェストだけを使います）。リーグの `time_profile`（pool を分けるラベル）は別の仕組みで、変えていません。ただし、同じ pool の参加者で強制される時間制御が違う時、時間制御があるのにラベルが空の時は、対局の前に拒否します。

マニフェストの任意項目 `time_control` で、対局者ごとの時間制御を指定できます。CLI（第10引数）が `-` 以外なら CLI の値が両対局者に適用され（CLI が優先）、`-` または省略なら各対局者のマニフェストの値がその対局者だけに適用されます。持ち時間の残りも対局者ごとに持ちます。

CLI の指定形式: ヘッドレスの第10引数に `key=value` をカンマ区切りで書きます。キーは `move`（一手時間制の上限、ミリ秒）、`bank`（持ち時間制の持ち時間、ミリ秒）、`policy`（`loss` か `auto_move`、既定は `loss`）です。`-` または省略は無制限です。不正な指定は、対局を始める前に標準エラーへ出して終了コード 2 で終わります。詳細は「実装した形（CLI）」を見てください。

時間の計測は Runtime（実行プロセス）の monotonic clock で行います。超過の判定と結果の意味は Core が決めます。これは #443 の「timeout は Runtime 責務で Core の意味を変えない」という既存の方針を、時間の意味だけ Core へ広げる変更です。

## 背景

現在の外部 AI の応答待ち（`response_timeout`、マニフェストの `timeout_ms`）は、1回の応答の通信上の上限です。対局の意味（一手に何日もかかる、持ち時間を使い切った）は表せません。一手が1日かかるような対局を、そのまま待たせないために、対局の時間制御が要ります。

## 決めたこと

### 方式

| 方式 | 設定 | 超過の判定 |
| --- | --- | --- |
| 一手時間制 | `move_limit_ms`（1手の上限） | その手の決定にかかった時間が上限を超えたら超過 |
| 持ち時間制 | `bank_ms`（対局者ごとの持ち時間） | 残りの持ち時間を超える手を指したら超過。残りが 0 の手番は即超過 |

- 2つの方式は同時に使えません。どちらか一方、または無制限（両方とも未指定）を選びます。
- 持ち時間制では、持ち時間の消費は決定にかかった時間だけです。相手の手番の時間は消費しません。
- 両方とも 0 の時は無制限として扱います（既存の `time_budget = 0` の規約と同じ）。

### 超過時の扱い

- `on_timeout` は `loss` か `auto_move` を選びます。既定は `loss` です。
- `loss`: 超過した側は、時間切れで負けます。対局の結果は、その側の時間切れ負けとして記録します（既存の `ai_timeout` 系の記録を使います）。
- `auto_move`: 超過した時点で、Core が手を決めて対局を続けます。
  - 手は、その局面の合法手のうち、盤のマス順で最も小さい手にします（決定的。乱数を使わない）。
  - 自動で決めた手は、記録の任意項目 `auto_move: true` で自動の手と分かるようにします（下の「実装した形（記録）」）。
  - 合法手が無い局面（パス）は、従来どおりパスとして扱います。

### 期限の伝え方

- `AIInput` に、その手番の時間制御のスナップショットを入れます（方式、残り時間、決定期限）。
- 決定期限は、Runtime の monotonic clock で作る `SearchDeadline` として `IAIEngine` へ渡します。wall-clock は直列化しません（#454 と同じ方針）。
- 外部 AI へは、残り時間を `deadline_ms` として伝えます（既存の `think_with_deadline` の経路）。
- 外部 AI の応答待ちの上限（`response_timeout`）は、決定期限と小さい方を使います。決定期限があれば、応答待ちの上限は `min(残り時間, response_timeout)` で、送る `deadline_ms` と同じ値です。期限が無い（無制限）時は `response_timeout` のままです。上限で応答を読み切れなければ `ExternalAITimeoutError`（Timeout）になります。この上限は応答全体（最初の行から `end` まで）の合計時間の上限です。応答の冒頭で1つの締切を決め、行ごとに数え直しません。そのため、子プロセスが行を少しずつ送り続けても、残り時間を超えて待ちません（#454）。

### 既存の暫定（案B）との関係

現在の暫定（`ExternalAIEngine::think` が `timeout_ms` を決定期限にする）は、この設計で `AIInput` の期限に置き換えます。その時、`timeout_ms` は通信上の上限としてだけ残します。応答待ちの上限も、この設計どおり決定期限と `response_timeout` の小さい方にしました（#454。`exchange_v2` の引数 `response_wait`）。

## 実装した形（Core）

- `TimeControl`（`time_control.hpp`）: `mode`（`Unlimited` / `PerMove` / `Bank`）、`move_limit_ms`、`bank_ms`、`on_timeout`（`Loss` / `AutoMove`）。`make_time_control` は 0 と未指定を同じ「指定なし」とし、両方指定は `std::invalid_argument` で拒否します。直接組み立てた値は `validate_time_control` で検査します。
- 判定関数 `judge_decision_time(control, bank_remaining_ms, started, now)` は純粋関数で、時刻を引数で受けます（fake clock で試せます）。期限は `started + 上限` で、`SearchDeadline::is_expired` と同じ `>=`（期限ちょうどで超過）です。持ち時間の残りが 0 なら経過 0 でも超過です。無制限は超過しません。
- 結果 `TimeoutVerdict` は `exceeded`、`policy`（`loss` か `auto_move`）、`elapsed_ms`、`bank_remaining_ms`（持ち時間制の消費後の残り。超過時は 0）を返します。この結果を対局の進行で使う処理は次の単位です。
- `AIInput`（`CoreStateView`）に任意の `time_control`（`TimeControlSnapshot`: 方式、`remaining_ms`、`decision_deadline`、`on_timeout`）を追加しました。空は従来どおりです。monotonic clock の時刻を含むため JSON へは書きません。`make_time_snapshot` で作り、`search_deadline_from_snapshot` で `SearchDeadline` に変換します。
- 外部 AI のラッパー（`ExternalAIEngine::think`）は、`AIInput` の期限を `think_with_deadline` へ渡します。`AIInput` に期限が無い時（無制限）は、期限なしの `SearchDeadline` を `think_with_deadline` へ渡します。従来の `think` ではなくこちらを選んだ理由は、V2 では期限なしの時に `response_timeout`（`timeout_ms`）がそのまま応答待ちの上限になり、V1 は従来の経路になるため、既存の挙動と既存テストが変わらないからです。これで案B（`timeout_ms` を今から数える暫定）は置き換え済みで、`timeout_ms` は通信上の上限としてだけ残ります。

### 実装した形（対局の進行）

- `HeadlessConfig` に `time_control`（既定は無制限）と注入できる `clock`（空なら steady_clock）を追加しました。無制限では時計を読まず `AIInput::time_control` も空のままで、従来と結果・記録は同じです。
- 超過の適用は純粋関数 `apply_timeout_verdict(game, verdict)` です。`loss` は対局に触れず `Forfeit` を返し、`auto_move` は合法手のうち盤のマス順（行、次に列）で最小の手を打ちます。合法手が無ければパスします（ただし対局ループはパスの局面で AI を呼ばないので、実際には通常パスが先に処理されます）。
- 判定は AI の1回の判断ごとに、手番開始時刻から `judge_decision_time` で行います。超過した判断結果は使いません。不正な手の再試行も同じ手番開始時刻と手番開始時の残りから判定するため、二重に引きません。
- 持ち時間は対局者ごとに保持し、その手番の判定結果の残りで更新します。相手の手番では減りません。使い切った次の手番は経過 0 でも超過です。
- `loss` の記録は、既存の `ai_decision` の `timeout`（`ai_timeout`）と投了（`forfeit`）です。集計では `timeouts` と `forfeits` に数えます。
- `auto_move` で打った手は、記録の `accepted_move` に任意項目 `auto_move: true` が付きます（下の「実装した形（記録）」）。

### 実装した形（記録）

- 項目名は `auto_move`、値は `true` です。GameAux の指し手の行（`accepted_move`）の最上位に足します。
- 通常の手には項目を書きません。項目が無いことが通常の手を意味します。無制限と `loss` の対局の記録は、従来と完全に同じで項目が1つも増えません。
- `game-record-v1` の版は上げません。既存のフィールドも変えません。
- パスは手ではないので、自動のパスにも印は付けません。
- 読む側は、項目が無い既存の記録も、`auto_move` 付きの記録も読めます。値は `true` か `false` だけを受け付け、それ以外は拒否します。`false` は通常の手として読みます。検証（`validate_game_record`）は、指し手以外の出来事に `auto_move` が付いた記録を不正とします。
- 印は Headless が `GameRecordRecorder::mark_last_move_auto` で付けます。テストは `headless_time_control_tests` です。

### 実装した形（CLI）

- 入口は `kadoka_othello_headless` の第10引数です。従来の第1〜第9引数の意味は変えていません。
- 解析は純粋関数 `parse_time_control_spec(std::string_view)`（`time_control.hpp`）です。内部で `make_time_control` を使います。
- 形式: `key=value` のカンマ区切り。例: `move=500`、`bank=60000,policy=auto_move`。

| キー | 意味 | 単位・値 | 既定 |
| --- | --- | --- | --- |
| `move` | 一手時間制の上限 | ミリ秒、0 以上の整数 | 指定なし |
| `bank` | 持ち時間制の持ち時間 | ミリ秒、0 以上の整数 | 指定なし |
| `policy` | 超過時の扱い | `loss` か `auto_move` | `loss` |

- 無制限の表記: 第10引数の `-` または省略（従来どおり）。`move=0` のように 0 だけを指定した場合も、既存の規約（0 は指定なし）に合わせて無制限です。
- 拒否の条件（`std::invalid_argument`。CLI は `invalid time control: …` を標準エラーへ出して終了コード 2）: 空文字、空のキー、`=` の無い項目、末尾や連続のカンマ、未知のキー、同じキーの重複、数値でない値（小数、符号付き、`-5` などの負の値）、桁あふれ、`policy` の不明な値、`move` と `bank` の同時指定（値が 0 でも拒否）。
- 決めた判断: キー名は設計書の `move_limit_ms`・`bank_ms`・`on_timeout` を短くして `move`・`bank`・`policy` にしました。既定の `policy` は設計どおり `loss`（安全側）です。無制限の表記は、他の位置引数の「指定なし」と同じ `-` にしました。`policy` だけの指定は時間制限が無いので無制限です。
- テスト: 解析関数は `time_control_tests`、CLI の入口は ctest の `kadoka_headless_cli_time_control_*`（正常系・無制限・拒否系）です。

### 実装した形（マニフェスト）

- マニフェストに任意の項目 `time_control` を足します。形は `{"move_ms": <整数>, "bank_ms": <整数>, "on_timeout": "loss" | "auto_move"}` で、キーの意味と単位（ミリ秒）は CLI の `move`・`bank`・`policy` と同じです。項目が無ければ無制限です。
- `move_ms` と `bank_ms` は同時に指定できません（値が 0 でも拒否）。`on_timeout` の既定は `loss` です。0 は「指定なし」の規約に従います。
- 不正な値（未知のキー、負の値や小数、同時指定、不明な `on_timeout`、オブジェクトでない値）は、マニフェストの読み込みで `std::invalid_argument` になります。対局を始める前に分かります。読み込みは `package.cpp` の `read_time_control` で、値の検証は `make_time_control` の規約を使います。v1 と v2 のどちらでも書けます。
- 優先順位は `apply_manifest_time_controls`（`headless.hpp`）に集約しています。CLI の第10引数が `-` 以外なら、その値（`HeadlessConfig::time_control`）を両対局者に適用します。`move=0` のように 0 だけの指定も CLI の指定として扱い、無制限になります。CLI が `-` または省略なら、各対局者のマニフェストの `time_control` をその対局者だけに適用します（`HeadlessConfig::black_time_control` と `white_time_control`）。
- 対局の進行（`run_games`）は、手番の側ごとに時間制御を選びます。対局者別の指定があればそれを、無ければ共通の `time_control` を使います。持ち時間の残りも対局者ごとに持つので、一方だけに時間制御を付けた時は、その側だけが超過の扱いを受けます。無制限の側は時計を読まず、`AIInput::time_control` も空のままです。
- リーグ: `run_league_game` が `apply_manifest_time_controls(headless, false, 黒のマニフェストの time_control, 白のマニフェストの time_control)` を呼びます。リーグには CLI の時間制御の指定が無いため、マニフェストだけを使います。`time_control` が無い参加者（現在の `official/` の全部）は従来どおり無制限で、結果・記録・参加者 ID は変わりません。テスト用に `LeagueRunConfig::clock`（空なら monotonic clock、fingerprint には入れない）で時計を注入できます。テストは `league_tests`（`test_league_enforces_manifest_time_control`）です。
- マニフェストの `time_control` は `effective_manifest_identity`（リーグの参加者 ID）に含めません。AI の実体ではなく対局の条件だからです。
- テスト: 読み込みは `package_manifest_tests`、対局者ごとの扱いと優先順位は `headless_time_control_tests`、CLI の入口は ctest の `kadoka_headless_cli_manifest_time_control_*` です。

### 実装した形（ラベルとの一致検査）

- 同じ pool（`time_profile` のラベルが同じ組）に入る参加者は、強制される時間制御（マニフェストの `time_control`。無い・0 だけの指定は無制限）が全員同じでなければなりません。違えば、対局やスケジュール作成の前に `std::invalid_argument` で拒否します。
- マニフェストに `time_control`（無制限でないもの）があるのに `time_profile` が空の参加者も、同じく `std::invalid_argument` で拒否します。強制されているのにラベルが無い状態を作りません。
- `time_control` が無い参加者（今の `official/` の全部）は従来どおりで、ラベルは空のまま、結果・記録・参加者 ID は変わりません。ラベルの文字列、pool の文字列、参加者 ID の作り方も変えていません。
- 検査は `require_time_profile_matches_control`（`league.hpp`）です。対局の入口 `run_league_game` と、registry のスケジュール作成 `run_registry_schedule` の、既存の時間制御の混在検査（#193）と同じ場所で呼びます。テストは `league_tests`（`test_time_profile_matches_enforced_time_control`）です。

## 未決事項

- **時間制御の設定の記録**: 時間制御の設定そのもの（方式・上限・超過時の扱い）を記録へ足すかは未決です。足す場合も、既存のフィールドを変えず任意の項目を足し、版は上げません。（自動の手の印と記録の形式は、上の「実装した形（記録）」で決定済みです。）
- **リーグでの扱い（決定済み）**: リーグの対局は、各対局者のマニフェストの `time_control` をその対局者だけに適用します（上の「実装した形（マニフェスト）」）。`time_profile` のラベルと pool の決め方は変えません。
- **ラベルと実際の時間制御の一致の検査（決定済み）**: 検査を入れました（下の「実装した形（ラベルとの一致検査）」）。
- **内蔵 AI への適用**: 内蔵 AI の探索は `SearchDeadline` を既に持つ部分があります（`pessimistic_search`、`misere`）。どの AI から配線するかは、方式ごとに別の単位で決めます。

## 実装の範囲（予定）

1. （実装済み）Core: `TimeControl`（方式・上限・超過時の扱い）と、超過の判定関数（fake clock で試せる形）。
2. （実装済み）`AIInput` に時間制御のスナップショットを追加し、`IAIEngine` が決定期限を受け取れるようにする。
3. （実装済み: Headless）対局の進行側で、方式ごとに残り持ち時間を消費し、超過を `loss` か `auto_move` で処理する。
4. （実装済み）外部 AI のラッパーは、`AIInput` の決定期限を使う（案B の暫定を置き換える）。応答待ちの上限も決定期限と `response_timeout` の小さい方にする（#454 で実装済み）。
5. テスト（判定関数・スナップショットは `time_control_tests` で実装済み。進行側は `headless_time_control_tests`）: 一手時間制と持ち時間制の境界、`loss` と `auto_move` の結果、自動の手が決定的であること、パスの局面、無制限。
