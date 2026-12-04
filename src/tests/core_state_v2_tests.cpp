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

// 外部 AI へ送る状態は、標準規則なら従来の v1、ミゼールなら v2 になることを確認する（#442）
void test_protocol_json_selects_version_by_rules() {
    const Board board = make_board();
    const std::string standard = core_state_protocol_json(make_view(board, GameVariant::Standard));
    KADOKA_REQUIRE(standard.find("kadoka.core_state.v1") != std::string::npos);
    KADOKA_REQUIRE(standard.find("\"rules\"") == std::string::npos);

    const std::string misere = core_state_protocol_json(make_view(board, GameVariant::Misere));
    KADOKA_REQUIRE(misere.find("kadoka.core_state.v2") != std::string::npos);
    KADOKA_REQUIRE(misere.find("\"variant\":\"misere\"") != std::string::npos);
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
    KADOKA_REQUIRE(standard.ruleset().variant == GameVariant::Standard);

    const Game misere(6, RulesetIdentity{GameVariant::Misere, 1});
    KADOKA_REQUIRE(misere.ruleset().variant == GameVariant::Misere);
}

// 勝者は規則によって変わることを確認する（ミゼールは石数の少ない側が勝つ）
// 設定から対局を作り、リセットしても盤面サイズと規則が保たれることを確認する（#449）
void test_game_config_survives_reset() {
    Game game(GameConfig{6, RulesetIdentity{GameVariant::Misere}});
    KADOKA_REQUIRE(game.board().size() == 6);
    KADOKA_REQUIRE(game.ruleset().variant == GameVariant::Misere);

    const auto moves = game.legal_moves();
    KADOKA_REQUIRE(!moves.empty());
    KADOKA_REQUIRE(game.play(moves.front()));
    KADOKA_REQUIRE(game.ply() == 1);

    game.reset();
    KADOKA_REQUIRE(game.ply() == 0);
    KADOKA_REQUIRE(game.current_player() == Player::Black);
    KADOKA_REQUIRE(game.board().size() == 6);
    KADOKA_REQUIRE(game.ruleset().variant == GameVariant::Misere);
    KADOKA_REQUIRE(game.ruleset().rules_version == 1);
}

void test_decide_winner_by_variant() {
    KADOKA_REQUIRE(decide_winner(10, 6, GameVariant::Standard) == Winner::Black);
    KADOKA_REQUIRE(decide_winner(10, 6, GameVariant::Misere) == Winner::White);
    KADOKA_REQUIRE(decide_winner(6, 10, GameVariant::Standard) == Winner::White);
    KADOKA_REQUIRE(decide_winner(6, 10, GameVariant::Misere) == Winner::Black);
    // 同数は規則によらず引き分け
    KADOKA_REQUIRE(decide_winner(8, 8, GameVariant::Standard) == Winner::Draw);
    KADOKA_REQUIRE(decide_winner(8, 8, GameVariant::Misere) == Winner::Draw);
}

// 先頭の合法手で終局まで進め、結果を返す（決定的な対局）
GameResult play_to_end(Game& game) {
    // 無限ループを防ぐ上限（盤面マス数より十分大きい）
    std::size_t guard = 0;
    while (game.status() == GameStatus::Playing) {
        KADOKA_REQUIRE(++guard < 10000);
        const auto moves = game.legal_moves();
        if (moves.empty()) {
            KADOKA_REQUIRE(game.pass());
        } else {
            KADOKA_REQUIRE(game.play(moves.front()));
        }
    }
    const auto result = game.result();
    KADOKA_REQUIRE(result.has_value());
    return *result;
}

// 終局まで回した結果の勝者が、規則どおりであることを確認する（#449）
void test_finished_game_winner_follows_variant() {
    const std::size_t sizes[] = {6, 8};
    for (const std::size_t size : sizes) {
        Game standard(size, RulesetIdentity{GameVariant::Standard, 1});
        const GameResult standard_result = play_to_end(standard);
        KADOKA_REQUIRE(standard_result.black_discs == standard.board().count(Cell::Black));
        KADOKA_REQUIRE(standard_result.white_discs == standard.board().count(Cell::White));
        KADOKA_REQUIRE(standard_result.winner ==
            decide_winner(standard_result.black_discs, standard_result.white_discs, GameVariant::Standard));

        Game misere(size, RulesetIdentity{GameVariant::Misere, 1});
        const GameResult misere_result = play_to_end(misere);
        KADOKA_REQUIRE(misere_result.winner ==
            decide_winner(misere_result.black_discs, misere_result.white_discs, GameVariant::Misere));
        // ミゼールでは石数の少ない側が勝つ（同数を除く）
        if (misere_result.black_discs < misere_result.white_discs) {
            KADOKA_REQUIRE(misere_result.winner == Winner::Black);
        } else if (misere_result.white_discs < misere_result.black_discs) {
            KADOKA_REQUIRE(misere_result.winner == Winner::White);
        } else {
            KADOKA_REQUIRE(misere_result.winner == Winner::Draw);
        }
    }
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
        test_protocol_json_selects_version_by_rules();
        test_game_rules_contract();
        test_decide_winner_by_variant();
        test_game_config_survives_reset();
        test_finished_game_winner_follows_variant();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "core state v2 tests: OK\n";
    return 0;
}
