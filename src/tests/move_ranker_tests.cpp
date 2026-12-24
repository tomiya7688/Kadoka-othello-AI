#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/move_ranker.hpp"
#include "kadoka_othello/types.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::move_ranker;

namespace {

/*
{
  "責務": { "make_synthetic_records": "合成データだけで候補手の記録を作る（学習データは使わない）" },
  "処理": [
    "group ごとに 4〜6 手の候補を作り、feature を一様乱数で決める",
    "真の regret を 0.5・f0 + 0.4・f3 + 0.1・f6 + 小さな雑音とし、group の最小値を引いて最善手を 0 にする",
    "f0（handcrafted）は固定重みとは逆向きに効くため、固定 fusion は悪い手を選びやすい"
  ],
  "引数": { "groups": "局面数", "seed": "乱数の seed" },
  "戻り値": { "vector<RankerRecord>": "合成の記録" },
  "副作用": "なし"
}
*/
std::vector<RankerRecord> make_synthetic_records(std::size_t groups, std::uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::normal_distribution<double> noise(0.0, 0.02);
    std::vector<RankerRecord> records;
    for (std::size_t g = 0; g < groups; ++g) {
        const std::size_t count = 4 + static_cast<std::size_t>(rng() % 3);
        std::vector<RankerRecord> group;
        double best = 1e9;
        for (std::size_t i = 0; i < count; ++i) {
            RankerRecord record;
            record.group_id = static_cast<std::uint64_t>(g);
            record.move = Position{i, g % 8};
            for (double& value : record.features) {
                value = unit(rng);
            }
            const double truth = 0.5 * record.features[0] + 0.4 * record.features[3] +
                                 0.1 * record.features[6] + noise(rng);
            record.regret = truth;
            best = std::min(best, truth);
            group.push_back(record);
        }
        for (RankerRecord& record : group) {
            record.regret = std::max(0.0, record.regret - best);
            records.push_back(record);
        }
    }
    return records;
}

/*
{
  "責務": { "expect_throw": "関数が std::invalid_argument を投げることを確かめる" },
  "引数": { "fn": "呼ぶ関数" },
  "戻り値": { "bool": "invalid_argument が出た時 true" }
}
*/
bool expect_throw(const std::function<void()>& fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

void test_validate_rejects_bad_records() {
    RankerRecord ok;
    ok.regret = 0.1;
    KADOKA_REQUIRE(!expect_throw([&] { (void)validate_ranker_record(ok); }));

    RankerRecord negative = ok;
    negative.regret = -0.1;
    KADOKA_REQUIRE(expect_throw([&] { (void)validate_ranker_record(negative); }));

    RankerRecord nan_feature = ok;
    nan_feature.features[2] = std::nan("");
    KADOKA_REQUIRE(expect_throw([&] { (void)validate_ranker_record(nan_feature); }));

    RankerRecord infinite_regret = ok;
    infinite_regret.regret = HUGE_VAL;
    KADOKA_REQUIRE(expect_throw([&] { (void)validate_ranker_record(infinite_regret); }));
}

void test_group_split_keeps_groups_together() {
    const std::vector<RankerRecord> records = make_synthetic_records(120, 7);
    const RankerGroupSplit split = split_records_by_group(records, 11, 250);
    KADOKA_REQUIRE(!split.train.empty());
    KADOKA_REQUIRE(!split.holdout.empty());
    KADOKA_REQUIRE(split.train.size() + split.holdout.size() == records.size());

    // 同じ group が train と holdout の両方に現れてはならない（leakage 防止）
    std::set<std::uint64_t> train_groups;
    for (const RankerRecord& record : split.train) {
        train_groups.insert(record.group_id);
    }
    for (const RankerRecord& record : split.holdout) {
        KADOKA_REQUIRE(train_groups.count(record.group_id) == 0);
    }

    // seed が同じなら分割は同じ
    const RankerGroupSplit again = split_records_by_group(records, 11, 250);
    KADOKA_REQUIRE(again.holdout.size() == split.holdout.size());
    for (std::size_t i = 0; i < split.holdout.size(); ++i) {
        KADOKA_REQUIRE(again.holdout[i].group_id == split.holdout[i].group_id);
    }

    KADOKA_REQUIRE(expect_throw([&] { (void)split_records_by_group(records, 11, 1001); }));
}

void test_fit_beats_constant_on_holdout() {
    const std::vector<RankerRecord> records = make_synthetic_records(300, 21);
    const RankerGroupSplit split = split_records_by_group(records, 3, 300);
    const RegretModel model = fit_regret_model(split.train, RegretFitOptions{1.0});
    KADOKA_REQUIRE(model.train_size == split.train.size());
    KADOKA_REQUIRE(model.residual_scale > 0.0);

    // 定数（学習の regret 平均）で予測した時の holdout の誤差
    double constant_mae = 0.0;
    for (const RankerRecord& record : split.holdout) {
        constant_mae += std::fabs(model.bias - record.regret);
    }
    constant_mae /= static_cast<double>(split.holdout.size());
    KADOKA_REQUIRE(holdout_mae(model, split.holdout) < constant_mae);
}

void test_learned_selection_beats_fixed_fusion() {
    const std::vector<RankerRecord> records = make_synthetic_records(300, 21);
    const RankerGroupSplit split = split_records_by_group(records, 3, 300);
    const RegretModel model = fit_regret_model(split.train, RegretFitOptions{1.0});

    const GroupSelectionReport learned = evaluate_selection(
        split.holdout, [&model](const RankerRecord& r) { return predict_regret(model, r.features); });
    const GroupSelectionReport fixed = evaluate_selection(
        split.holdout, [](const RankerRecord& r) { return fixed_fusion_score(r.features); });

    KADOKA_REQUIRE(learned.groups == fixed.groups);
    KADOKA_REQUIRE(learned.groups > 0);
    KADOKA_REQUIRE(learned.mean_chosen_regret < fixed.mean_chosen_regret);
    KADOKA_REQUIRE(learned.top1_agreement >= fixed.top1_agreement);
}

void test_calibration_curve_shape() {
    std::vector<double> predicted;
    std::vector<double> observed;
    for (int i = 0; i < 100; ++i) {
        predicted.push_back(static_cast<double>(i) / 100.0);
        observed.push_back(static_cast<double>(i) / 100.0);
    }
    const CalibrationCurve perfect = calibration_curve(predicted, observed, 10);
    KADOKA_REQUIRE(perfect.bins.size() == 10);
    std::size_t total = 0;
    for (const CalibrationBin& bin : perfect.bins) {
        total += bin.count;
    }
    KADOKA_REQUIRE(total == 100);
    KADOKA_REQUIRE(perfect.expected_calibration_error < 1e-12);

    // 予測を 0.2 ずらすと ECE はおおむね 0.2
    std::vector<double> shifted = observed;
    for (double& value : shifted) {
        value += 0.2;
    }
    const CalibrationCurve off = calibration_curve(predicted, shifted, 10);
    KADOKA_REQUIRE(std::fabs(off.expected_calibration_error - 0.2) < 1e-9);

    // bin_count が件数より多い時は件数に合わせる
    KADOKA_REQUIRE(calibration_curve({0.1, 0.2}, {0.1, 0.2}, 50).bins.size() == 2);
    KADOKA_REQUIRE(expect_throw([&] { (void)calibration_curve({0.1}, {0.1, 0.2}, 2); }));
    KADOKA_REQUIRE(expect_throw([&] { (void)calibration_curve({}, {}, 2); }));
    KADOKA_REQUIRE(expect_throw([&] { (void)calibration_curve({0.1}, {0.1}, 0); }));
}

void test_confidence_and_routing() {
    KADOKA_REQUIRE(std::fabs(group_confidence({0.3}, 0.1) - 1.0) < 1e-12);
    // 差が大きいほど信頼度が高い
    const double close = group_confidence({0.10, 0.11, 0.5}, 0.1);
    const double apart = group_confidence({0.10, 0.60, 0.5}, 0.1);
    KADOKA_REQUIRE(apart > close);
    KADOKA_REQUIRE(close >= 0.0 && apart <= 1.0);
    KADOKA_REQUIRE(expect_throw([&] { (void)group_confidence({}, 0.1); }));
    KADOKA_REQUIRE(expect_throw([&] { (void)group_confidence({0.1, 0.2}, 0.0); }));

    const RoutingThresholds thresholds;
    KADOKA_REQUIRE(route_by_confidence(0.95, 40, thresholds) == RouteAction::CheapPath);
    KADOKA_REQUIRE(route_by_confidence(0.5, 40, thresholds) == RouteAction::SelectiveMc);
    KADOKA_REQUIRE(route_by_confidence(0.1, 10, thresholds) == RouteAction::ExactHandoff);
    KADOKA_REQUIRE(route_by_confidence(0.1, 40, thresholds) == RouteAction::DeepVerification);

    RoutingThresholds broken;
    broken.low_confidence = 0.9;
    KADOKA_REQUIRE(expect_throw([&] { (void)route_by_confidence(0.5, 10, broken); }));
}

void test_ablation_finds_informative_feature() {
    const std::vector<RankerRecord> records = make_synthetic_records(300, 21);
    const RankerGroupSplit split = split_records_by_group(records, 3, 300);
    const RegretFitOptions options{1.0};

    // f0 は真の regret に効き、f1（policy_prior）は効かない
    const FeatureAblation informative =
        ablate_feature(split.train, split.holdout, RankerFeature::HandcraftedScore, options);
    const FeatureAblation noise =
        ablate_feature(split.train, split.holdout, RankerFeature::PolicyPrior, options);
    // 合成データでは効く feature で約 0.04、効かない feature で 1e-3 未満になることを確かめた（閾値は両者の間に置く）
    KADOKA_REQUIRE(informative.mae_increase > 0.02);
    KADOKA_REQUIRE(std::fabs(noise.mae_increase) < 1e-3);
    KADOKA_REQUIRE(std::fabs(noise.mae_increase) < informative.mae_increase);
    KADOKA_REQUIRE(informative.feature == RankerFeature::HandcraftedScore);
}

void test_fit_rejects_bad_input() {
    const std::vector<RankerRecord> records = make_synthetic_records(10, 5);
    KADOKA_REQUIRE(expect_throw([&] { (void)fit_regret_model({}, RegretFitOptions{1.0}); }));
    KADOKA_REQUIRE(expect_throw([&] { (void)fit_regret_model(records, RegretFitOptions{0.0}); }));
    KADOKA_REQUIRE(expect_throw([&] { (void)holdout_mae(RegretModel{}, {}); }));
}

void test_fixed_score_and_names() {
    std::array<double, kRankerFeatureCount> unit{};
    unit[static_cast<std::size_t>(RankerFeature::LearnedValue)] = 1.0;
    KADOKA_REQUIRE(std::fabs(fixed_fusion_score(unit) + 0.3) < 1e-12);
    KADOKA_REQUIRE(ranker_feature_name(RankerFeature::LearnedValue) == "learned_value");
    KADOKA_REQUIRE(ranker_feature_name(RankerFeature::EmptiesRatio) == "empties_ratio");
}

void test_record_json_has_schema_fields() {
    RankerRecord record;
    record.group_id = 9;
    record.move = Position{2, 3};
    record.features[0] = 0.5;
    record.regret = 0.25;
    record.source = TargetSource::StrongSearch;
    const std::string json = ranker_record_to_json(record);
    KADOKA_REQUIRE(json.find("\"format\":\"kadoka.move_ranker_record.v1\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"group_id\":9") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"move\":[2,3]") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"handcrafted_score\":0.5") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"regret\":0.25") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"source\":1") != std::string::npos);
}

}  // namespace

int main() {
    try {
        test_validate_rejects_bad_records();
        test_group_split_keeps_groups_together();
        test_fit_beats_constant_on_holdout();
        test_learned_selection_beats_fixed_fusion();
        test_calibration_curve_shape();
        test_confidence_and_routing();
        test_ablation_finds_informative_feature();
        test_fit_rejects_bad_input();
        test_fixed_score_and_names();
        test_record_json_has_schema_fields();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "move ranker tests: OK\n";
    return 0;
}
