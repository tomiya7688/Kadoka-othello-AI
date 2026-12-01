#include <stdexcept>
#include <iostream>
#include <string>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/core_state.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 6x6 の初期盤面を作る（検査用に黒番）
Board make_board() {
    Board board(6);
    board.set({2, 2}, Cell::White);
    board.set({2, 3}, Cell::Black);
    return board;
}

CoreStateView make_view(const Board& board, GameVariant variant) {
    CoreStateView view;
    view.board = &board;
    view.side_to_move = Player::Black;
    view.time.black_remaining_ms = 1200;
    view.rules.variant = variant;
    return view;
}

// 標準規則の v2 が往復変換で同じ状態に戻ることを確認する
void test_standard_v2_round_trip() {
    const Board board = make_board();
    const std::string json = core_state_v2_to_json(make_view(board, GameVariant::Standard));
    KADOKA_REQUIRE(json.find("\"format\":\"kadoka.core_state.v2\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"rules\":{\"variant\":\"standard\",\"rules_version\":1}") != std::string::npos);

    const CoreState parsed = parse_core_state_json(json);
    KADOKA_REQUIRE(parsed.board_size == 6);
    KADOKA_REQUIRE(parsed.rules.variant == GameVariant::Standard);
    KADOKA_REQUIRE(parsed.rules.rules_version == 1);
    KADOKA_REQUIRE(parsed.time.black_remaining_ms.value_or(0) == 1200);
}

// ミゼールの v2 が規則の種類を保ったまま往復することを確認する
void test_misere_v2_round_trip() {
    const Board board = make_board();
    const std::string json = core_state_v2_to_json(make_view(board, GameVariant::Misere));
    KADOKA_REQUIRE(json.find("\"variant\":\"misere\"") != std::string::npos);

    const CoreState parsed = parse_core_state_json(json);
    KADOKA_REQUIRE(parsed.rules.variant == GameVariant::Misere);
    KADOKA_REQUIRE(parsed.cells == make_core_state(make_view(board, GameVariant::Misere)).cells);
}

// v1 の JSON は標準規則として読まれることを確認する（明示的な互換層）
void test_v1_reads_as_standard() {
    const Board board = make_board();
    const std::string v1 = core_state_to_json(make_view(board, GameVariant::Standard));
    KADOKA_REQUIRE(v1.find("kadoka.core_state.v1") != std::string::npos);
    KADOKA_REQUIRE(v1.find("\"rules\"") == std::string::npos);

    const CoreState parsed = parse_core_state_json(v1);
    KADOKA_REQUIRE(parsed.rules.variant == GameVariant::Standard);

    const CoreState migrated = migrate_core_state_v1_to_v2(parsed);
    KADOKA_REQUIRE(migrated.rules.variant == GameVariant::Standard);
    KADOKA_REQUIRE(migrated.rules.rules_version == 1);
}

// v1 の書き出しは従来と同じ形式のままであることを確認する
void test_v1_output_is_unchanged() {
    const Board board = make_board();
    const std::string v1 = core_state_to_json(make_view(board, GameVariant::Standard));
    KADOKA_REQUIRE(v1.rfind("{\"format\":\"kadoka.core_state.v1\",\"board_size\":6,\"cells\":[", 0) == 0);
    KADOKA_REQUIRE(v1.find("\"side_to_move\":\"black\",\"time\":{\"black_remaining_ms\":1200") != std::string::npos);
}

// ミゼールの状態を v1 として書き出すことは禁止されることを確認する
void test_misere_cannot_be_written_as_v1() {
    const Board board = make_board();
    bool rejected = false;
    try {
        (void)core_state_to_json(make_view(board, GameVariant::Misere));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 未知の規則名は拒否されることを確認する
void test_unknown_variant_is_rejected() {
    const Board board = make_board();
    std::string json = core_state_v2_to_json(make_view(board, GameVariant::Standard));
    const std::string from = "\"variant\":\"standard\"";
    const auto pos = json.find(from);
    KADOKA_REQUIRE(pos != std::string::npos);
    json.replace(pos, from.size(), "\"variant\":\"unknown\"");

    bool rejected = false;
    try {
        (void)parse_core_state_json(json);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// Game は既定で標準規則になり、ミゼールも構築できることを確認する（#449）
void test_game_rules_contract() {
    const Game standard(6);
    KADOKA_REQUIRE(standard.rules().variant == GameVariant::Standard);

    const Game misere(6, RulesetIdentity{GameVariant::Misere, 1});
    KADOKA_REQUIRE(misere.rules().variant == GameVariant::Misere);
}

// 勝者は規則によって変わることを確認する（ミゼールは石数の少ない側が勝つ）
void test_decide_winner_by_variant() {
    KADOKA_REQUIRE(decide_winner(10, 6, GameVariant::Standard) == Winner::Black);
    KADOKA_REQUIRE(decide_winner(10, 6, GameVariant::Misere) == Winner::White);
    KADOKA_REQUIRE(decide_winner(6, 10, GameVariant::Standard) == Winner::White);
    KADOKA_REQUIRE(decide_winner(6, 10, GameVariant::Misere) == Winner::Black);
    // 同数は規則によらず引き分け
    KADOKA_REQUIRE(decide_winner(8, 8, GameVariant::Standard) == Winner::Draw);
    KADOKA_REQUIRE(decide_winner(8, 8, GameVariant::Misere) == Winner::Draw);
}

}  // namespace

int main() {
    try {
        test_standard_v2_round_trip();
        test_misere_v2_round_trip();
        test_v1_reads_as_standard();
        test_v1_output_is_unchanged();
        test_misere_cannot_be_written_as_v1();
        test_unknown_variant_is_rejected();
        test_game_rules_contract();
        test_decide_winner_by_variant();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "core state v2 tests: OK\n";
    return 0;
}
