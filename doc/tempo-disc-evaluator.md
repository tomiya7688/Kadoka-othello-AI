# tempo・石差・空きマス数の評価器（tempo disc evaluator）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 有段者型AIの終盤で、空きマス数・領域の偶奇・手番の tempo（相手の即時 pass）・石差・最後の手の推定を、候補手ごとの軽量な heuristic feature として数えるための純粋関数を定める（Issue #179）。
- 状態: 候補ごとの着手後の空きマス数、着手後の奇数・偶数領域の数、候補に接する領域からの最後の手の推定、即時 pass による tempo、late weight を掛けた石差、寄与・score・診断を実装済み。
- 最終確認日: 2026-12-20
- 関連文書: [偶数理論 / parity evaluator](parity-evaluator.md)（空き領域分解と即時 pass の元。領域の偶奇の定義はここを参照）、[終盤評価器](late-evaluator.md)（終盤の石差を扱う別の評価器）、[Phase Profile](phase-profile.md)（late weight を渡す側）、[ScoreValue](score-value.md)。
- 範囲: 8x8 盤面で、手番側の合法手ごとに tempo・石差の score と診断を出すこと。
- 対象外: 正確な終局評価（exact solver の責務）、相手の応手を 2 手先まで読むこと、weight の最終値（#333）、phase からの late weight の算出（呼び出し側が渡す）、評価器の IAIEngine への接続、#174 の feature 集約への接続（本リポジトリに #174 の文書が無いため、この作業では行わない）。

## 目的と基本フロー

候補手は「着手後に相手が打てるか」「着手後の空きの偶奇」「石差」で比べる。parity evaluator が領域の偶奇を見るのに対し、本評価器は tempo（pass による手番の取り直し）・石差・空きの数と、候補に接する領域の最後の手を補う。

```text
root position（盤面・手番）・late_weight（呼び出し側が phase から渡す 0 ～ 1）
  -> 手番側の合法手ごとに
       board の copy に手を適用する
       着手後の空きマス数・石差を数える
       相手に合法手が無く、手番側に合法手があれば tempo_effect = 1
       着手後の空き領域を分解し、候補のマスに 4 近傍で接する領域の偶奇を数える
       寄与を weight で作り、tempo_disc_score と ScoreValue にする
```

## 各 feature の定義

| 項目 | 定義 |
| --- | --- |
| `empty_count_after` | 着手後の空きマス数 |
| `odd_region_count_after` / `even_region_count_after` | 着手後の奇数・偶数の空き領域の数（4 近傍の連結成分。定義は parity evaluator と同じ） |
| `adjacent_odd_region_count` / `adjacent_even_region_count` | 候補のマスに 4 近傍で接する、着手後の奇数・偶数の領域の数（同じ領域は 1 回だけ数える） |
| `last_move_ownership` | `adjacent_odd_region_count - adjacent_even_region_count`。奇数の領域は手番側が最後の手を持つ見込み、偶数の領域は相手の見込みとみなす簡易推定 |
| `disc_difference_after` | 着手後の手番側の石数 - 相手の石数 |
| `opponent_has_move` | 着手後に相手が合法手を持つか |
| `tempo_effect` | 相手に合法手が無く、手番側に合法手がある時は 1、それ以外は 0（即時 pass で手番側がもう一度打つ） |

`last_move_ownership` は領域の最後の手を確定させるものではない。候補に接する領域を見るだけの推定であり、符号と大きさを診断とともに返す。

## score

```text
tempo_disc_score =
    w_last_owner * last_move_ownership
  + w_tempo      * tempo_effect
  + w_disc       * late_weight * (disc_difference_after / 64)
  + w_empty      * (empty_count_after / 64)
```

- 石差と空きマス数は 64 で割って正規化する。
- `late_weight` は呼び出し側が渡す 0 ～ 1 の値である。中盤では 0 に近い値を渡し、石差の寄与を消す。
- score は `ScoreValue`（`Heuristic`・`SideToMove`・`Estimated`、`scale_id` は `tempo_disc.v1`）で表す。

### 初期 weight

| 名前 | 既定値 | 意味 |
| --- | --- | --- |
| `last_owner` | `0.5` | 最後の手の推定 1 つあたりの加点 |
| `tempo` | `1.0` | 即時 pass で手番側がもう一度打つ時の加点 |
| `disc` | `1.0` | late weight を掛けた正規化石差への加点 |
| `empty_count` | `0.0` | 正規化した空きマス数への加点（診断用。既定は 0） |

既定値は初期の reference であり、最終値は #333 の評価で決める。

## 入力と検査（fail closed）

