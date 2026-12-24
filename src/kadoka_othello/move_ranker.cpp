#include "kadoka_othello/move_ranker.hpp"

#include "kadoka_othello/family_split.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <numeric>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::othello::move_ranker {

namespace {

using FeatureVector = std::array<double, kRankerFeatureCount>;
using Matrix = std::array<std::array<double, kRankerFeatureCount>, kRankerFeatureCount>;

// 固定重み baseline の係数。順序は RankerFeature と同じ（#165）
constexpr FeatureVector kFixedFusionWeights{-0.4, -0.2, -0.3, 0.1, -0.2, 0.05, 0.1, 0.0};

// 標準偏差がこれ未満の feature は定数とみなし、scale を 1 にする
constexpr double kMinScale = 1e-12;

/*
{
  "責務": { "require_finite": "値が有限であることを確かめ、違えば例外にする" },
  "引数": { "value": "検査する値", "what": "エラーに出す名前" },
  "エラー": { "std::invalid_argument": "NaN または無限大の時" }
}
*/
void require_finite(double value, const char* what) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(what) + " は有限な値でなければなりません");
    }
}

/*
{
  "責務": { "json_number": "有限な double を JSON の数値の文字列にする" },
  "引数": { "value": "有限な値" },
  "戻り値": { "string": "%.17g の表記" }
}
*/
std::string json_number(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return std::string(buffer);
}

/*
{
  "責務": { "solve_linear_system": "正方行列の連立一次方程式 A x = b を部分ピボット付き Gauss 消去法で解く" },
  "処理": [
    "各列で絶対値最大の行を選んで入れ替える",
    "その列より下の行から消去し、最後に後退代入する"
  ],
  "引数": { "a": "係数行列（ridge の場合は正定値）", "b": "右辺" },
  "戻り値": { "FeatureVector": "解 x" },
  "エラー": { "std::invalid_argument": "ピボットがほぼ 0 の時（解けない）" }
}
*/
FeatureVector solve_linear_system(Matrix a, FeatureVector b) {
    constexpr std::size_t n = kRankerFeatureCount;
    for (std::size_t col = 0; col < n; ++col) {
        std::size_t pivot = col;
        for (std::size_t row = col + 1; row < n; ++row) {
            if (std::fabs(a[row][col]) > std::fabs(a[pivot][col])) {
                pivot = row;
            }
        }
        if (std::fabs(a[pivot][col]) < kMinScale) {
            throw std::invalid_argument("連立方程式の係数行列が特異です");
        }
        std::swap(a[pivot], a[col]);
        std::swap(b[pivot], b[col]);
        for (std::size_t row = col + 1; row < n; ++row) {
            const double factor = a[row][col] / a[col][col];
            for (std::size_t k = col; k < n; ++k) {
                a[row][k] -= factor * a[col][k];
            }
            b[row] -= factor * b[col];
        }
    }
    FeatureVector x{};
    for (std::size_t i = n; i-- > 0;) {
        double sum = b[i];
        for (std::size_t k = i + 1; k < n; ++k) {
            sum -= a[i][k] * x[k];
        }
        x[i] = sum / a[i][i];
    }
    return x;
}

/*
{
  "責務": { "normalize_features": "feature を学習時の平均と標準偏差で正規化する" },
  "引数": { "features": "raw の feature", "model": "平均と標準偏差を持つ予測器" },
  "戻り値": { "FeatureVector": "正規化した feature" },
  "副作用": "なし"
}
*/
FeatureVector normalize_features(const FeatureVector& features, const RegretModel& model) {
    FeatureVector z{};
    for (std::size_t j = 0; j < kRankerFeatureCount; ++j) {
        z[j] = (features[j] - model.feature_mean[j]) / model.feature_scale[j];
    }
    return z;
}

}  // namespace

