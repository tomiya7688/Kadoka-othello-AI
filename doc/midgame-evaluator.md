# 中盤評価器（解放度中心の midgame evaluator）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 有段者型AIの中盤（MIDGAME）の主評価器を定める。中心は解放度（openness）で、解放度を第一判断、mobility・潜在 mobility・frontier・位置の安全性を補助判断にする（Issue #328）。
- 状態: 候補手ごとの raw feature、weight 付きの寄与、mid_score、診断項目を純粋関数として実装済み。前線（frontier）の前後差・正規化、新規露出（exposure）、大量返し × 露出の交互作用（flip cost）を追加した（Issue #176）。新しい値の既定 weight は 0 で、観測のみ。深い探索は使わない（相手の応手は 1 手分だけ見る）。IAIEngine への接続と、#394 の stable primitive・#403 の最適化版は本リポジトリに無いため未接続。
- 最終確認日: 2026-12-24（Issue #104 で候補の差分（rank_midgame_candidates）と phase weight の掛け方（phase_weighted_midgame_score）を追加）
- 関連文書: [中盤 ablation と採否の判定](midgame-ablation.md)（Issue #105）、[Phase Profile](phase-profile.md)（中盤 weight を渡す側）、[ScoreValue](score-value.md)（score の意味と視点）、[定石 adapter](opening-book-adapter.md)（外れた後に midgame へ渡す側）、[Canonical Core API](core-api.md)。
- 範囲: 8x8 盤面で、手番のプレイヤーの全合法手を評価し、候補ごとの raw feature・寄与・mid_score を返すこと。
- 対象外: 探索（minimax・alpha-beta）、終盤の石数評価、偶数理論の評価（#329）、終盤（#330）、bitboard 等の最適化（#403 の後）、strategy asset への保存（#439）、IAIEngine としての接続。

## 目的と基本フロー

中盤の手は「石を多く取る」ではなく「相手に打てる場所を増やさず、自分の石を内側に保つ」ことで選ぶ。解放度の小さい手（内側の空きに接する手）を第一に選び、補助 feature で同点を崩す。

```text
board + side_to_move（候補手は受け取らない）
  -> rules::legal_moves で合法手を派生する
  -> 候補ごとに board の copy へ手を適用する
  -> raw feature を作る（解放度・相手の合法手数・潜在 mobility・frontier・隅・X/C・安定石・石数）
  -> enable_reply_openness なら相手の各合法手の後の解放度の最小値を 1 手分だけ求める
  -> 各 feature に weight を掛けて寄与にする
  -> 寄与の合計を mid_score とし、ScoreValue（Heuristic・SideToMove）にする
```

## 解放度の定義

解放度の定義は 2 つあり、名前を分けて管理する。混ぜて使わない。

| 名前 | 定義 | 使い道 |
| --- | --- | --- |
| `openness_unique_post`（標準） | 返った石に 8 近傍で接する、着手後も空いているマスの unique 数 | 標準の評価に使う。小さいほど良い |
| `openness_sum_pre`（互換） | 着手前の盤面で、各返却石の周囲の空きを個別に数えた和 | 資料との比較用。`enable_sum_pre_metric` が true の時だけ計算し、判断には使わない |

- `openness_normalized`（標準の正規化値）は `openness_unique_post / 板面積`（一辺の 2 乗）。6x6・8x8・10x10 で同じ尺度になる。診断項目 `midgame.raw.openness_normalized` に出す。既定では判断に使わず、重みは raw の `openness_unique_post` に掛ける。
- 同じ空きが複数の返却石に接しても、標準は 1 回だけ数える。互換は重複を数えるため、標準以上になる（`openness_unique_post <= openness_sum_pre`）。
- 着手したマスは、標準では着手後に埋まっているので数えない。互換では着手前は空きなので、返却石の周囲にあれば数える（互換の定義どおり）。
- 中割り（`is_zero_openness`）は標準の解放度が 0 の手とする。`flipped_count` は返した石の数で、大量返しを加点しないために weight を 0 にした石数（`disc_gain`）と分けて持つ。

