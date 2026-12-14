# 定石 adapter（general opening book）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 有段者型AIの序盤で、定石（opening book）を引いて手を返す `OpeningBookAI`（Issue #326）の設計を定める。
- 状態: adapter（引く・候補を選ぶ・fallback へ渡す・診断）は実装済み。定石の中身・正準化の contract（#391・#440）、手数上限の標準値（#327 の [Phase Profile](phase-profile.md) で定める）、midgame 評価器（#328）、opening_choice の親 stream（#386）は本リポジトリに無いため、呼び出し側から渡す形にしている。
- 最終確認日: 2026-12-05
- 関連文書: [Position Identity](position-identity.md)（正準化）、[SeedContext と Seed 導出](seed-context.md)（乱数の stream）、[Canonical Core API](core-api.md)。
- 範囲: 8x8 の盤面で、盤面・手番・規則から定石を引き、候補を選び、外れたら midgame へ渡す処理。
- 対象外: 定石の内容の生成と読み込み（#440）、特定定石の route（#15）、6x6・10x10 の定石、実行時の定石の学習・更新。

## 目的と基本フロー

定石は序盤だけ使い、盤面が続かなければ midgame の評価器へ渡す。定石の中身は adapter の外で作る。

```text
盤面・手番・規則（CoreStateView）
  -> 合法手を数える（1 つだけなら、その手を返す）
  -> 手数が opening_max_ply を超えたら fallback
  -> 正準形を作り、定石の表を引く（#440 の canonicalization を使う）
      hit  -> 合法な候補を元の座標へ戻し、選ぶ
      miss -> fallback（book を閉じる）
      corrupt -> Error（黙って fallback しない）
```

## 型

| 型・関数 | 役割 |
| --- | --- |
| `BookCandidate` | 候補1手。`move` は正準形の座標、`weight` は 0 より大きい有限値 |
| `BookEntry` | 正準形の局面1つと候補の一覧 |
| `OpeningBook` | 正準形の書式をキーにした表。`from_entries` で検査してから作る |
| `OpeningBookConfig` | `enabled`・`opening_max_ply`・`reenter_book`・`selection` |
| `lookup_book` | 盤面を正準形にして引き、候補を元の盤面の合法手へ戻す |
| `select_book_candidate` | deterministic または weighted で1手を選ぶ |
| `OpeningBookAI` | `IAIEngine` の実装。midgame の fallback を必ず持つ |

コードは `src/kadoka_othello/opening_book.hpp` と `src/kadoka_othello/opening_book.cpp` にある。

## 入力と正準化

- 入力は盤面・手番・規則だけ。Core API の合法手一覧や book key は受け取らない。
- 正準形は `canonicalize_position_identity` で作る（8 通りの対称変換のうち、盤面の文字列が最小のもの）。
- 表の手は正準形の座標で持つ。引くときは `map_move_from_canonical` で元の座標へ戻す。
- 戻した手は、元の盤面で `rules::is_legal_move` を通ったものだけを使う。
- 色の入れ替えは正準化に含めない（[Position Identity](position-identity.md) と同じ規則）。

## hit / miss / corrupt

| 結果 | 条件 | 扱い |
| --- | --- | --- |
| hit | entry があり、合法な候補が1つ以上ある | 候補を選んで返す |
| miss | entry が無い | 正常な状態。fallback へ渡し、book を閉じる |
| corrupt | entry はあるが、合法な候補が0件 | Error（`book_corrupt`）を返す。illegal な手は返さない |

- miss は例外や Error にしない。
- 読み込み時の不正（候補が全て非合法、正準形でない、重みが不正、キー重複、手の重複、8x8 以外）は `OpeningBook::from_entries` が `std::invalid_argument` で拒否する（fail closed）。
- 実行時の corrupt は、同じ正準形の局面では候補の合法性が変わらないため、通常は起きない防御的な分岐である。

## 候補の選び方

候補は手の位置（行優先、`row` と `col` の辞書順）で並べ直してから選ぶ。候補の列挙順に結果が依らないようにするため。

- deterministic: 重みが最大の候補を選ぶ。同点は位置が小さい方を選ぶ。replay とデバッグ用。
- weighted: 重みの累積和で選ぶ。乱数は `SeedContext` の purpose `opening_choice` の stream から1つ引く（[SeedContext](seed-context.md) の用途表に追加）。root seed は `start_game` で受け取り、component は package ID、ply は手数（石数から 4 を引いた値）とする。evaluator の乱数（#331）とは別の stream になる。

weighted の乱数は `make_seed_rng` の `std::mt19937_64` から1つ取り、上位 53 bit を 2^53 で割って [0, 1) の値にする。処理系の分布実装に依存させない。

## book-off と re-entry

