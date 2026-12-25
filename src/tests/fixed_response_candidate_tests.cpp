#include "kadoka_othello/fixed_response_candidate.hpp"

#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/rules.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::fixed_response_candidate;
using candidate_score::BundleStatus;
using candidate_score::CandidateScoreBundle;
using candidate_score::EngineMoveValue;
using candidate_score::EngineResult;

namespace {

// 関数が指定の例外を投げることを確かめる
template <typename Ex, typename Fn>
void expect_throw(Fn fn) {
    bool thrown = false;
    try {
        fn();
    } catch (const Ex&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

// 判定の理由に指定の理由が含まれるか
bool has_reason(const FixedResponseCandidate& c, const std::string& reason) {
    for (const auto& r : c.reasons) {
        if (r == reason) return true;
    }
    return false;
}

// 盤面の文字列（. B W、行優先）から盤面を作る（合成データ）
Board board_from_string(std::size_t n, const std::string& text) {
    Board board(n);
    for (std::size_t r = 0; r < n; ++r) {
        for (std::size_t c = 0; c < n; ++c) {
            const char ch = text[r * n + c];
            const Cell cell = ch == 'B' ? Cell::Black : (ch == 'W' ? Cell::White : Cell::Empty);
            board.set(Position{r, c}, cell);
        }
    }
    return board;
}

// 試験に使う局面（8x8 の初期局面・黒番）の正準形と、その合法手（正準形の座標）
struct Fixture {
    PositionIdentity position;
    std::string key;
    std::vector<Position> legal;
};

Fixture make_fixture() {
    RulesetIdentity rules{GameVariant::Standard, 1};
    Board board(8);
    board.set(Position{3, 3}, Cell::White);
    board.set(Position{3, 4}, Cell::Black);
    board.set(Position{4, 3}, Cell::Black);
    board.set(Position{4, 4}, Cell::White);
    const CanonicalPositionIdentity canon =
        canonicalize_position_identity(make_position_identity(board, Player::Black, rules));
    Fixture f;
    f.position = canon.canonical;
    f.key = serialize_position_identity(f.position);
    const Board canonical_board = board_from_string(8, f.position.board);
    f.legal = rules::legal_moves(canonical_board, Player::Black);
    KADOKA_REQUIRE(f.legal.size() >= 4);
    return f;
}

// provenance を埋めた engine の結果（値は move と value の組）
EngineResult engine(const std::string& id, std::vector<EngineMoveValue> values, bool complete = true) {
    EngineResult r;
    r.provenance.engine_id = id;
    r.provenance.engine_version = "1.0";
    r.provenance.search_config = "depth=6";
    r.provenance.seed = 1;
    r.values = std::move(values);
    r.complete = complete;
    return r;
}

// 4 手の値を並べる（legal[0..3] に対応）
std::vector<EngineMoveValue> values4(const Fixture& f, double v0, double v1, double v2, double v3) {
    return {EngineMoveValue{f.legal[0], v0}, EngineMoveValue{f.legal[1], v1},
            EngineMoveValue{f.legal[2], v2}, EngineMoveValue{f.legal[3], v3}};
}

CandidateSource source_of(const Fixture& f) {
    CandidateSource s;
    s.route_id = "route-a";
    s.candidate_version = "cand-v1";
    s.source_ids = {"dataset-1", "game-7"};
    s.position = f.position;
    return s;
}

CandidatePolicy default_policy() {
    return CandidatePolicy{};
}

// 3 engine が m1 を最善とする（全 engine の順位が一致する）局面の bundle
CandidateScoreBundle unanimous_bundle(const Fixture& f) {
    return candidate_score::build_candidate_score_bundle(
        f.key, "book-v0", {"route-a"}, f.legal,
        {engine("e1", values4(f, 1.0, 0.5, 0.0, -1.0)), engine("e2", values4(f, 1.0, 0.5, 0.0, -1.0)),
         engine("e3", values4(f, 1.0, 0.5, 0.0, -1.0))},
        std::nullopt);
}

// 受け入れられる候補が作れること（一致・差が閾値以上・exact なし）
void test_unanimous_bundle_is_accepted() {
    const Fixture f = make_fixture();
    const FixedResponseCandidate c =
        build_fixed_response_candidate(unanimous_bundle(f), source_of(f), default_policy());
    KADOKA_REQUIRE(c.decision == CandidateDecision::Accept);
    KADOKA_REQUIRE(c.reasons.empty());
    KADOKA_REQUIRE(c.proposed_move == f.legal[0]);
    KADOKA_REQUIRE(c.confidence == 1.0);
    KADOKA_REQUIRE(c.disagreement == 0.0);
    KADOKA_REQUIRE(c.score == 1.0);
    KADOKA_REQUIRE(c.regret_margin > 0.4 && c.regret_margin < 0.6);  // 2 位の regret 中央値 0.5 との差
    KADOKA_REQUIRE(c.evaluator_versions.size() == 3);
    KADOKA_REQUIRE(c.evaluator_versions[0] == "e1@1.0|depth=6");
    KADOKA_REQUIRE(c.route_id == "route-a");
    KADOKA_REQUIRE(c.source_ids.size() == 2);
}

// 評価の食い違いを多数決で消さず、一致の割合が下限未満なら保留にする
void test_disagreement_is_held_not_majority_voted() {
    const Fixture f = make_fixture();
    const auto bundle = candidate_score::build_candidate_score_bundle(
        f.key, "book-v0", {"route-a"}, f.legal,
        {engine("e1", values4(f, 1.0, 0.5, 0.0, -1.0)), engine("e2", values4(f, 0.5, 1.0, 0.0, -1.0)),
         engine("e3", values4(f, 1.0, 0.5, 0.0, -1.0))},
        std::nullopt);
    const FixedResponseCandidate c = build_fixed_response_candidate(bundle, source_of(f), default_policy());
    KADOKA_REQUIRE(c.decision == CandidateDecision::Hold);
    KADOKA_REQUIRE(has_reason(c, "high_disagreement") || has_reason(c, "low_confidence"));
    KADOKA_REQUIRE(c.confidence < 0.8);
}

// 2 engine が 1 対 1 で割れる時は、どちらの手も採用しない
void test_even_split_is_held() {
    const Fixture f = make_fixture();
    const auto bundle = candidate_score::build_candidate_score_bundle(
        f.key, "book-v0", {"route-a"}, f.legal,
        {engine("e1", values4(f, 1.0, 0.5, 0.0, -1.0)), engine("e2", values4(f, 0.5, 1.0, 0.0, -1.0))},
        std::nullopt);
    const FixedResponseCandidate c = build_fixed_response_candidate(bundle, source_of(f), default_policy());
    KADOKA_REQUIRE(c.decision == CandidateDecision::Hold);
    KADOKA_REQUIRE(has_reason(c, "low_confidence"));
}

// 提案手の regret が上限を超えたら保留にする（一致の閾値は下げて、regret だけを試す）
void test_regret_over_limit_is_held() {
    const Fixture f = make_fixture();
    const auto bundle = candidate_score::build_candidate_score_bundle(
        f.key, "book-v0", {"route-a"}, f.legal,
        {engine("e1", values4(f, 1.0, 0.5, 0.0, -1.0)), engine("e2", values4(f, 1.0, 0.5, 0.0, -1.0)),
         engine("e3", values4(f, -5.0, 0.0, 0.5, 1.0))},
        std::nullopt);
    CandidatePolicy policy;
    policy.min_confidence = 0.6;
    const FixedResponseCandidate c = build_fixed_response_candidate(bundle, source_of(f), policy);
    KADOKA_REQUIRE(c.proposed_move == f.legal[0]);
    KADOKA_REQUIRE(c.decision == CandidateDecision::Hold);
    KADOKA_REQUIRE(has_reason(c, "regret_over_limit"));
}

// 2 位の手との差が下限未満（同点）なら保留にする
void test_small_margin_is_held() {
    const Fixture f = make_fixture();
    const auto bundle = candidate_score::build_candidate_score_bundle(
        f.key, "book-v0", {"route-a"}, f.legal,
        {engine("e1", values4(f, 1.0, 1.0, -1.0, -1.0)), engine("e2", values4(f, 1.0, 1.0, -1.0, -1.0))},
        std::nullopt);
    const FixedResponseCandidate c = build_fixed_response_candidate(bundle, source_of(f), default_policy());
    KADOKA_REQUIRE(c.decision == CandidateDecision::Hold);
    KADOKA_REQUIRE(has_reason(c, "small_regret_margin"));
}

// 全 engine が失敗した bundle（unresolved）は拒否する
void test_unresolved_bundle_is_rejected() {
    const Fixture f = make_fixture();
    EngineResult failed = engine("e1", {}, false);
    failed.failure = "crash";
    const auto bundle = candidate_score::build_candidate_score_bundle(
        f.key, "book-v0", {"route-a"}, f.legal, {failed}, std::nullopt);
    KADOKA_REQUIRE(bundle.status == BundleStatus::Unresolved);
    const FixedResponseCandidate c = build_fixed_response_candidate(bundle, source_of(f), default_policy());
    KADOKA_REQUIRE(c.decision == CandidateDecision::Reject);
    KADOKA_REQUIRE(has_reason(c, "bundle_unresolved"));
}

// 一部の手しか評価できていない bundle（partial）は、許可しない限り保留にする
void test_partial_bundle_is_held_by_default() {
    const Fixture f = make_fixture();
    const auto bundle = candidate_score::build_candidate_score_bundle(
        f.key, "book-v0", {"route-a"}, f.legal,
        {engine("e1", values4(f, 1.0, 0.5, 0.0, -1.0)),
         engine("e2", {EngineMoveValue{f.legal[0], 1.0}}, false)},
        std::nullopt);
    KADOKA_REQUIRE(bundle.status == BundleStatus::Partial);
    const FixedResponseCandidate held = build_fixed_response_candidate(bundle, source_of(f), default_policy());
    KADOKA_REQUIRE(held.decision == CandidateDecision::Hold);
    KADOKA_REQUIRE(has_reason(held, "partial_bundle"));

    CandidatePolicy allow;
    allow.allow_partial = true;
    const FixedResponseCandidate allowed = build_fixed_response_candidate(bundle, source_of(f), allow);
    KADOKA_REQUIRE(!has_reason(allowed, "partial_bundle"));
}

// exact の完全読みがあれば、その最善手を優先し、推定の多数決は使わない
void test_exact_result_takes_priority() {
    const Fixture f = make_fixture();
    EngineResult exact = engine("exact", {EngineMoveValue{f.legal[0], 5.0},
                                          EngineMoveValue{f.legal[1], 10.0},
                                          EngineMoveValue{f.legal[2], -2.0},
                                          EngineMoveValue{f.legal[3], 0.0}});
    exact.exact = true;
    // 推定の engine は全部 legal[0] を最善とする
    const auto bundle = candidate_score::build_candidate_score_bundle(
        f.key, "book-v0", {"route-a"}, f.legal,
        {engine("e1", values4(f, 1.0, 0.5, 0.0, -1.0)), engine("e2", values4(f, 1.0, 0.5, 0.0, -1.0))},
        exact);
    const FixedResponseCandidate c = build_fixed_response_candidate(bundle, source_of(f), default_policy());
    KADOKA_REQUIRE(c.exact);
    KADOKA_REQUIRE(c.proposed_move == f.legal[1]);
    KADOKA_REQUIRE(c.decision == CandidateDecision::Accept);
    KADOKA_REQUIRE(c.regret_margin == 5.0);
}

// 候補が合法手であることと、局面キーとの対応を検査する（食い違えば例外）
void test_input_validation() {
    const Fixture f = make_fixture();
    const auto bundle = unanimous_bundle(f);
    CandidateSource no_route = source_of(f);
    no_route.route_id.clear();
    expect_throw<std::invalid_argument>([&] { static_cast<void>(build_fixed_response_candidate(bundle, no_route, default_policy())); });

    CandidateSource no_version = source_of(f);
    no_version.candidate_version.clear();
    expect_throw<std::invalid_argument>([&] { static_cast<void>(build_fixed_response_candidate(bundle, no_version, default_policy())); });

    CandidateSource other = source_of(f);
    other.position.side_to_move = Player::White;
    expect_throw<std::invalid_argument>([&] { static_cast<void>(build_fixed_response_candidate(bundle, other, default_policy())); });
}

// 同じ入力からは同じ候補と同じ JSON になる（再現可能）
void test_candidate_is_reproducible() {
    const Fixture f = make_fixture();
    const auto bundle = unanimous_bundle(f);
    const std::string first = fixed_response_candidate_to_json(
        build_fixed_response_candidate(bundle, source_of(f), default_policy()));
    const std::string second = fixed_response_candidate_to_json(
        build_fixed_response_candidate(bundle, source_of(f), default_policy()));
    KADOKA_REQUIRE(first == second);
    KADOKA_REQUIRE(first.find("\"decision\": \"accept\"") != std::string::npos);
    KADOKA_REQUIRE(first.find("\"format\": \"kadoka.fixed_response_candidate.v1\"") != std::string::npos);
}

// 差分 Book は accept の局面だけを entry にし、compile で検査できる
void test_diff_book_contains_only_accepted_new_entries() {
    const Fixture f = make_fixture();
    const FixedResponseCandidate accepted =
        build_fixed_response_candidate(unanimous_bundle(f), source_of(f), default_policy());
    const DiffBookPlan plan = build_diff_book_plan({accepted}, {}, "book-v0", 3);
    KADOKA_REQUIRE(plan.entries.size() == 1);
    KADOKA_REQUIRE(plan.conflicts.empty());
    KADOKA_REQUIRE(plan.entries[0].fixed_move == f.legal[0]);
    KADOKA_REQUIRE(plan.entries[0].trust_level == custom_book::TrustLevel::Searched);
    KADOKA_REQUIRE(plan.entries[0].created_generation == 3);

    custom_book::RuntimeBookHeader header;
    header.book_id = "diff-book";
    header.generation = 3;
    header.code_version = "test";
    header.rules = RulesetIdentity{GameVariant::Standard, 1};
    header.board_sizes = {8};
    const custom_book::RuntimeBook book = custom_book::compile_runtime_book(header, plan.entries);
    KADOKA_REQUIRE(book.entries.size() == 1);
    KADOKA_REQUIRE(book.entries.at(f.key).fixed_move == f.legal[0]);
}

// Champion に同じ局面で別の手があれば上書きせず conflicts に入れる。同じ手なら何もしない
void test_existing_entry_is_never_overwritten() {
    const Fixture f = make_fixture();
    const FixedResponseCandidate accepted =
        build_fixed_response_candidate(unanimous_bundle(f), source_of(f), default_policy());

    std::map<std::string, book_proposal::ChampionEntryView> other_move;
    other_move[f.key] = book_proposal::ChampionEntryView{f.legal[2], false, "entry-old"};
    const DiffBookPlan conflict = build_diff_book_plan({accepted}, other_move, "book-v0", 3);
    KADOKA_REQUIRE(conflict.entries.empty());
    KADOKA_REQUIRE(conflict.conflicts.size() == 1);

    std::map<std::string, book_proposal::ChampionEntryView> same_move;
    same_move[f.key] = book_proposal::ChampionEntryView{f.legal[0], false, "entry-same"};
    const DiffBookPlan unchanged = build_diff_book_plan({accepted}, same_move, "book-v0", 3);
    KADOKA_REQUIRE(unchanged.entries.empty());
    KADOKA_REQUIRE(unchanged.conflicts.empty());
}

// 同じ局面で手が割れる accept 候補、および hold の候補は差分に入れない
void test_conflicting_or_held_candidates_are_skipped() {
    const Fixture f = make_fixture();
    const FixedResponseCandidate accepted =
        build_fixed_response_candidate(unanimous_bundle(f), source_of(f), default_policy());
    FixedResponseCandidate other = accepted;
    other.proposed_move = f.legal[1];

    const DiffBookPlan split = build_diff_book_plan({accepted, other}, {}, "book-v0", 3);
    KADOKA_REQUIRE(split.entries.empty());
    KADOKA_REQUIRE(split.skipped.size() == 1);

    FixedResponseCandidate held = accepted;
    held.decision = CandidateDecision::Hold;
    const DiffBookPlan only_held = build_diff_book_plan({held}, {}, "book-v0", 3);
    KADOKA_REQUIRE(only_held.entries.empty());
    KADOKA_REQUIRE(only_held.skipped.size() == 1);
}

// 判定の名前は書式の固定の文字列になる
void test_names_are_stable() {
    KADOKA_REQUIRE(candidate_decision_name(CandidateDecision::Accept) == "accept");
    KADOKA_REQUIRE(candidate_decision_name(CandidateDecision::Hold) == "hold");
    KADOKA_REQUIRE(candidate_decision_name(CandidateDecision::Reject) == "reject");
}

}  // namespace

int main() {
    try {
        test_unanimous_bundle_is_accepted();
        test_disagreement_is_held_not_majority_voted();
        test_even_split_is_held();
        test_regret_over_limit_is_held();
        test_small_margin_is_held();
        test_unresolved_bundle_is_rejected();
        test_partial_bundle_is_held_by_default();
        test_exact_result_takes_priority();
        test_input_validation();
        test_candidate_is_reproducible();
        test_diff_book_contains_only_accepted_new_entries();
        test_existing_entry_is_never_overwritten();
        test_conflicting_or_held_candidates_are_skipped();
        test_names_are_stable();
    } catch (const std::exception& ex) {
        std::cerr << "fixed_response_candidate_tests failed: " << ex.what() << '\n';
        return 1;
    }
    std::cout << "fixed_response_candidate_tests passed\n";
    return 0;
}