## 特徴量と寄与

| feature | 定義 | 寄与（weight の既定値） | 向き |
| --- | --- | --- | --- |
| `openness_unique_post` | 上の標準解放度 | `-1.0` / マス | 小さいほど良い |
| `opp_mobility` | 着手後の相手の合法手数 | `-1.0` / 手 | 小さいほど良い |
| `pass_pressure` | 相手の合法手が 0 の時だけ 1 | `+6.0` | 大きいほど良い |
| `opp_best_openness` | 相手の各合法手の後の解放度の最小値（1 応答） | `+0.5` / マス | 大きいほど良い |
| `potential_delta` | 自分の潜在 mobility - 相手の潜在 mobility | `+0.5` / 単位 | 大きいほど良い |
| `frontier_delta` | 自分の frontier 石の増加数（着手後 - 着手前） | `-0.7` / 石 | 増えるほど悪い |
| `corner_gain` | 今回の手で隅を取った数 | `+8.0` | 大きいほど良い |
| `corner_concession` | 着手前は相手が打てず、着手後に相手が打てるようになった隅の数 | `-10.0` / 隅 | 小さいほど良い |
| `unsafe_x` | 隣接隅が空の自分の X 石の数 | `-6.0` / 石 | 小さいほど良い（soft） |
| `unsafe_c` | 隣接隅が空の自分の C 石の数 | `-3.0` / 石 | 小さいほど良い（soft） |
| `safe_edge` | 自分の辺の石のうち、隅と C・X を除いたもの | `+0.3` / 石 | 大きいほど良い |
| `stable_delta` | 自分の隅の石の増加数（隅は反転しないため確実に安定） | `+0.5` / 石 | 大きいほど良い |
| `forced_pressure` | 相手の合法手がちょうど 1 手か | `+1.0` | 真の時に良い |
| `is_zero_openness` | 標準解放度が 0（中割り） | `+1.0` | 真の時に良い |
| `frontier_normalized_difference` | 正規化した前線差（自分 - 相手） | `0.0`（観測のみ。#441 系で決める） | 増えるほど悪い |
| `exposure_normalized` | 新規露出 / 板面積 | `0.0`（観測のみ） | 増えるほど悪い |
| `flip_cost` | 返し数 × 新規露出 / 板面積 | `0.0`（観測のみ） | 増えるほど悪い |
| `flipped_count` | 返した石の数（`disc_gain`） | `0.0` | 中盤では加点しない |
| 石差 | 着手後の自分の石数 - 相手の石数（`disc_difference`） | `0.0` | 中盤では加点しない |

- 符号は手番側から見て大きいほど良いように揃える（寄与の符号は表のとおり）。
- weight はすべて `MidgameWeights` の明示フィールドで、魔法の数で隠さない。既定値は初期値であり、最終値は評価による調整で決める（未解決事項を参照）。
- `pass_pressure` は `opp_mobility` とは別の寄与にする。相手の合法手 0 は即時の pass 圧力、1 は強制圧力として補助的に扱う。

### 1 応答分析（opp_best_openness）

- 候補手の後の相手の各合法手 r について、r の後の標準解放度（相手の手として数える）を求め、その最小値を `opp_best_openness` とする。
- 相手は小さい解放度を選びたいと見て、この値が大きい候補を好む。full minimax ではなく、1 応答の feature である。
- 相手に合法手が無い時は空にし、寄与は 0 にする（pass は `pass_pressure` が扱う）。
- `enable_reply_openness` が false なら計算しない。計算 budget が厳しい時に無効化できる。

### 潜在 mobility

- 自分の潜在 mobility（`own_potential_mobility`）: 着手後、相手の石に 8 近傍で接する空きマスの unique 数。
- 相手の潜在 mobility（`opp_potential_mobility`）: 着手後、自分の石に 8 近傍で接する空きマスの unique 数。
- `potential_delta` は前者から後者を引いた値とする。

