# 特定定石 book の対局中の滞在・離脱の計測

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 相手が特定定石 AI の book からどこで外れたかを、対局ごとの実戦データとして残す（Issue #66・#477）。次に学習や book の拡張をすべき局面を見つけるための入力になる。
- 状態: 第1単位（#477 の対局中の記録）を実装済み。最初の離脱局面の観測への集計は [frontier 優先サンプリング](frontier-sampling.md) の `observations_from_book_sessions()` で実装済み（Issue #67）。`BookSession` が対局中に book を手ごとに引き、初めて外れた局面を一意に残す。`book_session_to_json()` が 1 行の JSON（`kadoka.book_session.v1`）を作る（`kadoka_custom_book_session_tests`）。frontier の集約、coverage report、Dataset provenance への接続、Dataset Tool からの抽出は未実装（#478 と #66 の残り）。
- 最終確認日: 2026-12-24
- 関連文書: [特定定石 book の schema と lookup](custom-opening-book.md)（book と lookup の契約）、[Position Identity](position-identity.md)（局面キー）、[定石 adapter](opening-book-adapter.md)（8x8 の既存の定石 adapter）。
- 範囲: 盤面サイズ 6・8・10 の特定定石 book を、1 対局の中で記録する部品。
- 対象外: 離脱後の fallback の着手・評価・think time の記録、対局結果との結合、集約（#478）、Dataset の provenance。

## 設計原則

「定石が何手続いたか」ではなく、「実際の相手がどこから独自 book を外すか」を計測する。

## 記録の内容

`BookSessionState` は 1 対局の記録で、次を持つ。

| 項目 | 意味 |
| --- | --- |
| `book_version` | 参照した runtime book の `content_checksum`。版の文字列ではなく内容の同一性 |
| `route_id` | 経路の識別子。呼び出し側が与える |
| `in_book` | まだ book の中か。一度外れたら戻らない（sticky） |
| `book_hit_count` | book の固定手で応じた手数 |
| `first_offbook_ply` | 最初に外れた局面の手数 |
| `first_offbook_position` | 最初に外れた局面の局面キー（正準形の文字列） |
| `first_offbook_reason` | `miss`（entry が無い）または `illegal`（entry はあるが固定手が非合法） |
| `opponent_move_before_offbook` | 外れた局面へつながった直前の相手の着手（元の盤面の座標） |

## 処理

`BookSession::observe_turn()` を自分の手番ごとに 1 回呼ぶ。

1. `in_book` が偽なら、何もせず偽を返す。book を引かない。
2. `lookup_runtime_book()` で盤面を引く（stateless。book は変えない）。
3. `hit` なら `book_hit_count` を 1 増やし、真を返す。
4. `miss` または `illegal` なら、`in_book` を偽にし、局面キー（`make_runtime_position_key()`）・手数・理由・直前の相手の着手を残す。偽を返す。

局面キーは正準形なので、対称な局面は同じ文字列になる。同じ局面の一意な記録と、頻度の集計（#478）の入力になる。

## hot path への影響

- book の中の手では、book の参照（map の検索）と hit 数の加算だけを行う。文字列の作成や解析は行わない。
- 局面キーの文字列は、初めて外れた時の 1 回だけ作る。
- 外れた後は book を引かないので、以降の手の計測の費用は 0 である。

## JSON の書式

`book_session_to_json()` は改行を含まない 1 行の JSON にする。離脱していない対局は、離脱の項目（`first_offbook_ply`・`first_offbook_position`・`first_offbook_reason`・`opponent_move_before_offbook`）を `null` にする。

```json
{"format":"kadoka.book_session.v1","book_version":"sha256:...","route_id":"...","in_book":false,"book_hit_count":1,"first_offbook_ply":1,"first_offbook_position":"kadoka.position.v1|...","first_offbook_reason":"miss","opponent_move_before_offbook":{"row":2,"col":3}}
```

## 検査

`src/tests/custom_book_session_tests.cpp`（`kadoka_custom_book_session_tests`）は合成データだけで確かめる。学習データは使わない。

- 初手の hit で、hit 数・経路・版が記録される
- book に無い局面で初めて外れ、局面キー・手数・理由・直前の相手の着手が一意に残る
- 外れた後は sticky で、book に戻る局面が来ても記録は変わらない
- 対称な局面（90 度回転の像）は同じ離脱局面になる
- JSON は書式名と記録の値を含み、改行を含まない。離脱していない時は `null`

## 未了（Issue #66・#478）

- Headless・League の対局ログへの接続（対局ごとに `BookSession` を作り、JSON を書く）。
- 離脱後の fallback の着手・評価・think time の記録。
- route と book version の Dataset provenance への受け渡し。
- Dataset Tool からの first-offbook 局面の抽出、同一局面の頻度集計、route 別の coverage report。
- training・validation・benchmark の用途の区別。
