#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "kadoka_othello/confidence.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

ConfidenceSample make_high_confidence_sample() {
    ConfidenceSample sample;
    sample.game_id = "game-high";
    sample.ply = 30;
    sample.board_size = 8;
    sample.factors.set(
        confidence_factor::kSourceRatingDeviation, 0.0);
    sample.factors.set(confidence_factor::kSearchDepth, 30.0);
    sample.factors.set(confidence_factor::kNodes, 500000.0);
    sample.factors.set(
        confidence_factor::kSimulations, 50000.0);
    sample.factors.set(
        confidence_factor::kTopCandidateGap, 3.0);
    sample.factors.set(
        confidence_factor::kPolicyEntropy, 0.0);
    sample.factors.set(
        confidence_factor::kMultiAiMoveDisagreement, 0.0);
    sample.factors.set(
        confidence_factor::kMultiAiValueDisagreement, 0.0);
    sample.factors.set(
        confidence_factor::kMonteCarloVariance, 0.0);
    sample.factors.set(
        confidence_factor::kExactEndgameAgreement, 1.0);
    sample.factors.set(
        confidence_factor::kResultConsistency, 1.0);
    return sample;
}

ConfidenceSample make_low_confidence_sample() {
    ConfidenceSample sample;
    sample.game_id = "game-low";
    sample.ply = 30;
    sample.board_size = 8;
    sample.factors.set(
        confidence_factor::kSourceRatingDeviation, 350.0);
    sample.factors.set(confidence_factor::kSearchDepth, 0.0);
    sample.factors.set(confidence_factor::kNodes, 0.0);
    sample.factors.set(
        confidence_factor::kSimulations, 0.0);
    sample.factors.set(
        confidence_factor::kTopCandidateGap, 0.0);
    sample.factors.set(
        confidence_factor::kPolicyEntropy, 1.0);
    sample.factors.set(
        confidence_factor::kMultiAiMoveDisagreement, 1.0);
    sample.factors.set(
        confidence_factor::kMultiAiValueDisagreement, 1.0);
    sample.factors.set(
        confidence_factor::kEvalModelDisagreement, 1.0);
    sample.factors.set(
        confidence_factor::kMonteCarloVariance, 1.0);
    sample.factors.set(
        confidence_factor::kResultConsistency, 0.0);
    return sample;
}

void test_factor_round_trip() {
    ConfidenceSample sample;
    sample.game_id = "01ARZ3NDEKTSV4RRFFQ69G5FAV";
    sample.ply = 21;
    sample.board_size = 10;
    sample.factors.set(confidence_factor::kNodes, 12345.0);
    sample.factors.set(
        confidence_factor::kMonteCarloVariance, 0.125);
    sample.factors.set("future_custom_factor", 7.5);

    const std::string json = confidence_sample_to_json(sample);
    const ConfidenceSample parsed =
        parse_confidence_sample_json(json);

    KADOKA_REQUIRE(parsed.game_id == sample.game_id);
    KADOKA_REQUIRE(parsed.ply == 21);
    KADOKA_REQUIRE(parsed.board_size == 10);
    KADOKA_REQUIRE(
        parsed.factors.get(confidence_factor::kNodes) ==
        std::optional<double>{12345.0});
    KADOKA_REQUIRE(
        parsed.factors.get("future_custom_factor") ==
        std::optional<double>{7.5});
}

void test_statistical_helpers() {
    const double uniform_entropy =
        normalized_policy_entropy({1.0, 1.0, 1.0, 1.0});
    KADOKA_REQUIRE(uniform_entropy > 0.999);

    const double certain_entropy =
        normalized_policy_entropy({1.0, 0.0, 0.0, 0.0});
    KADOKA_REQUIRE(certain_entropy < 0.001);

    const double move_split = move_disagreement({
        Position{2, 3},
        Position{2, 3},
        Position{3, 2},
        Position{4, 5},
    });
    KADOKA_REQUIRE(
        move_split > 0.49 && move_split < 0.51);

    const double value_split =
        value_disagreement_stddev({1.0, 2.0, 3.0});
    KADOKA_REQUIRE(value_split > 0.8);

    const double variance = sample_variance({1.0, 2.0, 3.0});
    KADOKA_REQUIRE(
        variance > 0.999 && variance < 1.001);
}

void test_baseline_confidence_and_exact_endgame() {
    BaselineConfidenceCalculator calculator;
    const auto parameters = default_confidence_board_parameters();

    const auto& eight =
        find_confidence_board_parameters(parameters, 8);
    const ConfidenceEstimate high =
        calculator.evaluate(
            make_high_confidence_sample(),
            eight);
    const ConfidenceEstimate low =
        calculator.evaluate(
            make_low_confidence_sample(),
            eight);

    KADOKA_REQUIRE(high.confidence > 0.9);
    KADOKA_REQUIRE(low.confidence < 0.2);
    KADOKA_REQUIRE(
        low.reanalysis_priority >
        high.reanalysis_priority);

    ConfidenceSample endgame;
    endgame.game_id = "game-end";
    endgame.ply = 50;
    endgame.board_size = 8;
    endgame.factors.set(confidence_factor::kEmptyCount, 10.0);
    endgame.factors.set(
        confidence_factor::kExactEndgameAvailable, 1.0);
    const ConfidenceEstimate exact =
        calculator.evaluate(endgame, eight);
    KADOKA_REQUIRE(exact.exact_endgame_candidate);

    ConfidenceSample ten_game = endgame;
    ten_game.game_id = "game-ten";
    ten_game.board_size = 10;
    ten_game.factors.set(
        confidence_factor::kExactEndgameAvailable, 0.0);
    ten_game.factors.set(confidence_factor::kEmptyCount, 11.0);
    const auto& ten =
        find_confidence_board_parameters(parameters, 10);
    const ConfidenceEstimate ten_estimate =
        calculator.evaluate(ten_game, ten);
    KADOKA_REQUIRE(!ten_estimate.exact_endgame_candidate);
}

void test_monte_carlo_and_exact_agreement_affect_priority() {
    BaselineConfidenceCalculator calculator;
    const auto parameters = default_confidence_board_parameters();
    const auto& eight =
        find_confidence_board_parameters(parameters, 8);

    ConfidenceSample stable = make_high_confidence_sample();
    stable.game_id = "stable";
    stable.factors.set(
        confidence_factor::kMonteCarloVariance, 0.0);
    stable.factors.set(
        confidence_factor::kExactEndgameAgreement, 1.0);

    ConfidenceSample unstable = stable;
    unstable.game_id = "unstable";
    unstable.factors.set(
        confidence_factor::kMonteCarloVariance, 1.0);
    unstable.factors.set(
        confidence_factor::kExactEndgameAgreement, 0.0);

    const auto stable_estimate =
        calculator.evaluate(stable, eight);
    const auto unstable_estimate =
        calculator.evaluate(unstable, eight);

    KADOKA_REQUIRE(
        unstable_estimate.confidence <
        stable_estimate.confidence);
    KADOKA_REQUIRE(
        unstable_estimate.reanalysis_priority >
        stable_estimate.reanalysis_priority);
}

void test_priority_sampler_and_high_confidence_audit() {
    BaselineConfidenceCalculator calculator;
    auto parameters = default_confidence_board_parameters();
    for (auto& item : parameters) {
        item.high_confidence_threshold = 0.8;
        item.high_confidence_audit_rate = 1.0;
    }

    ConfidenceSample high = make_high_confidence_sample();
    ConfidenceSample low = make_low_confidence_sample();

    ConfidenceSample medium;
    medium.game_id = "game-medium";
    medium.ply = 30;
    medium.board_size = 8;
    medium.factors.set(
        confidence_factor::kSourceRatingDeviation, 150.0);
    medium.factors.set(
        confidence_factor::kTopCandidateGap, 0.5);

    const std::vector<ConfidenceSample> samples{
        high,
        low,
        medium,
    };
    const auto selected = select_reanalysis_samples(
        samples,
        calculator,
        parameters,
        2,
        12345);

    KADOKA_REQUIRE(selected.size() == 2);

    bool found_high_audit = false;
    bool found_low_priority = false;
    for (const auto& item : selected) {
        if (item.sample_index == 0 && item.random_audit) {
            found_high_audit = true;
        }
        if (item.sample_index == 1 && !item.random_audit) {
            found_low_priority = true;
        }
    }
    KADOKA_REQUIRE(found_high_audit);
    KADOKA_REQUIRE(found_low_priority);
}

