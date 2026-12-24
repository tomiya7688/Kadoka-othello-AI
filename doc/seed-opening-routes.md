# 特定定石 seed route の文書・validator・book 化

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 特定定石 AI（#15）の初期レパートリーを、コードに直書きせず、座標 transcript を正本にした seed 文書として登録する（Issue #65）。
- 状態: seed 文書の読み込み（`kadoka.seed_opening_routes.v1`）、全 route の合法手 replay による検査、合流する局面の固定手の一致検査、正準形への変換と対称形の重複排除、runtime book への変換（`compile_runtime_book` を使う）、route ごとの手順と局面 hash の表、seed book の版（checksum）の出力を実装済み（`kadoka_custom_opening_seed_tests`）。
- 注意: 同梱の seed は **合成 fixture** である。`evaluation/opening-seed/seed_routes_v1.json` の手順と route の名前（野うさぎ・牛など）は、定石の正本として確定していない。実在の定石データ・外部の棋譜は含めていない。
- 最終確認日: 2026-12-24
- 関連文書: [特定定石 book の schema と lookup](custom-opening-book.md)（runtime・lookup の正本）、[Position Identity](position-identity.md)（局面キーと正準化）。
- 範囲: 8x8 標準盤の seed route。入口 3 件（先行: 野うさぎ、後攻: 牛、先行: 相手牛への対応）と、後攻牛の主要分岐 2 件（牛定石 → 白大量取り、飛び出し牛 → 白裏大量）。
- 対象外: 実在の定石データの採録、未確定の手順を補う自動生成、派生定石の追加手続き、盤面サイズ 6・10 の seed。

## 文書の書式

文書は `kadoka.seed_opening_routes.v1` の JSON で、次の項目を持ちます。

| 項目 | 内容 |
| --- | --- |
| `format` | 書式の版。ほかの値は拒否する |
| `book_id` | seed book の識別子 |
| `board_size` | 必ず 8 |
| `rules` | `{"variant": "standard", "rules_version": 1}`。全 route はこの規則で replay する |
| `provenance` | 由来の表示。合成 fixture は `synthetic_fixture` と書く |
| `routes` | route の一覧 |

route は次の項目を持ちます。

- `route_id`: 文書内で一意の識別子。
- `kind`: `entry`（入口）または `branch`（分岐）。branch は `parent_route_id` で親を必ず指す。
- `label`: 人が読む名前。
- `ai_side`: book が手を固定する側（`B` または `W`）。この側の手だけが entry になり、相手の手は経路をたどるための入力になる。
- `transcript`: 初期局面からの座標列（例 `d3`・`c4`）。列は `a`–`h`、行は `1`–`8`。黒番から始まり、手番は交互に変わる。

パス（手番の飛ばし）は表現しません。手番に合法手が無い局面が続く transcript は拒否します。

## 検査（fail closed）

`parse_seed_routes()` は次を拒否します。

- 未知の書式の版、未知のキー、型の不一致、`ai_side` と `kind` と `rules` の不正な値。
- `route_id` の空・重複、`label` の空。
- branch の親が無い、親の transcript を接頭辞に持たない、`ai_side` が親と違う。entry が親を持つ。
- 座標の形式が不正、盤外、非合法手（`replay_route()` が初期局面から 1 手ずつ確かめる）。
- 同じ正準形の局面で、固定手が食い違う route（seed 同士の衝突）。

## 対称形と合流

- 局面は `canonicalize_position_identity()` で正準形にしてから登録します。転置した route は同じ正準形の局面に写るため、1 件にまとまります（`test_transposed_routes_normalize_to_same_entries`）。
- **同じ局面には固定手が 1 つだけ** です。したがって、同じ初期局面から始まる 2 つの入口は、初期局面の 1 手を共有する必要があります。初期局面は転置で自分自身に写るため、初期局面から始まる route の転置コピーを元の文書に足すと、固定手が食い違って拒否されます（`test_mirrored_copy_added_to_original_conflicts`）。
- 同じ局面で手番が `ai_side` の手だけが entry になります。相手の手が違えば別の局面になり、それぞれが別の分岐として並びます。この仕組みで、後攻牛の主要分岐（牛定石・飛び出し牛）を表します。

## 出力

- `format_route_report(route, rules)`: route の 1 行目に `route_id`・`kind`・`label` を書き、手ごとに `ply`・`side`・`move`・`position_hash`（正準形の局面の hash、16 桁）を書きます。
- `format_seed_book_report(file, book)`: `book_id`・`generation`・`seed_checksum`（文書本文の sha256）・`content_checksum`・`version`（`<book_id>@g<generation>#<content_checksum>`）・`entries` を書きます。版の同一性は content_checksum で決まります。

## 同梱の合成 fixture

`evaluation/opening-seed/seed_routes_v1.json` は次の規則で決めた合成の手順です。定石の採録ではありません。

- 各手番で、合法手を行優先の昇順に並べ、指定の番号の手を選ぶ（番号を超えたら最後の手）。
- 「白大量取り」の白の手は、その局面で反転数が最大の合法手（同数なら最も上の手）。
- 「白裏大量」の白の手は、その局面で反転数が最大の合法手（同数なら最も下の手）。
- テスト `test_white_branch_replies_are_max_flip` が、分岐の白の手が反転数の最大であることを確かめます。

この規則は合成 fixture の決め方であり、実際の定石の「白大量取り」「白裏大量」の定義ではありません。正本の定石手順が確定したら、同じ文書の形式で差し替えます（その際は `provenance` を変え、版を上げます）。

## テスト

`kadoka_custom_opening_seed_tests` は次を確かめます。

- 3 入口と 2 分岐が文書から読み込め、親子関係が正しい。
- 全 route の全手順が初期局面から合法手として replay できる。
- 分岐の白の手が反転数の最大である（合成規則の確認）。
- 転置した白番の route は同じ正準形の局面と固定手になる（対称形の重複排除）。
- 初期局面の転置コピーを足すと固定手の衝突で拒否される。
- 相手の手ではなく `ai_side` の手だけが book に登録され、route ごとに lookup で同じ手に戻る。
- 1 手を非合法な座標に改変した文書を拒否する。
- 報告に手順・局面 hash・版が出る。版は再 build で同じ値になり、`require_pinned_version` で固定できる。
- 未知の書式の版・未知のキー・不正な `ai_side` を拒否する。

## 未実装・保留

- 実在の定石の採録と、その由来の確認。定石名の route は、確定した正本の手順が入るまで合成のままです。
- 盤面サイズ 6・10 の seed、派生定石の追加の手続き（seed の回帰 test で固定する運用は、テストの追加で行う）。
- 対局 AI への登録経路（package・model descriptor から seed book を読む経路）は #289 の範囲です。
- 「1 手改変」は非合法手として検出します。合法な別の手への改変は、文書の版（`seed_checksum`・`content_checksum`）の固定で検出します。
