#include <cmath>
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
#include "kadoka_othello/gumbel_allocation.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/playout.hpp"
#include "kadoka_othello/pure_monte_carlo.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/selective_allocation.hpp"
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

/*
{
  "責務": { "contains_position": "手の一覧に指定の手が含まれるかを調べる（テスト用）" },
  "引数": { "moves": "手の一覧", "move": "調べる手" },
  "戻り値": { "bool": "含まれれば true" }
}
*/
bool contains_position(const std::vector<Position>& moves, Position move) {
    for (const Position candidate : moves) {
        if (candidate == move) {
            return true;
        }
    }
    return false;
}

// 候補の手は、盤面の合法手集合と一致する（重複なし・非合法手なし）。6x6・8x8・10x10 の全てで確かめる
void test_candidates_are_exactly_legal_moves_on_all_sizes() {
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        const Board board = make_initial_board(size);
        PureMonteCarloAI ai(PureMonteCarloConfig{60000, 150, 17});
        const PureMonteCarloSearchResult result = ai.search(make_view(board, Player::Black));
        const std::vector<Position> legal = rules::legal_moves(board, Player::Black);
        KADOKA_REQUIRE(!legal.empty());
        KADOKA_REQUIRE(result.candidates.size() == legal.size());
        for (std::size_t i = 0; i < result.candidates.size(); ++i) {
            const Position move = result.candidates[i].move;
            KADOKA_REQUIRE(rules::is_legal_move(board, move, Player::Black));
            KADOKA_REQUIRE(contains_position(legal, move));
            for (std::size_t j = i + 1; j < result.candidates.size(); ++j) {
                KADOKA_REQUIRE(!(result.candidates[j].move == move));
            }
        }
    }
}

// 合法手ごとの統計（試行数・勝ち・負け・引き分け・石差の総和）は、固定 seed なら全盤面サイズで一致する
void test_per_move_stats_reproduce_with_fixed_seed_on_all_sizes() {
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        const Board board = make_initial_board(size);
        PureMonteCarloAI first(PureMonteCarloConfig{60000, 180, 99});
        PureMonteCarloAI second(PureMonteCarloConfig{60000, 180, 99});
        const PureMonteCarloSearchResult a = first.search(make_view(board, Player::Black));
        const PureMonteCarloSearchResult b = second.search(make_view(board, Player::Black));
        KADOKA_REQUIRE(a.decision.move == b.decision.move);
        KADOKA_REQUIRE(a.candidates.size() == b.candidates.size());
        for (std::size_t i = 0; i < a.candidates.size(); ++i) {
            const playout::PlayoutStats& sa = a.candidates[i].stats;
            const playout::PlayoutStats& sb = b.candidates[i].stats;
            KADOKA_REQUIRE(a.candidates[i].move == b.candidates[i].move);
            KADOKA_REQUIRE(sa.playouts == sb.playouts);
            KADOKA_REQUIRE(sa.wins == sb.wins);
            KADOKA_REQUIRE(sa.losses == sb.losses);
            KADOKA_REQUIRE(sa.draws == sb.draws);
            KADOKA_REQUIRE(sa.disc_diff_sum == sb.disc_diff_sum);
            KADOKA_REQUIRE(sa.playouts >= 1);
        }
    }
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

/*
{
  "責務": { "make_gumbel_config": "Gumbel 配分の設定を作る（合成の局面、テスト用）" },
  "引数": { "budget": "playout 数の上限", "seed": "乱数 seed", "top_k": "Gumbel Top-k の k" },
  "戻り値": { "PureMonteCarloConfig": "GumbelSequentialHalving の設定" }
}
*/
PureMonteCarloConfig make_gumbel_config(std::uint64_t budget, std::uint64_t seed, std::size_t top_k) {
    PureMonteCarloConfig config{60000, budget, seed};
    config.allocation = PureMonteCarloAllocation::GumbelSequentialHalving;
    config.gumbel_top_k = top_k;
    return config;
}

