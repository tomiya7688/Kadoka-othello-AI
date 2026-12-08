#include "kadoka_othello/risk_calibration.hpp"
#include "test_support.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::othello;

namespace {

// 引数の関数が invalid_argument を投げるかを確かめる
template <typename Fn> bool throws_invalid_argument(Fn&& fn) {
    try {
        static_cast<void>(fn());
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// 文字列が含まれるかを判定する
bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

CalibratedRoutingScore routing(double confidence) {
    CalibratedRoutingScore score;
    score.final_routing_confidence = confidence;
    score.calibrator_id = "test";
    return score;
}

// 盤面と段階を指定した教師付き sample を作る
RiskLabeledSample make_sample(const std::string& id, double p_cat_raw, bool catastrophic, std::size_t board_size = 8,
                              const std::string& phase = "midgame",
                              TeacherLevel level = TeacherLevel::kExact, double routing_confidence = 0.9) {
    RiskLabeledSample sample;
    sample.sample_id = id;
    sample.raw.p_catastrophic = p_cat_raw;
    sample.raw.p_safe_within_regret = 1.0 - p_cat_raw;
    sample.catastrophic = catastrophic;
    sample.safe_within_regret = !catastrophic;
    sample.board_size = board_size;
    sample.phase = phase;
    sample.teacher_level = level;
    sample.tags = {"synthetic"};
    sample.routing = routing(routing_confidence);
    return sample;
}

// 過信した raw 確率を持つ合成 dataset を作る。真の壊滅確率は 0.5 * raw + 0.25 とし、
// 10個の raw 区間ごとに n 件ずつ、決定的な割合で正解を並べる
std::vector<RiskLabeledSample> make_overconfident_set(const std::string& prefix, std::size_t n_per_bin,
                                                      std::size_t board_size = 8,
                                                      const std::string& phase = "midgame") {
    std::vector<RiskLabeledSample> samples;
    for (std::size_t bin = 0; bin < 10; ++bin) {
        const double raw = (static_cast<double>(bin) + 0.5) / 10.0;
        const auto positives = static_cast<std::size_t>(std::llround(static_cast<double>(n_per_bin) * (0.5 * raw + 0.25)));
        for (std::size_t j = 0; j < n_per_bin; ++j) {
            samples.push_back(make_sample(prefix + std::to_string(bin) + "-" + std::to_string(j), raw, j < positives,
                                          board_size, phase));
        }
    }
    return samples;
}

RiskFitContext make_fit_context(const std::vector<std::string>& training_ids = {}) {
    RiskFitContext context;
    context.model_id = "risk-test";
    context.model_version = "v1";
    context.calibration_dataset_id = "calib-2026-12";
    context.training_dataset_id = "train-2026-12";
    context.training_sample_ids = training_ids;
    return context;
}

RiskEvalContext make_eval_context() {
    RiskEvalContext context;
    context.dataset_version = "holdout-2026-12";
    return context;
}

// 入力をほぼそのまま返す（傾き1・切片0）の Platt 校正器を持つモデルを作る
RiskCalibrationModel identity_model() {
    RiskCalibrationModel model;
    model.model_id = "identity";
    model.model_version = "v1";
    model.calibration_dataset_id = "calib";
    model.training_dataset_id = "train";
    model.options.method = RiskCalibrationMethod::kPlatt;
    model.catastrophic.global.method = RiskCalibrationMethod::kPlatt;
    model.catastrophic.global.slope = 1.0;
    model.catastrophic.global.intercept = 0.0;
    model.safe_within_regret.global = model.catastrophic.global;
    return model;
}

RiskThresholdProfile profile_with(const std::string& id, double hard, double soft) {
    RiskThresholdProfile profile;
    profile.profile_id = id;
    profile.hard_reject_threshold = hard;
    profile.soft_penalty_threshold = soft;
    return profile;
}

RiskThresholdProfileSet default_profiles() {
    RiskThresholdProfileSet profiles;
    profiles.fallback = profile_with("default", 0.9, 0.5);
    return profiles;
}

// 生の確率が有限で、0〜1に入っているかを確かめる
bool unit_finite(double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

// 1件の候補を作る。校正済み p_catastrophic と p_safe、routing 信頼度を指定する
RiskCandidateMove candidate(const std::string& id, double p_cat, double p_safe, double routing_confidence) {
    RiskCandidateMove move;
    move.move_id = id;
    move.risk.p_catastrophic = p_cat;
    move.risk.p_safe_within_regret = p_safe;
    move.routing = routing(routing_confidence);
    return move;
}

void test_platt_fit_corrects_overconfidence() {
    const auto samples = make_overconfident_set("cal-", 100);
    std::vector<double> raw;
    std::vector<bool> label;
    for (const auto& s : samples) {
        raw.push_back(s.raw.p_catastrophic);
        label.push_back(s.catastrophic);
    }
    const FittedCalibrator fitted = fit_calibrator(raw, label, RiskCalibrationMethod::kPlatt);
    // 真の関係は 0.5 * raw + 0.25。raw 0.95 は 0.725 付近へ下がるはず
    const double high = apply_fitted_calibrator(fitted, 0.95);
    KADOKA_REQUIRE(unit_finite(high));
    KADOKA_REQUIRE(std::abs(high - 0.725) < 0.05);
    const double low = apply_fitted_calibrator(fitted, 0.05);
    KADOKA_REQUIRE(unit_finite(low));
    KADOKA_REQUIRE(std::abs(low - 0.275) < 0.05);
    KADOKA_REQUIRE(fitted.fit_count == samples.size());
}

void test_temperature_fit_is_finite_and_softens() {
    const auto samples = make_overconfident_set("temp-", 100);
    std::vector<double> raw;
    std::vector<bool> label;
    for (const auto& s : samples) {
        raw.push_back(s.raw.p_catastrophic);
        label.push_back(s.catastrophic);
    }
    const FittedCalibrator fitted = fit_calibrator(raw, label, RiskCalibrationMethod::kTemperature);
    // 過信を弱めるので温度は1より大きくなるはず
    KADOKA_REQUIRE(std::isfinite(fitted.temperature) && fitted.temperature > 1.0);
    const double high = apply_fitted_calibrator(fitted, 0.95);
    KADOKA_REQUIRE(unit_finite(high) && high < 0.95);
}

void test_isotonic_pools_violations_and_is_monotone() {
    // 0.2:正, 0.4:誤, 0.6:正, 0.8:誤 は PAV で 0.4 までと 0.8 までの2段に結合され、どちらも 0.5 になる
    const FittedCalibrator fitted = fit_calibrator({0.2, 0.4, 0.6, 0.8}, {true, false, true, false},
                                                   RiskCalibrationMethod::kIsotonic);
    KADOKA_REQUIRE(fitted.steps.size() == 2);
    KADOKA_REQUIRE(std::abs(fitted.steps[0].value - 0.5) < 1e-12);
    KADOKA_REQUIRE(std::abs(fitted.steps[1].value - 0.5) < 1e-12);
    KADOKA_REQUIRE(std::abs(apply_fitted_calibrator(fitted, 0.2) - 0.5) < 1e-12);
    KADOKA_REQUIRE(std::abs(apply_fitted_calibrator(fitted, 0.95) - 0.5) < 1e-12);

    // 合成 dataset の isotonic は非減少であるべき
    const auto samples = make_overconfident_set("iso-", 50);
    std::vector<double> raw;
    std::vector<bool> label;
    for (const auto& s : samples) {
        raw.push_back(s.raw.p_catastrophic);
        label.push_back(s.catastrophic);
    }
    const FittedCalibrator iso = fit_calibrator(raw, label, RiskCalibrationMethod::kIsotonic);
    double previous = -1.0;
    for (std::size_t i = 0; i <= 100; ++i) {
        const double value = apply_fitted_calibrator(iso, static_cast<double>(i) / 100.0);
        KADOKA_REQUIRE(unit_finite(value));
        KADOKA_REQUIRE(value >= previous);
        previous = value;
    }
}

void test_fit_rejects_invalid_inputs() {
    KADOKA_REQUIRE(throws_invalid_argument([] {
        return fit_calibrator({0.2, 0.4}, {true, true}, RiskCalibrationMethod::kPlatt);
    }));
    KADOKA_REQUIRE(throws_invalid_argument([] {
        return fit_calibrator({0.2, std::nan("")}, {true, false}, RiskCalibrationMethod::kTemperature);
    }));
    KADOKA_REQUIRE(throws_invalid_argument([] {
        return fit_calibrator({0.2, 1.5}, {true, false}, RiskCalibrationMethod::kIsotonic);
    }));
    KADOKA_REQUIRE(throws_invalid_argument([] { return fit_calibrator({0.2}, {true, false}, RiskCalibrationMethod::kPlatt); }));
    KADOKA_REQUIRE(throws_invalid_argument([] { return fit_calibrator({}, {}, RiskCalibrationMethod::kPlatt); }));
    KADOKA_REQUIRE(throws_invalid_argument([] { return risk_bucket_key(7, "midgame"); }));
    KADOKA_REQUIRE(throws_invalid_argument([] { return risk_bucket_key(8, "late"); }));
    KADOKA_REQUIRE(risk_calibration_method_name(RiskCalibrationMethod::kIsotonic) == "isotonic");
}

void test_calibration_and_training_datasets_are_separated() {
    const auto samples = make_overconfident_set("sep-", 10);
    // 校正 dataset と学習 dataset が同じ版なら拒否する
    RiskFitContext same = make_fit_context();
    same.training_dataset_id = same.calibration_dataset_id;
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        return fit_risk_calibration_model(samples, RiskCalibrationOptions{}, same);
    }));
    // 学習に使った sample が校正に混ざっていれば拒否する
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        return fit_risk_calibration_model(samples, RiskCalibrationOptions{}, make_fit_context({"sep-3-4"}));
    }));
    // sample_id の重複は拒否する
    auto duplicated = samples;
    duplicated.push_back(duplicated.front());
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        return fit_risk_calibration_model(duplicated, RiskCalibrationOptions{}, make_fit_context());
    }));
    // 空の版は拒否する
    RiskFitContext empty_id = make_fit_context();
    empty_id.model_id.clear();
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        return fit_risk_calibration_model(samples, RiskCalibrationOptions{}, empty_id);
    }));
}

