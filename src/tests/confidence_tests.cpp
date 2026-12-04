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

}  // namespace

int main() {
    test_factor_round_trip();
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
    return 0;
}
