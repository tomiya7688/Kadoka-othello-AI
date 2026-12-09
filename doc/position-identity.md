# Position Identity

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

`PositionIdentity` は、局面の同一性を手数・履歴・対局 ID を含まずに表す。正方形盤面では D4 の対称変換で正準形を選べる。ハッシュと書式は版ごとに固定し、Issue #458 の土台にする。実装は `src/kadoka_othello/position_identity.hpp` と `src/position_identity.cpp` にある。

## 型

| 項目 | 内容 |
| --- | --- |
| `PositionIdentity` | `rules`（勝敗規則）・`board_size`・`side_to_move`・`board`（行優先の1文字ずつの盤面） |
| `BoardSymmetry` | D4 の8通り（恒等・90/180/270 度回転・左右反転・上下反転・転置・反転転置） |
| `CanonicalPositionIdentity` | 正準形・元からの変換・正準化規則の版（現在は 1） |
| `map_position_under_symmetry()` | マスを対称変換で移した先を返す。着手位置の対応づけに使う（#3 の D4 family 用） |

盤面の文字は `.`（空）・`B`（黒）・`W`（白）。

## 規則

- 含めないもの: 手数、履歴、経路、対局 ID。経路は別の拡張として扱う（#458）。
- 色の入れ替えは対称変換に含めない。手番と色の意味が変わるため。
- 書式は `kadoka.position.v1|rules=<variant>:<version>|size=<n>|side=<side>|board=<cells>` と固定する。
- ハッシュは書式の文字列に対する FNV-1a 64 bit。
- 正準形は、8通りの変換のうち盤面の文字列が最小になるもの。同じ値なら列挙の早い方を選ぶ。

## テスト

`src/tests/position_identity_tests.cpp`（CTest 名 `kadoka_position_identity_tests`）で次を検査する。

- 開始局面の書式とハッシュの固定値（golden vector）。
- 90 度回転の盤面、群の性質（回転の2回適用は 180 度回転に一致、転置の2回適用は恒等）。
- 対称な像からの正準形の一致と、変換の記録の正しさ。
- 規則と手番が同一性に効くこと。
- 盤面の大きさが合わない局面の拒否。

## 未対応（#458 の残り）

- Book・Tree・Dataset の重複除去への接続。現在の Dataset の重複除去は game_id 単位で、局面単位の除去はまだ無い。

## 重複の検出（dedup・#458）

- `canonical_first_occurrence` は、対称変換で同じになる局面を重複とみなし、各局面の代表（最初に現れた位置）を返します。
- 鍵は正準形の `serialize_position_identity` の文字列です。規則・盤面の大きさ・手番・盤面が同じ局面だけが同じ代表になります。
- Dataset の重複除去は `dedupe_model_records` が行います。記録の局面を位置の同一性にし、代表の記録だけを元の順序で残します（規則・手番が違う記録は残します）。
- Book と Tree の重複除去は後続です。

## 正準化の冪等性（#458）

- 正準形をもう一度正準化しても、同じ正準形になり、変換は恒等になります（テストで確認）。

