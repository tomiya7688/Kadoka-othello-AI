// 盤面由来の防御型特徴量（隅・X/C・mobility・frontier・stable・parity）のテスト。
// 合成の盤面と教師ラベルだけを使い、学習データは読まない。

#include <cmath>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/defensive_board_features.hpp"
#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/types.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "make_empty_board": "全マスが空きの盤面を作る（Board の既定の初期配置を消す）" },
  "引数": { "size": "盤面の一辺" },
  "戻り値": { "Board": "空きの盤面" },
  "副作用": "なし"
}
*/
Board make_empty_board(std::size_t size) {
    Board board(size);
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            board.set({row, col}, Cell::Empty);
        }
    }
    return board;
}

/*
{
  "責務": { "expect_invalid": "式が invalid_argument を投げることを確かめる" },
  "引数": { "callable": "投げることを期待する処理" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
template <typename Callable>
void expect_invalid(Callable callable) {
    bool thrown = false;
    try {
        callable();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

/*
{
  "責務": { "make_label_for_moves": "合成の教師ラベルを作る（候補の手と regret だけを持つ）" },
  "引数": { "board_size": "盤面の一辺", "moves": "候補の手の列", "regret": "全候補に付ける regret" },
  "戻り値": { "TeacherLabel": "合成の教師ラベル" }
}
*/
TeacherLabel make_label_for_moves(std::size_t board_size, const std::vector<Position>& moves, double regret) {
    TeacherLabel label;
    label.label_id = "synthetic-board-features";
    label.game_id = "synthetic-game";
    label.ply = 9;
    label.board_size = board_size;
    label.quality = TeacherQuality::T0Exact;
    label.exact = true;
    for (const Position move : moves) {
        TeacherLabelCandidate candidate;
        candidate.move = move;
        candidate.engine_count = 1;
        candidate.regret = regret;
        label.candidates.push_back(candidate);
    }
    return label;
}

/*
{
  "責務": { "find_features": "候補の列の中から、指定の手の特徴量を探す" },
  "引数": { "features": "特徴量の列", "move": "探す手" },
  "戻り値": { "DefensiveBoardFeatures": "その手の特徴量（無ければ例外）" },
  "エラー": { "logic_error": "見つからない時" }
}
*/
DefensiveBoardFeatures find_features(const std::vector<DefensiveBoardFeatures>& features, Position move) {
    for (const DefensiveBoardFeatures& item : features) {
        if (item.move == move) return item;
    }
    throw std::logic_error("テストの候補が見つかりません");
}

