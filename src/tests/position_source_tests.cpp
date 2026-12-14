#include <cstddef>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/game.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/position_source.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 指定サイズの初期盤面を持つ BoardState を作る（ply と対局 ID は呼び出し側が決める）
BoardStateRecord make_state(const std::string& game_id, std::size_t board_size,
                            std::size_t ply) {
    Game game(board_size);
    GameRecordRecorder recorder(game, game_id);
    BoardStateRecord state = recorder.record().board_states.front();
    state.ply = ply;
    return state;
}

// BoardState の配列を Board State JSONL の文字列にする
std::string to_jsonl(const std::vector<BoardStateRecord>& states) {
    std::ostringstream out;
    for (const auto& state : states) {
        out << board_state_record_to_json(state) << '\n';
    }
    return out.str();
}

// 盤面サイズ 6・8・10 の対局を並べて、絞り込みの件数を確かめる
void test_board_size_filter_counts() {
    const std::string jsonl = to_jsonl({
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FA1", 6, 0),
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FA1", 6, 1),
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FA2", 8, 0),
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FA3", 10, 0),
    });

    std::istringstream input(jsonl);
    std::vector<std::string> ids;
    PositionSourceOptions options;
    options.board_sizes = {6, 10};
    const PositionSourceStats stats = stream_position_source(
        input, options,
        [&](PositionSourceItem&& item) { ids.push_back(item.position_id); });

    KADOKA_REQUIRE(stats.lines == 4);
    KADOKA_REQUIRE(stats.accepted == 3);
    KADOKA_REQUIRE(stats.filtered_out == 1);
    KADOKA_REQUIRE(stats.games == 3);
    KADOKA_REQUIRE(ids.size() == 3);
    KADOKA_REQUIRE(ids[0] == "01ARZ3NDEKTSV4RRFFQ69G5FA1@0");
    KADOKA_REQUIRE(ids[1] == "01ARZ3NDEKTSV4RRFFQ69G5FA1@1");
    KADOKA_REQUIRE(ids[2] == "01ARZ3NDEKTSV4RRFFQ69G5FA3@0");
}

// 空の盤面サイズ指定は全サイズを残し、6・8・10 のどれも受理する
void test_empty_filter_keeps_all_supported_sizes() {
    const std::string jsonl = to_jsonl({
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FB1", 6, 0),
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FB2", 8, 0),
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FB3", 10, 0),
    });
    std::istringstream input(jsonl);
    const PositionSourceStats stats = stream_position_source(
        input, PositionSourceOptions{}, [](PositionSourceItem&&) {});
    KADOKA_REQUIRE(stats.accepted == 3);
    KADOKA_REQUIRE(stats.filtered_out == 0);

    KADOKA_REQUIRE(is_supported_position_source_board_size(6));
    KADOKA_REQUIRE(is_supported_position_source_board_size(8));
    KADOKA_REQUIRE(is_supported_position_source_board_size(10));
    KADOKA_REQUIRE(!is_supported_position_source_board_size(7));
    KADOKA_REQUIRE(!is_supported_position_source_board_size(0));
}

// 対応していない盤面サイズの指定は、入力を読む前に拒否する
void test_unsupported_board_size_option_is_rejected() {
    std::istringstream input("");
    PositionSourceOptions options;
    options.board_sizes = {8, 7};
    bool rejected = false;
    try {
        stream_position_source(input, options, [](PositionSourceItem&&) {});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 規則の絞り込みで、標準規則の局面だけが残る
void test_variant_filter() {
    const std::string jsonl = to_jsonl({
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FC1", 8, 0),
    });
    std::istringstream standard_input(jsonl);
    PositionSourceOptions standard;
    standard.variant = GameVariant::Standard;
    KADOKA_REQUIRE(stream_position_source(
                       standard_input, standard, [](PositionSourceItem&&) {})
                       .accepted == 1);

    std::istringstream misere_input(jsonl);
    PositionSourceOptions misere;
    misere.variant = GameVariant::Misere;
    KADOKA_REQUIRE(stream_position_source(
                       misere_input, misere, [](PositionSourceItem&&) {})
                       .accepted == 0);
}

// pass は ply を1つ消費するため、ply が飛んで増える局面も順番どおりに受理する
void test_pass_ply_is_kept_as_a_position() {
    const std::string jsonl = to_jsonl({
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FD1", 8, 0),
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FD1", 8, 1),
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FD1", 8, 2),
    });
    std::istringstream input(jsonl);
    std::vector<std::size_t> plies;
    stream_position_source(input, PositionSourceOptions{},
                           [&](PositionSourceItem&& item) {
                               plies.push_back(item.record.ply);
                           });
    KADOKA_REQUIRE(plies.size() == 3);
    KADOKA_REQUIRE(plies[0] == 0 && plies[1] == 1 && plies[2] == 2);
}

// 同じ対局の中で ply が増えない入力は拒否する
void test_ply_must_increase_within_game() {
    const std::string jsonl = to_jsonl({
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FE1", 8, 3),
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FE1", 8, 3),
    });
    std::istringstream input(jsonl);
    bool rejected = false;
    try {
        stream_position_source(input, PositionSourceOptions{},
                               [](PositionSourceItem&&) {});
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 閉じた対局の game_id が戻る入力（対局が連続していない）は拒否する
void test_non_contiguous_game_is_rejected() {
    const std::string jsonl = to_jsonl({
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FF1", 6, 0),
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FF2", 6, 0),
        make_state("01ARZ3NDEKTSV4RRFFQ69G5FF1", 6, 1),
    });
    std::istringstream input(jsonl);
    bool rejected = false;
    try {
        stream_position_source(input, PositionSourceOptions{},
                               [](PositionSourceItem&&) {});
    } catch (const std::runtime_error& error) {
        rejected = std::string(error.what()).find("contiguous") !=
                   std::string::npos;
    }
    KADOKA_REQUIRE(rejected);
}

// 壊れた行は行番号付きで拒否する
void test_malformed_line_reports_line_number() {
    const std::string jsonl =
        to_jsonl({make_state("01ARZ3NDEKTSV4RRFFQ69G5FG1", 6, 0)}) +
        "{not json}\n";
    std::istringstream input(jsonl);
    bool rejected = false;
    try {
        stream_position_source(input, PositionSourceOptions{},
                               [](PositionSourceItem&&) {});
    } catch (const std::runtime_error& error) {
        rejected = std::string(error.what()).find("line 2") !=
                   std::string::npos;
    }
    KADOKA_REQUIRE(rejected);
}

}  // namespace

int main() {
    test_board_size_filter_counts();
    test_empty_filter_keeps_all_supported_sizes();
    test_unsupported_board_size_option_is_rejected();
    test_variant_filter();
    test_pass_ply_is_kept_as_a_position();
    test_ply_must_increase_within_game();
    test_non_contiguous_game_is_rejected();
    test_malformed_line_reports_line_number();
    return 0;
}
