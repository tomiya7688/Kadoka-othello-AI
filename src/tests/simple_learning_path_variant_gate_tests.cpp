// path-history 系 variant の採否 gate（#103）の合成データ検査。学習データ・棋譜は使わない

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "simple_learning/path_variant_gate.hpp"

#include "test_support.hpp"

using namespace kadoka::othello::simple_learning;

#define REQUIRE(expression) ::kadoka::othello::test::require((expression), #expression, __FILE__, __LINE__)

namespace {

// 全条件を満たす合成の実測値を作る（各テストで 1 か所だけ崩して使う）
PathVariantEvidence passing_evidence() {
    PathVariantEvidence evidence;
    evidence.variant_name = "path_conditioned";
    evidence.same_compute = true;
    evidence.target_gain = 0.02;
    evidence.target_gain_lower = 0.01;
    evidence.variance_delta = -0.001;
    evidence.unseen_gain = 0.0;
    evidence.global_delta = 0.001;
    evidence.league_evaluated = true;
    evidence.league_delta = 0.0;
    evidence.ablation_evaluated = true;
    evidence.shuffle_drop = 0.01;
    return evidence;
}

// 判定条件の名前の並び（固定の順）
const std::vector<std::string> kCheckNames = {
    "same_compute",
    "target_slice_gain",
    "intrinsic_consistency",
    "unseen_history",
    "global_holdout",
    "league_vs_champion",
    "history_ablation",
};

// 指定した名前の条件が不合格で、残りは合格であることを確かめる
void require_only_failed(const PathVariantGateReport& report, const std::string& failed_name) {
    REQUIRE(report.checks.size() == kCheckNames.size());
    REQUIRE(report.decision == PathVariantDecision::KeepPositionOnly);
    std::size_t failed_count = 0;
    for (std::size_t i = 0; i < report.checks.size(); ++i) {
        REQUIRE(report.checks[i].name == kCheckNames[i]);
        if (!report.checks[i].pass) {
            ++failed_count;
            REQUIRE(report.checks[i].name == failed_name);
        }
    }
    REQUIRE(failed_count == 1);
    REQUIRE(report.rejection_reasons.size() == 1);
    REQUIRE(report.rejection_reasons[0].find(failed_name) == 0);
}

// 全条件を満たす時だけ採用し、不合格の理由は空である
void test_all_pass_adopts() {
    const PathVariantGateReport report = evaluate_path_variant_gate(passing_evidence());
    REQUIRE(report.decision == PathVariantDecision::AdoptPathVariant);
    REQUIRE(report.checks.size() == kCheckNames.size());
    for (std::size_t i = 0; i < report.checks.size(); ++i) {
        REQUIRE(report.checks[i].name == kCheckNames[i]);
        REQUIRE(report.checks[i].pass);
    }
    REQUIRE(report.rejection_reasons.empty());
    REQUIRE(report.version == kPathVariantGateVersion);
    REQUIRE(report.variant_name == "path_conditioned");
}

// 1 つずつ崩すと、対応する条件だけが不合格になり、保守的に position-only を維持する
void test_each_single_failure_keeps_position_only() {
    {
        PathVariantEvidence e = passing_evidence();
        e.same_compute = false;
        require_only_failed(evaluate_path_variant_gate(e), "same_compute");
    }
    {
        // 改善の下限が 0 ちょうどは改善を示せていない（strict な比較）
        PathVariantEvidence e = passing_evidence();
        e.target_gain_lower = 0.0;
        require_only_failed(evaluate_path_variant_gate(e), "target_slice_gain");
    }
    {
        PathVariantEvidence e = passing_evidence();
        e.variance_delta = 0.002;
        require_only_failed(evaluate_path_variant_gate(e), "intrinsic_consistency");
    }
    {
        PathVariantEvidence e = passing_evidence();
        e.unseen_gain = -0.003;
        require_only_failed(evaluate_path_variant_gate(e), "unseen_history");
    }
    {
        PathVariantEvidence e = passing_evidence();
        e.global_delta = -0.004;
        require_only_failed(evaluate_path_variant_gate(e), "global_holdout");
    }
    {
        PathVariantEvidence e = passing_evidence();
        e.league_delta = -0.01;
        require_only_failed(evaluate_path_variant_gate(e), "league_vs_champion");
    }
    {
        // 経路を崩しても性能が落ちない＝寄与がない
        PathVariantEvidence e = passing_evidence();
        e.shuffle_drop = 0.0;
        require_only_failed(evaluate_path_variant_gate(e), "history_ablation");
    }
}

// 未実施の League・対照は合格にしない（fail closed）
void test_missing_evidence_fails_closed() {
    {
        PathVariantEvidence e = passing_evidence();
        e.league_evaluated = false;
        const PathVariantGateReport report = evaluate_path_variant_gate(e);
        REQUIRE(report.decision == PathVariantDecision::KeepPositionOnly);
        REQUIRE(report.checks[5].name == "league_vs_champion");
        REQUIRE(!report.checks[5].pass);
    }
    {
        PathVariantEvidence e = passing_evidence();
        e.ablation_evaluated = false;
        const PathVariantGateReport report = evaluate_path_variant_gate(e);
        REQUIRE(report.decision == PathVariantDecision::KeepPositionOnly);
        REQUIRE(report.checks[6].name == "history_ablation");
        REQUIRE(!report.checks[6].pass);
    }
}

// 閾値を緩めると合格になる境界。許容の内側は合格、外側は不合格
void test_profile_thresholds_are_respected() {
    PathVariantEvidence e = passing_evidence();
    e.unseen_gain = -0.003;
    PathVariantGateProfile loose;
    loose.max_unseen_regression = 0.005;
    REQUIRE(evaluate_path_variant_gate(e, loose).decision == PathVariantDecision::AdoptPathVariant);

    PathVariantGateProfile strict;
    strict.max_unseen_regression = 0.001;
    REQUIRE(evaluate_path_variant_gate(e, strict).decision == PathVariantDecision::KeepPositionOnly);

    // 改善の下限の閾値を上げると、改善が小さい variant は採用されない
    PathVariantGateProfile high_target;
    high_target.min_target_gain_lower = 0.02;
    REQUIRE(evaluate_path_variant_gate(passing_evidence(), high_target).decision ==
            PathVariantDecision::KeepPositionOnly);
}

// 不正な閾値・非有限な実測値は拒否する（採否が黙って緩まないように）
void test_invalid_inputs_are_rejected() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    {
        PathVariantGateProfile p;
        p.max_global_regression = -0.1;
        bool thrown = false;
        try {
            evaluate_path_variant_gate(passing_evidence(), p);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        REQUIRE(thrown);
    }
    {
        PathVariantEvidence e = passing_evidence();
        e.target_gain_lower = nan;
        bool thrown = false;
        try {
            evaluate_path_variant_gate(e);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        REQUIRE(thrown);
    }
    {
        PathVariantEvidence e = passing_evidence();
        e.shuffle_drop = inf;
        bool thrown = false;
        try {
            evaluate_path_variant_gate(e);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        REQUIRE(thrown);
    }
}

// 報告の JSON は同じ入力なら同じ文字列で、結論・条件の名前・理由を含む
void test_report_json_is_deterministic() {
    PathVariantEvidence e = passing_evidence();
    e.global_delta = -0.004;
    e.variant_name = "a\"b";
    const PathVariantGateReport report = evaluate_path_variant_gate(e);
    const std::string first = path_variant_gate_report_json(report);
    const std::string second = path_variant_gate_report_json(evaluate_path_variant_gate(e));
    REQUIRE(first == second);
    REQUIRE(first.find("\"decision\":\"keep_position_only\"") != std::string::npos);
    REQUIRE(first.find("\"name\":\"global_holdout\",\"pass\":false") != std::string::npos);
    REQUIRE(first.find("\"variant\":\"a\\\"b\"") != std::string::npos);
    REQUIRE(first.find("\"version\":\"kadoka.simple_learning.path_variant_gate.v1\"") != std::string::npos);

    const std::string adopted = path_variant_gate_report_json(evaluate_path_variant_gate(passing_evidence()));
    REQUIRE(adopted.find("\"decision\":\"adopt_path_variant\"") != std::string::npos);
    REQUIRE(adopted.find("\"rejection_reasons\":[]") != std::string::npos);
}

}  // namespace

int main() {
    try {
        test_all_pass_adopts();
        test_each_single_failure_keeps_position_only();
        test_missing_evidence_fails_closed();
        test_profile_thresholds_are_respected();
        test_invalid_inputs_are_rejected();
        test_report_json_is_deterministic();
    } catch (const std::exception& error) {
        std::cerr << "simple learning path variant gate tests failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "simple learning path variant gate tests passed\n";
    return 0;
}
