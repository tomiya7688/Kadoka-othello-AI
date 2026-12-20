#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/playout.hpp"
#include "kadoka_othello/pure_monte_carlo.hpp"
#include "kadoka_othello/rules.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "make_initial_board": "指定した盤面サイズの開始局面（中央の4つの石）を作る（合成の局面、テスト用）" },
  "引数": { "size": "盤面の一辺（偶数）" },
  "戻り値": { "Board": "開始局面。黒の手番で始まる" }
}
*/
Board make_initial_board(std::size_t size) {
    Board board(size);
    const std::size_t h = size / 2;
    board.set(Position{h - 1, h - 1}, Cell::White);
    board.set(Position{h - 1, h}, Cell::Black);
    board.set(Position{h, h - 1}, Cell::Black);
    board.set(Position{h, h}, Cell::White);
    return board;
}

/*
{
  "責務": { "make_pass_only_board": "黒白どちらも合法手が無い全埋めの 4x4 盤を作る（合成の局面、パス判定のテスト用）" },
  "戻り値": { "Board": "全マスが埋まった盤面。(0,0) だけが白" }
}
*/
Board make_pass_only_board() {
    Board board(4);
    for (std::size_t row = 0; row < 4; ++row) {
        for (std::size_t col = 0; col < 4; ++col) {
            board.set(Position{row, col}, Cell::Black);
        }
    }
    board.set(Position{0, 0}, Cell::White);
    return board;
}

/*
{
  "責務": { "make_single_move_board": "黒の合法手が (0,3) の1つだけになる 4x4 盤を作る（合成の局面、単一合法手のテスト用）" },
  "戻り値": { "Board": "黒番で合法手が1つだけの盤面" }
}
*/
Board make_single_move_board() {
    Board board(4);
    for (std::size_t row = 1; row < 4; ++row) {
        for (std::size_t col = 0; col < 4; ++col) {
            board.set(Position{row, col}, Cell::Black);
        }
    }
    board.set(Position{0, 0}, Cell::Black);
    board.set(Position{0, 1}, Cell::White);
    board.set(Position{0, 2}, Cell::White);
    return board;
}

/*
{
  "責務": { "make_view": "盤面から AI 入力（CoreStateView）を作る" },
  "引数": { "board": "盤面への参照（寿命は呼び出し側が保証する）", "side": "手番" },
  "戻り値": { "CoreStateView": "標準規則・時間制限なしの入力" }
}
*/
CoreStateView make_view(const Board& board, Player side) {
    CoreStateView view;
    view.board = &board;
    view.side_to_move = side;
    return view;
}

// 純粋モンテカルロの playout 成績の合計が、試行数の合計と一致することを確かめる
void test_playout_outcomes_are_counted_consistently() {
    const Board board = make_initial_board(8);
    std::mt19937_64 rng(7);
    playout::PlayoutStats stats;
    for (int i = 0; i < 200; ++i) {
        const GameResult result = playout::run_random_playout(board, Player::Black, GameVariant::Standard, rng);
        KADOKA_REQUIRE(result.black_discs + result.white_discs <= 64);
        KADOKA_REQUIRE(result.black_discs + result.white_discs >= 4);
        playout::record_playout(stats, result, Player::Black, GameVariant::Standard);
    }
    KADOKA_REQUIRE(stats.playouts == 200);
    KADOKA_REQUIRE(stats.wins + stats.losses + stats.draws == stats.playouts);
    // 元の盤面は変えてはならない
    KADOKA_REQUIRE(board.count(Cell::Black) == 2);
    KADOKA_REQUIRE(board.count(Cell::White) == 2);
}

// 同じ seed の playout は同じ終局になり、違う seed では結果の列が変わりうる
void test_playout_is_reproducible_with_seed() {
    const Board board = make_initial_board(8);
    std::mt19937_64 first(99);
    std::mt19937_64 second(99);
    for (int i = 0; i < 50; ++i) {
        const GameResult a = playout::run_random_playout(board, Player::Black, GameVariant::Standard, first);
        const GameResult b = playout::run_random_playout(board, Player::Black, GameVariant::Standard, second);
        KADOKA_REQUIRE(a.black_discs == b.black_discs);
        KADOKA_REQUIRE(a.white_discs == b.white_discs);
    }
}

