# 盤面由来の防御型特徴量（隅・X/C・mobility・frontier・stable・parity）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 防御型ラベル（[防御型ラベル](defensive-label.md)）の badness・risk に、盤面から見た危険を足すための候補ごとの特徴量を作ります（Issue #275）。
- 状態: 合成の盤面で動く範囲を実装済みです（`kadoka_defensive_board_features_tests`）。特徴量は手を指す前後の差として、隅・X/C・mobility・frontier・stable・parity を求めます。実データの relabel と、ラベル行（`kadoka.defensive_label.v1`）への書き込みは未接続です（#276）。
- 最終確認日: 2026-12-25
- 関連文書: [防御型ラベル](defensive-label.md)、[Teacher Label](teacher-label.md)、[防御型 model の training pipeline](defensive-model.md)。
- 範囲: 1つの `TeacherLabel` と、その局面の盤面・手番から、候補ごとの `DefensiveBoardFeatures` を作る純粋関数です。学習データは読みません。
- 対象外: 完全読みによる exact endgame loss、実データの relabel への接続（#276）、閾値と重みの校正（#280）、ラベル JSON の書式変更。

## 入力と出力

- 入力: `TeacherLabel`（候補の手と regret だけを使う）、指す前の `Board`、手番側の `Player`。盤面サイズはラベルと一致している必要があります。
- 出力: 候補の順に並んだ `std::vector<DefensiveBoardFeatures>`。`eval_drop` は候補の regret を写します（教師に無ければ空）。
- 盤面は引数の複製に対して動かします。元の盤面は変えません。

## 特徴量の定義

すべて「手を指した後」と「指す前」の差で、手番側から見て正が悪い方向です。

| 項目 | 定義 | 目的 |
|---|---|---|
| `corner_concession` | 相手の合法な隅の数（指した後 - 指す前） | 相手に隅を渡す |
| `xc_risk` | 手番側が、空いている隅の X・C の位置に持つ石の数（指した後 - 指す前） | 隅を守れない位置に石を置く |
| `own_mobility_drop` | 指す前の手番側の合法手数 - 指した後の盤面での手番側の合法手数 | 自分の選択肢が減る（近似） |
| `opponent_mobility_gain` | 指した後の相手の合法手数 - 指す前 | 相手の選択肢が増える |
| `frontier_increase` | 手番側の frontier（空きに接する石）の増分 | 空きに接する石が増える |
| `stable_gain_opponent` | 相手の stable の推定（隅から辺に連なる石）の増分 | 相手の安定石が増える（stable loss） |
| `parity_damage` | 奇数サイズの空き領域（4連結）の数の増分 | 手番側の parity が崩れる目安 |

補足:

- `own_mobility_drop` は、指した後の盤面で手番側の合法手を数える近似です。相手の応手を読んでいないため、正確な先読みではありません。
- `stable_gain_opponent` の stable は、隅から辺に沿って連なる石だけの推定です。盤面全体の安定判定ではありません。
- `parity_damage` の向きは暫定です。奇数の空き領域が増えることを、手番側に不利な目安として扱います。

## 正規化と badness

盤面サイズ（6・8・10）の違いは、次のように正規化して吸収します。

- 隅: 差を隅の数（4）で割ります。
- X/C: 差を X/C の位置の総数（12。盤面サイズによらず 12）で割ります。
- mobility・frontier・stable・parity: 差を `盤面の面積 / 16` で割ります（8x8 では 4、6x6 では 2.25、10x10 では 6.25）。

各項目は正の部分だけを使います（悪さを減らす負の差は 0 とします）。重み付きで足し、1 で頭打ちにした値が `board_badness`（0〜1）です。

| 項目 | 重み（暫定） |
|---|---|
| 隅 | 0.25 |
| X/C | 0.20 |
| 手番側の mobility 減少 | 0.15 |
| 相手の mobility 増加 | 0.15 |
| frontier | 0.10 |
| 相手の stable | 0.10 |
| parity | 0.05 |

`board_risk` は `board_badness >= 0.5` の時に真です。重みと閾値は暫定であり、#280 の校正で見直します。値を変えた時は、テストの期待値も同時に更新します。

## 診断

`defensive_board_features_to_json()` は、1候補の特徴量を JSON の1行にします（改行を含みません）。`schema_version` は診断の版（`kDefensiveBoardFeatureVersion`）で、ラベル行の書式版（`kadoka.defensive_label.v1`）とは別です。ラベル行へは、まだ書き込みません。

## テスト

`kadoka_defensive_board_features_tests` は合成の盤面だけを使います。確かめることは次のとおりです。

- 標準の初期局面では、隅と X/C の差は 0 で、risk は偽になる。
- X の位置（1,1）に石を置くと、`xc_risk` が 1 になる。6・8・10 のすべてで同じ結果になり、`board_badness` は X の重み以上になる。
- 行0の白・黒・白の並びで黒が（0,1）に打つと、白が隅（0,0）を取れるようになる。`corner_concession` が 1、`xc_risk` が 1 になる。
- 候補の順番を保ち、regret を `eval_drop` に写す。regret が無い候補は空のままにする。
- 合法手でない候補と、盤面サイズの不一致は `invalid_argument` で拒否する。
- 診断の JSON に固定の名前の項目が出て、改行を含まない。

## 残件

- exact endgame loss は、完全読みの結果が必要なため本文書の対象外です（#276 の実データ接続と合わせて扱います）。
- `relabel.cpp` の盤面解析（`analyze_relabel_position`）と、本文書の隅・frontier・stable の推定は、同じ考え方の別実装です。共通化は別の作業で行います。
- ラベル行への書き込み（`kadoka.defensive_label.v1` の項目追加）は、書式版の上げ方を含めて #276 で決めます。
