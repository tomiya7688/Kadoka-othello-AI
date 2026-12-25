# weak-solved 結果の検証用 book と teacher dataset への取り込み

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

公開研究の weak-solved 結果（例: 8x8 Othello の初期局面の game-theoretic value）を、**検証 oracle・exact 教師・opening regression** に使うための部品を定めます。目的は、外部の結果を取り込む前後で「値・最善手・由来・検証の有無」を失わずに残し、教師ラベルとして使える形にすることです。状態は、取り込みの書式・検証・変換の部品を `src/kadoka_othello/weak_solved_import.{hpp,cpp}` に実装し、合成の小さい局面（6x6・8x8 の終盤寄り）で決定的なテストを通した段階です（Issue #172）。外部データは取り込んでいません。外部の棋譜・book・結果ファイルは、リポジトリにもテストにも含めません。最終確認日は 2026-12-25 です。関連文書は `doc/exact-solver.md`、`doc/teacher-label.md`、`doc/custom-opening-book.md`、`doc/dataset-pool.md` です。

## 目的

- 既知の強い線（weak-solved の値）から Kadoka Best が理由なく外れることを検出できるよう、検証用 book の1局面を作る。
- exact solver の正しさを、外部の結果と自前の完全読みの両方で照合できるようにする。
- 教師ラベル（teacher dataset）の行として、exact（T0）の値・最善手を書き出せるようにする。
- 「外部の値をそのまま信じる」ことを避ける。取り込みは自前の完全読みで照合できる時だけ通す（既定）。

## 対象と対象外

- 対象は standard Othello の 6x6 と 8x8 です（`board-size identity` を schema の `board_size` として必須にする）。
- 一辺 10 以上は扱いません。`bitboard_exact` の対応範囲（一辺 8 以下）に合わせ、取り込みの段階で拒否します。6x6 と 8x8 を別の dataset として混ぜないよう、`board_size` は必須の項目です。
- weak-solved は「任意局面の完全解決」を意味しません。このモジュールは 8x8 全局面の tablebase を仮定せず、取り込んだ局面だけを扱います。
- misère は対象外です（`doc/misere-ai.md`）。

## 外部データの扱い（必ず守る）

1. **外部の棋譜・book・結果ファイルはダウンロードしない。リポジトリにも入れない。**
2. 外部結果を扱う時は、出所（`source_name`・`source_version`・`license`）と入力1行の checksum（`source_checksum`）を必ず記録する。`license` が空の外部入力は取り込まない。
3. 外部の値は、既定では自前の完全読み（`bitboard_exact::solve_root`）で照合してから使う。石差と最善手の集合が一致しなければ拒否する。
4. 照合を省いた取り込み（`self_verify` を偽）は、`self_verified` を偽にして残す。検証していない値だと記録から読める。
5. GPL など、コードを vendor しにくい出所は、外部オラクルとして実行するか、公開された局面と結果だけを受け取り、自前の solver で再検証する方式にする（Issue #172 の方針）。このリポジトリは外部のコードを含まない。

## 検証用 book の書式（kadoka.verified_exact_book.v1）

1 局面を 1 行の JSON で書きます（JSON Lines）。項目は次の順で固定します。

| 項目 | 内容 |
| --- | --- |
| `format` | `kadoka.verified_exact_book.v1` |
| `board_size` | 一辺（6 か 8） |
| `board` | 盤面の文字列（行優先。`X` は黒、`O` は白、`-` は空） |
| `side` | 手番（`black` か `white`） |
| `disc_difference` | 手番側視点の最終石差（exact の値） |
| `best_moves` | 最善値を持つ手の集合（`a1` 形式、座標の昇順） |
| `move_values` | 手ごとの値（`[手, 石差]` の配列）。自前の完全読みなら全合法手、外部の取り込みで検証を省いた時は最善手だけ |
| `nodes` | 検証に使ったノード数 |
| `origin` | `self_solved` か `imported_public_result` |
| `provenance` | `source_name`・`source_version`・`license`・`source_checksum` |
| `verification` | `engine_id`（`kadoka.bitboard_exact.v1`）・`max_nodes`・`self_verified` |
| `checksum` | 上の項目から作った正準の JSON 文字列の `fnv1a64:<16桁>` |

- 手の表記は `a1` 形式です。列は `a` 起点、行は `1` 起点で、`a1` は `row=0, col=0` に対応します。
- `checksum` は読み込み時に作り直して照合します。1 文字でも改変すると拒否します。
- 盤の整合も読み込み時に確かめます。最善手と手の値は合法手であること、値は石差以下であること、自前の完全読みの entry では最善手の集合が値の最大の手と一致すること。

## 外部オラクル結果の受け口（kadoka.external_oracle_result.v1）

外部の公開結果を1行で受け取る書式です。このリポジトリは外部データを同梱しません。受け口の形だけを定めます。

- 必須: `format`・`board_size`・`board`・`side`・`value`（手番側視点の石差の整数）・`best_moves`・`source_name`・`source_version`・`license`
- 未知のキー・重複キーは拒否します（`parse_json_strict` の規則）。
- 石差は盤の全マス数の範囲に入ること。