void test_raw_and_calibrated_are_stored_separately_and_finite() {
    const auto samples = make_overconfident_set("rc-", 100);
    const RiskCalibrationModel model =
        fit_risk_calibration_model(samples, RiskCalibrationOptions{}, make_fit_context());
    const RiskRawScore raw{0.95, 0.05};
    const RiskScoreRecord record = calibrate_risk_score(model, raw, 8, "midgame");
    // raw は入力のまま保存され、calibrated とは別の値になる
    KADOKA_REQUIRE(record.raw.p_catastrophic == 0.95);
    KADOKA_REQUIRE(record.calibrated.p_catastrophic < 0.95);
    KADOKA_REQUIRE(record.catastrophic_bucket == "global");
    KADOKA_REQUIRE(record.safe_bucket == "global");
    // 端の値を含む grid で、どの出力も有限で0〜1に入る
    const std::vector<double> grid{0.0, 1e-12, 0.25, 0.5, 0.75, 1.0 - 1e-12, 1.0};
    for (double p : grid) {
        const RiskScoreRecord r = calibrate_risk_score(model, RiskRawScore{p, 1.0 - p}, 8, "midgame");
        KADOKA_REQUIRE(unit_finite(r.calibrated.p_catastrophic));
        KADOKA_REQUIRE(unit_finite(r.calibrated.p_safe_within_regret));
    }
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        return calibrate_risk_score(model, RiskRawScore{std::nan(""), 0.5}, 8, "midgame");
    }));
}

