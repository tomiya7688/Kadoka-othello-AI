# 手動 weight 調整と変更根拠の記録

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 線形 evaluator の weight を人間が手で調整し、変更の理由・比較結果・採否を再現できる形で残す（Issue #190）。
- 状態: weight 設定の schema 検証、canonical 文字列と fingerprint、base から candidate への差分（config diff）、変更記録の作成と検証、保存用の文字列化を実装済み。benchmark と League の実行は呼び出し側が行い、その結果の参照と fingerprint を記録に渡す。
- 最終確認日: 2026-12-20
- 関連文書: [Phase Profile](phase-profile.md)、[Config Precedence](config-precedence.md)、[AI League](ai-league.md)。
- 範囲: 線形 evaluator の weight（`kadoka.evaluator.linear.v1`）の手動編集と、その変更記録。
- 対象外: 自動探索（optimizer）、勾配・ベイズ・grid・random 探索、self-play 結果による自動更新。これらは禁止であり、記録の origin は `manual` だけを受け付ける。

## 目的と基本フロー

weight の変更は人間が決める。記録は「何を変えたか・なぜ変えたか・何で確かめたか・採用したか」を残すためにあり、最適な weight を探すためのものではない。

```text
現 Champion の config（base）を複製する
  -> 人間が weight を編集する（candidate）
  -> validate_weight_config で schema を確かめる
  -> benchmark corpus を実行し、結果の参照と fingerprint を用意する
  -> League 比較を実行し、結果の参照と fingerprint を用意する
  -> build_tuning_change_record で差分と fingerprint を自動で作る
  -> 人間が採用（accepted）か却下（rejected）を決める
  -> 記録を含むコミットを作り、その hash を git_commit に書く
  -> validate_tuning_change_record で base・candidate・記録の一致を最終確認する
```

## 記録の項目

| 項目 | 内容 | 欠けた時 |
| --- | --- | --- |
| `record_id` | 記録の識別子（英数字と `_` `.` `-`） | 拒否 |
| `origin` | 由来。`manual` のみ | 拒否（`optimizer` など） |
| `rationale` | 変更の理由（作者のメモ） | 拒否 |
| `recorded_at` | 記録日時（UTC の `YYYY-MM-DDTHH:MM:SSZ`） | 拒否 |
| `base_fingerprint` | 変更前の config の fingerprint | 不一致で拒否 |
| `candidate_fingerprint` | 変更後の config の fingerprint（base と異なる） | 不一致・同一で拒否 |
| `changes` | feature ごとの変更前後の値（config diff） | 件数や値が差分と違えば拒否。空は拒否 |
| `evidence` | benchmark と League の参照と fingerprint | 参照が空・形式不正で拒否 |
| `decision` | `accepted` か `rejected` | 他の値は拒否 |
| `git_commit` | 記録を含むコミットの hash（7 ～ 40 桁） | 検証時に拒否（作成時は後から入れる） |

## weight 設定の書式と検証

書式は `kadoka.evaluator.linear.v1` に固定する。検証の規則は次の通り。

1. `format` が一致すること。
2. `features` が空でないこと。
3. feature 名は小文字・数字・`_` のみで、先頭は英字、長さは 40 以下。
4. 各値は有限で、絶対値が 10 以下。

canonical 文字列は、1 行目に `kadoka.weight_config.v1`、2 行目に書式の名前、以降は feature 名の昇順に `名前=値`（`%.17g`）を並べる。その内容の fingerprint（`fnv1a64:<16桁>`）を base と candidate の識別に使う。

## 差分（config diff）

- base と candidate の feature 名の集合が一致しなければ拒否する。feature の追加・削除は手動の重み調整の範囲外とする。
- 値が変わった feature だけを、変更前後の値つきで feature 名の昇順に並べる。
- 記録の `changes` は、この計算結果と一致する必要がある。手で書いた差分は受け付けない。

## 変更記録の検証

`validate_tuning_change_record` は次を確かめる。

- origin、record_id、rationale、recorded_at、decision、evidence の形式。
- `base_fingerprint` と `candidate_fingerprint` が、渡された base と candidate の内容と一致し、両者が異なること。
- `changes` が config diff と一致し、空でないこと。
- `git_commit` が 7 ～ 40 桁の小文字の16進数であること。

検証に失敗すると `std::invalid_argument` を投げ、理由を文字列に含める。

## 保存の形式

`serialize_tuning_change_record` は、キーの順序を固定した 1 行の JSON 風の文字列を返す。文字列は JSON の escape を行い、`changes` は feature の昇順で `before` と `after` を `%.17g` で書く。

## optimizer 非依存

- 記録の作成は、人間が与えた base・candidate・meta だけを使う。探索の関数はない。
- origin が `manual` 以外の記録は、検証で拒否する。
- 変更の採否は `decision` に人間が書く。自動で採用しない。

テストは `src/tests/manual_tuning_record_tests.cpp` にあり、合成データだけを使う。

## 実装の位置

| 種類 | パス |
| --- | --- |
| 実装 | `src/kadoka_othello/manual_tuning_record.hpp`・`src/kadoka_othello/manual_tuning_record.cpp` |
| テスト | `src/tests/manual_tuning_record_tests.cpp`（CMake の `kadoka_manual_tuning_record_tests`） |

## 未決事項

- benchmark と League の実行を、この記録の作成と一つのコマンドにまとめるかどうか（現時点では呼び出し側の責務）。
- 記録ファイルの置き場所（現時点では記録の文字列を呼び出し側が保存する）。
