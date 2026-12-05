# Random AI

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: Random AI（`kadoka.random`）を、合法手の一様 sampler として固定し、他の character AI と比べる基準（control）にする（Parent #83）。
- 状態: 合法手だけから一様に選ぶ `RandomAI`（`src/ai.cpp`）を再利用する。#291 で、合法性・固定 seed の再現・6/8/10 盤面の回帰をテストで固定した。
- 最終確認日: 2026-12-05

## 目的

Random AI は他の AI の強さの下限と、character の距離を測る基準になる。そのため次の性質を変えないことを目的とする。

- 手は必ず盤面の合法手から選ぶ。
- feature・評価関数・定石・探索を使わない。
- 同じ seed なら同じ局になる（explicit seed）。

## 範囲

| 項目 | 内容 |
| --- | --- |
| 手の生成 | `rules::legal_moves` で合法手を作り、`std::uniform_int_distribution` で 1 手を選ぶ |
| 乱数 | コンストラクタの explicit seed を `std::mt19937_64` に渡す。0 は OS の乱数を使う既存規約 |
| 対応盤面 | 6・8・10（manifest の `board_sizes`） |
| 合法手が無い時 | `think` は `std::invalid_argument` を投げる。pass は Game が扱い、AI は手を返さない |
| 使わないもの | feature、evaluator、opening book、探索 |

## テスト

`src/tests/random_ai_tests.cpp`（`kadoka_random_ai_tests`）で次を固定する。

- 6・8・10 の盤面で、Game を最後まで指し、RandomAI の手が毎手 `legal_moves` に含まれる（legal-only）。
- 同じ seed の 2 局は手の列が一致し、別の seed の局は一致しない（fixed seed）。
- 空きマスが無く合法手が無い盤面では `think` が `std::invalid_argument` を投げる。

## 未完了

- 一様性の統計検査は #292 で扱う。
- control profile と fingerprint は #293 で扱う。
