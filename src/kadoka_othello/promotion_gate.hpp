#pragma once

#include <set>
#include <string>
#include <vector>

#include "kadoka_othello/artifact_adapters.hpp"
#include "kadoka_othello/artifact_envelope.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "PromotionGateInput": "昇格の判定に必要な材料（系譜・対象・隔離・実行環境）（#383・#398・#430）" },
  "フィールド": {
    "envelopes": "判定と系譜の集合",
    "decision_fingerprint": "昇格判定の fingerprint",
    "candidate_fingerprint": "昇格させるモデルの fingerprint",
    "required_types": "系譜に必要な種類",
    "training_and_tuning_games": "候補の学習と調整に使った対局",
    "final_holdout_games": "最終検証の対局",
    "fast_profile": "fast profile の昇格かどうか",
    "expected_environment": "昇格の基準になる実行環境",
    "actual_environment": "昇格の結果を出した実行環境"
  }
}
*/
struct PromotionGateInput {
    std::vector<ArtifactEnvelope> envelopes;
    std::string decision_fingerprint;
    std::string candidate_fingerprint;
    std::vector<ArtifactType> required_types;
    std::set<std::string> training_and_tuning_games;
    std::set<std::string> final_holdout_games;
    bool fast_profile{false};
    ExecutionEnvironment expected_environment;
    ExecutionEnvironment actual_environment;
};

/*
{
  "責務": { "PromotionGateReport": "昇格の判定の結果。失敗した確認と、警告の一覧（#383・#398・#430）" },
  "フィールド": {
    "passed": "失敗した確認が1つも無いか",
    "failed_checks": "失敗した確認の名前と理由",
    "warnings": "通ったが注意が必要な項目"
  }
}
*/
struct PromotionGateReport {
    bool passed{false};
    std::vector<std::string> failed_checks;
    std::vector<std::string> warnings;
};

/*
{
  "責務": { "evaluate_promotion_gate": "昇格の確認を全部行い、失敗と警告を1つの報告にまとめる（#383・#398・#430）" },
  "処理": [
    "target: 判定が候補を評価したこと（check_promotion_target）",
    "lineage: 判定の系譜に必要な種類が揃うこと（missing_lineage_types）",
    "holdout: 最終検証の対局が学習・調整に使われていないこと（check_final_holdout_isolated）",
    "environment: fast profile では実行環境の一致を要求し、それ以外は違いを警告にする（check_fast_profile_promotion）",
    "どれか1つでも失敗すれば passed は false。確認は全部行い、途中で止めない"
  ],
  "引数": { "input": "判定の材料" },
  "戻り値": { "PromotionGateReport": "判定の結果" }
}
*/
[[nodiscard]] PromotionGateReport evaluate_promotion_gate(const PromotionGateInput& input);

}  // namespace kadoka::othello
