#include "kadoka_othello/calibration_eval.hpp"
#include "test_support.hpp"

#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::othello;

namespace {

// 指定した例外が投げられることを確かめる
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

// 1件の holdout sample を作る
CalibrationEvalSample make_sample(const std::string& id, double confidence, bool correct, std::size_t board_size = 8,
                                  const std::string& phase = "midgame", TeacherLevel level = TeacherLevel::kExact,
                                  std::vector<std::string> tags = {"exact_endgame"}) {
    CalibrationEvalSample sample;
    sample.sample_id = id;
    sample.confidence = confidence;
    sample.correct = correct;
    sample.board_size = board_size;
    sample.phase = phase;
    sample.teacher_level = level;
    sample.tags = std::move(tags);
    return sample;
}

// 60件の exact 教師 holdout を作る。confidence は一定で、10件中 correct_per_ten 件を正解にする
std::vector<CalibrationEvalSample> make_exact_holdout(double confidence, std::size_t correct_per_ten) {
    std::vector<CalibrationEvalSample> samples;
    for (std::size_t i = 0; i < 60; ++i) {
        samples.push_back(make_sample("exact-" + std::to_string(i), confidence, (i % 10) < correct_per_ten));
    }
    return samples;
}

CalibrationEvalContext make_context(const std::string& calibrator) {
    CalibrationEvalContext context;
    context.calibrator_id = calibrator;
    context.calibrator_version = "v1";
    context.dataset_version = "holdout-2026-12";
    return context;
}

// 基準用の既定 gate。個別テストで閾値だけ変える
CalibrationGateProfile default_profile() {
    return CalibrationGateProfile{};
}

// 既知の値で ECE・Brier・NLL・高confidence誤り率・false-safe/false-risk・AUROC を確かめる
void test_metrics_match_hand_computed_values() {
    CalibrationEvalOptions options;
    options.bin_count = 2;
    options.high_confidence_threshold = 0.8;
    options.trust_threshold = 0.5;

    const std::vector<CalibrationEvalSample> samples = {
        make_sample("a", 0.9, true),
        make_sample("b", 0.9, false),
        make_sample("c", 0.2, false),
        make_sample("d", 0.2, true),
    };
    const CalibrationMetrics m = compute_calibration_metrics(samples, options);

    // 区間ごとに |正答率 - 平均confidence| を件数で重み付けして平均する
    KADOKA_REQUIRE(m.count == 4);
    KADOKA_REQUIRE(m.correct_count == 2);
    KADOKA_REQUIRE(std::abs(m.ece - 0.35) < 1e-12);
    KADOKA_REQUIRE(std::abs(m.brier - 0.375) < 1e-12);
    KADOKA_REQUIRE(std::abs(m.nll - 1.060131768) < 1e-6);
    KADOKA_REQUIRE(m.high_confidence_count == 2);
    KADOKA_REQUIRE(m.high_confidence_error_count == 1);
    KADOKA_REQUIRE(std::abs(m.high_confidence_error_rate - 0.5) < 1e-12);
    KADOKA_REQUIRE(m.false_safe_count == 1);
    KADOKA_REQUIRE(std::abs(m.false_safe_rate - 0.25) < 1e-12);
    KADOKA_REQUIRE(m.false_risk_count == 1);
    KADOKA_REQUIRE(std::abs(m.false_risk_rate - 0.25) < 1e-12);
    // 誤りと正解が同じ信頼度で混ざるため、順位の同点は平均順位になり AUROC は 0.5
    KADOKA_REQUIRE(m.auroc.has_value());
    KADOKA_REQUIRE(std::abs(*m.auroc - 0.5) < 1e-12);

    KADOKA_REQUIRE(m.bins.size() == 2);
    KADOKA_REQUIRE(m.bins[0].count == 2);
    KADOKA_REQUIRE(m.bins[0].error_count == 1);
    KADOKA_REQUIRE(std::abs(m.bins[0].mean_confidence - 0.2) < 1e-12);
    KADOKA_REQUIRE(std::abs(m.bins[0].accuracy - 0.5) < 1e-12);
    KADOKA_REQUIRE(m.bins[1].count == 2);
    KADOKA_REQUIRE(std::abs(m.bins[1].mean_confidence - 0.9) < 1e-12);
}

// 誤りを低confidenceへ正しく置けば AUROC は 1、全て正解なら AUROC は無し
void test_auroc_is_defined_only_with_both_classes() {
    CalibrationEvalOptions options;

    const std::vector<CalibrationEvalSample> separable = {
        make_sample("ok", 0.9, true),
        make_sample("bad", 0.1, false),
    };
    const auto perfect = compute_calibration_metrics(separable, options);
    KADOKA_REQUIRE(perfect.auroc.has_value());
    KADOKA_REQUIRE(std::abs(*perfect.auroc - 1.0) < 1e-12);

    const std::vector<CalibrationEvalSample> all_correct = {
        make_sample("ok1", 0.9, true),
        make_sample("ok2", 0.3, true),
    };
    const auto no_errors = compute_calibration_metrics(all_correct, options);
    KADOKA_REQUIRE(!no_errors.auroc.has_value());
}

// 入力順を変えても指標と報告の JSON は同じになる
void test_report_is_order_independent() {
    CalibrationEvalOptions options;
    std::vector<CalibrationEvalSample> samples;
    for (std::size_t i = 0; i < 30; ++i) {
        samples.push_back(make_sample("s" + std::to_string(i), static_cast<double>(i % 7) / 7.0, (i % 3) != 0,
                                      (i % 2) ? 6 : 10, (i % 2) ? "opening" : "endgame"));
    }
    std::vector<CalibrationEvalSample> reversed(samples.rbegin(), samples.rend());

    const auto ctx = make_context("cal");
    const std::string first = calibration_report_to_json(evaluate_calibration_holdout(samples, options, ctx));
    const std::string second = calibration_report_to_json(evaluate_calibration_holdout(reversed, options, ctx));
    KADOKA_REQUIRE(first == second);
}

// 無効な入力（NaN・範囲外・盤面・段階・分割数・閾値）を拒否する
void test_invalid_inputs_are_rejected() {
    CalibrationEvalOptions options;

    KADOKA_REQUIRE(throws_invalid_argument(
        [&] { return compute_calibration_metrics({make_sample("x", std::nan(""), true)}, options); }));
    KADOKA_REQUIRE(
        throws_invalid_argument([&] { return compute_calibration_metrics({make_sample("x", 1.5, true)}, options); }));
    KADOKA_REQUIRE(throws_invalid_argument(
        [&] { return compute_calibration_metrics({make_sample("x", 0.5, true, 7)}, options); }));
    KADOKA_REQUIRE(throws_invalid_argument(
        [&] { return compute_calibration_metrics({make_sample("x", 0.5, true, 8, "late")}, options); }));

    CalibrationEvalOptions zero_bins;
    zero_bins.bin_count = 0;
    KADOKA_REQUIRE(throws_invalid_argument([&] { return compute_calibration_metrics({}, zero_bins); }));
    CalibrationEvalOptions bad_threshold;
    bad_threshold.trust_threshold = -0.1;
    KADOKA_REQUIRE(throws_invalid_argument([&] { return compute_calibration_metrics({}, bad_threshold); }));
}

// holdout の前提（版・sample_id の一意性・空の holdout）を拒否する
void test_holdout_preconditions_are_enforced() {
    CalibrationEvalOptions options;
    const auto good = make_exact_holdout(0.9, 9);

    CalibrationEvalContext no_dataset = make_context("cal");
    no_dataset.dataset_version = "";
    KADOKA_REQUIRE(throws_invalid_argument([&] { return evaluate_calibration_holdout(good, options, no_dataset); }));

    CalibrationEvalContext no_calibrator = make_context("");
    KADOKA_REQUIRE(throws_invalid_argument([&] { return evaluate_calibration_holdout(good, options, no_calibrator); }));

    auto duplicated = good;
    duplicated[1].sample_id = duplicated[0].sample_id;
    KADOKA_REQUIRE(throws_invalid_argument(
        [&] { return evaluate_calibration_holdout(duplicated, options, make_context("cal")); }));

    // exact・strong search の sample が無い時は報告を作らない
    std::vector<CalibrationEvalSample> low_only = {
        make_sample("low", 0.9, true, 8, "midgame", TeacherLevel::kSingleEngine),
    };
    KADOKA_REQUIRE(
        throws_invalid_argument([&] { return evaluate_calibration_holdout(low_only, options, make_context("cal")); }));
}

// 教師品質の下限未満は除外して件数だけ残し、slice を board・phase・teacher・tag で作る
void test_holdout_teacher_filter_and_slices() {
    CalibrationEvalOptions options;
    std::vector<CalibrationEvalSample> samples = {
        make_sample("e1", 0.9, true, 6, "opening", TeacherLevel::kExact, {"exact_endgame", "exact_endgame"}),
        make_sample("s1", 0.7, false, 10, "endgame", TeacherLevel::kStrongSearch, {"engine_disagreement"}),
        make_sample("g1", 0.4, true, 8, "midgame", TeacherLevel::kGameResult, {}),
    };

    const CalibrationEvalReport report = evaluate_calibration_holdout(samples, options, make_context("cal"));

    KADOKA_REQUIRE(report.input_count == 3);
    KADOKA_REQUIRE(report.excluded_low_teacher_count == 1);
    KADOKA_REQUIRE(report.overall.count == 2);
    KADOKA_REQUIRE(report.slices.count("teacher=exact") == 1);
    KADOKA_REQUIRE(report.slices.count("teacher=strong_search") == 1);
    KADOKA_REQUIRE(report.slices.count("teacher=game_result") == 0);
    KADOKA_REQUIRE(report.slices.count("board_size=6") == 1);
    KADOKA_REQUIRE(report.slices.count("board_size=10") == 1);
    KADOKA_REQUIRE(report.slices.count("phase=opening") == 1);
    KADOKA_REQUIRE(report.slices.count("phase=endgame") == 1);
    KADOKA_REQUIRE(report.slices.count("tag=engine_disagreement") == 1);
    // 同じ tag を重ねて持つ sample は、その slice に1回だけ入る
    KADOKA_REQUIRE(report.slices.at("tag=exact_endgame").count == 1);
    KADOKA_REQUIRE(report.slices.count("board_size=8") == 0);
}

// 報告の JSON が format・評価条件・slice・reliability bin を含み、null の AUROC を書ける
void test_report_json_contains_artifact_fields() {
    CalibrationEvalOptions options;
    options.bin_count = 4;
    CalibrationEvalContext context = make_context("cal\"quoted");
    const auto report = evaluate_calibration_holdout({make_sample("x", 0.9, true)}, options, context);

    const std::string json = calibration_report_to_json(report);
    KADOKA_REQUIRE(contains(json, "\"format\":\"kadoka.calibration_report.v1\""));
    KADOKA_REQUIRE(contains(json, "\"calibrator_id\":\"cal\\\"quoted\""));
    KADOKA_REQUIRE(contains(json, "\"min_teacher_level\":\"strong_search\""));
    KADOKA_REQUIRE(contains(json, "\"bin_count\":4"));
    KADOKA_REQUIRE(contains(json, "\"slices\":{"));
    KADOKA_REQUIRE(contains(json, "\"teacher=exact\":{"));
    // 誤りが1件も無いので AUROC は null
    KADOKA_REQUIRE(contains(json, "\"auroc\":null"));
    KADOKA_REQUIRE(contains(json, "\"bins\":["));
}

// 同じ校正なら gate は通り、ECE が増える候補は exact slice の失敗として検出する
void test_gate_passes_identical_and_detects_exact_regression() {
    CalibrationEvalOptions options;
    const auto baseline = evaluate_calibration_holdout(make_exact_holdout(0.9, 9), options, make_context("base"));
    const auto same = evaluate_calibration_holdout(make_exact_holdout(0.9, 9), options, make_context("same"));

    const auto ok = compare_calibration_reports(same, baseline, default_profile());
    KADOKA_REQUIRE(ok.passed);
    KADOKA_REQUIRE(ok.failures.empty());
    KADOKA_REQUIRE(ok.compared_slice_count > 0);

    // 同じ confidence で正解率だけ落ちた候補は、ECE と高confidence誤り率の両方で失敗する
    const auto worse = evaluate_calibration_holdout(make_exact_holdout(0.9, 6), options, make_context("worse"));
    const auto bad = compare_calibration_reports(worse, baseline, default_profile());
    KADOKA_REQUIRE(!bad.passed);
    bool exact_failed = false;
    bool hc_failed = false;
    for (const auto& message : bad.failures) {
        if (contains(message, "teacher=exact"))
            exact_failed = true;
        if (contains(message, "高confidence誤り率"))
            hc_failed = true;
    }
    KADOKA_REQUIRE(exact_failed);
    KADOKA_REQUIRE(hc_failed);
}

// 必須 slice が無い候補、版の違う報告、閾値の違う報告は比較せず失敗にする
void test_gate_rejects_missing_required_slice_and_mismatched_reports() {
    CalibrationEvalOptions options;
    const auto baseline = evaluate_calibration_holdout(make_exact_holdout(0.9, 9), options, make_context("base"));

    // 候補を exact 教師以外だけで作ると、必須 slice が無くなる
    const std::vector<CalibrationEvalSample> no_exact = {
        make_sample("s", 0.9, true, 8, "midgame", TeacherLevel::kStrongSearch),
    };
    const auto candidate = evaluate_calibration_holdout(no_exact, options, make_context("cand"));
    const auto missing = compare_calibration_reports(candidate, baseline, default_profile());
    KADOKA_REQUIRE(!missing.passed);

    CalibrationEvalContext other_dataset = make_context("cand");
    other_dataset.dataset_version = "holdout-other";
    const auto other = evaluate_calibration_holdout(make_exact_holdout(0.9, 9), options, other_dataset);
    const auto version_gate = compare_calibration_reports(other, baseline, default_profile());
    KADOKA_REQUIRE(!version_gate.passed);
    KADOKA_REQUIRE(version_gate.compared_slice_count == 0);

    CalibrationEvalOptions other_bins;
    other_bins.bin_count = 5;
    const auto bins_gate = compare_calibration_reports(
        evaluate_calibration_holdout(make_exact_holdout(0.9, 9), other_bins, make_context("cand")), baseline,
        default_profile());
    KADOKA_REQUIRE(!bins_gate.passed);
}

// 基準で件数不足の slice は飛ばし、絶対上限は件数を満たす slice にだけ掛ける
void test_gate_skips_small_slices_and_applies_absolute_cap() {
    CalibrationEvalOptions options;
    const auto baseline = evaluate_calibration_holdout(make_exact_holdout(0.9, 9), options, make_context("base"));
    const auto bad = evaluate_calibration_holdout(make_exact_holdout(0.9, 6), options, make_context("bad"));

    // 件数閾値を60より大きくすると全 slice が飛ばされ、必須 slice も数えられない
    CalibrationGateProfile skip_all;
    skip_all.min_slice_count = 61;
    skip_all.max_ece_increase = 1.0;
    skip_all.max_high_confidence_error_rate_increase = 1.0;
    skip_all.required_slices = {};
    const auto skipped = compare_calibration_reports(bad, baseline, skip_all);
    KADOKA_REQUIRE(skipped.passed);
    KADOKA_REQUIRE(skipped.compared_slice_count == 0);
    KADOKA_REQUIRE(skipped.skipped_slice_count > 0);

    // 基準と候補が同じ悪さでも、ECE の絶対上限（0.15）で失敗する
    CalibrationGateProfile capped;
    capped.max_ece_increase = 1.0;
    capped.max_high_confidence_error_rate_increase = 1.0;
    const auto capped_result = compare_calibration_reports(bad, bad, capped);
    KADOKA_REQUIRE(!capped_result.passed);
    bool cap_failed = false;
    for (const auto& message : capped_result.failures) {
        if (contains(message, "上限"))
            cap_failed = true;
    }
    KADOKA_REQUIRE(cap_failed);
}

// gate の閾値が不正（負・NaN）なら比較を拒否する
void test_gate_rejects_invalid_profile() {
    CalibrationEvalOptions options;
    const auto report = evaluate_calibration_holdout(make_exact_holdout(0.9, 9), options, make_context("cal"));

    CalibrationGateProfile negative;
    negative.max_ece_increase = -0.1;
    KADOKA_REQUIRE(throws_invalid_argument([&] { return compare_calibration_reports(report, report, negative); }));

    CalibrationGateProfile nan_cap;
    nan_cap.max_slice_ece = std::nan("");
    KADOKA_REQUIRE(throws_invalid_argument([&] { return compare_calibration_reports(report, report, nan_cap); }));
}

// 盤面サイズ 6・8・10 と段階 3 種の合成 exact holdout を作る（実データは使わない）
// 各群は40件で、10件中の正解数は correct_per_ten(盤面サイズ, 段階) が決める
std::vector<CalibrationEvalSample>
make_board_phase_holdout(const std::function<std::size_t(std::size_t, const std::string&)>& correct_per_ten) {
    std::vector<CalibrationEvalSample> samples;
    const std::vector<std::size_t> boards = {6, 8, 10};
    const std::vector<std::string> phases = {"opening", "midgame", "endgame"};
    for (const std::size_t board : boards) {
        for (const auto& phase : phases) {
            const std::size_t correct = correct_per_ten(board, phase);
            for (std::size_t i = 0; i < 40; ++i) {
                const std::string id = "b" + std::to_string(board) + "-" + phase + "-" + std::to_string(i);
                samples.push_back(make_sample(id, 0.9, (i % 10) < correct, board, phase));
            }
        }
    }
    return samples;
}

// 失敗理由の中に needle を含むものがあるかを判定する
bool has_failure_containing(const CalibrationGateResult& result, const std::string& needle) {
    for (const auto& message : result.failures) {
        if (contains(message, needle))
            return true;
    }
    return false;
}

// 合成の盤面サイズ・段階 slice が揃い、同じ校正なら gate が通ることを確かめる（実データの代わり）
void test_board_size_and_phase_slices_on_synthetic_holdout() {
    CalibrationEvalOptions options;
    const auto samples = make_board_phase_holdout([](std::size_t, const std::string&) -> std::size_t { return 9; });
    const auto report = evaluate_calibration_holdout(samples, options, make_context("synthetic"));

    KADOKA_REQUIRE(report.input_count == 360);
    KADOKA_REQUIRE(report.excluded_low_teacher_count == 0);
    // board_size 3 群 + phase 3 群 + teacher=exact + tag=exact_endgame の計8 slice
    KADOKA_REQUIRE(report.slices.size() == 8);
    for (const std::string key : {"board_size=6", "board_size=8", "board_size=10", "phase=opening", "phase=midgame",
                                  "phase=endgame"}) {
        KADOKA_REQUIRE(report.slices.count(key) == 1);
        KADOKA_REQUIRE(report.slices.at(key).count == 120);
    }
    KADOKA_REQUIRE(report.slices.at("teacher=exact").count == 360);

    const std::string json = calibration_report_to_json(report);
    KADOKA_REQUIRE(contains(json, "\"board_size=10\":{"));
    KADOKA_REQUIRE(contains(json, "\"phase=endgame\":{"));

    const auto candidate = evaluate_calibration_holdout(samples, options, make_context("cand"));
    const auto same = compare_calibration_reports(candidate, report, default_profile());
    KADOKA_REQUIRE(same.passed);
    KADOKA_REQUIRE(same.compared_slice_count == 8);
    KADOKA_REQUIRE(same.skipped_slice_count == 0);
}

// 1つの盤面サイズだけ・1つの段階だけ悪化した候補を、その slice の失敗として検出する
void test_gate_flags_regression_on_single_board_size_and_phase() {
    CalibrationEvalOptions options;
    const auto baseline = evaluate_calibration_holdout(
        make_board_phase_holdout([](std::size_t, const std::string&) -> std::size_t { return 9; }), options,
        make_context("base"));

    // 10x10 だけ正答率が 0.6 へ落ちた候補は、board_size=10 の失敗になり、他の盤面サイズは失敗にしない
    const auto board_bad = evaluate_calibration_holdout(
        make_board_phase_holdout([](std::size_t board, const std::string&) -> std::size_t {
            return board == 10 ? 6 : 9;
        }),
        options, make_context("cand-board"));
    const auto board_result = compare_calibration_reports(board_bad, baseline, default_profile());
    KADOKA_REQUIRE(!board_result.passed);
    KADOKA_REQUIRE(has_failure_containing(board_result, "board_size=10"));
    KADOKA_REQUIRE(!has_failure_containing(board_result, "board_size=6"));
    KADOKA_REQUIRE(!has_failure_containing(board_result, "board_size=8"));

    // endgame だけ正答率が 0.5 へ落ちた候補は、phase=endgame の失敗になり、opening は失敗にしない
    const auto phase_bad = evaluate_calibration_holdout(
        make_board_phase_holdout([](std::size_t, const std::string& phase) -> std::size_t {
            return phase == "endgame" ? 5 : 9;
        }),
        options, make_context("cand-phase"));
    const auto phase_result = compare_calibration_reports(phase_bad, baseline, default_profile());
    KADOKA_REQUIRE(!phase_result.passed);
    KADOKA_REQUIRE(has_failure_containing(phase_result, "phase=endgame"));
    KADOKA_REQUIRE(!has_failure_containing(phase_result, "phase=opening"));
}

} // namespace

int main() {
    test_metrics_match_hand_computed_values();
    test_auroc_is_defined_only_with_both_classes();
    test_report_is_order_independent();
    test_invalid_inputs_are_rejected();
    test_holdout_preconditions_are_enforced();
    test_holdout_teacher_filter_and_slices();
    test_report_json_contains_artifact_fields();
    test_gate_passes_identical_and_detects_exact_regression();
    test_gate_rejects_missing_required_slice_and_mismatched_reports();
    test_gate_skips_small_slices_and_applies_absolute_cap();
    test_gate_rejects_invalid_profile();
    test_board_size_and_phase_slices_on_synthetic_holdout();
    test_gate_flags_regression_on_single_board_size_and_phase();
    return 0;
}
