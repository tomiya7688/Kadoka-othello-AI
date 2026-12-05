# 偶数理論 / parity evaluator（空き領域分解と parity heuristic）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 有段者型AIの終盤の主戦略である「奇数の空きへ自分から入り、偶数の空きは相手から入らせる」という人間向けの理論を、候補手ごとに数える評価器として定める（Issue #329）。exact solve ではなく、soft な feature である。
- 状態: 空き領域の分解（4 近傍の連結成分）、候補ごとの着手前後の領域分解、reply pairability、即時 pass、逆 parity の信頼度、寄与・score・診断、phase による計算の省略は実装済み。初期 weight は仮の値で、最終値は #333 で調整する。
- 最終確認日: 2026-12-05
- 関連文書: [Phase Profile](phase-profile.md)（parity weight を渡す側）、[中盤評価器](midgame-evaluator.md)（寄与・診断・ScoreValue の書式の参考）、[ScoreValue](score-value.md)。
- 範囲: 8x8 盤面で、手番側の合法手ごとに偶数理論の score と診断を純粋関数で出すこと。
- 対象外: 完全な exact solver、深い終盤の minimax、「偶数理論なら必ず正しい」という hard rule、corner の寄与（#328 の positional safety の別寄与）、weight の最終調整（#333）、score semantics の正式化（#384）、strategy asset への保存（#439）。

## 目的と基本フロー

空きマスを「どの空き領域に属するか」で分け、候補手が領域の偶奇をどう変えるかを見る。候補ごとに着手後の盤面で領域を分解し直すので、1 手で領域が複数に割れる場合も扱える。

```text
root position（盤面・手番）
  -> 着手前の空き領域を分解する（4 近傍の連結成分）
  -> 手番側の合法手ごとに
       entry 領域（着手前に候補が属していた領域）の大きさ・偶奇を取る
       board の copy に手を適用し、着手後の領域を分解し直す
       相手の合法手が 0 なら即時 pass（classic 項を止め、pass_effect を立てる）
       相手の合法手を着手後の領域 id へ割り当てる（到達可能・返し・小領域）
       奇数領域のうち相手が入れない割合から parity_confidence を決める
       寄与を weight で作り、parity_score と ScoreValue にする
```

## 空き領域の定義

空きマスを頂点とし、**上下左右の 4 近傍**でつながったものを 1 つの領域とする。斜めだけで接する空きは別の領域になる。

- 領域の `id` は決定的である。行優先の走査で最初に見つけた空きが属する領域から 0 ～ の順に振る。同じ盤面からは必ず同じ id になる。
- 領域は `size`（空きマス数）・`parity`（size の偶奇）・`members`（行優先の空きマス）・`mask`（bit は `row * 8 + col`）・`contains_corner`（隅を含むか）を持つ。
- `contains_corner` は metadata である。「隅を含む領域だから偶奇を優先する」とはしない。隅の寄与は #328 の positional safety が担う。
- 盤面全体の分解は `region::decompose_empty_regions`（`src/kadoka_othello/empty_region.hpp`）にあり、#394 の共通 primitive の候補として扱う。

## 候補手ごとの特徴量

### 着手前（entry 領域）

候補のマスが属していた着手前の領域の `size`・`parity`・隅の有無を取る。`entered_odd` と `entered_even` はこの領域の偶奇で決まる。

### 着手後（領域の再分解）

候補を適用した盤面で領域を分解し直す。取る値は次のとおり。

| 項目 | 意味 |
| --- | --- |
| `region_count_after` | 着手後の空き領域の数 |
| `odd_region_count_after` / `even_region_count_after` | 奇数・偶数の領域の数 |
| `region_sizes_after` | 領域の大きさの昇順の列（size histogram の元） |
| `odd_mask_after` / `even_mask_after` | 奇数・偶数の領域のマスの bit 集合 |
| `even_control` | 着手後の空きマスのうち偶数領域に属する割合（0 ～ 1） |

### 相手の到達可能性と reply pairability

相手の合法手（着手後の盤面）を、着手後の領域 id へ割り当てる。

