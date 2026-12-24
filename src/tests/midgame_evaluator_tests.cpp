#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/midgame_evaluator.hpp"
#include "kadoka_othello/phase_profile.hpp"
#include "kadoka_othello/rules.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::midgame;

namespace {

/*
{
  "責務": {
    "board_from_rows": "8 行の文字列（. 空き・B 黒・W 白）から盤面を作る"
  }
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
  "責務": {
    "inverted": "盤面の黒と白を入れ替える（色反転の対称性の検査用）"
  }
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
  "責務": {
    "eval": "指定の候補手 1 手を既定の設定で評価する"
  }
}
*/
CandidateEvaluation eval(const Board& board, Player side, Position move) {
    return evaluate_midgame_candidate(board, side, move, MidgameConfig{});
}

// 候補手の中から指定の位置の評価を探す
/*
{
  "責務": {
    "find_candidate": "評価結果から指定の位置の候補を探す"
  }
}
*/
const CandidateEvaluation& find_candidate(const std::vector<CandidateEvaluation>& list, Position move) {
    for (const auto& candidate : list) {
        if (candidate.features.move == move) {
            return candidate;
        }
    }
    throw std::runtime_error("candidate not found");
}

/*
{
  "責務": {
    "require_throws": "関数が指定の例外を投げることを確かめる"
  }
}
*/
template <typename Exception>
void require_throws(const std::function<void()>& action) {
    bool threw = false;
    try {
        action();
    } catch (const Exception&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

/*
{
  "責務": {
    "standard_start": "標準の開始局面（黒が先手）を作る"
  }
}
*/
Board standard_start() {
    return board_from_rows({
        "........",
        "........",
        "........",
        "...WB...",
        "...BW...",
        "........",
        "........",
        "........",
    });
}

/*
{
  "責務": {
    "transposed": "盤面を対角線で反転する（行と列を入れ替える。対称性の検査用）"
  }
}
*/
Board transposed(const Board& board) {
    Board result(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            result.set(Position{col, row}, board.at(Position{row, col}));
        }
    }
    return result;
}

/*
{
  "責務": {
    "expect_same_frontier_features": "2 つの候補の frontier・露出・交互作用の raw feature が全て一致することを検査する"
  }
}
*/
void expect_same_frontier_features(const CandidateFeatures& a, const CandidateFeatures& b) {
    KADOKA_REQUIRE(a.own_frontier == b.own_frontier);
    KADOKA_REQUIRE(a.opp_frontier == b.opp_frontier);
    KADOKA_REQUIRE(a.own_frontier_before == b.own_frontier_before);
    KADOKA_REQUIRE(a.opp_frontier_before == b.opp_frontier_before);
    KADOKA_REQUIRE(a.opp_frontier_delta == b.opp_frontier_delta);
    KADOKA_REQUIRE(a.frontier_delta == b.frontier_delta);
    KADOKA_REQUIRE(a.frontier_ratio == b.frontier_ratio);
    KADOKA_REQUIRE(a.frontier_normalized_difference == b.frontier_normalized_difference);
    KADOKA_REQUIRE(a.exposed_new == b.exposed_new);
    KADOKA_REQUIRE(a.flip_cost == b.flip_cost);
    KADOKA_REQUIRE(a.flipped_count == b.flipped_count);
}

/*
{
  "責務": {
    "test_frontier_zero_on_full_board": "前線の石が 0 になる局面（全マス埋まる手）で、frontier 系の値が 0 と正規化の 0 になることを確かめる"
  }
}
*/
void test_frontier_zero_on_full_board() {
    // 白の (0,0) への手だけが合法。黒の (0,1) を返すと盤面が全部埋まり、前線の石は残らない
    const Board board = board_from_rows({
        ".BWWWWWW",
        "WWWWWWWW",
        "WWWWWWWW",
        "WWWWWWWW",
        "WWWWWWWW",
        "WWWWWWWW",
        "WWWWWWWW",
        "WWWWWWWW",
    });
    const auto candidates = evaluate_midgame(board, Player::White, MidgameConfig{});
    KADOKA_REQUIRE(candidates.size() == 1);
    const CandidateFeatures& f = candidates.front().features;
    KADOKA_REQUIRE(f.own_frontier == 0);
    KADOKA_REQUIRE(f.opp_frontier == 0);
    // 白の (1,0) と (1,1) は (0,0) の空きに接するため、着手前は 2 つ。着手後は全マスが埋まり 0
    KADOKA_REQUIRE(f.own_frontier_before == 2);
    KADOKA_REQUIRE(f.frontier_delta == -2);
    KADOKA_REQUIRE(f.opp_frontier_before == 1);
    KADOKA_REQUIRE(f.opp_frontier_delta == -1);
    KADOKA_REQUIRE(f.frontier_ratio == 0.0);
    KADOKA_REQUIRE(f.frontier_normalized_difference == 0.0);
    KADOKA_REQUIRE(std::fabs(f.frontier_delta_normalized + 2.0 / 64.0) < 1e-12);
    KADOKA_REQUIRE(f.exposed_new == 0);
    KADOKA_REQUIRE(f.flip_cost == 0.0);
    KADOKA_REQUIRE(f.board_area == 64);
}

/*
{
  "責務": {
    "test_frontier_and_exposure_invariants": "標準局面の全候補で、前後の差・正規化・露出・交互作用の関係が成り立つことを確かめる"
  }
}
*/
void test_frontier_and_exposure_invariants() {
    const Board start = standard_start();
    const auto candidates = evaluate_midgame(start, Player::Black, MidgameConfig{});
    KADOKA_REQUIRE(!candidates.empty());
    for (const CandidateEvaluation& candidate : candidates) {
        const CandidateFeatures& f = candidate.features;
        // 前後の値と delta の一致
        KADOKA_REQUIRE(static_cast<int>(f.own_frontier) - static_cast<int>(f.own_frontier_before) == f.frontier_delta);
        KADOKA_REQUIRE(static_cast<int>(f.opp_frontier) - static_cast<int>(f.opp_frontier_before) == f.opp_frontier_delta);
        // 露出は gross の数なので、純増（delta）より小さくならない（失った frontier を引いた分だけ小さい）
        KADOKA_REQUIRE(f.frontier_delta <= static_cast<int>(f.exposed_new));
        // 正規化の値は盤面の面積で割った値
        KADOKA_REQUIRE(std::fabs(f.frontier_delta_normalized - f.frontier_delta / 64.0) < 1e-12);
        KADOKA_REQUIRE(std::fabs(f.exposure_normalized - static_cast<double>(f.exposed_new) / 64.0) < 1e-12);
        KADOKA_REQUIRE(std::fabs(f.flip_cost - static_cast<double>(f.flipped_count * f.exposed_new) / 64.0) < 1e-12);
        // 正規化した差は -1 以上 1 以下、割合は 0 以上 1 以下
        KADOKA_REQUIRE(f.frontier_normalized_difference >= -1.0 && f.frontier_normalized_difference <= 1.0);
        KADOKA_REQUIRE(f.frontier_ratio >= 0.0 && f.frontier_ratio <= 1.0);
        KADOKA_REQUIRE(f.board_area == 64);
    }
}

/*
{
  "責務": {
    "test_frontier_and_exposure_symmetry": "盤面の転置と色の反転で、候補ごとの frontier・露出・交互作用の値が変わらないことを確かめる"
  }
}
*/
void test_frontier_and_exposure_symmetry() {
    // 標準局面から数手進めた、前線の差がある局面を使う
    Board board = standard_start();
    KADOKA_REQUIRE(rules::apply_move(board, Position{2, 3}, Player::Black));
    const std::vector<Position> white_moves = rules::legal_moves(board, Player::White);
    KADOKA_REQUIRE(!white_moves.empty());
    KADOKA_REQUIRE(rules::apply_move(board, white_moves.front(), Player::White));

    const auto original = evaluate_midgame(board, Player::Black, MidgameConfig{});
    KADOKA_REQUIRE(!original.empty());

    // 転置: 行と列を入れ替えた盤面と手で、同じ値になる
    const Board flipped = transposed(board);
    for (const CandidateEvaluation& candidate : original) {
        const Position move = candidate.features.move;
        const CandidateEvaluation mirrored =
            evaluate_midgame_candidate(flipped, Player::Black, Position{move.col, move.row}, MidgameConfig{});
        expect_same_frontier_features(candidate.features, mirrored.features);
    }

    // 色の反転: 黒白を入れ替え、手番も入れ替えると同じ値になる
    const Board colored = inverted(board);
    const auto swapped = evaluate_midgame(colored, Player::White, MidgameConfig{});
    KADOKA_REQUIRE(swapped.size() == original.size());
    for (std::size_t i = 0; i < original.size(); ++i) {
        expect_same_frontier_features(original[i].features, swapped[i].features);
    }
}

/*
{
  "責務": {
    "test_exposure_and_flip_cost_weights": "露出と大量返しの weight は既定では観測だけに使い、weight を与えた時だけ mid_score を変えることを確かめる"
  }
}
*/
void test_exposure_and_flip_cost_weights() {
    const Board start = standard_start();
    const auto observed = evaluate_midgame(start, Player::Black, MidgameConfig{});
    KADOKA_REQUIRE(!observed.empty());
    for (const CandidateEvaluation& candidate : observed) {
        // 既定の weight は 0 なので、寄与は 0 で mid_score を変えない
        KADOKA_REQUIRE(candidate.contributions.frontier_normalized == 0.0);
        KADOKA_REQUIRE(candidate.contributions.exposure == 0.0);
        KADOKA_REQUIRE(candidate.contributions.flip_cost == 0.0);
    }

    MidgameConfig config;
    config.weights.frontier_normalized = 2.0;
    config.weights.exposure = 3.0;
    config.weights.flip_cost = 5.0;
    const auto weighted = evaluate_midgame(start, Player::Black, config);
    KADOKA_REQUIRE(weighted.size() == observed.size());
    for (std::size_t i = 0; i < weighted.size(); ++i) {
        const CandidateFeatures& f = weighted[i].features;
        const double expected_delta = -(2.0 * f.frontier_normalized_difference + 3.0 * f.exposure_normalized +
                                        5.0 * f.flip_cost);
        KADOKA_REQUIRE(std::fabs(weighted[i].mid_score - observed[i].mid_score - expected_delta) < 1e-9);
        KADOKA_REQUIRE(std::fabs(weighted[i].contributions.total() - weighted[i].mid_score) < 1e-9);
    }
}

/*
{
  "責務": {
    "test_board_area_normalization_three_sizes": "板面積による正規化が 6・8・10 の一辺で同じ比になり、一辺 0 を拒否することを確かめる"
  }
}
*/
void test_board_area_normalization_three_sizes() {
    KADOKA_REQUIRE(std::fabs(normalize_by_board_area(9.0, 6) - 0.25) < 1e-12);
    KADOKA_REQUIRE(std::fabs(normalize_by_board_area(16.0, 8) - 0.25) < 1e-12);
    KADOKA_REQUIRE(std::fabs(normalize_by_board_area(25.0, 10) - 0.25) < 1e-12);
    KADOKA_REQUIRE(std::fabs(normalize_by_board_area(-4.0, 4) + 0.25) < 1e-12);
    require_throws<std::invalid_argument>([] { (void)normalize_by_board_area(1.0, 0); });
}

/*
{
  "責務": {
    "test_unique_and_sum_pre_metrics_differ": "標準の unique 数と互換の sum_pre が別の値になることを、手で数えた値と照合する"
  }
}
*/
void test_unique_and_sum_pre_metrics_differ() {
    // 黒が (3,5) に打ち、(3,3) と (3,4) を返した後の盤面（着手前は (3,5) が空き）
    const Board after = board_from_rows({
        "........",
        "........",
        "........",
        "...BBB..",
        "........",
        "........",
        "........",
        "........",
    });
    const Board before = board_from_rows({
        "........",
        "........",
        "........",
        "...WW...",
        "........",
        "........",
        "........",
        "........",
    });
    const std::vector<Position> flips{{3, 3}, {3, 4}};

    // unique: (2,2)(2,3)(2,4)(2,5)(3,2)(4,2)(4,3)(4,4)(4,5) の 9 マス。着手したマスは数えない
    KADOKA_REQUIRE(count_openness_unique_post(after, flips) == 9);
    // sum: (3,3) の周囲 7 マス + (3,4) の周囲 7 マス（着手前は (3,5) も空き）
    KADOKA_REQUIRE(count_openness_sum_pre(before, flips) == 14);
}

/*
{
  "責務": {
    "test_quiet_move_with_pass_pressure": "中割り（解放度 0）と相手の合法手 0（pass 圧力）を確かめる"
  }
}
*/
void test_quiet_move_with_pass_pressure() {
    // 唯一の空きは (3,5)。黒が打つと白の (3,3) と (3,4) を返し、盤面が埋まる
    const Board board = board_from_rows({
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBWW.BB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBBBBBB",
    });
    MidgameConfig config;
    config.enable_sum_pre_metric = true;
    const CandidateEvaluation e = evaluate_midgame_candidate(board, Player::Black, Position{3, 5}, config);
    const CandidateFeatures& f = e.features;

    KADOKA_REQUIRE(f.flipped_count == 2);
    KADOKA_REQUIRE(f.openness_unique_post == 0);
    KADOKA_REQUIRE(f.is_zero_openness);
    // 互換 metric は (3,4) の周囲の (3,5) を着手前に数えるため 1
    KADOKA_REQUIRE(f.openness_sum_pre.has_value());
    KADOKA_REQUIRE(*f.openness_sum_pre == 1);
    KADOKA_REQUIRE(f.opp_mobility == 0);
    KADOKA_REQUIRE(e.contributions.pass_pressure > 0.0);
    KADOKA_REQUIRE(e.contributions.quiet == MidgameWeights{}.quiet);
    // 自分の frontier は着手前の 7 から 0 へ減る
    KADOKA_REQUIRE(f.frontier_delta == -7);
    KADOKA_REQUIRE(std::fabs(e.mid_score - e.contributions.total()) < 1e-12);
}

/*
{
  "責務": {
    "test_low_openness_preferred_when_only_openness_weighs": "解放度だけを weight にした時、解放度の低い手が高く評価されることを確かめる"
  }
}
*/
void test_low_openness_preferred_when_only_openness_weighs() {
    // 行 3 の (3,5) は解放度 0 の中割り。行 6 の (6,2) は (6,1) を返し、空きに接する（解放度 3）
    const Board board = board_from_rows({
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBWW.BB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BW......",
        "........",
    });
    MidgameConfig config;
    config.enable_reply_openness = false;
    config.weights = MidgameWeights{};
    config.weights.opp_mobility = 0.0;
    config.weights.pass_pressure = 0.0;
    config.weights.potential = 0.0;
    config.weights.frontier = 0.0;
    config.weights.corner = 0.0;
    config.weights.corner_concession = 0.0;
    config.weights.x_risk = 0.0;
    config.weights.c_risk = 0.0;
    config.weights.edge = 0.0;
    config.weights.stable = 0.0;
    config.weights.forced_pressure = 0.0;
    config.weights.quiet = 0.0;

    const CandidateEvaluation low = evaluate_midgame_candidate(board, Player::Black, Position{3, 5}, config);
    const CandidateEvaluation high = evaluate_midgame_candidate(board, Player::Black, Position{6, 2}, config);
    KADOKA_REQUIRE(low.features.openness_unique_post < high.features.openness_unique_post);
    KADOKA_REQUIRE(low.mid_score > high.mid_score);
}

/*
{
  "責務": {
    "test_opponent_mobility_flags": "相手の合法手数 0 と多数の場合の pass 圧力・強制圧力のフラグを確かめる"
  }
}
*/
void test_opponent_mobility_flags() {
    const Board board = board_from_rows({
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBWW.BB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBBBBBB",
    });
    const CandidateEvaluation zero = eval(board, Player::Black, Position{3, 5});
    KADOKA_REQUIRE(zero.features.opp_mobility == 0);
    KADOKA_REQUIRE(!zero.features.forced_pressure);
    KADOKA_REQUIRE(zero.contributions.pass_pressure > 0.0);

    // 標準の開始局面で黒が (2,3) に打つと、白は複数の合法手を持つ（多数の場合）
    const CandidateEvaluation many = eval(standard_start(), Player::Black, Position{2, 3});
    KADOKA_REQUIRE(many.features.opp_mobility >= 2);
    KADOKA_REQUIRE(!many.features.forced_pressure);
    KADOKA_REQUIRE(many.contributions.pass_pressure == 0.0);
    KADOKA_REQUIRE(many.features.forced_pressure == (many.features.opp_mobility == 1));
}

/*
{
  "責務": {
    "test_x_square_danger_when_corner_empty": "隣接隅が空の X 打ちが減点されることを確かめる"
  }
}
*/
void test_x_square_danger_when_corner_empty() {
    const Board board = board_from_rows({
        "........",
        "........",
        "..W.....",
        "...B....",
        "........",
        "........",
        "........",
        "........",
    });
    const CandidateEvaluation e = eval(board, Player::Black, Position{1, 1});
    KADOKA_REQUIRE(e.features.flipped_count == 1);
    KADOKA_REQUIRE(e.features.unsafe_x == 1);
    KADOKA_REQUIRE(e.contributions.x_risk < 0.0);
}

/*
{
  "責務": {
    "test_x_square_not_penalized_when_corner_owned": "隣接隅が自分の石の X 石を一律に減点しないことを確かめる"
  }
}
*/
void test_x_square_not_penalized_when_corner_owned() {
    const Board board = board_from_rows({
        "B.......",
        "........",
        "..W.....",
        "...B....",
        "........",
        "........",
        "........",
        "........",
    });
    const CandidateEvaluation e = eval(board, Player::Black, Position{1, 1});
    KADOKA_REQUIRE(e.features.unsafe_x == 0);
    KADOKA_REQUIRE(e.contributions.x_risk == 0.0);
    KADOKA_REQUIRE(e.features.corner_gain == 0);
}

/*
{
  "責務": {
    "test_c_square_danger_when_corner_empty": "隣接隅が空の C 打ちが減点されることを確かめる"
  }
}
*/
void test_c_square_danger_when_corner_empty() {
    // 黒が (0,1) に打つと、(0,2) の白を (0,3) の黒が挟んで返す。(0,0) は空き
    const Board board_c = board_from_rows({
        "..WB....",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
    });
    const CandidateEvaluation e = eval(board_c, Player::Black, Position{0, 1});
    KADOKA_REQUIRE(e.features.unsafe_c == 1);
    KADOKA_REQUIRE(e.contributions.c_risk < 0.0);
}

/*
{
  "責務": {
    "test_corner_gain_and_stable_count": "隅を取る手の加点と、隅の石を安定石として数えることを確かめる"
  }
}
*/
void test_corner_gain_and_stable_count() {
    const Board corner = board_from_rows({
        ".WB.....",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
    });
    const CandidateEvaluation e = eval(corner, Player::Black, Position{0, 0});
    KADOKA_REQUIRE(e.features.corner_gain == 1);
    KADOKA_REQUIRE(e.features.stable_delta == 1);
    KADOKA_REQUIRE(e.contributions.corner > 0.0);
}

/*
{
  "責務": {
    "test_corner_concession_detected": "相手が隅へ打てるようになる手を検出し減点することを確かめる"
  }
}
*/
void test_corner_concession_detected() {
    // 黒が (0,1) に打つと (1,1) の白を返す。すると白は (0,0) を (0,1) の黒と (0,2) の白で取れる
    const Board board = board_from_rows({
        "..W.....",
        ".W......",
        ".B......",
        "........",
        "........",
        "........",
        "........",
        "........",
    });
    const CandidateEvaluation e = eval(board, Player::Black, Position{0, 1});
    KADOKA_REQUIRE(e.features.corner_concession == 1);
    KADOKA_REQUIRE(e.features.opponent_corner_count == 1);
    KADOKA_REQUIRE(e.contributions.corner_concession < 0.0);
}

/*
{
  "責務": {
    "test_greedy_many_flips_not_selected": "大量返しの手が解放度の低い中割りより選ばれないことを確かめる"
  }
}
*/
void test_greedy_many_flips_not_selected() {
    // 行 6 の (6,4) は白 3 枚を返すが、返した石の周囲が空いて解放度が大きい。(3,5) は 2 枚返す中割り
    const Board board = board_from_rows({
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBWW.BB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BWWW....",
        "........",
    });
    const auto candidates = evaluate_midgame(board, Player::Black, MidgameConfig{});
    const CandidateEvaluation& quiet = find_candidate(candidates, Position{3, 5});
    const CandidateEvaluation& greedy = find_candidate(candidates, Position{6, 4});
    KADOKA_REQUIRE(quiet.contributions.disc_gain == 0.0);
    KADOKA_REQUIRE(quiet.contributions.disc_difference == 0.0);
    KADOKA_REQUIRE(quiet.mid_score > greedy.mid_score);
    const auto best = select_best_midgame_candidate(candidates);
    KADOKA_REQUIRE(best.has_value());
    KADOKA_REQUIRE((candidates[*best].features.move != Position{6, 4}));
    KADOKA_REQUIRE(greedy.features.flipped_count > quiet.features.flipped_count);
}

/*
{
  "責務": {
    "test_evaluate_all_candidates_and_score_semantics": "全合法手の評価と ScoreValue の意味・視点・確からしさを確かめる"
  }
}
*/
void test_evaluate_all_candidates_and_score_semantics() {
    const Board start = standard_start();
    const auto candidates = evaluate_midgame(start, Player::Black, MidgameConfig{});
    const auto legal = rules::legal_moves(start, Player::Black);
    KADOKA_REQUIRE(candidates.size() == legal.size());
    for (std::size_t i = 0; i < legal.size(); ++i) {
        KADOKA_REQUIRE(candidates[i].features.move == legal[i]);
        KADOKA_REQUIRE(candidates[i].score.semantic == ScoreSemantic::Heuristic);
        KADOKA_REQUIRE(candidates[i].score.perspective == ScorePerspective::SideToMove);
        KADOKA_REQUIRE(candidates[i].score.certainty == ScoreCertainty::Estimated);
        KADOKA_REQUIRE(!candidates[i].score.scale_id.empty());
        KADOKA_REQUIRE(candidates[i].score.value == candidates[i].mid_score);
    }
    KADOKA_REQUIRE(select_best_midgame_candidate(candidates).has_value());

    // 合法手が無い局面は空の結果になる
    const Board full = board_from_rows({
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBBBBBB",
        "BBBBBBBB",
    });
    KADOKA_REQUIRE(evaluate_midgame(full, Player::White, MidgameConfig{}).empty());
    KADOKA_REQUIRE(!select_best_midgame_candidate({}).has_value());
}

/*
{
  "責務": {
    "test_invalid_inputs_are_errors": "非合法手・不正な盤面・不正な設定を例外にすることを確かめる"
  }
}
*/
void test_invalid_inputs_are_errors() {
    const Board start = standard_start();
    require_throws<std::invalid_argument>([&] {
        (void)evaluate_midgame_candidate(start, Player::Black, Position{0, 0}, MidgameConfig{});
    });

    const Board small(6);
    require_throws<std::invalid_argument>([&] {
        (void)evaluate_midgame(small, Player::Black, MidgameConfig{});
    });

    MidgameConfig bad_weight;
    bad_weight.weights.openness = std::numeric_limits<double>::quiet_NaN();
    require_throws<std::invalid_argument>([&] {
        (void)evaluate_midgame(start, Player::Black, bad_weight);
    });

    MidgameConfig empty_id;
    empty_id.profile_id = "";
    require_throws<std::invalid_argument>([&] {
        validate_midgame_config(empty_id);
    });
}

/*
{
  "責務": {
    "test_diagnostic_fields_cover_candidate": "診断項目が候補ごとに出て、mid_score と一致することを確かめる"
  }
}
*/
void test_diagnostic_fields_cover_candidate() {
    const Board start = standard_start();
    MidgameConfig config;
    config.enable_sum_pre_metric = true;
    const auto candidates = evaluate_midgame(start, Player::Black, config);
    KADOKA_REQUIRE(!candidates.empty());
    const auto fields = midgame_diagnostic_fields(candidates.front());
    bool has_sum = false;
    bool has_reply = false;
    double mid = std::numeric_limits<double>::quiet_NaN();
    for (const auto& [name, value] : fields) {
        if (name == "midgame.raw.openness_sum_pre") {
            has_sum = true;
        }
        if (name == "midgame.raw.opp_best_openness") {
            has_reply = true;
        }
        if (name == "midgame.mid_score") {
            mid = value;
        }
    }
    KADOKA_REQUIRE(has_sum);
    KADOKA_REQUIRE(has_reply);
    KADOKA_REQUIRE(mid == candidates.front().mid_score);
}

/*
{
  "責務": {
    "test_openness_normalized_by_board_area": "標準解放度の正規化値が unique 数を板面積で割った値と一致し、診断項目にも同じ値が出ることを確かめる"
  },
  "処理": "開始局面の全候補について openness_normalized * 64 が openness_unique_post に等しく、0 以上 1 以下に収まることを検査する。診断項目 midgame.raw.openness_normalized も同じ値を持つ"
}
*/
void test_openness_normalized_by_board_area() {
    const Board start = standard_start();
    const MidgameConfig config;
    const auto candidates = evaluate_midgame(start, Player::Black, config);
    KADOKA_REQUIRE(!candidates.empty());
    const double area = 8.0 * 8.0;
    for (const auto& candidate : candidates) {
        const CandidateFeatures& f = candidate.features;
        KADOKA_REQUIRE(std::fabs(f.openness_normalized - static_cast<double>(f.openness_unique_post) / area) < 1e-12);
        KADOKA_REQUIRE(f.openness_normalized >= 0.0 && f.openness_normalized <= 1.0);
        bool found = false;
        for (const auto& [name, value] : midgame_diagnostic_fields(candidate)) {
            if (name == "midgame.raw.openness_normalized") {
                found = true;
                KADOKA_REQUIRE(std::fabs(value - f.openness_normalized) < 1e-12);
            }
        }
        KADOKA_REQUIRE(found);
    }
}

/*
{
  "責務": {
    "test_invariants_over_played_positions": "決定的に進めた対局の各局面で、全候補の不変条件を確かめる"
  }
}
*/
void test_invariants_over_played_positions() {
    Board board = standard_start();
    Player side = Player::Black;
    MidgameConfig config;
    config.enable_sum_pre_metric = true;

    for (std::size_t ply = 0; ply < 60; ++ply) {
        const auto legal = rules::legal_moves(board, side);
        if (legal.empty()) {
            if (rules::legal_moves(board, opponent(side)).empty()) {
                break;
            }
            side = opponent(side);
            continue;
        }

        const auto candidates = evaluate_midgame(board, side, config);
        KADOKA_REQUIRE(candidates.size() == legal.size());
        for (const auto& e : candidates) {
            const CandidateFeatures& f = e.features;
            // 寄与の合計と mid_score が一致し、有限である
            KADOKA_REQUIRE(std::isfinite(e.mid_score));
            KADOKA_REQUIRE(std::fabs(e.mid_score - e.contributions.total()) < 1e-9);
            KADOKA_REQUIRE(e.score.value == e.mid_score);

            // 着手後の盤面を別に作って、相手の合法手数と frontier を独立に数える
            Board after = board;
            KADOKA_REQUIRE(rules::apply_move(after, f.move, side));
            const std::size_t expected_opp_mobility = rules::legal_moves(after, opponent(side)).size();
            KADOKA_REQUIRE(f.opp_mobility == expected_opp_mobility);
            KADOKA_REQUIRE(f.forced_pressure == (f.opp_mobility == 1));
            KADOKA_REQUIRE((e.contributions.pass_pressure > 0.0) == (f.opp_mobility == 0));

            // 標準の解放度は互換の sum 以下（sum は重複する空きも数えるため）
            KADOKA_REQUIRE(f.openness_sum_pre.has_value());
            KADOKA_REQUIRE(f.openness_unique_post <= *f.openness_sum_pre);
            KADOKA_REQUIRE(f.is_zero_openness == (f.openness_unique_post == 0));

            // 1 応答分析は相手の各合法手の後の解放度の最小値と一致する（深い探索はしない）
            if (f.opp_mobility > 0) {
                KADOKA_REQUIRE(f.opp_best_openness.has_value());
                std::size_t expected = std::numeric_limits<std::size_t>::max();
                for (const Position reply : rules::legal_moves(after, opponent(side))) {
                    const auto flips = rules::flips_for_move(after, reply, opponent(side));
                    Board after_reply = after;
                    KADOKA_REQUIRE(rules::apply_move(after_reply, reply, opponent(side)));
                    const std::size_t open = count_openness_unique_post(after_reply, flips);
                    if (open < expected) {
                        expected = open;
                    }
                }
                KADOKA_REQUIRE(*f.opp_best_openness == expected);
            } else {
                KADOKA_REQUIRE(!f.opp_best_openness.has_value());
            }

            // 色の反転に対して対称: 盤面の色を入れ替え、手番も入れ替えた局面で同じ合計になる
            const Board flipped_board = inverted(board);
            const CandidateEvaluation mirror =
                evaluate_midgame_candidate(flipped_board, opponent(side), f.move, config);
            KADOKA_REQUIRE(std::fabs(mirror.mid_score - e.mid_score) < 1e-9);
        }

        // 合法手の中から決定的に 1 手進める
        const Position next = legal[(ply * 7) % legal.size()];
        KADOKA_REQUIRE(rules::apply_move(board, next, side));
        side = opponent(side);
    }
}

}  // namespace

/*
{
  "責務": { "test_candidate_ranking_and_deltas": "候補の順位付けと最善手との差分が、寄与の定義と一致することを確かめる" },
  "処理": [
    "標準の開始局面と、数手進めた局面で全候補を評価する",
    "rank_midgame_candidates の先頭が select_best_midgame_candidate と一致することを確かめる",
    "順位が mid_score の降順で、添字の全体が 1 回ずつ現れることを確かめる",
    "最善との差が 0 以下で、寄与の差の合計が mid_score の差と一致することを確かめる"
  ],
  "引数": {},
  "戻り値": { "void": "検査に失敗した時は例外を投げる" },
  "副作用": "なし"
}
*/
void test_candidate_ranking_and_deltas() {
    Board mid = standard_start();
    Player side = Player::Black;
    for (std::size_t ply = 0; ply < 6; ++ply) {
        const auto legal = rules::legal_moves(mid, side);
        KADOKA_REQUIRE(!legal.empty());
        KADOKA_REQUIRE(rules::apply_move(mid, legal.front(), side));
        side = opponent(side);
    }

    const std::array<Board, 2> positions{standard_start(), mid};
    const std::array<Player, 2> sides{Player::Black, side};
    for (std::size_t p = 0; p < positions.size(); ++p) {
        const auto candidates = evaluate_midgame(positions[p], sides[p], MidgameConfig{});
        KADOKA_REQUIRE(!candidates.empty());
        const auto ranked = rank_midgame_candidates(candidates);
        KADOKA_REQUIRE(ranked.size() == candidates.size());

        const auto best = select_best_midgame_candidate(candidates);
        KADOKA_REQUIRE(best.has_value());
        KADOKA_REQUIRE(ranked.front().index == *best);
        KADOKA_REQUIRE(ranked.front().delta_from_best == 0.0);

        std::vector<bool> seen(candidates.size(), false);
        for (std::size_t i = 0; i < ranked.size(); ++i) {
            const CandidateDelta& d = ranked[i];
            KADOKA_REQUIRE(d.index < candidates.size());
            KADOKA_REQUIRE(!seen[d.index]);
            seen[d.index] = true;
            KADOKA_REQUIRE(d.mid_score == candidates[d.index].mid_score);
            KADOKA_REQUIRE(d.delta_from_best <= 0.0);
            KADOKA_REQUIRE(std::fabs(d.delta_from_best - (d.mid_score - ranked.front().mid_score)) < 1e-9);
            KADOKA_REQUIRE(std::fabs(d.contribution_delta_from_best.total() - d.delta_from_best) < 1e-9);
            if (i > 0) {
                KADOKA_REQUIRE(ranked[i - 1].mid_score >= d.mid_score);
            }
        }
    }
    KADOKA_REQUIRE(rank_midgame_candidates({}).empty());
}

/*
{
  "責務": { "test_ranking_ties_keep_move_order": "同点の候補は元の合法手の順序（添字の昇順）で並ぶことを確かめる" },
  "処理": ["同じ評価の候補を 3 つ作り、順位付けの結果の添字が 0, 1, 2 の順になることを確かめる"],
  "引数": {},
  "戻り値": { "void": "検査に失敗した時は例外を投げる" },
  "副作用": "なし"
}
*/
void test_ranking_ties_keep_move_order() {
    const auto base = evaluate_midgame(standard_start(), Player::Black, MidgameConfig{});
    KADOKA_REQUIRE(base.size() >= 2);
    std::vector<CandidateEvaluation> tied{base[0], base[0], base[0]};
    const auto ranked = rank_midgame_candidates(tied);
    KADOKA_REQUIRE(ranked.size() == 3);
    KADOKA_REQUIRE(ranked[0].index == 0);
    KADOKA_REQUIRE(ranked[1].index == 1);
    KADOKA_REQUIRE(ranked[2].index == 2);
    KADOKA_REQUIRE(select_best_midgame_candidate(tied) == std::optional<std::size_t>{0});
}

/*
{
  "責務": { "test_phase_weight_scales_without_reordering": "phase の中盤 weight は mid_score の尺度だけを決め、候補の順位を変えないことを確かめる" },
  "処理": [
    "midgame_weight が 1.0 の時は mid_score と同じ値になることを確かめる",
    "midgame_weight を 0.5 にすると値が半分になり、順位が変わらないことを確かめる",
    "範囲外・非有限の weight と、非有限の mid_score を拒否することを確かめる"
  ],
  "引数": {},
  "戻り値": { "void": "検査に失敗した時は例外を投げる" },
  "副作用": "なし"
}
*/
void test_phase_weight_scales_without_reordering() {
    const auto candidates = evaluate_midgame(standard_start(), Player::Black, MidgameConfig{});
    KADOKA_REQUIRE(!candidates.empty());

    phase::PhaseBlend full{};
    full.midgame_weight = 1.0;
    phase::PhaseBlend half{};
    half.midgame_weight = 0.5;
    half.opening_weight = 0.0;
    half.parity_weight = 0.5;
    half.late_weight = 0.0;

    const auto order_before = rank_midgame_candidates(candidates);
    std::vector<CandidateEvaluation> scaled = candidates;
    for (CandidateEvaluation& candidate : scaled) {
        const double weighted = phase_weighted_midgame_score(candidate.mid_score, half);
        KADOKA_REQUIRE(std::fabs(weighted - 0.5 * candidate.mid_score) < 1e-12);
        KADOKA_REQUIRE(phase_weighted_midgame_score(candidate.mid_score, full) == candidate.mid_score);
        candidate.mid_score = weighted;
    }
    const auto order_after = rank_midgame_candidates(scaled);
    KADOKA_REQUIRE(order_before.size() == order_after.size());
    for (std::size_t i = 0; i < order_before.size(); ++i) {
        KADOKA_REQUIRE(order_before[i].index == order_after[i].index);
    }

    phase::PhaseBlend bad{};
    bad.midgame_weight = 1.5;
    bool rejected_weight = false;
    try {
        (void)phase_weighted_midgame_score(1.0, bad);
    } catch (const std::invalid_argument&) {
        rejected_weight = true;
    }
    KADOKA_REQUIRE(rejected_weight);

    bool rejected_score = false;
    try {
        (void)phase_weighted_midgame_score(std::numeric_limits<double>::quiet_NaN(), full);
    } catch (const std::domain_error&) {
        rejected_score = true;
    }
    KADOKA_REQUIRE(rejected_score);
}

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"frontier_zero_on_full_board", test_frontier_zero_on_full_board},
        {"frontier_and_exposure_invariants", test_frontier_and_exposure_invariants},
        {"frontier_and_exposure_symmetry", test_frontier_and_exposure_symmetry},
        {"exposure_and_flip_cost_weights", test_exposure_and_flip_cost_weights},
        {"board_area_normalization_three_sizes", test_board_area_normalization_three_sizes},
        {"unique_and_sum_pre_metrics_differ", test_unique_and_sum_pre_metrics_differ},
        {"quiet_move_with_pass_pressure", test_quiet_move_with_pass_pressure},
        {"low_openness_preferred_when_only_openness_weighs", test_low_openness_preferred_when_only_openness_weighs},
        {"opponent_mobility_flags", test_opponent_mobility_flags},
        {"x_square_danger_when_corner_empty", test_x_square_danger_when_corner_empty},
        {"x_square_not_penalized_when_corner_owned", test_x_square_not_penalized_when_corner_owned},
        {"c_square_danger_when_corner_empty", test_c_square_danger_when_corner_empty},
        {"corner_gain_and_stable_count", test_corner_gain_and_stable_count},
        {"corner_concession_detected", test_corner_concession_detected},
        {"greedy_many_flips_not_selected", test_greedy_many_flips_not_selected},
        {"evaluate_all_candidates_and_score_semantics", test_evaluate_all_candidates_and_score_semantics},
        {"invalid_inputs_are_errors", test_invalid_inputs_are_errors},
        {"diagnostic_fields_cover_candidate", test_diagnostic_fields_cover_candidate},
        {"openness_normalized_by_board_area", test_openness_normalized_by_board_area},
        {"invariants_over_played_positions", test_invariants_over_played_positions},
        {"candidate_ranking_and_deltas", test_candidate_ranking_and_deltas},
        {"ranking_ties_keep_move_order", test_ranking_ties_keep_move_order},
        {"phase_weight_scales_without_reordering", test_phase_weight_scales_without_reordering},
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