void test_bucket_calibrators_fall_back_to_global() {
    auto samples = make_overconfident_set("bkt-", 100, 8, "midgame");
    // 6x6 endgame は件数が少なく、bucket を作らず global へ落とす
    for (std::size_t i = 0; i < 5; ++i) {
        samples.push_back(make_sample("small-" + std::to_string(i), 0.9, i % 2 == 0, 6, "endgame"));
    }
    RiskCalibrationOptions options;
    options.use_buckets = true;
    options.min_bucket_samples = 30;
    const RiskCalibrationModel model = fit_risk_calibration_model(samples, options, make_fit_context());
    KADOKA_REQUIRE(model.catastrophic.buckets.count("board=8;phase=midgame") == 1);
    KADOKA_REQUIRE(model.catastrophic.buckets.count("board=6;phase=endgame") == 0);

    const RiskScoreRecord in_bucket = calibrate_risk_score(model, RiskRawScore{0.95, 0.05}, 8, "midgame");
    KADOKA_REQUIRE(in_bucket.catastrophic_bucket == "board=8;phase=midgame");
    const RiskScoreRecord fallback = calibrate_risk_score(model, RiskRawScore{0.95, 0.05}, 6, "endgame");
    KADOKA_REQUIRE(fallback.catastrophic_bucket == "global");
    KADOKA_REQUIRE(unit_finite(fallback.calibrated.p_catastrophic));
}

