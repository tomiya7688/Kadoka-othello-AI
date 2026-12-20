# おばけモードの演出層（Presentation）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: おばけモード（かどか・まるが石を置く演出）を、Core と AI に入れずに、着手の決定と Board への反映の間に差し込めるようにする（Parent #127・Issue #130）。
- 状態: C++ 側の Presentation I/F（決定と反映の分離・キャラクター解決・OFF 時の既存経路・#130）、入力ロック・手番の state machine（#131）、盤面の移動の計画（#132）、反映と演出の同期・反転の時刻表（#133）、ON/OFF の設定の保存・読み込みと反映タイミング（#134）を実装した。描画・UI・アニメーションは C++ に無いため未対応。
- 最終確認日: 2026-12-19

## 構成

| 部品 | 場所 | 役割 |
| --- | --- | --- |
| 設定・解決器 | `src/kadoka_othello/presentation.hpp`（`PresentationSettings`・`CharacterResolver`） | 手番の色（黒・白）から演出するキャラクターの名前を返す |
| 入口 | `PresentationDispatcher`（`decide`・`apply`・`submit`） | 人間・AI・AI 対 AI の着手を同じ経路で決定し、反映する |
| 送り先 | `PresentationSink` | 決定（`MoveDecided`）と反映（`BoardApplied`）のイベントを受ける。描画は実装側が持つ |
| 実装 | `src/presentation.cpp` | 上の実装 |
| テスト | `src/tests/presentation_tests.cpp`（`kadoka_presentation_tests`） | 解決・OFF 経路・順序・不正な着手・二重適用 |
| 手番の state machine | `src/kadoka_othello/turn_state.hpp`・`src/turn_state.cpp` | 1 手の段階（Idle → 演出 → 反映 → 終了）を進める。入力ロック・skip・終局 |
| 移動の計画 | `src/kadoka_othello/presentation_motion.hpp`・`src/presentation_motion.cpp` | 待機位置から対象マスへ移動し、石を置いて戻るキーフレームを、盤の大きさに依らず正規化して作る |
| テスト | `src/tests/presentation_motion_tests.cpp`（`kadoka_presentation_motion_tests`） | 6・8・10 の盤での位置ずれなし・待機位置・時刻の順序・基本モーションの差し替え・不正な入力 |
| 反転の時刻表 | `src/kadoka_othello/presentation_flip.hpp`・`src/presentation_flip.cpp` | 反映の前後の盤面から、裏返る石と時刻を作る。石を置いた後に裏返る |
| テスト | `src/tests/presentation_flip_tests.cpp`（`kadoka_presentation_flip_tests`） | 1 枚・多方向・角・反転なし・不正な入力・演出の経路と通常の対局の一致 |
| 設定の保存と反映 | `src/kadoka_othello/presentation_settings.hpp`・`src/presentation_settings.cpp` | JSON での保存と読み込み（欠けた値は OFF と既定の名前）・対局中の変更は手番の境界で反映 |
| テスト | `src/tests/presentation_settings_tests.cpp`（`kadoka_presentation_settings_tests`） | 往復・壊れた JSON・形式違い・欠けた値の既定・型違い・境界での反映 |
| テスト | `src/tests/turn_state_tests.cpp`（`kadoka_turn_state_tests`） | 段階の順序・演出中の入力・パス・OFF の経路・skip・終局・全手の反映 |
| E2E テスト | `src/tests/obake_e2e_tests.cpp`（`kadoka_obake_e2e_tests`） | 人間・AI の組み合わせ（4 通り）・ON/OFF・黒白・パス・最終手・複数反転を、決定的な入力で最後まで進める（#135） |

## 決定と反映の分離

- `decide(game, position)`: `Game` の合法手一覧で着手を確かめる。`Game` は変えない。合法なら `MoveDecision`（手番・手数・キャラクター）を返し、演出が有効な時だけ `MoveDecided` を送る。
- `apply(game, decision)`: 決定の手数と手番が今の `Game` と一致する時だけ `Game::play` で反映し、成功した時に `BoardApplied` を送る。一致しない決定は反映せず `false` を返す（二重適用の防止）。
- 合法性と状態遷移の権限は `Game` にある。AI の出力は提案であり、Presentation は盤面を変えない。

`Game` のコピーは作らない。コピーすると listener まで複製され、試しの着手で利用者の callback が呼ばれるため。

## OFF 時の既存経路

- `PresentationSettings::obake_mode` が既定の `false` の時、解決器はどの手番にもキャラクターを返さない。
- その時、演出イベントは 1 件も送らない。`submit` の結果は `Game::play` の結果と一致する（テストで確かめる）。