std::string ranker_feature_name(RankerFeature feature) {
    switch (feature) {
        case RankerFeature::HandcraftedScore:
            return "handcrafted_score";
        case RankerFeature::PolicyPrior:
            return "policy_prior";
        case RankerFeature::LearnedValue:
            return "learned_value";
        case RankerFeature::ModelUncertainty:
            return "model_uncertainty";
        case RankerFeature::McWinRate:
            return "mc_win_rate";
        case RankerFeature::McVariance:
            return "mc_variance";
        case RankerFeature::ComponentDisagreement:
            return "component_disagreement";
        case RankerFeature::EmptiesRatio:
            return "empties_ratio";
    }
    throw std::invalid_argument("未知の feature です");
}

void validate_ranker_record(const RankerRecord& record) {
    for (double value : record.features) {
        require_finite(value, "feature");
    }
    require_finite(record.regret, "regret");
    if (record.regret < 0.0) {
        throw std::invalid_argument("regret は 0 以上でなければなりません");
    }
}

RankerGroupSplit split_records_by_group(const std::vector<RankerRecord>& records,
                                        std::uint64_t seed,
                                        std::uint32_t holdout_permille) {
    std::vector<std::uint64_t> group_ids;
    group_ids.reserve(records.size());
    for (const RankerRecord& record : records) {
        group_ids.push_back(record.group_id);
    }
    FamilySplitRule rule;
    rule.seed = seed;
    rule.validation_permille = holdout_permille;
    const std::vector<FamilySplitSide> sides = assign_family_splits(group_ids, rule);

    RankerGroupSplit split;
    for (std::size_t i = 0; i < records.size(); ++i) {
        if (sides[i] == FamilySplitSide::Validation) {
            split.holdout.push_back(records[i]);
        } else {
            split.train.push_back(records[i]);
        }
    }
    return split;
}

RegretModel fit_regret_model(const std::vector<RankerRecord>& train, const RegretFitOptions& options) {
    if (train.empty()) {
        throw std::invalid_argument("学習記録が空です");
    }
    if (!(options.ridge_lambda > 0.0) || !std::isfinite(options.ridge_lambda)) {
        throw std::invalid_argument("ridge_lambda は 0 より大きい有限な値でなければなりません");
    }
    for (const RankerRecord& record : train) {
        validate_ranker_record(record);
    }

    const double n = static_cast<double>(train.size());
    RegretModel model;
    model.train_size = train.size();

    // feature ごとの平均と標準偏差
    for (const RankerRecord& record : train) {
        for (std::size_t j = 0; j < kRankerFeatureCount; ++j) {
            model.feature_mean[j] += record.features[j] / n;
        }
    }
    FeatureVector variance{};
    for (const RankerRecord& record : train) {
        for (std::size_t j = 0; j < kRankerFeatureCount; ++j) {
            const double d = record.features[j] - model.feature_mean[j];
            variance[j] += d * d / n;
        }
    }
    for (std::size_t j = 0; j < kRankerFeatureCount; ++j) {
        const double sd = std::sqrt(variance[j]);
        model.feature_scale[j] = sd < kMinScale ? 1.0 : sd;
    }

    // regret の平均を bias にし、中心化した regret を正規化 feature で回帰する
    for (const RankerRecord& record : train) {
        model.bias += record.regret / n;
    }
    Matrix gram{};
    FeatureVector rhs{};
    for (const RankerRecord& record : train) {
        const FeatureVector z = normalize_features(record.features, model);
        const double y = record.regret - model.bias;
        for (std::size_t i = 0; i < kRankerFeatureCount; ++i) {
            rhs[i] += z[i] * y;
            for (std::size_t k = 0; k < kRankerFeatureCount; ++k) {
                gram[i][k] += z[i] * z[k];
            }
        }
    }
    for (std::size_t i = 0; i < kRankerFeatureCount; ++i) {
        gram[i][i] += options.ridge_lambda;
    }
    model.weights = solve_linear_system(gram, rhs);

    // 学習記録上の RMSE を residual_scale にする（0 の時は 1）
    double squared = 0.0;
    for (const RankerRecord& record : train) {
        const double error = predict_regret(model, record.features) - record.regret;
        squared += error * error;
    }
    const double rmse = std::sqrt(squared / n);
    model.residual_scale = rmse > 0.0 ? rmse : 1.0;
    return model;
}

