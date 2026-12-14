# Move Encoding

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: policy の添字と手の位置を、盤面の大きさごとに1対1で対応させる契約を1か所に定める。
- 状態: `kadoka.move.row_major.v1` を実装済み（6x6・8x8・10x10）。対称変換で添字が1対1のままであることと、学習の添字との一致を検査済み。実行の出力との共通利用は後続。
- 最終確認日: 2026-12-09

実装は `src/kadoka_othello/move_encoding.hpp` と `src/move_encoding.cpp` にあります（#407）。

## 契約

- 添字は盤面の行優先です（`index = row * board_size + col`）。
- Pass は、盤面の升の数の添字（`board_size * board_size`）に置きます。
- policy の長さは `board_size * board_size + 1` です。
- 合法性マスクは、合法手の添字だけを立てます。合法手が無い時は Pass だけを立てます。

## 検査

- 対応する盤面は 6・8・10 です。他の大きさは拒否します。
- 名前は `kadoka.move.row_major.v1` だけを受け付けます。
- 盤面の外の位置・範囲外の添字・盤面の外の合法手は拒否します。

## テスト

- 全ての升で、添字と位置が1対1に戻ること（6・8・10 の全て）。
- 固定の添字（golden）: 10x10 の (0,0) は 0、(9,9) は 99、Pass は 100。8x8 の (7,7) は 63。6x6 の Pass は 36。
- 合法性マスクの立て方、拒否の規則。
- 全ての対称変換（8 通り）で、変換後の升の添字が1対1のまま、Pass の添字が残ること。

## 後続

- 学習の出力と実行の出力で、同じ契約を共通に使う作業。
- simple_learning の添字（`index_to_square`・`kPassIndex`・`kPolicySize`）は、10x10 の契約と一致することをテストで確かめている。

## 学習側の合法性マスクとの照合（#407）

- 初期局面から12手の局面で、学習側の符号化（`encode_position`）の合法性マスクと、この契約の `legal_policy_mask` が、すべての添字で一致することをテストします。