// Sequential Halving の段階数・1段階の試行数・半減の規則が仕様どおりに働く
void test_sequential_halving_schedule_is_exact() {
    using namespace kadoka::othello::gumbel_allocation;
    KADOKA_REQUIRE(sequential_halving_phase_count(1) == 0);
    KADOKA_REQUIRE(sequential_halving_phase_count(2) == 1);
    KADOKA_REQUIRE(sequential_halving_phase_count(3) == 2);
    KADOKA_REQUIRE(sequential_halving_phase_count(4) == 2);
    KADOKA_REQUIRE(sequential_halving_phase_count(5) == 3);
    KADOKA_REQUIRE(sequential_halving_phase_count(16) == 4);

    // 上限 64・段階 2・候補 4 なら 1 候補あたり 8 回。上限が足りない時は最低 1 回
    KADOKA_REQUIRE(sequential_halving_visits_per_candidate(64, 2, 4) == 8);
    KADOKA_REQUIRE(sequential_halving_visits_per_candidate(1, 2, 4) == 1);
    KADOKA_REQUIRE(sequential_halving_visits_per_candidate(std::nullopt, 2, 4) == 8);

    // 成績: 添字 0 は勝率 0、添字 1 と 3 は勝率 1、添字 2 は試行なし。上位 2（切り上げで 2 の半分）を残す
    std::vector<playout::PlayoutStats> stats(4);
    stats[0].playouts = 4; stats[0].losses = 4;
    stats[1].playouts = 4; stats[1].wins = 4;
    stats[3].playouts = 4; stats[3].wins = 4; stats[3].disc_diff_sum = 8;
    const std::vector<std::size_t> kept = halve_survivors(stats, {0, 1, 2, 3});
    KADOKA_REQUIRE((kept == std::vector<std::size_t>{1, 3}));
    // 奇数は切り上げ。残りが 3 なら 2 を残す
    const std::vector<std::size_t> kept_odd = halve_survivors(stats, {0, 1, 3});
    KADOKA_REQUIRE((kept_odd == std::vector<std::size_t>{1, 3}));
}

// Gumbel Top-k は固定 seed で決まり、k 個を昇順で返す。k が候補数以上なら全候補を返す
void test_gumbel_top_k_is_deterministic_subset() {
    using namespace kadoka::othello::gumbel_allocation;
    std::mt19937_64 first(77);
    std::mt19937_64 second(77);
    const std::vector<std::size_t> a = gumbel_top_k_indices(20, 5, first);
    const std::vector<std::size_t> b = gumbel_top_k_indices(20, 5, second);
    KADOKA_REQUIRE(a.size() == 5);
    KADOKA_REQUIRE(a == b);
    for (std::size_t i = 1; i < a.size(); ++i) {
        KADOKA_REQUIRE(a[i - 1] < a[i]);
        KADOKA_REQUIRE(a[i] < 20);
    }
    std::mt19937_64 rng(5);
    const std::vector<std::size_t> all = gumbel_top_k_indices(4, 16, rng);
    KADOKA_REQUIRE((all == std::vector<std::size_t>{0, 1, 2, 3}));
}

