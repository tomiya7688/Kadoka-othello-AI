# AI League

## 要約

AI LeagueはAI Runtime / Headlessの上にあるorchestration層です。リーグの役割は評価（Benchmark）、規則は Standard で対局します。同じ pool の参加者で強制される時間制御が違う時や、時間制御があるのにラベルが空の時は、対局の前に拒否します。

v2（#447）では、参加者の同一性を manifest の場所ではなく内容の fingerprint から作り、Rating を比べてよい単位を `RatingPoolKey` で表します。対局記録は `kadoka.league_game.v2` で書き、v1 の記録も読めます。参加者 ID の計算を変えたため、既存の registry は再登録が必要です（[v2 への移行](#v2-への移行447) を参照）。

AI Leagueは `kadoka_othello_league_support` として分離し、rating、scheduler、世代管理、League logを `kadoka_othello_runtime` へ混ぜません。

## Core API境界

League参加AIも通常対局と同じ境界を使う。

```text
kadoka.core_state.v1
  board
  side-to-move
  time
      ↓
AI proposal
      ↓
Game authoritative validation
```

legal move listはCore入力ではない。

illegal proposalではboard / side / ply不変 + `InvalidMove` event。

## Participant identity

League participantはAI表示名だけでは識別しません。v2（#447）では、manifest の場所ではなく内容の fingerprint から同一性を作ります。

`LeagueParticipantConfig`:

- package manifest path（場所を示すだけで、同一性には使わない）
- board size
- deterministic participant seed
- caller-owned `config_hash`。v2 では fingerprint に含めるが、中身は解釈しない
- `time_profile`（任意）。時間制御プロファイル（例: `5sec`・`1min`）。空は未指定。空でない時だけ `league_config` の fingerprint に入るため、未指定の既存参加者の ID は変わらない（#193）

`LeagueParticipantFingerprints`（同一性の内訳）:

- `package`: package ID / version / interface / entry / model、manifest と model asset の内容。配置場所には依らない。推論の実行コードも内容で含める（#48、下記「推論の実行コード」）
- `effective_config`: 既定値を適用した後の宣言（`effective_manifest_identity`。[ai-package.md](ai-package.md) 参照）
- `league_config`: board size・seed・`config_hash`・RatingPoolKey
- `participant`: 上の3つと package ID / version から作る。participant ID の末尾に使う

### 推論の実行コード（#48）

`package` の内容には、manifest と model asset に加えて、推論に使う実行コードの内容を含めます。含めるのは次のものです。

- `interface` が `external_process`・`python`・`dynamic_library` の時の `entry` ファイル（entry の内容が変わると ID が変わる）
- `external_process` と `python` の `executable`。実ファイルならその内容、command 名（PATH 上の名前）なら文字列を含める。インタプリタ本体の内容は対象外
- `kadoka.script_evaluator.v1` の model asset が参照する `script`・`program`・`library`（設定の `runtime` に応じた参照先）

次のものは含めません。

- `native`（`builtin:` の entry）: 宣言の外に実行コードが無いため、項目を混ぜない。既存の native 参加者の ID は変わらない
- `network`: entry は外部の参照で、内容を手元で固定できない。immutable な version や digest を config として必須化する案は後続（残件）
- 推論に関係しないファイル（README など）と、配置場所の文字列

内容は長さ付きで混ぜ、大きなファイルは `hash_file` と同じく streaming で読みます。テスト（`test_runtime_artifacts_change_participant_identity`）は、entry・script・native_in_process の library の内容変更で ID が変わること、配置場所や無関係なファイルでは変わらないこと、保存済み registry の行が実行コードの変更で再読込拒否されることを確かめます。参照先が読めない時は、fingerprint を作らず例外にします（既存の model asset と同じく fail-closed）。

