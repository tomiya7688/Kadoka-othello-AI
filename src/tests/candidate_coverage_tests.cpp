#include "kadoka_othello/candidate_coverage.hpp"
#include "test_support.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::othello;

namespace {

// 8x8 の盤面の先頭 count 手を合法手として作る（行優先）
std::vector<Position> make_legal(std::size_t count) {
    std::vector<Position> moves;
    for (std::size_t i = 0; i < count; ++i) {
        moves.push_back(Position{i / 8, i % 8});
    }
    return moves;
}

CandidateCoverageInput make_input(std::size_t legal_count) {
    CandidateCoverageInput input;
    input.legal_moves = make_legal(legal_count);
    input.game_id = "game-1";
    input.ply = 7;
    input.root_seed = 42;
    input.budget.max_candidates = 8;
    input.budget.top_k = 3;
    input.budget.policy_top_k = 2;
    input.budget.negative_ratio_percent = 20;
    return input;
}

std::size_t count_reason(const CandidateCoverage& coverage, CandidateReason reason) {
    std::size_t count = 0;
    for (const CoverageCandidate& candidate : coverage.candidates) {
        for (CandidateReason r : candidate.reasons) {
            if (r == reason)
                ++count;
        }
    }
    return count;
}

bool has_reason(const CoverageCandidate& candidate, CandidateReason reason) {
    for (CandidateReason r : candidate.reasons) {
        if (r == reason)
            return true;
    }
    return false;
}

const CoverageCandidate* find_move(const CandidateCoverage& coverage, Position move) {
    for (const CoverageCandidate& candidate : coverage.candidates) {
        if (candidate.move == move)
            return &candidate;
    }
    return nullptr;
}

void test_full_when_within_budget() {
    CandidateCoverageInput input = make_input(5);
    input.played_move = Position{0, 3};
    const CandidateCoverage coverage = select_candidate_coverage(input);

    KADOKA_REQUIRE(coverage.decision.mode == CoverageMode::Full);
    KADOKA_REQUIRE(coverage.decision.decision_reason == "within_budget");
    KADOKA_REQUIRE(coverage.decision.branching == 5);
    KADOKA_REQUIRE(coverage.decision.negative_quota == 0);
    KADOKA_REQUIRE(coverage.decision.played_included);
    KADOKA_REQUIRE(coverage.candidates.size() == 5);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::Full) == 5);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::Negative) == 0);
    const CoverageCandidate* played = find_move(coverage, Position{0, 3});
    KADOKA_REQUIRE(played != nullptr);
    KADOKA_REQUIRE(has_reason(*played, CandidateReason::Played));
}

void test_full_at_exact_cap() {
    CandidateCoverageInput input = make_input(8);
    const CandidateCoverage coverage = select_candidate_coverage(input);
    KADOKA_REQUIRE(coverage.decision.mode == CoverageMode::Full);
    KADOKA_REQUIRE(coverage.candidates.size() == 8);
}

void test_no_legal_move_gives_empty_none() {
    CandidateCoverageInput input = make_input(0);
    input.played_move = Position{0, 0};
    const CandidateCoverage coverage = select_candidate_coverage(input);
    KADOKA_REQUIRE(coverage.decision.mode == CoverageMode::None);
    KADOKA_REQUIRE(coverage.decision.decision_reason == "no_legal_move");
    KADOKA_REQUIRE(coverage.candidates.empty());
    KADOKA_REQUIRE(!coverage.decision.played_included);
}