// Gumbel 配分の試行配分は 4 候補・上限 64 で 8 → 16 回の二段になり、上限ちょうどで止まる
void test_gumbel_playout_counts_follow_halving_schedule() {
    const Board board = make_initial_board(8);
    PureMonteCarloAI ai(make_gumbel_config(64, 9, 16));
    const PureMonteCarloSearchResult result = ai.search(make_view(board, Player::Black));
    KADOKA_REQUIRE(result.candidates.size() == 4);
    KADOKA_REQUIRE(result.gumbel_candidates == 4);
    KADOKA_REQUIRE(result.halving_rounds == 2);
    KADOKA_REQUIRE(result.total_playouts == 64);
    // 段階 0 で 8 回ずつ、段階 1 で残り 2 候補に 16 回ずつ。勝ち残った 1 候補は 24 回、途中で落ちた 1 候補も 24 回
    // 段階 0 で落ちた 2 候補は 8 回
    std::uint64_t sum = 0;
    int twenty_four = 0;
    int eight = 0;
    for (const PureMonteCarloCandidateStats& candidate : result.candidates) {
        sum += candidate.stats.playouts;
        if (candidate.stats.playouts == 24) ++twenty_four;
        if (candidate.stats.playouts == 8) ++eight;
    }
    KADOKA_REQUIRE(sum == 64);
    KADOKA_REQUIRE(twenty_four == 2);
    KADOKA_REQUIRE(eight == 2);
    // 決めた手は、最後まで残った候補（24 回）の中にある
    bool chosen_survived = false;
    for (const PureMonteCarloCandidateStats& candidate : result.candidates) {
        if (candidate.move == result.decision.move && candidate.stats.playouts == 24) chosen_survived = true;
    }
    KADOKA_REQUIRE(chosen_survived);
}

// Top-k に選ばれなかった候補は一度も playout されない（永久除外を明示する仕様）
void test_gumbel_top_k_excludes_unselected_candidates_permanently() {
    const Board board = make_initial_board(8);
    PureMonteCarloAI ai(make_gumbel_config(400, 3, 2));
    const PureMonteCarloSearchResult result = ai.search(make_view(board, Player::Black));
    KADOKA_REQUIRE(result.candidates.size() == 4);
    KADOKA_REQUIRE(result.gumbel_candidates == 2);
    int untouched = 0;
    for (const PureMonteCarloCandidateStats& candidate : result.candidates) {
        if (candidate.stats.playouts == 0) ++untouched;
    }
    KADOKA_REQUIRE(untouched == 2);
    KADOKA_REQUIRE(result.total_playouts == 400);
}

// 低予算（上限 1）は round-robin へ戻り、Gumbel の診断は 0 のまま
void test_gumbel_low_budget_falls_back_to_round_robin() {
    const Board board = make_initial_board(8);
    PureMonteCarloAI ai(make_gumbel_config(1, 3, 16));
    const PureMonteCarloSearchResult result = ai.search(make_view(board, Player::Black));
    KADOKA_REQUIRE(result.gumbel_candidates == 0);
    KADOKA_REQUIRE(result.halving_rounds == 0);
    KADOKA_REQUIRE(result.total_playouts == 1);
    KADOKA_REQUIRE(result.decision.move == result.candidates.front().move);
}

// 同じ seed と上限なら Gumbel 配分も同じ手・同じ成績になる
void test_gumbel_is_reproducible_with_seed() {
    const Board board = make_initial_board(8);
    PureMonteCarloAI first(make_gumbel_config(200, 2024, 16));
    PureMonteCarloAI second(make_gumbel_config(200, 2024, 16));
    const PureMonteCarloSearchResult a = first.search(make_view(board, Player::Black));
    const PureMonteCarloSearchResult b = second.search(make_view(board, Player::Black));
    KADOKA_REQUIRE(a.decision.move == b.decision.move);
    KADOKA_REQUIRE(a.total_playouts == b.total_playouts);
    for (std::size_t i = 0; i < a.candidates.size(); ++i) {
        KADOKA_REQUIRE(a.candidates[i].stats.playouts == b.candidates[i].stats.playouts);
        KADOKA_REQUIRE(a.candidates[i].stats.wins == b.candidates[i].stats.wins);
    }
}

// 既定の配分（round-robin）は従来どおりで、Gumbel の設定は既定では無効
void test_default_allocation_is_round_robin() {
    const PureMonteCarloConfig config;
    KADOKA_REQUIRE(config.allocation == PureMonteCarloAllocation::RoundRobin);
    const Board board = make_initial_board(8);
    PureMonteCarloAI ai(PureMonteCarloConfig{60000, 300, 11});
    const PureMonteCarloSearchResult result = ai.search(make_view(board, Player::Black));
    KADOKA_REQUIRE(result.gumbel_candidates == 0);
    KADOKA_REQUIRE(result.halving_rounds == 0);
}