- 標準 profile（`reenter_book=false`）: 一度 miss した対局は、以降は定石を引かず midgame に固定する（sticky book-off）。`start_game` で解除される。
- 研究 profile（`reenter_book=true`）: 定石に戻った局面を再び使ってよい。この設定は `opening_config_fingerprint` に含まれる。
- 手数の上限（`opening_max_ply`）を超えた局面は、定石の entry があっても使わない。超えた時点で book を閉じる。
- `enabled=false` の時は定石を引かず、最初から fallback を使う。

## fallback

fallback は midgame の評価器（#328）を想定する。`OpeningBookAI` は fallback を必ず受け取り、null は拒否する。次の場合に同じ経路で fallback を呼ぶ。

- miss
- 手数の上限を超えた
- book が無効（disabled）
- sticky book-off の対局
- 盤面が 8x8 でない

fallback の結果（手や判断結果）はそのまま返す。ランダム合法手へは逃げない。

## 合法手が 1 つの局面

合法手が 1 つだけなら、定石を引かずにその手を返す。book は閉じない。合法手が 0 の時は pass の責務を持つ Runner へ任せ、この AI は `no_legal_move` の Error を返す。

## 診断（inspect）

`inspect` は think と同じ判断をし、次の診断を付ける。候補（`candidates`）は book の経路では作らない。定石の重みは尺度が確定していないため、評価値として誤って読まれないようにする。

| key | 意味 |
| --- | --- |
| `book.enabled` | 定石を使う設定か |
| `book.version` | 表の fingerprint（`fnv1a64:<16桁>`） |
| `book.config_fingerprint` | 設定の fingerprint |
| `book.reentry_policy` | `sticky` または `reenter` |
| `book.selection` | `deterministic` または `weighted` |
| `book.ply` | 手数 |
| `book.hit` | 定石の hit かどうか |
| `book.canonical_transform` | 元から正準形への対称変換の名前 |
| `book.entry_candidate_count` | entry の候補数 |
| `book.invalid_candidate_count` | 非合法として捨てた候補数 |
| `book.selected_weight` | 選んだ候補の重み（hit の時だけ） |
| `book.exit_reason` | `in_book`・`miss`・`phase_end`・`sticky_book_off`・`book_disabled`・`unsupported_board_size`・`single_legal_move`・`invalid_entry`・`no_legal_move`・`invalid_input` のどれか |

think の経路では診断を作らない。診断は inspect が付ける（think の hot path を軽くするため）。

## 安全性

- 返す手は、元の盤面で合法性を再確認したものだけ。
- 定石の失敗（corrupt）は Error にし、illegal な提案は返さない。
- 盤面が無い入力は `invalid_input` の Error にする。

## 未対応（本リポジトリに無いため保留）

| Issue 項目 | 状態 |
| --- | --- |
| #391 Book adapter の contract（候補の weight・exact・forced の意味、表の schema） | 保留。`BookCandidate` の意味は本文書の定義を暫定の仮定とする |
| #440 定石の内容・canonicalization・provenance | 保留。正準化は既存の `canonicalize_position_identity` を使う。定石の読み込みは未実装 |
| #327 `opening_max_ply` の値 | 保留。呼び出し側が `OpeningBookConfig` で明示する（既定値なし）。標準値 12 は [Phase Profile](phase-profile.md) の `dan_like_standard` で定める |
| #328 midgame 評価器 | 保留。fallback は `IAIEngine` として受け取る。テストは stub を使う |
| #386 seed 階層の親 stream | 保留。用途名 `opening_choice` だけを追加した |
| 実データ・実対局での検証 | 保留。定石の中身が無いため、効果の確認は行っていない |

## テスト

`src/tests/opening_book_tests.cpp`（CTest 名 `kadoka_opening_book_tests`）で次を検査する。

- 対称変換された開始局面で hit し、候補の手が元の盤面で合法であること。
- 逆変換した手が元の座標の手に一致すること。
- 定石に無い局面は miss になること。
- deterministic の選択と同点の順序。
- weighted の replay（同じ seed は同じ手）と、複数の seed で両方の候補が選ばれること。
- hit で最大重みの手を返すこと。
- miss で fallback へ handoff し、`book.hit=false` になること。
- sticky book-off と、`start_game` による解除。
- 研究 profile の re-entry と、その fingerprint の違い。
- 手数の上限（phase upper bound）。
- disabled profile。
- 合法手が 1 つの局面。
- 不正な entry の拒否（非合法候補、空の候補、重みの不正、キー重複、非正準形、8x8 以外）。
- 表の fingerprint が内容で決まること。
- fallback が無い構成を拒否すること。

## 判断記録

- 正準化は既存の `canonicalize_position_identity` を使い、新しいハッシュや書式を作らない。
- miss は例外にせず、fallback へ渡す（Issue の hit/miss semantics）。
- 手数の上限と fallback の値は本 adapter に既定値を持たせない（#327・#328 の責務）。
- 診断は inspect だけで作る（think の hot path を軽くする。Issue の #387 方針）。