- `opponent_accessible_region_ids`：相手が 1 手で入れる領域の id（昇順・重複なし）。
- `current_accessible_region_ids`：手番側が着手後の盤面で入れる領域の id（相手の応手を挟まない近似）。
- `accessibility_asymmetry`：手番側の到達可能領域数 - 相手の到達可能領域数（診断用。weight は持たない）。
- `reply_pairability`：相手の合法手のうち、候補のマスと 4 近傍でつながる空き領域（候補が触れた領域）へ返せる手の数。
- `small_region_reply_count`：相手の合法手のうち、大きさ 2 以下の領域へ入る手の数（診断用）。
- `two_square_region_count`：着手後の大きさ 2 の領域の数（診断用）。

full sequence search はしない。相手の応手は 1 手分の到達可能性だけを見る。

## 即時 pass

着手後に相手の合法手が 0 なら `immediate_pass` とする。このとき手番側がもう一度打てるなら `pass_effect = 1`、それ以外は 0 とする。

- pass が起きた時は、交互着手の前提に基づく classic 項（entry・奇数領域数・偶数支配・reply）を 0 にする。通常の parity をそのまま当てはめない。
- pass の効果は `pass_flip` の寄与として別に加点する。

## 逆 parity のリスク

着手後の奇数領域のうち、相手が 1 手で入れない領域の割合を `reverse_parity_risk`（0 ～ 1）とする。奇数領域が無い時は 0 である。

```text
parity_confidence = clamp(1 - reverse_confidence_penalty * reverse_parity_risk, 0, 1)
```

相手が入れない奇数領域が多いほど、偶数理論の前提（奇数へ自分が入り、相手は偶数へ入らされる）が成り立ちにくいとみなし、classic 項の信頼度を下げる。

## score

寄与と score は次の式で作る。

```text
classic_parity_score =
    w_enter_odd   * [entry が奇数]
  - w_enter_even  * [entry が偶数]
  - w_odd_after   * odd_region_count_after
  + w_even_control * even_control
  + w_same_region * reply_pairability            （即時 pass の時は classic 項を全部 0）

parity_score = parity_confidence * classic_parity_score + w_pass_flip * pass_effect
```

- 逆 parity のリスクは、減点の weight ではなく `parity_confidence` に反映する。減点と信頼度の両方で数えると二重になるため、この形にした。
- `effective_parity = parity_confidence * classic_parity_score` は、この式の classic 部分に当たる。
- score は `ScoreValue`（`Heuristic`・`SideToMove`・`Estimated`、`scale_id` は `parity.v1`）で表す。`ScoreSemantic` の正式化は #384 の範囲とする。

### 初期 weight

| 名前 | 既定値 | 意味 |
| --- | --- | --- |
| `enter_odd` | `1.0` | 奇数領域へ入る加点 |
| `enter_even` | `1.0` | 偶数領域へ入る減点（値は正の大きさ） |
| `odd_after` | `0.5` | 着手後の奇数領域 1 つあたりの減点 |
| `even_control` | `1.0` | 偶数支配の割合への加点 |
| `same_region` | `0.5` | 候補で触れた領域へ返せる手 1 つあたりの加点 |
| `pass_flip` | `2.0` | 即時 pass で手番側がもう一度打つ時の加点 |
| `reverse_confidence_penalty` | `1.0` | 逆 parity リスク 1 の時に信頼度を下げる量（0 ～ 1） |

既定値は初期の reference であり、最終値は #333 の評価で決める。

## phase による省略

parity の weight（#327 の `PhaseBlend.parity_weight`）が `min_parity_weight`（既定 0.01）以下の局面では計算しない。`parity_evaluation_enabled` が判定し、呼び出し側は false の時に `evaluate_parity` を呼ばない。中盤では region 分解を hot path に入れない。

## 診断（inspect）

`parity_diagnostics` は候補 1 手ごとに `AIDiagnostic` の列を返す。キーは次の順である。

