#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/rules.hpp"
#include "simple_learning/path_history.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::simple_learning;

namespace {

// 確かめる盤面の一辺（偶数の 3 種類以上。4・6・8・10 を使う）
const std::vector<std::size_t> kBoardSizes{4, 6, 8, 10};

// 着手の step を作る
PathStep move_step(std::size_t row, std::size_t col) {
    PathStep step;
    step.pass = false;
    step.position = Position{row, col};
    return step;
}

// pass の step を作る
PathStep pass_step() {
    PathStep step;
    step.pass = true;
    return step;
}

// 開始局面から、先頭の合法手を順に指す（合法手が無ければ pass）。手数の上限まで進め、経路と最終局面を返す
PathHistoryRecord play_first_legal(std::size_t board_size, std::size_t max_ply, Board& board) {
    board = Board(board_size);
    board.reset();
    PathHistoryRecord record = make_empty_path_history(board_size, Player::Black);
    Player side = Player::Black;
    for (std::size_t ply = 0; ply < max_ply; ++ply) {
        const std::vector<Position> moves = rules::legal_moves(board, side);
        if (moves.empty()) {
            // 合法手が無い側は pass。連続 pass なら終局
            if (!record.steps.empty() && record.steps.back().pass) {
                break;
            }
            append_path_step(record, pass_step());
        } else {
            append_path_step(record, move_step(moves.front().row, moves.front().col));
            rules::apply_move(board, moves.front(), side);
        }
        side = opponent(side);
    }
    return record;
}

// 盤面の内容を文字列にする（同じ局面の判定に使う）
std::string board_key(const Board& board) {
    std::string key;
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            key += static_cast<char>('0' + static_cast<int>(board.at(Position{row, col})));
        }
    }
    return key;
}

// 2 つの経路の手の列が同じかを返す（同じ盤面に至る経路の判定に使う）
bool same_steps(const PathHistoryRecord& lhs, const PathHistoryRecord& rhs) {
    return lhs.steps == rhs.steps;
}

void test_empty_history_schema() {
    for (const std::size_t size : kBoardSizes) {
        const PathHistoryRecord empty = make_empty_path_history(size, Player::Black);
        KADOKA_REQUIRE(empty.board_size == size);
        KADOKA_REQUIRE(empty.steps.empty());
        KADOKA_REQUIRE(path_ply(empty) == 0);
        KADOKA_REQUIRE(path_pass_count(empty) == 0);
        validate_path_history(empty);

        // 空の経路も round-trip する
        const std::string text = serialize_path_history(empty);
        KADOKA_REQUIRE(text.find(std::string(kPathHistorySchemaV1)) != std::string::npos);
        KADOKA_REQUIRE(parse_path_history(text) == empty);
    }
}

void test_pass_round_trip() {
    // 手番は pass を含めて交互。根が黒なら添字 0 は黒、1 は白
    PathHistoryRecord record = make_empty_path_history(8, Player::Black);
    append_path_step(record, pass_step());
    append_path_step(record, move_step(2, 3));
    append_path_step(record, pass_step());
    append_path_step(record, move_step(4, 5));

    KADOKA_REQUIRE(path_ply(record) == 4);
    KADOKA_REQUIRE(path_pass_count(record) == 2);
    KADOKA_REQUIRE(step_player(record, 0) == Player::Black);
    KADOKA_REQUIRE(step_player(record, 1) == Player::White);

    const std::string text = serialize_path_history(record);
    const PathHistoryRecord parsed = parse_path_history(text);
    KADOKA_REQUIRE(parsed == record);
    KADOKA_REQUIRE(path_pass_count(parsed) == 2);
    // 再度書き出しても同じ文字列になる（決定的）
    KADOKA_REQUIRE(serialize_path_history(parsed) == text);
}