/*
{
  "責務": { "test_start_position_is_quiet": "標準の初期局面では、隅・X/C の差は 0 で、risk は偽になることを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_start_position_is_quiet() {
    Board board = make_empty_board(8);
    board.set({3, 3}, Cell::White);
    board.set({3, 4}, Cell::Black);
    board.set({4, 3}, Cell::Black);
    board.set({4, 4}, Cell::White);
    const std::vector<Position> moves{{2, 3}, {3, 2}, {4, 5}, {5, 4}};
    const auto features = build_defensive_board_features(make_label_for_moves(8, moves, 0.0), board, Player::Black);
    KADOKA_REQUIRE(features.size() == moves.size());
    for (const DefensiveBoardFeatures& item : features) {
        KADOKA_REQUIRE(item.corner_concession == 0);
        KADOKA_REQUIRE(item.xc_risk == 0);
        KADOKA_REQUIRE(item.board_badness >= 0.0 && item.board_badness <= 1.0);
        KADOKA_REQUIRE(!item.board_risk);
        KADOKA_REQUIRE(item.eval_drop.has_value());
    }
}

/*
{
  "責務": { "test_x_square_risk_on_each_board_size": "隅が空いたまま X の位置に石を置くと xc_risk が増え、6・8・10 で同じ数になることを確かめる" },
  "処理": [
    "行1に白1つ・黒1つを置き、黒の (1,1) の手で白の石を返す。(1,1) は隅 (0,0) の X の位置",
    "盤面サイズごとに、xc_risk は 1、badness は X の重み以上で 1 以下"
  ],
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_x_square_risk_on_each_board_size() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        Board board = make_empty_board(size);
        board.set({1, 2}, Cell::White);
        board.set({1, 3}, Cell::Black);
        const Position x_square{1, 1};
        const auto features =
            build_defensive_board_features(make_label_for_moves(size, {x_square}, 0.5), board, Player::Black);
        KADOKA_REQUIRE(features.size() == 1);
        const DefensiveBoardFeatures& item = features.front();
        KADOKA_REQUIRE(item.board_size == size);
        KADOKA_REQUIRE(item.xc_risk == 1);
        KADOKA_REQUIRE(item.corner_concession == 0);
        KADOKA_REQUIRE(item.board_badness >= kDefensiveWeightXc / kDefensiveXcSquareCount - 1e-12);
        KADOKA_REQUIRE(item.board_badness <= 1.0);
        KADOKA_REQUIRE(item.eval_drop.has_value() && std::fabs(*item.eval_drop - 0.5) < 1e-12);
    }
}

/*
{
  "責務": { "test_corner_concession_and_c_square": "黒が隅の隣の C の位置に打ち、白が隅を取れるようになる時、corner_concession と xc_risk が 1 になることを確かめる" },
  "処理": [
    "行0に 白・黒・白 を置き、黒が (0,1) に打つと白の (0,2) が返り、白が (0,0) を取れるようになる",
    "(0,1) は隅 (0,0) の C の位置で、黒の石があるため xc_risk も 1 になる"
  ],
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_corner_concession_and_c_square() {
    Board board = make_empty_board(8);
    board.set({0, 2}, Cell::White);
    board.set({0, 3}, Cell::Black);
    board.set({0, 4}, Cell::White);
    const auto features =
        build_defensive_board_features(make_label_for_moves(8, {{0, 1}}, 2.0), board, Player::Black);
    KADOKA_REQUIRE(features.size() == 1);
    const DefensiveBoardFeatures& item = features.front();
    KADOKA_REQUIRE(item.corner_concession == 1);
    KADOKA_REQUIRE(item.xc_risk == 1);
    KADOKA_REQUIRE(item.frontier_increase >= 0);
    KADOKA_REQUIRE(item.board_badness >= kDefensiveWeightCorner / kDefensiveCornerCount - 1e-12);
}

/*
{
  "責務": { "test_candidates_keep_label_order_and_regret": "候補の順番を保ち、教師の regret を eval_drop として写すことを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_candidates_keep_label_order_and_regret() {
    Board board = make_empty_board(8);
    board.set({1, 2}, Cell::White);
    board.set({1, 3}, Cell::Black);
    board.set({0, 2}, Cell::White);
    board.set({0, 3}, Cell::Black);
    board.set({0, 4}, Cell::White);
    TeacherLabel label = make_label_for_moves(8, {{1, 1}, {0, 1}}, 0.0);
    label.candidates[0].regret = 3.0;
    label.candidates[1].regret = std::nullopt;
    const auto features = build_defensive_board_features(label, board, Player::Black);
    KADOKA_REQUIRE(features.size() == 2);
    KADOKA_REQUIRE(features[0].move == (Position{1, 1}));
    KADOKA_REQUIRE(features[1].move == (Position{0, 1}));
    KADOKA_REQUIRE(features[0].eval_drop.has_value() && std::fabs(*features[0].eval_drop - 3.0) < 1e-12);
    KADOKA_REQUIRE(!features[1].eval_drop.has_value());
    KADOKA_REQUIRE(find_features(features, Position{0, 1}).corner_concession == 1);
}

/*
{
  "責務": { "test_rejects_illegal_and_mismatched_inputs": "合法手でない候補と、盤面サイズの不一致を拒否することを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_rejects_illegal_and_mismatched_inputs() {
    Board empty = make_empty_board(8);
    expect_invalid([&] {
        (void)build_defensive_board_features(make_label_for_moves(8, {{7, 7}}, 0.0), empty, Player::Black);
    });
    expect_invalid([&] {
        (void)build_defensive_board_features(make_label_for_moves(6, {{0, 0}}, 0.0), empty, Player::Black);
    });
}

/*
{
  "責務": { "test_json_diagnostics": "診断の JSON に主要な項目が固定の名前で出ることを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_json_diagnostics() {
    Board board = make_empty_board(8);
    board.set({1, 2}, Cell::White);
    board.set({1, 3}, Cell::Black);
    const auto features =
        build_defensive_board_features(make_label_for_moves(8, {{1, 1}}, 0.5), board, Player::Black);
    const std::string text = defensive_board_features_to_json(features.front());
    KADOKA_REQUIRE(text.find("\"schema_version\":1") != std::string::npos);
    KADOKA_REQUIRE(text.find("\"xc_risk\":1") != std::string::npos);
    KADOKA_REQUIRE(text.find("\"move\":{\"row\":1,\"col\":1}") != std::string::npos);
    KADOKA_REQUIRE(text.find("\"board_risk\":false") != std::string::npos);
    KADOKA_REQUIRE(text.find('\n') == std::string::npos);
}

}  // namespace

int main() {
    test_start_position_is_quiet();
    test_x_square_risk_on_each_board_size();
    test_corner_concession_and_c_square();
    test_candidates_keep_label_order_and_regret();
    test_rejects_illegal_and_mismatched_inputs();
    test_json_diagnostics();
    return 0;
}