### frontier

- frontier 石は、8 近傍に空きを 1 つ以上持つ石とする。
- `frontier_delta` は、自分の frontier 石の数が着手後に着手前より増えた分とする。増えすぎる手を抑える。

### 前線（frontier）の前後差と正規化

- 前線の石の数は、着手前と着手後の両方を持つ（`own_frontier_before`・`opp_frontier_before`）。自分の増加は `frontier_delta`、相手の増加は `opp_frontier_delta` とする。
- `frontier_ratio` は、自分の石のうち前線の石の割合（自分の石が無い時は 0）。
- `frontier_normalized_difference` は `(自分の前線 - 相手の前線) / (両者の合計)` とし、両者が 0 の時は 0 とする。値は -1 から 1 の間に入り、盤面の大きさに依らない。
- `frontier_delta_normalized` は `frontier_delta / 板面積` とする。板面積は一辺の 2 乗（`board_area`）。

### 新規露出（exposure）と大量返し（flip cost）

- `exposed_new` は、着手後に自分の前線の石で、着手前は自分の前線でなかった石の数とする。返した石（相手の石だったもの）と、置いた石を含む。
- `exposure_normalized` は `exposed_new / 板面積`。
- `flip_cost` は `返した石の数 × exposed_new / 板面積` とする。大量返しが新たな露出を生む時だけ大きくなる交互作用の値である。
- 不変条件: `frontier_delta <= exposed_new`（露出は gross の数で、失った前線を引くと純増になるため）。
- 石数の加点とは別にする。石数は `disc_gain` の weight を 0 のまま保ち、大量返しは `flip_cost` の減点として扱う。

### 隅と X / C

- 隅は (0,0)・(0,7)・(7,0)・(7,7) とする。
- X 石は隅の斜め隣（例: (1,1)）、C 石は隅の辺の隣（例: (0,1)・(1,0)）とする。
- X / C の危険は、対応する隅が空の時だけ数える。隅が既に自分の石なら、X / C を一律に減点しない。
- `corner_concession` は、相手が隅へ打てる合法手の数が着手後に着手前より増えた分とする。隅を渡す手は強く減点する。
- 位置の危険は soft にする。禁止（hard ban）にせず、weight で減点する。

### 安定石

- 本リポジトリに #394 の proven stable primitive が無いため、確実に安定な石として隅の石だけを数える。
- 辺や内側の石を推測で安定石にしない（false positive を避けるため）。
- 隅の石は必ず安定なので、`stable_delta` は `corner_gain` と重なる。重複加点を避けるため weight を小さくしている。

### 石数

- 中盤では石数で選ばない。`disc_gain` と `disc_difference` の weight は 0 にする。
- 「たくさん取れる手を選ぶ」評価に戻らないことを、テストで固定する。

## 入力と検査（fail closed）

| 対象 | 検査 | 失敗時 |
| --- | --- | --- |
| 盤面 | 8x8 であること、全マスが有効な Cell であること | `std::invalid_argument` |
| 候補手 | `rules::flips_for_move` で合法であること | `std::invalid_argument` |
| 設定 | profile_id が空でなく英数字と `_ . -` だけであること、版が 1 以上であること、全 weight が有限であること | `std::invalid_argument` |
| mid_score | 有限であること | `std::domain_error` |

- 不正な入力は score の対象にせず例外にする。NaN や Inf の score を返さない。
- 候補手は呼び出し側から受け取らず、盤面と手番から派生する。

## 診断（inspect）

候補ごとに次の値を出す。`midgame_diagnostic_fields` が名前付きの数値の列にする。