double predict_regret(const RegretModel& model, const FeatureVector& features) {
    const FeatureVector z = normalize_features(features, model);
    double value = model.bias;
    for (std::size_t j = 0; j < kRankerFeatureCount; ++j) {
        value += model.weights[j] * z[j];
    }
    return value;
}

double fixed_fusion_score(const FeatureVector& features) {
    double value = 0.0;
    for (std::size_t j = 0; j < kRankerFeatureCount; ++j) {
        value += kFixedFusionWeights[j] * features[j];
    }
    return value;
}

CalibrationCurve calibration_curve(const std::vector<double>& predicted,
                                   const std::vector<double>& observed,
                                   std::size_t bin_count) {
    if (predicted.size() != observed.size()) {
        throw std::invalid_argument("予測と実測の長さが違います");
    }
    if (predicted.empty()) {
        throw std::invalid_argument("calibration の記録が空です");
    }
    if (bin_count == 0) {
        throw std::invalid_argument("bin_count は 1 以上でなければなりません");
    }
    for (std::size_t i = 0; i < predicted.size(); ++i) {
        require_finite(predicted[i], "予測値");
        require_finite(observed[i], "実測値");
    }

    std::vector<std::size_t> order(predicted.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(),
                     [&predicted](std::size_t a, std::size_t b) { return predicted[a] < predicted[b]; });

    const std::size_t n = predicted.size();
    const std::size_t bins = std::min(bin_count, n);
    CalibrationCurve curve;
    for (std::size_t bin = 0; bin < bins; ++bin) {
        // 件数が等しくなるように区間の境界を決める
        const std::size_t begin = bin * n / bins;
        const std::size_t end = (bin + 1) * n / bins;
        CalibrationBin row;
        row.count = end - begin;
        for (std::size_t k = begin; k < end; ++k) {
            row.mean_predicted += predicted[order[k]];
            row.mean_observed += observed[order[k]];
        }
        row.mean_predicted /= static_cast<double>(row.count);
        row.mean_observed /= static_cast<double>(row.count);
        curve.expected_calibration_error +=
            static_cast<double>(row.count) / static_cast<double>(n) *
            std::fabs(row.mean_predicted - row.mean_observed);
        curve.bins.push_back(row);
    }
    return curve;
}

double group_confidence(const std::vector<double>& predicted, double residual_scale) {
    if (predicted.empty()) {
        throw std::invalid_argument("候補が空です");
    }
    if (!(residual_scale > 0.0) || !std::isfinite(residual_scale)) {
        throw std::invalid_argument("residual_scale は 0 より大きい有限な値でなければなりません");
    }
    for (double value : predicted) {
        require_finite(value, "予測 regret");
    }
    if (predicted.size() == 1) {
        return 1.0;
    }
    std::vector<double> sorted = predicted;
    std::partial_sort(sorted.begin(), sorted.begin() + 2, sorted.end());
    const double gap = sorted[1] - sorted[0];
    const double confidence = gap / (gap + residual_scale);
    return std::clamp(confidence, 0.0, 1.0);
}

RouteAction route_by_confidence(double confidence, std::size_t empties, const RoutingThresholds& thresholds) {
    const bool bad_range = !(thresholds.low_confidence >= 0.0 && thresholds.high_confidence <= 1.0);
    if (bad_range || thresholds.low_confidence > thresholds.high_confidence) {
        throw std::invalid_argument("閾値は 0〜1 の範囲で、low_confidence は high_confidence 以下でなければなりません");
    }
    require_finite(confidence, "confidence");
    if (confidence >= thresholds.high_confidence) {
        return RouteAction::CheapPath;
    }
    if (confidence >= thresholds.low_confidence) {
        return RouteAction::SelectiveMc;
    }
    if (empties <= thresholds.exact_handoff_max_empties) {
        return RouteAction::ExactHandoff;
    }
    return RouteAction::DeepVerification;
}

