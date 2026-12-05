#include "kadoka_othello/exact_handoff.hpp"

#include <cmath>
#include <limits>

namespace kadoka::othello {

namespace {

// 分岐数の上限。これより広い局面は見込みが立たないため投入しない
constexpr std::size_t kMaxExactBranching = 8;

}  // namespace

ExactHandoffDecision decide_exact_handoff(const ExactHandoffInput& input) {
    ExactHandoffDecision decision;
    if (input.board_size != 6 && input.board_size != 8 && input.board_size != 10) {
        decision.reason = "invalid_board_size";
        return decision;
    }
    if (input.empties > input.empty_threshold) {
        decision.reason = "empties_above_threshold";
        return decision;
    }
    if (input.legal_branching > kMaxExactBranching) {
        decision.reason = "branching_too_high";
        return decision;
    }

    // 見込み nodes = 分岐数^(空き/2)。置換表が温まっていれば半分、奇数の空き領域があれば2倍とする
    double estimate = std::pow(
        static_cast<double>(input.legal_branching > 0 ? input.legal_branching : 1),
        static_cast<double>(input.empties) / 2.0);
    if (input.tt_ready) {
        estimate *= 0.5;
    }
    if (input.odd_parity_regions > 0) {
        estimate *= 2.0;
    }
    const double cap = static_cast<double>(std::numeric_limits<std::uint64_t>::max() / 2);
    decision.estimated_nodes = estimate >= cap
        ? std::numeric_limits<std::uint64_t>::max()
        : static_cast<std::uint64_t>(std::ceil(estimate));

    if (decision.estimated_nodes > input.remaining_nodes) {
        decision.reason = "budget_too_small";
        return decision;
    }
    decision.invest = true;
    decision.reason = "accepted";
    return decision;
}

}  // namespace kadoka::othello
