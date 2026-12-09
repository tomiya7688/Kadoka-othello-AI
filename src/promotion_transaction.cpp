#include "kadoka_othello/promotion_transaction.hpp"

#include <stdexcept>

#include "kadoka_othello/artifact_adapters.hpp"

namespace kadoka::othello {

PromotionTransaction::PromotionTransaction(std::string champion) : champion_(std::move(champion)) {
    if (champion_.empty()) {
        throw std::invalid_argument("promotion requires a current champion fingerprint");
    }
}

void PromotionTransaction::prepare(
    const std::vector<ArtifactEnvelope>& envelopes,
    const std::string& decision_fingerprint,
    const std::string& candidate_fingerprint,
    const std::vector<ArtifactType>& required) {
    if (phase_ != PromotionPhase::Idle) {
        throw std::invalid_argument("promotion transaction can be prepared only once from idle");
    }
    // 検査は全て先に行い、どれかが失敗したら phase は変えない
    const ArtifactEnvelope* decision = nullptr;
    for (const ArtifactEnvelope& envelope : envelopes) {
        if (envelope.fingerprint == decision_fingerprint) decision = &envelope;
    }
    if (decision == nullptr) {
        throw std::invalid_argument("promotion decision is not in the envelope set");
    }
    require_lineage_types(envelopes, decision_fingerprint, required);
    check_promotion_target(*decision, candidate_fingerprint, candidate_fingerprint);
    candidate_ = candidate_fingerprint;
    phase_ = PromotionPhase::Prepared;
}

void PromotionTransaction::commit() {
    if (phase_ != PromotionPhase::Prepared) {
        throw std::invalid_argument("promotion can be committed only after prepare");
    }
    champion_ = candidate_;
    phase_ = PromotionPhase::Committed;
}

void PromotionTransaction::abort() {
    if (phase_ != PromotionPhase::Prepared) {
        throw std::invalid_argument("promotion can be aborted only after prepare");
    }
    phase_ = PromotionPhase::Aborted;
}

}  // namespace kadoka::othello
