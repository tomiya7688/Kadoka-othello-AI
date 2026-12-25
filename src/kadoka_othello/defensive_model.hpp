#pragma once

// 防御型 model（badness・risk・collapse の 3 出力）の小さい学習経路。
// 共有の線形 trunk を持つ multi-head ではなく、3 つの head が同じ特徴量を読む線形 model とする。
// 学習は全例の勾配降下（決定的）、checkpoint は JSON 文字列・ファイルで保存し、途中から再開できる。
// 学習データはこのモジュールに含めない。テストは合成データだけを使う。

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/risk_calibration.hpp"

namespace kadoka::othello {

// 3 出力の head の添字（badness は回帰、risk と collapse は 2 値の logistic）
inline constexpr std::size_t kDefensiveBadnessHead = 0;
inline constexpr std::size_t kDefensiveRiskHead = 1;
inline constexpr std::size_t kDefensiveCollapseHead = 2;
inline constexpr std::size_t kDefensiveHeadCount = 3;

// checkpoint の書式名（JSON の format 欄に書く）
inline constexpr std::string_view kDefensiveCheckpointFormat = "kadoka.defensive_model_checkpoint.v1";

/*
{
  "責務": { "DefensiveSample": "防御型 model の 1 例。特徴量と 3 つの目標（badness・risk・collapse）を保持する（#120）" },
  "フィールド": {
    "features": "特徴量（有限な値。長さは model の feature_size と一致すること）",
    "badness": "悪さの目標（0 以上 1 以下）",
    "risk": "危険かどうかの目標（true なら危険）",
    "collapse": "壊滅かどうかの目標（true なら壊滅）"
  },
  "補足": "合成データでは一様乱数から作る。実データの特徴量は #275・#276 で接続する"
}
*/
struct DefensiveSample {
    std::vector<double> features;
    double badness{0.0};
    bool risk{false};
    bool collapse{false};
};

/*
{
  "責務": { "DefensiveModel": "盤面サイズごとの防御型 model の重み・bias・校正器を保持する（#120）" },
  "フィールド": {
    "board_size": "盤面の一辺（6・8・10 のいずれか。盤面サイズごとに別の model を学習する方針）",
    "feature_size": "特徴量の長さ",
    "weights": "head ごとの重み（添字は kDefensive*Head。各 feature_size 個）",
    "bias": "head ごとの bias",
    "calibrators": "risk と collapse の Platt 校正器（badness は校正しない）"
  },
  "補足": "重みは 0 で初期化する。線形 model で損失が凸なので、初期値に依らず同じ入力なら同じ結果になる"
}
*/
struct DefensiveModel {
    std::size_t board_size{0};
    std::size_t feature_size{0};
    std::array<std::vector<double>, kDefensiveHeadCount> weights{};
    std::array<double, kDefensiveHeadCount> bias{};
    std::array<FittedCalibrator, kDefensiveHeadCount> calibrators{};
};

/*
{
  "責務": { "DefensiveOutput": "1 例に対する 3 出力（badness の値・risk と collapse の logit）を保持する（#120）" },
  "フィールド": {
    "badness": "悪さの予測値（線形の値をそのまま使う）",
    "risk_logit": "risk の logit",
    "collapse_logit": "collapse の logit"
  }
}
*/
struct DefensiveOutput {
    double badness{0.0};
    double risk_logit{0.0};
    double collapse_logit{0.0};
};

/*
{
  "責務": { "DefensiveTrainOptions": "防御型 model の学習設定（学習率・epoch 数・3 目標の損失の重み）を保持する（#120）" },
  "フィールド": {
    "learning_rate": "学習率（0 より大きく有限）",
    "epochs": "学習する epoch の総数（1 以上）。checkpoint の再開後も、この総数までを学習する",
    "badness_weight": "badness の二乗誤差の重み（0 以上で有限）",
    "risk_weight": "risk の二値交差エントロピーの重み（0 以上で有限）",
    "collapse_weight": "collapse の二値交差エントロピーの重み（0 以上で有限）"
  }
}
*/
struct DefensiveTrainOptions {
    double learning_rate{0.1};
    std::size_t epochs{100};
    double badness_weight{1.0};
    double risk_weight{1.0};
    double collapse_weight{1.0};
};

/*
{
  "責務": { "DefensiveCheckpoint": "学習の途中状態（次の epoch・重み・epoch ごとの損失・データと設定の指紋）を保持する（#120）" },
  "フィールド": {
    "next_epoch": "次に学習する epoch の番号（0 から始まる。epochs と同じなら学習完了）",
    "dataset_fingerprint": "学習例（特徴量と目標）の FNV-1a 64bit の指紋（16 進）。再開時に一致を確かめる",
    "config_fingerprint": "学習率と損失の重みの指紋（16 進）。epochs は含めない（総数を延ばして再開できるように）",
    "model": "途中の model",
    "epoch_loss": "epoch ごとの学習前の損失（next_epoch 個）"
  },
  "補足": "保存と読み込みは %.17g の文字列で行い、double の値をビット単位で戻す"
}
*/
struct DefensiveCheckpoint {
    std::size_t next_epoch{0};
    std::string dataset_fingerprint;
    std::string config_fingerprint;
    DefensiveModel model;
    std::vector<double> epoch_loss;
};

/*
{
  "責務": { "DefensiveSplit": "学習例を train と validation（holdout）に分けた結果を保持する（#120）" },
  "フィールド": {
    "train": "学習に使う例",
    "validation": "校正と評価に使う holdout の例（学習に使わない）"
  }
}
*/
struct DefensiveSplit {
    std::vector<DefensiveSample> train;
    std::vector<DefensiveSample> validation;
};

/*
{
  "責務": { "DefensiveConfusion": "2 値の目標に対する判定の混同行列と誤検出・見逃しの率を保持する（#120）" },
  "フィールド": {
    "true_positive": "危険（陽性）を陽性と判定した数",
    "false_positive": "危険でないのを陽性と判定した数（過剰防御）",
    "true_negative": "危険でないのを陰性と判定した数",
    "false_negative": "危険なのを陰性と判定した数（見逃し）",
    "false_positive_rate": "false_positive ÷ 危険でない例の数（分母が 0 なら 0）",
    "false_negative_rate": "false_negative ÷ 危険な例の数（分母が 0 なら 0）"
  }
}
*/
struct DefensiveConfusion {
    std::size_t true_positive{0};
    std::size_t false_positive{0};
    std::size_t true_negative{0};
    std::size_t false_negative{0};
    double false_positive_rate{0.0};
    double false_negative_rate{0.0};
};

/*
{
  "責務": { "DefensiveEvalReport": "holdout 上の 3 出力の評価結果を保持する（#120）" },
  "フィールド": {
    "example_count": "評価した例の数",
    "badness_mae": "badness の平均絶対誤差",
    "risk": "risk の混同行列（校正済み確率が閾値以上を陽性とする）",
    "collapse": "collapse の混同行列（校正済み確率が閾値以上を陽性とする）"
  }
}
*/
struct DefensiveEvalReport {
    std::size_t example_count{0};
    double badness_mae{0.0};
    DefensiveConfusion risk;
    DefensiveConfusion collapse;
};

/*
{
  "責務": { "make_synthetic_defensive_samples": "合成の防御型の例を決定的に作る。学習データは使わない（#120）" },
  "処理": [
    "SplitMix64 で隠れた真の重み（各 head・各特徴量）を [-1, 1) で作る",
    "特徴量を [-1, 1) の一様乱数で作る",
    "badness は真の線形値を logistic で 0〜1 に写し、小さい雑音を足して 0〜1 に収める",
    "risk は badness が 0.5 以上、collapse は badness が 0.8 以上を目標にする（一部の例は反転して雑音にする）"
  ],
  "引数": {
    "seed": "乱数の seed（同じ seed なら同じ例）",
    "count": "作る例の数（1 以上）",
    "feature_size": "特徴量の長さ（1 以上）"
  },
  "戻り値": { "vector<DefensiveSample>": "作った例" },
  "エラー": { "invalid_argument": "count か feature_size が 0 の時" }
}
*/
[[nodiscard]] std::vector<DefensiveSample> make_synthetic_defensive_samples(
    std::uint64_t seed,
    std::size_t count,
    std::size_t feature_size);

/*
{
  "責務": { "split_defensive_samples": "例を seed で決定的に並べ替え、validation_fraction の割合を holdout に分ける（#120）" },
  "処理": [
    "SplitMix64 の seed による Fisher-Yates で例の順を決める",
    "先頭から validation の件数（切り捨て）を holdout に、残りを train にする"
  ],
  "引数": {
    "samples": "分ける例（1 件以上）",
    "seed": "並べ替えの seed",
    "validation_fraction": "holdout の割合（0 より大きく 1 未満）"
  },
  "戻り値": { "DefensiveSplit": "train と validation。両方とも 1 件以上になる" },
  "エラー": { "invalid_argument": "例が空、割合が範囲外、または両方の件数を 1 以上にできない時" }
}
*/
[[nodiscard]] DefensiveSplit split_defensive_samples(
    const std::vector<DefensiveSample>& samples,
    std::uint64_t seed,
    double validation_fraction);

/*
{
  "責務": { "init_defensive_model": "盤面サイズと特徴量の長さから、重みが 0 の未学習 model を作る（#120）" },
  "引数": {
    "board_size": "盤面の一辺（6・8・10 のいずれか）",
    "feature_size": "特徴量の長さ（1 以上）"
  },
  "戻り値": { "DefensiveModel": "重みと bias が 0 で、校正器が恒等に近い model" },
  "エラー": { "invalid_argument": "盤面サイズが 6・8・10 以外、または feature_size が 0 の時" }
}
*/
[[nodiscard]] DefensiveModel init_defensive_model(std::size_t board_size, std::size_t feature_size);

/*
{
  "責務": { "forward_defensive": "1 例の特徴量から 3 出力を計算する（校正前）（#120）" },
  "引数": {
    "model": "重みを持つ model",
    "features": "特徴量（model の feature_size と同じ長さ）"
  },
  "戻り値": { "DefensiveOutput": "badness の値と risk・collapse の logit" },
  "エラー": { "invalid_argument": "特徴量の長さが違う時" }
}
*/
[[nodiscard]] DefensiveOutput forward_defensive(const DefensiveModel& model, const std::vector<double>& features);

/*
{
  "責務": { "defensive_loss": "例の集合に対する損失（3 目標の重み付き平均）を計算する（#120）" },
  "処理": [
    "badness は (予測 − 目標)² の平均、risk と collapse は二値交差エントロピーの平均（logit から数値的に計算）",
    "3 つを重みで足す"
  ],
  "引数": {
    "model": "評価する model",
    "samples": "例（空は不可）",
    "options": "損失の重み"
  },
  "戻り値": { "double": "損失（有限）" },
  "エラー": { "invalid_argument": "例が空・特徴量の長さが違う時" }
}
*/
[[nodiscard]] double defensive_loss(
    const DefensiveModel& model,
    const std::vector<DefensiveSample>& samples,
    const DefensiveTrainOptions& options);

/*
{
  "責務": { "start_defensive_checkpoint": "学習例と設定から、0 epoch 目の checkpoint を作る（#120）" },
  "処理": [
    "init_defensive_model で model を作る",
    "学習例と設定の指紋を作る",
    "next_epoch は 0、epoch_loss は空"
  ],
  "引数": {
    "train": "学習例（空は不可。特徴量の長さは全例で同じ）",
    "options": "学習設定",
    "board_size": "盤面の一辺（6・8・10 のいずれか）"
  },
  "戻り値": { "DefensiveCheckpoint": "0 epoch 目の checkpoint" },
  "エラー": { "invalid_argument": "例が空・長さが不一致・設定や盤面サイズが不正な時" }
}
*/
[[nodiscard]] DefensiveCheckpoint start_defensive_checkpoint(
    const std::vector<DefensiveSample>& train,
    const DefensiveTrainOptions& options,
    std::size_t board_size);

/*
{
  "責務": { "advance_defensive_training": "checkpoint から until_epoch 未満の epoch を全例の勾配降下で進める（#120）" },
  "処理": [
    "checkpoint の指紋と、渡された学習例・設定の指紋が一致するか確かめる（違えば拒否する）",
    "next_epoch から until_epoch − 1 まで、各 epoch で学習前の損失を記録してから勾配の 1 歩を進める",
    "同じ入力から同じ手順で進むため、途中で保存して再開しても結果は一度に進めた場合と一致する"
  ],
  "引数": {
    "checkpoint": "途中状態（書き換えて返す）",
    "train": "学習例（checkpoint を作った時と同じであること）",
    "options": "学習設定（checkpoint を作った時と同じ学習率・損失の重みであること）",
    "until_epoch": "この epoch の直前まで進める（options.epochs 以下であること）"
  },
  "戻り値": { "DefensiveCheckpoint": "進めた後の checkpoint" },
  "副作用": "引数の checkpoint を書き換える",
  "エラー": { "invalid_argument": "指紋が一致しない・until_epoch が範囲外・損失や重みが有限でなくなった時" }
}
*/
[[nodiscard]] DefensiveCheckpoint advance_defensive_training(
    DefensiveCheckpoint checkpoint,
    const std::vector<DefensiveSample>& train,
    const DefensiveTrainOptions& options,
    std::size_t until_epoch);

/*
{
  "責務": { "calibrate_defensive_model": "validation の例で risk と collapse の Platt 校正器を fit する（#120）" },
  "処理": [
    "各例の logit をシグモイドで 0〜1 の校正前確率にする（両端は 1e-6 で挟む）",
    "fit_calibrator（Platt）で risk と collapse の校正器を作り、model に入れる"
  ],
  "引数": {
    "model": "校正する model（校正器を書き換える）",
    "validation": "校正に使う例（holdout。学習に使わない）。両方の正例と負例を含むことが望ましい"
  },
  "副作用": "model の calibrators を書き換える",
  "エラー": { "invalid_argument": "例が空、または特徴量の長さが違う時" }
}
*/
void calibrate_defensive_model(DefensiveModel& model, const std::vector<DefensiveSample>& validation);

/*
{
  "責務": { "evaluate_defensive_model": "例の集合で badness の誤差と risk・collapse の誤検出・見逃しを数える（#120）" },
  "処理": [
    "badness は予測値と目標の絶対誤差の平均",
    "risk と collapse は校正済み確率が threshold 以上なら陽性とし、混同行列と率を作る"
  ],
  "引数": {
    "model": "評価する model（校正済み）",
    "samples": "評価する例（holdout を渡す）",
    "threshold": "陽性と判定する校正済み確率の閾値（0 以上 1 以下）"
  },
  "戻り値": { "DefensiveEvalReport": "評価結果" },
  "エラー": { "invalid_argument": "例が空、閾値が範囲外、または特徴量の長さが違う時" }
}
*/
[[nodiscard]] DefensiveEvalReport evaluate_defensive_model(
    const DefensiveModel& model,
    const std::vector<DefensiveSample>& samples,
    double threshold);

/*
{
  "責務": { "defensive_checkpoint_to_json": "checkpoint を JSON 文字列にする。数値は %.17g で書き、読み戻すと同じ double になる（#120）" },
  "引数": { "checkpoint": "保存する checkpoint（有限な値だけを含むこと）" },
  "戻り値": { "string": "JSON 文字列" },
  "エラー": { "invalid_argument": "非有限な値を含む時" }
}
*/
[[nodiscard]] std::string defensive_checkpoint_to_json(const DefensiveCheckpoint& checkpoint);

/*
{
  "責務": { "defensive_checkpoint_from_json": "defensive_checkpoint_to_json の出力を読み、checkpoint を戻す（#120）" },
  "処理": ["parse_json_strict で読み、format・各項目の型と長さを検査する"],
  "引数": { "text": "JSON 文字列" },
  "戻り値": { "DefensiveCheckpoint": "読んだ checkpoint" },
  "エラー": { "invalid_argument": "JSON として不正・format が違う・項目の長さや型が違う時" }
}
*/
[[nodiscard]] DefensiveCheckpoint defensive_checkpoint_from_json(std::string_view text);

/*
{
  "責務": { "save_defensive_checkpoint": "checkpoint をファイルへ書く（#120）" },
  "引数": {
    "path": "書き出し先（親ディレクトリは存在すること）",
    "checkpoint": "保存する checkpoint"
  },
  "副作用": "path のファイルを上書きする",
  "エラー": { "runtime_error": "書き込めない時", "invalid_argument": "非有限な値を含む時" }
}
*/
void save_defensive_checkpoint(const std::string& path, const DefensiveCheckpoint& checkpoint);

/*
{
  "責務": { "load_defensive_checkpoint": "save_defensive_checkpoint で書いたファイルを読む（#120）" },
  "引数": { "path": "読み込むファイル" },
  "戻り値": { "DefensiveCheckpoint": "読んだ checkpoint" },
  "エラー": { "runtime_error": "読めない時", "invalid_argument": "内容が不正な時" }
}
*/
[[nodiscard]] DefensiveCheckpoint load_defensive_checkpoint(const std::string& path);

}  // namespace kadoka::othello
