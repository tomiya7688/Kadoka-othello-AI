#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/tempo_disc_evaluator.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::tempo_disc;

// 式が std::invalid_argument を投げることを確かめる（投げなければ失敗）
#define KADOKA_REQUIRE_THROWS_INVALID(expression)                                  \
    do {                                                                           \
        bool thrown_invalid = false;                                               \
        try {                                                                      \
            static_cast<void>(expression);                                         \
        } catch (const std::invalid_argument&) {                                   \
            thrown_invalid = true;                                                 \
        }                                                                          \
        KADOKA_REQUIRE(thrown_invalid);                                            \
    } while (0)

namespace {

/*
{
  "責務": { "board_from_rows": "8 行の文字列（. 空き・B 黒・W 白）から盤面を作る（合成の局面だけを使う）" }
}
*/
Board board_from_rows(const std::array<std::string, 8>& rows) {
    Board board(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            Cell cell = Cell::Empty;
            if (rows[row][col] == 'B') {
                cell = Cell::Black;
            } else if (rows[row][col] == 'W') {
                cell = Cell::White;
            }
            board.set(Position{row, col}, cell);
        }
    }
    return board;
}

/*
{
  "責務": { "inverted": "盤面の黒と白を入れ替える（色反転の対称性の検査用）" }
}
*/
Board inverted(const Board& board) {
    Board result(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            const Position p{row, col};
            Cell cell = board.at(p);
            if (cell == Cell::Black) {
                cell = Cell::White;
            } else if (cell == Cell::White) {
                cell = Cell::Black;
            }
            result.set(p, cell);
        }
    }
    return result;
}

/*
{
  "責務": { "pass_board": "黒の (0,2) で白の最後の石が消え、白に合法手が無く、黒が (4,3) で打てる局面を作る" }
}
*/
Board pass_board() {
    return board_from_rows({
        "BW......",
        "........",
        "........",
        "........",
        "....WBBB",
        "........",
        "........",
        "........",
    });
}

/*
{
  "責務": { "reply_board": "黒の (0,2) の後も白が (4,6) で打てる局面を作る（即時 pass にならない対照）" }
}
*/
Board reply_board() {
    return board_from_rows({
        "BW......",
        "........",
        "........",
        "........",
        "....WB..",
        "........",
        "........",
        "........",
    });
}

/*
{
  "責務": { "default_config": "既定の設定を返す" },
  "戻り値": { "TempoDiscConfig": "既定の設定" }
}
*/
TempoDiscConfig default_config() {
    return TempoDiscConfig{};
}

/*
{
  "責務": { "near": "2 つの実数が許容誤差の中で等しいかを判定する" },
  "引数": { "a": "値 1", "b": "値 2" },
  "戻り値": { "bool": "差が 1e-9 以下なら true" }
}
*/
bool near(double a, double b) {
    return std::fabs(a - b) <= 1e-9;
}

/*
{
  "責務": { "test_config_validation": "設定の不正（空の id・不正な文字・版 0・有限でない weight）を例外にすることを確かめる" }
}
*/
void test_config_validation() {
    TempoDiscConfig config = default_config();
    validate_tempo_disc_config(config);

    TempoDiscConfig empty_id = config;
    empty_id.profile_id = "";
    KADOKA_REQUIRE_THROWS_INVALID(validate_tempo_disc_config(empty_id));

    TempoDiscConfig bad_char = config;
    bad_char.profile_id = "tempo disc";
    KADOKA_REQUIRE_THROWS_INVALID(validate_tempo_disc_config(bad_char));

    TempoDiscConfig version_zero = config;
    version_zero.profile_version = 0;
    KADOKA_REQUIRE_THROWS_INVALID(validate_tempo_disc_config(version_zero));

    TempoDiscConfig nan_weight = config;
    nan_weight.weights.disc = std::nan("");
    KADOKA_REQUIRE_THROWS_INVALID(validate_tempo_disc_config(nan_weight));
}

/*
{
  "責務": { "test_pass_sets_tempo": "相手が即時 pass で手番側がもう一度打てる時だけ tempo が立つことを確かめる" }
}
*/
void test_pass_sets_tempo() {
    const TempoDiscCandidate pass_case = evaluate_tempo_disc_candidate(
        pass_board(), Player::Black, Position{0, 2}, 1.0, default_config());
    KADOKA_REQUIRE(!pass_case.opponent_has_move);
    KADOKA_REQUIRE(near(pass_case.tempo_effect, 1.0));
    KADOKA_REQUIRE(near(pass_case.tempo_contribution, 1.0));

    const TempoDiscCandidate reply_case = evaluate_tempo_disc_candidate(
        reply_board(), Player::Black, Position{0, 2}, 1.0, default_config());
    KADOKA_REQUIRE(reply_case.opponent_has_move);
    KADOKA_REQUIRE(near(reply_case.tempo_effect, 0.0));
    KADOKA_REQUIRE(near(reply_case.tempo_contribution, 0.0));
}

/*
{
  "責務": { "test_empty_regions_and_last_owner": "着手後の空きマス数・領域の偶奇・候補に接する領域から最後の手の推定を確かめる" }
}
*/
void test_empty_regions_and_last_owner() {
    const TempoDiscCandidate c = evaluate_tempo_disc_candidate(
        reply_board(), Player::Black, Position{0, 2}, 1.0, default_config());
    // 初期の空きは 60、着手で 59 になる
    KADOKA_REQUIRE(c.empty_count_after == 59);
    // 着手後の空きは 1 つの連結な領域（59 マス、奇数）
    KADOKA_REQUIRE(c.odd_region_count_after == 1);
    KADOKA_REQUIRE(c.even_region_count_after == 0);
    // 候補 (0,2) に接する空きは同じ 1 領域だけなので 1 回だけ数える
    KADOKA_REQUIRE(c.adjacent_odd_region_count == 1);
    KADOKA_REQUIRE(c.adjacent_even_region_count == 0);
    KADOKA_REQUIRE(c.last_move_ownership == 1);
}