void test_board_size_parameters() {
    const auto parameters = default_confidence_board_parameters();
    KADOKA_REQUIRE(
        find_confidence_board_parameters(parameters, 6).
            exact_endgame_empty_threshold == 12);
    KADOKA_REQUIRE(
        find_confidence_board_parameters(parameters, 8).
            exact_endgame_empty_threshold == 14);
    KADOKA_REQUIRE(
        find_confidence_board_parameters(parameters, 10).
            exact_endgame_empty_threshold == 10);
}

// 6x6/8x8/10x10 すべてでfactorのserialize/parseが同値になることを確認する
void test_raw_signal_schema_across_board_sizes() {
    const std::size_t sizes[] = {6, 8, 10};
    for (const std::size_t size : sizes) {
        ConfidenceSample sample;
        sample.game_id = "01ARZ3NDEKTSV4RRFFQ69G5FAV";
        sample.ply = 18;
        sample.board_size = size;
        sample.factors.set(confidence_factor::kSearchDepth, 9.0);
        sample.factors.set(confidence_factor::kNodes, 4096.0);
        sample.factors.set(confidence_factor::kPolicyEntropy, 0.25);
        sample.factors.set("future_custom_factor", -1.5);

        const ConfidenceSample parsed =
            parse_confidence_sample_json(
                confidence_sample_to_json(sample));
        KADOKA_REQUIRE(parsed.board_size == size);
        KADOKA_REQUIRE(
            parsed.factors.entries().size() ==
            sample.factors.entries().size());
        for (const auto& entry : sample.factors.entries()) {
            KADOKA_REQUIRE(
                parsed.factors.get(entry.first) ==
                std::optional<double>{entry.second});
        }
    }
}

// 欠損factorはnulloptとなり、0で埋められないことを確認する
void test_missing_factor_is_not_zero_filled() {
    ConfidenceFactors factors;
    factors.set(confidence_factor::kNodes, 0.0);
    KADOKA_REQUIRE(
        factors.get(confidence_factor::kSearchDepth) ==
        std::nullopt);
    KADOKA_REQUIRE(
        factors.get(confidence_factor::kNodes) ==
        std::optional<double>{0.0});
}

