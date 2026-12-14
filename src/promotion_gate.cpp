#include "kadoka_othello/promotion_gate.hpp"

#include <stdexcept>

#include "kadoka_othello/data_roles.hpp"

namespace kadoka::othello {

PromotionGateReport evaluate_promotion_gate(const PromotionGateInput& input) {
    PromotionGateReport report;
    // 1. 判定が候補を評価したこと。判定の envelope を探してから確かめる
    const ArtifactEnvelope* decision = nullptr;
    for (const ArtifactEnvelope& envelope : input.envelopes) {
        if (envelope.fingerprint == input.decision_fingerprint) decision = &envelope;
    }
    if (decision == nullptr) {
        report.failed_checks.push_back("target: the promotion decision is not in the envelope set");
    } else {
        try {
            check_promotion_target(*decision, input.candidate_fingerprint, input.candidate_fingerprint);
        } catch (const std::invalid_argument& error) {
            report.failed_checks.push_back(std::string("target: ") + error.what());
        }
    }
    // 2. 系譜が必要な種類を持つこと
    try {
        for (const ArtifactType type : missing_lineage_types(input.envelopes, input.decision_fingerprint, input.required_types)) {
            report.failed_checks.push_back("lineage: missing " + std::string(artifact_type_name(type)));
        }
    } catch (const std::invalid_argument& error) {
        report.failed_checks.push_back(std::string("lineage: ") + error.what());
    }
    // 3. 最終検証の隔離
    try {
        check_final_holdout_isolated(input.training_and_tuning_games, input.final_holdout_games);
    } catch (const std::invalid_argument& error) {
        report.failed_checks.push_back(std::string("holdout: ") + error.what());
    }
    // 4. 実行環境（fast profile は一致が必要、それ以外は警告）
    try {
        for (const std::string& warning :
             check_fast_profile_promotion(input.expected_environment, input.actual_environment, input.fast_profile)) {
            report.warnings.push_back(warning);
        }
    } catch (const std::invalid_argument& error) {
        report.failed_checks.push_back(std::string("environment: ") + error.what());
    }
    report.passed = report.failed_checks.empty();
    return report;
}

}  // namespace kadoka::othello
