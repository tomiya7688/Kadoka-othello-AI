#include "kadoka_othello/book_proposal.hpp"

#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::book_proposal;
using kadoka::othello::candidate_score::BundleStatus;
using kadoka::othello::candidate_score::CandidateScoreBundle;
using kadoka::othello::candidate_score::EngineMoveValue;
using kadoka::othello::candidate_score::EngineProvenance;
using kadoka::othello::candidate_score::EngineResult;
using kadoka::othello::candidate_score::build_candidate_score_bundle;

namespace {

// 評価の対象になる合法手（3 手）
std::vector<Position> legal3() {
    return {Position{2, 3}, Position{3, 2}, Position{4, 5}};
}

// engine の結果（provenance つき）
EngineResult engine(const std::string& id, std::vector<EngineMoveValue> values) {
    EngineResult r;
    r.provenance = EngineProvenance{id, "1", "depth=4", 1, std::nullopt};
    r.values = std::move(values);
    r.complete = true;
    return r;
}

// 2 engine とも (2,3) が最善で、(3,2) の regret は小さい（合格する標準の bundle）
CandidateScoreBundle good_bundle(const std::string& version = "book-v1") {
    return build_candidate_score_bundle(
        "key_a", version, {"route_1"}, legal3(),
        {engine("engine_a", {{Position{2, 3}, 1.0}, {Position{3, 2}, 0.9}, {Position{4, 5}, -1.0}}),
         engine("engine_b", {{Position{2, 3}, 2.0}, {Position{3, 2}, 1.8}, {Position{4, 5}, -2.0}})},
        std::nullopt);
}

// 提案の閾値（既定値）と Champion の文脈。checksum は bundle と同じ版
ProposalContext context_for(const std::string& checksum = "book-v1") {
    ProposalContext c;
    c.champion_checksum = checksum;
    c.generation = 3;
    return c;
}

// 既定の閾値
ProposalProfile profile() {
    return ProposalProfile{};
}

// 理由コードが含まれるか
bool has_reason(const BookProposal& p, const std::string& reason) {
    for (const auto& r : p.reasons) {
        if (r == reason) return true;
    }
    return false;
}

// 条件を満たす提案は eligible で、Add になる。Champion は変わらない
void test_good_bundle_is_eligible_add() {
    ProposalContext ctx = context_for();
    const auto before = ctx.champion.size();
    const BookProposal p = make_proposal(good_bundle(), ctx, profile());
    KADOKA_REQUIRE(p.eligibility == Eligibility::Eligible);
    KADOKA_REQUIRE(p.type == ProposalType::Add);
    KADOKA_REQUIRE(p.reasons.empty());
    KADOKA_REQUIRE(p.proposed_move.row == 2 && p.proposed_move.col == 3);
    KADOKA_REQUIRE(ctx.champion.size() == before);
    KADOKA_REQUIRE(p.proposal_id.rfind("prop-", 0) == 0);
}

// seed の entry と同じ局面は reject になり、変更の提案は作れない
void test_seed_lock_is_rejected() {
    ProposalContext ctx = context_for();
    ctx.champion["key_a"] = ChampionEntryView{Position{2, 3}, true, "seed_1"};
    const BookProposal p = make_proposal(good_bundle(), ctx, profile());
    KADOKA_REQUIRE(p.eligibility == Eligibility::Reject);
    KADOKA_REQUIRE(has_reason(p, "seed_locked_conflict"));
}

// unresolved の bundle は reject になる
void test_unresolved_bundle_is_rejected() {
    EngineResult bad = engine("engine_a", {});
    bad.failure = "crash";
    const auto b = build_candidate_score_bundle("key_a", "book-v1", {}, legal3(), {bad}, std::nullopt);
    KADOKA_REQUIRE(b.status == BundleStatus::Unresolved);
    const BookProposal p = make_proposal(b, context_for(), profile());
    KADOKA_REQUIRE(p.eligibility == Eligibility::Reject);
    KADOKA_REQUIRE(has_reason(p, "bundle_unresolved"));
}

// engine が割れて agreement が下限を下回ると hold になる
void test_low_agreement_is_held() {
    const auto b = build_candidate_score_bundle(
        "key_a", "book-v1", {}, legal3(),
        {engine("engine_a", {{Position{2, 3}, 1.0}, {Position{3, 2}, 0.0}, {Position{4, 5}, -1.0}}),
         engine("engine_b", {{Position{2, 3}, 0.0}, {Position{3, 2}, 1.0}, {Position{4, 5}, -1.0}})},
        std::nullopt);
    const BookProposal p = make_proposal(b, context_for(), profile());
    KADOKA_REQUIRE(p.eligibility == Eligibility::Hold);
    KADOKA_REQUIRE(has_reason(p, "low_agreement"));
}

// 提案手の regret が上限を超えると hold になる（閾値は緩めない）
void test_regret_over_limit_is_held() {
    ProposalProfile strict = profile();
    strict.max_regret = 0.01;  // 候補 engine_a の (2,3) は最善のため 0 だが、(3,2) は 0.1 ずれる
    const auto b = build_candidate_score_bundle(
        "key_a", "book-v1", {}, legal3(),
        {engine("engine_a", {{Position{2, 3}, 1.0}, {Position{3, 2}, 0.9}, {Position{4, 5}, -1.0}}),
         engine("engine_b", {{Position{2, 3}, 2.0}, {Position{3, 2}, 1.0}, {Position{4, 5}, -2.0}})},
        std::nullopt);
    // 提案手は (2,3)。engine_b の regret は 0 だが、engine_a は 0 なので、ここは合格する
    const BookProposal ok = make_proposal(b, context_for(), strict);
    KADOKA_REQUIRE(ok.eligibility == Eligibility::Eligible);
    // 閾値を超える regret を持つ手を提案にする（engine_b の最善を (3,2) に置き、(2,3) の regret を大きくする）
    const auto c = build_candidate_score_bundle(
        "key_a", "book-v1", {}, legal3(),
        {engine("engine_a", {{Position{2, 3}, 1.0}, {Position{3, 2}, 0.9}, {Position{4, 5}, -1.0}}),
         engine("engine_b", {{Position{2, 3}, 0.5}, {Position{3, 2}, 1.0}, {Position{4, 5}, -1.0}})},
        std::nullopt);
    ProposalProfile tight = profile();
    tight.max_regret = 0.2;
    tight.min_agreement = 0.5;
    const BookProposal p = make_proposal(c, context_for(), tight);
    KADOKA_REQUIRE(p.eligibility == Eligibility::Hold);
    KADOKA_REQUIRE(has_reason(p, "regret_over_limit"));
}

// 最悪応手の危険が立っている局面は hold になる（#480 の監査）
void test_worst_reply_risk_is_held() {
    ProposalContext ctx = context_for();
    ctx.worst_reply_risk["key_a"] = true;
    const BookProposal p = make_proposal(good_bundle(), ctx, profile());
    KADOKA_REQUIRE(p.eligibility == Eligibility::Hold);
    KADOKA_REQUIRE(has_reason(p, "worst_reply_risk"));
}

// 版が Champion と違う bundle は stale として hold になる
void test_stale_bundle_is_held() {
    const BookProposal p = make_proposal(good_bundle("book-v0"), context_for("book-v1"), profile());
    KADOKA_REQUIRE(p.eligibility == Eligibility::Hold);
    KADOKA_REQUIRE(has_reason(p, "stale_base"));
}

// 同じ手が Champion に既にあれば unchanged で hold になる
void test_unchanged_entry_is_held() {
    ProposalContext ctx = context_for();
    ctx.champion["key_a"] = ChampionEntryView{Position{2, 3}, false, "entry_1"};
    const BookProposal p = make_proposal(good_bundle(), ctx, profile());
    KADOKA_REQUIRE(p.eligibility == Eligibility::Hold);
    KADOKA_REQUIRE(has_reason(p, "unchanged"));
}

// 別の手の promoted entry は supersede として hold（#483 の手続きまで採用しない）
void test_different_move_is_supersede_pending() {
    ProposalContext ctx = context_for();
    ctx.champion["key_a"] = ChampionEntryView{Position{4, 5}, false, "entry_1"};
    const BookProposal p = make_proposal(good_bundle(), ctx, profile());
    KADOKA_REQUIRE(p.type == ProposalType::Supersede);
    KADOKA_REQUIRE(p.eligibility == Eligibility::Hold);
    KADOKA_REQUIRE(has_reason(p, "supersede_flow_pending"));
}

// 同じ局面で手が違う提案は衝突として両方 hold になり、重複は 1 件にする
void test_conflicting_proposals_are_held_and_deduplicated() {
    const BookProposal a = make_proposal(good_bundle(), context_for(), profile());
    BookProposal b = a;
    b.proposed_move = Position{3, 2};
    b.proposal_id = "prop-other";
    BookProposal dup = a;
    dup.proposal_id = "prop-zzz";
    const auto resolved = resolve_conflicts({a, b, dup});
    KADOKA_REQUIRE(resolved.size() == 2);
    for (const auto& p : resolved) {
        KADOKA_REQUIRE(p.eligibility == Eligibility::Hold);
        KADOKA_REQUIRE(has_reason(p, "conflicting_proposals"));
    }
}

// 差分は eligible の提案だけで作り、hold は含めない。Champion の残りは untouched になる
void test_diff_contains_only_eligible_changes() {
    const BookProposal eligible = make_proposal(good_bundle(), context_for(), profile());
    BookProposal other = eligible;
    other.position_key = "key_z";
    other.eligibility = Eligibility::Hold;
    std::map<std::string, ChampionEntryView> champion;
    champion["key_old"] = ChampionEntryView{Position{4, 5}, false, "old"};
    const ProposalDiff diff = diff_against_champion(champion, {eligible, other});
    KADOKA_REQUIRE(diff.added.size() == 1 && diff.added[0] == "key_a");
    KADOKA_REQUIRE(diff.changed.empty());
    KADOKA_REQUIRE(diff.untouched.size() == 1 && diff.untouched[0] == "key_old");
    const std::string json = proposal_diff_to_json(diff);
    KADOKA_REQUIRE(json.find("\"added\": [\"key_a\"]") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"format\": \"kadoka.book_proposal.v1\"") != std::string::npos);
}

// 型の名前が固定の文字列になる
void test_names_are_stable() {
    KADOKA_REQUIRE(proposal_type_name(ProposalType::Supersede) == "supersede");
    KADOKA_REQUIRE(eligibility_name(Eligibility::Reject) == "reject");
}

}  // namespace

int main() {
    try {
        test_good_bundle_is_eligible_add();
        test_seed_lock_is_rejected();
        test_unresolved_bundle_is_rejected();
        test_low_agreement_is_held();
        test_regret_over_limit_is_held();
        test_worst_reply_risk_is_held();
        test_stale_bundle_is_held();
        test_unchanged_entry_is_held();
        test_different_move_is_supersede_pending();
        test_conflicting_proposals_are_held_and_deduplicated();
        test_diff_contains_only_eligible_changes();
        test_names_are_stable();
    } catch (const std::exception& ex) {
        std::cerr << "book_proposal_tests failed: " << ex.what() << '\n';
        return 1;
    }
    std::cout << "book_proposal_tests passed\n";
    return 0;
}
