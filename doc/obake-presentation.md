# おばけモードの演出層（Presentation）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: おばけモード（かどか・まるが石を置く演出）を、Core と AI に入れずに、着手の決定と Board への反映の間に差し込めるようにする（Parent #127・Issue #130）。
- 状態: C++ 側の Presentation I/F（決定と反映の分離・キャラクター解決・OFF 時の既存経路）を実装した。描画・アニメーションは C++ に無いため未対応。
- 最終確認日: 2026-12-19

## 構成

| 部品 | 場所 | 役割 |
| --- | --- | --- |
| 設定・解決器 | `src/kadoka_othello/presentation.hpp`（`PresentationSettings`・`CharacterResolver`） | 手番の色（黒・白）から演出するキャラクターの名前を返す |
| 入口 | `PresentationDispatcher`（`decide`・`apply`・`submit`） | 人間・AI・AI 対 AI の着手を同じ経路で決定し、反映する |
| 送り先 | `PresentationSink` | 決定（`MoveDecided`）と反映（`BoardApplied`）のイベントを受ける。描画は実装側が持つ |
| 実装 | `src/presentation.cpp` | 上の実装 |
| テスト | `src/tests/presentation_tests.cpp`（`kadoka_presentation_tests`） | 解決・OFF 経路・順序・不正な着手・二重適用 |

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

## 未対応

- 描画・アニメーション（キャラクターの移動、石を置く演出）は C++ 側に UI が無いため作らない。`PresentationSink` の実装は GUI のある側が作る。
- 入力のロック・手番の state machine は #131、盤面の移動の計画は #132、反映の同期は #133、ON/OFF の設定保存と UI は #134 で扱う。

## テスト

`src/tests/presentation_tests.cpp` で次を確かめる。

- OFF は既定の名前も解決しない。ON は黒・白に割り当てた名前を解決する。名前が空なら演出しない。
- OFF の時は、イベントが 0 件で、盤面が `Game::play` の結果と一致する。
- ON の時は、決定が盤面を変える前に送られ、反映の後に `BoardApplied` が送られる。
- 白の着手は白の名前で演出される。
- 不正な着手は決定にならず、盤面もイベントも変わらない。
- 同じ決定を 2 回反映しても 2 回目は何もしない。