// Gumbel の k が 2 未満は拒否する
void test_gumbel_invalid_top_k_is_rejected() {
    bool threw = false;
    try {
        PureMonteCarloAI ai(make_gumbel_config(100, 1, 1));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// 合成の局面で、同じ試行数なら round-robin と Gumbel 配分で選ぶ手が変わることを固定 seed で確かめる
void test_gumbel_changes_choice_at_same_budget() {
    // 8x8 の合成局面（黒番）。X は黒、O は白。12 個の合法手がある
    const char* rows[8] = {
        ".OX..O..",
        "..X..O..",
        "..XOXO..",
        "..XXOOOO",
        "...OXOXX",
        "..OOOO..",
        "...O..O.",
        "..O....O",
    };
    Board board(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            if (rows[row][col] == 'X') board.set(Position{row, col}, Cell::Black);
            if (rows[row][col] == 'O') board.set(Position{row, col}, Cell::White);
        }
    }
    // 同じ seed・同じ試行上限（256）で、round-robin は (0,0)、Gumbel 配分は別の手を選ぶ
    PureMonteCarloAI round_robin(PureMonteCarloConfig{60000, 256, 1});
    PureMonteCarloAI gumbel(make_gumbel_config(256, 1, 16));
    const PureMonteCarloSearchResult a = round_robin.search(make_view(board, Player::Black));
    const PureMonteCarloSearchResult b = gumbel.search(make_view(board, Player::Black));
    KADOKA_REQUIRE(a.candidates.size() == 12);
    KADOKA_REQUIRE(b.gumbel_candidates == 12);
    KADOKA_REQUIRE(b.total_playouts <= 256);
    KADOKA_REQUIRE(!(a.decision.move == b.decision.move));
}

// 設定から AI を作れるかを返す。invalid_argument で拒否された時だけ false（#89）
bool accepts(const PureMonteCarloConfig& config) {
    try {
        PureMonteCarloAI ai(config);
    } catch (const std::invalid_argument&) {
        return false;
    }
    return true;
}

// Selective 配分の設定（#89）。試行上限・初期 playout 数・下限・絞り込み方式を指定する
PureMonteCarloConfig make_selective_config(
    std::uint64_t max_simulations,
    std::uint64_t initial_visits,
    std::size_t min_survivors,
    selective_allocation::SurvivorPolicy policy,
    std::uint64_t seed) {
    PureMonteCarloConfig config{60000, max_simulations, seed};
    config.allocation = PureMonteCarloAllocation::SelectiveNarrowing;
    config.selective_initial_visits = initial_visits;
    config.selective_min_survivors = min_survivors;
    config.selective_policy = policy;
    return config;
}

// 成績を1つ作る補助（勝ち・負け・引き分けの数から playout 数を決める）
playout::PlayoutStats make_stats(std::uint64_t wins, std::uint64_t losses, std::uint64_t draws = 0) {
    playout::PlayoutStats stats;
    stats.wins = wins;
    stats.losses = losses;
    stats.draws = draws;
    stats.playouts = wins + losses + draws;
    return stats;
}

// 初期均等 sampling は、全合法手へ initial_visits 回ずつ正確に打つ（3 盤面サイズ）
void test_selective_initial_sampling_is_uniform_and_covers_all_moves() {
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        const Board board = make_initial_board(size);
        const std::size_t legal = rules::legal_moves(board, Player::Black).size();
        // 予算を「全候補 × initial_visits」にすると、絞り込みの段階に入る前に予算を使い切る
        PureMonteCarloAI ai(make_selective_config(
            legal * 3, 3, 2, selective_allocation::SurvivorPolicy::TopK, 21));
        const PureMonteCarloSearchResult result = ai.search(make_view(board, Player::Black));
        KADOKA_REQUIRE(result.candidates.size() == legal);
        KADOKA_REQUIRE(result.total_playouts == legal * 3);
        KADOKA_REQUIRE(result.selective_stages == 0);
        for (const PureMonteCarloCandidateStats& candidate : result.candidates) {
            KADOKA_REQUIRE(candidate.stats.playouts == 3);
        }
    }
}