// 勝率は引き分けを 0.5 勝として数え、平均石差は視点側の符号で計算する
void test_win_rate_and_mean_disc_diff_definitions() {
    playout::PlayoutStats stats;
    stats.playouts = 4;
    stats.wins = 2;
    stats.losses = 1;
    stats.draws = 1;
    stats.disc_diff_sum = 6;
    KADOKA_REQUIRE(stats.win_rate() == 0.625);
    KADOKA_REQUIRE(stats.mean_disc_diff() == 1.5);

    playout::PlayoutStats empty;
    KADOKA_REQUIRE(empty.win_rate() == 0.0);
    KADOKA_REQUIRE(empty.mean_disc_diff() == 0.0);
}

// 同点時の tie-break は勝率、石差、試行数、添字の順で決まり、試行していない候補は選ばない
void test_tie_break_order_is_fixed() {
    auto make = [](std::uint64_t playouts, std::uint64_t wins, std::int64_t disc_sum, std::size_t row) {
        PureMonteCarloCandidateStats candidate;
        candidate.move = Position{row, 0};
        candidate.stats.playouts = playouts;
        candidate.stats.wins = wins;
        candidate.stats.losses = playouts - wins;
        candidate.stats.disc_diff_sum = disc_sum;
        return candidate;
    };

    // 勝率が高い候補が最優先
    KADOKA_REQUIRE(select_best_candidate({make(10, 6, 0, 0), make(10, 7, -50, 1)}) == std::optional<std::size_t>(1));
    // 勝率が同じなら石差が大きい候補
    KADOKA_REQUIRE(select_best_candidate({make(10, 6, 0, 0), make(10, 6, 20, 1)}) == std::optional<std::size_t>(1));
    // 勝率と石差が同じなら試行数が多い候補
    KADOKA_REQUIRE(select_best_candidate({make(10, 6, 20, 0), make(20, 12, 40, 1)}) == std::optional<std::size_t>(1));
    // 全て同じなら添字が小さい候補（決定的な順序）
    KADOKA_REQUIRE(select_best_candidate({make(10, 6, 0, 0), make(10, 6, 0, 1)}) == std::optional<std::size_t>(0));
    // 試行数 0 の候補は選ばず、全て 0 なら空
    KADOKA_REQUIRE(select_best_candidate({make(0, 0, 0, 0), make(4, 1, 0, 1)}) == std::optional<std::size_t>(1));
    KADOKA_REQUIRE(!select_best_candidate({make(0, 0, 0, 0)}).has_value());
}

// 合法手が無い局面では Pass を返す（パスを正しく返せる）
void test_pass_is_returned_when_no_legal_move() {
    const Board board = make_pass_only_board();
    PureMonteCarloAI ai(PureMonteCarloConfig{1000, std::nullopt, 1});
    const AIOutput output = ai.think(make_view(board, Player::Black));
    KADOKA_REQUIRE(output.decision.kind == AIDecisionKind::Pass);
    KADOKA_REQUIRE(!ai_output_selected_move(output).has_value());
    KADOKA_REQUIRE(output.metrics.simulations == std::optional<std::uint64_t>(0));
}

// 合法手が1つなら playout を省略して、その手を返す
void test_single_legal_move_skips_playouts() {
    const Board board = make_single_move_board();
    PureMonteCarloAI ai(PureMonteCarloConfig{1000, 500, 1});
    const PureMonteCarloSearchResult result = ai.search(make_view(board, Player::Black));
    KADOKA_REQUIRE(result.total_playouts == 0);
    KADOKA_REQUIRE(result.decision.kind == AIDecisionKind::Move);
    KADOKA_REQUIRE(result.decision.move == (Position{0, 3}));
}