GroupSelectionReport evaluate_selection(const std::vector<RankerRecord>& records,
                                        const std::function<double(const RankerRecord&)>& score) {
    // group_id の昇順に候補をまとめる
    std::map<std::uint64_t, std::vector<const RankerRecord*>> groups;
    for (const RankerRecord& record : records) {
        groups[record.group_id].push_back(&record);
    }

    GroupSelectionReport report;
    double regret_sum = 0.0;
    std::size_t top1 = 0;
    for (const auto& entry : groups) {
        const RankerRecord* chosen = nullptr;
        double best = 0.0;
        for (const RankerRecord* candidate : entry.second) {
            const double value = score(*candidate);
            if (chosen == nullptr || value < best) {
                chosen = candidate;
                best = value;
            }
        }
        regret_sum += chosen->regret;
        if (chosen->regret <= 0.0) {
            ++top1;
        }
        ++report.groups;
    }
    if (report.groups > 0) {
        const double groups_count = static_cast<double>(report.groups);
        report.mean_chosen_regret = regret_sum / groups_count;
        report.top1_agreement = static_cast<double>(top1) / groups_count;
    }
    return report;
}

double holdout_mae(const RegretModel& model, const std::vector<RankerRecord>& records) {
    if (records.empty()) {
        throw std::invalid_argument("holdout 記録が空です");
    }
    double sum = 0.0;
    for (const RankerRecord& record : records) {
        sum += std::fabs(predict_regret(model, record.features) - record.regret);
    }
    return sum / static_cast<double>(records.size());
}

FeatureAblation ablate_feature(const std::vector<RankerRecord>& train,
                               const std::vector<RankerRecord>& holdout,
                               RankerFeature feature,
                               const RegretFitOptions& options) {
    if (holdout.empty()) {
        throw std::invalid_argument("holdout 記録が空です");
    }
    const std::size_t index = static_cast<std::size_t>(feature);
    FeatureAblation result;
    result.feature = feature;
    result.holdout_mae_full = holdout_mae(fit_regret_model(train, options), holdout);

    // 対象 feature を学習と holdout の両方で 0 にし、学習し直す
    std::vector<RankerRecord> train_without = train;
    std::vector<RankerRecord> holdout_without = holdout;
    for (RankerRecord& record : train_without) {
        record.features[index] = 0.0;
    }
    for (RankerRecord& record : holdout_without) {
        record.features[index] = 0.0;
    }
    result.holdout_mae_without = holdout_mae(fit_regret_model(train_without, options), holdout_without);
    result.mae_increase = result.holdout_mae_without - result.holdout_mae_full;
    return result;
}

std::string ranker_record_to_json(const RankerRecord& record) {
    validate_ranker_record(record);
    std::string json = "{";
    json += "\"format\":\"" + std::string(kRankerRecordFormat) + "\"";
    json += ",\"group_id\":" + std::to_string(record.group_id);
    json += ",\"move\":[" + std::to_string(record.move.row) + "," + std::to_string(record.move.col) + "]";
    json += ",\"features\":{";
    for (std::size_t j = 0; j < kRankerFeatureCount; ++j) {
        if (j > 0) {
            json += ",";
        }
        json += "\"" + ranker_feature_name(static_cast<RankerFeature>(j)) + "\":" + json_number(record.features[j]);
    }
    json += "}";
    json += ",\"regret\":" + json_number(record.regret);
    json += ",\"source\":" + std::to_string(static_cast<int>(record.source));
    json += "}";
    return json;
}

}  // namespace kadoka::othello::move_ranker