// 非有限値と空keyが拒否されることを確認する
void test_factor_validation_rejects_invalid_values() {
    ConfidenceFactors factors;
    bool threw = false;
    try {
        factors.set(confidence_factor::kNodes,
                    std::numeric_limits<double>::quiet_NaN());
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    threw = false;
    try {
        factors.set(confidence_factor::kNodes,
                    std::numeric_limits<double>::infinity());
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    threw = false;
    try {
        factors.set("", 1.0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
    KADOKA_REQUIRE(factors.entries().empty());
}

// 未知のschema版と未対応board sizeは解析時に拒否されることを確認する
void test_parse_rejects_unknown_schema_and_board_size() {
    ConfidenceSample sample;
    sample.game_id = "01ARZ3NDEKTSV4RRFFQ69G5FAV";
    sample.ply = 4;
    sample.board_size = 8;
    const std::string json = confidence_sample_to_json(sample);

    const std::string old_format = "\"kadoka.confidence_sample.v1\"";
    std::string wrong_schema = json;
    wrong_schema.replace(
        wrong_schema.find(old_format), old_format.size(),
        "\"kadoka.confidence_sample.v0\"");
    bool threw = false;
    try {
        static_cast<void>(parse_confidence_sample_json(wrong_schema));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    std::string wrong_size = json;
    wrong_size.replace(
        wrong_size.find("\"board_size\":8"), 14,
        "\"board_size\":7");
    threw = false;
    try {
        static_cast<void>(parse_confidence_sample_json(wrong_size));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// 測定値を持つproviderは欠損だけを補完し、既存値を上書きしないことを確認する
class FixedRawSignalProvider final : public IRawSignalProvider {
public:
    [[nodiscard]] std::string id() const override {
        return "test.fixed";
    }
    [[nodiscard]] ConfidenceFactors provide(
        const ConfidenceSample&) const override {
        ConfidenceFactors out;
        out.set(confidence_factor::kNodes, 999.0);
        out.set(confidence_factor::kSearchDepth, 7.0);
        return out;
    }
};

void test_raw_signal_provider_fills_only_missing_factors() {
    ConfidenceSample sample;
    sample.game_id = "01ARZ3NDEKTSV4RRFFQ69G5FAV";
    sample.ply = 30;
    sample.board_size = 6;
    sample.factors.set(confidence_factor::kNodes, 50.0);

    merge_raw_signals(sample, FixedRawSignalProvider{});

    KADOKA_REQUIRE(
        sample.factors.get(confidence_factor::kNodes) ==
        std::optional<double>{50.0});
    KADOKA_REQUIRE(
        sample.factors.get(confidence_factor::kSearchDepth) ==
        std::optional<double>{7.0});
}

// 関数が std::invalid_argument を投げるかを判定する
template <typename Function>
bool throws_invalid_argument(Function&& function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// 固定の未校正scoreを返すテスト用policy
class FixedScorePolicy final : public IScorePolicy {
public:
    FixedScorePolicy(std::string id, ScorePolicyOutput output)
        : id_(std::move(id)), output_(std::move(output)) {}

    [[nodiscard]] std::string id() const override { return id_; }
    [[nodiscard]] std::string version() const override { return "test"; }
    [[nodiscard]] ScorePolicyOutput evaluate(
        const ConfidenceSample&,
        const ConfidenceBoardParameters&) const override {
        return output_;
    }

private:
    std::string id_;
    ScorePolicyOutput output_;
};

// 固定値を返すテスト用calibrator（不正値の拒否確認に使う）
class FixedCalibrator final : public IScoreCalibrator {
public:
    explicit FixedCalibrator(double value) : value_(value) {}

    [[nodiscard]] std::string id() const override { return "test.fixed"; }
    [[nodiscard]] std::string version() const override { return "test"; }
    [[nodiscard]] double calibrate(double) const override {
        return value_;
    }

private:
    double value_;
};

// 高信頼sampleに、評価器の不一致が無い（0）factorを足したもの
ConfidenceSample make_routable_high_sample() {
    ConfidenceSample sample = make_high_confidence_sample();
    sample.factors.set(
        confidence_factor::kEvalModelDisagreement, 0.0);
    return sample;
}

void test_score_policy_is_replaceable() {
    const ConfidenceBoardParameters parameters =
        find_confidence_board_parameters(
            default_confidence_board_parameters(), 8);
    const ConfidenceSample sample = make_low_confidence_sample();
    const LogisticCalibrator calibrator(1.0, 0.0);

    const BaselineScorePolicy baseline;
    const ScorePolicyOutput fixed_output = [] {
        ScorePolicyOutput output;
        output.value_confidence = 0.9;
        output.best_move_confidence = 0.8;
        output.policy_uncertainty = 0.1;
        output.search_instability = 0.1;
        output.disagreement = 0.1;
        output.epistemic_uncertainty = 0.1;
        output.ood_score = 0.1;
        output.uncalibrated_routing_score = 0.8;
        return output;
    }();
    const FixedScorePolicy fixed("test.fixed_policy.v1", fixed_output);

    const ConfidenceScoreReport from_baseline =
        calculate_confidence_scores(
            sample, parameters, baseline, calibrator, "dataset-a", 0.5);
    const ConfidenceScoreReport from_fixed =
        calculate_confidence_scores(
            sample, parameters, fixed, calibrator, "dataset-a", 0.5);

    // 同じsampleでもpolicyを替えると出力とmetadataが替わる
    KADOKA_REQUIRE(from_baseline.metadata.policy_id ==
                   baseline.id());
    KADOKA_REQUIRE(from_fixed.metadata.policy_id ==
                   "test.fixed_policy.v1");
    KADOKA_REQUIRE(from_fixed.scores.value_confidence == 0.9);
    KADOKA_REQUIRE(from_baseline.scores.value_confidence !=
                   from_fixed.scores.value_confidence);
}

void test_calibrator_is_replaceable() {
    const ConfidenceBoardParameters parameters =
        find_confidence_board_parameters(
            default_confidence_board_parameters(), 8);
    const ConfidenceSample sample = make_routable_high_sample();
    const BaselineScorePolicy policy;

    // slope=1, intercept=0 は入力をほぼそのまま返す
    const LogisticCalibrator identity_like(1.0, 0.0);
    KADOKA_REQUIRE(std::abs(identity_like.calibrate(0.7) - 0.7) < 1e-9);

    // 温度を上げると確信度が0.5側へ寄る（同じ入力で結果が替わる）
    const TemperatureCalibrator softened(4.0);
    const LogisticCalibrator steep(3.0, 0.0);
    const ConfidenceScoreReport with_logistic =
        calculate_confidence_scores(
            sample, parameters, policy, steep, "dataset-a", 0.5);
    const ConfidenceScoreReport with_temperature =
        calculate_confidence_scores(
            sample, parameters, policy, softened, "dataset-a", 0.5);

    KADOKA_REQUIRE(with_logistic.routing.calibrator_id ==
                   steep.id());
    KADOKA_REQUIRE(with_temperature.routing.calibrator_id ==
                   softened.id());
    KADOKA_REQUIRE(
        with_logistic.routing.final_routing_confidence !=
        with_temperature.routing.final_routing_confidence);
    // 温度が1より大きい校正は値を0.5側へ弱める
    KADOKA_REQUIRE(
        with_temperature.routing.final_routing_confidence <
        with_temperature.scores.uncalibrated_routing_score);
}

void test_scores_are_deterministic() {
    const ConfidenceBoardParameters parameters =
        find_confidence_board_parameters(
            default_confidence_board_parameters(), 8);
    const ConfidenceSample sample = make_low_confidence_sample();
    const BaselineScorePolicy policy;
    const TemperatureCalibrator calibrator(2.0);

    const ConfidenceScoreReport first = calculate_confidence_scores(
        sample, parameters, policy, calibrator, "dataset-a", 0.5);
    const ConfidenceScoreReport second = calculate_confidence_scores(
        sample, parameters, policy, calibrator, "dataset-a", 0.5);

    KADOKA_REQUIRE(first.scores.value_confidence ==
                   second.scores.value_confidence);
    KADOKA_REQUIRE(first.scores.search_instability ==
                   second.scores.search_instability);
    KADOKA_REQUIRE(first.routing.final_routing_confidence ==
                   second.routing.final_routing_confidence);
    KADOKA_REQUIRE(first.metadata.config_hash ==
                   second.metadata.config_hash);
    KADOKA_REQUIRE(first.scores.diagnostics.size() ==
                   second.scores.diagnostics.size());
}

void test_scores_are_unit_interval_and_reject_invalid() {
    const ConfidenceBoardParameters parameters =
        find_confidence_board_parameters(
            default_confidence_board_parameters(), 8);
    const ConfidenceSample sample = make_high_confidence_sample();
    const BaselineScorePolicy policy;
    const LogisticCalibrator calibrator(1.0, 0.0);

    // 既定policyの全出力は0〜1に収まる
    const ConfidenceScoreReport report = calculate_confidence_scores(
        sample, parameters, policy, calibrator, "dataset-a", 0.5);
    KADOKA_REQUIRE(report.scores.value_confidence >= 0.0 &&
                   report.scores.value_confidence <= 1.0);
    KADOKA_REQUIRE(report.routing.final_routing_confidence >= 0.0 &&
                   report.routing.final_routing_confidence <= 1.0);

    // policyが NaN・Inf・範囲外を返したら拒否する
    const double bad_values[] = {
        std::numeric_limits<double>::quiet_NaN(),
        std::numeric_limits<double>::infinity(),
        -0.1,
        1.5,
    };
    for (const double bad : bad_values) {
        ScorePolicyOutput output;
        output.ood_score = bad;
        const FixedScorePolicy broken("test.broken_policy.v1", output);
        KADOKA_REQUIRE(throws_invalid_argument([&] {
            (void)calculate_confidence_scores(
                sample, parameters, broken, calibrator,
                "dataset-a", 0.5);
        }));
    }

    // calibratorが NaN・範囲外を返したら拒否する
    for (const double bad : bad_values) {
        const FixedCalibrator broken(bad);
        KADOKA_REQUIRE(throws_invalid_argument([&] {
            (void)calculate_confidence_scores(
                sample, parameters, policy, broken, "dataset-a", 0.5);
        }));
    }

    // calibrator・閾値のパラメータ自体の不正も拒否する
    KADOKA_REQUIRE(throws_invalid_argument([] {
        LogisticCalibrator(std::numeric_limits<double>::quiet_NaN(), 0.0);
    }));
    KADOKA_REQUIRE(throws_invalid_argument([] {
        TemperatureCalibrator(0.0);
    }));
    KADOKA_REQUIRE(throws_invalid_argument([] {
        TemperatureCalibrator(-1.0);
    }));
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        (void)route_to_trusted_lane(
            report.routing,
            std::numeric_limits<double>::quiet_NaN());
    }));
}

void test_calibration_metadata_is_complete() {
    const ConfidenceBoardParameters parameters =
        find_confidence_board_parameters(
            default_confidence_board_parameters(), 8);
    const ConfidenceSample sample = make_high_confidence_sample();
    const BaselineScorePolicy policy;
    const TemperatureCalibrator calibrator(2.0);

    const ConfidenceScoreReport report = calculate_confidence_scores(
        sample, parameters, policy, calibrator, "dataset-a", 0.6);
    const CalibrationMetadata& meta = report.metadata;

    KADOKA_REQUIRE(meta.policy_id == policy.id());
    KADOKA_REQUIRE(meta.policy_version == policy.version());
    KADOKA_REQUIRE(meta.calibrator_id == calibrator.id());
    KADOKA_REQUIRE(meta.calibrator_version == calibrator.version());
    KADOKA_REQUIRE(meta.calibration_dataset_id == "dataset-a");
    KADOKA_REQUIRE(meta.board_size == 8);
    // ply 30 は 8x8 の midgame 範囲（14〜46）に入る
    KADOKA_REQUIRE(meta.phase == "midgame");
    KADOKA_REQUIRE(meta.teacher_quality_min == 0.6);
    KADOKA_REQUIRE(meta.config_hash.size() == 16);

    // calibratorの parameter を変えるとconfig hashも変わる
    const TemperatureCalibrator other(3.0);
    const ConfidenceScoreReport changed = calculate_confidence_scores(
        sample, parameters, policy, other, "dataset-a", 0.6);
    KADOKA_REQUIRE(changed.metadata.config_hash !=
                   meta.config_hash);

    // 校正datasetが無い・品質下限が範囲外の結果は作らない
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        (void)calculate_confidence_scores(
            sample, parameters, policy, calibrator, "", 0.6);
    }));
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        (void)calculate_confidence_scores(
            sample, parameters, policy, calibrator, "dataset-a", 1.5);
    }));
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        ConfidenceBoardParameters ten = parameters;
        ten.board_size = 10;
        (void)calculate_confidence_scores(
            sample, ten, policy, calibrator, "dataset-a", 0.6);
    }));
}

