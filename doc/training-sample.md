# 学習の例（TrainingSample）と教師の目標の契約

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 教師ラベル（`TeacherLabel`）を、学習が読む1例（`TrainingSample`）へ変換する契約を定める。局面・手番・盤面サイズ・policy 目標・value 目標・目標の出所（exact / search / terminal）・重み・由来を1つの schema に持たせ、読み書きの往復と有限性の検査を保証する（Issue #235、Parent #95）。
- 状態: 実装済み（`src/kadoka_othello/training_sample.hpp` / `.cpp`）。盤面サイズは 6・8・10 を許す。合成データだけのテスト（`kadoka_training_sample_tests`）を ctest に登録した。学習データは使わず、リポジトリにも入れない。
- 関連文書: [teacher-label.md](teacher-label.md)（教師ラベルの元の契約）、[simple-learning.md](simple-learning.md)（10x10 の学習の実装）。
- 最終確認日: 2026-12-23

## 目的と範囲

- 既存の `TeacherLabel` は教師の品質（T0〜T4）・候補・policy 候補を持つ。本契約はそこから学習用の1例を作る部分だけを定める。
- 既存の `simple_learning::TrainingExample`（#313）は 10x10 専用の学習の内部表現である。本契約は盤面サイズを持つ JSON Lines の書式であり、10x10 に限らない。
- 教師の生成（relabel・探索）の仕組みは変えない。本契約は、その出力を学習に渡す形だけを決める。

## 目標の出所（TargetSource）

| 出所 | JSON 名 | 元の教師の品質 | 持てるもの |
| --- | --- | --- | --- |
| Exact | `exact` | T0（完全読み） | policy と value |
| Search | `search` | T1〜T3（決定的探索・複数エンジン・単一エンジン） | policy（任意）と value（任意） |
| Terminal | `terminal` | T4（対局結果だけ） | value と石数差のみ（policy は持たない） |

`target_source_for_quality()` が品質から出所を決める。`validate_training_sample()` は出所と品質が対応しない例を拒否する。

## 例の項目（TrainingSample）

| 項目 | 内容 | 検査 |
| --- | --- | --- |
| `schema_version` | 書式版（現在は 1） | 1 以外は拒否 |
| `label_id` / `game_id` / `ply` | 元の教師ラベルと対局・手数の由来 | `label_id` は空不可 |
| `board_size` | 盤面の一辺 | 6・8・10 のみ |
| `side_to_move` | 手番側（`black` / `white`）。value と policy はこの視点 | 列挙のみ |
| `target_source` / `teacher_quality` | 目標の出所と元の品質 | 対応が一致すること |
| `policy` | 着手と確率の列。空なら policy 無し | 盤内・重複なし・確率は 0〜1 の有限値・合計は 1（許容誤差 1e-6） |
| `value` | 手番側視点の期待値（-1〜1）。無ければ null | 有限・-1〜1 |
| `final_disc_difference` | 石数差（整数）。terminal では必須 | terminal では value と符号が一致（正なら value > 0、負なら value < 0、0 なら value = 0） |
| `confidence` | 目標の確からしさ | 有限・0〜1 |
| `sample_weight` | 学習の重み | 有限・0 以上 |

## 変換（training_sample_from_teacher_label）

1. ラベルの盤面サイズが 6・8・10 でなければ拒否する。
2. 候補のうち `policy_target` を持つ手だけを policy にする（無ければ空）。
3. 目標の出所は品質から決める。
4. value は呼び出し側が正規化済みの値として渡す（教師の評価値の尺度は変換しない）。
5. 作った例を検査してから返す。

## JSON の書式（1行）

- 形式名は `kadoka.training_sample.v1`。キーの順序は固定する。
- 数値は 17 桁で書き、読み直しても同じ値になる（往復の検査で確かめる）。
- 読み込みは `parse_json_strict` を使い、書式版・型・項目の欠落・余分な文字を拒否する。読み直した例も検査する。

## 検証（テスト）

`src/tests/training_sample_tests.cpp` は合成の教師ラベルだけを使い、次を確かめる。

- 盤面サイズ 6・8・10 は許し、4・7・9・12 は拒否する。
- 品質から出所への対応（T0→exact、T1〜T3→search、T4→terminal）。
- 6・8・10 のそれぞれで、exact の例を作り、JSON に書いて読み直すと全項目が一致し、書き直すと同じ文字列になる。
- terminal は policy を持たず、value と石数差の符号が一致する時だけ作れる。
- 出所と品質が合わない例、NaN・無限大・範囲外の値・重み・確率・policy の重複と盤外、未知の版は拒否する。
- JSON の書式違い・未知の版・不正な型・末尾の余分な文字は拒否する。

## 未対応と残り

- 学習の配線（TrainingSample を `simple_learning` の学習へ渡す）は本契約の対象外。
- 大規模な学習データの生成と、データ内容の評価は行わない。
- policy を候補の一部だけで持つ場合の正規化は、教師側（`TeacherLabel`）の規則に従う。
