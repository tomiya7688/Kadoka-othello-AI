# 特定定石 book（custom opening book）の schema と lookup

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 特定定石 AI（#15）の book を、監査用の source artifact と、lookup に必要な最小の runtime artifact に分けて定める（Issue #284・#285）。
- 状態: source entry・runtime book の作成（compile）、JSON の書き出しと厳密な読み込み（parse）、checksum による同一性、正準形の局面キーでの lookup、対称変換による手の戻しを実装済み（`kadoka_custom_opening_book_tests`）。champion の book の中身（#391・#440 の定石データ）、promotion 経路、対局中の再入場 policy（#477）は範囲外。
- 対局 AI（#64）: `CustomOpeningBookAI` を追加した。book に局面があれば固定手を返し、fallback の通常推論を呼ばない。非命中・非合法 entry・対応外の盤面だけ fallback へ渡す。book の版は `book_version_label` で対局の診断に残し、`require_pinned_version` で固定した版と違う book を拒否する。
- 最終確認日: 2026-12-24
- 関連文書: [seed route の文書・validator・book 化](seed-opening-routes.md)（seed 文書から source entry と runtime book を作る経路。Issue #65）、[Position Identity](position-identity.md)（局面キーと正準化）、[定石 adapter](opening-book-adapter.md)（8x8 の既存の定石 adapter。本書の book は 6x6・8x8・10x10 を対象にする）。
- 範囲: 盤面サイズ 6・8・10 の正方形盤で、盤面・手番・規則から定石の固定手を引く。
- 対象外: 定石データの生成・外部データの取り込み、proposal の評価（#286・#287）、bundle と fallback の結合（#289）。

## 2 層の artifact

1. **source artifact** (`SourceEntry`): 監査用。`entry_id`・正準形の局面 `position`・固定手 `fixed_move`（正準形の座標）・`origin`（seed_locked か promoted）・`lineage_ids`・`parent_book_version`・`analysis_ref`・`trust_level`（manual・searched・exact）・`created_generation`・`supersedes` を持つ。
2. **runtime artifact** (`RuntimeBook`): `kadoka.custom_opening_book.v1` の JSON。見出し（`book_id`・`generation`・`code_version`・`seed_checksum`・`source_checksum`・`parent_book_version`・`rules`・`board_sizes`）と、局面キーで引く entry の表を持つ。

runtime は `compile_runtime_book()` が source から決定的に作る。source の監査情報は `source_checksum` に畳み、runtime の同一性は `content_checksum` で決める。

## 局面キーと同一性

- 局面キーは `serialize_position_identity()` の文字列（`kadoka.position.v1|rules=...|size=...|side=...|board=...`）。正準形の盤面・手番・盤面サイズ・規則だけを含み、手順・時間・route・履歴は含まない。
- 比較は文字列の完全一致で行う（ハッシュだけで同一性を判定しない）。
- 版の文字列は同一性の根拠にしない。同じ内容なら同じ `content_checksum` になる（`sha256:<64桁>`）。

## 検査（fail closed）

`compile_runtime_book()` と `parse_runtime_book()` は次を拒否する。

- 盤面サイズが 6・8・10 以外、または `board_sizes` に無い
- 盤面の石数が盤面サイズと一致しない、文字が `.`・`B`・`W` 以外
- 局面が正準形でない（`canonicalize_position_identity` で変わる）
- 固定手が盤外、または正準形の局面で非合法
- 規則が book の規則と違う
- 局面キーの重複（seed と promoted の衝突を含む）、entry_id の重複、空の entry_id
- 読み込み時の局面キーが、盤面・手番・盤面サイズから作り直した値と一致しない（board/side mismatch）
- 未知の `format`（版違い）、型の不正、strict JSON として不正な入力、末尾の余分な文字
- 本文から作り直した checksum が `content_checksum` と一致しない（改ざん）

## lookup の契約（#285）

`lookup_runtime_book(book, board, side, rules)` は stateless で、book も盤面も変えない。