// TopK の絞り込みは成績の上位の半分を残し、下限を割る時は絞らない（#89 survivor policy）
void test_selective_top_k_keeps_upper_half_and_respects_floor() {
    using selective_allocation::SurvivorPolicy;
    // 勝率は 0.2, 0.9, 0.5, 0.7。上位2つ（添字1と3）を残す
    const std::vector<playout::PlayoutStats> stats = {
        make_stats(2, 8), make_stats(9, 1), make_stats(5, 5), make_stats(7, 3)};
    const std::vector<std::size_t> kept = selective_allocation::narrow_survivors(
        stats, {0, 1, 2, 3}, SurvivorPolicy::TopK, 2, 1.96);
    KADOKA_REQUIRE((kept == std::vector<std::size_t>{1, 3}));
    // 4 候補で下限 3 の時は、半分（2）が下限を割るので絞らない
    const std::vector<std::size_t> unchanged = selective_allocation::narrow_survivors(
        stats, {0, 1, 2, 3}, SurvivorPolicy::TopK, 3, 1.96);
    KADOKA_REQUIRE((unchanged == std::vector<std::size_t>{0, 1, 2, 3}));
    // 残りが下限以下なら何もしない
    const std::vector<std::size_t> at_floor = selective_allocation::narrow_survivors(
        stats, {1, 3}, SurvivorPolicy::TopK, 2, 1.96);
    KADOKA_REQUIRE((at_floor == std::vector<std::size_t>{1, 3}));
}

// ConfidenceBound は、信頼区間の上限が最良の下限を下回る候補だけを捨てる（#89 survivor policy）
void test_selective_confidence_bound_drops_clearly_worse_candidates() {
    using selective_allocation::SurvivorPolicy;
    // 候補0 は 0.8 付近で確実、候補1 は試行が少なく不確か、候補2 は 0.01 付近で明らかに悪い
    const std::vector<playout::PlayoutStats> stats = {
        make_stats(800, 200), make_stats(1, 1), make_stats(10, 990)};
    const std::vector<std::size_t> kept = selective_allocation::narrow_survivors(
        stats, {0, 1, 2}, SurvivorPolicy::ConfidenceBound, 1, 1.96);
    KADOKA_REQUIRE((kept == std::vector<std::size_t>{0, 1}));
    // 残す数が下限を割るなら絞らない（候補0 だけになるため、下限 2 では元の集合のまま）
    const std::vector<std::size_t> unchanged = selective_allocation::narrow_survivors(
        stats, {0, 2}, SurvivorPolicy::ConfidenceBound, 2, 1.96);
    KADOKA_REQUIRE((unchanged == std::vector<std::size_t>{0, 2}));
}

// 信頼区間の境界は、試行 0 と係数 0 の場合に定義どおりになる
void test_selective_confidence_bounds_definitions() {
    const playout::PlayoutStats none;
    KADOKA_REQUIRE(selective_allocation::win_rate_lower_bound(none, 1.96) == 0.0);
    KADOKA_REQUIRE(selective_allocation::win_rate_upper_bound(none, 1.96) == 1.0);
    const playout::PlayoutStats sample = make_stats(3, 1);
    // z = 0 なら区間は勝率そのもの
    KADOKA_REQUIRE(selective_allocation::win_rate_lower_bound(sample, 0.0) == sample.win_rate());
    KADOKA_REQUIRE(selective_allocation::win_rate_upper_bound(sample, 0.0) == sample.win_rate());
    // 下限は 0 未満にならず、上限は 1 を超えない
    const playout::PlayoutStats strong = make_stats(1, 0);
    KADOKA_REQUIRE(selective_allocation::win_rate_upper_bound(strong, 5.0) <= 1.0);
    KADOKA_REQUIRE(selective_allocation::win_rate_lower_bound(make_stats(0, 1), 5.0) >= 0.0);
}

