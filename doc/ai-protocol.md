# AI Protocol

## 要約

AI は手（`AIOutput`）を返す。解析用の `AIInspection` は、候補一覧と診断を持つ。候補の評価値は `ScoreValue` として型付きで読み、診断は版（`schema_version`）付きの key/value として保持する（#450）。`think()` は候補を作らず、`inspect()` だけが候補と診断を作る。外部 AI の v1 応答（従来の `move` と4数値の `candidate`）は変えずに受理する。

## 目的

全AIは同じ意味論のstateを受け取り、move proposalを返す。

Game Coreが常にauthority。

## Input

`AIInput` は `kadoka.core_state.v1` と意味論的に同一なnative typed view。

含むもの:

- current board
- side to move
- time

legal-move listは含まない。

native engineはzero-copy board referenceを受け取る。合法手が必要なengineはboard + side-to-moveから内部生成する。

例:

- Random AI: legal setを生成してsampleする。
- Evaluator AI: legal candidateを生成し、feature batchを作ってscoreする。
- Obake Kadoka / Maru: legalityを知らず、空きマスを候補として見る。

## Output

`AIOutput` はboard position 1つのproposal。

proposalは `Game::play()` へ渡し、native/package AI由来でも合法とは信用しない。

`AIInspection.candidates` は開発/解析用に以下を持てる。

- move
- value
- policy
- optional Q
- value_semantic（既定 Heuristic）
- value_perspective（既定 SideToMove）

value_semantic / value_perspective の既定値は、既存producerの実際の意味を確認するまでの仮定である。
型定義は `doc/score-value.md` を参照。

### 型付きの候補スコア（#450）

候補の数値は、次の読み取り関数で `ScoreValue` として得られる。格納の型（`value`・`q` の `double`）は変えず、読む側だけを型付きにしている。

- `candidate_value_score`: value・value_semantic・value_perspective を `ScoreValue` にする。certainty は `Estimated`。
- `candidate_q_score`: Q があれば `ScoreValue`（semantic は `Q`、perspective は value と同じ）。Q がなければ空。Q の値域は producer が定めるため、`validate_score` は呼ばない。

scale_id は `ai.candidate.unspecified.v1` を仮に使う。尺度の意味は producer が確定するまで定まらない。

### AIInspection の版（#450）

`AIInspection::schema_version` は、この構造の形式の版である（現在の値は 2）。版は外部プロトコルの応答には載せず、Runtime 内部の形式を表す。フィールドの意味が変わる時だけ上げる。

### producer ごとの値の契約（#450）

| producer | value の意味 | 視点 | 根拠 |
| --- | --- | --- | --- |
| Obake Maru（局所ヒューリスティック） | Heuristic | None | 占有数と色の混在だけで決まり、手番に依存しない（色対称。`doc/obake-maru.md`）。符号の基準を持たない |
| Obake Kadoka（局所パターン） | Heuristic | None | 局所石配置の特徴だけで決まり、手番に依存しない（色対称。`doc/obake-kadoka.md`）。符号の基準を持たない |
| 外部 AI プロトコル（`candidate` 行） | 未確定 | 未確定 | プロトコル仕様が `value` の意味を定義していない。既定値のまま |
| パッケージ読込（manifest 由来の候補） | 未確定 | 未確定 | 同上。既定値のまま |
| script evaluator | 未確定 | 未確定 | `score` の意味は仕様で定義していない。既定値のまま |

「未確定」の行は、仕様で意味を定めるまで既定値（Heuristic / SideToMove）を仮定として使う。推測で意味を決めない。Obake の2つは、コードの特徴量が手番や色の符号に依存しないことを確認したうえで None にした。

Qを提供しない既存AIは空のままでよい。

candidate情報はCore stateではない。

## AIDecision（#443 の第一段階）

AIの判断結果は `AIDecision`（`src/kadoka_othello/ai_decision.hpp`）で表す。種類は `Move` / `Pass` / `Error` / `Timeout` / `Cancelled`。

- `Move` は手を必要とし、エラーを持たない。
- `Pass` は手もエラーも持たない。
- `Error` は安定したエラーコードを必要とし、手を持たない。
- `Timeout` と `Cancelled` は手もエラーも持たない。

`validate_ai_decision` で上の不変条件を検査する。従来の「手だけ」の出力は `decision_from_move` で `Move` に変換する（標準規則の手の提案専用の互換変換）。