- 盤面が 8x8 でない時は `std::invalid_argument`。
- 手が合法でない時は `std::invalid_argument`。
- `late_weight` が有限でない、または 0 ～ 1 の外の時は `std::invalid_argument`。
- `profile_id` は空でなく英数字と `_ . -` だけ。`profile_version` は 1 以上。全 weight は有限。違反は `std::invalid_argument`。
- `tempo_disc_score` が有限でない時は `std::domain_error`。

## 診断（inspect）

`tempo_disc_diagnostics` は候補 1 手ごとに `AIDiagnostic` の列を返す。キーは次の順である。

- `tempo.empty_count_after`・`odd_region_count_after`・`even_region_count_after`
- `tempo.adjacent_odd_region_count`・`adjacent_even_region_count`・`last_move_ownership`
- `tempo.disc_difference_after`・`opponent_has_move`・`tempo_effect`・`late_weight`
- `tempo.contribution.last_owner`・`tempo`・`disc`・`empty_count`
- `tempo.score`

数値は小数点以下 6 桁の固定書式にする。

## evaluator_core への接続（Issue #179）

`make_tempo_disc_feature(TempoDiscComponent)`（`src/kadoka_othello/evaluator_features.{hpp,cpp}`）が次の 3 成分を [共通基盤](evaluator-core.md) の `IEvalFeature` として返す。

| 識別子 | raw | normalized |
| --- | --- | --- |
| `region_parity` | 奇数の空き領域の数 - 偶数の空き領域の数 | raw / 領域数（領域が無ければ 0） |
| `empty_parity` | 空きマス数が奇数なら +1、偶数なら -1（空き無しは 0） | raw × 終盤の重み（1 - 空き / マス数） |
| `late_disc` | 石数の差（手番側 - 相手） | (raw / マス数) × 終盤の重み |

- 空き領域は 4 近傍の連結成分で数える。既存の `empty_region` は 8x8 専用のため使わず、この adapter の中で盤面サイズに依らず数える（10x10 を検査するため）。
- `region_parity` と `empty_parity` は、手番側が次に打つ前提の値。奇数領域は手番側に有利とみなす。視点を入れ替えても色には依らないので、色反転の検査は「反転盤面の白視点 = 元の黒視点」で行う。`late_disc` は視点を入れ替えると符号が反転する。
- pass による tempo の反転は、position 単位の `pass_pressure`（[mobility 評価](mobility-features.md)）と候補手ごとの内訳で扱う。
- テスト: `kadoka_evaluator_features_tests`（奇数 1 領域・奇数と偶数の混在、初期局面の 6x6・8x8・10x10、終盤の石差、色反転、転置対称）。
- 版は全て 1。parity の詳細（候補手ごとの領域再分解）は [偶数理論](parity-evaluator.md) の評価器が担う。

## テスト

`src/tests/tempo_disc_evaluator_tests.cpp`（CTest 名 `kadoka_tempo_disc_evaluator_tests`）で、合成の局面だけを使って次を検査する。

- 設定の検査：空の id・不正な文字・版 0・有限でない weight が例外になる。
- tempo：相手が即時 pass になる局面で tempo_effect が 1、相手が打てる局面で 0。
- 空きと領域：着手後の空きマス数 59、奇数領域 1 つ、候補に接する同一領域は 1 回だけ数える。
- 石差と late weight：late weight 1 で寄与が石差 3/64、0 で寄与が 0。score が式どおりになる。
- 色反転の対称性：色を入れ替えた局面で手番側を入れ替えると score が同じになる。
- 入力の拒否：不正な late weight、合法でない手、8x8 でない盤面。
- 全合法手の評価と最大の候補の選択、診断のキーの数（15 個）と両端の順序。

## 判断記録

| 判断 | 理由 |
| --- | --- |
| 偶奇の領域は parity evaluator と同じ 4 近傍の定義を使う | 同じ盤面から同じ領域になるように、定義を 1 つに保つため |
| `last_move_ownership` は接する領域だけから推定する | 最後の手の完全な推定は手順の探索が要るため、探索を避ける |
| 即時 pass の tempo は parity とは別の加点にする | parity の classic 項を止める規則を変えず、tempo を独立に診断できるようにするため |
| 石差は late weight を掛けて使う | 中盤で石差を重視しないため。phase の判定は呼び出し側に任せる |
| 空きマス数の weight の既定は 0 | 診断として出すが、最終値は #333 まで効かせないため |

## 未解決事項

- 各 weight と late weight の算出方法（#333・phase の late weight）
- #174 の feature 集約への接続（本リポジトリに #174 の設計書が無いため未接続）
- `last_move_ownership` の推定精度（2 手先の検査を含めるか）