void test_component_diagnostics_explain_low_confidence() {
    const ConfidenceBoardParameters parameters =
        find_confidence_board_parameters(
            default_confidence_board_parameters(), 8);
    const BaselineScorePolicy policy;
    const LogisticCalibrator calibrator(1.0, 0.0);

    const ConfidenceScoreReport high = calculate_confidence_scores(
        make_routable_high_sample(), parameters, policy, calibrator,
        "dataset-a", 0.5);
    const ConfidenceScoreReport low = calculate_confidence_scores(
        make_low_confidence_sample(), parameters, policy, calibrator,
        "dataset-a", 0.5);

    KADOKA_REQUIRE(low.scores.value_confidence <
                   high.scores.value_confidence);

    // value_confidence の寄与の合計は出力値と一致する（内訳が説明になっている）
    double contribution_sum = 0.0;
    bool has_binding = false;
    for (const ScoreDiagnostic& diagnostic : low.scores.diagnostics) {
        if (diagnostic.output == "value_confidence") {
            contribution_sum += diagnostic.contribution;
        }
        if (diagnostic.output == "uncalibrated_routing_score" &&
            diagnostic.factor.rfind("min(", 0) == 0) {
            has_binding = true;
        }
    }
    KADOKA_REQUIRE(std::abs(contribution_sum -
                            low.scores.value_confidence) < 1e-9);
    // 総合値を決めた出力が診断に残る
    KADOKA_REQUIRE(has_binding);
}

void test_uncalibrated_score_is_not_used_for_routing() {
    // 校正前の値は型として routing へ渡せない
    static_assert(
        !std::is_convertible_v<double, CalibratedRoutingScore>,
        "uncalibrated double must not convert to routing score");
    static_assert(
        !std::is_convertible_v<ScorePolicyOutput, CalibratedRoutingScore>,
        "policy output must not convert to routing score");

    const ConfidenceBoardParameters parameters =
        find_confidence_board_parameters(
            default_confidence_board_parameters(), 8);
    const BaselineScorePolicy policy;
    // 校正前は閾値を超えるが、強い温度校正後は閾値未満になるsample
    const TemperatureCalibrator strong_softening(8.0);
    const ConfidenceScoreReport report = calculate_confidence_scores(
        make_routable_high_sample(), parameters, policy,
        strong_softening, "dataset-a", 0.5);

    const double threshold = 0.9;
    KADOKA_REQUIRE(report.scores.uncalibrated_routing_score >= threshold);
    KADOKA_REQUIRE(report.routing.final_routing_confidence < threshold);
    KADOKA_REQUIRE(!route_to_trusted_lane(report.routing, threshold));

    // 校正後の値が閾値以上なら信頼レーンへ入る
    const LogisticCalibrator identity(1.0, 0.0);
    const ConfidenceScoreReport trusted = calculate_confidence_scores(
        make_routable_high_sample(), parameters, policy, identity,
        "dataset-a", 0.5);
    KADOKA_REQUIRE(route_to_trusted_lane(trusted.routing, threshold));
}

// 再評価候補を作る。factorで理由を決め、source・game・plyで識別する
ReanalysisInput make_reanalysis_input(
    const std::string& source,
    const std::string& game,
    std::size_t ply,
    const ConfidenceSample& base,
    double cost) {
    ReanalysisInput input;
    input.source_id = source;
    input.sample = base;
    input.sample.game_id = game;
    input.sample.ply = ply;
    input.compute_cost = cost;
    return input;
}

// 予算の件数だけ見るための既定値（random auditは無効）
std::vector<ConfidenceBoardParameters> no_audit_parameters() {
    auto parameters = default_confidence_board_parameters();
    for (auto& item : parameters) {
        item.high_confidence_audit_rate = 0.0;
    }
    return parameters;
}

// 理由の一覧に指定の理由が含まれるかを返す
bool has_reanalysis_reason(
    const ReanalysisPlanItem& item,
    ReanalysisReason reason) {
    for (const ReanalysisReason value : item.reasons) {
        if (value == reason) return true;
    }
    return false;
}

// 選択結果の並びを source・game・ply の列として比べる
std::string plan_identity(const ReanalysisPlan& plan,
                          const std::vector<ReanalysisInput>& inputs) {
    std::string identity;
    for (const ReanalysisPlanItem& item : plan.items) {
        const ReanalysisInput& input = inputs[item.input_index];
        identity += input.source_id + "|" + input.sample.game_id + "|" +
            std::to_string(input.sample.ply) + ";";
    }
    return identity;
}

void test_reanalysis_reasons_are_recorded() {
    const auto parameters = no_audit_parameters();
    BaselineConfidenceCalculator calculator;
    ReanalysisPolicy policy;

    ConfidenceSample disagreement = make_high_confidence_sample();
    disagreement.factors.set(
        confidence_factor::kMultiAiMoveDisagreement, 1.0);

    ConfidenceSample close = make_high_confidence_sample();
    close.factors.set(confidence_factor::kTopCandidateGap, 0.0);

    // exact_endgame_agreement を持たないsampleで空き数だけ終盤にする
    ConfidenceSample exact = make_low_confidence_sample();
    exact.factors.set(confidence_factor::kEmptyCount, 5.0);

    const std::vector<ReanalysisInput> inputs{
        make_reanalysis_input("s", "low", 30,
            make_low_confidence_sample(), 1.0),
        make_reanalysis_input("s", "disagree", 30, disagreement, 1.0),
        make_reanalysis_input("s", "close", 30, close, 1.0),
        make_reanalysis_input("s", "exact", 30, exact, 1.0),
    };
    ReanalysisBudget budget;
    budget.max_samples = 10;

    const auto plan = plan_reanalysis_queue(
        inputs, calculator, parameters, policy, budget, 7);
    KADOKA_REQUIRE(plan.items.size() == 4);

    for (const ReanalysisPlanItem& item : plan.items) {
        const auto& game = inputs[item.input_index].sample.game_id;
        if (game == "low") {
            KADOKA_REQUIRE(has_reanalysis_reason(
                item, ReanalysisReason::kLowConfidence));
        } else if (game == "disagree") {
            KADOKA_REQUIRE(has_reanalysis_reason(
                item, ReanalysisReason::kDisagreement));
        } else if (game == "close") {
            KADOKA_REQUIRE(has_reanalysis_reason(
                item, ReanalysisReason::kCloseCandidate));
        } else if (game == "exact") {
            KADOKA_REQUIRE(has_reanalysis_reason(
                item, ReanalysisReason::kExactSolvable));
        }
    }

    // exact_endgame_agreement が取得済みならexact-solvableにしない
    ConfidenceSample exact_done = exact;
    exact_done.factors.set(
        confidence_factor::kExactEndgameAgreement, 1.0);
    const auto done_plan = plan_reanalysis_queue(
        {make_reanalysis_input("s", "exact-done", 30, exact_done, 1.0)},
        calculator, parameters, policy, budget, 7);
    KADOKA_REQUIRE(done_plan.items.size() == 1);
    KADOKA_REQUIRE(!has_reanalysis_reason(
        done_plan.items[0], ReanalysisReason::kExactSolvable));
}

void test_reanalysis_ranking_is_stable_and_order_independent() {
    const auto parameters = no_audit_parameters();
    BaselineConfidenceCalculator calculator;
    ReanalysisPolicy policy;
    ReanalysisBudget budget;
    budget.max_samples = 3;

    // 同じ推定値の候補を、入力順だけ変えて2回計画する
    const ConfidenceSample base = make_low_confidence_sample();
    const std::vector<ReanalysisInput> forward{
        make_reanalysis_input("b", "g2", 30, base, 1.0),
        make_reanalysis_input("a", "g1", 30, base, 1.0),
        make_reanalysis_input("b", "g1", 30, base, 1.0),
        make_reanalysis_input("a", "g3", 30, base, 1.0),
    };
    const std::vector<ReanalysisInput> reversed{
        forward[3], forward[2], forward[1], forward[0],
    };

    const auto first = plan_reanalysis_queue(
        forward, calculator, parameters, policy, budget, 99);
    const auto second = plan_reanalysis_queue(
        reversed, calculator, parameters, policy, budget, 99);
    KADOKA_REQUIRE(first.items.size() == 3);
    KADOKA_REQUIRE(
        plan_identity(first, forward) == plan_identity(second, reversed));

    // 同じ入力とseedからは同じJSONを返す
    KADOKA_REQUIRE(
        reanalysis_plan_to_json(first) ==
        reanalysis_plan_to_json(plan_reanalysis_queue(
            forward, calculator, parameters, policy, budget, 99)));
}