// 絞り込みが働く予算では、段階数と最後まで残った候補数が記録され、試行数の合計は上限と一致する
void test_selective_narrowing_is_recorded_and_budget_is_exact() {
    const Board board = make_initial_board(8);
    // 初期 4 候補、初期 4 回ずつ、段階は 4 回ずつ。TopK で 4 → 2 に絞り、下限 2 で止まる
    PureMonteCarloAI ai(make_selective_config(
        1000, 4, 2, selective_allocation::SurvivorPolicy::TopK, 33));
    const PureMonteCarloSearchResult result = ai.search(make_view(board, Player::Black));
    KADOKA_REQUIRE(result.candidates.size() == 4);
    KADOKA_REQUIRE(result.total_playouts == 1000);
    KADOKA_REQUIRE(result.selective_stages == 1);
    KADOKA_REQUIRE(result.selective_final_candidates == 2);
    KADOKA_REQUIRE(result.gumbel_candidates == 0);
    std::uint64_t sum = 0;
    int dropped_at_eight = 0;
    for (const PureMonteCarloCandidateStats& candidate : result.candidates) {
        sum += candidate.stats.playouts;
        // 段階1の前に落ちた候補は、初期 4 回と段階 4 回の計 8 回で止まる
        if (candidate.stats.playouts == 8) ++dropped_at_eight;
    }
    KADOKA_REQUIRE(sum == 1000);
    KADOKA_REQUIRE(dropped_at_eight == 2);
    bool chosen_survived = false;
    for (const PureMonteCarloCandidateStats& candidate : result.candidates) {
        if (candidate.move == result.decision.move && candidate.stats.playouts > 8) chosen_survived = true;
    }
    KADOKA_REQUIRE(chosen_survived);
}

// 同じ seed と予算なら、Selective 配分の結果も同じになる
void test_selective_is_reproducible_with_seed() {
    const Board board = make_initial_board(8);
    PureMonteCarloAI first(make_selective_config(
        600, 4, 2, selective_allocation::SurvivorPolicy::ConfidenceBound, 57));
    PureMonteCarloAI second(make_selective_config(
        600, 4, 2, selective_allocation::SurvivorPolicy::ConfidenceBound, 57));
    const PureMonteCarloSearchResult a = first.search(make_view(board, Player::Black));
    const PureMonteCarloSearchResult b = second.search(make_view(board, Player::Black));
    KADOKA_REQUIRE(a.decision.move == b.decision.move);
    KADOKA_REQUIRE(a.selective_stages == b.selective_stages);
    KADOKA_REQUIRE(a.candidates.size() == b.candidates.size());
    for (std::size_t index = 0; index < a.candidates.size(); ++index) {
        KADOKA_REQUIRE(a.candidates[index].stats.playouts == b.candidates[index].stats.playouts);
        KADOKA_REQUIRE(a.candidates[index].stats.wins == b.candidates[index].stats.wins);
    }
}

// 試行上限が候補数未満の時は round-robin へ戻し、全合法手の最低観測を保たない代わりに記録を残す
void test_selective_low_budget_falls_back_to_round_robin() {
    const Board board = make_initial_board(8);
    PureMonteCarloAI ai(make_selective_config(
        3, 4, 2, selective_allocation::SurvivorPolicy::TopK, 5));
    const PureMonteCarloSearchResult result = ai.search(make_view(board, Player::Black));
    KADOKA_REQUIRE(result.total_playouts == 3);
    KADOKA_REQUIRE(result.selective_stages == 0);
    KADOKA_REQUIRE(result.selective_final_candidates == 0);
    const AIInspection inspection = ai.inspect(make_view(board, Player::Black));
    bool saw_fallback = false;
    for (const AIDiagnostic& diagnostic : inspection.diagnostics) {
        if (diagnostic.key == "allocation" && diagnostic.value == "round_robin_fallback") saw_fallback = true;
    }
    KADOKA_REQUIRE(saw_fallback);
}

