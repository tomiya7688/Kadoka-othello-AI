# 転置局面 consistency と State / Path 分離 head（#137）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 経路（履歴）を補助情報として使っても、同じ盤面・同じ手番の局面価値が経路ごとに食い違う過学習を防ぐ。Othello は完全情報・決定論的なので、同じ board と side-to-move の intrinsic value は到達経路に依存しない。
- 状態: 実装済み（`src/simple_learning/path_heads.{hpp,cpp}`）。転置局面の群の検査、State 側（経路を入力に含めない value）と Path 側（経路の特徴から作る残差）の分離、Path 側だけの学習、経路の dropout と shuffle の対照を、合成データのテスト `kadoka_simple_learning_path_head_tests` で確かめる。artifact・学習 CLI・#103 ablation への接続は未対応（後述）。
- 状態表現の I/F（#101・#250）: position-only（301 次元、既定、既存の入力と同じ）と history-aware（305 次元、経路の特徴を足す）を `encode_state_input` の同じ I/F で切り替える。テスト `kadoka_simple_learning_state_representation_tests`。
- 親: [Simple Learning 10x10 軽量モデル（mlp10）](simple-learning.md)。関連: [D4 の正準形（canonical family）](ai-family-catalog.md)、[局面の同一性](position-identity.md)。
- 学習の入力 variant（#102）: position-only・last-N・route identity の定義と入力次元を `training_variant_input_size` と `encode_training_variant_input` で固定する。テスト `kadoka_simple_learning_training_variant_tests`。学習への配線は未接続（#252）。
- #103 の採否 gate: path-history 系 variant を position-only control と比べ、採用するかを決める判定規則を `evaluate_path_variant_gate` で固定する（合成の実測値だけで検査。テスト `kadoka_simple_learning_path_variant_gate_tests`）。学習・League の実測は未実施。
- 最終確認日: 2026-12-25

## 目的と範囲

- 対象: `simple_learning`（10x10・mlp10）の学習例に付く経路の補助情報と、転置局面（D4 の正準形で同じ family の局面）の value の一致。
- 対象外: 固定 architecture（301→128→64）の変更、artifact の形式変更、学習 CLI への配線、State 側の D4 不変性の学習（後述「未対応」）。

## 分離の構造

```text
盤面・手番 ─ encode_position ─► 301 次元の入力 ─► Network（固定）─► State value（経路を含まない）
                                                                        │
経路（着手列）─ encode_path_features ─► 4 次元の特徴 ─► Path 残差 head ─┴─► path-aware value = State + 残差
```

- State 側: 入力は盤面と手番だけから決まる。`state_value` は経路を読まないので、同じ盤面なら経路に依らずビット一致する。
- Path 側: 残差 `r = w·f + b` だけを学習する。Network の重みは変えない（`train_path_residual` は network を const で受け取る）。
- 残差の用途は補助に限る（opponent・route prior・uncertainty・candidate ordering・tie-break）。generic な最適プレイの value は、経路で変えない。

## 経路の特徴

| 特徴 | 定義 |
| --- | --- |
| 0 | 手数 ÷ 100 |
| 1 | パスの数 ÷ 10（1 で頭打ち） |
| 2 | 直前の手がパスなら 1（空の経路は 0） |
| 3 | 直前の手の添字 ÷ 100（空の経路は 0） |

## 転置局面の群

- 群の鍵は `transposition_family_id`。盤面と手番を `make_position_identity`（既定の規則）と `make_canonical_family` に通した family_id で、D4 で移した盤面と同じ手番は同じ群になる。
- 手番が違えば別の群になる。群の中で経路が 2 種類以上ある群を「多履歴群」とし、検査の対象にする。
- 検査は `transposition_stats` が行う。群ごとの value の母分散の平均（mean_variance）と最大と最小の差（max_spread）を返す。

## 学習（Path 側）

損失は、N 例で割った次の和とする。

- 目標との二乗誤差 `(value − 目標)²`
- 経路の残差の罰則 `λ·r²`（`path_penalty`）
- 同じ群の value の母分散の罰則 `μ·Σ(value − 群の平均)² / n_群`（`consistency_weight`）

全例の勾配で head を `epochs` 回更新する（全バッチ勾配降下、決定的）。μ を 0 にすると、履歴で揺れる目標に残差が合わせ、群内のばらつきが残る。μ を上げると群内のばらつきは小さくなる。これが転置一致の罰則の効果。