void test_reanalysis_quota_per_source_and_slice() {
    const auto parameters = no_audit_parameters();
    BaselineConfidenceCalculator calculator;
    ReanalysisPolicy policy;

    std::vector<ReanalysisInput> inputs;
    for (int i = 0; i < 5; ++i) {
        inputs.push_back(make_reanalysis_input(
            "A", "a" + std::to_string(i), 30,
            make_low_confidence_sample(), 1.0));
    }
    for (int i = 0; i < 2; ++i) {
        inputs.push_back(make_reanalysis_input(
            "B", "b" + std::to_string(i), 30,
            make_low_confidence_sample(), 1.0));
    }

    // source quota: Aは2件まで、Bも2件まで選べる
    ReanalysisBudget source_budget;
    source_budget.max_samples = 10;
    source_budget.quota.max_per_source = 2;
    const auto by_source = plan_reanalysis_queue(
        inputs, calculator, parameters, policy, source_budget, 3);
    std::size_t count_a = 0;
    std::size_t count_b = 0;
    for (const ReanalysisPlanItem& item : by_source.items) {
        if (item.source_id == "A") ++count_a;
        if (item.source_id == "B") ++count_b;
    }
    KADOKA_REQUIRE(count_a == 2);
    KADOKA_REQUIRE(count_b == 2);

    // slice quota: 同じ8x8/midgameは全体で3件まで
    ReanalysisBudget slice_budget;
    slice_budget.max_samples = 10;
    slice_budget.quota.max_per_slice = 3;
    const auto by_slice = plan_reanalysis_queue(
        inputs, calculator, parameters, policy, slice_budget, 3);
    KADOKA_REQUIRE(by_slice.items.size() == 3);
    for (const ReanalysisPlanItem& item : by_slice.items) {
        KADOKA_REQUIRE(item.slice_id == "8x8/midgame");
    }
}

void test_reanalysis_compute_budget_skips_oversized() {
    const auto parameters = no_audit_parameters();
    BaselineConfidenceCalculator calculator;
    ReanalysisPolicy policy;

    // 先頭の候補はcostが大きく予算に入らないので、残りの予算で収まる候補を選ぶ
    const std::vector<ReanalysisInput> inputs{
        make_reanalysis_input("s", "big", 30,
            make_low_confidence_sample(), 5.0),
        make_reanalysis_input("s", "small1", 30,
            make_low_confidence_sample(), 1.0),
        make_reanalysis_input("s", "small2", 30,
            make_low_confidence_sample(), 1.0),
    };
    ReanalysisBudget budget;
    budget.max_samples = 10;
    budget.max_compute_cost = 2.5;

    const auto plan = plan_reanalysis_queue(
        inputs, calculator, parameters, policy, budget, 1);
    KADOKA_REQUIRE(plan.items.size() == 2);
    KADOKA_REQUIRE(plan.used_compute_cost <= budget.max_compute_cost);
    for (const ReanalysisPlanItem& item : plan.items) {
        KADOKA_REQUIRE(inputs[item.input_index].sample.game_id != "big");
    }
}

void test_reanalysis_source_floor_prevents_starvation() {
    const auto parameters = no_audit_parameters();
    BaselineConfidenceCalculator calculator;
    ReanalysisPolicy policy;

    // hotは低confidenceで優先度が高く、coldは高confidenceで優先度が低い
    std::vector<ReanalysisInput> inputs;
    for (int i = 0; i < 6; ++i) {
        inputs.push_back(make_reanalysis_input(
            "hot", "h" + std::to_string(i), 30,
            make_low_confidence_sample(), 1.0));
    }
    inputs.push_back(make_reanalysis_input(
        "cold", "c0", 30, make_high_confidence_sample(), 1.0));

    ReanalysisBudget budget;
    budget.max_samples = 2;
    const auto plan = plan_reanalysis_queue(
        inputs, calculator, parameters, policy, budget, 5);
    KADOKA_REQUIRE(plan.items.size() == 2);

    bool cold_selected = false;
    for (const ReanalysisPlanItem& item : plan.items) {
        if (inputs[item.input_index].source_id == "cold") {
            cold_selected = true;
            KADOKA_REQUIRE(item.stage == ReanalysisStage::kSourceFloor);
        }
    }
    KADOKA_REQUIRE(cold_selected);

    // 予算が足りる時は、source飢餓防止と通常の優先度で両方が選ばれる
    budget.max_samples = 1;
    const auto single = plan_reanalysis_queue(
        inputs, calculator, parameters, policy, budget, 5);
    KADOKA_REQUIRE(single.items.size() == 1);
    KADOKA_REQUIRE(inputs[single.items[0].input_index].source_id == "hot");
}

void test_reanalysis_audit_and_provenance_json() {
    auto parameters = default_confidence_board_parameters();
    for (auto& item : parameters) {
        item.high_confidence_threshold = 0.8;
        item.high_confidence_audit_rate = 1.0;
    }
    BaselineConfidenceCalculator calculator;
    ReanalysisPolicy policy;

    const std::vector<ReanalysisInput> inputs{
        make_reanalysis_input("s", "high", 30,
            make_high_confidence_sample(), 1.0),
    };
    ReanalysisBudget budget;
    budget.max_samples = 1;

    const auto plan = plan_reanalysis_queue(
        inputs, calculator, parameters, policy, budget, 11);
    KADOKA_REQUIRE(plan.items.size() == 1);
    KADOKA_REQUIRE(plan.items[0].stage == ReanalysisStage::kRandomAudit);
    KADOKA_REQUIRE(has_reanalysis_reason(
        plan.items[0], ReanalysisReason::kRandomAudit));

    // provenance（calculator・source・slice・段階・理由・game・ply）をJSONへ残す
    const std::string json = reanalysis_plan_to_json(plan);
    KADOKA_REQUIRE(json.find("\"calculator_id\":\"" +
        calculator.id() + "\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"source_id\":\"s\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"slice_id\":\"8x8/midgame\"") !=
        std::string::npos);
    KADOKA_REQUIRE(json.find("\"stage\":\"random_audit\"") !=
        std::string::npos);
    KADOKA_REQUIRE(json.find("\"reasons\":[\"random_audit\"]") !=
        std::string::npos);
    KADOKA_REQUIRE(json.find("\"game_id\":\"high\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"ply\":30") != std::string::npos);

    // 空の予算と空の入力は選択しない
    ReanalysisBudget empty;
    KADOKA_REQUIRE(plan_reanalysis_queue(
        inputs, calculator, parameters, policy, empty, 1).items.empty());
}

// 高confidenceの監査を全件対象にする盤面parameter（閾値は0.8）
std::vector<ConfidenceBoardParameters> full_audit_parameters(double rate) {
    auto parameters = default_confidence_board_parameters();
    for (auto& item : parameters) {
        item.high_confidence_threshold = 0.8;
        item.high_confidence_audit_rate = rate;
    }
    return parameters;
}

// 計画のうち、指定の段階で選ばれた件数を数える
std::size_t count_stage(const ReanalysisPlan& plan,
                        ReanalysisStage stage) {
    std::size_t count = 0;
    for (const ReanalysisPlanItem& item : plan.items) {
        if (item.stage == stage) ++count;
    }
    return count;
}