// 不正な Selective の設定は拒否する（既定の round-robin は初期 playout 数を見ない）
void test_selective_invalid_config_is_rejected() {
    using selective_allocation::SurvivorPolicy;
    KADOKA_REQUIRE(!accepts(make_selective_config(100, 0, 2, SurvivorPolicy::TopK, 1)));
    KADOKA_REQUIRE(!accepts(make_selective_config(100, 4, 0, SurvivorPolicy::TopK, 1)));
    PureMonteCarloConfig negative_z = make_selective_config(100, 4, 2, SurvivorPolicy::ConfidenceBound, 1);
    negative_z.selective_confidence_z = -1.0;
    KADOKA_REQUIRE(!accepts(negative_z));
    PureMonteCarloConfig nan_z = make_selective_config(100, 4, 2, SurvivorPolicy::ConfidenceBound, 1);
    nan_z.selective_confidence_z = std::nan("");
    KADOKA_REQUIRE(!accepts(nan_z));
    // 既定の round-robin では Selective の値を見ないので、初期 playout 数が 0 でも作れる
    PureMonteCarloConfig round_robin;
    round_robin.selective_initial_visits = 0;
    round_robin.max_simulations = 10;
    KADOKA_REQUIRE(accepts(round_robin));
}

// adaptive 配分は、残った候補へ探索の最低保証を与え、最良に近い候補へ追加分を与える（#90）
void test_adaptive_visits_keep_floor_and_extra_for_close_candidates() {
    // 候補0 は勝率 0.9 で最良に近い。候補1 は 0.01 で明らかに悪い
    const std::vector<playout::PlayoutStats> stats = {make_stats(90, 10), make_stats(1, 99)};
    selective_allocation::AdaptiveVisitParams params;
    params.exploration_floor = 1;
    params.close_extra = 2;
    params.max_share = 1.0;
    const std::vector<std::uint64_t> visits = selective_allocation::adaptive_stage_visits(stats, {0, 1}, params);
    KADOKA_REQUIRE((visits == std::vector<std::uint64_t>{3, 1}));
    // 探索の最低保証は、どの残存候補にも必ず残る
    for (const std::uint64_t value : visits) KADOKA_REQUIRE(value >= params.exploration_floor);
}

// adaptive 配分の guard は、1候補が段階の合計の max_share を超えて資源を奪うのを防ぐ（#90）
void test_adaptive_visits_guard_limits_single_candidate_share() {
    // 3 候補のうち候補0 だけが近い。追加 10 回を与えるが、合計の半分（切り上げ）で頭打ちになる
    const std::vector<playout::PlayoutStats> stats = {make_stats(50, 50), make_stats(0, 100), make_stats(0, 100)};
    selective_allocation::AdaptiveVisitParams params;
    params.exploration_floor = 1;
    params.close_extra = 10;
    params.max_share = 0.5;
    const std::vector<std::uint64_t> visits = selective_allocation::adaptive_stage_visits(stats, {0, 1, 2}, params);
    KADOKA_REQUIRE((visits == std::vector<std::uint64_t>{7, 1, 1}));
    for (const std::uint64_t value : visits) KADOKA_REQUIRE(value >= params.exploration_floor);
}

