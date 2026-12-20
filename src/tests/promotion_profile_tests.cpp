#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

#include "kadoka_othello/promotion.hpp"

using namespace kadoka::othello;

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

// 基準となる有効なプロファイルを返す。各テストは任意の閾値だけを書き換える
PromotionProfile base_profile() {
    PromotionProfile profile;
    profile.profile_id = "test-profile";
    profile.board_sizes = {8};
    return profile;
}

// 閾値を設定したプロファイルが register_profile で拒否されることを確認する
void expect_rejected(
    const char* label,
    const std::function<void(PromotionThresholds&)>& mutate) {
    PromotionProfile profile = base_profile();
    mutate(profile.thresholds);
    ChampionRegistry registry;
    try {
        registry.register_profile(profile);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(std::string("expected rejection: ") + label);
}

// 閾値を設定したプロファイルが register_profile で受理されることを確認する
void expect_accepted(
    const char* label,
    const std::function<void(PromotionThresholds&)>& mutate) {
    PromotionProfile profile = base_profile();
    mutate(profile.thresholds);
    ChampionRegistry registry;
    try {
        registry.register_profile(profile);
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(
            std::string("expected acceptance: ") + label + ": " +
            error.what());
    }
}

// 0..1 の率系閾値について、NaN/Inf/範囲外を拒否し境界値を受理する
void check_unit_threshold(
    const char* label,
    const std::function<std::optional<double>&(PromotionThresholds&)>& field) {
    expect_rejected(label, [&](PromotionThresholds& t) { field(t) = kNaN; });
    expect_rejected(label, [&](PromotionThresholds& t) { field(t) = kInf; });
    expect_rejected(label, [&](PromotionThresholds& t) { field(t) = -kInf; });
    expect_rejected(label, [&](PromotionThresholds& t) { field(t) = -0.0001; });
    expect_rejected(label, [&](PromotionThresholds& t) { field(t) = 1.0001; });
    expect_accepted(label, [&](PromotionThresholds& t) { field(t) = 0.0; });
    expect_accepted(label, [&](PromotionThresholds& t) { field(t) = 1.0; });
}

// 非負の性能値閾値について、NaN/Inf/負値を拒否し0以上を受理する
void check_non_negative_threshold(
    const char* label,
    const std::function<std::optional<double>&(PromotionThresholds&)>& field) {
    expect_rejected(label, [&](PromotionThresholds& t) { field(t) = kNaN; });
    expect_rejected(label, [&](PromotionThresholds& t) { field(t) = kInf; });
    expect_rejected(label, [&](PromotionThresholds& t) { field(t) = -kInf; });
    expect_rejected(label, [&](PromotionThresholds& t) { field(t) = -1.0; });
    expect_accepted(label, [&](PromotionThresholds& t) { field(t) = 0.0; });
    expect_accepted(label, [&](PromotionThresholds& t) { field(t) = 12345.0; });
}

// 符号に制約のない閾値について、NaN/Infを拒否し負値を含む有限値を受理する
void check_finite_threshold(
    const char* label,
    const std::function<std::optional<double>&(PromotionThresholds&)>& field) {
    expect_rejected(label, [&](PromotionThresholds& t) { field(t) = kNaN; });
    expect_rejected(label, [&](PromotionThresholds& t) { field(t) = kInf; });
    expect_rejected(label, [&](PromotionThresholds& t) { field(t) = -kInf; });
    expect_accepted(label, [&](PromotionThresholds& t) { field(t) = -3.5; });
    expect_accepted(label, [&](PromotionThresholds& t) { field(t) = 0.0; });
}

// 既定値（未設定）のプロファイルは受理されることを確認する
void test_unset_optional_thresholds_are_accepted() {
    expect_accepted("defaults", [](PromotionThresholds&) {});
}

// 各 optional 閾値の finite/値域検証を確認する
void test_optional_thresholds_are_domain_checked() {
    check_finite_threshold("min_rating_delta", [](PromotionThresholds& t) -> std::optional<double>& {
        return t.min_rating_delta;
    });
    check_finite_threshold("min_average_disc_difference", [](PromotionThresholds& t) -> std::optional<double>& {
        return t.min_average_disc_difference;
    });
    check_non_negative_threshold("max_average_think_us", [](PromotionThresholds& t) -> std::optional<double>& {
        return t.max_average_think_us;
    });
    check_non_negative_threshold("min_nodes_per_second", [](PromotionThresholds& t) -> std::optional<double>& {
        return t.min_nodes_per_second;
    });
    check_non_negative_threshold("min_simulations_per_second", [](PromotionThresholds& t) -> std::optional<double>& {
        return t.min_simulations_per_second;
    });
    check_unit_threshold("min_opening_out_score", [](PromotionThresholds& t) -> std::optional<double>& {
        return t.min_opening_out_score;
    });
    check_unit_threshold("min_difficult_midgame_score", [](PromotionThresholds& t) -> std::optional<double>& {
        return t.min_difficult_midgame_score;
    });
    check_unit_threshold("min_exact_endgame_accuracy", [](PromotionThresholds& t) -> std::optional<double>& {
        return t.min_exact_endgame_accuracy;
    });
    check_unit_threshold("max_major_blunder_rate", [](PromotionThresholds& t) -> std::optional<double>& {
        return t.max_major_blunder_rate;
    });
}

// NaN閾値で decide_promotion が受理されず、評価前に拒否されることを確認する
void test_nan_threshold_cannot_bypass_decision() {
    PromotionProfile profile = base_profile();
    profile.thresholds.max_major_blunder_rate = kNaN;
    ModelGeneration candidate;
    candidate.generation_id = "candidate";
    candidate.profile_id = profile.profile_id;
    PromotionEvaluation evaluation;
    evaluation.profile_id = profile.profile_id;
    evaluation.candidate_generation_id = candidate.generation_id;
    try {
        (void)decide_promotion(profile, candidate, evaluation);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("NaN threshold was not rejected before evaluation");
}

}  // namespace

int main() {
    try {
        test_unset_optional_thresholds_are_accepted();
        test_optional_thresholds_are_domain_checked();
        test_nan_threshold_cannot_bypass_decision();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "promotion profile tests: OK\n";
    return 0;
}