void test_model_json_round_trip() {
    auto samples = make_overconfident_set("json-", 100, 8, "midgame");
    RiskCalibrationOptions options;
    options.method = RiskCalibrationMethod::kTemperature;
    options.use_buckets = true;
    const RiskCalibrationModel model = fit_risk_calibration_model(samples, options, make_fit_context());
    const std::string json = risk_calibration_model_to_json(model);
    KADOKA_REQUIRE(contains(json, kRiskCalibrationModelFormat));
    const RiskCalibrationModel restored = parse_risk_calibration_model(json);
    // 書き直すと同じ文字列になり、校正の出力も同じになる
    KADOKA_REQUIRE(risk_calibration_model_to_json(restored) == json);
    for (double p : {0.0, 0.3, 0.95, 1.0}) {
        const RiskRawScore raw{p, 1.0 - p};
        const RiskScoreRecord a = calibrate_risk_score(model, raw, 8, "midgame");
        const RiskScoreRecord b = calibrate_risk_score(restored, raw, 8, "midgame");
        KADOKA_REQUIRE(a.calibrated.p_catastrophic == b.calibrated.p_catastrophic);
        KADOKA_REQUIRE(a.calibrated.p_safe_within_regret == b.calibrated.p_safe_within_regret);
    }
    KADOKA_REQUIRE(throws_invalid_argument([] { return parse_risk_calibration_model("{\"format\":\"other\"}"); }));
}

void test_profile_selection_and_json_round_trip() {
    RiskThresholdProfileSet profiles;
    profiles.fallback = profile_with("default", 0.9, 0.5);
    profiles.overrides["board=8;phase=midgame"] = profile_with("8-mid", 0.8, 0.4);
    profiles.overrides["board=8"] = profile_with("8", 0.85, 0.45);
    profiles.overrides["phase=endgame"] = profile_with("endgame", 0.95, 0.6);

    // 両方一致 > 盤面のみ > 段階のみ > 既定 の順に選ばれる
    KADOKA_REQUIRE(select_risk_profile(profiles, 8, "midgame").profile_id == "8-mid");
    KADOKA_REQUIRE(select_risk_profile(profiles, 8, "opening").profile_id == "8");
    KADOKA_REQUIRE(select_risk_profile(profiles, 6, "endgame").profile_id == "endgame");
    KADOKA_REQUIRE(select_risk_profile(profiles, 6, "midgame").profile_id == "default");

    const std::string json = risk_threshold_profiles_to_json(profiles);
    KADOKA_REQUIRE(contains(json, kRiskThresholdProfileFormat));
    const RiskThresholdProfileSet restored = parse_risk_threshold_profiles(json);
    KADOKA_REQUIRE(risk_threshold_profiles_to_json(restored) == json);
    KADOKA_REQUIRE(select_risk_profile(restored, 8, "midgame").hard_reject_threshold == 0.8);
    KADOKA_REQUIRE(select_risk_profile(restored, 6, "midgame").soft_penalty_threshold == 0.5);
}

void test_profile_validation_rejects_bad_values() {
    KADOKA_REQUIRE(throws_invalid_argument([] {
        validate_risk_threshold_profile(profile_with("x", 0.4, 0.5));  // soft が hard を超える
    }));
    KADOKA_REQUIRE(throws_invalid_argument([] {
        validate_risk_threshold_profile(profile_with("x", std::nan(""), 0.5));
    }));
    KADOKA_REQUIRE(throws_invalid_argument([] {
        RiskThresholdProfile p = profile_with("", 0.9, 0.5);
        validate_risk_threshold_profile(p);
    }));
    KADOKA_REQUIRE(throws_invalid_argument([] {
        RiskThresholdProfile p = profile_with("x", 0.9, 0.5);
        p.least_bad_fallback = "random";
        validate_risk_threshold_profile(p);
    }));
    RiskThresholdProfileSet bad_key = default_profiles();
    bad_key.overrides["board=7"] = profile_with("bad", 0.9, 0.5);
    KADOKA_REQUIRE(throws_invalid_argument([&] { return risk_threshold_profiles_to_json(bad_key); }));
}