// 同じ seed と同じ playout 上限なら、同じ手と同じ候補別の成績になる
void test_same_seed_and_budget_reproduce_result() {
    const Board board = make_initial_board(8);
    PureMonteCarloAI first(PureMonteCarloConfig{60000, 400, 2024});
    PureMonteCarloAI second(PureMonteCarloConfig{60000, 400, 2024});
    const PureMonteCarloSearchResult a = first.search(make_view(board, Player::Black));
    const PureMonteCarloSearchResult b = second.search(make_view(board, Player::Black));
    KADOKA_REQUIRE(a.decision.move == b.decision.move);
    KADOKA_REQUIRE(a.candidates.size() == b.candidates.size());
    for (std::size_t i = 0; i < a.candidates.size(); ++i) {
        KADOKA_REQUIRE(a.candidates[i].move == b.candidates[i].move);
        KADOKA_REQUIRE(a.candidates[i].stats.playouts == b.candidates[i].stats.playouts);
        KADOKA_REQUIRE(a.candidates[i].stats.wins == b.candidates[i].stats.wins);
        KADOKA_REQUIRE(a.candidates[i].stats.disc_diff_sum == b.candidates[i].stats.disc_diff_sum);
    }
}

// 候補別の試行数の合計は total_playouts と一致し、上限ちょうどで止まる
void test_candidate_playouts_sum_to_total_and_budget_is_exact() {
    const Board board = make_initial_board(8);
    PureMonteCarloAI ai(PureMonteCarloConfig{60000, 300, 11});
    const PureMonteCarloSearchResult result = ai.search(make_view(board, Player::Black));
    std::uint64_t sum = 0;
    for (const PureMonteCarloCandidateStats& candidate : result.candidates) {
        sum += candidate.stats.playouts;
        KADOKA_REQUIRE(candidate.stats.wins + candidate.stats.losses + candidate.stats.draws ==
                       candidate.stats.playouts);
        // round-robin なので、300 回の上限では各候補が均等（±1）に試行される
        KADOKA_REQUIRE(candidate.stats.playouts == 75);
    }
    KADOKA_REQUIRE(sum == result.total_playouts);
    KADOKA_REQUIRE(result.total_playouts == 300);
    KADOKA_REQUIRE(!result.fallback);
}

// 選んだ手は、候補の成績から select_best_candidate で決めた手と一致する
void test_chosen_move_matches_best_candidate() {
    const Board board = make_initial_board(8);
    PureMonteCarloAI ai(PureMonteCarloConfig{60000, 240, 5});
    const PureMonteCarloSearchResult result = ai.search(make_view(board, Player::Black));
    const std::optional<std::size_t> best = select_best_candidate(result.candidates);
    KADOKA_REQUIRE(best.has_value());
    KADOKA_REQUIRE(result.decision.move == result.candidates[*best].move);
}

// 6x6・8x8・10x10 の全てで、合法手を返す（共通 I/F で扱う）
void test_all_supported_board_sizes_return_legal_moves() {
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        const Board board = make_initial_board(size);
        PureMonteCarloAI ai(PureMonteCarloConfig{60000, 100, 3});
        const AIOutput output = ai.think(make_view(board, Player::Black));
        KADOKA_REQUIRE(output.decision.kind == AIDecisionKind::Move);
        const std::optional<Position> move = ai_output_selected_move(output);
        KADOKA_REQUIRE(move.has_value());
        KADOKA_REQUIRE(rules::is_legal_move(board, *move, Player::Black));
    }
}

// 極端に短い制限時間でも、合法手を必ず返す（playout が1回も終わらなくても fallback する）
void test_tiny_time_limit_still_returns_legal_move() {
    const Board board = make_initial_board(8);
    PureMonteCarloAI ai(PureMonteCarloConfig{1, std::nullopt, 8});
    const AIOutput output = ai.think(make_view(board, Player::Black));
    KADOKA_REQUIRE(output.decision.kind == AIDecisionKind::Move);
    KADOKA_REQUIRE(rules::is_legal_move(board, *ai_output_selected_move(output), Player::Black));
}

