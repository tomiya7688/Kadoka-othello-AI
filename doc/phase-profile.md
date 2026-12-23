# Phase Profile（局面 phase と評価 weight の blend）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 有段者型AIの「序盤は定石 / 中盤は解放度 / 終盤は偶数理論 / 最後は石数」の切り替えを、再現できる phase profile として定める（Issue #327）。
- 状態: phase の判定（root position から一意に決める）、連続 blend、定石 book-off の扱い、閾値の検査、設定の canonical 文字列と fingerprint、診断（`phase.*`）は実装済み。中盤の評価器（#328）は [中盤評価器](midgame-evaluator.md) として純粋関数で実装済み。偶数理論の評価器（#329）は [偶数理論 / parity evaluator](parity-evaluator.md) として純粋関数で実装済み。終盤の評価器（#330）と strategy asset（#439）は本リポジトリに無いため、注入の形に留めている。
- 最終確認日: 2026-12-05
- 関連文書: [定石 adapter（general opening book）](opening-book-adapter.md)（定石の状態を渡す側）、[Position Identity](position-identity.md)、[Canonical Core API](core-api.md)。
- 範囲: 8x8 盤面で、root position の手数・空きマス数・定石の状態から、phase と評価 weight の blend を決めること。
- 対象外: 候補手ごとの phase、学習済みの phase 分類器、exact 終盤解決のトリガー、6x6・10x10 の profile、各評価器の中身（#328・#329・#330）、strategy asset への保存（#439）。

## 目的と基本フロー

phase は root position だけから決め、全候補を同じ weight で比べる。候補手ごとに phase を変えると、同じ局面の中で候補の比べ方が変わるため、この設計はそれを避ける。

```text
root position（盤面・手番・定石の状態）
  -> 手数と空きマス数を数える（ply + empty_count = 60）
  -> 定石の状態を決める（disabled・hit・miss・already_off）
  -> OPENING か、評価 weight の blend（midgame・parity・late）を決める
  -> phase.* の診断を付ける（inspect）
```

## 論理 phase と定石の状態

| 論理 phase | 入る条件 | 評価 |
| --- | --- | --- |
| OPENING | 定石が hit し、手数が `opening_max_ply` 以下 | 定石の経路を使う。評価 weight は opening の 1.0 だけ |
| MIDGAME | 定石を外れた後、または終盤の ramp の外 | 解放度中心の評価（#328 へ注入） |
| PARITY | 空きマス数が `parity_start_empties` 以下の ramp の中 | 偶数理論（#329 へ注入） |
| LATE | 空きマス数が `late_start_empties` 以下の ramp の中 | 石数・確定石（#330 へ注入） |

定石の状態（`BookState`）は次の順に決める。

| 状態 | 条件（上から順に判定） | 意味 |
| --- | --- | --- |
| Disabled | `book_enabled` が false | この profile は定石を使わない |
| AlreadyOff | `already_book_off` が true で、`book_reentry` が false | この対局で既に定石を外れた（sticky） |
| Hit | 定石の表に hit した | 定石の手を使える |
| Miss | 定石の表に無い | 最初の miss は book-off になり、midgame へ渡す |

OPENING は「状態が Hit で、手数が `opening_max_ply` 以下」の時だけになる。手数が上限を超えた Hit は OPENING にせず、理由 `opening_ply_exceeded` の MIDGAME にする。

## 評価 weight の blend

`PhaseBlend` は opening・midgame・parity・late の4つの weight を持つ。合計は 1.0 になる。

OPENING の時は、次の値にする。

- opening = 1.0、midgame・parity・late = 0.0

OPENING ではない時は、次の式で決める。空きマス数を `e` とする。

```text
late   = ramp(e, late_start,   late_full)
parity = ramp(e, parity_start, parity_full)

late_weight     = late
parity_weight   = (1 - late) * parity
midgame_weight  = (1 - late) * (1 - parity)
opening_weight  = 0
```