// 監査件数の上限（audit_max_budget_share）が low-confidence 枠を食い潰さないことを確かめる
void test_reanalysis_audit_share_keeps_priority_slots() {
    const auto parameters = full_audit_parameters(1.0);
    BaselineConfidenceCalculator calculator;

    // 単一sourceに高confidence 6件と低confidence 4件を置く
    std::vector<ReanalysisInput> inputs;
    for (int i = 0; i < 6; ++i) {
        inputs.push_back(make_reanalysis_input(
            "s", "h" + std::to_string(i), 30,
            make_high_confidence_sample(), 1.0));
    }
    for (int i = 0; i < 4; ++i) {
        inputs.push_back(make_reanalysis_input(
            "s", "l" + std::to_string(i), 30,
            make_low_confidence_sample(), 1.0));
    }

    // 既定の share 0.25 と max_samples 4 なら監査は ceil(1.0) = 1 件だけ
    ReanalysisPolicy policy;
    ReanalysisBudget budget;
    budget.max_samples = 4;
    const auto plan = plan_reanalysis_queue(
        inputs, calculator, parameters, policy, budget, 3);
    KADOKA_REQUIRE(plan.items.size() == 4);
    KADOKA_REQUIRE(count_stage(plan, ReanalysisStage::kRandomAudit) == 1);
    std::size_t low_selected = 0;
    for (const ReanalysisPlanItem& item : plan.items) {
        if (inputs[item.input_index].sample.game_id[0] == 'l') {
            ++low_selected;
        }
    }
    KADOKA_REQUIRE(low_selected == 3);

    // share 0 なら監査は行わず、全件を priority で選ぶ
    policy.audit_max_budget_share = 0.0;
    const auto no_audit = plan_reanalysis_queue(
        inputs, calculator, parameters, policy, budget, 3);
    KADOKA_REQUIRE(count_stage(no_audit, ReanalysisStage::kRandomAudit) == 0);
    KADOKA_REQUIRE(no_audit.items.size() == 4);
}

// 互換API select_reanalysis_samples でも、高confidenceの監査が件数の上限で抑えられ priority 枠が残ることを確かめる
void test_legacy_selection_audit_quota_keeps_priority_slots() {
    auto parameters = full_audit_parameters(1.0);
    BaselineConfidenceCalculator calculator;

    // 高confidence 20件（監査率1.0）と低confidence 3件。上限4件
    std::vector<ConfidenceSample> samples;
    for (int i = 0; i < 20; ++i) {
        ConfidenceSample sample = make_high_confidence_sample();
        sample.game_id = "h" + std::to_string(i);
        samples.push_back(sample);
    }
    for (int i = 0; i < 3; ++i) {
        ConfidenceSample sample = make_low_confidence_sample();
        sample.game_id = "l" + std::to_string(i);
        samples.push_back(sample);
    }

    const auto selected = select_reanalysis_samples(
        samples, calculator, parameters, 4, 21);
    KADOKA_REQUIRE(selected.size() == 4);

    // 監査は既定の share 0.25 で ceil(1.0) = 1 件だけ。残り3件は低confidence（priority）
    std::size_t audits = 0;
    std::size_t low_priority = 0;
    for (const ReanalysisSelection& item : selected) {
        if (item.random_audit) {
            ++audits;
        } else if (item.sample_index >= 20) {
            ++low_priority;
        }
    }
    KADOKA_REQUIRE(audits == 1);
    KADOKA_REQUIRE(low_priority == 3);

    // 同じ seed なら同じ結果になる（再現可能）
    const auto again = select_reanalysis_samples(
        samples, calculator, parameters, 4, 21);
    KADOKA_REQUIRE(again.size() == selected.size());
    for (std::size_t i = 0; i < selected.size(); ++i) {
        KADOKA_REQUIRE(again[i].sample_index == selected[i].sample_index);
        KADOKA_REQUIRE(again[i].random_audit == selected[i].random_audit);
    }
}

// 互換API の監査対象が入力の並び順に依らないことを確かめる
void test_legacy_selection_audit_is_order_independent() {
    auto parameters = full_audit_parameters(0.5);
    BaselineConfidenceCalculator calculator;

    std::vector<ConfidenceSample> forward;
    for (int i = 0; i < 40; ++i) {
        ConfidenceSample sample = make_high_confidence_sample();
        sample.game_id = "h" + std::to_string(i);
        sample.ply = 10 + i;
        forward.push_back(sample);
    }
    std::vector<ConfidenceSample> reversed(forward.rbegin(), forward.rend());

    const auto audited_ids = [&](const std::vector<ConfidenceSample>& input) {
        std::vector<std::string> ids;
        const auto selected = select_reanalysis_samples(
            input, calculator, parameters, 8, 5);
        for (const ReanalysisSelection& item : selected) {
            if (item.random_audit) {
                ids.push_back(input[item.sample_index].game_id);
            }
        }
        std::sort(ids.begin(), ids.end());
        return ids;
    };

    const auto a = audited_ids(forward);
    const auto b = audited_ids(reversed);
    KADOKA_REQUIRE(!a.empty());
    KADOKA_REQUIRE(a.size() == 2);
    KADOKA_REQUIRE(a == b);
}

// 実効監査率が上限・下限で収まり、盤面parameterの値を上書きすることを確かめる
void test_reanalysis_audit_rate_bounds() {
    BaselineConfidenceCalculator calculator;
    std::vector<ReanalysisInput> inputs;
    for (int i = 0; i < 10; ++i) {
        inputs.push_back(make_reanalysis_input(
            "s", "h" + std::to_string(i), 30,
            make_high_confidence_sample(), 1.0));
    }
    ReanalysisBudget budget;
    budget.max_samples = 10;

    // 盤面の監査率1.0でも上限0なら監査されない
    ReanalysisPolicy capped;
    capped.audit_rate_ceiling = 0.0;
    const auto none = plan_reanalysis_queue(
        inputs, calculator, full_audit_parameters(1.0), capped, budget, 9);
    KADOKA_REQUIRE(count_stage(none, ReanalysisStage::kRandomAudit) == 0);

    // 盤面の監査率0でも下限1.0なら全件が監査される
    ReanalysisPolicy floored;
    floored.audit_rate_floor = 1.0;
    floored.audit_max_budget_share = 1.0;
    const auto all = plan_reanalysis_queue(
        inputs, calculator, full_audit_parameters(0.0), floored, budget, 9);
    KADOKA_REQUIRE(count_stage(all, ReanalysisStage::kRandomAudit) == 10);

    // 下限が上限を超える、または範囲外の値は拒否する
    ReanalysisPolicy inverted;
    inverted.audit_rate_floor = 0.6;
    inverted.audit_rate_ceiling = 0.4;
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        static_cast<void>(plan_reanalysis_queue(inputs, calculator,
            full_audit_parameters(0.5), inverted, budget, 9));
    }));
    ReanalysisPolicy out_of_range;
    out_of_range.audit_max_budget_share = 1.5;
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        static_cast<void>(plan_reanalysis_queue(inputs, calculator,
            full_audit_parameters(0.5), out_of_range, budget, 9));
    }));
}

// 同じseedと入力順の違いで、監査の選択が再現されることを確かめる
void test_reanalysis_audit_fixed_seed_replay() {
    const auto parameters = full_audit_parameters(0.5);
    BaselineConfidenceCalculator calculator;
    ReanalysisPolicy policy;
    policy.audit_max_budget_share = 1.0;

    std::vector<ReanalysisInput> inputs;
    for (int i = 0; i < 20; ++i) {
        inputs.push_back(make_reanalysis_input(
            i % 2 == 0 ? "a" : "b", "g" + std::to_string(i), 30,
            make_high_confidence_sample(), 1.0));
    }
    std::vector<ReanalysisInput> reversed(inputs.rbegin(), inputs.rend());

    ReanalysisBudget budget;
    budget.max_samples = 8;
    const auto first = plan_reanalysis_queue(
        inputs, calculator, parameters, policy, budget, 42);
    const auto again = plan_reanalysis_queue(
        inputs, calculator, parameters, policy, budget, 42);
    const auto shuffled = plan_reanalysis_queue(
        reversed, calculator, parameters, policy, budget, 42);

    KADOKA_REQUIRE(reanalysis_plan_to_json(first) ==
        reanalysis_plan_to_json(again));
    KADOKA_REQUIRE(plan_identity(first, inputs) ==
        plan_identity(again, inputs));
    KADOKA_REQUIRE(plan_identity(first, inputs) ==
        plan_identity(shuffled, reversed));
    KADOKA_REQUIRE(count_stage(first, ReanalysisStage::kRandomAudit) > 0);
}