`AIOutput` は判断結果（`decision`）と計測値（`metrics`）を持つ。手は `decision` の Move から、`ai_output_selected_move` で取り出す。従来の `move` フィールドは削除した。外部プロトコルとパッケージ読込は手を読んだ時点で `decision` を Move にする。未設定の出力は『未設定』のエラー判断結果になる。

Headless は判断結果で手を適用する。Move は手を指し、Pass は合法手が無くパスできる時だけ行う。Error・Timeout・Cancelled は適用せず、従来の無効な試行として再試行上限に数える。

外部AIの応答の内容が規約に合わない場合（手・候補・診断の書式が不正、要求番号の不一致、未知の記録、手の無い応答など）は `ExternalAIProtocolError` を送出する。persistent の外部AIはこれを安定したコード `invalid_response` の Error として返す。応答1行は読み切っているため、同じ子プロセスとの以後のやり取りは続けられる。通信の失敗（パイプの切断・プロセスの終了）は従来どおり例外のままである。

標準の計測値（`nodes`・`simulations`・`depth`・`search_effort`）は、数として完全に読めた時だけ受理する。符号・空白・接頭辞・nan・inf は拒否する（#450）。`nodes`・`simulations`・`depth` は符号なし10進整数で、範囲（64bit・`depth` は size_t）を超える値も拒否する。`search_effort` は有限かつ 0 以上の数で、負の値を拒否する。先頭の空白も拒否する（#54）。不正な値のエラーは `key=value` の形で key と value を含み、どの計測値も変更しない。この規則は外部 AI の応答の全経路で同じ関数（`apply_standard_ai_metric`）を通して適用する。Headless・League が使う legacy_oneshot の応答（`package_loader`）でも、不正な標準 metric は `runtime_error` で拒否し、テスト `kadoka_legacy_oneshot_tests` が think と inspect の両方で確認する（#54）。未知の診断は、key と value をそのまま保持する。

### 計測値の単位と移行（#451）

`search_effort` は単位が AI ごとに未定義だったため、経過時間と混ぜて使っていた。次の対応に分ける。

| 項目 | 由来 | 単位 | 用途 |
| --- | --- | --- | --- |
| `nodes` / `simulations` / `depth` | AI の報告 | 個数・回数・手数 | 探索量の比較 |
| `search_effort` | AI の報告（診断 `search_effort`） | 未定義 | AI が報告した値を見るだけ。比較に使わない |
| `elapsed_ms` | Runtime が外側で測定 | ミリ秒 | 経過時間。Relabel の engine 結果に入る |

- Relabel の JSON は、`search_effort` に AI の報告だけを出す（従来は未報告時に経過時間を入れていた）。経過時間は新しいキー `elapsed_ms` に出す。
- Headless・League の集計（`total_search_effort`）は従来どおり AI の報告の合計で、キー名は変えない。
- 単位の付いた拡張計測値は、`elapsed_ms` のように単位を名前に含めて表す。

`think()` は手だけを返し、候補一覧も診断の文字列も作らない。`inspect()` だけが候補と診断を作る（#450, #44）。候補 id から結果を引く照合は、`think()` と `inspect()` の両方で、id を添字にした配列で行う（unordered_map を作らない）。Evaluator は `think()` と `inspect()` が同じ評価の本体（`evaluate`）を使い、候補一覧の作成だけを切り替える。`think()` の候補の省略は公開の戻り値からは見えないが、作業量を減らす。

候補の数値は `validate_ai_candidate` で検査する（#450）。`value` と `q` は有限数、`policy` は有限で 0 以上 1 以下の確率である。外部AIの違反は不正な応答（`invalid_response`）、Evaluator の違反は例外として扱う。`value` の意味（尺度・視点）は producer ごとに上の表で確認し、未確定の行は既定値を仮定として使う。

手の読み取りは `ai_output_selected_move` を通す。Move 以外（Pass・Error・Timeout・Cancelled）は手を返さないので、既定値の手を誤って使わない。Relabel の engine 経路はこれを使い、手の無い判断は合法手として数えない。

常駐型の外部AI（persistent）は、応答が制限時間内に来なかった場合に `ExternalAITimeoutError` を送出し、判断結果を Timeout として返す。例外で対局を止めず、Headless は再試行の対象にする。手の無い判断結果なので、手を読む経路は `ai_output_selected_move` で確認する。遅れて届いた応答は要求番号の不一致として扱われる想定だが、この挙動は未検証である。