- `ramp` は `e` が start 以上なら 0、full 以下なら 1 になる。間は次の補間曲線で決める。
  - `linear`: 直線の補間
  - `smoothstep`: `3x^2 - 2x^3`。両端の傾きが 0 になる（標準）
- 分け方は「late が先に残りを取り、parity が残りの一部を取る」という順になる（stick-breaking）。合計は代数的に 1.0 になる。
- parity と late が同時に 0 より大きい区間では、late が優先される。標準では空きマス 7 ～ 9 がこの区間で、parity の ramp は 1.0 になっている。

代表の phase（`primary`）は blend の最大の weight で決める。同点は LATE、PARITY、MIDGAME の順に優先する。

## 閾値と profile

`PhaseProfileConfig` は次の項目を持つ。

| 項目 | 標準値（dan_like_standard） | 意味 |
| --- | --- | --- |
| `profile_id` | `dan_like_standard` | profile の識別子（英数字と `_ . -`） |
| `profile_version` | 1 | profile の版 |
| `opening_max_ply` | 12 | この手数（0 始まり）以下の定石 hit を OPENING にする |
| `book_reentry` | false | true なら、一度外れた対局でも定石に戻った局面を OPENING にできる（研究 profile） |
| `parity_start_empties` | 18 | parity の ramp の開始 |
| `parity_full_empties` | 14 | parity の weight が 1.0 になる空きマス数 |
| `late_start_empties` | 10 | late の ramp の開始 |
| `late_full_empties` | 6 | late の weight が 1.0 になる空きマス数 |
| `transition_curve` / `transition_curve_version` | smoothstep / 1 | 補間曲線と、その版 |
| `thresholds_version` | 1 | 閾値の版。診断 `phase.thresholds_version` に `thresholds.v1` と出す |

標準値は、#327 の本文の初期 baseline（parity は 18 前後から 14 ～ 16 以下、late は 10 から 6 ～ 8）に合わせた。`opening_max_ply` の 12 は本リポジトリに値が無かったため、この設計で初期値として決めた。どちらも最終値は #333 / #441 の評価で決める。

### 検査（fail closed）

`validate_phase_profile` は次を検査し、外れた設定は `std::invalid_argument` で拒否する。

- `profile_id` が空でなく、英数字と `_ . -` だけからなる
- 各版（profile・曲線・閾値）が 1 以上
- `opening_max_ply` と各閾値が 0 ～ 60
- `parity_full_empties < parity_start_empties`、`late_full_empties < late_start_empties`

`detect_phase` は入力の `ply + empty_count` が 60 と一致しない時も拒否する。

### 同梱 profile の追加

`builtin_phase_profiles()` が同梱の一覧を返す。現在は `dan_like_standard` の1つだけである。将来の `dan_like_low` や `dan_like_high` は、この一覧に行を足して作る。判定のコードは複製しない。

## 入力の作り方

`phase_input_from_board` は 8x8 の盤面から入力を作る。

- 空きマス数は、盤面の空きマスの数（`Board::count(Cell::Empty)`）
- 手数は、石数から `kInitialDiscCount`（4）を引いた値

手番は入力に含めない。phase は手番に依らず、石数と定石の状態だけで決める。

## 再現性

`detect_phase` は RNG を使わず、同じ入力・同じ設定には同じ結果を返す。設定の内容は canonical 文字列にして `phase_profile_fingerprint` で fingerprint にする（`fnv1a64:<16桁>`）。

- `canonical_phase_profile` は `kadoka.phase_profile.v1|項目=値|...` の固定の並びで作る。
- `parse_phase_profile` は、この文字列を設定に戻す。項目の欠け・順序違い・余分な項目・未知の曲線・符号付きの数は拒否する。
- 設定を strategy asset（#439）へ保存する時は、この fingerprint を対象にする（#439 は本リポジトリに無い）。

## 診断（inspect）

`phase_diagnostics` は判定の結果を次の診断に変換する。blend の値は小数点以下 6 桁の固定書式にする。