// 監査はsourceのquotaに従い、1 sourceへ偏らないことを確かめる
void test_reanalysis_audit_respects_source_quota() {
    const auto parameters = full_audit_parameters(1.0);
    BaselineConfidenceCalculator calculator;
    ReanalysisPolicy policy;
    policy.audit_max_budget_share = 1.0;

    std::vector<ReanalysisInput> inputs;
    for (int i = 0; i < 3; ++i) {
        inputs.push_back(make_reanalysis_input(
            "a", "a" + std::to_string(i), 30,
            make_high_confidence_sample(), 1.0));
        inputs.push_back(make_reanalysis_input(
            "b", "b" + std::to_string(i), 30,
            make_high_confidence_sample(), 1.0));
    }
    ReanalysisBudget budget;
    budget.max_samples = 4;
    budget.quota.max_per_source = 1;
    const auto plan = plan_reanalysis_queue(
        inputs, calculator, parameters, policy, budget, 7);

    KADOKA_REQUIRE(plan.items.size() == 2);
    KADOKA_REQUIRE(count_stage(plan, ReanalysisStage::kRandomAudit) == 2);
    KADOKA_REQUIRE(inputs[plan.items[0].input_index].source_id !=
        inputs[plan.items[1].input_index].source_id);
}

void test_reanalysis_rejects_invalid_inputs() {
    const auto parameters = no_audit_parameters();
    BaselineConfidenceCalculator calculator;
    ReanalysisPolicy policy;
    ReanalysisBudget budget;
    budget.max_samples = 1;

    const auto valid = make_reanalysis_input(
        "s", "g", 30, make_low_confidence_sample(), 1.0);

    auto zero_cost = valid;
    zero_cost.compute_cost = 0.0;
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        return plan_reanalysis_queue(
            {zero_cost}, calculator, parameters, policy, budget, 1).items.size();
    }));

    auto nan_cost = valid;
    nan_cost.compute_cost = std::numeric_limits<double>::quiet_NaN();
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        return plan_reanalysis_queue(
            {nan_cost}, calculator, parameters, policy, budget, 1).items.size();
    }));

    auto no_source = valid;
    no_source.source_id.clear();
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        return plan_reanalysis_queue(
            {no_source}, calculator, parameters, policy, budget, 1).items.size();
    }));

    ReanalysisPolicy bad_policy;
    bad_policy.low_confidence_threshold =
        std::numeric_limits<double>::infinity();
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        return plan_reanalysis_queue(
            {valid}, calculator, parameters, bad_policy, budget, 1).items.size();
    }));

    ReanalysisBudget bad_budget;
    bad_budget.max_samples = 1;
    bad_budget.max_compute_cost = 0.0;
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        return plan_reanalysis_queue(
            {valid}, calculator, parameters, policy, bad_budget, 1).items.size();
    }));
}

}  // namespace

// 逐次の計画器は、入力の並びを変えても同じ選択の集合になり、件数上限を守ることを確かめる（#209）
void test_reanalysis_stream_planner_is_order_independent() {
    const auto parameters = full_audit_parameters(0.3);
    BaselineConfidenceCalculator calculator;
    ReanalysisPolicy policy;
    policy.audit_max_budget_share = 0.5;
    ReanalysisBudget budget;
    budget.max_samples = 7;

    std::vector<ReanalysisInput> inputs;
    for (int i = 0; i < 300; ++i) {
        const ConfidenceSample sample =
            i % 3 == 0 ? make_low_confidence_sample()
                       : make_high_confidence_sample();
        inputs.push_back(make_reanalysis_input(
            i % 4 == 0 ? "a" : (i % 4 == 1 ? "b" : "c"),
            "g" + std::to_string(i), 30, sample, 1.0));
    }
    std::vector<ReanalysisInput> reversed(inputs.rbegin(), inputs.rend());

    const auto forward = plan_reanalysis_queue(
        inputs, calculator, parameters, policy, budget, 11);
    const auto backward = plan_reanalysis_queue(
        reversed, calculator, parameters, policy, budget, 11);

    KADOKA_REQUIRE(forward.items.size() == 7);
    KADOKA_REQUIRE(backward.items.size() == forward.items.size());
    // 入力の番号は並びで変わるが、選ばれた (game, 段階) の列は同じでなければならない
    for (std::size_t i = 0; i < forward.items.size(); ++i) {
        KADOKA_REQUIRE(forward.items[i].game_id == backward.items[i].game_id);
        KADOKA_REQUIRE(forward.items[i].stage == backward.items[i].stage);
    }

    // 逐次に add しても、一括の関数と同じ計画になる
    ReanalysisStreamPlanner planner(
        calculator, parameters, policy, budget, 11);
    for (const ReanalysisInput& input : inputs) {
        planner.add(input);
    }
    const auto streamed = planner.finish();
    KADOKA_REQUIRE(reanalysis_plan_to_json(streamed) ==
                   reanalysis_plan_to_json(forward));
}

/*
{
  "責務": { "test_reanalysis_stream_planner_matches_full_ranking_top_k": "監査を使わず・source が1つ・quota が無い時、逐次の計画器が全件を順位付けした上位 K 件と同じ局面を選ぶことを確かめる（#50）" },
  "処理": [
    "全件を件数上限いっぱいで plan_reanalysis_queue に渡し、基準の順位を得る",
    "同じ候補を逆順に ReanalysisStreamPlanner へ add し、件数 K で finish する",
    "選ばれた局面の game_id・ply が基準の先頭 K 件と一致し、stage が priority であることを確かめる"
  ],
  "引数": {},
  "戻り値": "なし（不一致は KADOKA_REQUIRE で失敗する）",
  "補足": ["逐次の打ち切り（保持集合）が全順位の上位 K と同じになることの確認。監査の抽選は含まない"]
}
*/
void test_reanalysis_stream_planner_matches_full_ranking_top_k() {
    const auto parameters = full_audit_parameters(0.0);
    BaselineConfidenceCalculator calculator;
    ReanalysisPolicy policy;
    policy.audit_max_budget_share = 0.0;

    // 全件を順位付けする基準（件数上限を候補数にして、計画の全順位を得る）
    std::vector<ReanalysisInput> inputs;
    for (int i = 0; i < 200; ++i) {
        // 信頼度の違う合成 sample を交互に並べ、順位が一様にならないようにする（同点は game_id の順で決まる）
        const ConfidenceSample sample =
            i % 3 == 0 ? make_low_confidence_sample()
                       : make_high_confidence_sample();
        inputs.push_back(make_reanalysis_input(
            "only", "g" + std::to_string((i * 37) % 200), 30, sample, 1.0));
    }
    ReanalysisBudget full_budget;
    full_budget.max_samples = inputs.size();
    const auto full = plan_reanalysis_queue(
        inputs, calculator, parameters, policy, full_budget, 5);
    KADOKA_REQUIRE(full.items.size() == inputs.size());

    const std::size_t k = 7;
    ReanalysisBudget budget;
    budget.max_samples = k;
    ReanalysisStreamPlanner planner(
        calculator, parameters, policy, budget, 5);
    // 入力は逆順に渡し、保持の打ち切りが入力の並びに依らないことも確かめる
    for (auto it = inputs.rbegin(); it != inputs.rend(); ++it) {
        planner.add(*it);
    }
    const auto streamed = planner.finish();
    KADOKA_REQUIRE(streamed.items.size() == k);
    for (std::size_t i = 0; i < k; ++i) {
        // 監査は無効なので、random audit の段階は現れない（source 飢餓防止の段階は先頭に現れうる）
        KADOKA_REQUIRE(streamed.items[i].stage != ReanalysisStage::kRandomAudit);
        KADOKA_REQUIRE(streamed.items[i].game_id == full.items[i].game_id);
        KADOKA_REQUIRE(streamed.items[i].ply == full.items[i].ply);
    }
}


