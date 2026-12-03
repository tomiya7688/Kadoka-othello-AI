#include <cstddef>
#include <iostream>
#include <optional>
#include <random>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/ai_decision.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/headless.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 種類ごとの不変条件を満たす組み合わせは受理し、違反は拒否することを確認する（#443）
void test_invariants_per_kind() {
    const Position move{2, 3};

    KADOKA_REQUIRE(validate_ai_decision(decision_from_move(move)));
    KADOKA_REQUIRE(validate_ai_decision(decision_pass()));
    KADOKA_REQUIRE(validate_ai_decision(decision_error("model_unavailable", "model missing")));
    KADOKA_REQUIRE(validate_ai_decision(decision_timeout()));
    KADOKA_REQUIRE(decision_timeout().kind == AIDecisionKind::Timeout);
    KADOKA_REQUIRE(!decision_timeout().move.has_value());
    KADOKA_REQUIRE(!decision_timeout().error.has_value());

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

// 判断結果から手を取り出すのは Move だけで、他の種類は手を返さないことを確認する（#443）
void test_selected_move_only_for_move() {
    AIOutput move_output{Position{2, 3}};
    KADOKA_REQUIRE(ai_output_selected_move(move_output) == std::optional<Position>(Position{2, 3}));

    AIOutput timed_out;
    timed_out.decision = decision_timeout();
    KADOKA_REQUIRE(!ai_output_selected_move(timed_out).has_value());

    AIOutput passed;
    passed.decision = decision_pass();
    KADOKA_REQUIRE(!ai_output_selected_move(passed).has_value());

    KADOKA_REQUIRE(to_string(AIDecisionKind::Timeout) == "Timeout");
    KADOKA_REQUIRE(to_string(AIDecisionKind::Move) == "Move");
}

// 手の判断は合法手だけを指し、不正な手や失敗の判断では対局が進まないことを確認する（#443）
void test_try_apply_move_and_failures() {
    Game game(8);
    const auto legal = game.legal_moves();
    KADOKA_REQUIRE(!legal.empty());

    // 合法手は指せて手数が進む
    KADOKA_REQUIRE(try_apply_decision(game, decision_from_move(legal.front())));
    KADOKA_REQUIRE(game.ply() == 1);

    // 盤外の手は拒否され、対局は変わらない
    const auto before = game.ply();
    KADOKA_REQUIRE(!try_apply_decision(game, decision_from_move(Position{8, 8})));
    KADOKA_REQUIRE(game.ply() == before);

    // 失敗系の判断は適用されない
    KADOKA_REQUIRE(!try_apply_decision(game, decision_error("model_unavailable", "model missing")));
    AIDecision timeout;
    timeout.kind = AIDecisionKind::Timeout;
    timeout.error = AIError{"timeout", "time limit"};
    KADOKA_REQUIRE(!try_apply_decision(game, timeout));
    AIDecision cancelled;
    cancelled.kind = AIDecisionKind::Cancelled;
    cancelled.error = AIError{"cancelled", "stopped"};
    KADOKA_REQUIRE(!try_apply_decision(game, cancelled));
    KADOKA_REQUIRE(game.ply() == before);
}

// 合法手が無いのにパスを指したら拒否し、パスできる局面では手番が進むことを確認する（#443）
void test_try_apply_pass() {
    // 序盤は合法手があるので、パスは拒否される
    Game opening(8);
    KADOKA_REQUIRE(!opening.can_pass());
    KADOKA_REQUIRE(!try_apply_decision(opening, decision_pass()));
    KADOKA_REQUIRE(opening.current_player() == Player::Black);

    // 乱数で対局を進め、パスが必要になった局面で適用する。固定の種なので再現できる
    std::mt19937 rng(443);
    bool found = false;
    for (int trial = 0; trial < 500 && !found; ++trial) {
        Game game(8);
        while (game.status() == GameStatus::Playing) {
            if (game.can_pass()) {
                const auto player_before = game.current_player();
                KADOKA_REQUIRE(try_apply_decision(game, decision_pass()));
                KADOKA_REQUIRE(game.current_player() != player_before);
                found = true;
                break;
            }
            const auto moves = game.legal_moves();
            KADOKA_REQUIRE(!moves.empty());
            std::uniform_int_distribution<std::size_t> pick(0, moves.size() - 1);
            KADOKA_REQUIRE(game.play(moves[pick(rng)]));
        }
    }
    KADOKA_REQUIRE(found);
}

}  // namespace

int main() {
    try {
        test_invariants_per_kind();
        test_legacy_move_adapter();
        test_ai_output_pairs_move_with_decision();
        test_try_apply_move_and_failures();
        test_try_apply_pass();
        test_selected_move_only_for_move();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "ai decision tests: OK\n";
    return 0;
}
