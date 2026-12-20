# 盤面8対称性の augmentation と canonicalization

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

正方形盤面（6x6 / 8x8 / 10x10）の D4 対称変換（恒等・90/180/270 度回転・左右反転・上下反転・転置・反転転置）を使い、学習標本を写す。盤面・候補手の着手位置・経路の着手を一貫して移し、値の教師・経路 id・パスは変えない。学習モードは「変換なし」「ランダム1像」「8像展開」「正準形のみ」の4種で、split の後の train 側だけに適用する。実装は `src/kadoka_othello/symmetry_augmentation.hpp` と `src/kadoka_othello/symmetry_augmentation.cpp` にある（Issue #138）。

## 既存の土台

| 項目 | 場所 | 役割 |
| --- | --- | --- |
| `BoardSymmetry`・`apply_symmetry`・`map_position_under_symmetry` | `src/kadoka_othello/position_identity.hpp` | 盤面と着手位置の写し |
| `make_canonical_family`・`map_move_*` | `src/kadoka_othello/canonical_family.hpp` | 正準形・family_id・元の局面から正準形への変換 |
| `assign_family_splits`・`find_cross_split_families` | `src/kadoka_othello/family_split.hpp` | family 単位の train/validation 分割と跨がり検査 |

## 標本の型

`SymmetricSample` は次を持つ。

| フィールド | 変換での扱い |
| --- | --- |
| `identity` | 盤面を `apply_symmetry` で写す。手番と規則は変えない |
| `candidates` | 着手位置を写す。値（方策の値）と並び順は変えない |
| `value_target` | 変えない（盤面の意味が変わらないため） |
| `path` | 着手位置を写す。パスは座標を持たないため変えず、手順の並びも保つ |
| `route_id` | canonical route id として変えない |
| `applied_symmetry` | 元の標本からの変換（transformed route metadata）。元の標本では `Identity` |

変換は常に元の標本（`applied_symmetry` が `Identity`）から行う。変換済みの標本を再変換するとエラーにする。

## 学習モード

| モード | 識別子 | 件数 | 内容 |
| --- | --- | --- | --- |
| `NoAugmentation` | `none` | 1 | 比較の基準。複製のみ |
| `RandomSymmetry` | `random_symmetry` | 1 | 添字と seed から決まる対称変換を1つ選ぶ（決定的） |
| `AllEight` | `all_eight` | 8 | D4 の8像を順に展開する |
| `CanonicalOnly` | `canonical_only` | 1 | `make_canonical_family` の変換で正準形へ写す |

## 規則

- 対称変換で盤面と着手が対応する。逆変換で元の着手位置に戻る。
- 盤面が対称な局面では正準形へ写す変換が一意でない。手の対応づけは、評価が D4 不変の時にだけ正準形上で一致する。
- `expand_symmetric_samples` は split の後に使う。split の前に使うと、同じ family の対称コピーが validation へ漏れる。
- 盤面の大きさが一辺の二乗と合わない時、盤外の着手がある時、変換済みの標本を再変換する時は `std::invalid_argument` を投げる。

## テスト

`src/tests/symmetry_augmentation_tests.cpp`（CTest 名 `kadoka_symmetry_augmentation_tests`）で合成データを使い、次を検査する。

- 8変換の盤面 round trip と、盤面と着手写像の一致（6/8/10）
- 候補手の着手と値、盤面の占有、経路の着手の対応
- パスを含む経路の扱い（パスは座標変換しない）
- 学習モードごとの件数、AllEight の展開順、RandomSymmetry の決定性
- CanonicalOnly で8像が同じ family_id と同じ正準盤面に潰れること
- 不正入力の拒否
- AllEight 展開後に family 単位で分割しても、train と validation が跨がらないこと

## 未了

- augmentation の精度・速度の ablation（学習の実行）と #103 への接続は未実施。学習データ・棋譜は含めない。
- 推論時の symmetry ensemble と D4 equivariant trunk（#469）は対象外。