- raw feature: `midgame.raw.*`（`flipped_count`・`openness_unique_post`・`openness_normalized`・`is_zero_openness`・`opp_mobility`・`potential_delta`・`frontier_delta`・`corner_gain`・`opponent_corner_count`・`corner_concession`・`unsafe_x`・`unsafe_c`・`safe_edge`・`stable_delta`・`forced_pressure`・`disc_difference`。有効な時だけ `openness_sum_pre`・`opp_best_openness`）
- raw feature の追加: `midgame.raw.own_frontier`・`opp_frontier`・`own_frontier_before`・`opp_frontier_before`・`opp_frontier_delta`・`frontier_ratio`・`frontier_normalized_difference`・`frontier_delta_normalized`・`exposed_new`・`exposure_normalized`・`flip_cost`・`board_area`
- 寄与: `midgame.contribution.*`（19 項目。Issue #176 で `frontier_normalized`・`exposure`・`flip_cost` を追加）
- #174 の診断接続: `dan_diagnostics` は `midgame_diagnostic_fields` をそのまま取り込むため、追加した項目も候補の診断に出る
- 合計: `midgame.mid_score`

## 再現性と最適化

- reference 実装（この文書と `src/kadoka_othello/midgame_evaluator.cpp`）を正とする（#403 の方針）。
- 将来 bitboard や incremental 化する場合は、同一の局面集合で raw feature が完全一致することを要求する。
- 評価は同じ入力に対して同じ結果を返す（乱数・時刻・探索状態に依存しない）。

## テスト

`src/tests/midgame_evaluator_tests.cpp`（CTest 名 `kadoka_midgame_evaluator_tests`）で次を検査する。

- 標準の解放度（unique）と互換（sum_pre）が、同じ着手で別の値になること（手で数えた値 9 と 14）
- 中割り（解放度 0）と、相手の合法手 0 による pass 圧力（全マス埋まった局面）
- 解放度だけを評価に使う時、解放度の低い手の方が高く評価されること
- 相手の合法手数（0 と多数）と、強制圧力のフラグ
- X 打ちは、隣接隅が空の時だけ減点されること
- 隅を既に取っている時、同じ X 打ちを一律に減点しないこと
- C 打ちは、隣接隅が空の時だけ減点されること
- 隅を取る手の加点と、安定石の数
- 隅の譲渡（相手が隅へ打てるようになる手）の検出と減点
- 大量返しの手が、解放度の低い中割りより高く評価されないこと
- 全合法手の評価（順序・score の意味・視点・確からしさ）と、合法手が無い局面の空の結果
- 不正な入力（非合法手・6x6 の盤面・NaN の weight・空の profile_id）の拒否
- 診断項目の出力と mid_score の一致
- 前線が 0 になる局面（全マス埋まる手）で、frontier 系の値と正規化が 0 になること
- 前後の前線差と delta の一致、`frontier_delta <= exposed_new`、正規化の式（板面積で割る）の一致
- 転置と色の反転で、前線・露出・交互作用の raw feature が一致すること（同程度の mobility の局面を含む）
- 露出と大量返しの weight は既定で 0 で mid_score を変えず、weight を与えた時だけ寄与の分だけ変わること
- 板面積による正規化が一辺 6・8・10 で同じ比になること（評価本体は 8x8 専用のため、正規化の式だけを 3 つの一辺で確かめる）
- 決定的に進めた対局の各局面での不変条件:
  - 寄与の合計と mid_score の一致、有限であること
  - 相手の合法手数と独立に数えた値の一致
  - 強制圧力と pass 圧力のフラグの一致
  - `openness_unique_post <= openness_sum_pre`
  - 1 応答分析が、相手の各合法手の後の解放度の最小値と一致すること（1 手分だけの応答）
  - 色の反転に対する対称性（盤面の色と手番を入れ替えると mid_score が一致する）

### 固定 fixture と metamorphic test（Issue #180）

`src/tests/evaluator_feature_fixture_tests.cpp`（CTest 名 `kadoka_evaluator_feature_fixture_tests`）で、feature の意味が最適化・refactor で壊れていないかを検査する。