// 盤面size別parameterの不正値（0以下・非有限のscale、0〜1外の閾値、midgame範囲の逆転）を、評価・選択・計画器の入口で例外として拒否し、有効な設定では結果が有限であることを確かめる（#31）
void test_confidence_board_parameters_reject_invalid_values() {
    const ConfidenceBoardParameters valid =
        find_confidence_board_parameters(
            default_confidence_board_parameters(), 8);
    BaselineConfidenceCalculator calculator;
    const ConfidenceSample sample = make_low_confidence_sample();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    double ConfidenceBoardParameters::*const scales[] = {
        &ConfidenceBoardParameters::depth_scale,
        &ConfidenceBoardParameters::nodes_scale,
        &ConfidenceBoardParameters::simulations_scale,
        &ConfidenceBoardParameters::candidate_gap_scale,
        &ConfidenceBoardParameters::value_disagreement_scale,
        &ConfidenceBoardParameters::eval_disagreement_scale,
        &ConfidenceBoardParameters::monte_carlo_variance_scale,
    };
    const double bad_scales[] = {0.0, -1.0, nan, inf};
    for (const auto field : scales) {
        for (const double value : bad_scales) {
            ConfidenceBoardParameters broken = valid;
            broken.*field = value;
            KADOKA_REQUIRE(throws_invalid_argument([&] {
                (void)calculator.evaluate(sample, broken);
            }));
        }
    }

    double ConfidenceBoardParameters::*const units[] = {
        &ConfidenceBoardParameters::high_confidence_threshold,
        &ConfidenceBoardParameters::high_confidence_audit_rate,
    };
    const double bad_units[] = {-0.1, 1.1, nan};
    for (const auto field : units) {
        for (const double value : bad_units) {
            ConfidenceBoardParameters broken = valid;
            broken.*field = value;
            KADOKA_REQUIRE(throws_invalid_argument([&] {
                (void)calculator.evaluate(sample, broken);
            }));
        }
    }

    ConfidenceBoardParameters reversed = valid;
    reversed.midgame_ply_begin = reversed.midgame_ply_end + 1;
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        (void)calculator.evaluate(sample, reversed);
    }));

    // 選択と計画器も、候補を評価する前に同じ検証で拒否する
    ConfidenceBoardParameters broken = valid;
    broken.value_disagreement_scale = 0.0;
    const std::vector<ConfidenceBoardParameters> broken_list{broken};
    const std::vector<ConfidenceSample> samples{sample};
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        (void)select_reanalysis_samples(
            samples, calculator, broken_list, 1, 1);
    }));
    ReanalysisBudget budget;
    budget.max_samples = 1;
    const ReanalysisPolicy policy;
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        ReanalysisStreamPlanner planner(
            calculator, broken_list, policy, budget, 1);
        (void)planner;
    }));

    // 有効な設定では、評価結果が常に有限
    const ConfidenceEstimate estimate = calculator.evaluate(sample, valid);
    KADOKA_REQUIRE(std::isfinite(estimate.confidence));
    KADOKA_REQUIRE(std::isfinite(estimate.uncertainty));
    KADOKA_REQUIRE(std::isfinite(estimate.reanalysis_priority));
}

/*
{
  "責務": { "test_confidence_sample_reader_is_structural": "confidence sample の読み取りが文字列の中身や入れ子の同名キーに惑わされず、不正な JSON を拒否することを確かめる（#23）" },
  "処理": [
    "文字列内の escape された引用符と波括弧が構造として扱われないことを確かめる",
    "入れ子の同名キーがルートの項目として読まれないことを確かめる",
    "区切りの欠落・末尾のカンマ・重複キー・余分な文字・型の誤りを拒否することを確かめる"
  ],
  "副作用": { "テスト出力": "失敗時は KADOKA_REQUIRE が例外を投げる" }
}
*/
void test_confidence_sample_reader_is_structural() {
    const std::string head = "\"format\":\"kadoka.confidence_sample.v1\",";
    const std::string tail = "\"ply\":4,\"board_size\":8,\"factors\":{\"nodes\":3}}";

    // 文字列の中の escape された引用符と波括弧は、構造として数えない
    const ConfidenceSample escaped = parse_confidence_sample_json(
        "{\"game_id\":\"a\\\"b}{\"," + head + tail);
    KADOKA_REQUIRE(escaped.game_id == "a\"b}{");
    KADOKA_REQUIRE(escaped.ply == 4);

    // 入れ子の同名キーは、ルートの項目として読まれない
    const ConfidenceSample nested = parse_confidence_sample_json(
        "{\"meta\":{\"format\":\"kadoka.confidence_sample.v1\",\"game_id\":\"nested\","
        "\"ply\":99,\"board_size\":6,\"factors\":{\"nodes\":1}}," +
        head + "\"game_id\":\"root\"," + tail);
    KADOKA_REQUIRE(nested.game_id == "root");
    KADOKA_REQUIRE(nested.ply == 4);
    KADOKA_REQUIRE(nested.board_size == 8);
    KADOKA_REQUIRE(nested.factors.get("nodes") && *nested.factors.get("nodes") == 3.0);

    const std::string valid = "{" + head + "\"game_id\":\"root\"," + tail;
    static_cast<void>(parse_confidence_sample_json(valid));

    auto rejects = [](const std::string& text) {
        try {
            static_cast<void>(parse_confidence_sample_json(text));
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    // 区切りの欠落（キーと値の間の :）
    KADOKA_REQUIRE(rejects("{" + head + "\"game_id\" \"root\"," + tail));
    // factors の末尾のカンマ
    KADOKA_REQUIRE(rejects("{" + head + "\"game_id\":\"root\"," +
        "\"ply\":4,\"board_size\":8,\"factors\":{\"nodes\":3,}}"));
    // 重複キー
    KADOKA_REQUIRE(rejects("{\"game_id\":\"dup\"," + valid.substr(1)));
    // ルートの後ろの余分な文字
    KADOKA_REQUIRE(rejects(valid + "x"));
    // ply は符号なし整数でなければならない（文字列・小数）
    KADOKA_REQUIRE(rejects("{" + head + "\"game_id\":\"root\",\"ply\":\"4\",\"board_size\":8,\"factors\":{}}"));
    KADOKA_REQUIRE(rejects("{" + head + "\"game_id\":\"root\",\"ply\":4.5,\"board_size\":8,\"factors\":{}}"));
    // factor の値は数値でなければならない
    KADOKA_REQUIRE(rejects("{" + head + "\"game_id\":\"root\",\"ply\":4,\"board_size\":8,\"factors\":{\"nodes\":\"3\"}}"));
    // factors はオブジェクトでなければならない
    KADOKA_REQUIRE(rejects("{" + head + "\"game_id\":\"root\",\"ply\":4,\"board_size\":8,\"factors\":[]}"));
}

int main() {
    test_factor_round_trip();
    test_confidence_sample_reader_is_structural();
    test_raw_signal_schema_across_board_sizes();
    test_missing_factor_is_not_zero_filled();
    test_factor_validation_rejects_invalid_values();
    test_parse_rejects_unknown_schema_and_board_size();
    test_raw_signal_provider_fills_only_missing_factors();
    test_score_policy_is_replaceable();
    test_calibrator_is_replaceable();
    test_scores_are_deterministic();
    test_scores_are_unit_interval_and_reject_invalid();
    test_calibration_metadata_is_complete();
    test_component_diagnostics_explain_low_confidence();
    test_uncalibrated_score_is_not_used_for_routing();
    test_statistical_helpers();
    test_baseline_confidence_and_exact_endgame();
    test_monte_carlo_and_exact_agreement_affect_priority();
    test_priority_sampler_and_high_confidence_audit();
    test_board_size_parameters();
    test_reanalysis_reasons_are_recorded();
    test_reanalysis_ranking_is_stable_and_order_independent();
    test_reanalysis_quota_per_source_and_slice();
    test_reanalysis_compute_budget_skips_oversized();
    test_reanalysis_source_floor_prevents_starvation();
    test_reanalysis_audit_and_provenance_json();
    test_reanalysis_audit_share_keeps_priority_slots();
    test_legacy_selection_audit_quota_keeps_priority_slots();
    test_legacy_selection_audit_is_order_independent();
    test_reanalysis_audit_rate_bounds();
    test_reanalysis_audit_fixed_seed_replay();
    test_reanalysis_audit_respects_source_quota();
    test_reanalysis_rejects_invalid_inputs();
    test_reanalysis_stream_planner_is_order_independent();
    test_reanalysis_stream_planner_matches_full_ranking_top_k();
    test_confidence_board_parameters_reject_invalid_values();
    return 0;
}
