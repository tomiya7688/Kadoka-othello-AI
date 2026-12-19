#include <exception>
#include <iostream>

#include "kadoka_othello/game.hpp"
#include "kadoka_othello/turn_state.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::presentation;

namespace {

// キャラクターの演出を通る1手を、最後まで進める（反映は1回だけ要求する）
void run_character_turn(TurnStateMachine& machine, int& apply_count) {
    KADOKA_REQUIRE(machine.state() == TurnState::MoveSelected);
    KADOKA_REQUIRE(machine.advance());  // CharacterEntering
    KADOKA_REQUIRE(machine.advance());  // PlacingStone
    KADOKA_REQUIRE(machine.advance());  // ApplyingBoard
    KADOKA_REQUIRE(machine.request_apply());
    ++apply_count;
    KADOKA_REQUIRE(machine.advance());  // CharacterLeaving
    KADOKA_REQUIRE(machine.advance());  // TurnComplete
}

// キャラクターの演出を通る1手が、段階どおりに進み、反映は1回だけ（#131）
void test_full_character_turn_visits_each_state_once() {
    TurnStateMachine machine;
    KADOKA_REQUIRE(machine.accepts_input());
    KADOKA_REQUIRE(machine.begin_move(true, false));
    KADOKA_REQUIRE(machine.state() == TurnState::MoveSelected);
    int applies = 0;
    run_character_turn(machine, applies);
    KADOKA_REQUIRE(machine.state() == TurnState::TurnComplete);
    KADOKA_REQUIRE(applies == 1);
    KADOKA_REQUIRE(machine.finish_turn(false));
    KADOKA_REQUIRE(machine.state() == TurnState::Idle);
}

// 演出中の着手は拒否され、段階は変わらない（入力ロック・二重着手 0）（#131）
void test_input_is_locked_during_animation() {
    TurnStateMachine machine;
    KADOKA_REQUIRE(machine.begin_move(true, false));
    KADOKA_REQUIRE(machine.advance());  // CharacterEntering
    KADOKA_REQUIRE(machine.advance());  // PlacingStone
    KADOKA_REQUIRE(!machine.accepts_input());
    KADOKA_REQUIRE(!machine.begin_move(true, false));
    KADOKA_REQUIRE(!machine.begin_move(false, false));
    KADOKA_REQUIRE(machine.rejected_inputs() == 2);
    KADOKA_REQUIRE(machine.state() == TurnState::PlacingStone);
}

// パスは着手の演出を通さず、反映の後に次へ進む（pass test・#131）
void test_pass_skips_character_sequence() {
    TurnStateMachine machine;
    KADOKA_REQUIRE(machine.begin_move(true, true));
    KADOKA_REQUIRE(machine.state() == TurnState::ApplyingBoard);
    KADOKA_REQUIRE(!machine.advance());  // 反映の前は先へ進めない
    KADOKA_REQUIRE(machine.request_apply());
    KADOKA_REQUIRE(machine.advance());
    KADOKA_REQUIRE(machine.state() == TurnState::TurnComplete);
    KADOKA_REQUIRE(machine.finish_turn(false));
}

// OFF の時（キャラクターなし）は ApplyingBoard から直接反映する（既存の経路）（#130・#131）
void test_off_path_goes_straight_to_apply() {
    TurnStateMachine machine;
    KADOKA_REQUIRE(machine.begin_move(false, false));
    KADOKA_REQUIRE(machine.state() == TurnState::ApplyingBoard);
    KADOKA_REQUIRE(machine.request_apply());
    KADOKA_REQUIRE(machine.advance());
    KADOKA_REQUIRE(machine.state() == TurnState::TurnComplete);
}

// 途中の skip は反映の段階へ進め、反映は1回だけ。その後の skip は何もしない（animation skip test・#131）
void test_skip_applies_exactly_once() {
    TurnStateMachine machine;
    KADOKA_REQUIRE(machine.begin_move(true, false));
    KADOKA_REQUIRE(machine.advance());  // CharacterEntering
    KADOKA_REQUIRE(machine.skip());     // ApplyingBoard
    KADOKA_REQUIRE(machine.state() == TurnState::ApplyingBoard);
    KADOKA_REQUIRE(machine.request_apply());
    KADOKA_REQUIRE(!machine.request_apply());  // 2 回目は拒否
    KADOKA_REQUIRE(machine.advance());         // CharacterLeaving
    KADOKA_REQUIRE(machine.skip());            // 退場を飛ばして TurnComplete へ
    KADOKA_REQUIRE(machine.state() == TurnState::TurnComplete);
    KADOKA_REQUIRE(!machine.skip());    // 反映の後の skip は何もしない
}

// 最終手の後は GameFinished へ進み、次の手番を始めない（endgame test・#131）
void test_last_move_enters_game_finished() {
    TurnStateMachine machine;
    KADOKA_REQUIRE(machine.begin_move(false, false));
    KADOKA_REQUIRE(machine.request_apply());
    KADOKA_REQUIRE(machine.advance());
    KADOKA_REQUIRE(machine.finish_turn(true));
    KADOKA_REQUIRE(machine.state() == TurnState::GameFinished);
    KADOKA_REQUIRE(!machine.accepts_input());
    KADOKA_REQUIRE(!machine.begin_move(true, false));
}

// 順序違いの呼び出し（反映の前の finish など）は拒否する
void test_out_of_order_calls_are_refused() {
    TurnStateMachine machine;
    KADOKA_REQUIRE(!machine.advance());
    KADOKA_REQUIRE(!machine.request_apply());
    KADOKA_REQUIRE(!machine.finish_turn(false));
    KADOKA_REQUIRE(machine.state() == TurnState::Idle);
}

// 盤面を実際に進める対局で、全手が1回だけ反映され、途中の skip があっても盤面と手数が一致する（#131・#133）
void test_full_game_applies_each_move_once_with_skips() {
    for (int game_index = 0; game_index < 8; ++game_index) {
        Game game(8);
        TurnStateMachine machine;
        std::size_t applied_moves = 0;
        std::size_t turns = 0;
        while (game.status() == GameStatus::Playing) {
            const bool pass = game.legal_moves().empty();
            // 偶数の手は演出、奇数の手は OFF の経路で流す（両方の経路を通す）
            const bool with_character = turns % 2 == 0;
            KADOKA_REQUIRE(machine.begin_move(with_character && !pass, pass));
            const Position move = pass ? Position{0, 0} : game.legal_moves().back();
            bool skipped_once = false;
            while (machine.state() != TurnState::TurnComplete) {
                if (machine.state() == TurnState::PlacingStone && !skipped_once && turns % 3 == 0) {
                    KADOKA_REQUIRE(machine.skip());
                    skipped_once = true;
                    continue;
                }
                if (machine.state() == TurnState::ApplyingBoard && machine.request_apply()) {
                    if (pass) {
                        KADOKA_REQUIRE(game.pass());
                    } else {
                        KADOKA_REQUIRE(game.play(move));
                    }
                    ++applied_moves;
                }
                KADOKA_REQUIRE(machine.advance() || machine.state() == TurnState::TurnComplete);
            }
            KADOKA_REQUIRE(machine.finish_turn(game.status() == GameStatus::Finished));
            ++turns;
            KADOKA_REQUIRE(turns < 1000);
        }
        KADOKA_REQUIRE(machine.state() == TurnState::GameFinished);
        // 手番ごとに反映は1回だけ（パスを含む）
        KADOKA_REQUIRE(applied_moves == turns);
    }
}

}  // namespace

int main() {
    try {
        test_full_character_turn_visits_each_state_once();
        test_input_is_locked_during_animation();
        test_pass_skips_character_sequence();
        test_off_path_goes_straight_to_apply();
        test_skip_applies_exactly_once();
        test_last_move_enters_game_finished();
        test_out_of_order_calls_are_refused();
        test_full_game_applies_each_move_once_with_skips();
        std::cout << "turn state tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