void test_partial_respects_budget_and_reserves_negatives() {
    CandidateCoverageInput input = make_input(20);
    input.played_move = Position{0, 0};
    input.policy = {
        {Position{1, 1}, 0.5},
        {Position{1, 2}, 0.3},
        {Position{1, 3}, 0.1},
    };
    input.ordering = {
        {Position{2, 2}, 9.0},
        {Position{2, 3}, 8.0},
    };
    const CandidateCoverage coverage = select_candidate_coverage(input);

    KADOKA_REQUIRE(coverage.decision.mode == CoverageMode::Partial);
    KADOKA_REQUIRE(coverage.decision.decision_reason == "budget_limited");
    // 20 手の 20% は 4 手。played 1 + policy 2 + top 1 + negative 4 = 8
    KADOKA_REQUIRE(coverage.decision.negative_quota == 4);
    KADOKA_REQUIRE(coverage.candidates.size() == 8);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::Played) == 1);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::PolicyTop) == 2);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::TopK) == 1);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::Negative) == 4);

    // 方策の上位 2 手と、並び順の上位 1 手（点数 9.0 の手）が選ばれる
    KADOKA_REQUIRE(has_reason(*find_move(coverage, Position{1, 1}), CandidateReason::PolicyTop));
    KADOKA_REQUIRE(has_reason(*find_move(coverage, Position{1, 2}), CandidateReason::PolicyTop));
    KADOKA_REQUIRE(find_move(coverage, Position{1, 3}) == nullptr);
    KADOKA_REQUIRE(has_reason(*find_move(coverage, Position{2, 2}), CandidateReason::TopK));
}

void test_candidates_are_sorted_by_position_and_unique() {
    CandidateCoverageInput input = make_input(30);
    input.played_move = Position{3, 3};
    const CandidateCoverage coverage = select_candidate_coverage(input);
    for (std::size_t i = 1; i < coverage.candidates.size(); ++i) {
        const Position prev = coverage.candidates[i - 1].move;
        const Position cur = coverage.candidates[i].move;
        KADOKA_REQUIRE(prev.row < cur.row || (prev.row == cur.row && prev.col < cur.col));
    }
    KADOKA_REQUIRE(coverage.candidates.size() <= input.budget.max_candidates);
}

void test_same_input_gives_same_output() {
    CandidateCoverageInput input = make_input(25);
    input.played_move = Position{2, 4};
    const std::string first = candidate_coverage_to_json(select_candidate_coverage(input));
    const std::string second = candidate_coverage_to_json(select_candidate_coverage(input));
    KADOKA_REQUIRE(first == second);
}

void test_different_seed_changes_negatives() {
    CandidateCoverageInput a = make_input(40);
    CandidateCoverageInput b = a;
    b.root_seed = 43;
    const std::string json_a = candidate_coverage_to_json(select_candidate_coverage(a));
    const std::string json_b = candidate_coverage_to_json(select_candidate_coverage(b));
    KADOKA_REQUIRE(json_a != json_b);
}

void test_illegal_played_move_is_not_a_candidate() {
    CandidateCoverageInput input = make_input(20);
    input.played_move = Position{7, 7}; // 合法手に含まれない
    const CandidateCoverage coverage = select_candidate_coverage(input);
    KADOKA_REQUIRE(!coverage.decision.played_included);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::Played) == 0);
    KADOKA_REQUIRE(find_move(coverage, Position{7, 7}) == nullptr);
}

void test_scores_on_illegal_moves_are_ignored_and_counted() {
    CandidateCoverageInput input = make_input(20);
    input.ordering = {{Position{7, 7}, 100.0}, {Position{0, 0}, 1.0}};
    input.policy = {{Position{6, 6}, 0.4}};
    const CandidateCoverage coverage = select_candidate_coverage(input);
    KADOKA_REQUIRE(coverage.decision.ignored_score_count == 2);
}

void test_budget_holds_over_many_configurations() {
    for (std::size_t legal = 9; legal <= 64; legal += 5) {
        // 合法手は 9 以上なので、上限が 8 以下なら必ず Partial になる
        for (std::size_t max = 1; max <= 8; ++max) {
            CandidateCoverageInput input = make_input(legal);
            input.budget.max_candidates = max;
            input.played_move = Position{0, 0};
            const CandidateCoverage coverage = select_candidate_coverage(input);
            KADOKA_REQUIRE(coverage.candidates.size() <= max);
            KADOKA_REQUIRE(coverage.decision.mode == CoverageMode::Partial);
            KADOKA_REQUIRE(count_reason(coverage, CandidateReason::Negative) == coverage.decision.negative_quota);
        }
    }
}

