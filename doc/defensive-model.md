# 防御型 model の training pipeline（badness / risk / collapse）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 危険度を予測する防御型 model を、3 出力（badness・risk・collapse）で学習し、途中から再開できるようにする（Issue #120）。
- 状態: 小さい線形の multi-head model、全例の勾配降下による学習、Platt 校正、holdout の評価、JSON・ファイルの checkpoint と再開は実装済み（`kadoka_defensive_model_tests`、合成データだけ）。実データ（盤面由来の特徴量・実 label）への接続、3 盤面サイズ別の学習実行、性能の判定は未了（#278・#279・#275・#276）。
- 最終確認日: 2026-12-25
- 関連文書: [防御型ラベル](defensive-label.md)（3 目標の定義元）、[Risk 校正](confidence-uncertainty.md)（校正の考え方）、[防御型 regression gate](defensive-regression-gate.md)（学習後の昇格判定）、[Simple Learning](simple-learning.md)（既存の trainer と checkpoint の方針）。
- 範囲: 特徴量・3 目標・損失・学習・checkpoint・校正・評価の純粋な部品（`src/kadoka_othello/defensive_model.{hpp,cpp}`）。
- 対象外: 盤面からの特徴量作成（#275・#276）、実 label の読み込み、盤面サイズ別の大規模学習、昇格の書き込み（#5）。

## 既存部品との関係

| 既存部品 | 役割 | この pipeline での扱い |
|---|---|---|
| 防御型ラベル（#118） | badness・risk・collapse の目標と信頼度を作る | 目標の定義元。この pipeline は読むだけで、ラベルの作成は変えない |
| blame assignment（#119） | 崩壊の責任を前段の手へ割り当てる | 対象外。学習例の選別には使わない |
| risk 校正（#280） | Platt・温度・isotonic の校正器 | `fit_calibrator`・`apply_fitted_calibrator` を再利用する（risk と collapse に Platt を使う） |
| Simple Learning（#314） | 固定 architecture の trainer と checkpoint | 方針（checkpoint の指紋・再開の一致）だけを参考にする。固定 network（mlp10）とは別の小さい model |

## 入力と出力

1 例は `DefensiveSample` で、特徴量（有限な値の列）と 3 つの目標を持つ。

| 項目 | 型 | 条件 |
|---|---|---|
| `features` | 実数の列 | 有限。全例で長さが同じ |
| `badness` | 実数 | 0 以上 1 以下（回帰の目標） |
| `risk` | 真偽 | 危険なら true |
| `collapse` | 真偽 | 壊滅なら true |

model の出力は `DefensiveOutput` で、`badness`（線形の値）・`risk_logit`・`collapse_logit` を持つ。校正後の確率は `evaluate_defensive_model` が作る。

## model

- 3 つの head が同じ特徴量を読む線形 model。head の添字は `kDefensiveBadnessHead`（0）・`kDefensiveRiskHead`（1）・`kDefensiveCollapseHead`（2）。
- 重みは 0 で初期化する。線形 model の損失は凸なので、同じ入力なら結果は決まる。
- 盤面サイズは 6・8・10 のいずれか。盤面サイズごとに別の model を学習する（盤面サイズを特徴量として混ぜない方針）。

## 損失と学習

損失は 3 目標の重み付き平均。

```text
loss = w_badness × mean((badness予測 − 目標)²)
     + w_risk × mean(二値交差エントロピー(risk))
     + w_collapse × mean(二値交差エントロピー(collapse))
```

- 学習は全例の勾配降下（full batch）。1 epoch ごとに学習前の損失を記録してから、同じ走査で得た勾配で 1 歩進める。
- 手順は決定的（乱数を使わない）。同じ例・同じ設定なら、どの環境でも同じ重みになる。
- 学習率・損失の重みは `DefensiveTrainOptions`。epochs は学習の総数で、checkpoint の再開後に延ばせる。
- 学習中に値が有限でなくなったら `invalid_argument` で止める（発散の検出）。

## checkpoint と再開

| 項目 | 内容 |
|---|---|
| `next_epoch` | 次に学習する epoch。`epoch_loss` の件数と一致する |
| `dataset_fingerprint` | 学習例（特徴量と 3 目標）の FNV-1a 64bit 指紋（16 進） |
| `config_fingerprint` | 学習率と損失の重みの指紋。epochs は含めない |
| `model` | 盤面サイズ・特徴量の長さ・重み・bias・Platt 校正器 |
| `epoch_loss` | epoch ごとの学習前の損失 |

