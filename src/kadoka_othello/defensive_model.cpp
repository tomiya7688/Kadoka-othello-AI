#include "kadoka_othello/defensive_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kadoka_othello/json_escape.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "simple_learning/rng.hpp"

namespace kadoka::othello {

namespace {

// 盤面サイズの方針（6・8・10 だけを扱い、サイズごとに別の model を学習する）
bool is_supported_board_size(std::size_t board_size) {
    return board_size == 6 || board_size == 8 || board_size == 10;
}

/*
{
  "責務": { "require_finite": "値が有限であることを確かめ、そうでなければ invalid_argument を投げる（#120）" },
  "引数": {
    "value": "確かめる値",
    "what": "項目名（エラー文に使う）"
  },
  "副作用": "有限でなければ例外を投げる"
}
*/
void require_finite(double value, const char* what) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(what) + " must be finite");
    }
}

/*
{
  "責務": { "validate_options": "学習設定が学習できる値かを確かめる（#120）" },
  "処理": [
    "学習率は 0 より大きく有限",
    "損失の重みは 0 以上で有限",
    "epochs は 1 以上"
  ],
  "引数": { "options": "確かめる学習設定" },
  "エラー": { "invalid_argument": "範囲外の値がある時" }
}
*/
void validate_options(const DefensiveTrainOptions& options) {
    if (!(options.learning_rate > 0.0)) {
        throw std::invalid_argument("learning_rate must be positive");
    }
    require_finite(options.learning_rate, "learning_rate");
    if (options.epochs < 1) {
        throw std::invalid_argument("epochs must be at least 1");
    }
    for (const double weight : {options.badness_weight, options.risk_weight, options.collapse_weight}) {
        if (!(weight >= 0.0)) {
            throw std::invalid_argument("loss weights must be non-negative");
        }
        require_finite(weight, "loss weight");
    }
}

/*
{
  "責務": { "validate_samples": "学習例の長さと値を確かめる（#120）" },
  "処理": [
    "例が 1 件以上で、特徴量の長さが全例で同じ",
    "特徴量と badness は有限で、badness は 0 以上 1 以下"
  ],
  "引数": { "samples": "確かめる例" },
  "戻り値": { "size_t": "特徴量の長さ" },
  "エラー": { "invalid_argument": "例が空・長さが不一致・値が範囲外の時" }
}
*/
std::size_t validate_samples(const std::vector<DefensiveSample>& samples) {
    if (samples.empty()) {
        throw std::invalid_argument("samples must not be empty");
    }
    const std::size_t feature_size = samples.front().features.size();
    if (feature_size == 0) {
        throw std::invalid_argument("features must not be empty");
    }
    for (const DefensiveSample& sample : samples) {
        if (sample.features.size() != feature_size) {
            throw std::invalid_argument("feature sizes must match");
        }
        for (const double value : sample.features) {
            require_finite(value, "feature");
        }
        require_finite(sample.badness, "badness");
        if (sample.badness < 0.0 || sample.badness > 1.0) {
            throw std::invalid_argument("badness must be within [0, 1]");
        }
    }
    return feature_size;
}

/*
{
  "責務": { "sigmoid": "logit をシグモイドで 0〜1 の確率へ写す（#120）" },
  "引数": { "logit": "実数の logit" },
  "戻り値": { "double": "0 より大きく 1 未満の確率（大きい負の値でも 0 にならない側は数値的に安定な式で求める）" }
}
*/
double sigmoid(double logit) {
    // 正負で式を分け、exp のオーバーフローを避ける
    if (logit >= 0.0) {
        return 1.0 / (1.0 + std::exp(-logit));
    }
    const double e = std::exp(logit);
    return e / (1.0 + e);
}

/*
{
  "責務": { "softplus": "log(1 + exp(z)) を溢れずに計算する（#120）" },
  "引数": { "z": "実数" },
  "戻り値": { "double": "log(1 + exp(z))" }
}
*/
double softplus(double z) {
    return std::max(z, 0.0) + std::log1p(std::exp(-std::fabs(z)));
}