void test_zero_negative_ratio_selects_no_negatives() {
    CandidateCoverageInput input = make_input(20);
    input.budget.negative_ratio_percent = 0;
    const CandidateCoverage coverage = select_candidate_coverage(input);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::Negative) == 0);
    KADOKA_REQUIRE(coverage.decision.negative_quota == 0);
}

void test_invalid_inputs_are_rejected() {
    {
        CandidateCoverageInput input = make_input(5);
        input.legal_moves.push_back(Position{0, 0}); // 重複
        bool thrown = false;
        try {
            (void)select_candidate_coverage(input);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        KADOKA_REQUIRE(thrown);
    }
    {
        CandidateCoverageInput input = make_input(5);
        input.budget.max_candidates = 0;
        bool thrown = false;
        try {
            (void)select_candidate_coverage(input);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        KADOKA_REQUIRE(thrown);
    }
    {
        CandidateCoverageInput input = make_input(5);
        input.budget.negative_ratio_percent = 101;
        bool thrown = false;
        try {
            (void)select_candidate_coverage(input);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        KADOKA_REQUIRE(thrown);
    }
    {
        CandidateCoverageInput input = make_input(5);
        input.ordering = {{Position{0, 0}, std::numeric_limits<double>::quiet_NaN()}};
        bool thrown = false;
        try {
            (void)select_candidate_coverage(input);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        KADOKA_REQUIRE(thrown);
    }
    {
        CandidateCoverageInput input = make_input(5);
        input.policy = {{Position{0, 0}, -0.1}};
        bool thrown = false;
        try {
            (void)select_candidate_coverage(input);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        KADOKA_REQUIRE(thrown);
    }
}

void test_json_contains_coverage_fields() {
    CandidateCoverageInput input = make_input(20);
    input.played_move = Position{0, 0};
    const std::string json = candidate_coverage_to_json(select_candidate_coverage(input));
    KADOKA_REQUIRE(json.find("\"format\":\"kadoka.candidate_coverage.v1\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"mode\":\"partial\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"decision_reason\":\"budget_limited\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"branching\":20") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"reasons\":[\"played\"]") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"candidate_order\":\"move_position_ascending:v1\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"seed_context\":\"") != std::string::npos);
    KADOKA_REQUIRE(json.find('\n') == std::string::npos);
}


void test_hard_negatives_fill_part_of_negative_reserve() {
    // 20 手の 20% の負例 4 手のうち、hard negative 用の 10%（2 手）を危険な手から選ぶ
    CandidateCoverageInput input = make_input(20);
    input.dangerous_moves = {Position{1, 2}, Position{2, 0}};
    input.budget.hard_negative_ratio_percent = 10;
    const CandidateCoverage coverage = select_candidate_coverage(input);

    KADOKA_REQUIRE(coverage.decision.mode == CoverageMode::Partial);
    KADOKA_REQUIRE(coverage.decision.dangerous_count == 2);
    KADOKA_REQUIRE(coverage.decision.hard_negative_quota == 2);
    KADOKA_REQUIRE(coverage.decision.negative_quota == 4);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::HardNegative) == 2);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::Negative) == 2);
    KADOKA_REQUIRE(coverage.candidates.size() <= input.budget.max_candidates);
    KADOKA_REQUIRE(has_reason(*find_move(coverage, Position{1, 2}), CandidateReason::HardNegative));
    KADOKA_REQUIRE(has_reason(*find_move(coverage, Position{2, 0}), CandidateReason::HardNegative));
}

