#include <cstddef>
#include <cstdint>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/ai_creator.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/game_record.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "make_patterned_board": "行と列から決まる模様の盤面を作る（テスト用・6/8/10 の全セルを使う）" },
  "処理": ["セルを空・黒・白の3種類で循環させ、すべての形式が同じ盤面を指すようにする"],
  "引数": { "size": "盤面の一辺" },
  "戻り値": { "Board": "模様の盤面" },
  "副作用": "なし"
}
*/
Board make_patterned_board(std::size_t size) {
    Board board(size);
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            const std::size_t pick = (row * 3 + col) % 3;
            const Cell cell = pick == 0 ? Cell::Empty : (pick == 1 ? Cell::Black : Cell::White);
            board.set({row, col}, cell);
        }
    }
    return board;
}

/*
{
  "責務": { "to_legacy_text": "盤面を旧い text 形式（size player ply と盤面の行）にする（legacy import のテスト用）" },
  "引数": {
    "board": "盤面",
    "player": "手番",
    "ply": "手数"
  },
  "戻り値": { "string": "legacy text" },
  "副作用": "なし"
}
*/
std::string to_legacy_text(const Board& board, const std::string& player, std::size_t ply) {
    std::ostringstream out;
    out << board.size() << ' ' << player << ' ' << ply << '\n';
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            const Cell cell = board.at({row, col});
            out << (cell == Cell::Empty ? '.' : (cell == Cell::Black ? 'B' : 'W'));
        }
        out << '\n';
    }
    return out.str();
}

bool same_cells(const Board& left, const Board& right) {
    if (left.size() != right.size()) return false;
    for (std::size_t row = 0; row < left.size(); ++row) {
        for (std::size_t col = 0; col < left.size(); ++col) {
            if (left.at({row, col}) != right.at({row, col})) return false;
        }
    }
    return true;
}

// canonical な CoreState JSON を読むと、盤面・手番・規則・時間が保たれることを確認する（#150）
void test_canonical_core_state_json_is_the_primary_input() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        const Board board = make_patterned_board(size);
        CoreStateView view;
        view.board = &board;
        view.side_to_move = Player::White;
        view.time.black_remaining_ms = 1234;
        view.time.white_remaining_ms = 5678;
        const std::string json = core_state_to_json(view);

        const CreatorPosition position = parse_creator_position_text(json);
        KADOKA_REQUIRE(position.board.size() == size);
        KADOKA_REQUIRE(same_cells(position.board, board));
        KADOKA_REQUIRE(position.player == Player::White);
        KADOKA_REQUIRE(position.time.black_remaining_ms == std::optional<std::uint64_t>(1234));
        KADOKA_REQUIRE(position.time.white_remaining_ms == std::optional<std::uint64_t>(5678));
        KADOKA_REQUIRE(position.ply == 0);

        // 書き戻した CoreState は元の CoreState と同じ（canonical の往復）
        const CoreState back = core_state_from_creator_position(position);
        KADOKA_REQUIRE(back.board_size == size);
        KADOKA_REQUIRE(back.cells == parse_core_state_json(json).cells);
        KADOKA_REQUIRE(core_state_to_json(back) == json);
    }
}

// リポジトリの canonical サンプル（samples/position_8x8.core.json）と同じ内容を、改行付きでも読めることを確認する（#150）
void test_canonical_sample_file_content_loads() {
    const std::string sample =
        "{\"format\":\"kadoka.core_state.v1\",\"board_size\":8,\"cells\":["
        "0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,2,1,0,0,0,"
        "0,0,0,1,2,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],"
        "\"side_to_move\":\"black\",\"time\":{\"black_remaining_ms\":null,"
        "\"white_remaining_ms\":null,\"move_limit_ms\":null}}\n";
    const CreatorPosition position = parse_creator_position_text(sample);
    KADOKA_REQUIRE(position.board.size() == 8);
    KADOKA_REQUIRE(position.player == Player::Black);
    KADOKA_REQUIRE(position.board.at({3, 3}) == Cell::White);
    KADOKA_REQUIRE(position.board.at({3, 4}) == Cell::Black);
    KADOKA_REQUIRE(position.board.at({4, 3}) == Cell::Black);
    KADOKA_REQUIRE(position.board.at({4, 4}) == Cell::White);
}

// 旧い text 形式は import adapter で CoreState に正規化され、canonical と同じ局面になる（#150）
void test_legacy_text_is_imported_through_core_state() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        const Board board = make_patterned_board(size);
        const std::string legacy = to_legacy_text(board, "white", 7);

        const CreatorPosition imported = parse_creator_position_text(legacy);
        KADOKA_REQUIRE(same_cells(imported.board, board));
        KADOKA_REQUIRE(imported.player == Player::White);
        KADOKA_REQUIRE(imported.ply == 7);

        // canonical 経路と同じ CoreState になる（text が第2の正規形式にならない）
        const CoreState canonical = core_state_from_creator_position(imported);
        CoreStateView view;
        view.board = &board;
        view.side_to_move = Player::White;
        KADOKA_REQUIRE(canonical.cells == make_core_state(view).cells);
        KADOKA_REQUIRE(canonical.side_to_move == Player::White);
    }
}

// Game Record の BoardState から、同じ CoreState 経路で局面を解析できることを確認する（#150）
void test_board_state_record_uses_the_core_state_path() {
    Game game(6);
    GameRecordRecorder recorder(game);
    KADOKA_REQUIRE(game.play({1, 2}));
    KADOKA_REQUIRE(game.play(game.legal_moves().front()));

    const BoardStateRecord& record = recorder.record().board_states.back();
    const CreatorPosition position = creator_position_from_board_state(record);
    KADOKA_REQUIRE(position.ply == record.ply);
    KADOKA_REQUIRE(position.player == record.state.side_to_move);
    KADOKA_REQUIRE(core_state_from_creator_position(position).cells == record.state.cells);
}

// 形式が不正な入力は拒否されることを確認する（#150）
void test_invalid_creator_positions_are_rejected() {
    const auto rejected = [](const std::string& text) {
        try {
            static_cast<void>(parse_creator_position_text(text));
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };
    KADOKA_REQUIRE(rejected(""));
    KADOKA_REQUIRE(rejected("   \n"));
    KADOKA_REQUIRE(rejected("{\"format\":\"kadoka.core_state.v1\""));
    KADOKA_REQUIRE(rejected("8 black 0\n........\n"));
    KADOKA_REQUIRE(rejected("5 black 0\n.....\n.....\n.....\n.....\n.....\n"));
}

}  // namespace

int main() {
    test_canonical_core_state_json_is_the_primary_input();
    test_canonical_sample_file_content_loads();
    test_legacy_text_is_imported_through_core_state();
    test_board_state_record_uses_the_core_state_path();
    test_invalid_creator_positions_are_rejected();
    return 0;
}