/*
{
  "責務": { "bit_pattern": "double をビット列として 64bit の整数で返す（指紋に使う）（#120）" },
  "引数": { "value": "変換する値" },
  "戻り値": { "uint64": "値のビット列" }
}
*/
std::uint64_t bit_pattern(double value) {
    std::uint64_t bits = 0;
    static_assert(sizeof(bits) == sizeof(value), "double must be 64-bit");
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

/*
{
  "責務": { "Fnv1a": "FNV-1a 64bit のハッシュを 64bit の値の列に対して作る（指紋に使う）（#120）" },
  "フィールド": { "hash": "現在のハッシュ値（初期値は FNV の offset basis）" },
  "補足": "処理系に依存しない。値はバイト列ではなく 64bit の値ごとに混ぜる"
}
*/
struct Fnv1a {
    std::uint64_t hash{0xCBF29CE484222325ULL};

    // 64bit の値を 1 つ混ぜる
    void add(std::uint64_t value) noexcept {
        for (int shift = 0; shift < 64; shift += 8) {
            hash ^= (value >> shift) & 0xFFU;
            hash *= 0x100000001B3ULL;
        }
    }

    // 16 桁の 16 進文字列を返す
    [[nodiscard]] std::string hex() const {
        char buffer[17];
        std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(hash));
        return std::string(buffer);
    }
};

/*
{
  "責務": { "dataset_fingerprint": "学習例（特徴量と 3 目標）の指紋を作る（#120）" },
  "引数": { "samples": "指紋を作る例" },
  "戻り値": { "string": "16 進の指紋" }
}
*/
std::string dataset_fingerprint(const std::vector<DefensiveSample>& samples) {
    Fnv1a fnv;
    fnv.add(samples.size());
    for (const DefensiveSample& sample : samples) {
        fnv.add(sample.features.size());
        for (const double value : sample.features) {
            fnv.add(bit_pattern(value));
        }
        fnv.add(bit_pattern(sample.badness));
        fnv.add(sample.risk ? 1U : 0U);
        fnv.add(sample.collapse ? 1U : 0U);
    }
    return fnv.hex();
}

/*
{
  "責務": { "config_fingerprint": "学習率と損失の重みの指紋を作る。epochs は含めない（#120）" },
  "引数": { "options": "指紋を作る学習設定" },
  "戻り値": { "string": "16 進の指紋" }
}
*/
std::string config_fingerprint(const DefensiveTrainOptions& options) {
    Fnv1a fnv;
    fnv.add(bit_pattern(options.learning_rate));
    fnv.add(bit_pattern(options.badness_weight));
    fnv.add(bit_pattern(options.risk_weight));
    fnv.add(bit_pattern(options.collapse_weight));
    return fnv.hex();
}

/*
{
  "責務": { "Gradients": "全例の損失の勾配（head ごとの重みと bias）を保持する（#120）" },
  "フィールド": {
    "weights": "head ごとの重みの勾配",
    "bias": "head ごとの bias の勾配"
  }
}
*/
struct Gradients {
    std::array<std::vector<double>, kDefensiveHeadCount> weights{};
    std::array<double, kDefensiveHeadCount> bias{};
};

