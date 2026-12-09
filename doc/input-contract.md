# Input Contract

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: モデルの入力契約を型と fingerprint にし、学習と実行の食い違いを拒否する。
- 状態: 型・fingerprint・照合に加え、simple_learning の artifact の読み込みで照合する。他の学習系への適用は後続。
- 最終確認日: 2026-12-09

`InputContract` は、モデルが入力を読む契約（盤面の大きさ・入力の長さ・手の表現・視点）を表します。実装は `src/kadoka_othello/input_contract.hpp` と `src/input_contract.cpp` にあります。学習時に契約の fingerprint を記録し、実行時に同じ契約で読めるかを確かめることで、学習と実行の食い違い（drift）を防ぎます（#406）。

## 項目

| フィールド | 意味 | 制約 |
| --- | --- | --- |
| `name` | 契約の識別名（例: `kadoka.simple_learning.input.v1`） | 空は不可 |
| `board_size` | 入力が対象とする盤面の一辺 | 1 以上 |
| `input_size` | 入力ベクトルの長さ | 1 以上 |
| `move_encoding` | 手の表現の版（例: `kadoka.move.row_col.v1`） | 空は不可 |
| `perspective` | 入力の視点 | `side_to_move`・`black`・`white` のいずれか |

## fingerprint

- `input_contract_fingerprint` は、全フィールドを長さ付きで並べ、`fnv1a64:<16桁>` の形で返します。
- どれか1つのフィールドが違えば、別の fingerprint になります。
- 不正な契約は fingerprint を作らず拒否します。

## 学習時と実行時の照合

- `check_input_contract_compatible` は、学習時の契約と実行時の契約を比べます。
- 1つでも違うフィールドがあれば、そのフィールド名を含めて拒否します。黙って通さないことが目的です。
- 両方とも `validate_input_contract` で確かめてから比べます。

## artifact への組み込み（simple_learning）

- 学習の artifact（`input_contract.json`）は、契約の fingerprint を `contract_fingerprint` に書きます。
- 読み込み（`load_artifact`）は、ファイルの項目から契約を組み立て直し、(1) 記録された fingerprint と内容が一致すること、(2) 実行時の契約（この実装が読む入力）と一致することを確かめます。どちらかが違えば拒否します。
- manifest の sha256 は別に検査されるため、契約を書き換えた場合は manifest を作り直しても、この照合で拒否されます。

## 記録の入力契約の照合（ModelRecord）

- `check_record_input_contract` は、ModelRecord が記録した入力契約の名前・手の表現・盤面の一辺が、実行時の契約と一致するかを確かめます。
- 違う項目があれば、どの項目かを含めて拒否します。入力の長さと視点は記録に入らないため、照合しません。
- 記録を学習に使う前に、この照合で契約の食い違いを止めます（#406）。

## 読み込みの read-only 検査（#401）

- `load_artifact` は、ディレクトリの中身を読むだけで、ファイルの内容もファイルの一覧も変えません。テストでは、読み込みの前後で全ファイルの内容とファイルの一覧を比べ、同じであることを確かめます。
- 読み込み側は学習や変換の処理を持ちません。学習の artifact を作るのは `save_artifact` だけです。

## 回帰検査（simple_learning）

- 色の入れ替え: 盤面の黒と白を入れ替え、手番も入れ替えて符号化すると、入力と合法性マスクが同じになることを確かめます（視点は手番側）。
- golden fixture: 初期局面・黒番の入力（float の列の並び）の fingerprint を固定値で持ちます。入力の並び・値・長さが変わると、この値が変わって検出されます。意図した変更なら、契約の版（`kadoka.core_state.v1` など）を上げ、固定値を更新します。
- 盤面の対称性（回転・反転）の検査は、まだ入っていません（後続）。

## 未対応

- Mine・Defense・Evaluate Learning・Simple Learning の他の artifact への適用は後続です（#406）。
- ModelRecord の入力契約の文字列（`ModelRecordIdentity::input_contract`）を、この型へ置き換える作業は後続です。照合は `check_record_input_contract` で行います。