void test_zero_hard_ratio_selects_no_hard_negatives() {
    CandidateCoverageInput input = make_input(20);
    input.dangerous_moves = {Position{1, 2}, Position{2, 0}};
    input.budget.hard_negative_ratio_percent = 0;
    const CandidateCoverage coverage = select_candidate_coverage(input);
    KADOKA_REQUIRE(coverage.decision.hard_negative_quota == 0);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::HardNegative) == 0);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::Negative) == coverage.decision.negative_quota);
}

void test_hard_quota_is_capped_by_negative_reserve() {
    // hard 割合を 100% にしても、hard の枠は負例の枠（4 手）を超えない
    CandidateCoverageInput input = make_input(20);
    input.dangerous_moves = {Position{1, 2}, Position{2, 0}};
    input.budget.hard_negative_ratio_percent = 100;
    const CandidateCoverage coverage = select_candidate_coverage(input);
    KADOKA_REQUIRE(coverage.decision.hard_negative_quota == 4);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::HardNegative) == 2);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::HardNegative) +
                       count_reason(coverage, CandidateReason::Negative) ==
                   coverage.decision.negative_quota);
}

void test_hard_negatives_are_not_chosen_when_within_budget() {
    // 合法手が上限以下なら全部を Full で評価し、hard negative の理由は付かない
    CandidateCoverageInput input = make_input(5);
    input.dangerous_moves = {Position{0, 1}};
    const CandidateCoverage coverage = select_candidate_coverage(input);
    KADOKA_REQUIRE(coverage.decision.mode == CoverageMode::Full);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::HardNegative) == 0);
    KADOKA_REQUIRE(coverage.decision.hard_negative_quota == 0);
}

void test_illegal_dangerous_moves_are_ignored() {
    CandidateCoverageInput input = make_input(20);
    input.dangerous_moves = {Position{7, 7}};
    input.budget.hard_negative_ratio_percent = 10;
    const CandidateCoverage coverage = select_candidate_coverage(input);
    KADOKA_REQUIRE(coverage.decision.dangerous_count == 0);
    KADOKA_REQUIRE(count_reason(coverage, CandidateReason::HardNegative) == 0);
}

void test_hard_negative_selection_is_deterministic() {
    CandidateCoverageInput input = make_input(30);
    input.dangerous_moves = {Position{1, 2}, Position{2, 0}, Position{2, 5}, Position{3, 3}};
    input.budget.hard_negative_ratio_percent = 15;
    const std::string first = candidate_coverage_to_json(select_candidate_coverage(input));
    const std::string second = candidate_coverage_to_json(select_candidate_coverage(input));
    KADOKA_REQUIRE(first == second);
    KADOKA_REQUIRE(first.find("\"hard_negative\"") != std::string::npos);
}