/*
{
  "責務": { "loss_and_gradients": "全例に対する損失と勾配を 1 回の走査で求める（#120）" },
  "処理": [
    "各例の 3 出力を計算し、badness の二乗誤差と risk・collapse の二値交差エントロピーを重みつきで足す",
    "各 head の勾配は (出力 − 目標) に特徴量を掛けて平均する（logistic は σ(z) − y）",
    "損失の定義は defensive_loss と同じ"
  ],
  "引数": {
    "model": "評価する model（書き換えない）",
    "samples": "例（空は不可）",
    "options": "損失の重み",
    "gradients": "勾配の出力先（大きさを揃えて上書きする）"
  },
  "戻り値": { "double": "損失" },
  "副作用": "gradients を上書きする"
}
*/
double loss_and_gradients(
    const DefensiveModel& model,
    const std::vector<DefensiveSample>& samples,
    const DefensiveTrainOptions& options,
    Gradients& gradients) {
    const std::size_t feature_size = model.feature_size;
    for (std::size_t head = 0; head < kDefensiveHeadCount; ++head) {
        gradients.weights[head].assign(feature_size, 0.0);
        gradients.bias[head] = 0.0;
    }
    const double inv_n = 1.0 / static_cast<double>(samples.size());
    double badness_loss = 0.0;
    double risk_loss = 0.0;
    double collapse_loss = 0.0;
    for (const DefensiveSample& sample : samples) {
        const DefensiveOutput out = forward_defensive(model, sample.features);
        // badness は二乗誤差、勾配は 2 (予測 − 目標) / n
        const double error = out.badness - sample.badness;
        badness_loss += error * error * inv_n;
        const double badness_grad = options.badness_weight * 2.0 * error * inv_n;
        // risk と collapse は二値交差エントロピー（logit の形）、勾配は σ(z) − y
        const double risk_target = sample.risk ? 1.0 : 0.0;
        const double collapse_target = sample.collapse ? 1.0 : 0.0;
        risk_loss += (sample.risk ? softplus(-out.risk_logit) : softplus(out.risk_logit)) * inv_n;
        collapse_loss += (sample.collapse ? softplus(-out.collapse_logit) : softplus(out.collapse_logit)) * inv_n;
        const double risk_grad = options.risk_weight * (sigmoid(out.risk_logit) - risk_target) * inv_n;
        const double collapse_grad = options.collapse_weight * (sigmoid(out.collapse_logit) - collapse_target) * inv_n;
        const std::array<double, kDefensiveHeadCount> head_grad{badness_grad, risk_grad, collapse_grad};
        for (std::size_t head = 0; head < kDefensiveHeadCount; ++head) {
            for (std::size_t j = 0; j < feature_size; ++j) {
                gradients.weights[head][j] += head_grad[head] * sample.features[j];
            }
            gradients.bias[head] += head_grad[head];
        }
    }
    return options.badness_weight * badness_loss + options.risk_weight * risk_loss +
           options.collapse_weight * collapse_loss;
}

/*
{
  "責務": { "check_model_finite": "model の重み・bias・校正器が有限かを確かめる（#120）" },
  "引数": { "model": "確かめる model" },
  "エラー": { "invalid_argument": "非有限な値を含む時（学習が発散したことを示す）" }
}
*/
void check_model_finite(const DefensiveModel& model) {
    for (std::size_t head = 0; head < kDefensiveHeadCount; ++head) {
        for (const double w : model.weights[head]) {
            require_finite(w, "weight");
        }
        require_finite(model.bias[head], "bias");
    }
}

/*
{
  "責務": { "format_double": "double を読み戻すと同じ値になる %.17g の文字列にする（#120）" },
  "引数": { "value": "書く有限な値" },
  "戻り値": { "string": "数値の文字列" }
}
*/
std::string format_double(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return std::string(buffer);
}

/*
{
  "責務": { "calibrator_method_key": "校正方式を checkpoint の文字列へ写す。Platt 以外は対応しない（#120）" },
  "引数": { "method": "校正方式" },
  "戻り値": { "string": "\"platt\"" },
  "エラー": { "invalid_argument": "Platt 以外の時（checkpoint に保存できない）" }
}
*/
std::string calibrator_method_key(RiskCalibrationMethod method) {
    if (method != RiskCalibrationMethod::kPlatt) {
        throw std::invalid_argument("only platt calibrators can be saved in a checkpoint");
    }
    return "platt";
}

}  // namespace