適用は `try_apply_decision`（`kadoka_othello/headless.hpp`）で行う。Pass は、合法手が無くパスできる局面でだけ成功し、それ以外は拒否する。テストは `kadoka_ai_decision_tests` で、盤外の手・失敗系の判断が対局を変えないこと、固定の種で見つけたパス局面で手番が進むことを確認する。

#443 の移行は完了した。timeout・不正な応答の型付き処理、`move` の削除、リーグの再試行上限の扱い（投了扱い）、外部プロトコル v2（応答の `pass` と `error`）を含む。

## Invalid move

illegal proposal:

- board不変
- side-to-move不変
- ply不変
- `GameEventType::InvalidMove` 発行

Headlessは `HeadlessConfig::max_invalid_attempts_per_turn` まで同じstateで再問い合わせできる。

GUI / character behavior / loggerはCore legality logicへ混ざらずevent購読で反応できる。

## Package Runtime

`AIPackage` は `IAIEngine` を参照する（所有しない）。`IAIEngine` は package の `LoadedAIPackage::create_match_instance` で対局ごとに作る（#444）。詳細は `doc/ai-package.md` の「Factoryと対局単位の実体」を参照。

旧 `PassThroughAdapter` / `DropLegalMovesAdapter` は撤去済み。legal moves自体がCore inputではないため情報をdropするadapterも不要。

historical manifestに旧 `adapter` keyが残っていても未知compatibility fieldとして無視できる。新manifestでは出力しない。

## External / script

external/script backendはcanonical JSON stateを受け取る。

transport framing、process lifetime、timeoutはRuntime責務でありCore semanticsを変更しない。

## Performance rule

JSONがAPI上の正であることと、native hot pathで毎回serializeすることは別。

- public semantic contract: `kadoka.core_state.v1`
- native execution: `CoreStateView`
- external transport: `core_state_to_json()`

bitboard、fixed buffer、SIMD layout、tensor等を内部派生してよいが、別のpublic Core APIにしない。


## Standard Runtime metrics

`AIOutput` はmove proposalに加えてoptionalな軽量metricsを持てる。

- `nodes`
- `simulations`
- `depth`
- `search_effort`

metricsはGame ruleやCore stateではない。

Headless/Leagueが `collect_metrics=true` の場合だけ集計し、未報告AIはreport count 0として区別する。

external/script backendは次のdiagnostic keyを返すとstandard metricsへ変換される。

```text
diag nodes=12345
diag simulations=800
diag depth=7
diag search_effort=1.5
```

unknown diagnosticは通常の `AIInspection::diagnostics` として保持できる。外部AIの未知の key は、意味を解釈せず key と value をそのまま保持する（外部プロトコルの仕様は `doc/external-ai-protocol.md`）。

### 診断の共通 envelope（#387）

診断の共通の外枠は `DiagnosticEnvelope`（`kadoka_othello/diagnostic_envelope.hpp`）です。形式名は `kadoka.diagnostics.v1`、版は 1 です。`AIInspection::diagnostics`（key/value の一覧）の上に、判断の同一性と component ごとの塊を載せる形にします。

| 項目 | 内容 |
| --- | --- |
| `schema_version` | envelope の形式の版。1 以下だけを受理する（新しい版は意味が変わりうるため拒否する） |
| `config_fingerprint` | 参加者と設定の fingerprint（`fnv1a64:<16桁>`）。必須 |
| `position` | 判断の対象の局面（`PositionIdentity`）。省略可。盤面の大きさと石の文字（`.` `B` `W`）を検査する |
| `selected_move` | 選んだ手。省略可。局面があれば盤面の内側かを検査する |
| `elapsed_ms` | Runtime が外側で測った経過時間。省略可 |
| `sections` | component ごとの `DiagnosticSection`。component 名は envelope の中で一意 |

