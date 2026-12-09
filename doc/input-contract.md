# Input Contract

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: モデルの入力契約を型と fingerprint にし、学習と実行の食い違いを拒否する。
- 状態: 型・fingerprint・照合は実装済み。学習 artifact への組み込みは後続。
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

## 未対応

- 学習時の artifact（`simple_learning` の `input_contract.json`）へ fingerprint を書き、読み込み時にこの照合を通す作業は後続です。現在は型と照合の規則だけを持ちます。
- Mine・Defense・Evaluate Learning・Simple Learning への適用は後続です（#406）。