/*
{
  "責務": { "make_synthetic_defensive_samples": "合成の防御型の例を決定的に作る。学習データは使わない（#120）" },
  "処理": [
    "SplitMix64 で隠れた真の badness の重みを [-1, 1) で作る",
    "特徴量を [-1, 1) で作り、真の線形値をシグモイドで 0〜1 に写し、小さい雑音を足して 0〜1 に収める",
    "risk は badness が 0.5 以上、collapse は 0.8 以上を目標にし、5% の例だけ反転させる"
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
std::vector<DefensiveSample> make_synthetic_defensive_samples(
    std::uint64_t seed,
    std::size_t count,
    std::size_t feature_size) {
    if (count == 0 || feature_size == 0) {
        throw std::invalid_argument("count and feature_size must be positive");
    }
    simple_learning::SplitMix64 rng{seed};
    // 隠れた真の重み（badness の線形値の係数）
    std::vector<double> truth(feature_size);
    for (double& w : truth) {
        w = 2.0 * rng.next_unit() - 1.0;
    }
    std::vector<DefensiveSample> samples;
    samples.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        DefensiveSample sample;
        sample.features.resize(feature_size);
        double linear = 0.0;
        for (std::size_t j = 0; j < feature_size; ++j) {
            sample.features[j] = 2.0 * rng.next_unit() - 1.0;
            linear += truth[j] * sample.features[j];
        }
        // 雑音は ±0.02。0〜1 の外へ出ないように挟む
        const double noise = 0.02 * (2.0 * rng.next_unit() - 1.0);
        sample.badness = std::clamp(sigmoid(linear) + noise, 0.0, 1.0);
        // 目標は badness から決める。5% の例だけ反転させて雑音にする
        const bool flip_risk = rng.next_unit() < 0.05;
        const bool flip_collapse = rng.next_unit() < 0.05;
        sample.risk = (sample.badness >= 0.5) != flip_risk;
        sample.collapse = (sample.badness >= 0.8) != flip_collapse;
        samples.push_back(std::move(sample));
    }
    return samples;
}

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
DefensiveSplit split_defensive_samples(
    const std::vector<DefensiveSample>& samples,
    std::uint64_t seed,
    double validation_fraction) {
    validate_samples(samples);
    if (!(validation_fraction > 0.0 && validation_fraction < 1.0)) {
        throw std::invalid_argument("validation_fraction must be within (0, 1)");
    }
    std::vector<std::size_t> order(samples.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    simple_learning::SplitMix64 rng{seed};
    for (std::size_t i = order.size() - 1; i > 0; --i) {
        std::swap(order[i], order[rng.next_index(i + 1)]);
    }
    const auto validation_count = static_cast<std::size_t>(
        std::floor(static_cast<double>(samples.size()) * validation_fraction));
    if (validation_count == 0 || validation_count >= samples.size()) {
        throw std::invalid_argument("split must leave at least one example on each side");
    }
    DefensiveSplit split;
    for (std::size_t i = 0; i < order.size(); ++i) {
        const DefensiveSample& sample = samples[order[i]];
        if (i < validation_count) {
            split.validation.push_back(sample);
        } else {
            split.train.push_back(sample);
        }
    }
    return split;
}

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
DefensiveModel init_defensive_model(std::size_t board_size, std::size_t feature_size) {
    if (!is_supported_board_size(board_size)) {
        throw std::invalid_argument("board_size must be 6, 8 or 10");
    }
    if (feature_size == 0) {
        throw std::invalid_argument("feature_size must be positive");
    }
    DefensiveModel model;
    model.board_size = board_size;
    model.feature_size = feature_size;
    for (std::size_t head = 0; head < kDefensiveHeadCount; ++head) {
        model.weights[head].assign(feature_size, 0.0);
        model.bias[head] = 0.0;
        // Platt の既定値（slope 1・intercept 0）は恒等に近い写像
        model.calibrators[head] = FittedCalibrator{};
    }
    return model;
}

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
DefensiveOutput forward_defensive(const DefensiveModel& model, const std::vector<double>& features) {
    if (features.size() != model.feature_size) {
        throw std::invalid_argument("feature size does not match the model");
    }
    std::array<double, kDefensiveHeadCount> linear{};
    for (std::size_t head = 0; head < kDefensiveHeadCount; ++head) {
        double sum = model.bias[head];
        for (std::size_t j = 0; j < features.size(); ++j) {
            sum += model.weights[head][j] * features[j];
        }
        linear[head] = sum;
    }
    DefensiveOutput out;
    out.badness = linear[kDefensiveBadnessHead];
    out.risk_logit = linear[kDefensiveRiskHead];
    out.collapse_logit = linear[kDefensiveCollapseHead];
    return out;
}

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
double defensive_loss(
    const DefensiveModel& model,
    const std::vector<DefensiveSample>& samples,
    const DefensiveTrainOptions& options) {
    if (validate_samples(samples) != model.feature_size) {
        throw std::invalid_argument("feature size does not match the model");
    }
    Gradients unused;
    return loss_and_gradients(model, samples, options, unused);
}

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
DefensiveCheckpoint start_defensive_checkpoint(
    const std::vector<DefensiveSample>& train,
    const DefensiveTrainOptions& options,
    std::size_t board_size) {
    const std::size_t feature_size = validate_samples(train);
    validate_options(options);
    DefensiveCheckpoint checkpoint;
    checkpoint.model = init_defensive_model(board_size, feature_size);
    checkpoint.next_epoch = 0;
    checkpoint.dataset_fingerprint = dataset_fingerprint(train);
    checkpoint.config_fingerprint = config_fingerprint(options);
    return checkpoint;
}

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
DefensiveCheckpoint advance_defensive_training(
    DefensiveCheckpoint checkpoint,
    const std::vector<DefensiveSample>& train,
    const DefensiveTrainOptions& options,
    std::size_t until_epoch) {
    const std::size_t feature_size = validate_samples(train);
    validate_options(options);
    if (feature_size != checkpoint.model.feature_size) {
        throw std::invalid_argument("checkpoint feature size does not match the data");
    }
    if (checkpoint.dataset_fingerprint != dataset_fingerprint(train)) {
        throw std::invalid_argument("checkpoint dataset fingerprint does not match");
    }
    if (checkpoint.config_fingerprint != config_fingerprint(options)) {
        throw std::invalid_argument("checkpoint config fingerprint does not match");
    }
    if (until_epoch < checkpoint.next_epoch || until_epoch > options.epochs) {
        throw std::invalid_argument("until_epoch must be between next_epoch and epochs");
    }
    Gradients gradients;
    for (std::size_t epoch = checkpoint.next_epoch; epoch < until_epoch; ++epoch) {
        // 学習前の重みで損失を記録してから、同じ走査で得た勾配で 1 歩進める
        const double loss = loss_and_gradients(checkpoint.model, train, options, gradients);
        require_finite(loss, "loss");
        checkpoint.epoch_loss.push_back(loss);
        for (std::size_t head = 0; head < kDefensiveHeadCount; ++head) {
            for (std::size_t j = 0; j < feature_size; ++j) {
                checkpoint.model.weights[head][j] -= options.learning_rate * gradients.weights[head][j];
            }
            checkpoint.model.bias[head] -= options.learning_rate * gradients.bias[head];
        }
        check_model_finite(checkpoint.model);
        checkpoint.next_epoch = epoch + 1;
    }
    return checkpoint;
}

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
void calibrate_defensive_model(DefensiveModel& model, const std::vector<DefensiveSample>& validation) {
    if (validate_samples(validation) != model.feature_size) {
        throw std::invalid_argument("feature size does not match the model");
    }
    constexpr double kEdge = 1e-6;
    std::vector<double> raw;
    std::vector<bool> risk_label;
    std::vector<bool> collapse_label;
    raw.reserve(validation.size());
    for (const DefensiveSample& sample : validation) {
        const DefensiveOutput out = forward_defensive(model, sample.features);
        raw.push_back(std::clamp(sigmoid(out.risk_logit), kEdge, 1.0 - kEdge));
        risk_label.push_back(sample.risk);
        collapse_label.push_back(sample.collapse);
    }
    // risk と collapse は別の logit を持つので、校正前確率の列も head ごとに作り直す
    model.calibrators[kDefensiveRiskHead] =
        fit_calibrator(raw, risk_label, RiskCalibrationMethod::kPlatt);
    raw.clear();
    for (const DefensiveSample& sample : validation) {
        const DefensiveOutput out = forward_defensive(model, sample.features);
        raw.push_back(std::clamp(sigmoid(out.collapse_logit), kEdge, 1.0 - kEdge));
    }
    model.calibrators[kDefensiveCollapseHead] =
        fit_calibrator(raw, collapse_label, RiskCalibrationMethod::kPlatt);
}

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
DefensiveEvalReport evaluate_defensive_model(
    const DefensiveModel& model,
    const std::vector<DefensiveSample>& samples,
    double threshold) {
    if (validate_samples(samples) != model.feature_size) {
        throw std::invalid_argument("feature size does not match the model");
    }
    if (!(threshold >= 0.0 && threshold <= 1.0)) {
        throw std::invalid_argument("threshold must be within [0, 1]");
    }
    constexpr double kEdge = 1e-6;
    DefensiveEvalReport report;
    report.example_count = samples.size();
    double abs_error_sum = 0.0;
    for (const DefensiveSample& sample : samples) {
        const DefensiveOutput out = forward_defensive(model, sample.features);
        abs_error_sum += std::fabs(out.badness - sample.badness);
        // 校正済み確率を作り、閾値以上を陽性とする
        const double risk_p = apply_fitted_calibrator(
            model.calibrators[kDefensiveRiskHead], std::clamp(sigmoid(out.risk_logit), kEdge, 1.0 - kEdge));
        const double collapse_p = apply_fitted_calibrator(
            model.calibrators[kDefensiveCollapseHead], std::clamp(sigmoid(out.collapse_logit), kEdge, 1.0 - kEdge));
        const bool risk_pred = risk_p >= threshold;
        const bool collapse_pred = collapse_p >= threshold;
        if (sample.risk) {
            (risk_pred ? report.risk.true_positive : report.risk.false_negative) += 1;
        } else {
            (risk_pred ? report.risk.false_positive : report.risk.true_negative) += 1;
        }
        if (sample.collapse) {
            (collapse_pred ? report.collapse.true_positive : report.collapse.false_negative) += 1;
        } else {
            (collapse_pred ? report.collapse.false_positive : report.collapse.true_negative) += 1;
        }
    }
    report.badness_mae = abs_error_sum / static_cast<double>(samples.size());
    for (DefensiveConfusion* confusion : {&report.risk, &report.collapse}) {
        const std::size_t negatives = confusion->false_positive + confusion->true_negative;
        const std::size_t positives = confusion->true_positive + confusion->false_negative;
        confusion->false_positive_rate =
            negatives == 0 ? 0.0 : static_cast<double>(confusion->false_positive) / static_cast<double>(negatives);
        confusion->false_negative_rate =
            positives == 0 ? 0.0 : static_cast<double>(confusion->false_negative) / static_cast<double>(positives);
    }
    return report;
}

/*
{
  "責務": { "defensive_checkpoint_to_json": "checkpoint を JSON 文字列にする。数値は %.17g で書き、読み戻すと同じ double になる（#120）" },
  "引数": { "checkpoint": "保存する checkpoint（有限な値だけを含むこと）" },
  "戻り値": { "string": "JSON 文字列" },
  "エラー": { "invalid_argument": "非有限な値を含む時、または Platt 以外の校正器を含む時" }
}
*/
std::string defensive_checkpoint_to_json(const DefensiveCheckpoint& checkpoint) {
    const DefensiveModel& model = checkpoint.model;
    std::ostringstream out;
    out << "{\n";
    out << "  \"format\": " << json_quote(kDefensiveCheckpointFormat) << ",\n";
    out << "  \"next_epoch\": " << checkpoint.next_epoch << ",\n";
    out << "  \"dataset_fingerprint\": " << json_quote(checkpoint.dataset_fingerprint) << ",\n";
    out << "  \"config_fingerprint\": " << json_quote(checkpoint.config_fingerprint) << ",\n";
    out << "  \"board_size\": " << model.board_size << ",\n";
    out << "  \"feature_size\": " << model.feature_size << ",\n";
    out << "  \"weights\": [";
    for (std::size_t head = 0; head < kDefensiveHeadCount; ++head) {
        out << (head == 0 ? "" : ", ") << "[";
        for (std::size_t j = 0; j < model.weights[head].size(); ++j) {
            require_finite(model.weights[head][j], "weight");
            out << (j == 0 ? "" : ", ") << format_double(model.weights[head][j]);
        }
        out << "]";
    }
    out << "],\n";
    out << "  \"bias\": [";
    for (std::size_t head = 0; head < kDefensiveHeadCount; ++head) {
        require_finite(model.bias[head], "bias");
        out << (head == 0 ? "" : ", ") << format_double(model.bias[head]);
    }
    out << "],\n";
    out << "  \"calibrators\": [";
    for (std::size_t head = 0; head < kDefensiveHeadCount; ++head) {
        const FittedCalibrator& cal = model.calibrators[head];
        require_finite(cal.slope, "slope");
        require_finite(cal.intercept, "intercept");
        out << (head == 0 ? "" : ", ") << "{\"method\": " << json_quote(calibrator_method_key(cal.method))
            << ", \"slope\": " << format_double(cal.slope)
            << ", \"intercept\": " << format_double(cal.intercept)
            << ", \"fit_count\": " << cal.fit_count << "}";
    }
    out << "],\n";
    out << "  \"epoch_loss\": [";
    for (std::size_t i = 0; i < checkpoint.epoch_loss.size(); ++i) {
        require_finite(checkpoint.epoch_loss[i], "epoch_loss");
        out << (i == 0 ? "" : ", ") << format_double(checkpoint.epoch_loss[i]);
    }
    out << "]\n";
    out << "}\n";
    return out.str();
}

