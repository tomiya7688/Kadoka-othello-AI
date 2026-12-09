#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/artifact_adapters.hpp"
#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/promotion_transaction.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

ArtifactEnvelope named(const std::string& name, ArtifactType type, std::vector<ArtifactRef> parents = {}) {
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.test_artifact";
    envelope.schema_version = 1;
    envelope.type = type;
    envelope.parents = std::move(parents);
    envelope.code_fingerprint = fingerprint_bytes("code");
    envelope.config_fingerprint = fingerprint_bytes(name);
    envelope.rules_identity = "standard.v1";
    envelope.board_size = 8;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

ArtifactRef ref(const ArtifactEnvelope& envelope) {
    return ArtifactRef{envelope.type, envelope.fingerprint, std::nullopt};
}

template <typename Callable>
void expect_invalid(Callable&& callable) {
    bool rejected = false;
    try {
        callable();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 準備と確定の順で、確定の時だけチャンピオンが変わる（#398）
void test_champion_changes_only_on_commit() {
    const ArtifactEnvelope dataset = named("tx-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope candidate = named("tx-candidate", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope champion = named("tx-champion", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope decision = make_promotion_decision_envelope(
        PromotionDecision{}, fingerprint_bytes("code"), RulesetIdentity{GameVariant::Standard, 1},
        {ref(candidate), ref(champion)});
    const std::vector<ArtifactEnvelope> all{decision, candidate, champion, dataset};
    const std::vector<ArtifactType> needed{ArtifactType::Dataset, ArtifactType::Model};

    PromotionTransaction tx(champion.fingerprint);
    KADOKA_REQUIRE(tx.phase() == PromotionPhase::Idle);
    tx.prepare(all, decision.fingerprint, candidate.fingerprint, needed);
    KADOKA_REQUIRE(tx.phase() == PromotionPhase::Prepared);
    KADOKA_REQUIRE(tx.champion() == champion.fingerprint);
    tx.commit();
    KADOKA_REQUIRE(tx.phase() == PromotionPhase::Committed);
    KADOKA_REQUIRE(tx.champion() == candidate.fingerprint);
}

// 準備せずに確定・取り消しはできず、確定後の再利用も拒否し、チャンピオンは変わらない（#398）
void test_out_of_order_steps_are_rejected() {
    const ArtifactEnvelope dataset = named("tx2-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope candidate = named("tx2-candidate", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope champion = named("tx2-champion", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope decision = make_promotion_decision_envelope(
        PromotionDecision{}, fingerprint_bytes("code"), RulesetIdentity{GameVariant::Standard, 1},
        {ref(candidate), ref(champion)});
    const std::vector<ArtifactEnvelope> all{decision, candidate, champion, dataset};
    const std::vector<ArtifactType> needed{ArtifactType::Dataset};

    PromotionTransaction tx(champion.fingerprint);
    expect_invalid([&] { tx.commit(); });
    expect_invalid([&] { tx.abort(); });
    KADOKA_REQUIRE(tx.champion() == champion.fingerprint);

    // 評価していない候補の準備は失敗し、phase も変えない
    expect_invalid([&] { tx.prepare(all, decision.fingerprint, fingerprint_bytes("unseen"), needed); });
    KADOKA_REQUIRE(tx.phase() == PromotionPhase::Idle);

    // 系譜が足りない（Benchmark が無い）時も準備は失敗する
    expect_invalid([&] {
        tx.prepare(all, decision.fingerprint, candidate.fingerprint, {ArtifactType::Benchmark});
    });
    KADOKA_REQUIRE(tx.phase() == PromotionPhase::Idle);

    // 取り消しは champion を変えず、取り消し後の確定は拒否する
    tx.prepare(all, decision.fingerprint, candidate.fingerprint, needed);
    tx.abort();
    KADOKA_REQUIRE(tx.phase() == PromotionPhase::Aborted);
    KADOKA_REQUIRE(tx.champion() == champion.fingerprint);
    expect_invalid([&] { tx.commit(); });
    expect_invalid([&] { tx.prepare(all, decision.fingerprint, candidate.fingerprint, needed); });
}

}  // namespace

int main() {
    try {
        test_champion_changes_only_on_commit();
        test_out_of_order_steps_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "promotion transaction tests: OK\n";
    return 0;
}