void test_hard_filter_respects_minimum_confidence_guard() {
    const RiskThresholdProfile profile = profile_with("p", 0.9, 0.5);
    // 信頼できる高リスク手は hard reject、信頼できない高リスク手は hard reject せず soft penalty に留める
    const std::vector<RiskCandidateMove> moves{
        candidate("trusted-risky", 0.95, 0.02, 0.9),
        candidate("untrusted-risky", 0.95, 0.02, 0.1),
        candidate("safe", 0.05, 0.9, 0.9),
    };
    const RiskMoveDecision decision = decide_risk_filter(moves, profile);
    KADOKA_REQUIRE(decision.verdicts[0].hard_rejected);
    KADOKA_REQUIRE(!decision.verdicts[1].trusted);
    KADOKA_REQUIRE(!decision.verdicts[1].hard_rejected);
    KADOKA_REQUIRE(decision.verdicts[1].soft_penalized);
    KADOKA_REQUIRE(decision.hard_rejected_count == 1);
    KADOKA_REQUIRE(decision.chosen_index == 2);
    KADOKA_REQUIRE(!decision.least_bad_used);
}

void test_least_bad_fallback_when_safe_moves_are_too_few() {
    RiskThresholdProfile profile = profile_with("p", 0.9, 0.5);
    profile.minimum_safe_moves = 1;
    // 全部 hard reject で安全手が0件。least_bad として壊滅確率が最小の手を選ぶ
    const std::vector<RiskCandidateMove> moves{
        candidate("a", 0.97, 0.01, 0.9),
        candidate("b", 0.92, 0.01, 0.9),
        candidate("c", 0.99, 0.01, 0.9),
    };
    const RiskMoveDecision decision = decide_risk_filter(moves, profile);
    KADOKA_REQUIRE(decision.least_bad_used);
    KADOKA_REQUIRE(decision.chosen_index == 1);
    KADOKA_REQUIRE(decision.hard_rejected_count == 3);
    KADOKA_REQUIRE(throws_invalid_argument([&] { return decide_risk_filter({}, profile); }));
}

void test_ties_are_resolved_by_index() {
    const RiskThresholdProfile profile = profile_with("p", 0.9, 0.5);
    const std::vector<RiskCandidateMove> moves{
        candidate("first", 0.2, 0.8, 0.9),
        candidate("second", 0.2, 0.8, 0.9),
    };
    KADOKA_REQUIRE(decide_risk_filter(moves, profile).chosen_index == 0);
}

void test_holdout_hard_metrics_match_hand_counts() {
    // 恒等校正の model で、raw をそのまま校正済みの確率として使う
    const RiskCalibrationModel model = identity_model();
    std::vector<RiskLabeledSample> holdout;
    holdout.push_back(make_sample("tp", 0.95, true));                 // 拒否・壊滅 = 真の拒否
    holdout.push_back(make_sample("fp", 0.95, false));                // 拒否・非壊滅 = 安全手の損失
    holdout.push_back(make_sample("fn", 0.5, true));                  // 非拒否・壊滅 = false-safe
    holdout.push_back(make_sample("tn", 0.1, false));                 // 非拒否・非壊滅
    holdout.push_back(make_sample("untrusted", 0.95, true, 8, "midgame", TeacherLevel::kExact, 0.1));  // 信頼ガードで非拒否
    holdout.push_back(make_sample("excluded", 0.95, true, 8, "midgame", TeacherLevel::kGameResult));
    const RiskCalibrationReport report =
        evaluate_risk_calibration(holdout, model, default_profiles(), make_eval_context());
    KADOKA_REQUIRE(report.input_count == 6);
    KADOKA_REQUIRE(report.excluded_low_teacher_count == 1);
    KADOKA_REQUIRE(report.hard.count == 5);
    KADOKA_REQUIRE(report.hard.catastrophic_count == 3);
    KADOKA_REQUIRE(report.hard.hard_rejected_count == 2);
    KADOKA_REQUIRE(report.hard.true_reject_count == 1);
    KADOKA_REQUIRE(std::abs(report.hard.precision - 0.5) < 1e-12);
    KADOKA_REQUIRE(std::abs(report.hard.recall - 1.0 / 3.0) < 1e-12);
    KADOKA_REQUIRE(std::abs(report.hard.coverage - 0.4) < 1e-12);
    KADOKA_REQUIRE(report.hard.false_safe_count == 2);
    KADOKA_REQUIRE(std::abs(report.hard.false_safe_rate - 0.4) < 1e-12);
    KADOKA_REQUIRE(report.hard.false_risk_count == 1);
    KADOKA_REQUIRE(std::abs(report.hard.false_risk_rate - 0.2) < 1e-12);
    // 不変条件: 拒否は真の拒否と誤拒否に分かれ、壊滅は真の拒否と false-safe に分かれる
    KADOKA_REQUIRE(report.hard.true_reject_count + report.hard.false_risk_count == report.hard.hard_rejected_count);
    KADOKA_REQUIRE(report.hard.true_reject_count + report.hard.false_safe_count == report.hard.catastrophic_count);
}