- `parity.entry.region_id`・`region_size`・`region_parity`・`contains_corner`
- `parity.region_count_after`・`odd_region_count_after`・`even_region_count_after`
- `parity.region_sizes_after`・`odd_mask_after`・`even_mask_after`・`even_control`
- `parity.opponent_accessible_region_ids`・`current_accessible_region_ids`・`accessibility_asymmetry`
- `parity.reply_pairability`・`small_region_reply_count`・`two_square_region_count`
- `parity.immediate_pass`・`pass_effect`
- `parity.reverse_parity_risk`・`parity_confidence`
- `parity.contribution.enter_odd`・`enter_even`・`odd_after`・`even_control`・`same_region`・`pass_flip`
- `parity.classic_parity_score`・`parity.score`

数値は小数点以下 6 桁の固定書式、id の列はカンマ区切り、mask は 16 桁の 16 進数にする。

## 入力と検査（fail closed）

- 盤面が 8x8 でない、または不正な Cell の値がある時は `std::invalid_argument`。
- 手が合法でない時は `std::invalid_argument`。
- `profile_id` は空でなく英数字と `_ . -` だけ。`profile_version` は 1 以上。`min_parity_weight` は 0 ～ 1。`reverse_confidence_penalty` は 0 ～ 1。全 weight は有限。違反は `std::invalid_argument`。
- `parity_score` が有限でない時は `std::domain_error`。

## テスト

`src/tests/parity_evaluator_tests.cpp`（CTest 名 `kadoka_parity_evaluator_tests`）で次を検査する。

- 分解：単一の領域（全マス空き）、斜めだけで接する空きは別領域、着手で 1 つの領域が 2 つに割れる（元の size - 1 ではなく割れた後の 3 領域を見る）、id と members の決定性
- 領域数：1 ～ 4 個の空き領域
- parity：奇数領域への進入の選好（奇数 entry の候補が偶数 entry の候補より高い）、着手後に全て偶数になる時の偶数支配 1.0、2 マスの pair（偶数の 2 マス領域）、score が式どおりになること
- pass：相手の即時 pass で classic 項が 0 になり、pass 効果だけが score になること。相手が返せる時は pass が立たないこと
- 逆 parity：相手が入れない奇数領域がある時、reverse_parity_risk と parity_confidence が期待どおりになること
- reply pairability：候補で触れた領域への返しを数えること
- phase 省略：parity weight が 0 と 0.005 の時は計算しない、0.5 と 1.0 の時は計算する
- 入力の拒否：不正な設定、不正な盤面、合法でない手
- 診断：キーの数（29 個）と順序の両端
- 不変条件：played positions の全候補で、空きマスの総数・有限性・信頼度と偶数支配の範囲、色反転の対称性（黒番の評価と、色を入れ替えた白番の評価が同じ）

## 判断記録

| 判断 | 理由 |
| --- | --- |
| 領域は 4 近傍で分ける（斜めは別） | 本 Issue の定義。石の着手で実際に分断されるのは辺でつながる空きのため |
| 候補ごとに着手後の領域を分解し直す | 1 手で複数の領域に割れるため、元の size - 1 では判断できない |
| 即時 pass の時は classic 項を 0 にする | 交互着手の前提が崩れるため、通常の parity を当てはめない |
| 逆 parity のリスクは減点ではなく信頼度として扱う | 減点と信頼度の両方で数えると二重になるため |
| 相手の応手は 1 手分の到達可能性だけ見る | full sequence search を避け、hot path の計算量を抑えるため |
| `contains_corner` は metadata のみ | 「隅の領域だから偶奇を優先する」を避け、隅の寄与を #328 に分けるため |
| 偶数理論の score は Heuristic・Estimated にする | 厳密な値ではなく、score semantics の正式化（#384）を待つため |

## 未解決事項

- 各 weight と `min_parity_weight` の最終値（#333）
- `region` の分解を #394 の共通 primitive へ移すか（現在は `src/kadoka_othello/empty_region.hpp` に置く）
- score semantics の正式な分類（#384）
- 隅の寄与との結合（#328 の positional safety との合算の仕方）
- 手番側の到達可能性の近似（相手の応手を挟まない）の精度。必要なら 2 手先の検査を別 Issue で扱う
- 空き領域の分解と parity score の、中盤の計算時間の実測（phase の省略閾値の妥当性）