| fixture | 分類 | 固定する値 |
| --- | --- | --- |
| `standard_opening` | mobility / frontier | 標準の開始局面の 4 手。解放度 4・相手の合法手 3・`mid_score` -10.9 |
| `x_square_corner_empty` | X/C / forced pressure | X 打ち（1,1）で `unsafe_x` 1・相手の合法手 1（強制圧力） |
| `c_square_corner_empty` | X/C / edge | C 打ち（0,1）で `unsafe_c` 1・相手の合法手 0 |
| `x_square_opponent_passes` | forced pass | 相手の合法手 0 で pass 圧力の寄与 6.0 |
| `corner_grab` | corner access / stable | 隅取りで `corner_gain` 1・`stable_delta` 1 |
| `potential_mobility_line` | potential mobility / frontier | 黒 1 手（3,5）で白 2 石を返し、白 0 石。`opp_potential_mobility` 14・`potential_delta` -14・`frontier_delta` 3 |
| `late_disc_difference_multiflip` | late disc difference / interaction | 黒 1 手（3,7）で白 4 石を返す。石差 5（6 - 1）・`disc_gain` 4・`exposed_new` 5・`flip_cost` 4×5/64 |

region parity は、中盤評価器ではなく空き領域分解（`empty_region.hpp`）の fixture として検査する。3 マスの空き（奇数）と 2 マスの空き（偶数）を離して置き、領域数・偶奇・大きさ `{2, 3}`・所属を手で数えた値と比べる。

- 対称性（metamorphic）: D4 の 8 通りの変換で盤面と候補手を同時に写すと、raw feature と `mid_score` が一致する。
- 色の反転: 盤面の色と手番を同時に入れ替えると、同じ位置の候補の値が一致する。評価は手番側から見た値なので、符号は反転しない（同値になる）。
- 成分の分離: 1 つの weight を 0 にすると、対象の寄与だけが消え、`mid_score` は元の値から対象の寄与を引いた値になる。他の寄与と raw feature は変わらない。
- 寄与の合計: `contributions.total()` が `mid_score` と一致する。同じ入力を繰り返すと結果が完全に一致する。
- 境界: 相手の合法手 0・1・2 以上で pass 圧力と強制圧力のフラグが切り替わる。手番に合法手が無い盤面は空の結果を返す。
- 相互作用: `flip_cost` は返し数 × 新規露出 / 板面積で求め、正規化した frontier 差は `(自分 - 相手) / (合計)` で求める。どちらも手で求めた値と一致する。
- 位相の境界（`phase_boundary_blend`）: 既定の phase profile で、空きマス 4 ～ 60 の全てについて weight の合計が 1、各 weight が 0 ～ 1 の範囲にあることを確かめる。隣り合う空きマスの間の変化は smoothstep の最大傾き（1.5 / 区間幅 4 = 0.375）以下にする（連続性）。境界の両側（18/17・15/14・10/9・7/6）の weight と代表 phase は、手で求めた値と一致する。中盤評価の raw feature は phase に依らない。phase は weight の係数として外から掛ける。
- 対局の corpus: 標準の開始局面から、各手で最初の合法手を打った最大 40 手の各局面で、上の不変条件を確かめる。
- 盤面サイズ: 中盤評価は 8x8 だけを扱う。6x6 と 10x10 は `std::invalid_argument` で拒否する（fail closed）。6x6・10x10 の fixture は、この評価器に対象外のため置いていない。

## 候補の差分と phase weight（Issue #104）

既に計算した候補ごとの寄与から、順位付けと差分を求める。盤面の再計算や探索はしない（差分の計算は寄与の差だけ）。

| 関数 | 役割 |
| --- | --- |
| `rank_midgame_candidates` | mid_score の降順に並べ、最善手との差分（`delta_from_best`・feature ごとの `contribution_delta_from_best`）を付ける |
| `contribution_difference` | 2 つの寄与の feature ごとの差（lhs - rhs） |
| `phase_weighted_midgame_score` | mid_score に `PhaseBlend::midgame_weight` を掛ける（phase の重み付きの中盤スコア） |