## 関数と処理

| 関数 | 役割 |
| --- | --- |
| `solve_verified_entry` | 自前の完全読みで値・最善手・全合法手の値を求め、entry にする。上限に達したら拒否する（部分結果を exact にしない） |
| `parse_external_oracle_line` | 外部結果の1行を厳密に読む（まだ検証しない） |
| `import_external_oracle` | 出所と盤を確かめ、`self_verify` の時は自前の完全読みと照合して取り込む |
| `verified_entry_to_json` / `verified_entry_from_json` | 1行の JSON への書き出しと、checksum 付きの読み込み |
| `to_teacher_label` | entry を教師ラベル（T0・exact）へ変換する |
| `verified_book_to_jsonl` / `verified_book_from_jsonl` | entry 列と JSON Lines（1行1 entry）の往復。盤の一辺の混在と同じ局面の重複を拒否する |
| `write_verified_book_file` | 検証用 book を1ファイルへ書く。同名のファイルは上書きせず、一時ファイル経由で置く |
| `check_verified_book_regression` | 各 entry を自前の完全読みで解き直し、石差と最善手の集合が記録どおりかを確かめる（exact 回帰）。失敗は例外で止めず報告に残す |
| `make_verified_teacher_split` | entry 列を T0 の教師ラベルにし、family 単位で train と validation に分けた派生 Dataset Entry を作る。書き出しは `write_family_split_teacher_datasets` を使う |

教師ラベルへの変換の規則は次のとおりです。

- `quality` は `T0Exact`、`exact` は真です。
- `selected_move` は最善手の先頭、`teacher_best_set` は最善手の集合（同点を捨てない）です。
- `best_value` は石差の尺度（`DiscDifference`・`Exact`・手番側視点・尺度 ID `relabel.exact_disc_difference.v1`）です。`relabel` の exact と同じ尺度を使います。
- `candidates` は `move_values` の各手です。`regret` は最善値との差、`rank` は値の降順（同点は座標順）、`engine_count` は 1 です。
- `family_id`・`canonical_transform`・`canonical_move` は、盤面と手番から `teacher_label` の既存の規則で作ります。
- 取り込みを検証しなかった entry は候補が最善手だけになります。他の手の値は作りません。

書き出した1行は `teacher_label_to_json` の形式で、`*.teacher_labels.jsonl`（`kTeacherLabelRowsSuffix`）の行として使えます。Dataset Pool への登録は、既存の `write_family_split_teacher_datasets` の手続きで行います（本 Issue では登録まではしません）。

## 取り込み結果の経路（book ファイルと teacher dataset）

取り込んだ entry は、次の順で検証用 book と teacher dataset にします。外部データは使わず、合成の局面だけで動きます。

1. `write_verified_book_file` で検証用 book（JSON Lines）を書く。盤の一辺は1ファイルで1種類だけにする。
2. `check_verified_book_regression` で、書いた entry を自前の完全読みで解き直す（exact 回帰）。不一致が1件でもあれば book を使わない。
3. `make_verified_teacher_split` で family 単位の train と validation に分ける。同じ family の局面は同じ側に入るため、対称形の局面が train と validation の両方に入らない（train と holdout の分離）。
4. `write_family_split_teacher_datasets` で側ごとの教師ラベル・分割の記録・派生 Entry を書く。Dataset Pool への登録は既存の手続きで行う（本 Issue では登録しない）。

## 検証

- 自前の完全読みの値・最善手・全手の値は、配列版の exact 参照（`holdout::solve_exact_root`）と一致することをテストで確かめます（6x6・8x8 の合成局面）。
- 不正入力（盤の一辺が 10、盤面の長さ不一致、未知の文字、ライセンスの欠落、形式の違い、小数の値、盤の外の手、非合法手、最善でない手を最善手として書いた結果）は拒否します。
- 改変（石差の数字の書き換え）は checksum で拒否します。
- 外部結果の取り込みは、一致する時だけ通ります。石差を変えた結果は拒否されます。
- 教師ラベルは T0・exact で、`teacher_label_to_json` の行を `teacher_label_from_json` で読み戻せます。
- book ファイルは JSON Lines で往復し、checksum が一致します。同名のファイルは上書きしません。
- 石差を書き換えた entry は、exact 回帰で不一致として報告されます。
- 検証用 book から作った train と validation は、family 単位で両側が空でなく、教師データへ書き出せます（合成の 8x8 局面）。

テストは `src/tests/weak_solved_import_tests.cpp`（ターゲット `kadoka_weak_solved_import_tests`）にあります。合成の局面は初期局面から最初の合法手で決定的に進めて作ります。外部データは使いません。

## 残件

- 外部の公開結果の実データを取り込む作業は、出所とライセンスを確認してから別の作業単位で行います（本 Issue では行いません）。
- 8x8 の検証 slice を #112 の gate へ追加する作業は、後続の Issue で扱います（Issue #172 の未完了項目）。
- Dataset Pool への登録と、実際の公開データの取り込みは、後続の Issue で扱います。
- 検証用 book を Dataset Pool に登録する手続きは、既存の dataset 登録の規則に従って後続で行います。