// adaptive 配分の探索は、試行数の合計を上限と一致させ、同じ seed なら同じ結果になる（#90）
void test_adaptive_selective_keeps_budget_and_is_reproducible() {
    const Board board = make_initial_board(8);
    auto make_adaptive = [](std::uint64_t seed) {
        PureMonteCarloConfig config = make_selective_config(
            1000, 4, 2, selective_allocation::SurvivorPolicy::TopK, seed);
        config.selective_adaptive = true;
        config.selective_exploration_floor = 2;
        config.selective_close_extra = 3;
        config.selective_max_share = 0.5;
        return config;
    };
    PureMonteCarloAI first(make_adaptive(71));
    PureMonteCarloAI second(make_adaptive(71));
    const PureMonteCarloSearchResult a = first.search(make_view(board, Player::Black));
    const PureMonteCarloSearchResult b = second.search(make_view(board, Player::Black));
    KADOKA_REQUIRE(a.total_playouts == 1000);
    std::uint64_t sum = 0;
    for (const PureMonteCarloCandidateStats& candidate : a.candidates) {
        sum += candidate.stats.playouts;
        // 初期均等 sampling で全候補は初期 playout 数（4）以上観測される
        KADOKA_REQUIRE(candidate.stats.playouts >= 4);
    }
    KADOKA_REQUIRE(sum == a.total_playouts);
    KADOKA_REQUIRE(a.selective_stages >= 1);
    KADOKA_REQUIRE(a.decision.move == b.decision.move);
    for (std::size_t index = 0; index < a.candidates.size(); ++index) {
        KADOKA_REQUIRE(a.candidates[index].stats.playouts == b.candidates[index].stats.playouts);
    }
}

// adaptive 配分の方針の不正値（floor 0、share の範囲外）は拒否する（#90）
void test_adaptive_invalid_policy_is_rejected() {
    using selective_allocation::SurvivorPolicy;
    PureMonteCarloConfig zero_floor = make_selective_config(100, 4, 2, SurvivorPolicy::TopK, 1);
    zero_floor.selective_adaptive = true;
    zero_floor.selective_exploration_floor = 0;
    KADOKA_REQUIRE(!accepts(zero_floor));
    PureMonteCarloConfig zero_share = make_selective_config(100, 4, 2, SurvivorPolicy::TopK, 1);
    zero_share.selective_adaptive = true;
    zero_share.selective_max_share = 0.0;
    KADOKA_REQUIRE(!accepts(zero_share));
    PureMonteCarloConfig large_share = make_selective_config(100, 4, 2, SurvivorPolicy::TopK, 1);
    large_share.selective_adaptive = true;
    large_share.selective_max_share = 1.5;
    KADOKA_REQUIRE(!accepts(large_share));
    // 既定（adaptive 無効）では方針の値を見ないので、floor 0 でも作れる
    PureMonteCarloConfig disabled = make_selective_config(100, 4, 2, SurvivorPolicy::TopK, 1);
    disabled.selective_exploration_floor = 0;
    KADOKA_REQUIRE(accepts(disabled));
}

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
        test_candidates_are_exactly_legal_moves_on_all_sizes();
        test_per_move_stats_reproduce_with_fixed_seed_on_all_sizes();
        test_profile_ids_are_strict();
        test_invalid_config_is_rejected();
        test_sequential_halving_schedule_is_exact();
        test_gumbel_top_k_is_deterministic_subset();
        test_gumbel_playout_counts_follow_halving_schedule();
        test_gumbel_top_k_excludes_unselected_candidates_permanently();
        test_gumbel_low_budget_falls_back_to_round_robin();
        test_gumbel_is_reproducible_with_seed();
        test_default_allocation_is_round_robin();
        test_gumbel_invalid_top_k_is_rejected();
        test_gumbel_changes_choice_at_same_budget();
        test_selective_initial_sampling_is_uniform_and_covers_all_moves();
        test_selective_top_k_keeps_upper_half_and_respects_floor();
        test_selective_confidence_bound_drops_clearly_worse_candidates();
        test_selective_confidence_bounds_definitions();
        test_selective_narrowing_is_recorded_and_budget_is_exact();
        test_selective_is_reproducible_with_seed();
        test_selective_low_budget_falls_back_to_round_robin();
        test_selective_invalid_config_is_rejected();
        test_adaptive_visits_keep_floor_and_extra_for_close_candidates();
        test_adaptive_visits_guard_limits_single_candidate_share();
        test_adaptive_selective_keeps_budget_and_is_reproducible();
        test_adaptive_invalid_policy_is_rejected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "pure monte carlo tests passed\n";
    return 0;
}
