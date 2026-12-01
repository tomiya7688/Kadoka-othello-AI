#include <iostream>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/ai_decision.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 種類ごとの不変条件を満たす組み合わせは受理し、違反は拒否することを確認する（#443）
void test_invariants_per_kind() {
    const Position move{2, 3};

    KADOKA_REQUIRE(validate_ai_decision(decision_from_move(move)));
    KADOKA_REQUIRE(validate_ai_decision(decision_pass()));
    KADOKA_REQUIRE(validate_ai_decision(decision_error("model_unavailable", "model missing")));

    // Move は手が必要
    AIDecision move_without_position;
    move_without_position.kind = AIDecisionKind::Move;
    KADOKA_REQUIRE(!validate_ai_decision(move_without_position));

    // Pass は手を持ってはいけない
    AIDecision pass_with_move = decision_pass();
    pass_with_move.move = move;
    KADOKA_REQUIRE(!validate_ai_decision(pass_with_move));

    // Error は安定したコードが必要で、手を持ってはいけない
    AIDecision error_without_code = decision_error("", "no code");
    KADOKA_REQUIRE(!validate_ai_decision(error_without_code));
    AIDecision error_with_move = decision_error("bad", "bad");
    error_with_move.move = move;
    KADOKA_REQUIRE(!validate_ai_decision(error_with_move));

    // Timeout と Cancelled は手もエラーも持たない
    AIDecision timeout;
    timeout.kind = AIDecisionKind::Timeout;
    KADOKA_REQUIRE(validate_ai_decision(timeout));
    timeout.move = move;
    KADOKA_REQUIRE(!validate_ai_decision(timeout));

    AIDecision cancelled;
    cancelled.kind = AIDecisionKind::Cancelled;
    KADOKA_REQUIRE(validate_ai_decision(cancelled));
    cancelled.error = AIError{"x", "y"};
    KADOKA_REQUIRE(!validate_ai_decision(cancelled));
}

// 従来の手だけの出力は Move の判断結果として保たれることを確認する（互換）
void test_legacy_move_adapter() {
    const Position move{4, 5};
    const AIDecision decision = decision_from_move(move);
    KADOKA_REQUIRE(decision.kind == AIDecisionKind::Move);
    KADOKA_REQUIRE(decision.move.has_value());
    KADOKA_REQUIRE(*decision.move == move);
    KADOKA_REQUIRE(!decision.error.has_value());
}

// 手から作った AI 出力は、従来の手と判断結果が一致することを確認する（#443 の移行）
void test_ai_output_pairs_move_with_decision() {
    const Position move{3, 4};
    const AIOutput output{move};
    KADOKA_REQUIRE(output.move == move);
    KADOKA_REQUIRE(output.decision.kind == AIDecisionKind::Move);
    KADOKA_REQUIRE(ai_output_is_consistent(output));

    // 設定されていない出力は未設定のエラーになり、一致とはみなさない
    const AIOutput unset;
    KADOKA_REQUIRE(unset.decision.kind == AIDecisionKind::Error);
    KADOKA_REQUIRE(!ai_output_is_consistent(unset));

    // 手を後から書き換えて食い違うと検出できる
    AIOutput diverged{move};
    diverged.move = Position{5, 5};
    KADOKA_REQUIRE(!ai_output_is_consistent(diverged));
}

}  // namespace

int main() {
    try {
        test_invariants_per_kind();
        test_legacy_move_adapter();
        test_ai_output_pairs_move_with_decision();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "ai decision tests: OK\n";
    return 0;
}