| key | 値の例 | 意味 |
| --- | --- | --- |
| `phase.primary` | `OPENING`・`MIDGAME`・`PARITY`・`LATE` | 代表の phase |
| `phase.blend.opening` / `.midgame` / `.parity` / `.late` | `0.250000` | 評価 weight |
| `phase.ply` | `12` | 手数 |
| `phase.empty_count` | `48` | 空きマス数 |
| `phase.book_state` | `hit`・`miss`・`already_off`・`disabled` | 定石の状態 |
| `phase.thresholds_version` | `thresholds.v1` | 閾値の版 |
| `phase.reason` | `book_hit_in_opening_range`・`book_miss`・`parity_ramp`・`late_ramp` など | phase を決めた理由 |

`phase.reason` は次のどれかになる。

- `book_hit_in_opening_range`・`book_reentry_in_opening_range`：OPENING の理由
- `book_disabled`・`book_already_off`・`book_miss`・`opening_ply_exceeded`：中盤になった定石側の理由
- `parity_ramp`・`late_ramp`：終盤の ramp による理由

## 注入の範囲

本 Issue の時点では #328・#329・#330 の評価器が無かった。#328 と #329 は後に実装済み（[中盤評価器](midgame-evaluator.md)・[偶数理論](parity-evaluator.md)）。このため、本 Issue では次の範囲に限る。

- phase の判定と blend の値、診断、設定の検査と再現性まで
- 評価器は、blend の weight を掛けて合計する呼び出し側へ渡す形にする（weight の掛け方は各評価器の Issue で決める）
- `OpeningBookAI`（#326）の動作は変えない。定石の状態は呼び出し側が `PhaseInput` に入れる

## テスト

`src/tests/phase_profile_tests.cpp`（CTest 名 `kadoka_phase_profile_tests`）で次を検査する。

- `opening_max_ply` の -1 ・ 0 ・ +1 の境界（OPENING になるか）
- 定石の hit・miss・disabled・already_off、re-entry の profile
- parity の ramp の start と full の境界、単調性
- late の ramp の start と full の境界、単調性
- parity と late が重なる区間（8 空き）で合計 1.0 を保つこと
- 1 空き（最後の 1 手）と 60 空き（開始局面）
- 全ての手数・定石の状態・補間曲線で、blend が有限・0 以上 1 以下・合計 1.0 になること
- 同じ入力を繰り返した時に同じ結果になること
- 補間曲線（linear と smoothstep）の中間の値が違うこと
- 閾値の順序違い・範囲外・空の識別子・矛盾する入力の拒否
- 盤面からの入力（8x8 以外は拒否）
- 設定の canonical 文字列の round-trip、fingerprint が内容で変わること、壊れた文字列の拒否
- 同梱 profile の検索、診断の全キーと順序
- 中盤から終盤への境界の連続性（`kadoka_evaluator_feature_fixture_tests` の `phase_boundary_blend`）: 空きマス 4 ～ 60 の全てで weight の合計が 1、隣り合う空きマスの変化が smoothstep の最大傾き以下、境界の両側（18/17・15/14・10/9・7/6）の値と代表 phase が手で求めた値と一致すること

## 判断記録

| 判断 | 理由 |
| --- | --- |
| OPENING は離散の 0/1 にする（連続 blend にしない） | 定石の有無は離散の事実で、定石の経路は評価 weight と別に選ぶため |
| parity と late は stick-breaking で分ける | 合計 1.0 を代数的に保てて、重なりの扱いが一意になるため |
| 補間は smoothstep を標準にする | 閾値の境界で weight の傾きが急に変わらないため（linear も選べる） |
| `opening_max_ply` の標準値は 12 | 本リポジトリに値が無いため、初期値として決めた。#333 / #441 で調整する |
| 手番は入力に含めない | 候補手ごとの phase を避けるため。root の石数だけで決まる |

## 未解決事項

- `opening_max_ply`・parity・late の閾値の最終値（#333・#441）
- 評価器への weight の掛け方と、strategy asset への保存（#328〜#330・#439）
- 6x6・10x10 の profile（対象外）