- 保存は JSON（`kadoka.defensive_model_checkpoint.v1`）。数値は `%.17g` で書くため、読み戻すと double がビット単位で一致する。
- 再開（`advance_defensive_training`）は、データと学習率・損失の重みの指紋が一致しない時に拒否する。データが 1 つでも違えば再開しない。
- 途中（例: 15 epoch）で保存し、読み込んで最後まで進めた結果は、一度に最後まで進めた結果とビット単位で一致する（テストで確かめる）。

## 校正と holdout の評価

1. 学習例と holdout（validation）を `split_defensive_samples` で分ける。並べ替えは seed で決まり、holdout の件数は割合の切り捨て。両方とも 1 件以上になる。
2. 学習は学習例だけで行う。
3. `calibrate_defensive_model` は holdout で risk と collapse の Platt 校正器を fit する。校正前の確率は logit のシグモイドで、両端は 1e-6 で挟む。
4. `evaluate_defensive_model` は、校正済み確率が閾値以上なら陽性とし、混同行列を作る。
   - `false_positive_rate` は過剰防御（危険でない局面を危険と判定した率）。
   - `false_negative_rate` は見逃し（危険な局面を危険でないと判定した率）。
   - badness は絶対誤差の平均（`badness_mae`）。

holdout は学習に使わない例だけで評価する。

## API

| 関数 | 役割 |
|---|---|
| `make_synthetic_defensive_samples` | 合成の例を seed から決定的に作る（学習データは使わない） |
| `split_defensive_samples` | train と validation（holdout）を seed で分ける |
| `init_defensive_model` | 盤面サイズと特徴量の長さから、重み 0 の model を作る |
| `forward_defensive` | 1 例の 3 出力を計算する（校正前） |
| `defensive_loss` | 例の集合に対する損失を計算する |
| `start_defensive_checkpoint` | 0 epoch 目の checkpoint を作る |
| `advance_defensive_training` | checkpoint から指定の epoch まで学習する |
| `calibrate_defensive_model` | holdout で risk と collapse の Platt 校正器を fit する |
| `evaluate_defensive_model` | holdout の badness 誤差と、risk・collapse の混同行列を返す |
| `defensive_checkpoint_to_json` / `defensive_checkpoint_from_json` | checkpoint の JSON への書き出しと読み込み |
| `save_defensive_checkpoint` / `load_defensive_checkpoint` | checkpoint のファイル保存と読み込み |

## テスト

`src/tests/defensive_model_tests.cpp`（合成データだけを使う）。

| テスト | 確かめること |
|---|---|
| 合成例の決定性と範囲 | 同じ seed で同じ例、badness の範囲、両クラスを含む |
| split | 件数（割合の切り捨て）、同じ seed で同じ順、不正な割合の拒否 |
| 不正入力 | 盤面サイズ 7 の拒否、学習率 0・epochs 0・負の重み・空の例の拒否 |
| 学習の損失 | 学習で損失が下がる。最初の epoch の損失は重み 0 の損失と一致する |
| 保存と再開 | 途中で保存して読み込み、最後まで進めた結果が一度に進めた結果とビット単位で一致する |
| 再開の拒否 | データが 1 か所違う、学習率が違う場合は拒否。epochs を延ばした再開は許す |
| 校正と holdout | Platt の校正、混同行列の件数の合計、閾値 0 では見逃しが 0、合成データで正解率が 0.8 を超える |
| JSON | 往復で同じ値、format・epoch_loss の件数・盤面サイズの改ざんを拒否 |
| head の添字 | 0・1・2 の固定（checkpoint の読み書きを壊さないため） |

## 盤面サイズの方針

- 6・8・10 のそれぞれで、別の checkpoint と別の model を作る。`board_size` を checkpoint に書く。
- サイズをまたいで同じ重みを使わない。risk と collapse の閾値（`defensive_label_thresholds`）は、評価の時に呼び出し側が選ぶ。
- 3 サイズすべての実データでの学習と holdout の判定は、#278・#279 と実データの接続（#275・#276）の後に行う。

## 完了条件への対応（Issue #120）

| 条件 | 状態 |
|---|---|
| holdout | 分割と評価は実装済み。実データの holdout は未了（合成データでのみ確認） |
| reproducible training | 実装済み（同じ入力・同じ設定で同じ重み。中断と再開の一致をテストで確認） |
| 3 board size 方針 | 方針を定義済み（サイズ別の model と checkpoint）。実データでの 3 サイズの学習は未了 |

## 残件

- 盤面由来の特徴量の作成（#275・#276）と、実 label の読み込み。
- 実データでの holdout、false positive・false negative の実測、校正の bucket 分け。
- 3 盤面サイズの学習の実行と、regression gate（[防御型 regression gate](defensive-regression-gate.md)）への接続。