- `DiagnosticSection` は `component`・`schema_version`・`entries`（key/value）を持ちます。component 名と key は、小文字・数字・`_` を `.` で区切った形で、長さは 64 字以下です。key は section の中で一意にします。value は改行を含めません。
- 前方互換: reader は知らない component の section を、中身を解釈せずに受理して保持します。既知の component の未知の key も拒否せず保持します。
- `think()` の結果には envelope を含めません。envelope は `inspect()` の側だけが作ります。`ModelRecord`・Dataset の本体にも混ぜません。
- 検査は `validate_diagnostic_envelope` が行い、`find_diagnostic_section` で component の塊を探します。テストは `kadoka_diagnostic_envelope_tests`（正常・拒否・境界・未知の component の保持）です。

### envelope の境界の検査（#387）

`kadoka_diagnostic_envelope_tests` は、envelope を think() の結果と Record/Dataset から分けたままにすることを、コンパイル時の検査（`static_assert`）で確かめます。

- think() の経路: `IAIEngine::think` と `ExternalAISession::think` の戻り値が `AIOutput` であることを確かめます。`AIOutput` と `DiagnosticEnvelope` の間に、暗黙の変換も生成も無いことを確かめます。
- Record・Dataset の経路: `ModelRecord`・`DatasetEntry`・`ArtifactRecord`・`GameRecord` と `DiagnosticEnvelope` の間に、変換も生成も無いことを確かめます。

測っていないこと（重要）:

- 構造の検査（`static_assert`）は、think() の戻り値の型に envelope が現れないことだけを保証します。実行時の確保回数は、次の節の計測が1つの AI について測っています。他の AI の think() は測っていません。
- `AIOutput` の中のメンバーを型の検査で列挙することはできません。「メンバーに envelope を含まない」ことは、型の検査ではなく設計上の約束です。`AIOutput` に envelope を足すと、この検査は変換の有無しか見ないため、検出できない場合があります。
- Record の JSONL 出力に envelope が出ないことは、このテストでは検査しません。JSONL の codec は creator 支援ライブラリにあり、このテストは runtime ライブラリだけにリンクするためです。この検査は `kadoka_model_record_tests`（creator 支援ライブラリを使う側）で行います（次の節）。

### envelope を inspect() の出力へ載せる（#387）

- 追加の任意フィールド: `AIInspection::envelope`（`std::shared_ptr<const DiagnosticEnvelope>`、既定は空）を足しました。`output`・`candidates`・`diagnostics`・`schema_version` の名前も意味も変えていないので、既存の読み手はそのまま読めます。`DiagnosticEnvelope` は `ai.hpp` から不完全型で参照するため、`shared_ptr` で持ちます（循環 include を避けるためです）。
- 付け方: `attach_diagnostic_envelope`（`diagnostic_envelope.hpp`）が、`diagnostics` を component 名 `inspect` の1つの section へ、欠落も並べ替えもなく写します。判断結果が Move なら `selected_move` も入れます。
- 判断と理由: 既存の診断を1つの section へ無損失で写せるかは、診断の key の形式（小文字・数字・`_` を `.` で区切る）と一意性、value の改行の無さに依存します。外部 AI や script の key はこれを満たすとは限りません。そのため `AIDiagnostic` の一覧は置き換えず、envelope を追加の写しとして付けます。写せない時（形式違反・key の重複・不正な fingerprint）は envelope を付けず（`false` を返す）、`diagnostics` はそのまま残ります。診断を黙って捨てたり、書き換えたりはしません。
- `think()` の経路は変えていません。`think()` は `AIOutput` のままで、envelope は `inspect()` の結果にだけ付きます。
- JSONL の検査: `ModelRecord` の JSONL には envelope を書きません（Record 本体へ混ぜない）。`kadoka_model_record_tests` の `test_envelope_does_not_enter_record_jsonl` が、envelope の有無で記録の1行が1バイトも変わらないこと、形式名が出ないこと、診断の key/value が往復で保たれることを確かめます。この検査は creator 支援ライブラリ（`KADOKA_BUILD_AI_CREATOR=ON`）が有効なビルドで実行されます。無効なビルドでは `kadoka_model_record_tests` が作られないため実行されません。このリポジトリの標準のビルド（有効）では実行され、通っています。
- 追加のテスト（`kadoka_diagnostic_envelope_tests`）: 正常（無損失の写し・元の診断の保持）、境界（診断が空・Pass で手を捏造しない・key の長さ 64 字と 65 字）、拒否（key の形式違反・重複・改行・空の key・不正な fingerprint、失敗時に既存の envelope を変えない）。
- 測っていないこと: envelope を envelope 専用の JSONL として書く codec は作っていません。envelope を記録として保存する経路が要る時に、別の記録として設計します。

