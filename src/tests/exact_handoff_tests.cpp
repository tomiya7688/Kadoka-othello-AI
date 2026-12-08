#include <string>

#include "kadoka_othello/exact_handoff.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 既定の入力（8x8・空き 10・分岐 4・予算十分）を作る
ExactHandoffInput base_input() {
    ExactHandoffInput input;
    input.board_size = 8;
    input.empties = 10;
    input.legal_branching = 4;
    input.odd_parity_regions = 0;
    input.remaining_nodes = 1000000;
    input.tt_ready = false;
    input.empty_threshold = 12;
    return input;
}

// 空きマスが閾値以下で、分岐と予算が十分なら投入する
void test_accepts_small_endgame_with_budget() {
    const ExactHandoffDecision decision = decide_exact_handoff(base_input());
    KADOKA_REQUIRE(decision.invest);
    KADOKA_REQUIRE(decision.reason == "accepted");
    KADOKA_REQUIRE(decision.estimated_nodes > 0);
}

// 空きマスが閾値を超える、分岐が広い、予算が足りない時はそれぞれ投入しない
void test_rejections_have_reasons() {
    ExactHandoffInput input = base_input();
    input.empties = 13;
    ExactHandoffDecision decision = decide_exact_handoff(input);
    KADOKA_REQUIRE(!decision.invest);
    KADOKA_REQUIRE(decision.reason == "empties_above_threshold");

    input = base_input();
    input.legal_branching = 9;
    decision = decide_exact_handoff(input);
    KADOKA_REQUIRE(!decision.invest);
    KADOKA_REQUIRE(decision.reason == "branching_too_high");

    input = base_input();
    input.remaining_nodes = 3;
    decision = decide_exact_handoff(input);
    KADOKA_REQUIRE(!decision.invest);
    KADOKA_REQUIRE(decision.reason == "budget_too_small");
}

// 未対応の盤面サイズは投入しない。6・8・10 はサイズを問わず同じ式で判定する
void test_board_sizes_and_invalid_size() {
    ExactHandoffInput input = base_input();
    input.board_size = 7;
    KADOKA_REQUIRE(decide_exact_handoff(input).reason == "invalid_board_size");

    for (const std::size_t size : {6U, 8U, 10U}) {
        input = base_input();
        input.board_size = size;
        KADOKA_REQUIRE(decide_exact_handoff(input).invest);
    }
}

// 置換表が温まっていると見込みが下がり、奇数の空き領域があると上がる
void test_tt_and_parity_adjust_the_estimate() {
    const std::uint64_t cold = decide_exact_handoff(base_input()).estimated_nodes;

    ExactHandoffInput warm = base_input();
    warm.tt_ready = true;
    KADOKA_REQUIRE(decide_exact_handoff(warm).estimated_nodes < cold);

    ExactHandoffInput odd = base_input();
    odd.odd_parity_regions = 1;
    KADOKA_REQUIRE(decide_exact_handoff(odd).estimated_nodes > cold);
}

// 同じ入力からは同じ判定になる（決定的）
void test_decision_is_deterministic() {
    const ExactHandoffDecision first = decide_exact_handoff(base_input());
    const ExactHandoffDecision second = decide_exact_handoff(base_input());
    KADOKA_REQUIRE(first.invest == second.invest);
    KADOKA_REQUIRE(first.reason == second.reason);
    KADOKA_REQUIRE(first.estimated_nodes == second.estimated_nodes);
}

}  // namespace

int main() {
    test_accepts_small_endgame_with_budget();
    test_rejections_have_reasons();
    test_board_sizes_and_invalid_size();
    test_tt_and_parity_adjust_the_estimate();
    test_decision_is_deterministic();
    return 0;
}