この変更で、外部・python の参加者は package の fingerprint が変わり、参加者 ID も変わります。既存 registry の扱いは [v2 への移行](#v2-への移行447) と同じで、自動で書き換えず、登録し直します。registry の読み込みでは、再計算した ID と保存された ID を比べるため、実行コードが変わった参加者は不一致として拒否されます（fingerprint mismatch）。

participant IDは次の形です。末尾の16桁は `participant` の fingerprint です。

```text
<id>@<version>:b<board size>:s<seed>:h<participant fingerprint 16桁>
```

例:

```text
kadoka.obake_kadoka@0.1.0:b8:s12345:h0123456789abcdef
```

同じAI名でもcheckpoint/configが異なれば別競技個体です。fingerprint は FNV-1a 64 bit で、取り違えと変更の検出だけが目的です。改ざんに対する暗号学的な保証はありません（[artifact-envelope.md](artifact-envelope.md) の fingerprint と同じ算法）。

## RatingPool

Rating を比べてよい単位を `RatingPoolKey` で表します。

- board size
- variant（勝敗規則。現在は `standard` のみ）
- role（リーグは評価の役割 `benchmark`）
- rules_version（既定は 1）
- time_profile（任意。#195）。時間制御（例: `5sec`・`1min`）。空は未指定

canonical text は `pool.v1:b8:standard:benchmark:r1` です。時間制御がある参加者の pool は、末尾に `:time-<profile>` を付けた `pool.v1:b8:standard:benchmark:r1:time-5sec` になります。time_profile に使えるのは英数字と `.`・`_`・`-` だけで、それ以外（空白・`:`・`|`・引用符）は pool の文字列を作らずに拒否します。pool が違う対局の結果は、同じ Rating に混ぜません。

- 未指定（空）の pool の文字列は従来と同じです。既存の Rating の key と対局記録の `rating_pool` は変わりません。
- 対局記録は、時間制御がある時だけ任意項目 `rating_time_profile` を書きます。読み直すと、同じ pool に戻ります（v1 の記録は未指定）。
- 対局の pool は黒の参加者の時間制御から作ります。黒と白の時間制御が違う対局は、対局の前に `invalid_argument` で拒否します。

現在のリーグは board size ごとに1つの pool を使い、時間制御の pool は参加者の時間制御で分けます。

## Persistent League Registry

schema:

```text
kadoka.league_registry.v1
```

Registryはparticipant設定とratingをJSONLで永続化する。

保存:

- participant_id
- manifest path
- board size
- seed
- config hash
- role
- checkpoint ID
- rating / RD / volatility
- games / wins / losses / draws
- rating_algorithm（`glicko2.v1`。#195）

Registry load時に現在のpackage/configからparticipant fingerprintを再計算し、保存済みparticipant_idと一致しなければrejectする。

これにより同じpathのmodel内容だけ差し替えて過去ratingを誤継承することを防ぐ。

#195 以前の行には `volatility` と `rating_algorithm` が無い。読み込み時は volatility を 0.06 とし、`rating_algorithm` が無ければ旧形式として受け入れる。`rating_algorithm` があって `glicko2.v1` 以外の行は拒否する。

登録時（`register_entry`）は次を拒否し、登録しない:

- participant_id が空、または manifest の場所が空
- 盤面の一辺が 6・8・10 以外
- rating deviation / volatility が正の有限値でない
- wins + losses + draws が games と一致しない
- 同じ participant_id の登録が既にある（duplicate）

Rating の値は、境界ごとに有限値であることを確かめます（#32）。`validate_league_rating`（`src/league.cpp`）は rating・deviation（正）・volatility（正）を検査し、次の入口で呼びます。

- `run_league_schedule` の開始時: 初期値の不正は一手も打たずに拒否する
- `updated_glicko` の結果: 更新後の値が有限であることを確かめ、次の対局へ NaN を渡さない
- `write_game_log`: Rating が有限でない記録は書かずに拒否する（JSON に `nan` を出さない）

登録後の変更も検査付きの関数だけを通す（#58）。`LeagueRegistry` の内部 `vector` は外へ可変で渡さない:

- `entries()` は `const` 参照のみ。挿入・削除・並べ替えは外からできない
- `find()` は `const` のみ。既存の参加者を書き換えるための可変な参照は返さない
- 役割の変更は `set_role(participant_id, role)`。存在しない参加者は拒否する
- Rating の変更は `set_rating(participant_id, rating)`。登録時と同じ検査（RD・volatility が正の有限値、W/L/D と games の一致）を複製に対して行い、通った時だけ反映する。拒否時は登録簿を変えない
- 対局結果の反映 `apply_run_result` は `set_rating` を通す

同一性の確認（`src/tests/league_tests.cpp` の `test_identity_registry_validation_and_round_trip`、#192）:

- 同じ入力を二回読み込むと、participant_id と participant fingerprint が一致する
- 同じファイルを `./` を挟んだ別の表記で指しても、participant_id は変わらない（fingerprint は場所の文字列を使わない）
- 1件を JSON にして読み戻すと、ID・役割・checkpoint・rating が一致する（round-trip）
- 保存された ID を書き換えた行と、未知の format（`kadoka.league_registry.v0` など）の行は読み込みで拒否する

### Role

- `standard`
- `champion`
- `candidate`
- `hall_of_fame`

旧世代/checkpointは通常packageとして登録し、`hall_of_fame` + optional `checkpoint_id` を持たせられる。

## Scheduler

schedulerは対局pairを決めるだけで、Game ruleやAI inferenceを持たない。

### round_robin

同じboard sizeの全participant pair。

### random

全eligible pairをfixed seedでshuffleし、指定pair数を生成する。

pair候補数より多い場合は再shuffleして繰り返す。

### rating_band

rating差が `max_rating_gap` 以下のpairだけからfixed seedで選ぶ。

近いstrength帯の対局生成用。

### candidate_champion

同じboard sizeのCandidateとChampionを組み合わせる。

Champion/Candidate昇格基盤の評価戦に利用する。

### candidate_hof

CandidateとHall of Fameを組み合わせる。

新modelが現Championだけに過適応していないか、旧世代に対する回帰を確認できる。

### champion_hof（#197）

現在のチャンピオン（`champion`）と固定の履歴参加者（`hall_of_fame`）の組を作る。回帰の自動実行に使う。詳しくは [Regression / Hall of Fame](#regression--hall-of-fame197) を参照。

### 盤面サイズの分離・検査（#193）

- 各schedulerは指定盤面（6 / 8 / 10）の参加者だけを選ぶ。他盤面の参加者は含めない。
- round_robinは同じpairを二度出さない。参加者ごとのpair数は全員同じになる。
- randomは全pairを一周として使い、周ごとに全pairをちょうど一度ずつ含む。途中で止めた場合もpairの回数差は1以内になる。
- rating_bandは `max_rating_gap` 以内のpairだけを使う。

検査は `src/tests/league_tests.cpp` の `test_schedule_board_sizes_duplicates_and_balance` で行う。

### 時間制御プロファイルの分離（#193 で pairing まで実装）

- 各schedulerは盤面サイズと `time_profile` が両方一致する参加者だけを選ぶ。`time_profile` の引数は省略可能で、省略時は未指定（空）の参加者を選ぶ。
- 1回の registry schedule（`run_registry_schedule`）で、時間制御が違う参加者の pairing が混ざったら、対局の前に `invalid_argument` で拒否する。
- `time_profile` は Registry の行に任意項目として保存する。未指定の行には項目を書かず、読み込み時は空として扱う。
- 対局の `time_profile_fingerprint` は呼び出し側の `LeagueRunConfig.time_profile` から作るため、pairing の時間制御と実行時の設定が一致するかは呼び出し側の責任である。

リーグでの時間制御の強制: リーグの対局は、各参加者のマニフェストの `time_control` を、その参加者だけに適用して実行します（[対局の時間制御](match-time-control.md)）。超過は `loss` なら時間切れの負け、`auto_move` なら自動の手になります。`time_control` が無い参加者は従来どおり無制限で、結果・記録・参加者 ID は変わりません。`time_profile` のラベルと pool の決め方は変えません。

ラベルと強制される時間制御の一致の検査: 同じ pool（`time_profile` のラベルが同じ組）の参加者は、マニフェストの `time_control` が強制する時間制御（無ければ無制限）が全員同じでなければなりません。違う時、または `time_control` があるのに `time_profile` が空の時は、対局とスケジュール作成の前に `std::invalid_argument` で拒否します（`require_time_profile_matches_control`）。`time_control` が無い参加者は今までどおりで、ラベル・pool の文字列・参加者 ID は変わりません。

Rating の単位（#195 で実装）: `RatingPoolKey` に任意項目 `time_profile` を加えました。時間制御が違う参加者の Rating は、別の pool（key）に入ります。pool の決め方と文字列は [RatingPool](#ratingpool) を参照してください。参加者 ID は変えていないため、registry の既存の行と ID はそのまま使えます。CLI から `time_profile` を指定する口は未追加です。

## 色交換

1 scheduled pairは `games_per_color=1` の場合、

```text
A black vs B white
B black vs A white
```

を必ず実行する。

色交換後は両AI packageをreloadし、character memory等のmatch-local stateを次gameへ漏らさない。

色交換の検査は `test_paired_color_swap_and_fixed_seed_replay` で行い、総当たりの各組が両色で一度ずつ対局することを確かめる。

## Seed / reproducibility

各gameのAI seedは次からdeterministicに導出する。

- League seed
- participant seed
- game index
- color

`LeagueGameRecord` は2種類のIDを持つ。

### game_id

26文字ULID。

Game Record v1のBoardState/GameAuxと同じIDを使う。

### reproducibility_key

participant/config/League seed/game indexから決定的に作る `run-...` key。

game_idはprovenance join用、reproducibility_keyは同条件再実行・duplicate run分析用。

固定seedの再現検査では、game_id（ULIDで毎回変わる）を比べず、reproducibility_key・対局seed・勝敗・石数・rating後の値が一致することを確かめる（#193）。league seedが変われば、reproducibility_keyと対局seedも変わる。

## Rating

Glicko-2（#195）。公式の手順（glicko.net）で、rating・RD（deviation）・volatility（σ）を更新する。実装は `src/glicko2.cpp`（`glicko2_update`）にあり、league の更新と Registry の再計算は同じ関数を使う。

- initial rating: 1500
- initial RD: 350
- initial volatility: 0.06
- 系の定数 τ: 0.5（公式の reference 例と同じ）
- rating period: league は1対局を1 period として更新する。複数対局を1 period にする手順も `glicko2_update` で扱えるが、league の schedule はまだ使わない
- 対局の無い期間は rating を変えず、RD を `sqrt(φ² + σ²)` で広げる
- draw は得点 0.5 として扱う
- RDは不確かさとして保持し、対局数（games）と一緒に読む。rating だけで採用判定しない
- Registryへ保存して次runから継続

検証（`src/tests/league_tests.cpp`）:

- 公式 worked example（1500/200/0.06 と3対局）で 1464.06 / 151.52 / 0.05999 に一致する
- draw・対局の無い期間・1局だけの疎な参加者（RDが大きいまま残る）・200局でのRD減少
- NaN・Inf・RD/σの非正値・得点の範囲外・τの非正値は例外で拒否する
- Rating の NaN・Inf・非正 deviation を、検証・登録・JSON・run 開始の入口で拒否する（`test_rating_values_must_be_finite`、#32）
- `replay_league_ratings` が対局記録だけから、実行結果の rating・RD・σ・対局数を再計算する
- 盤面（pool）が違う対局は別の Rating の key に入り、混ざらない
- 時間制御が違う対局は別の Rating の key に入り、混ざらない（`rating_pool_key_text` の `:time-<profile>`、#195）
- 時間制御が違う二人の対局は、対局の前に拒否する（#195）

表示（#195）: `league_rating_views` は Registry の参加者を盤面と時間制御ごとの表（`LeagueRatingView`）に分けます。各表は pool の文字列と、rating の高い順の行（rating・RD・σ・対局数・勝ち・負け・引き分け）を持ちます。`write_league_rating_view_text` はタブ区切りで書きます。表は読み取りだけで Registry を変えません。CLI からの表示の入口は未追加です。

board sizeはparticipant identityに含まれ、schedulerもboard sizeを明示するため6x6 / 8x8 / 10x10 ratingが混在しない。

参加AIは、読み込みと対局の開始の両方で `CapabilityDescriptor` と照らされ（#456）、対応しない盤面・規則・役割は一手も打たずに拒否される。判定の詳細は [capability.md](capability.md) を参照。

## Runtime metrics

`AIOutput::metrics` はoptional lightweight metricsを持てる。

- `nodes`
- `simulations`
- `depth`
- `search_effort`

Headlessは `collect_metrics=true` の場合だけ集計する。

League logには:

- AI call count
- total/max think time
- invalid attempt
- total nodes + report count
- total simulations + report count
- max depth + report count
- total search_effort + report count

を保存する。

metricを提供しないAIではreport countが0なので、「0 nodes探索」と「未報告」を区別できる。

external/script AIはdiagnostic:

```text
diag nodes=...
diag simulations=...
diag depth=...
diag search_effort=...
```

を返すとstandard Runtime metricsへ変換される。

## 集計と成果物（#196）

対局の記録から、参加者ごとの勝敗・石差・失敗率・AI の集計と、組ごとの直接対決を作ります。実装は `src/kadoka_othello/league_metrics.hpp` と `src/league_metrics.cpp` です。

### 入力と絞り込み

- 入力は `kadoka.league_game.v1` と `v2` の対局記録です。
- 絞り込みは盤面（`board_size`）と時間設定の fingerprint（`time_profile_fingerprint`）で行います。未指定の条件は絞りません。
- 結果は、記録の順に依りません。参加者と組は ID の順に並べます。

### 勝敗と失敗の帰属

- 勝敗は参加者の側から数えます。投了扱いの対局も勝敗に含めます（[失敗の扱い（#194）](#失敗の扱い194)）。
- 失敗（`timeout`・`ai_error`・`ai_cancelled`・`retry_limit_forfeit`）は、失敗で負けた側に数えます。引き分けの失敗は負けた側が決まらないため、両者の `unattributed` に数えます。
- v1 の記録は失敗の理由が `unknown` です。pool の `unknown_reason` に数えます。
- 不正な提案（illegal）は、対局全体（pool）の `invalid_attempts_per_ai_call`（不正な提案数÷AI 呼び出し数）に加えて、提案した側の参加者ごとに `invalid_attempts` と `invalid_attempts_per_ai_call` を出します（#197）。帰属は手番側の記録（`invalid`）から作るため、記録のある対局（`detail_games`）だけを数えます。

### AI の集計（手番側）

- v2 の記録は、手番側ごとの AI 集計を `black_ai`・`white_ai` に持ちます（#196）。旧形式や metrics 無効の対局では `null` で、集計では未報告として扱います。
- 呼び出し数・思考時間（合計・最大・平均）と、nodes・simulations・search_effort は、報告の件数（`reports`）と合計を持ちます。報告が無い時の合計は `null` です。
- 0 の合計（報告あり）と未報告を区別するため、件数を必ず出します。
- latency の p50・p95 は、1 呼び出しごとの思考時間の標本（[標本と局面の段階（#197）](#標本と局面の段階197)）から、最近傍順位で求めます。標本が無い参加者は `null` です。
- モデルサイズと最大メモリは記録に無いため、`LeagueMetricsOptions::resources` で外から渡します。渡さない時は `null` です。

### 標本と局面の段階（#197）

- 手番側の記録（`black_ai`・`white_ai`）は、呼び出しごとの標本 `samples`（思考時間 `us` と、呼び出し時点の石数 `discs`）と、不正な提案ごとの石数 `invalid` を持ちます。標本は不正な提案の呼び出しも含みます。
- p50・p95 は、参加者の全標本を昇順に並べ、順位 `ceil(百分率 × n ÷ 100)` の値を使います（補間しません）。同じ標本からは同じ値になります。
- 局面の段階（slice）は、石数がマス数に占める割合で決めます。盤面の大きさに依らず比べられるようにするためです。
  - `opening`: 石数 × 3 がマス数未満（8 の盤面なら 21 石まで）
  - `middle`: 石数 × 3 がマス数の 2 倍未満（8 の盤面なら 42 石まで）
  - `ending`: それ以外
- 段階ごとに、呼び出し数（`calls`）・不正な提案の数（`invalid_attempts`）・思考時間の合計と平均を出します。
- 標本と帰属の記録（`detail_recorded`）が無い旧形式の手番側は、p50・p95・段階・帰属に数えません。参加者の `detail_games` で、その対局数を示します。`detail_games` が 0 の時は `slices` を `null` にします。

### 組の直接対決（paired）

色を入れ替えた2局を同じ組として合算します。勝敗と石差は、ID の小さい方（`first`）の側から数えます。

### 成果物（`kadoka.league_summary.v1`）

```text
kadoka_ai_league summarize <game-log.jsonl> <summary.json|-> [--board <n>] [--time-profile <fingerprint>]
```

- `input`: 絞り込み前後の対局数と、入力の game log 全体の fingerprint（`fnv1a64:`。取り違えの検出が目的で、改ざんへの保証はありません）。
- `filter`・`pool`・`participants`（ID の順）・`pairs`（ID の順）を持ちます。
- 同じ game log と条件からは同じバイト列になります。数値は小数 6 桁、未設定は `null` です。
- 検査は次で行います。
  - `src/tests/league_tests.cpp` の `test_league_metrics_aggregation`: 手で計算した期待値と、絞り込み・未報告の扱い・記録の順に依らないことを確かめます。
  - `test_league_metrics_detail`: 最近傍順位、段階の境界、手番側への不正な提案の帰属、旧形式の未設定を手計算と比べます（#197）。
  - `test_league_metrics_end_to_end`: 実際の対局の game log から集計し、同じ入力で同じ成果物になることを確かめます。標本の数が呼び出し数と一致し、段階の合計も一致することを確かめます（#197）。
  - CTest の `kadoka_league_summary_reproducible`: CLI の出力が同じ入力から同じバイト列になることを確かめます。

### 残件（#196 の後続）

- opening・mid・end の slice 集計、latency の p50・p95、手番ごとの不正な提案の参加者別の帰属は、#197 で記録を拡張して実装しました（[標本と局面の段階（#197）](#標本と局面の段階197)）。
- 旧形式の記録（標本が無い対局）は、これらを数えません。古い game log を再集計しても増えません。
- blunder rate: 基準となる評価（oracle）との比較が必要で、別の作業とします。

## Regression / Hall of Fame（#197）

現在のチャンピオンを、固定の履歴参加者（Hall of Fame）と定期的に対局させ、新しい改良が古い強さや特定の世代への適応を損なっていないかを自動で確かめます。

### 固定参加者（roster）

Registry の役割で固定参加者を表します。

| 役割 | 意味 | 例（`checkpoint_id`） |
| --- | --- | --- |
| `champion` | 現在のチャンピオン | `current-champion` |
| `hall_of_fame` | 固定の履歴参加者 | `previous-champion`、`classical-baseline`、`random`、`exact-near-endgame` |

`checkpoint_id` は人が読むための名前です。同一性は package と config の fingerprint で決まります（[Participant identity](#participant-identity)）。履歴参加者は `registry-add` で `hall_of_fame` として登録します。登録と読み込み時の検査は #192 で実装済みです。

### 回帰スケジュール

`schedule_champion_hall_of_fame()` は、同じ盤面の `champion` と `hall_of_fame` の全組を作ります。組は `{champion, hall_of_fame}` の順です。

- `champion` が無い、または `hall_of_fame` が無い時は、空の回帰を通さないため例外にします。
- `standard` などの他の役割は組に入りません。
- 候補モデルと履歴の比較には、既存の `candidate_hof` を使います。

### 欠落した成果物の扱い（fail closed）

manifest の削除・差し替えで fingerprint が合わない参加者は、読めない行として残します。

1. `read_league_registry_jsonl_checked()` は、読めた行を Registry に入れ、読めない行を `unavailable`（行番号・参加者 ID・役割・理由）に残す。例外で全体を止めない。
2. `registry-regress` は、読めない行が一つでもあれば、対局・成果物の書き出し・Registry の保存をせずに失敗する。
3. 読めない行を黙って捨てない。Registry の保存は、全行が読めた時だけ行う。これにより、欠けた参加者の過去の Rating を失わない。

`registry-check` は、読めない行を一覧にします。読めない行があれば終了コード 1 を返します。

### 回帰レポート

`kadoka.league_regression.v1` は、組ごとに次を持ちます。

| フィールド | 意味 |
| --- | --- |
| `champion_participant_id`・`opponent_participant_id` | 組の参加者 ID |
| `opponent_checkpoint_id` | 履歴参加者の世代名 |
| `games`・`wins`・`losses`・`draws` | チャンピオンの側から数えた対局数と勝敗 |
| `score` | 勝ち 1・引き分け 0.5 の平均 |
| `champion_failures`・`opponent_failures` | 負けた側に帰属させた失敗（時間切れ・異常終了・中断・再試行上限）の数 |

行は `champion_participant_id`、`opponent_participant_id` の順に並べます。同じ対局記録からは同じバイト列を出します。Rating は報告に含めません。Rating は Registry に保存します。

### 結果の保持

- 対局記録（失敗理由と手番側の AI 集計を含む）は game log に書きます。報告は同じ対局記録から作るため、再計算できます。
- 更新した Rating は、全行が読めた Registry だけに保存します。
- 古い game log や報告を自動で削除する保持期限は、まだ設けていません（残件）。

### 検査

- `src/tests/league_tests.cpp` の `test_champion_hall_of_fame_regression`: 組の選び方、チャンピオンか HOF が無い時の拒否、報告のバイト列の再現性、manifest 欠落時の拒否を確かめます。
- `CMakeLists.txt` の `kadoka_league_regression_*`: CLI で登録 → 検査 → 二回の回帰（同じ入力から同じ報告）を実行します。manifest を消した後の `registry-check` と `registry-regress` は失敗が期待値です（`WILL_FAIL`）。
- 先行テストへの依存は `DEPENDS` ではなく `FIXTURES_SETUP` / `FIXTURES_REQUIRED` で明示します。`DEPENDS` は `ctest -R` で絞ると先行テストが実行されず、`kadoka_league_registry_add_candidate` などが単独で失敗するためです。fixture なら `-R` で後続だけを選んでも先行テストが補われます。
- 同じ方式を Dataset の検査にも使います。`kadoka_dataset_tool_metadata_validation` は `kadoka_dataset_tool_attach_recipe` が作る生成物を読むため、`kadoka_dataset_recipe_metadata_fx` で要求します（以前は `DEPENDS` を使い、`ctest -R` で単独に実行すると失敗しました）。CMakeLists.txt に `DEPENDS` は残していません。

### CLI

```text
kadoka_ai_league registry-check <registry.jsonl>
kadoka_ai_league registry-regress <registry.jsonl> <board-size> <games-per-color> <seed> \
  <game-log.jsonl|-> <regression-report.json|->
```

## Game log

```text
format = kadoka.league_game.v2
schema_version = 2
```

保存:

- game_id
- reproducibility_key
- black/white participant ID
- board size
- actual AI seed
- outcome
- elapsed game time
- Runtime metrics
- rating/RD before/after
- RatingPool（`rating_pool` 文字列と `variant`・`role`・`rules_version`）
- black/white participant fingerprint（`participant`）
- time profile fingerprint（既定は `unlimited`）
- opening set fingerprint（既定は `none`）
- execution environment fingerprint（既定は `unspecified`。実行する側が `LeagueRunConfig::execution_environment` で指定する）
- failure reason（`none`・`retry_limit_forfeit`・`timeout`・`ai_error`・`ai_cancelled`・`unknown`）
- metrics_ref（Runtime metrics の成果物への参照。共有の `ArtifactRef` で、`type` は `artifact_type_name` の名前（例: `league_evaluation`）、`fingerprint` は `fnv1a64:<16桁>`、`locator` は省略できる。保存先が無い対局では `null`。#447・#457）
- black_ai・white_ai（手番側ごとの AI 集計。記録に無い時は `null`。#196）。その中の `samples`（呼び出しごとの `us`・`discs`）と `invalid`（不正な提案ごとの石数）は、#197 で追加した項目です。標本が無い旧形式は、これらの項目を持ちません。

time profile・opening set・実行環境は、中身を解釈せず文字列として fingerprint にします。領域名つきの fingerprint なので、同じ値でも領域が違えば別の値になります。

対局記録の同一性は `league_game_fingerprint` で決めます（#447）。

- 含むもの: 対局の識別・再現キー・盤面の大きさ・seed・結果（勝敗・石数・失敗理由）・RatingPool・両参加者の fingerprint・時間・定石・実行環境の fingerprint・metrics_ref の種類と fingerprint。
- 含まないもの: Rating の前後の値・経過時間・AI 集計（再計算や実行の揺れで変わる派生値・測定値のため）・metrics_ref の場所（locator）。
- `make_league_game_envelope` は、対局記録を `league_evaluation` の envelope にします。親は両参加者（種類 `ai_package`）と metrics_ref。両側が同じ参加者なら親は1つにまとめます。v1 の記録は拒否します。

実行環境は `ExecutionEnvironment`（OS・CPU 構成・コンパイラ・ビルド種別・CPU 型番・論理 CPU 数）で表し、`execution_environment_fingerprint` で fingerprint にします（#402）。

- `environment_mismatches` は、違う項目を固定の順で返します。ハードウェアの項目（`cpu_model`・`logical_cpus`）とソフトウェアの項目（`os`・`arch`・`compiler`・`build_type`）が、どれも結果の比べやすさに影響します。
- `require_environment_match` は、fast profile の昇格のように一致が必要な場面で、違う項目があれば拒否します。一致を求めない場面では、違う項目を警告として扱えます。
- `environment_warnings` は、ハードウェア（CPU 型番・論理 CPU 数）の違いを、拒否せず警告として返します。ソフトウェアの違いは、一致を求める場面で拒否します。
- Rating の pool は、盤面の大きさ・勝敗規則（standard と misere は別）・規則の版・役割・時間制御のどれが違っても混ぜません（`check_rating_pool_match`）。pool を移す時は、明示された時だけ許します（`require_explicit_pool_migration`）。既定では黙って移しません（#415）。
- `execution_environment_json` は、実行環境を fingerprint つきの1行の JSON（`kadoka.execution_environment.v1`）にします。`parse_execution_environment_json` は、知らない項目を拒否し、読んだ内容から fingerprint を導き直して照合します。書き換えられた記録は拒否します（#402）。
- `check_fast_profile_promotion` は、fast profile での昇格は実行環境の一致を要求し、違えば拒否します。それ以外の昇格は、違いを警告として返します。

AI の指標は `MetricDescriptor`（名前空間・名前・単位・版・家族をまたぐ比較の可否）で登録します（#413）。

- `builtin_metric_registry` は、リーグの診断の指標（時間・ノード数・シミュレーション数・深さ・探索量）を単位つきで持ちます。
- `comparability_problem` は、2 つの指標の値を比べてよいかを判定します。名前・単位・版が違う時と、家族をまたぐ比較が許されない時は、理由を返します。report は、この理由を警告として出します。
- `comparison_warnings` は、家族をまたぐ比較で使えない指標ごとに、警告の文字列を返します。report はこの警告を載せます。
- `make_benchmark_envelope` は、ベンチマークの結果が報告する指標の登録（鍵・単位・版）から Benchmark の envelope を作ります。指標の単位や版が変われば、ベンチマークの同一性も変わります（#413）。
- `metric_report_lines` は、測定値を「識別子 = 値 単位」の行にします。家族をまたぐ比較の警告は、行の後ろに続けます。値は有限で 0 以上でなければ拒否します（#413）。
- `league_metric_for_field` は、リーグの対局記録の項目名（例: `total_ai_think_us`）から、登録簿の指標を引きます。

`parse_league_game_record` は v1 と v2 の両方を読みます。

## 再試行上限の扱い（#443）

AIが再試行の上限（`max_invalid_attempts_per_turn`）まで有効な判断を返せない時、リーグは対局を止めず、その手番の側の投了として扱う。

- Headless の `forfeit_on_retry_limit` を true にして実行する。単独の Headless 実行は、従来どおり例外で止める（既定値は false）。
- 投了扱いの対局は、勝敗と石数（投了時点の盤面）に含め、`HeadlessSummary::forfeits` で数える。
- 投了扱いの対局は、GameAux の `forfeit` と `terminal` として Game Record に残る（#448）。勝敗はリーグのゲームログにも残る。
- リーグのゲームログ（v2）では、`failure_reason` が `retry_limit_forfeit` になる（#447）。どちらの手番が投了したかは、現在の集計では区別していない。
- 投了になった手番の試行回数は、再試行の集計（invalid attempt histogram）に含めない。

## 失敗の扱い（#194）

リーグは、AI の失敗を勝敗へ隠さず、理由つきの独立した結果として保存します。再試行の可否は失敗の種類で分けます。

| 事象 | 再試行 | 対局の扱い | failure reason | GameAux の理由 |
| --- | --- | --- | --- | --- |
| 不正な手（Core が受理しない Move） | 許可（1手番で `max_invalid_attempts_per_turn` まで） | 上限を超えたら、その手番の側の投了 | `retry_limit_forfeit` | `invalid_attempt_limit` |
| 時間切れ（Timeout） | 禁止 | その手番の側の投了 | `timeout` | `ai_timeout` |
| 異常終了（Error。子プロセスの終了・不正な応答など） | 禁止 | その手番の側の投了 | `ai_error` | `ai_error` |
| 中断（Cancelled） | 禁止 | その手番の側の投了 | `ai_cancelled` | `ai_cancelled` |
| パス・終局 | - | 通常の終局。パスは Core で行い、terminal で終える | `none` | `terminal` |

決めた内容:

- 時間切れ・異常終了・中断は再試行しない。再試行すると、制限時間の失敗が上限の回数分だけ繰り返されるためである。
- 投了扱いの対局も勝敗に含める。失敗を勝敗から除くと rating が歪むため。理由は `failure_reason` と GameAux の理由で区別し、勝敗へ隠さない。
- 失敗で終えた手番の試行回数は、不正な提案の histogram に含めない（#443 の方針と同じ）。
- 単独の Headless 実行にも同じ規則を適用する。以前は時間切れも再試行の上限まで繰り返していた。

集計は `HeadlessSummary` で行う。`timeouts`・`ai_errors`・`ai_cancellations` が AI の失敗の数で、`forfeits` はそれらと再試行の上限による投了の合計である。リーグは `league_failure_reason_from_summary` で失敗理由を決める。

検査は次で行う。

- `src/tests/core_tests.cpp` の `test_headless_ai_failures_are_not_retried`: 時間切れ・異常終了・中断が再試行されず、理由が Game Record に残る。不正な手が1回だけなら投了にならず、試行回数に残る。
- `src/tests/league_tests.cpp` の `test_failure_reasons_are_independent_results`: 集計から失敗理由への対応、名前、ゲームログの読み直し。

未対応（後続）: プロセス内 AI の未捕捉の例外（`std::bad_alloc` を含む）は捕まえず、リーグの実行を止める。外部プロセスの AI は、異常終了として扱われる範囲で保存する。

## 学習データ

### 推奨: Game Record v1

Registry-runではBoardState / GameAuxの2ストリームを出力できる。

```text
kadoka.board_state v1
kadoka.game_aux v1
```

League game logとGame Recordは同じ `game_id` を共有する。

このためDataset Pool側で、

```text
League provenance
    + game_id
    + BoardState/GameAux
```

をjoinできる。

弱いAI、Obake、old checkpointも局面生成源として保存できるが、その着手をtrusted training labelとは扱わない。

後段のMulti-engine Relabelingで再評価する。

### legacy position stream

旧 `kadoka.league_position.v1` はcompatibility用として残す。

新しいDataset pipelineはGame Record v1 + Dataset Poolを優先する。

## v2 への移行（#447）

v2 は記録の版と参加者 ID の計算を変えます。移行の扱いは次のとおりです。

- 記録の版: v1 は `kadoka.league_game.v1`、v2 は `kadoka.league_game.v2`。書き出しは v2 だけ。読み込みは両方を受け付ける。
- v1 から読んだ記録は `schema_version = 1`、`failure_reason = unknown`（投了を v1 では記録していない）とし、RatingPool は盤面から作る（Standard・Benchmark・r1）。
- v1 の記録は参加者 fingerprint・時間・定石・実行環境の fingerprint を持たない。空のまま読み、同一性の照合には使わない。
- v2 の読み込みは、`rating_pool` 文字列と盤面・規則の項目が食い違う記録を拒否する。
- 参加者 ID は fingerprint の内容が変わったため、既存の参加者の ID と一致しなくなる。registry は読み込み時に保存された ID と再計算した ID を比べるので、旧 ID の registry は読み込みで拒否される。自動では書き換えない（決定）。同じ manifest・seed・config_hash で参加者を登録し直せば、新しい ID が得られる。
- 数値は JSON の double として読むため、2^53 を超える seed は v2 の reader でも正確に戻らない。
- 既存の v1 ログを一括で変換する CLI は未実装。

## 実行コードの fingerprint への追加の移行（#48）

- `external_process`・`python`・`dynamic_library` の参加者は、entry・executable・script evaluator の参照先の内容が package の fingerprint に入るため、参加者 ID が変わる。既存の registry は上の v2 と同じく読み込みで拒否されるので、同じ manifest・seed・config_hash で登録し直す。
- `native`（builtin）と model asset だけの参加者は、項目を追加しないため ID が変わらない。
- 既存の registry を自動で書き換える処理は持たない（決定）。

## API

- `run_round_robin_league()`: 旧互換wrapper
- `run_league_schedule()`: 任意pairing実行
- `LeagueRegistry`: participant/rating永続化
- `schedule_round_robin()`
- `schedule_random_matches()`
- `schedule_rating_band()`
- `schedule_candidate_champion()`
- `schedule_candidate_hall_of_fame()`
- `schedule_champion_hall_of_fame()`: 現在のチャンピオンと Hall of Fame の回帰の組（#197）
- `read_league_registry_jsonl_checked()`: 読めない行を捨てずに一覧にする（#197）
- `build_league_regression_report()` / `write_league_regression_json()`: 回帰の報告（#197）
- `require_league_registry_complete()`: 読めない行があれば回帰を始めさせない（#197）
- `run_registry_schedule()`
- `summarize_league_games()`: 対局記録から集計を作る（#196）
- `write_league_summary_json()`: 集計の成果物を書く（#196）

## CLI

### 旧round-robin

```text
kadoka_ai_league <board-size> <games-per-color> <seed> \
  <game-log.jsonl|-> <position-dataset.jsonl|-> \
  <manifest.json> <manifest.json> [...]
```

### Registryへ追加

```text
kadoka_ai_league registry-add <registry.jsonl> \
  <standard|champion|candidate|hall_of_fame> \
  <board-size> <seed> <config-hash|-> <checkpoint-id|-> \
  <manifest.json>
```

### Registry表

```text
kadoka_ai_league registry-table <registry.jsonl>
```

### Registry scheduler実行

```text
kadoka_ai_league registry-run <registry.jsonl> \
  <round_robin|random|rating_band|candidate_champion|candidate_hof> \
  <board-size> <games-per-color> <seed> \
  <game-log.jsonl|-> <board-state.jsonl|-> <game-aux.jsonl|-> \
  [pair-count] [max-rating-gap]
```

run完了後、更新rating/RDをRegistryへ保存する。

### 回帰（#197）

```text
kadoka_ai_league registry-check <registry.jsonl>
kadoka_ai_league registry-regress <registry.jsonl> <board-size> <games-per-color> <seed> \
  <game-log.jsonl|-> <regression-report.json|->
```

### 集計の成果物（#196）

```text
kadoka_ai_league summarize <game-log.jsonl> <summary.json|-> [--board <n>] [--time-profile <fingerprint>]
```

## スライムAI の参加と強さ artifact（#309）

- `kadoka.slime`（`official/packages/slime/manifest.json`）を通常の参加者として登録し、Random・Obake と round robin で対局させる。手順は `registry-add`・`registry-run round_robin`・`summarize` で、ctest（`kadoka_slime_league_*`）が同じ手順を行う。
- 強さ帯の判定は `tools/check_slime_band.py` が行う。思考時間を含む集計はそのまま照合できないため、決定的な項目だけを artifact（`src/tests/fixtures/slime/strength-band-artifact-001.json`）にして照合する。
- 結果と判定の詳細は `doc/slime-memory.md` の「League の強さ artifact」を参照する。

## 境界

AI LeagueはGame Coreの代わりにrule validationをしない。

Dataset Pool / training recipeもLeague Supportへ逆依存させない。

```text
AI League
  -> Headless / Runtime
  -> Game Core

Game Record
  -> Dataset Pool / Creator
```

## 設計原則

**強いAIだけを集めるのではなく、異なる思想・強さ・探索分布・世代を同じ競技基盤へ載せる。**

## 開始手順の集合と対になる対局（#392）

- `OpeningSet` は、リーグで使う開始手順の集合です。名前・版・手順（黒から交互に打つ合法手の列）を持ちます。
- `validate_opening_set` は、全ての手順が盤面の大きさの中で合法に打てることを確かめます。途中で合法でない手、または手番を飛ばす（パス）が必要な手順は拒否します。盤面は 6・8・10 だけです。
- `opening_set_fingerprint` は、名前・版・盤面・手順（並びに意味がある）から fingerprint を作ります。版や手順が違えば別の集合になります。
- `paired_schedule` は、手順ごとに先手を入れ替えた2局を続けて並べます。同じ手順で色の偏りを打ち消すためです。


## 10x10 の regression suite と開始手順（#317）

- `LeagueRunConfig::opening_moves`（Headless は `HeadlessConfig::opening_moves`）は、全対局の先頭で打つ開始手順です。空なら従来どおり初期局面から始め、結果は変わりません。合法でない手や、終局してしまう手順は `invalid_argument` で拒否します。
- 開始手順を使う時は `opening_set` に集合の fingerprint を入れる必要があります（`none` のままだと拒否します）。記録の `opening_set_fingerprint` で、どの集合で打ったかを照合できます。
- 10x10 の 4 family の suite（`kadoka_regression_10x10`）は、この仕組みで開始局面 64 × 色の入れ替え × seed 集合を打ち、Glicko・勝敗・信頼区間・latency・失敗率を `kadoka.10x10_regression.v1` の artifact に残します。詳細は [10x10 の 4 family regression suite](regression-10x10.md) を参照してください。
- League の参加者の同一性は model.json を共通のモデル記述（`model_id`・`model_kind`・`engine`）として読みます。Simple Learning の model.json にも `model_kind` と `engine` を足しました（重みは変えていません）。

## 昇格プロファイルの閾値検証（#59）

- `PromotionProfile` の任意の閾値（`min_rating_delta` など optional な値）は、設定されている場合に値域を検証します。NaN・Infは比較がすべて偽になり昇格条件を素通りさせるため、必ず拒否します。
- 検証は `ChampionRegistry::register_profile`・`decide_promotion`・`evaluate_candidate_generation` から行い、評価を始める前に不正なプロファイルを拒否します。
- 値域は次のとおりです。
  - 符号に制約のない差分（`min_rating_delta`・`min_average_disc_difference`）: 有限値のみ。
  - 時間・速度（`max_average_think_us`・`min_nodes_per_second`・`min_simulations_per_second`）: 有限かつ 0 以上。
  - 率・精度・スコア（`min_opening_out_score`・`min_difficult_midgame_score`・`min_exact_endgame_accuracy`・`max_major_blunder_rate`）: 有限かつ 0〜1。
- 未設定の閾値は判定に使われないため検証しません。境界値（0 と 1）は受理します。

## 昇格判定の信頼区間（#40）

- 昇格判定の `score_confidence_interval` は、候補の局ごとの score（勝ち 1.0・引き分け 0.5・負け 0.0）から Wilson score interval を求めます。以前の「平均 ± z × 標準誤差」は、全勝・全敗で標本分散が 0 になり、区間が幅 0（[1.0, 1.0] や [0.0, 0.0]）に退化していました。
- 有限の試合数 n では、全勝の下限は 1.0 未満、全敗の上限は 0.0 より大きくなります。n = 1 でも幅 0 の区間にはなりません。z = 1.96 のとき、1 戦全勝の区間は約 [0.21, 1.0] です。
- 試合数が増えると区間の幅は狭くなります（`kadoka_promotion_confidence_tests` で確かめます）。
- `min_confidence_lower_bound` は、この区間の下限と比べます。少数試合の全勝では下限が小さくなり、昇格条件を容易には通過しません。
- 引き分けの意味: 引き分けは 0.5 の score として扱い、0.5 の疑似的な成功（p = 平均 score）とみなして Wilson の式に入れます。勝ち・負けだけの二項分布ではないため、厳密な二項の区間ではなく近似です。引き分けが多い時は、平均が 0.5 に寄り、分散 p(1 - p) / n が大きめに出ます。
- `z = 0` を指定した時は、呼び出し側が幅 0 を求めたとみなし、平均だけの区間を返します。標本が空の時は {0.0, 1.0} を返します。
- 未確定: `confidence_z` の負の値・NaN は検証していません。これは従来どおりで、本 Issue の範囲外です。

## 世代と League の役割の整合性（#42）

- 有効な世代（Champion・Candidate）の participant は、League Registry の役割を1つしか持てないため、世代同士で重ねません。同じ participant を Champion と Candidate に同時に置くと、役割が上書きされ、評価が自己対局になるためです。
- `ChampionRegistry::register_candidate` と `bootstrap_champion` は、登録する世代の participant が、現在の Champion・active な Candidate（プロファイルは問わない）と重なる時に `invalid_argument` で拒否します。
- 検査は役割を変える前に終えます。拒否された時は League Registry の役割も世代の一覧も変わりません。
- `evaluate_candidate_generation` は、Champion と Candidate に同じ participant があれば、対局を始める前に拒否します。
- 役割の変更は `LeagueRegistry::set_role` を通します（#58）。
- 検証は `kadoka_promotion_generation_tests` で固定します。Candidate の拒否・Champion の役割維持・自己対局の拒否・棄却後の役割（Standard）を確かめます。
- 未確定: 過去に Retired・Rejected になった participant を、後から別の Candidate として登録することは拒否していません。その participant の役割は Candidate に変わります。

## 昇格の判定を apply_decision で再検証する（#41）

- `ChampionRegistry::apply_decision` は、渡された `PromotionDecision` の `promoted` を信頼せず、登録中の Profile で `decide_promotion` を呼び直して判定し直します。昇格するのは、現在の Profile の閾値を通過した判定だけです。
- 手で `promoted=true` を組み立てても、評価が閾値未達なら昇格しません。逆に、閾値を通過する評価でも `promoted=false` を渡せば拒否します（渡された値と再判定の結果が一致しない時は `invalid_argument` で拒否し、状態を変えません）。
- 判定の後に Profile の閾値を厳しくした場合、古い判定は現在の Profile で拒否されます。
- Profile が登録されていない判定、Candidate・Champion の状態や Profile の不一致も、従来どおり `invalid_argument` で拒否します。
- 戻り値は、現在の Profile で判定し直した `PromotionDecision` です。棄却の理由（`reasons`）を呼び出し側が受け取れます。
- 検証は `kadoka_promotion_generation_tests` で固定します。閾値未達の手書き昇格の拒否・閾値通過の判定だけの昇格・`promoted` の向きの不一致の拒否・判定後の閾値変更の反映・棄却時の理由の返却を確かめます。
- 関連: 閾値を通過した判定を作る経路は `decide_promotion` だけで、`evaluate_candidate_generation` の評価を入力にします。

## Champion / Candidate 昇格の CLI 経路（#39）

昇格の実装（`src/promotion.cpp`）は `kadoka_othello_league_support` に含まれ、`kadoka_ai_league promotion-run` から一度の自動評価として呼べます。CLI は次の順で処理します。

1. League Registry を検査付きで読む（読めない行があれば対局せずに失敗する）
2. champion-ids と candidate-ids を盤面サイズごとに一人ずつ組にする（組の盤面サイズが一致しない時は拒否する）
3. 組の盤面サイズを Profile（`cli-promotion`・既定の閾値）の盤面サイズにする
4. `ChampionRegistry` に Profile を登録し、Champion を bootstrap し、Candidate を登録する
5. `evaluate_candidate_generation` で対局し、`decide_promotion` で判定し、`apply_decision` で適用する
6. 判定を JSON で書き、更新した League Registry を保存する。標準出力の最後の行に `promoted=true` または `promoted=false` を出す

```text
kadoka_ai_league promotion-run <registry.jsonl> <champion-ids> <candidate-ids> \
  <games-per-color> <seed> <decision.json|-> [--reproducible] \
  [--min-score-rate <0-1>] [--min-confidence-lower <0-1>]
```

- `<champion-ids>` と `<candidate-ids>` はカンマ区切りの participant_id で、同じ数にします。participant_id は manifest の内容と seed から決まる fingerprint です。
- `--reproducible` は、Candidate の再現性を確認済みとして扱うことを呼び出し側が宣言する指定です。付けない時は既定の Profile（`require_reproducible`）で必ず棄却します（fail closed）。
- `--min-score-rate`（既定 0.55）と `--min-confidence-lower`（既定 0.50）は、この実行の Profile の閾値を変えます。0 以上 1 以下の有限な数だけ受け付け、読めない値は使い方の誤り（終了コード 2）にします。閾値を下げた結果は既定の閾値の昇格と意味が違うことに注意します。
- 終了コードは判定の結果に依らず、使い方の誤りは 2、読み書きや欠落の失敗は 1 です。昇格か棄却かは `promoted=` の行で読みます。
- `ChampionRegistry` の状態は永続化していません。この実行の中だけで Champion を bootstrap し、役割は League Registry の役割として残ります。そのため、次の実行では Champion と Candidate を指定し直します。
- 未確定: 盤面サイズごとに別の Profile を CLI から指定する方法はまだありません（Profile は `cli-promotion` の一つだけです）。

検証は CTest の `kadoka_promotion_cli_*` で行います。昇格（閾値を CLI で下げた場合）・既定の閾値での棄却・再現性のない Candidate の棄却を、一時の League Registry で一度ずつ通します。同じ強さの組は既定の閾値では昇格しないため、昇格の case だけ閾値を指定します。盤面サイズ 6・8・10 の三組を一つの Profile で評価する case（`kadoka_promotion_cli_multi_board`）は、盤面サイズごとの判定が一度の実行で通ることを確かめます（判定の内容ではなく、経路が最後まで通ることを確かめます）。

## 世代の系譜・状態遷移・不変条件（#216）

- 世代（`ModelGeneration`）は系譜として `generation_index`（世代番号）と `parent_generation_id`（親の世代 ID）を持ちます。初代の Champion は番号 0 で親を持ちません。Candidate は登録時点の現行 Champion を親にし、番号は親の次です。
- `ChampionRegistry::bootstrap_champion` は親を持つ初代を、`register_candidate` は現行 Champion と違う親・番号を拒否します。拒否は役割も世代の一覧も変えません。
- 世代の状態は `is_valid_model_generation_transition` の遷移表で決まります。新規に作るのは Champion（初代）と Candidate だけです。Candidate → Champion（昇格）・Candidate → Rejected（棄却）・Champion → Retired（退位）を許し、Rejected と Retired は終端です。`apply_decision` は状態を変える前に、この表で遷移を確かめます。
- 世代の participant・generation_id・Profile・系譜は、登録後に `apply_decision` で変わりません。変わるのは状態（status）だけです。
- 系譜を含む世代は `model_generation_to_json` で `kadoka.model_generation.v1` の JSON にでき、`parse_model_generation_json` で同じ値に読み戻せます（format が違う、項目が欠ける、型が違う時は `invalid_argument` で拒否します）。
- `ChampionRegistry::invariant_violations(league_registry)` は、次の不変条件を検査して違反の説明の一覧を返します（空なら満たす）。
  - generation_id が空でなく、一意である。
  - Profile ごとに Champion は高々一人である。
  - 有効な世代（Champion・Candidate）の participant が互いに重ならない（重複参加者の禁止）。
  - 系譜: 親が無い世代は番号 0、親がある世代は親が存在し同じ Profile で、番号が親の次である。
  - 有効な世代の participant の League 役割が、世代の状態（Champion → Champion、Candidate → Candidate）と一致する。
- `ai_league promotion-run` は Candidate を現行 Champion の子（番号 1）として登録します。
- 検証は `kadoka_promotion_generation_tests` で固定します。遷移表（許す遷移と許さない遷移）、系譜の拒否（親の不一致・番号の不一致・親を持つ初代）、系譜の JSON 往復、昇格前後の不変条件と、手で役割・番号を壊した時の違反の検出を確かめます。
- 未確定: 同じ Profile で複数の Candidate を並べると、昇格で退位した Champion を親とする Candidate が残ります。この Candidate は `apply_decision` で判定できません（現行 Champion ではないため拒否されます）。残った Candidate を整理する経路は本 Issue の範囲外です。Candidate の親が退位した状態は不変条件の違反にしていません。