void test_invalid_hard_ratio_and_duplicate_dangerous_are_rejected() {
    {
        CandidateCoverageInput input = make_input(20);
        input.budget.hard_negative_ratio_percent = 101;
        bool thrown = false;
        try {
            (void)select_candidate_coverage(input);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        KADOKA_REQUIRE(thrown);
    }
    {
        CandidateCoverageInput input = make_input(20);
        input.dangerous_moves = {Position{1, 2}, Position{1, 2}};
        bool thrown = false;
        try {
            (void)select_candidate_coverage(input);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        KADOKA_REQUIRE(thrown);
    }
}

} // namespace

// 負例の数を固定すると、割合（20%）によらず指定した数だけ選ぶ。seed を変えても数は同じ（#205）
void test_fixed_negative_count_is_exact_for_every_seed() {
    for (std::uint64_t seed = 1; seed <= 30; ++seed) {
        CandidateCoverageInput input = make_input(40);
        input.root_seed = seed;
        input.budget.max_candidates = 12;
        input.budget.top_k = 6;
        input.budget.policy_top_k = 0;
        input.budget.negative_count = 4;
        input.ordering = {{Position{2, 2}, 9.0}, {Position{2, 3}, 8.0}, {Position{2, 4}, 7.0},
                          {Position{2, 5}, 6.0}, {Position{2, 6}, 5.0}, {Position{2, 7}, 4.0}};
        const CandidateCoverage coverage = select_candidate_coverage(input);

        KADOKA_REQUIRE(coverage.decision.mode == CoverageMode::Partial);
        KADOKA_REQUIRE(coverage.decision.negative_count_fixed);
        KADOKA_REQUIRE(coverage.decision.negative_target == 4);
        KADOKA_REQUIRE(coverage.decision.negative_selected == 4);
        KADOKA_REQUIRE(coverage.decision.negative_shortfall == 0);
        // 割合なら 40 手の 20% で 8 手になるため、固定数が効いていることを確かめる
        KADOKA_REQUIRE(count_reason(coverage, CandidateReason::Negative) == 4);
        KADOKA_REQUIRE(count_reason(coverage, CandidateReason::TopK) == 6);
        KADOKA_REQUIRE(coverage.candidates.size() == 10);
    }
}

// 上限が小さく目標に届かない時は、上限まで取り、不足を記録する（水増ししない）（#205）
void test_fixed_negative_shortfall_is_recorded() {
    CandidateCoverageInput input = make_input(40);
    input.budget.max_candidates = 6;
    input.budget.top_k = 2;
    input.budget.policy_top_k = 0;
    input.budget.negative_count = 10;
    const CandidateCoverage coverage = select_candidate_coverage(input);

    KADOKA_REQUIRE(coverage.decision.negative_target == 10);
    KADOKA_REQUIRE(coverage.decision.negative_selected == 6);
    KADOKA_REQUIRE(coverage.decision.negative_shortfall == 4);
    KADOKA_REQUIRE(coverage.candidates.size() == 6);
    KADOKA_REQUIRE(candidate_coverage_to_json(coverage).find("\"negative_shortfall\":4") != std::string::npos);
    KADOKA_REQUIRE(candidate_coverage_to_json(coverage).find("\"negative_count_fixed\":true") != std::string::npos);
}

// 全合法手を評価する時は負例の目標は 0 で、不足も出ない（#205）
void test_fixed_negative_count_is_zero_target_when_full() {
    CandidateCoverageInput input = make_input(5);
    input.budget.max_candidates = 12;
    input.budget.negative_count = 3;
    const CandidateCoverage coverage = select_candidate_coverage(input);

    KADOKA_REQUIRE(coverage.decision.mode == CoverageMode::Full);
    KADOKA_REQUIRE(coverage.decision.negative_target == 0);
    KADOKA_REQUIRE(coverage.decision.negative_selected == 0);
    KADOKA_REQUIRE(coverage.decision.negative_shortfall == 0);
    KADOKA_REQUIRE(coverage.decision.negative_count_fixed);
    KADOKA_REQUIRE(coverage.candidates.size() == 5);
}

int main() {
    test_fixed_negative_count_is_exact_for_every_seed();
    test_fixed_negative_shortfall_is_recorded();
    test_fixed_negative_count_is_zero_target_when_full();
    test_full_when_within_budget();
    test_full_at_exact_cap();
    test_no_legal_move_gives_empty_none();
    test_partial_respects_budget_and_reserves_negatives();
    test_candidates_are_sorted_by_position_and_unique();
    test_same_input_gives_same_output();
    test_different_seed_changes_negatives();
    test_illegal_played_move_is_not_a_candidate();
    test_scores_on_illegal_moves_are_ignored_and_counted();
    test_budget_holds_over_many_configurations();
    test_zero_negative_ratio_selects_no_negatives();
    test_invalid_inputs_are_rejected();
    test_json_contains_coverage_fields();
    test_hard_negatives_fill_part_of_negative_reserve();
    test_zero_hard_ratio_selects_no_hard_negatives();
    test_hard_quota_is_capped_by_negative_reserve();
    test_hard_negatives_are_not_chosen_when_within_budget();
    test_illegal_dangerous_moves_are_ignored();
    test_hard_negative_selection_is_deterministic();
    test_invalid_hard_ratio_and_duplicate_dangerous_are_rejected();
    return 0;
}