## 対照（control）

- 経路 dropout（`apply_history_dropout`）: seed と確率で選んだ例の経路の特徴を 0 にする。経路を見ない時の性能を比べる用途。
- 経路 shuffle（`shuffle_path_histories`）: 経路の特徴だけを例の間で並べ替える。盤面と経路の対応を壊す負の対照。盤面・family・目標は動かさない。

## 検証

- テスト: `src/tests/simple_learning_path_head_tests.cpp`（合成データ・決定的な seed）。
  - 経路の特徴は経路だけから作る（空・直前がパス・範囲外の拒否）。
  - D4 で転置した盤面は同じ family_id、手番が違えば別の family_id。
  - 同じ群（同じ盤面・異なる経路）は同じ群に入り、群は 2 つ（転置を含む 5 例と、手番違いの 1 例）になる。
  - State の value は経路に依らず一致する。残差が 0 なら path-aware も State と一致する。
  - 学習前の多履歴群のばらつきは 0（State が一致するため）。μ=0 の学習後はばらつきが残り、μ>0 の学習後は小さくなる。
  - 同じ入力・同じ seed の学習は重みがビット一致する。
  - 経路 dropout と shuffle の性質（多重集合の保存、盤面・目標の不変、seed の決定性）。
  - 不正な入力（空の例・学習率 0・epoch 0・負の罰則・範囲外の確率・長さの違う values）は `std::invalid_argument`。

## 状態表現の I/F（position-only / history-aware）

- 目的: 同じ盤面・同じ手番の局面を、経路を含まない表現（position-only）と、経路の補助特徴を足した表現（history-aware）のどちらでも、同じ関数で入力ベクトルにする（#101・#250）。
- I/F: `encode_state_input(board, side, history, representation)` が `std::vector<float>` を返す。`representation` の既定は `kPositionOnly`、`history` の既定は空。次元は `state_input_size` で求める。
- 次元: position-only は 301（既存の `encode_position` の入力そのもの）。history-aware は 305（301 の後ろに「経路の特徴」4 次元を足す）。
- 既定の結果: position-only の入力は既存の入力と値が一致する。経路は読まない（どの経路でも同じベクトル）。
- history-aware: 先頭 301 は position-only と同じ。空の経路は後ろの 4 次元が 0。経路がある時は `encode_path_features` の値が入る。
- 版の識別子: `kadoka.simple_learning.state.position_only.v1` と `kadoka.simple_learning.state.history_aware.v1`。`parse_state_representation` で識別子から種類に戻せる。
- 実装: `src/simple_learning/state_representation.{hpp,cpp}`。テスト: `src/tests/simple_learning_state_representation_tests.cpp`（`kadoka_simple_learning_state_representation_tests`）。
- 制限: history-aware は #137 の 4 次元の経路特徴だけを使う。経路の全体（full history）や直近 N 手（last-N）の参照は含まない。そのため、直前の手と手数が同じ異なる経路は、history-aware でも同じ入力になる。全体の参照と直近 N 手の見方は、#249 の経路の schema（[経路（PathHistory）の schema](path-history-schema.md)）で扱う。この schema は encode_state_input には未接続。
- 学習への接続: `TrainingExample` と `Network` は固定の 301 次元のまま。history-aware の 305 次元を学習に使うには、Network の入力次元を変える別の作業が要る（この I/F には含めない）。

## 学習の入力 variant（#102）