/*
{
  "責務": { "defensive_checkpoint_from_json": "defensive_checkpoint_to_json の出力を読み、checkpoint を戻す（#120）" },
  "処理": ["parse_json_strict で読み、format・各項目の型と長さを検査する"],
  "引数": { "text": "JSON 文字列" },
  "戻り値": { "DefensiveCheckpoint": "読んだ checkpoint" },
  "エラー": { "invalid_argument": "JSON として不正・format が違う・項目の長さや型が違う時" }
}
*/
DefensiveCheckpoint defensive_checkpoint_from_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (json_string_of(json_member(root, "format"), "format") != kDefensiveCheckpointFormat) {
        throw std::invalid_argument("unknown defensive checkpoint format");
    }
    DefensiveCheckpoint checkpoint;
    checkpoint.next_epoch = static_cast<std::size_t>(json_uint64(json_member(root, "next_epoch"), "next_epoch"));
    checkpoint.dataset_fingerprint = json_string_of(json_member(root, "dataset_fingerprint"), "dataset_fingerprint");
    checkpoint.config_fingerprint = json_string_of(json_member(root, "config_fingerprint"), "config_fingerprint");
    DefensiveModel& model = checkpoint.model;
    model.board_size = static_cast<std::size_t>(json_uint64(json_member(root, "board_size"), "board_size"));
    model.feature_size = static_cast<std::size_t>(json_uint64(json_member(root, "feature_size"), "feature_size"));
    if (!is_supported_board_size(model.board_size) || model.feature_size == 0) {
        throw std::invalid_argument("checkpoint board_size or feature_size is invalid");
    }
    const auto& weights = json_array_of(json_member(root, "weights"), "weights");
    const auto& bias = json_array_of(json_member(root, "bias"), "bias");
    const auto& calibrators = json_array_of(json_member(root, "calibrators"), "calibrators");
    if (weights.size() != kDefensiveHeadCount || bias.size() != kDefensiveHeadCount ||
        calibrators.size() != kDefensiveHeadCount) {
        throw std::invalid_argument("checkpoint must hold three heads");
    }
    for (std::size_t head = 0; head < kDefensiveHeadCount; ++head) {
        const auto& row = json_array_of(weights[head], "weights row");
        if (row.size() != model.feature_size) {
            throw std::invalid_argument("checkpoint weight length does not match feature_size");
        }
        for (const JsonValue& value : row) {
            model.weights[head].push_back(json_number_of(value, "weight"));
        }
        model.bias[head] = json_number_of(bias[head], "bias");
        const JsonValue& cal = calibrators[head];
        if (json_string_of(json_member(cal, "method"), "method") != "platt") {
            throw std::invalid_argument("checkpoint calibrator must be platt");
        }
        FittedCalibrator fitted;
        fitted.method = RiskCalibrationMethod::kPlatt;
        fitted.slope = json_number_of(json_member(cal, "slope"), "slope");
        fitted.intercept = json_number_of(json_member(cal, "intercept"), "intercept");
        fitted.fit_count = static_cast<std::size_t>(json_uint64(json_member(cal, "fit_count"), "fit_count"));
        model.calibrators[head] = fitted;
    }
    for (const JsonValue& value : json_array_of(json_member(root, "epoch_loss"), "epoch_loss")) {
        checkpoint.epoch_loss.push_back(json_number_of(value, "epoch_loss"));
    }
    if (checkpoint.epoch_loss.size() != checkpoint.next_epoch) {
        throw std::invalid_argument("epoch_loss length must equal next_epoch");
    }
    return checkpoint;
}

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
void save_defensive_checkpoint(const std::string& path, const DefensiveCheckpoint& checkpoint) {
    const std::string text = defensive_checkpoint_to_json(checkpoint);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        throw std::runtime_error("cannot open checkpoint for writing: " + path);
    }
    file << text;
    file.close();
    if (!file) {
        throw std::runtime_error("cannot write checkpoint: " + path);
    }
}

/*
{
  "責務": { "load_defensive_checkpoint": "save_defensive_checkpoint で書いたファイルを読む（#120）" },
  "引数": { "path": "読み込むファイル" },
  "戻り値": { "DefensiveCheckpoint": "読んだ checkpoint" },
  "エラー": { "runtime_error": "読めない時", "invalid_argument": "内容が不正な時" }
}
*/
DefensiveCheckpoint load_defensive_checkpoint(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("cannot open checkpoint: " + path);
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return defensive_checkpoint_from_json(buffer.str());
}

}  // namespace kadoka::othello