void test_pass_semantics_on_replay() {
    // 4x4 で、白だけが合法手を持つ局面を作る（黒の列は白の 1 石の横で、黒は打てない）
    // Board の生成は開始局面を置くので、先に全マスを空にする
    Board start(4);
    for (std::size_t row = 0; row < 4; ++row) {
        for (std::size_t col = 0; col < 4; ++col) {
            start.set(Position{row, col}, Cell::Empty);
        }
    }
    start.set(Position{0, 0}, Cell::White);
    start.set(Position{0, 1}, Cell::Black);
    KADOKA_REQUIRE(!rules::has_legal_move(start, Player::Black));
    KADOKA_REQUIRE(rules::has_legal_move(start, Player::White));

    // 黒が pass してから白が (0,2) に打つ。手番は交互で、この順は合法
    PathHistoryRecord record = make_empty_path_history(4, Player::Black);
    append_path_step(record, pass_step());
    append_path_step(record, move_step(0, 2));
    const Board after = replay_path_history(record, start);
    KADOKA_REQUIRE(after.at(Position{0, 1}) == Cell::White);
    KADOKA_REQUIRE(after.at(Position{0, 2}) == Cell::White);

    // 同じ局面で黒が指そうとすると、黒は合法手が無いので非合法な着手になる
    PathHistoryRecord illegal = make_empty_path_history(4, Player::Black);
    append_path_step(illegal, move_step(0, 2));
    bool rejected = false;
    try {
        (void)replay_path_history(illegal, start);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    // 初期局面では黒に合法手があるので、黒の pass は拒否される
    Board initial(8);
    initial.reset();
    PathHistoryRecord bad_pass = make_empty_path_history(8, Player::Black);
    append_path_step(bad_pass, pass_step());
    rejected = false;
    try {
        (void)replay_path_history(bad_pass, initial);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

void test_generated_games_round_trip_on_all_sizes() {
    for (const std::size_t size : kBoardSizes) {
        Board final_board(size);
        // 合法手だけで進めた決定的な対局。途中の pass と終局の連続 pass を含む
        const PathHistoryRecord record = play_first_legal(size, 4 * size * size, final_board);
        KADOKA_REQUIRE(path_ply(record) > 0);

        const std::string text = serialize_path_history(record);
        const PathHistoryRecord parsed = parse_path_history(text);
        KADOKA_REQUIRE(parsed == record);
        KADOKA_REQUIRE(serialize_path_history(parsed) == text);

        // 読み戻した経路を指し直すと、同じ最終局面になる
        Board start(size);
        start.reset();
        KADOKA_REQUIRE(board_key(replay_path_history(parsed, start)) == board_key(final_board));
    }
}

void test_same_board_different_history_is_distinguished() {
    // 4x4 で深さ 6 までの全経路を列挙し、同じ最終局面に至る異なる 2 経路を探す
    struct Search {
        std::map<std::string, PathHistoryRecord> seen;
        bool found{false};
        PathHistoryRecord first;
        PathHistoryRecord second;

        void visit(const Board& board, Player side, const PathHistoryRecord& record) {
            if (found) {
                return;
            }
            const std::string key = board_key(board);
            const auto hit = seen.find(key);
            if (hit != seen.end()) {
                if (!same_steps(hit->second, record)) {
                    found = true;
                    first = hit->second;
                    second = record;
                    return;
                }
            } else {
                seen.emplace(key, record);
            }
            if (path_ply(record) >= 6) {
                return;
            }
            const std::vector<Position> moves = rules::legal_moves(board, side);
            if (moves.empty()) {
                // 合法手の無い側は pass を 1 手として記録し、相手が指す
                PathHistoryRecord next = record;
                append_path_step(next, pass_step());
                visit(board, opponent(side), next);
                return;
            }
            for (const Position move : moves) {
                Board next_board = board;
                rules::apply_move(next_board, move, side);
                PathHistoryRecord next = record;
                append_path_step(next, move_step(move.row, move.col));
                visit(next_board, opponent(side), next);
                if (found) {
                    return;
                }
            }
        }
    };

    Board start(4);
    start.reset();
    Search search;
    search.visit(start, Player::Black, make_empty_path_history(4, Player::Black));
    KADOKA_REQUIRE(search.found);

    // 盤面は同じでも、経路（schema）は違い、同一性も違う
    KADOKA_REQUIRE(board_key(replay_path_history(search.first, start)) ==
                   board_key(replay_path_history(search.second, start)));
    KADOKA_REQUIRE(!(search.first == search.second));
    KADOKA_REQUIRE(serialize_path_history(search.first) != serialize_path_history(search.second));
    const RouteIdentityOptions full{};
    KADOKA_REQUIRE(route_identity(search.first, full) != route_identity(search.second, full));
}

void test_route_identity_views() {
    // 直近 2 手だけが同じで、それより前が違う経路
    PathHistoryRecord a = make_empty_path_history(8, Player::Black);
    PathHistoryRecord b = make_empty_path_history(8, Player::Black);
    append_path_step(a, move_step(2, 3));
    append_path_step(a, move_step(2, 4));
    append_path_step(a, pass_step());
    append_path_step(b, move_step(5, 5));
    append_path_step(b, move_step(2, 4));
    append_path_step(b, pass_step());

    const RouteIdentityOptions full{};
    const RouteIdentityOptions last_two{PathViewKind::kLastN, 2};
    KADOKA_REQUIRE(route_identity(a, full) != route_identity(b, full));
    KADOKA_REQUIRE(route_identity(a, last_two) == route_identity(b, last_two));

    // 直近 N 手が経路より長ければ全手と同じ見方になる
    const RouteIdentityOptions last_many{PathViewKind::kLastN, 100};
    KADOKA_REQUIRE(route_identity(a, last_many) == route_identity(a, full));
    KADOKA_REQUIRE(path_view(a, last_two).size() == 2);
    KADOKA_REQUIRE(path_view(a, last_two)[1].pass);


    // hook は見方を値で持ち、直接の関数と同じ値を返す
    const RouteIdentityHook hook = make_route_identity_hook(last_two);
    KADOKA_REQUIRE(hook(a) == route_identity(a, last_two));
    KADOKA_REQUIRE(hook(b) == route_identity(b, last_two));
}

void test_identity_is_stable() {
    // 同じ経路は、何度求めても同じ値になる
    PathHistoryRecord record = make_empty_path_history(10, Player::White);
    append_path_step(record, move_step(4, 5));
    append_path_step(record, pass_step());
    append_path_step(record, move_step(3, 3));
    const RouteIdentityOptions full{};
    KADOKA_REQUIRE(route_identity(record, full) == route_identity(record, full));

    // 同じ内容を別に作った経路も同じ値になる
    PathHistoryRecord copy = parse_path_history(serialize_path_history(record));
    KADOKA_REQUIRE(route_identity(copy, full) == route_identity(record, full));

    // 固定の値。盤面 10・根が白・手 (4,5)・pass・手 (3,3) を、リトルエンディアンの FNV-1a で流した結果
    // （バイト順かハッシュの規則が変わると、ここが変わる）
    KADOKA_REQUIRE(route_identity(record, full) == 0xbfdb7df43f137bdcULL);
}

void test_invalid_inputs_are_rejected() {
    // 盤面の一辺が受理できない値
    const std::vector<std::size_t> bad_sizes{0, 2, 3, 5, 34};
    for (const std::size_t size : bad_sizes) {
        bool rejected = false;
        try {
            (void)make_empty_path_history(size, Player::Black);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        KADOKA_REQUIRE(rejected);
    }

    // 座標が盤面の外
    PathHistoryRecord record = make_empty_path_history(4, Player::Black);
    bool rejected = false;
    try {
        append_path_step(record, move_step(4, 0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
    KADOKA_REQUIRE(record.steps.empty());

    // pass に座標がある
    PathStep bad_pass = pass_step();
    bad_pass.position = Position{1, 1};
    rejected = false;
    try {
        append_path_step(record, bad_pass);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    // 版が違う・手番が交互でない・フィールドが無い JSON は読まない
    const std::string good = serialize_path_history(record);
    const std::vector<std::string> bad_texts{
        "{\"schema\":\"kadoka.simple_learning.path_history.v2\",\"board_size\":4,\"root_side\":\"black\",\"steps\":[]}",
        "{\"schema\":\"kadoka.simple_learning.path_history.v1\",\"board_size\":4,\"root_side\":\"black\","
        "\"steps\":[{\"player\":\"white\",\"pass\":true}]}",
        "{\"schema\":\"kadoka.simple_learning.path_history.v1\",\"board_size\":4,\"root_side\":\"black\"}",
        "{\"schema\":\"kadoka.simple_learning.path_history.v1\",\"board_size\":5,\"root_side\":\"black\",\"steps\":[]}",
    };
    KADOKA_REQUIRE(good.size() > 0);
    for (const std::string& text : bad_texts) {
        bool bad = false;
        try {
            (void)parse_path_history(text);
        } catch (const std::invalid_argument&) {
            bad = true;
        }
        KADOKA_REQUIRE(bad);
    }
}

}  // namespace

int main() {
    try {
        test_empty_history_schema();
        test_pass_round_trip();
        test_pass_semantics_on_replay();
        test_generated_games_round_trip_on_all_sizes();
        test_same_board_different_history_is_distinguished();
        test_route_identity_views();
        test_identity_is_stable();
        test_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "simple learning path history tests failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "simple learning path history tests passed\n";
    return 0;
}