### 型付きの component の例（#387）

feature・search・MC の3つの component について、型付きの section の例を作る関数を `diagnostic_envelope.hpp` に置きました。いずれも `DiagnosticSection` を返し、`validate_diagnostic_envelope` に通ります。key の名前は `search_budget.hpp` のフィールド名に合わせています。

| 関数 | component | key（順） |
| --- | --- | --- |
| `make_feature_diagnostic_section` | `feature` | `feature_set`・`feature_count` |
| `make_search_diagnostic_section` | `search` | `status`（`CompletionStatus`）・`completed_depth`・`nodes`・`simulations`（`SearchOutcome` と `SearchWorkCounts`） |
| `make_mc_diagnostic_section` | `mc` | `simulations`・`status`（`CompletionStatus`） |

- `status` は `to_string(CompletionStatus)` の英字（例: `NodeLimit`）、数は10進数です。0 も受理します。
- 関数は値を検査しません。不正な名前や改行は `validate_diagnostic_envelope` が拒否します。`think()` の経路は変えていません。実際の探索・MC の producer へ繋ぐ作業は、この例を使って別に行います。
- テスト（`kadoka_diagnostic_envelope_tests`）: 正常（3つの section の key と値）、拒否（不正な key・component 名、重複した section と key、改行）、境界（作業量 0・全ての停止理由）。

### think() 経路の確保回数の計測（#387）

`kadoka_think_allocation_tests`（`src/tests/think_allocation_tests.cpp`）が、think() の実行中のヒープ確保の回数を数えます。グローバルな `operator new` の差し替えは、この実行ファイルだけに置きました。ライブラリと他のテストは変わりません。

- 測る対象: `ObakeMaruAI::think()` の1つだけです。理由は、乱数の種を固定すると結果が決まり、盤面だけで呼べて軽く、候補を固定長の配列に置くためです。**他の AI（探索・MC・評価器・外部 AI）の think() は測っていません。** この結果を全 AI に一般化しません。
- 手順: ウォームアップとして 8 回呼んでから、同じ入力で 1000 回呼び、その間の `operator new` の呼び出し回数を数えます。これを同じプロセスで 2 回行います。
- 計数器の裏付け: 計測区間で既知の確保（`new int`）を1回行い、1 以上と数えられることを確かめます。0 回が計数漏れでないことの裏付けです。
- 検査の内容: 2 回の計測が一致すること、有限であること（呼び出し 1 回あたり 1000 回未満）です。具体的な回数は環境で変わりうるため、固定値は検査しません。値は標準出力に出します。

測定値と条件（比較用の記録です）:

| 項目 | 内容 |
| --- | --- |
| AI | `ObakeMaruAI`（種 77、既定の設定） |
| 局面 | 8x8 の初期盤面、黒番 |
| 回数 | ウォームアップ 8 回、計測 1000 回 ×2 |
| ビルド | Release |
| コンパイラ | GCC 13.3（Linux） |
| 結果 | 1 回目 0 回、2 回目 0 回（1 回あたり 0） |

読み方: この条件では、think() の呼び出しは 1000 回の間にヒープ確保を 1 回も行いませんでした。`AIOutput` の判断結果が文字列を持たない Move の場合に限った結果で、エラー判断結果や他の AI では確保が起きる可能性があります。別の条件で比べる時は、上の表の項目を揃えてください。

### ModelRecord v2 adapter

`make_model_record` は `AIInspection` を `kadoka.model_record.v2` の記録へ写す（#446）。判断結果（`AIOutput::decision`）はそのまま写し、候補の value と Q は `candidate_value_score`・`candidate_q_score` で型付きの `ScoreValue` にする。診断は key/value のまま、版（`schema_version`）を `diagnostics_schema_version` へ写す。Pass の判断では手を捏造しない。詳細は [doc/model-data.md](model-data.md) を参照。

## 対局の境界（#452）

- `ExternalMatchScope` は、対局の開始（`start_game`）と終了（`end_game`）を1つの範囲にします。
- 範囲を抜けた時に `end_game` を必ず送ります（例外の経路でも）。`close` で明示的に閉じることもできます。
- `process_per_match` の子プロセスは、範囲を抜けた後に次の対局を始められません（テストで確かめた）。

