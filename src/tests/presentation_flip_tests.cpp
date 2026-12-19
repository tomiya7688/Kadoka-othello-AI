#include <cmath>
#include <exception>
#include <iostream>
#include <stdexcept>

#include "kadoka_othello/game.hpp"
#include "kadoka_othello/presentation.hpp"
#include "kadoka_othello/presentation_flip.hpp"
#include "kadoka_othello/turn_state.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::presentation;

namespace {

// 反転の前後の盤面を、指定したマスの色で作る
Board make_board(std::size_t size, const std::vector<std::pair<Position, Cell>>& cells) {
    Board board(size);
    for (const auto& [position, cell] : cells) {
        board.set(position, cell);
    }
    return board;
}

// 時刻表から、ある位置の裏返る時刻を探す（無ければ負）
double flip_time_of(const FlipSchedule& schedule, Position square) {
    for (const FlipKey& flip : schedule.flips) {
        if (flip.square == square) {
            return flip.time;
        }
    }
    return -1.0;
}

// 1 枚だけ裏返る着手は、置いた時刻の後に 1 枚分の時刻で裏返る（#133）
void test_single_flip_after_placement() {
    const Board before = make_board(8, {{{0, 1}, Cell::White}, {{0, 2}, Cell::Black}});
    const Board after = make_board(8, {{{0, 0}, Cell::Black}, {{0, 1}, Cell::Black}, {{0, 2}, Cell::Black}});
    const FlipSchedule schedule = build_flip_schedule(before, after, Position{0, 0}, 0.6, 0.05);
    KADOKA_REQUIRE(schedule.flips.size() == 1);
    KADOKA_REQUIRE(std::fabs(schedule.placement_time - 0.6) < 1e-12);
    KADOKA_REQUIRE(std::fabs(flip_time_of(schedule, Position{0, 1}) - 0.65) < 1e-12);
    KADOKA_REQUIRE(schedule.flips[0].time > schedule.placement_time);
}

// 多方向の反転は、方向どうしが並行し、同じ方向は近い石から順に裏返る（#133）
void test_multi_direction_flips_run_in_parallel_per_direction() {
    const Board before = make_board(
        8,
        {
            {{3, 4}, Cell::White}, {{3, 5}, Cell::Black},  // 右
            {{4, 3}, Cell::White}, {{5, 3}, Cell::Black},  // 下
            {{4, 4}, Cell::White}, {{5, 5}, Cell::Black},  // 右下の斜め
            {{3, 2}, Cell::White}, {{3, 1}, Cell::White}, {{3, 0}, Cell::Black},  // 左は 2 枚
        });
    const Board after = make_board(
        8,
        {
            {{3, 3}, Cell::Black}, {{3, 4}, Cell::Black}, {{3, 5}, Cell::Black},
            {{4, 3}, Cell::Black}, {{5, 3}, Cell::Black}, {{4, 4}, Cell::Black}, {{5, 5}, Cell::Black},
            {{3, 2}, Cell::Black}, {{3, 1}, Cell::Black}, {{3, 0}, Cell::Black},
        });
    const FlipSchedule schedule = build_flip_schedule(before, after, Position{3, 3}, 0.5, 0.1);
    KADOKA_REQUIRE(schedule.flips.size() == 5);
    // 1 枚目は 3 方向で同じ時刻に並行して裏返る
    KADOKA_REQUIRE(std::fabs(flip_time_of(schedule, Position{3, 4}) - 0.6) < 1e-12);
    KADOKA_REQUIRE(std::fabs(flip_time_of(schedule, Position{4, 3}) - 0.6) < 1e-12);
    KADOKA_REQUIRE(std::fabs(flip_time_of(schedule, Position{4, 4}) - 0.6) < 1e-12);
    KADOKA_REQUIRE(std::fabs(flip_time_of(schedule, Position{3, 2}) - 0.6) < 1e-12);
    // 同じ方向の 2 枚目は 1 枚目の後
    KADOKA_REQUIRE(std::fabs(flip_time_of(schedule, Position{3, 1}) - 0.7) < 1e-12);
    // 時刻表は時刻の昇順
    for (std::size_t i = 1; i < schedule.flips.size(); ++i) {
        KADOKA_REQUIRE(schedule.flips[i - 1].time <= schedule.flips[i].time);
    }
}

// 角への着手は、3 方向へ反転できる（角着手）（#133）
void test_corner_move_flips_in_three_directions() {
    const Board before = make_board(
        8,
        {
            {{0, 1}, Cell::White}, {{0, 2}, Cell::Black},
            {{1, 0}, Cell::White}, {{2, 0}, Cell::Black},
            {{1, 1}, Cell::White}, {{2, 2}, Cell::Black},
        });
    const Board after = make_board(
        8,
        {
            {{0, 0}, Cell::Black}, {{0, 1}, Cell::Black}, {{0, 2}, Cell::Black},
            {{1, 0}, Cell::Black}, {{2, 0}, Cell::Black}, {{1, 1}, Cell::Black}, {{2, 2}, Cell::Black},
        });
    const std::vector<Position> changed = changed_squares(before, after, Position{0, 0});
    KADOKA_REQUIRE(changed.size() == 3);
    const FlipSchedule schedule = build_flip_schedule(before, after, Position{0, 0}, 0.6, 0.05);
    KADOKA_REQUIRE(schedule.flips.size() == 3);
}

// 盤面の変わらない（裏返らない）着手は時刻表が空になる（置く石だけ）（#133）
void test_no_flip_gives_empty_schedule() {
    const Board before = make_board(8, {});
    const Board after = make_board(8, {{{0, 0}, Cell::Black}});
    const FlipSchedule schedule = build_flip_schedule(before, after, Position{0, 0}, 0.6, 0.05);
    KADOKA_REQUIRE(schedule.flips.empty());
}

// 直線上にない石、時刻の超過、盤の大きさの違いは拒否する（#133）
void test_invalid_schedules_are_refused() {
    bool rejected = false;
    // (0,0) から (1,3) は直線上にない
    try {
        const Board before = make_board(8, {{{1, 3}, Cell::White}});
        const Board after = make_board(8, {{{1, 3}, Cell::Black}});
        static_cast<void>(build_flip_schedule(before, after, Position{0, 0}, 0.6, 0.05));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    rejected = false;
    // 1 を超える時刻は拒否する（step が大きすぎる）
    try {
        const Board before = make_board(8, {{{0, 1}, Cell::White}, {{0, 2}, Cell::Black}});
        const Board after = make_board(8, {{{0, 0}, Cell::Black}, {{0, 1}, Cell::Black}, {{0, 2}, Cell::Black}});
        static_cast<void>(build_flip_schedule(before, after, Position{0, 0}, 0.9, 0.2));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    rejected = false;
    // 盤の大きさが違う前後は拒否する
    try {
        static_cast<void>(changed_squares(make_board(6, {}), make_board(8, {}), Position{0, 0}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 演出の経路（決定・反映・skip を含む）で対局しても、通常の対局と最終盤面と手の列が一致する（#133）
void test_presentation_path_matches_plain_game() {
    for (std::size_t board_size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        Game plain(board_size);
        Game routed(board_size);
        const SettingsCharacterResolver resolver{[] {
            PresentationSettings settings;
            settings.obake_mode = true;
            return settings;
        }()};
        PresentationDispatcher dispatcher(resolver, nullptr);
        TurnStateMachine machine;
        std::size_t turn = 0;
        while (plain.status() == GameStatus::Playing) {
            const bool pass = plain.legal_moves().empty();
            KADOKA_REQUIRE(routed.status() == GameStatus::Playing);
            const Position move = pass ? Position{0, 0} : plain.legal_moves().front();
            // 演出の経路: 決定 → 石を置く同期点（skip を混ぜる）→ 反映 1 回
            const Board before = routed.board();
            KADOKA_REQUIRE(machine.begin_move(!pass, pass));
            bool applied_here = false;
            while (machine.state() != TurnState::TurnComplete) {
                if (machine.state() == TurnState::PlacingStone && turn % 2 == 1) {
                    KADOKA_REQUIRE(machine.skip());
                    continue;
                }
                if (machine.state() == TurnState::ApplyingBoard && machine.request_apply()) {
                    if (pass) {
                        KADOKA_REQUIRE(routed.pass());
                    } else {
                        const std::optional<MoveDecision> decision = dispatcher.decide(routed, move);
                        KADOKA_REQUIRE(decision.has_value());
                        KADOKA_REQUIRE(dispatcher.apply(routed, *decision));
                    }
                    applied_here = true;
                }
                KADOKA_REQUIRE(machine.advance() || machine.state() == TurnState::TurnComplete);
            }
            KADOKA_REQUIRE(applied_here);
            if (!pass) {
                // 石を置く同期点で、裏返る石が時刻表に全て載る（通常の反映と一致）
                const FlipSchedule schedule = build_flip_schedule(before, routed.board(), move, 0.6, 0.02);
                KADOKA_REQUIRE(schedule.flips.size() == changed_squares(before, routed.board(), move).size());
            }
            KADOKA_REQUIRE(machine.finish_turn(routed.status() == GameStatus::Finished));
            if (pass) {
                KADOKA_REQUIRE(plain.pass());
            } else {
                KADOKA_REQUIRE(plain.play(move));
            }
            ++turn;
            KADOKA_REQUIRE(turn < 1000);
        }
        KADOKA_REQUIRE(routed.status() == GameStatus::Finished);
        KADOKA_REQUIRE(machine.state() == TurnState::GameFinished);
        for (std::size_t row = 0; row < board_size; ++row) {
            for (std::size_t col = 0; col < board_size; ++col) {
                KADOKA_REQUIRE(plain.board().at(Position{row, col}) == routed.board().at(Position{row, col}));
            }
        }
        KADOKA_REQUIRE(plain.history().size() == routed.history().size());
        KADOKA_REQUIRE(plain.result().has_value() && routed.result().has_value());
        KADOKA_REQUIRE(plain.result()->black_discs == routed.result()->black_discs);
        KADOKA_REQUIRE(plain.result()->white_discs == routed.result()->white_discs);
    }
}

}  // namespace

int main() {
    try {
        test_single_flip_after_placement();
        test_multi_direction_flips_run_in_parallel_per_direction();
        test_corner_move_flips_in_three_directions();
        test_no_flip_gives_empty_schedule();
        test_invalid_schedules_are_refused();
        test_presentation_path_matches_plain_game();
        std::cout << "presentation flip tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
