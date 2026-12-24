#include "kadoka_othello/custom_book_session.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/rules.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::custom_book;

namespace {

RulesetIdentity standard_rules() {
    return RulesetIdentity{GameVariant::Standard, 1};
}

// 標準の初期局面（8x8 の中央 4 マス）
Board initial_board(std::size_t n) {
    Board board(n);
    const std::size_t h = n / 2;
    board.set(Position{h - 1, h - 1}, Cell::White);
    board.set(Position{h - 1, h}, Cell::Black);
    board.set(Position{h, h - 1}, Cell::Black);
    board.set(Position{h, h}, Cell::White);
    return board;
}

// 盤面の文字列（. B W、行優先）から盤面を作る
Board board_from_string(std::size_t n, const std::string& text) {
    Board board(n);
    for (std::size_t r = 0; r < n; ++r) {
        for (std::size_t c = 0; c < n; ++c) {
            const char ch = text[r * n + c];
            const Cell cell = ch == 'B' ? Cell::Black : (ch == 'W' ? Cell::White : Cell::Empty);
            board.set(Position{r, c}, cell);
        }
    }
    return board;
}

// 初期局面（黒番）だけを含む 8x8 の runtime book を作る。固定手は合法な最初の手
RuntimeBook book_with_initial_entry() {
    const Board board = initial_board(8);
    const CanonicalPositionIdentity canon = canonicalize_position_identity(
        make_position_identity(board, Player::Black, standard_rules()));
    const Board canonical_board = board_from_string(8, canon.canonical.board);
    const auto moves = rules::legal_moves(canonical_board, Player::Black);
    KADOKA_REQUIRE(!moves.empty());

    SourceEntry e;
    e.entry_id = "entry_initial";
    e.position = canon.canonical;
    e.fixed_move = moves.front();
    e.origin = EntryOrigin::SeedLocked;
    e.lineage_ids = {"opening_a"};
    e.trust_level = TrustLevel::Manual;
    e.created_generation = 1;

    RuntimeBookHeader h;
    h.book_id = "test_session_book";
    h.generation = 1;
    h.code_version = "test";
    h.rules = standard_rules();
    h.board_sizes = {8};
    return compile_runtime_book(h, {e});
}

// book に無い局面（初期局面に石を足し、対称変換の像にもならない）
Board off_book_board() {
    Board board = initial_board(8);
    board.set(Position{1, 2}, Cell::Black);
    board.set(Position{2, 1}, Cell::White);
    board.set(Position{0, 3}, Cell::Black);
    return board;
}

// 手番ごとに observe_turn を呼ぶ補助。戻り値は hit かどうか
bool observe(BookSession& session, const RuntimeBook& book, const Board& board, std::size_t ply,
             std::optional<Position> opponent_move) {
    return session.observe_turn(book, board, Player::Black, standard_rules(), ply, opponent_move);
}

// 初手が hit で、hit 数と版・経路が記録される
void test_hit_is_counted_with_version_and_route() {
    const RuntimeBook book = book_with_initial_entry();
    BookSession session("route_a", book.content_checksum);
    KADOKA_REQUIRE(observe(session, book, initial_board(8), 0, std::nullopt));
    const BookSessionState& s = session.state();
    KADOKA_REQUIRE(s.in_book);
    KADOKA_REQUIRE(s.book_hit_count == 1);
    KADOKA_REQUIRE(s.route_id == "route_a");
    KADOKA_REQUIRE(s.book_version == book.content_checksum);
    KADOKA_REQUIRE(!s.first_offbook_ply.has_value());
    KADOKA_REQUIRE(s.first_offbook_position.empty());
}

// book に無い局面で初めて外れ、局面キー・手数・理由・直前の相手の着手が一意に残る
void test_first_offbook_position_is_recorded_uniquely() {
    const RuntimeBook book = book_with_initial_entry();
    const Board off = off_book_board();
    BookSession session("route_a", book.content_checksum);
    KADOKA_REQUIRE(observe(session, book, initial_board(8), 0, std::nullopt));
    const Position opp{2, 3};
    KADOKA_REQUIRE(!observe(session, book, off, 1, opp));

    const BookSessionState& s = session.state();
    KADOKA_REQUIRE(!s.in_book);
    KADOKA_REQUIRE(s.book_hit_count == 1);
    KADOKA_REQUIRE(s.first_offbook_ply.has_value() && *s.first_offbook_ply == 1);
    KADOKA_REQUIRE(s.first_offbook_reason.has_value() && *s.first_offbook_reason == OffBookReason::Miss);
    KADOKA_REQUIRE(s.opponent_move_before_offbook.has_value() && *s.opponent_move_before_offbook == opp);
    KADOKA_REQUIRE(s.first_offbook_position == make_runtime_position_key(off, Player::Black, standard_rules()));
}

// 外れた後は sticky。book に戻る局面が来ても hit に数えず、最初の離脱の記録も変えない
void test_offbook_is_sticky() {
    const RuntimeBook book = book_with_initial_entry();
    const Board off = off_book_board();
    BookSession session("route_a", book.content_checksum);
    KADOKA_REQUIRE(!observe(session, book, off, 3, Position{0, 0}));
    const std::string first_position = session.state().first_offbook_position;

    KADOKA_REQUIRE(!observe(session, book, initial_board(8), 4, Position{5, 5}));
    KADOKA_REQUIRE(session.state().book_hit_count == 0);
    KADOKA_REQUIRE(session.state().first_offbook_ply.has_value() && *session.state().first_offbook_ply == 3);
    KADOKA_REQUIRE(session.state().first_offbook_position == first_position);
    KADOKA_REQUIRE(session.state().opponent_move_before_offbook.has_value() &&
                   *session.state().opponent_move_before_offbook == (Position{0, 0}));
}

// 局面キーは正準形なので、対称な局面（同じ局面の像）は同じ離脱局面になる
void test_offbook_position_is_canonical_under_symmetry() {
    const RuntimeBook book = book_with_initial_entry();
    const Board off = off_book_board();
    BookSession a("route_a", book.content_checksum);
    BookSession b("route_a", book.content_checksum);
    KADOKA_REQUIRE(!observe(a, book, off, 2, std::nullopt));

    // 盤面を 90 度回転した像。手番は同じ
    Board rotated(8);
    for (std::size_t r = 0; r < 8; ++r) {
        for (std::size_t c = 0; c < 8; ++c) {
            rotated.set(Position{c, 7 - r}, off.at(Position{r, c}));
        }
    }
    KADOKA_REQUIRE(!observe(b, book, rotated, 2, std::nullopt));
    KADOKA_REQUIRE(a.state().first_offbook_position == b.state().first_offbook_position);
}

// 1 行の JSON は書式名と記録の値を含み、改行を含まない
void test_json_line_contains_fields() {
    const RuntimeBook book = book_with_initial_entry();
    BookSession session("route_a", book.content_checksum);
    KADOKA_REQUIRE(observe(session, book, initial_board(8), 0, std::nullopt));
    KADOKA_REQUIRE(!observe(session, book, off_book_board(), 1, Position{2, 3}));

    const std::string json = book_session_to_json(session.state());
    KADOKA_REQUIRE(json.find("\"format\":\"kadoka.book_session.v1\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"route_id\":\"route_a\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"in_book\":false") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"book_hit_count\":1") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"first_offbook_ply\":1") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"first_offbook_reason\":\"miss\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"opponent_move_before_offbook\":{\"row\":2,\"col\":3}") != std::string::npos);
    KADOKA_REQUIRE(json.find('\n') == std::string::npos);
}

// 一度も外れなかった対局は、離脱の項目を null にする
void test_json_line_uses_null_when_never_offbook() {
    const RuntimeBook book = book_with_initial_entry();
    BookSession session("route_a", book.content_checksum);
    KADOKA_REQUIRE(observe(session, book, initial_board(8), 0, std::nullopt));
    const std::string json = book_session_to_json(session.state());
    KADOKA_REQUIRE(json.find("\"in_book\":true") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"first_offbook_ply\":null") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"first_offbook_position\":null") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"opponent_move_before_offbook\":null") != std::string::npos);
}

}  // namespace

int main() {
    try {
        test_hit_is_counted_with_version_and_route();
        test_first_offbook_position_is_recorded_uniquely();
        test_offbook_is_sticky();
        test_offbook_position_is_canonical_under_symmetry();
        test_json_line_contains_fields();
        test_json_line_uses_null_when_never_offbook();
    } catch (const std::exception& ex) {
        std::cerr << "custom_book_session_tests failed: " << ex.what() << '\n';
        return 1;
    }
    std::cout << "custom_book_session_tests passed\n";
    return 0;
}