- 順位の先頭は `select_best_midgame_candidate` と一致する。同点は元の合法手の順序（添字の昇順）で並ぶ。
- `delta_from_best` は 0 以下で、寄与の差の合計と一致する。
- phase の weight は同じ局面の全候補に同じ係数で掛かるため、候補の順位を変えない。phase は他の局面・他の評価器と比べる尺度を決めるために使う。
- `phase_weighted_midgame_score` は `PhaseBlend` の各 weight が 0 ～ 1 の有限値であることを検査する（範囲外は `std::invalid_argument`）。mid_score が有限でない時は `std::domain_error`。
- 盤面の増分更新（bitboard・incremental 化）は #403 の方針に従い未実施。今回の差分は寄与の差で、raw feature の完全一致の検査は既存のテストで行う。

テスト（`kadoka_midgame_evaluator_tests`）: `candidate_ranking_and_deltas`（開始局面と数手後の局面で、先頭が最善手と一致し、差分の合計が一致すること）、`ranking_ties_keep_move_order`（同点の順序）、`phase_weight_scales_without_reordering`（weight による尺度の変化と順位の不変、不正値の拒否）。

## 判断記録

| 判断 | 理由 |
| --- | --- |
| 解放度は unique 数を標準にし、sum は別名で管理する | 同じ空きを重複して数えると、接する石の多い手が不当に不利になるため。定義差の事故を防ぐため名前も分ける |
| 相手の応答は 1 手分だけ見る | 深い探索を禁止するため。解放度の応答評価は 1 手で足りる |
| 石数の weight は 0 にする | 中盤で「たくさん取る AI」に戻らないため。大量返しは解放度で罰する |
| 安定石は隅の石だけを数える | #394 の primitive が無く、推測の安定石は false positive になるため |
| X / C は soft にする | 隅の状態によっては危険でない場合があるため。隅が自分の石なら危険としない |
| 寄与と raw feature を分ける | weight の調整と診断を、feature の定義と独立に行えるようにするため |
| 候補手は盤面と手番から派生する | 呼び出し側の候補が不正でも、評価の対象を合法手に限るため |
| 前線・露出・交互作用の weight は既定 0 にする | 既存の mid_score の値を変えず、weight の最終値は #441 系の評価で決めるため。値は診断で観測できる |
| 大量返しは石数の加点ではなく、新規露出との積（flip cost）の減点として扱う | 序中盤で「多く返す手」を正の報酬にしないため。危険なのは露出を伴う大量返しだけとする |
| 正規化は板面積（一辺の 2 乗）で割る | 盤面の大きさが変わっても、同じ意味の値を同じ尺度で比べられるようにするため |

## 未解決事項

- weight の最終値（#441 系の評価で決める）。既定値は初期値である
- 6x6・10x10 の盤面の評価。本評価器は 8x8 の契約なので、対応するなら契約の拡張（別 Issue）として決める。現状は拒否の検査だけ持つ
- IAIEngine への接続と、Phase Profile の blend への掛け方（#328 の接続は後続で決める）
- #394 の proven stable primitive への置き換え（本リポジトリに無い。来た時に `stable_delta` の定義を差し替える）
- #384 の score semantics の詳細（本リポジトリでは ScoreValue の既存の定義を使う）
- 偶数理論の評価（#329）と終盤の評価（#330）との境界の調整
- 1 応答分析の計算 budget の実測値
- 前線・露出・交互作用の weight の最終値（#441 系）。既定は 0 で観測のみ
- 評価本体の 8x8 以外の盤面対応（#176 では正規化の式だけを 3 つの一辺で検査した）
- bitboard・incremental の最適化（#403 の方針で後日、raw feature の完全一致を要求する）。候補の差分は既存の寄与の差で、盤面の増分更新は未実施