1. 盤面・手番・規則から局面キーを作る。時間・履歴・route は入力に含まれない。
2. 正準形の局面キーで entry を引く。無ければ `Miss`（通常の off-book）。
3. 固定手を、変換の逆変換で元の盤面の座標へ戻す（`inverse_symmetry`。Rotate90 と Rotate270 は互いに逆）。
4. 元の盤面で合法なら `Hit`。非合法なら `Illegal`。`Illegal` は miss と区別し、診断を残して fallback へ切り替える。

`CustomLookupResult` は `kind`・`move`（元の座標）・`entry_id`・`lineage_ids`・`transform` を返す。lineage は監査用で、判定には使わない。

## 対局 AI と版の固定（#64）

- `CustomOpeningBookAI`（`IAIEngine` の実装）は、局面キーで `lookup_runtime_book` を引く。`hit` なら固定手を返し、fallback の `think` を呼ばない。
- `miss`（局面が book に無い）・`illegal`（固定手が元の盤面で非合法）・盤面サイズが 6・8・10 以外・盤面が無い入力は、fallback の結果をそのまま返す。盤面が無い入力は fallback を呼ばず Error にする。
- 判断は局面だけで決まる。手数・経過した手順・一度外れたかの状態は持たない（「何手目まで」を終了条件にしない）。対局をまたぐ状態も持たない。
- 診断は `custom_book.version`（`book_version_label` の値）・`custom_book.hit`・`custom_book.reason`（hit・miss・illegal・unsupported_board_size・invalid_input）・`custom_book.entry_id` を出す。inspect では fallback の診断に足す。
- `book_version_label` は `<book_id>@g<generation>#<content_checksum>` の形で、版の判定は content_checksum で行う。
- `require_pinned_version` は読み込んだ book の content_checksum が、model・package が固定した値と違えば `std::invalid_argument` にする（fail closed）。
- 固定の対象は 6・8・10 で同じ I/F を使う。対称形（8 通り）の局面で同じ手を返すことを合成の book で確かめる。

## 完了条件への対応

- round-trip: `test_round_trip_is_stable`（compile → serialize → parse → serialize が同じ文字列）。
- illegal entry reject: 非合法・盤外の固定手を拒否する。
- board/side mismatch reject: 手番を書き換えた JSON を拒否する。
- version tests: 未知の format、改ざんされた本文、strict parse の失敗を拒否する。
- book hit/miss: 対称変換した盤面で hit、局面や手番・規則が違えば miss。
- legal-only: 戻した手は元の盤面で合法（6・8・10 の全 8 変換で確かめる）。
- seed routes not mutated: lookup は book を変えない（`test_lookup_does_not_mutate_book`）。
- deterministic fixture: 非対称な 8x8 局面で、変換ごとの手の戻りを厳密に確かめる。
- 対局 AI（#64）: 対称形で hit し fallback を呼ばない・同じ入力で同じ手（`test_ai_hit_returns_fixed_move_without_fallback`）、miss と手番違いが fallback へ回る（`test_ai_miss_falls_back`）、非合法 entry が illegal として fallback へ回る（`test_ai_illegal_entry_falls_back`）、版の表示と固定（`test_version_label_and_pin`）。
- 性能（p50/p95/p99 の benchmark、hot path の JSON 排除）: 未実装。lookup は `std::map` の検索で、JSON parse は読み込み時だけに行う構造にした。

## 未実装・保留

- champion の定石データ（#391・#440）と、外部データの取り込みは扱わない。
- package・model descriptor への登録（Book の資産を descriptor から読み、版を固定する経路）は #289 の範囲。本書は `require_pinned_version` までを定める。
- 対局中の一度外れた後の再入場の禁止は session policy であり #477 の範囲。第1単位として `BookSession`（sticky の記録）を実装した。詳細は [book-session-telemetry.md](book-session-telemetry.md)。
- `analysis_ref` の参照先と、`supersedes` による置き換え手続き（#483）は保存するだけで、検証はしない。