// inspect は全合法手を候補にし、policy は試行割合の和（1）になる。評価は勝率（0 以上 1 以下）
void test_inspect_reports_all_candidates() {
    const Board board = make_initial_board(8);
    PureMonteCarloAI ai(PureMonteCarloConfig{60000, 200, 21});
    const AIInspection inspection = ai.inspect(make_view(board, Player::Black));
    KADOKA_REQUIRE(inspection.candidates.size() == 4);
    double policy_sum = 0.0;
    for (const AICandidate& candidate : inspection.candidates) {
        KADOKA_REQUIRE(validate_ai_candidate(candidate));
        KADOKA_REQUIRE(candidate.value >= 0.0 && candidate.value <= 1.0);
        KADOKA_REQUIRE(candidate.value_semantic == ScoreSemantic::WinDrawLoss);
        policy_sum += candidate.policy;
    }
    KADOKA_REQUIRE(policy_sum > 0.999 && policy_sum < 1.001);
    KADOKA_REQUIRE(inspection.output.metrics.simulations == std::optional<std::uint64_t>(200));
}

// profile の識別子は時間制限を一意に表し、形式が違うものは拒否する
void test_profile_ids_are_strict() {
    KADOKA_REQUIRE(pure_monte_carlo_profile_id(500) == "kadoka.pure_monte_carlo.500ms");
    KADOKA_REQUIRE(parse_pure_monte_carlo_profile_id("kadoka.pure_monte_carlo.500ms") ==
                   std::optional<std::uint64_t>(500));
    KADOKA_REQUIRE(parse_pure_monte_carlo_profile_id("kadoka.pure_monte_carlo.60000ms") ==
                   std::optional<std::uint64_t>(60000));
    KADOKA_REQUIRE(!parse_pure_monte_carlo_profile_id("kadoka.pure_monte_carlo.0500ms").has_value());
    KADOKA_REQUIRE(!parse_pure_monte_carlo_profile_id("kadoka.pure_monte_carlo.0ms").has_value());
    KADOKA_REQUIRE(!parse_pure_monte_carlo_profile_id("kadoka.pure_monte_carlo.60001ms").has_value());
    KADOKA_REQUIRE(!parse_pure_monte_carlo_profile_id("kadoka.pure_monte_carlo.+5ms").has_value());
    KADOKA_REQUIRE(!parse_pure_monte_carlo_profile_id("kadoka.pure_monte_carlo.ms").has_value());
    KADOKA_REQUIRE(!parse_pure_monte_carlo_profile_id("kadoka.pure_monte_carlo.5sec").has_value());
    KADOKA_REQUIRE(!parse_pure_monte_carlo_profile_id("kadoka.random").has_value());

    // 標準の時間制限は、AI の実装を複製せず設定だけで作れる
    for (const std::uint64_t limit : kPureMonteCarloStandardTimeLimitsMs) {
        const auto config = make_pure_monte_carlo_config(pure_monte_carlo_profile_id(limit), 1);
        KADOKA_REQUIRE(config.has_value());
        KADOKA_REQUIRE(config->time_limit_ms == limit);
    }
}

// 不正な設定（制限時間 0・上限 0）は例外で拒否する
void test_invalid_config_is_rejected() {
    bool threw_time = false;
    try {
        PureMonteCarloAI ai(PureMonteCarloConfig{0, std::nullopt, 1});
    } catch (const std::invalid_argument&) {
        threw_time = true;
    }
    KADOKA_REQUIRE(threw_time);

    bool threw_budget = false;
    try {
        PureMonteCarloAI ai(PureMonteCarloConfig{100, 0, 1});
    } catch (const std::invalid_argument&) {
        threw_budget = true;
    }
    KADOKA_REQUIRE(threw_budget);
}

}  // namespace

int main() {
    try {
        test_playout_outcomes_are_counted_consistently();
        test_playout_is_reproducible_with_seed();
        test_win_rate_and_mean_disc_diff_definitions();
        test_tie_break_order_is_fixed();
        test_pass_is_returned_when_no_legal_move();
        test_single_legal_move_skips_playouts();
        test_same_seed_and_budget_reproduce_result();
        test_candidate_playouts_sum_to_total_and_budget_is_exact();
        test_chosen_move_matches_best_candidate();
        test_all_supported_board_sizes_return_legal_moves();
        test_tiny_time_limit_still_returns_legal_move();
        test_inspect_reports_all_candidates();
        test_profile_ids_are_strict();
        test_invalid_config_is_rejected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "pure monte carlo tests passed\n";
    return 0;
}
