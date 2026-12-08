#include <exception>
#include <iostream>
#include <stdexcept>

#include "kadoka_othello/artifact_adapters.hpp"
#include "kadoka_othello/artifact_fingerprint.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

ArtifactRef model_ref(const char* name) {
    ArtifactRef ref;
    ref.type = ArtifactType::Model;
    ref.fingerprint = fingerprint_bytes(name);
    return ref;
}

DatasetProvenance sample_dataset() {
    DatasetProvenance p;
    p.source_type = "self_play";
    p.board_size = 8;
    p.generator_model = DatasetModelRef{"m1", "v1"};
    p.parent_dataset = std::string("parent");
    p.search_config = "greedy";
    p.relabel_history = {"r1", "r2"};
    p.created_at = "2026-01-01";
    p.license = "private";
    p.game_ids = {"g2", "g1", "g3"};
    return p;
}

PromotionDecision sample_decision() {
    PromotionDecision d;
    d.decision_id = "d1";
    d.promoted = true;
    d.reasons = {"score", "ci"};
    d.evaluation.profile_id = "p";
    d.evaluation.candidate_generation_id = "gen2";
    d.evaluation.champion_generation_id = "gen1";
    d.evaluation.game_ids = {"b", "a"};
    PromotionBoardMetrics board;
    board.board_size = 8;
    board.games = 10;
    board.score_rate = 0.6;
    d.evaluation.board_metrics = {board};
    return d;
}

// 規則の文字列は「規則名.v版」の形
void test_ruleset_text() {
    KADOKA_REQUIRE(ruleset_identity_text(RulesetIdentity{GameVariant::Standard, 1}) == "standard.v1");
    KADOKA_REQUIRE(ruleset_identity_text(RulesetIdentity{GameVariant::Misere, 2}) == "misere.v2");
}

// created_at と license は metadata なので fingerprint に影響しない
void test_dataset_metadata_is_excluded() {
    DatasetProvenance a = sample_dataset();
    DatasetProvenance b = sample_dataset();
    b.created_at = "2030-12-31";
    b.license = "public";
    KADOKA_REQUIRE(dataset_provenance_fingerprint(a) == dataset_provenance_fingerprint(b));
}

// 対局 ID の並びは影響しないが、再ラベル履歴の順序は影響する
void test_dataset_order_rules() {
    DatasetProvenance a = sample_dataset();
    DatasetProvenance games = sample_dataset();
    games.game_ids = {"g3", "g1", "g2"};
    KADOKA_REQUIRE(dataset_provenance_fingerprint(a) == dataset_provenance_fingerprint(games));

    DatasetProvenance relabel = sample_dataset();
    relabel.relabel_history = {"r2", "r1"};
    KADOKA_REQUIRE(dataset_provenance_fingerprint(a) != dataset_provenance_fingerprint(relabel));
}

// 検索設定が変わると別の Dataset になり、envelope も検証できる
void test_dataset_envelope_validates_and_changes_with_search_config() {
    const ArtifactEnvelope envelope = make_dataset_envelope(
        sample_dataset(),
        fingerprint_bytes("code"),
        RulesetIdentity{GameVariant::Standard, 1},
        {model_ref("m1")});
    validate_envelope(envelope);
    KADOKA_REQUIRE(envelope.type == ArtifactType::Dataset);
    KADOKA_REQUIRE(envelope.rules_identity == "standard.v1");
    KADOKA_REQUIRE(envelope.board_size == std::optional<std::size_t>{8});

    DatasetProvenance changed = sample_dataset();
    changed.search_config = "exact";
    const ArtifactEnvelope other = make_dataset_envelope(
        changed, fingerprint_bytes("code"), RulesetIdentity{GameVariant::Standard, 1}, {model_ref("m1")});
    KADOKA_REQUIRE(other.fingerprint != envelope.fingerprint);
}

// 不正な code_fingerprint は拒否する
void test_dataset_rejects_invalid_code_fingerprint() {
    bool rejected = false;
    try {
        static_cast<void>(make_dataset_envelope(sample_dataset(), "not-a-fingerprint", {}, {}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 昇格の結果・理由の順・指標のどれかが変わると、別の判定になる
void test_decision_fingerprint_follows_evidence() {
    const std::string base = promotion_decision_fingerprint(sample_decision());

    PromotionDecision promoted_flipped = sample_decision();
    promoted_flipped.promoted = false;
    KADOKA_REQUIRE(promotion_decision_fingerprint(promoted_flipped) != base);

    PromotionDecision reasons_reordered = sample_decision();
    reasons_reordered.reasons = {"ci", "score"};
    KADOKA_REQUIRE(promotion_decision_fingerprint(reasons_reordered) != base);

    PromotionDecision metric_changed = sample_decision();
    metric_changed.evaluation.board_metrics[0].score_rate = 0.61;
    KADOKA_REQUIRE(promotion_decision_fingerprint(metric_changed) != base);

    PromotionDecision missing_nodes = sample_decision();
    missing_nodes.evaluation.board_metrics[0].nodes_per_second = 0.0;
    KADOKA_REQUIRE(promotion_decision_fingerprint(missing_nodes) != base);
}

// 対局 ID の並びは判定の同一性に影響しない
void test_decision_game_order_does_not_matter() {
    PromotionDecision reordered = sample_decision();
    reordered.evaluation.game_ids = {"a", "b"};
    KADOKA_REQUIRE(promotion_decision_fingerprint(reordered) == promotion_decision_fingerprint(sample_decision()));
}

// 判定の envelope は Model の親だけを受け付け、盤面の一辺は空にする
void test_decision_envelope_requires_model_parents() {
    const ArtifactEnvelope envelope = make_promotion_decision_envelope(
        sample_decision(),
        fingerprint_bytes("code"),
        RulesetIdentity{GameVariant::Misere, 1},
        {model_ref("candidate"), model_ref("champion")});
    validate_envelope(envelope);
    KADOKA_REQUIRE(envelope.type == ArtifactType::PromotionDecision);
    KADOKA_REQUIRE(!envelope.board_size.has_value());
    KADOKA_REQUIRE(envelope.rules_identity == "misere.v1");

    ArtifactRef dataset_parent;
    dataset_parent.type = ArtifactType::Dataset;
    dataset_parent.fingerprint = fingerprint_bytes("dataset");
    bool rejected = false;
    try {
        static_cast<void>(make_promotion_decision_envelope(sample_decision(), fingerprint_bytes("code"), {}, {dataset_parent}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

}  // namespace

int main() {
    try {
        test_ruleset_text();
        test_dataset_metadata_is_excluded();
        test_dataset_order_rules();
        test_dataset_envelope_validates_and_changes_with_search_config();
        test_dataset_rejects_invalid_code_fingerprint();
        test_decision_fingerprint_follows_evidence();
        test_decision_game_order_does_not_matter();
        test_decision_envelope_requires_model_parents();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "artifact adapter tests: OK\n";
    return 0;
}