## キャラクターの解決

- 黒は `black_character`、白は `white_character` を使う。既定は `kadoka`・`maru`。
- 名前が空の側は演出しない（設定の欠けを既存の経路で補う）。
- Core と AI はキャラクターの型を知らない。このモジュールは `official/` の型を include しない。

## E2E の回帰テスト（#135）

`src/tests/obake_e2e_tests.cpp` は、`PresentationDispatcher`・`TurnStateMachine`・`Game` を組み合わせて1試合を最後まで進め、次を確かめる。

- 操作の組み合わせ: 人間対人間・人間対AI・AI対人間・AI対AI を、salt を変えた8試合ずつ回す（計32試合）。乱数を使わず、合法手の添字を手数から決めるので、何度回しても同じ結果になる（flaky にしない）。
- Core の結果: おばけモードの ON と OFF で、盤面の推移・手の列・パス数・終局が一致する。
- OFF: 演出のイベントは 0 件。
- ON: 着手ごとに `MoveDecided` → `BoardApplied` の順で、同じ手数・同じ手を送る。黒は `kadoka`、白は `maru` で演出する。
- 二重着手: 演出中（Idle 以外）の着手は拒否され、同じ段階で反映の要求は1回だけ通り、同じ決定の二重適用も拒否される。
- AI 思考の開始: AI は状態機械が Idle の時だけ思考を始める。
- 人間の誤入力: 打てないマスを送っても決定にならず、演出も始まらない。
- パス: 演出を通さず、イベントを送らない。
- 最終手: 終局後は `GameFinished` で止まり、次の手番を始めない。
- 試合の中に、パスと複数反転（2枚以上）を含む試合があることを確かめる。

## 未対応

- 描画・アニメーション（キャラクターの移動、石を置く演出）は C++ 側に UI が無いため作らない。`PresentationSink` の実装は GUI のある側が作る。
- 対局画面の ON/OFF の切り替え・ラベル・アクセシビリティ（#134 の UI 部分）は未対応（C++ に UI が無い）。描画側は、移動の計画（#132）と反転の時刻表（#133）のキーフレームを画面の大きさへ写す。設定の保存と読み込み（JSON）は C++ 側で行う。

## テスト

`src/tests/presentation_tests.cpp` で次を確かめる。

- OFF は既定の名前も解決しない。ON は黒・白に割り当てた名前を解決する。名前が空なら演出しない。
- OFF の時は、イベントが 0 件で、盤面が `Game::play` の結果と一致する。
- ON の時は、決定が盤面を変える前に送られ、反映の後に `BoardApplied` が送られる。
- 白の着手は白の名前で演出される。
- 不正な着手は決定にならず、盤面もイベントも変わらない。
- 同じ決定を 2 回反映しても 2 回目は何もしない。

## 手番の state machine（#131）

`TurnStateMachine` は、1 手の演出の段階を進めます。

| 段階 | 意味 |
| --- | --- |
| `Idle` | 手番待ち。入力と次の着手を受け付ける |
| `MoveSelected` | 着手が決まった。キャラクターを呼ぶ前 |
| `CharacterEntering` | キャラクターが対象マスへ向かっている |
| `PlacingStone` | 石を置く直前・直後。反映はまだ行わない |
| `ApplyingBoard` | Board に反映する段階（1 手に 1 回） |
| `CharacterLeaving` | キャラクターが待機位置へ戻っている |
| `TurnComplete` | この手の演出と反映が終わった |
| `GameFinished` | 最終手の後。次の手番を始めない |

- 入力ロック: `Idle` 以外の `begin_move` は拒否し、拒否回数（`rejected_inputs`）を増やす。二重着手は起きない。
- パス: 着手の演出を通さず、`ApplyingBoard` へ直接進む。
- OFF（キャラクターなし）: `ApplyingBoard` から直接反映する（既存の経路）。
- 反映の回数: `request_apply` は 1 手に 1 回だけ真を返す。反映の前に `advance` しても進めない（石を置く前に退場させない）。
- skip / cancel: 反映の前の段階からは `ApplyingBoard` へ進め、反映は呼び出し側が 1 回だけ行う。反映の後（退場中）は `TurnComplete` へ進める。
- 終局: 最終手の後は `finish_turn(true)` で `GameFinished` へ進み、次の手番を始めない。

テストは、段階の順序・演出中の入力拒否・パス・OFF の経路・skip の 1 回反映・終局・順序違いの拒否を確かめます。全手番を対局で回す試験では、途中で skip を入れても、手番ごとに反映が 1 回だけ行われ、終局で `GameFinished` になることを確かめます。