/*
{
  "責務": { "test_disc_difference_and_late_weight": "石差が late_weight の重みで効くことを確かめる" }
}
*/
void test_disc_difference_and_late_weight() {
    // 黒 4 石・白 1 石なので石差は 3
    const TempoDiscCandidate full = evaluate_tempo_disc_candidate(
        reply_board(), Player::Black, Position{0, 2}, 1.0, default_config());
    KADOKA_REQUIRE(full.disc_difference_after == 3);
    KADOKA_REQUIRE(near(full.disc_contribution, 3.0 / 64.0));

    const TempoDiscCandidate none = evaluate_tempo_disc_candidate(
        reply_board(), Player::Black, Position{0, 2}, 0.0, default_config());
    KADOKA_REQUIRE(near(none.disc_contribution, 0.0));

    // 既定の weight では score = last_owner * 1 + disc * late * 3/64
    KADOKA_REQUIRE(near(full.tempo_disc_score, 0.5 + 3.0 / 64.0));
    KADOKA_REQUIRE(full.score.scale_id == "tempo_disc.v1");
    KADOKA_REQUIRE(full.score.semantic == ScoreSemantic::Heuristic);
    KADOKA_REQUIRE(full.score.perspective == ScorePerspective::SideToMove);
    KADOKA_REQUIRE(full.score.certainty == ScoreCertainty::Estimated);
    KADOKA_REQUIRE(near(full.score.value, full.tempo_disc_score));
}

/*
{
  "責務": { "test_color_symmetry": "色を入れ替えた局面で手番側を入れ替えた評価が同じになることを確かめる" }
}
*/
void test_color_symmetry() {
    const TempoDiscCandidate black = evaluate_tempo_disc_candidate(
        reply_board(), Player::Black, Position{0, 2}, 0.7, default_config());
    const TempoDiscCandidate white = evaluate_tempo_disc_candidate(
        inverted(reply_board()), Player::White, Position{0, 2}, 0.7, default_config());
    KADOKA_REQUIRE(near(black.tempo_disc_score, white.tempo_disc_score));
    KADOKA_REQUIRE(black.last_move_ownership == white.last_move_ownership);
    KADOKA_REQUIRE(black.disc_difference_after == white.disc_difference_after);
}

/*
{
  "責務": { "test_invalid_inputs_are_errors": "不正な late_weight・合法でない手・8x8 でない盤面を例外にすることを確かめる" }
}
*/
void test_invalid_inputs_are_errors() {
    const TempoDiscConfig config = default_config();
    KADOKA_REQUIRE_THROWS_INVALID(evaluate_tempo_disc_candidate(
        reply_board(), Player::Black, Position{0, 2}, -0.1, config));
    KADOKA_REQUIRE_THROWS_INVALID(evaluate_tempo_disc_candidate(
        reply_board(), Player::Black, Position{0, 2}, 1.5, config));
    KADOKA_REQUIRE_THROWS_INVALID(evaluate_tempo_disc_candidate(
        reply_board(), Player::Black, Position{7, 7}, 1.0, config));
    KADOKA_REQUIRE_THROWS_INVALID(evaluate_tempo_disc(Board(6), Player::Black, 1.0, config));
}

/*
{
  "責務": { "test_evaluate_lists_legal_moves_and_selects_best": "全合法手を評価し、最大の候補を選ぶことを確かめる" }
}
*/
void test_evaluate_lists_legal_moves_and_selects_best() {
    const Board board = pass_board();
    const auto candidates = evaluate_tempo_disc(board, Player::Black, 1.0, default_config());
    KADOKA_REQUIRE(candidates.size() == rules::legal_moves(board, Player::Black).size());
    const auto best = select_best_tempo_disc_candidate(candidates);
    KADOKA_REQUIRE(best.has_value());
    for (const auto& c : candidates) {
        KADOKA_REQUIRE(candidates[*best].tempo_disc_score >= c.tempo_disc_score);
    }
    KADOKA_REQUIRE(!select_best_tempo_disc_candidate({}).has_value());
}

/*
{
  "責務": { "test_diagnostics_cover_candidate": "診断のキーの数と順序の両端を確かめる" }
}
*/
void test_diagnostics_cover_candidate() {
    const TempoDiscCandidate c = evaluate_tempo_disc_candidate(
        pass_board(), Player::Black, Position{0, 2}, 1.0, default_config());
    const auto diagnostics = tempo_disc_diagnostics(c);
    KADOKA_REQUIRE(diagnostics.size() == 15);
    KADOKA_REQUIRE(diagnostics.front().key == "tempo.empty_count_after");
    KADOKA_REQUIRE(diagnostics.back().key == "tempo.score");
    KADOKA_REQUIRE(diagnostics[8].key == "tempo.tempo_effect");
    KADOKA_REQUIRE(diagnostics[8].value == "1.000000");
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"config_validation", test_config_validation},
        {"pass_sets_tempo", test_pass_sets_tempo},
        {"empty_regions_and_last_owner", test_empty_regions_and_last_owner},
        {"disc_difference_and_late_weight", test_disc_difference_and_late_weight},
        {"color_symmetry", test_color_symmetry},
        {"invalid_inputs_are_errors", test_invalid_inputs_are_errors},
        {"evaluate_lists_legal_moves_and_selects_best", test_evaluate_lists_legal_moves_and_selects_best},
        {"diagnostics_cover_candidate", test_diagnostics_cover_candidate},
    };

    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[ OK ] " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "[FAIL] " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