void test_report_contains_reliability_artifact_and_raw_comparison() {
    const auto calibration = make_overconfident_set("rep-cal-", 100);
    const RiskCalibrationModel model =
        fit_risk_calibration_model(calibration, RiskCalibrationOptions{}, make_fit_context());
    auto holdout = make_overconfident_set("rep-hold-", 50);
    holdout.push_back(make_sample("rep-game-result", 0.5, false, 8, "midgame", TeacherLevel::kGameResult));
    const RiskCalibrationReport report =
        evaluate_risk_calibration(holdout, model, default_profiles(), make_eval_context());
    KADOKA_REQUIRE(report.excluded_low_teacher_count == 1);
    // 校正後の Brier は、過信した raw より小さい（校正の効果）
    KADOKA_REQUIRE(report.catastrophic_calibrated.overall.brier < report.catastrophic_raw.overall.brier);
    KADOKA_REQUIRE(std::isfinite(report.catastrophic_calibrated.overall.ece));
    KADOKA_REQUIRE(std::isfinite(report.safe_calibrated.overall.nll));

    const std::string json = risk_calibration_report_to_json(report);
    KADOKA_REQUIRE(contains(json, kRiskCalibrationReportFormat));
    KADOKA_REQUIRE(contains(json, "\"catastrophic_calibrated\":{\"format\":\"kadoka.calibration_report.v1\""));
    KADOKA_REQUIRE(contains(json, "\"catastrophic_raw\":"));
    KADOKA_REQUIRE(contains(json, "\"bins\":["));
    KADOKA_REQUIRE(contains(json, "\"false_safe\":{\"count\""));
    KADOKA_REQUIRE(contains(json, "\"method\":\"platt\""));

    KADOKA_REQUIRE(throws_invalid_argument([&] {
        std::vector<RiskLabeledSample> none{make_sample("low", 0.5, true, 8, "midgame", TeacherLevel::kGameResult)};
        return evaluate_risk_calibration(none, model, default_profiles(), make_eval_context());
    }));
    RiskEvalContext no_version;
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        return evaluate_risk_calibration(holdout, model, default_profiles(), no_version);
    }));
}

void test_method_comparison_lists_all_methods() {
    const auto calibration = make_overconfident_set("cmp-cal-", 100);
    const auto holdout = make_overconfident_set("cmp-hold-", 50);
    const auto rows = compare_risk_calibration_methods(calibration, holdout, RiskCalibrationOptions{},
                                                       make_fit_context(), default_profiles(), make_eval_context());
    KADOKA_REQUIRE(rows.size() == 3);
    KADOKA_REQUIRE(rows[0].method == "platt");
    KADOKA_REQUIRE(rows[1].method == "temperature");
    KADOKA_REQUIRE(rows[2].method == "isotonic");
    for (const auto& row : rows) {
        KADOKA_REQUIRE(std::isfinite(row.catastrophic_brier) && std::isfinite(row.safe_nll));
    }
}

}  // namespace

int main() {
    test_platt_fit_corrects_overconfidence();
    test_temperature_fit_is_finite_and_softens();
    test_isotonic_pools_violations_and_is_monotone();
    test_fit_rejects_invalid_inputs();
    test_calibration_and_training_datasets_are_separated();
    test_raw_and_calibrated_are_stored_separately_and_finite();
    test_bucket_calibrators_fall_back_to_global();
    test_model_json_round_trip();
    test_profile_selection_and_json_round_trip();
    test_profile_validation_rejects_bad_values();
    test_hard_filter_respects_minimum_confidence_guard();
    test_least_bad_fallback_when_safe_moves_are_too_few();
    test_ties_are_resolved_by_index();
    test_holdout_hard_metrics_match_hand_counts();
    test_report_contains_reliability_artifact_and_raw_comparison();
    test_method_comparison_lists_all_methods();
    return 0;
}