## 盤面の移動の計画（#132）

`build_placement_motion` は、1 手の着手モーションのキーフレームを作ります。座標は盤の大きさに依らない正規化座標（左上が (0,0)、右下が (1,1)）です。

| キーフレーム | 時刻 | 位置 |
| --- | --- | --- |
| 待機位置 | 0 | 黒は左の盤外、白は右の盤外（縦は中央） |
| 対象マスの上 | `enter_end` | 対象マスの中心から `hover_height` だけ上 |
| 石を置く | `placement` | 対象マスの中心（石を置く同期点） |
| 対象マスの上（退場の開始） | `leave_start` | 対象マスの中心から `hover_height` だけ上 |
| 待機位置 | 1 | 出発と同じ待機位置 |

- 対象マスの中心は `(col + 0.5) / size`、`(row + 0.5) / size`。石を置くキーフレームは、6・8・10 の盤のどの角・中央でも中心と一致する（位置ずれなし）。
- 基本モーションは `MotionProfile` で差し替えられる。差し替えても置く位置は変わり、時刻だけが変わる。キャラクターごとに別の profile を渡せる。
- 時刻は `0 < enter_end < placement < leave_start < 1` を満たす必要があり、満たさない時は拒否する。盤の外の対象マス・盤の大きさ 0 も拒否する。
- 描画は含まない。描画側はキーフレームを画面の大きさへ写し、`ApplyingBoard` の同期点（`placement`）で反映する（#133）。

## 反映と演出の同期（#133）

### 同期点の定義

- 「石を置く瞬間」は、手の段階の `ApplyingBoard` に入る時。この段階で `request_apply` が真を返した時だけ、Board に反映する。
- 反映は 1 手に 1 回だけ。skip や cancel で演出を飛ばしても、反映の段階へ進んだ時に 1 回だけ行う（`TurnStateMachine` の規則）。
- 反映の後に、反転の時刻表（`FlipSchedule`）を描く。

### 反転の時刻

- 裏返る石は、反映の前後の盤面を比べて求める（`changed_squares`）。石を置いた位置は含めない。
- 時刻は `placement_time + step × 距離`。距離は石を置いた位置から、縦・横・斜めへの歩数。
- 同じ方向の石は近い順に裏返り、方向どうしは同じ時刻から並行して進む（多方向の反転）。
- 時刻は 1 以下でなければならない。直線上にない石・盤の大きさの違いは拒否する。

### 対応する場合

| 場合 | 扱い |
| --- | --- |
| 1 枚の反転 | 1 枚が `placement_time + step` で裏返る |
| 多方向の反転 | 方向ごとに並行して裏返る。同じ時刻に複数枚が並ぶ |
| 角への着手 | 角からの 3 方向（縦・横・斜め）まで同じ規則で裏返る |
| 最終手 | 同じ規則で裏返り、その後 `finish_turn(true)` で終局へ進む |

### 通常の対局との一致

`src/tests/presentation_flip_tests.cpp` は、6・8・10 の盤で、決定・反映・skip を混ぜた演出の経路で対局し、通常の `Game::play` の対局と最終盤面・手の数・結果が一致することを確かめる（fixture の代わりに、同じ手順の対局を並べて比べる）。

## ON/OFF の設定と反映タイミング（#134）

### 保存と読み込み

- 保存の形式は `kadoka.presentation_settings.v1`。`format`・`obake_mode`・`black_character`・`white_character` を持つ 1 行の JSON。
- 読み込みは壊れていても例外を投げず、既定値で返す（`presentation_settings_from_json`）。
- 既定値: おばけモード OFF（標準の挙動を壊さない安全側）、黒は `kadoka`、白は `maru`。
- 欠けた値・型の違う値は、その鍵だけ既定値で補う。どの鍵を補ったかは `reason` に、カンマ区切りで残す（例: `obake_mode_default,black_character_default`）。
- `format` が違う・JSON として読めない時は、全体を既定値にする。

### 対局中の変更の反映タイミング

- 変更は `SettingsHolder::request` で保留する。対局中でも、今の手の設定はすぐには変わらない。
- 保留は、手の段階が `Idle`（次の手番の境界）になった時だけ有効になる（`commit_at_turn_boundary`）。
- 演出の途中（石を置く前後）で変えると、動きと盤面がずれるため、次の手番まで待つ。

### 未対応

- 対局開始前の ON/OFF の画面・切り替えのボタン・ラベル文言・アクセシビリティの確認は、C++ 側に UI が無いため未対応。
