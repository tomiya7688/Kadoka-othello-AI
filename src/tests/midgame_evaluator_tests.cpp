#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/midgame_evaluator.hpp"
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

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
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
        {"invariants_over_played_positions", test_invariants_over_played_positions},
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
