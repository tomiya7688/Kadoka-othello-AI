#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/rules.hpp"
#include "misere/features.hpp"
#include "misere/learner.hpp"
#include "misere/runtime.hpp"
#include "misere/search.hpp"
#include "misere/selfplay.hpp"
#include "misere/strength.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::misere;

namespace {

// 先頭 filled 個のマスを黒、残りを空にした盤面を作る（段階判定用）
Board board_with_filled_prefix(std::size_t size, std::size_t filled) {
    Board board(size);
    for (std::size_t r = 0; r < size; ++r) {
        for (std::size_t c = 0; c < size; ++c) {
            board.set(Position{r, c}, r * size + c < filled ? Cell::Black : Cell::Empty);
        }
    }
    return board;
}

// 自己対戦の記録の局面から盤面を復元する
Board board_from_sample(std::size_t size, const std::vector<Cell>& cells) {
    Board board(size);
    for (std::size_t r = 0; r < size; ++r) {
        for (std::size_t c = 0; c < size; ++c) {
            board.set(Position{r, c}, cells[r * size + c]);
        }
    }
    return board;
}

// 盤面を全マス空にして、指定したマスだけ置く
Board board_with_cells(std::size_t size, const std::vector<std::pair<Position, Cell>>& stones) {
    Board board(size);
    for (std::size_t r = 0; r < size; ++r) {
        for (std::size_t c = 0; c < size; ++c) board.set(Position{r, c}, Cell::Empty);
    }
    for (const auto& [position, cell] : stones) board.set(position, cell);
    return board;
}

// 手作り基準の値（テスト用の葉評価）
double handcrafted_leaf(const Board& board, Player side) {
    return evaluate_linear(baseline_weights(), board, side) / kHandcraftedScale;
}

// 素朴な minimax（alpha-beta なし）。探索の正しさを比べるための参照実装
double naive_minimax(const Board& board, Player side, int depth, int ply) {
    if (is_terminal(board)) return terminal_score(board, side, ply);
    if (depth <= 0) return handcrafted_leaf(board, side);
    const auto moves = rules::legal_moves(board, side);
    if (moves.empty()) return -naive_minimax(board, opponent(side), depth, ply + 1);
    double best = -std::numeric_limits<double>::infinity();
    for (const Position move : moves) {
        Board child = board;
        rules::apply_move(child, move, side);
        const double value = -naive_minimax(child, opponent(side), depth - 1, ply + 1);
        if (value > best) best = value;
    }
    return best;
}

// #319: 段階の判定（空きマスの割合で序盤・中盤・終盤）
void test_phase_index_thresholds() {
    KADOKA_REQUIRE(phase_index(board_with_filled_prefix(8, 4)) == 0);   // 空き 60
    KADOKA_REQUIRE(phase_index(board_with_filled_prefix(8, 44)) == 1);  // 空き 20（四分の一以上）
    KADOKA_REQUIRE(phase_index(board_with_filled_prefix(8, 49)) == 2);  // 空き 15
}

// #319: 評価は手番に依らず反対称（自分視点と相手視点で符号が逆）
void test_evaluation_is_antisymmetric() {
    const PhaseWeights weights = baseline_weights();
    const auto records = generate_misere_games(SelfPlayConfig{8, 3, 5, SelfPlayPolicy::Random, SelfPlayPolicy::Random});
    for (const auto& record : records) {
        for (const auto& position : record.positions) {
            const Board board = board_from_sample(8, position.cells);
            const double black = evaluate_linear(weights, board, Player::Black);
            const double white = evaluate_linear(weights, board, Player::White);
            KADOKA_REQUIRE(std::fabs(black + white) < 1e-9);
        }
    }
}

// #319: 寄与の合計は評価値と一致する（診断用の内訳が正しい）
void test_contributions_sum_to_value() {
    const Board board = board_with_filled_prefix(8, 30);
    const PhaseWeights weights = baseline_weights();
    const auto parts = feature_contributions(weights, board, Player::Black);
    double total = 0.0;
    for (const double part : parts) total += part;
    KADOKA_REQUIRE(std::fabs(total - evaluate_linear(weights, board, Player::Black)) < 1e-9);
}

// #319: 角を持つ側が特徴量の角差で有利になる（負けオセロでも角は価値が高い）
void test_corner_feature_counts_own_corner() {
    const Board board = board_with_cells(8, {{Position{0, 0}, Cell::Black}, {Position{4, 4}, Cell::White}});
    const FeatureVector fv = extract_features(board, Player::Black);
    KADOKA_REQUIRE(fv.values[3] == 1.0);
    KADOKA_REQUIRE(extract_features(board, Player::White).values[3] == -1.0);
}

// #319: 石数の少ない方が有利になる（終盤の石数差の重みは負）
void test_fewer_own_discs_is_better_late() {
    // 石数差の特徴量は、自分の石が少ない方が小さくなる（終盤の重みは負なので評価は上がる）
    const Board few = board_with_cells(8, {
        {Position{0, 0}, Cell::Black},
        {Position{1, 1}, Cell::White}, {Position{1, 2}, Cell::White}, {Position{2, 2}, Cell::White},
    });
    const Board many = board_with_cells(8, {
        {Position{0, 0}, Cell::Black}, {Position{0, 1}, Cell::Black}, {Position{1, 0}, Cell::Black},
        {Position{1, 1}, Cell::White},
    });
    const FeatureVector fa = extract_features(few, Player::Black);
    const FeatureVector fb = extract_features(many, Player::Black);
    // 石数差（黒 − 白）は few の方が小さい（黒が少ない）。終盤の石数の重みは負なので寄与は few の方が大きい
    KADOKA_REQUIRE(fa.values[0] < fb.values[0]);
    KADOKA_REQUIRE(baseline_weights()[2][0] < 0.0);
    const auto contrib_few = feature_contributions(baseline_weights(), few, Player::Black);
    const auto contrib_many = feature_contributions(baseline_weights(), many, Player::Black);
    KADOKA_REQUIRE(contrib_few[0] > contrib_many[0]);
}

// #320: 同じ seed なら同じ対局になり、違う seed では別の対局になる
void test_selfplay_is_reproducible() {
    const MisereGameRecord first = play_misere_game(8, 42, SelfPlayPolicy::Random, SelfPlayPolicy::Random);
    const MisereGameRecord again = play_misere_game(8, 42, SelfPlayPolicy::Random, SelfPlayPolicy::Random);
    KADOKA_REQUIRE(first.positions.size() == again.positions.size());
    for (std::size_t i = 0; i < first.positions.size(); ++i) {
        KADOKA_REQUIRE(first.positions[i].cells == again.positions[i].cells);
        KADOKA_REQUIRE(first.positions[i].action == again.positions[i].action);
    }
    KADOKA_REQUIRE(first.result.winner == again.result.winner);

    bool any_difference = false;
    for (std::uint64_t seed = 100; seed < 105 && !any_difference; ++seed) {
        const MisereGameRecord other = play_misere_game(8, seed, SelfPlayPolicy::Random, SelfPlayPolicy::Random);
        any_difference = other.positions.size() != first.positions.size() ||
                         other.result.black_discs != first.result.black_discs;
    }
    KADOKA_REQUIRE(any_difference);
}

// #320: 終局の勝者は負けオセロの規則（石数の少ない側）で決まり、provenance が残る
void test_selfplay_uses_misere_rules_and_provenance() {
    const auto records = generate_misere_games(SelfPlayConfig{6, 6, 9, SelfPlayPolicy::BaselineGreedy, SelfPlayPolicy::Random});
    for (std::size_t i = 0; i < records.size(); ++i) {
        const auto& record = records[i];
        KADOKA_REQUIRE(record.result.winner ==
            decide_winner(record.result.black_discs, record.result.white_discs, GameVariant::Misere));
        KADOKA_REQUIRE(record.provenance.game_index == i);
        KADOKA_REQUIRE(record.provenance.seed == 9 + i);
        KADOKA_REQUIRE(record.provenance.board_size == 6);
        KADOKA_REQUIRE(record.provenance.rules_version == 1);
    }
}

// #320: パスは強制パスとして記録され、行動が無い。通常の局面は手を持つ
void test_pass_semantics_are_recorded() {
    bool seen_pass = false;
    for (std::uint64_t seed = 1; seed <= 300 && !seen_pass; ++seed) {
        const MisereGameRecord record = play_misere_game(8, seed, SelfPlayPolicy::Random, SelfPlayPolicy::Random);
        std::size_t forced = 0;
        for (const auto& position : record.positions) {
            if (position.pass_forced) {
                KADOKA_REQUIRE(!position.action.has_value());
                ++forced;
            } else {
                KADOKA_REQUIRE(position.action.has_value());
            }
        }
        KADOKA_REQUIRE(forced == record.pass_count);
        seen_pass = record.pass_count > 0;
    }
    KADOKA_REQUIRE(seen_pass);
}

// #320: 学習サンプルの目的値（WDL・石数差）は手番側視点で作られる
void test_training_sample_targets() {
    const MisereGameRecord record = play_misere_game(8, 77, SelfPlayPolicy::Random, SelfPlayPolicy::Random);
    const auto samples = build_training_samples(record);
    KADOKA_REQUIRE(samples.size() == record.positions.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const bool black = samples[i].side_to_move == Player::Black;
        const double own = static_cast<double>(black ? record.result.black_discs : record.result.white_discs);
        const double other = static_cast<double>(black ? record.result.white_discs : record.result.black_discs);
        KADOKA_REQUIRE(std::fabs(samples[i].disc_diff_target - (other - own) / 64.0) < 1e-12);

        int expected = 0;
        if (record.result.winner != Winner::Draw) {
            expected = (record.result.winner == (black ? Winner::Black : Winner::White)) ? 1 : -1;
        }
        KADOKA_REQUIRE(samples[i].wdl == expected);
    }
}

// #321: 保留対局は学習対象から外れ、checkpoint の消費数だけ増える
void test_holdout_split() {
    KADOKA_REQUIRE(is_holdout_game(Provenance{0, SelfPlayPolicy::Random, 8, 1, 4}));
    KADOKA_REQUIRE(!is_holdout_game(Provenance{0, SelfPlayPolicy::Random, 8, 1, 0}));
    KADOKA_REQUIRE(is_holdout_game(Provenance{0, SelfPlayPolicy::Random, 8, 1, 9}));

    const auto games = generate_misere_games(SelfPlayConfig{8, 5, 3, SelfPlayPolicy::Random, SelfPlayPolicy::Random});
    const TrainingCheckpoint after = accumulate_training_games(TrainingCheckpoint{}, games);
    KADOKA_REQUIRE(after.games_consumed == 5);
    // 保留の 4 局目（index 4）は統計量に入らない
    std::size_t counted = 0;
    for (const auto n : after.stats.count) counted += n;
    std::size_t expected = 0;
    for (std::size_t i = 0; i < 4; ++i) expected += build_training_samples(games[i]).size();
    KADOKA_REQUIRE(counted == expected);
}

// #321: checkpoint は途中で保存・復元しても、一括学習と同じ統計量になる（再開の再現性）
void test_checkpoint_resume_is_exact() {
    const auto games = generate_misere_games(SelfPlayConfig{8, 12, 21, SelfPlayPolicy::Random, SelfPlayPolicy::Random});
    const std::vector<MisereGameRecord> first_half(games.begin(), games.begin() + 6);
    const std::vector<MisereGameRecord> second_half(games.begin() + 6, games.end());

    const std::string all_at_once = checkpoint_to_json(accumulate_training_games(TrainingCheckpoint{}, games));

    const std::string saved = checkpoint_to_json(accumulate_training_games(TrainingCheckpoint{}, first_half));
    const TrainingCheckpoint restored = checkpoint_from_json(saved);
    const std::string resumed = checkpoint_to_json(accumulate_training_games(restored, second_half));

    KADOKA_REQUIRE(all_at_once == resumed);
    KADOKA_REQUIRE(checkpoint_from_json(all_at_once).games_consumed == 12);
}

// #321: 不正な checkpoint（形式違い・寸法違い）は拒否する
void test_checkpoint_rejects_bad_input() {
    bool rejected = false;
    try {
        (void)checkpoint_from_json("{\"format\":\"other\"}");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// #321: 学習・モデル保存・復元の往復で、評価値が変わらない（決定的な再学習）
void test_ridge_training_and_model_roundtrip() {
    const auto games = generate_misere_games(SelfPlayConfig{8, 10, 31, SelfPlayPolicy::BaselineGreedy, SelfPlayPolicy::Random});
    const TrainingCheckpoint checkpoint = accumulate_training_games(TrainingCheckpoint{}, games);
    const LearnedEvaluator evaluator = solve_ridge(checkpoint);
    const LearnedEvaluator restored = evaluator_from_json(evaluator_to_json(evaluator));

    const Board board = board_with_filled_prefix(8, 30);
    KADOKA_REQUIRE(std::fabs(evaluator.evaluate(board, Player::Black) -
                             restored.evaluate(board, Player::Black)) < 1e-12);
    KADOKA_REQUIRE(restored.model_version == evaluator.model_version);

    // 同じ統計量から解けば同じ重みになる（決定的）
    const LearnedEvaluator again = solve_ridge(checkpoint);
    KADOKA_REQUIRE(evaluator_to_json(again) == evaluator_to_json(evaluator));
}

// #321: 保留対局で予測精度を測り、基準との比較成果物を作る
void test_holdout_metrics_and_report() {
    const auto games = generate_misere_games(SelfPlayConfig{8, 10, 41, SelfPlayPolicy::Random, SelfPlayPolicy::Random});
    const LearnedEvaluator evaluator = solve_ridge(accumulate_training_games(TrainingCheckpoint{}, games));

    std::vector<TrainingSample> holdout;
    for (const auto& game : games) {
        if (!is_holdout_game(game.provenance)) continue;
        const auto samples = build_training_samples(game);
        holdout.insert(holdout.end(), samples.begin(), samples.end());
    }
    KADOKA_REQUIRE(!holdout.empty());

    const HoldoutMetrics learned = evaluate_holdout(evaluator, holdout);
    const HoldoutMetrics baseline = evaluate_baseline_holdout(holdout);
    KADOKA_REQUIRE(learned.samples == holdout.size());
    KADOKA_REQUIRE(learned.wdl_mse >= 0.0 && learned.disc_mse >= 0.0);
    KADOKA_REQUIRE(baseline.wdl_sign_accuracy >= 0.0 && baseline.wdl_sign_accuracy <= 1.0);

    const std::string report = comparison_report_json(baseline, learned);
    KADOKA_REQUIRE(report.find("kadoka.misere.comparison.v1") != std::string::npos);
}

// #322: 1 手は必ず合法手で、同じ入力・同じ seed なら同じ手になる（決定的）
void test_runtime_legal_and_deterministic() {
    const MisereRuntime runtime(RuntimeConfig{SearchOptions{1, 0, std::chrono::milliseconds(0)}, 0.5, 7});
    const auto records = generate_misere_games(SelfPlayConfig{8, 2, 51, SelfPlayPolicy::Random, SelfPlayPolicy::Random});
    for (const auto& record : records) {
        for (const auto& position : record.positions) {
            if (position.pass_forced) continue;
            const Board board = board_from_sample(8, position.cells);
            const auto legal = rules::legal_moves(board, position.side_to_move);
            const RuntimeDecision first = runtime.choose_move(board, position.side_to_move);
            const RuntimeDecision second = runtime.choose_move(board, position.side_to_move);
            KADOKA_REQUIRE(first.move.has_value());
            KADOKA_REQUIRE(first.move == second.move);
            bool is_legal = false;
            for (const Position p : legal) is_legal = is_legal || p == *first.move;
            KADOKA_REQUIRE(is_legal);
        }
    }
}

// #322: 学習済み値が無い時は手作り基準だけで動き、理由を診断に残す
void test_runtime_missing_model_fallback() {
    const MisereRuntime runtime;
    const RuntimeDecision decision = runtime.choose_move(Board(8), Player::Black);
    KADOKA_REQUIRE(!decision.diagnostics.learned_used);
    KADOKA_REQUIRE(decision.diagnostics.fallback_reason == "model_missing");
    KADOKA_REQUIRE(decision.move.has_value());
}

// #322: 学習済み値があれば使われ、モデルの版が診断に残る
void test_runtime_with_model_reports_version() {
    const auto games = generate_misere_games(SelfPlayConfig{8, 4, 61, SelfPlayPolicy::Random, SelfPlayPolicy::Random});
    const LearnedEvaluator model = solve_ridge(accumulate_training_games(TrainingCheckpoint{}, games));
    const MisereRuntime runtime(RuntimeConfig{}, model);
    const RuntimeDecision decision = runtime.choose_move(Board(8), Player::Black);
    KADOKA_REQUIRE(decision.diagnostics.learned_used);
    KADOKA_REQUIRE(decision.diagnostics.fallback_reason.empty());
    KADOKA_REQUIRE(decision.diagnostics.model_version == model.model_version);
}

// #322: 不正・欠損のモデルは理由付きで拒否し、手作り基準に戻す
void test_model_load_fallback_reasons() {
    std::string reason;
    KADOKA_REQUIRE(!load_model_or_fallback("", reason).has_value());
    KADOKA_REQUIRE(reason == "model_missing");
    KADOKA_REQUIRE(!load_model_or_fallback("{not json", reason).has_value());
    KADOKA_REQUIRE(reason == "model_invalid");
}

// #322: 同点の手は seed で決まり、診断の同点数が残る
void test_runtime_tie_diagnostics() {
    const MisereRuntime runtime(RuntimeConfig{SearchOptions{0, 0, std::chrono::milliseconds(0)}, 0.5, 3});
    const RuntimeDecision decision = runtime.choose_move(Board(8), Player::Black);
    KADOKA_REQUIRE(!decision.diagnostics.candidates.empty());
    KADOKA_REQUIRE(decision.diagnostics.tie_count >= 1);
}

// #322: 盤面の一手だけが合法な時、その手を返す
void test_single_legal_move_is_returned() {
    // 黒 (1,0)、白 (1,1) だけの盤面。黒の合法手は (1,2) のみ
    const Board board = board_with_cells(8, {
        {Position{1, 0}, Cell::Black},
        {Position{1, 1}, Cell::White},
    });
    const auto legal = rules::legal_moves(board, Player::Black);
    KADOKA_REQUIRE(legal.size() == 1);
    const MisereRuntime runtime;
    const RuntimeDecision decision = runtime.choose_move(board, Player::Black);
    KADOKA_REQUIRE(decision.move == legal.front());
}

// #323: 終局の採点は負けオセロの規則どおり（石が少ない側の勝ち、同数は引き分け）
void test_terminal_score_correctness() {
    // 黒 40、白 24 で盤が埋まる。ミゼールでは白（少ない側）が勝つ
    Board board(8);
    for (std::size_t r = 0; r < 8; ++r) {
        for (std::size_t c = 0; c < 8; ++c) {
            board.set(Position{r, c}, r < 5 ? Cell::Black : Cell::White);
        }
    }
    KADOKA_REQUIRE(is_terminal(board));
    KADOKA_REQUIRE(terminal_score(board, Player::White, 0) > 0.0);
    KADOKA_REQUIRE(terminal_score(board, Player::Black, 0) < 0.0);
    KADOKA_REQUIRE(terminal_score(board, Player::White, 0) == kTerminalWin);
    // 早い決着を優先する（同じ勝ちでも手数が少ない方が大きい）
    KADOKA_REQUIRE(terminal_score(board, Player::White, 2) < terminal_score(board, Player::White, 0));

    Board draw(8);
    for (std::size_t r = 0; r < 8; ++r) {
        for (std::size_t c = 0; c < 8; ++c) {
            draw.set(Position{r, c}, (r + c) % 2 == 0 ? Cell::Black : Cell::White);
        }
    }
    KADOKA_REQUIRE(is_terminal(draw));
    KADOKA_REQUIRE(terminal_score(draw, Player::Black, 0) == 0.0);
    KADOKA_REQUIRE(!is_terminal(Board(8)));
}

// #323: 深さ 0（葉評価のみ）と深さ 2 の探索は、どちらも合法手を返す。根の手数は合法手と一致する
void test_search_depth_variants() {
    const Board board(8);
    const auto legal = rules::legal_moves(board, Player::Black);
    const SearchResult shallow = search_best_move(board, Player::Black, SearchOptions{0, 0, std::chrono::milliseconds(0)}, handcrafted_leaf);
    const SearchResult deeper = search_best_move(board, Player::Black, SearchOptions{2, 0, std::chrono::milliseconds(0)}, handcrafted_leaf);
    KADOKA_REQUIRE(shallow.root_scores.size() == legal.size());
    KADOKA_REQUIRE(deeper.root_scores.size() == legal.size());
    KADOKA_REQUIRE(shallow.best_move.has_value() && deeper.best_move.has_value());
    KADOKA_REQUIRE(!shallow.timed_out && !deeper.timed_out);
}

// #323: alpha-beta の結果は、素朴な minimax と各手の点数が一致する（枝刈りが正しい）
void test_alpha_beta_matches_naive_minimax() {
    // 4 マス四方の盤面に少し石を置き、探索の結果を参照実装と比べる
    Board board(4);
    board.set(Position{1, 1}, Cell::White);
    board.set(Position{1, 2}, Cell::Black);
    board.set(Position{2, 1}, Cell::Black);
    const auto legal = rules::legal_moves(board, Player::White);
    KADOKA_REQUIRE(!legal.empty());

    const SearchResult result = search_best_move(board, Player::White, SearchOptions{3, 0, std::chrono::milliseconds(0)}, handcrafted_leaf);
    KADOKA_REQUIRE(result.root_scores.size() == legal.size());
    for (const auto& [move, value] : result.root_scores) {
        Board child = board;
        rules::apply_move(child, move, Player::White);
        const double expected = -naive_minimax(child, Player::Black, 2, 1);
        KADOKA_REQUIRE(std::fabs(value - expected) < 1e-9);
    }
}

// #323: 節点予算に達しても打ち切りを報告し、合法手を返す（遅延の上限）
void test_node_budget_bounds_search() {
    const Board board(8);
    const SearchResult result = search_best_move(board, Player::Black, SearchOptions{4, 5, std::chrono::milliseconds(0)}, handcrafted_leaf);
    KADOKA_REQUIRE(result.timed_out);
    KADOKA_REQUIRE(result.best_move.has_value());
    const auto legal = rules::legal_moves(board, Player::Black);
    bool is_legal = false;
    for (const Position p : legal) is_legal = is_legal || p == *result.best_move;
    KADOKA_REQUIRE(is_legal);
}

// #454: 停止理由を共有の CompletionStatus で報告する。上限なしの探索は Complete
void test_completion_status_reports_stop_reason() {
    const Board board(8);
    const SearchResult limited = search_best_move(board, Player::Black, SearchOptions{4, 5, std::chrono::milliseconds(0)}, handcrafted_leaf);
    KADOKA_REQUIRE(limited.status == CompletionStatus::NodeLimit);
    KADOKA_REQUIRE(limited.timed_out);

    const SearchResult unbounded = search_best_move(board, Player::Black, SearchOptions{2, 0, std::chrono::milliseconds(0)}, handcrafted_leaf);
    KADOKA_REQUIRE(unbounded.status == CompletionStatus::Complete);
    KADOKA_REQUIRE(!unbounded.timed_out);
}

// 期限に到達した探索は Deadline で止まり、Complete として扱わない（SearchDeadline::is_expired を使う）
// 1ms では深さ 8 の探索は完了しない想定で、256 ノードごとの判定で期限切れになる
void test_deadline_reached_search_reports_deadline() {
    const Board board(8);
    const SearchResult timed = search_best_move(board, Player::Black, SearchOptions{8, 0, std::chrono::milliseconds(1)}, handcrafted_leaf);
    KADOKA_REQUIRE(timed.status == CompletionStatus::Deadline);
    KADOKA_REQUIRE(timed.timed_out);
    KADOKA_REQUIRE(timed.best_move.has_value());
}

// #325: 基準方策の石数基準は、自分の石を大きく増やす手を避ける
void test_disc_only_baseline_avoids_large_flip() {
    // 黒 (3,0) と白 (3,1..4) の列で (3,5) に打つと 4 枚返る。黒 (5,5) と白 (6,6) で (7,7) に打つと 1 枚返る
    const Board board = board_with_cells(8, {
        {Position{3, 0}, Cell::Black},
        {Position{3, 1}, Cell::White}, {Position{3, 2}, Cell::White},
        {Position{3, 3}, Cell::White}, {Position{3, 4}, Cell::White},
        {Position{5, 5}, Cell::Black},
        {Position{6, 6}, Cell::White},
    });
    DeterministicRng rng(1);
    const auto move = make_disc_only_picker()(board, Player::Black, rng);
    KADOKA_REQUIRE(move.has_value());
    KADOKA_REQUIRE(*move == (Position{7, 7}));
}

// #325: 色の入れ替えで同じ組数を対戦し、成績の合計が対局数と一致する
void test_gate_match_color_swap_counts() {
    const MatchResult result = play_gate_match(make_random_picker(), make_random_picker(), MatchConfig{8, 10, 1});
    KADOKA_REQUIRE(result.games == 10);
    KADOKA_REQUIRE(result.a_wins + result.draws + result.a_losses == 10);
    KADOKA_REQUIRE(result.wilson_lower >= 0.0 && result.wilson_lower <= result.score_rate + 1e-12);
}

// #325: 強さゲートは十分な局数と 95% 下限（0.5 超）の両方を要求する
void test_strength_gate_requirements() {
    MatchResult strong;
    strong.games = kMinGatedGames;
    strong.wilson_lower = 0.6;
    KADOKA_REQUIRE(passes_strength_gate(strong, kMinGatedGames));

    MatchResult few = strong;
    few.games = 100;
    KADOKA_REQUIRE(!passes_strength_gate(few, kMinGatedGames));

    MatchResult weak = strong;
    weak.wilson_lower = 0.4;
    KADOKA_REQUIRE(!passes_strength_gate(weak, kMinGatedGames));
}

// #325: 手作り基準の Runtime は Random に対して、組の入れ替えを含めて対戦できる
void test_runtime_picker_plays_full_match() {
    const MisereRuntime runtime(RuntimeConfig{SearchOptions{1, 0, std::chrono::milliseconds(0)}, 0.5, 1});
    const MatchResult result = play_gate_match(make_runtime_picker(runtime), make_random_picker(), MatchConfig{8, 6, 5});
    KADOKA_REQUIRE(result.games == 6);
}

}  // namespace

int main() {
    try {
        test_phase_index_thresholds();
        test_evaluation_is_antisymmetric();
        test_contributions_sum_to_value();
        test_corner_feature_counts_own_corner();
        test_fewer_own_discs_is_better_late();
        test_selfplay_is_reproducible();
        test_selfplay_uses_misere_rules_and_provenance();
        test_pass_semantics_are_recorded();
        test_training_sample_targets();
        test_holdout_split();
        test_checkpoint_resume_is_exact();
        test_checkpoint_rejects_bad_input();
        test_ridge_training_and_model_roundtrip();
        test_holdout_metrics_and_report();
        test_runtime_legal_and_deterministic();
        test_runtime_missing_model_fallback();
        test_runtime_with_model_reports_version();
        test_model_load_fallback_reasons();
        test_runtime_tie_diagnostics();
        test_single_legal_move_is_returned();
        test_terminal_score_correctness();
        test_search_depth_variants();
        test_alpha_beta_matches_naive_minimax();
        test_node_budget_bounds_search();
        test_completion_status_reports_stop_reason();
        test_deadline_reached_search_reports_deadline();
        test_disc_only_baseline_avoids_large_flip();
        test_gate_match_color_swap_counts();
        test_strength_gate_requirements();
        test_runtime_picker_plays_full_match();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "misere ai tests: OK\n";
    return 0;
}