- 目的: 同じ Dataset split・同じ容量の条件で、表現の差だけを比べられるように、学習の入力の variant を 3 種類に固定する。control（局面だけ）、直近 N 手（last-N）、経路全体の同一性（route identity）。
- 種類と版の識別子: `kadoka.simple_learning.variant.position_only.v1`、`kadoka.simple_learning.variant.position_last_n.v1`、`kadoka.simple_learning.variant.position_route_identity.v1`。`parse_training_variant` で識別子から種類に戻せる。
- 次元: position-only は 301（局面の入力そのもの）。route identity は 301 + 64（経路全体の `route_identity` の 64 bit）。last-N は 301 + N × 102（N は 1 以上 16 以下）。
- last-N の枠（1 手 102 次元）: マスの one-hot（100）・pass の印（1）・指した側が局面の手番側なら 1 の印（1）。直近 N 手（pass を含む）を着手順に並べ、足りない枠は 0 で埋める。
- route identity: 経路の全体（`RouteIdentityOptions{kFull, 0}`）の同一性を下位のビットから入れる。局面が同じでも経路が違えば末尾が違う。
- 版の metadata: `training_variant_metadata_json` が `variant`・`last_n`・`input_size`・`route_identity`（full か none）を固定の順の JSON にする。artifact の representation metadata に使う。
- 組み合わせの規則: position-only と route identity は `last_n` = 0 だけ。last-N は 1 以上 16 以下。違えば `std::invalid_argument`。
- 盤面は 10x10 だけを扱う（経路の盤面の一辺が 10 でなければ拒否）。
- 実装: `src/simple_learning/training_variant.{hpp,cpp}`。テスト: `src/tests/simple_learning_training_variant_tests.cpp`（`kadoka_simple_learning_training_variant_tests`、合成データだけ）。
- 既存部品の再利用: 局面の入力は `encode_state_input`（position-only）、経路の同一性は `route_identity`、直近 N 手は `path_view`、手番は `step_player`。Dataset Recipe（#312）と学習 run（#314）の書式は変えない。
- 制限（学習への未接続）: `TrainingExample` と `Network` は固定の 301 次元のままなので、last-N と route identity の入力は学習にまだ流せない。学習への配線（入力次元を変える Network と trainer）は子 Issue #252 の作業。#251 の position-only control は、この variant の position-only（301）を既存の trainer で使う。

## #103 採否 gate（path-history 系 variant と position-only control の比較）

- 目的: 経路を入れただけで採用せず、position-only control と同じ計算量・容量で比べ、採否を機械的に決める。
- 実装: `src/simple_learning/path_variant_gate.{hpp,cpp}`。版の識別子 `kadoka.simple_learning.path_variant_gate.v1`。テスト `src/tests/simple_learning_path_variant_gate_tests.cpp`（合成データだけ）。
- 入力（`PathVariantEvidence`）: 同じ計算量・容量か、対象スライスの改善（差と下限）、転置局面の value のばらつきの差、unseen-history と global holdout の差、League の差、経路 shuffle による性能低下量。
- 判定条件（この順に固定）:

| 名前 | 合格の条件 |
| --- | --- |
| `same_compute` | control と同じ計算量・容量で学習した |
| `target_slice_gain` | 対象スライスの改善の下限が `min_target_gain_lower` を超える（既定は 0 より大きい） |
| `intrinsic_consistency` | 転置局面のばらつきの増加が `max_variance_increase` 以下 |
| `unseen_history` | unseen-history の退行が `max_unseen_regression` 以内 |
| `global_holdout` | global holdout の退行が `max_global_regression` 以内 |
| `league_vs_champion` | League を実施し、退行が `max_league_regression` 以内 |
| `history_ablation` | 対照を実施し、経路 shuffle で性能が `min_ablation_drop` を超えて落ちる（寄与の確認） |

- 結論: 全条件が合格なら `adopt_path_variant`。1 つでも不合格なら `keep_position_only`（失敗ではなく、position-only を正式採用する結論）。
- fail closed: League・対照が未実施なら、その条件は不合格にする。`same_compute` が false なら比較は無効として扱う。
- 不正な入力: 閾値が負・非有限、実測値が NaN や無限大なら `std::invalid_argument`。
- 報告: `path_variant_gate_report_json` が version・variant・decision・checks・rejection_reasons を固定の順の JSON にする。不採用の理由の保存に使う。
- 既定の閾値は退行を許さない（すべて 0）。最終値は実測で校正する。

## 未対応と残り

- State 側の D4 不変性（転置した盤面で State の value を一致させる学習の損失）は未実装。`transposition_stats` で測るだけで、学習しない。
- artifact・学習 CLI・trainer への配線は未実装。経路付きの学習例の生成元（棋譜や教師からの経路）も未接続。
- #103 の実測（学習・League・shuffle の実行）は未実施。採否 gate の判定規則（下の「#103 採否 gate」）だけを実装した。
- 採用条件を満たすまで、path-aware の value は正式採用しない。gate が不合格なら position-only を正式採用し、結果と不採用理由を保存する。
