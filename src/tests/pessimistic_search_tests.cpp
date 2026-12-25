#include "kadoka_othello/pessimistic_search.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/game.hpp"

using namespace kadoka::othello;

namespace {

using Clock = SearchDeadline::Clock;

// 引数の関数が invalid_argument を投げるかを確かめる
template <typename Fn> bool throws_invalid_argument(Fn&& fn) {
    try {
        static_cast<void>(fn());
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// 文字列が含まれるかを判定する
bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

// 根の側から見た評価。石数の差に隅の差を大きな重みで加える（隅を取る手が悪い応手で奪われる題材）
double corner_value(const Board& board, Player root) {
    const Cell mine = root == Player::Black ? Cell::Black : Cell::White;
    const Cell theirs = root == Player::Black ? Cell::White : Cell::Black;
    const double discs = static_cast<double>(board.count(mine)) - static_cast<double>(board.count(theirs));
    const std::size_t n = board.size();
    const Position corners[] = {{0, 0}, {0, n - 1}, {n - 1, 0}, {n - 1, n - 1}};
    int corner_balance = 0;
    for (const Position corner : corners) {
        const Cell cell = board.at(corner);
        if (cell == mine) {
            ++corner_balance;
        } else if (cell == theirs) {
            --corner_balance;
        }
    }
    return discs + 30.0 * static_cast<double>(corner_balance);
}

// 決定的な擬似乱数（線形合同法）。局面の生成に使う
std::uint64_t next_random(std::uint64_t& state) {
    state = state * 6364136223846793005ULL + 1442695040888963407ULL;
    return state >> 33;
}

// 指定の手数まで決定的に進めた局面と、次に指す側を返す。終局なら nullopt
struct Snapshot {
    Board board;
    Player to_move;
};
std::optional<Snapshot> reached_position(std::uint64_t seed, std::size_t plies) {
    Game game(8);
    std::uint64_t state = seed;
    for (std::size_t i = 0; i < plies; ++i) {
        const std::vector<Position> moves = game.legal_moves();
        if (moves.empty() || game.status() == GameStatus::Finished) {
            return std::nullopt;
        }
        game.play(moves[next_random(state) % moves.size()]);
    }
    if (game.status() == GameStatus::Finished) {
        return std::nullopt;
    }
    return Snapshot{game.board(), game.current_player()};
}

// 探索の結果から、指定の手の候補スコアを取り出す
const PessimisticCandidateScore& candidate_of(const PessimisticSearchResult& result, Position move) {
    for (const PessimisticCandidateScore& candidate : result.candidates) {
        if (candidate.move == move) {
            return candidate;
        }
    }
    throw std::logic_error("move is not a root candidate");
}

// 通常評価の選択（1手評価の最大）と worst-case の選択が異なり、worst-case の方が最悪値で良い局面を探す
struct CatastropheFixture {
    Board board;
    Player to_move;
    Position normal_move;
    Position worst_case_move;
    double normal_worst_score;
    double worst_case_worst_score;
};
std::optional<CatastropheFixture> find_catastrophe_fixture() {
    PessimisticOptions normal;
    normal.scoring = PessimisticScoring::kNormalValue;
    PessimisticOptions worst;
    worst.scoring = PessimisticScoring::kWorstCase;
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        for (std::size_t plies = 0; plies <= 40; plies += 2) {
            const std::optional<Snapshot> position = reached_position(seed, plies);
            if (!position.has_value()) {
                break;
            }
            const PessimisticSearchResult by_normal = select_pessimistic_move(
                position->board, position->to_move, corner_value, normal, SearchBudget{}, SearchDeadline{});
            const PessimisticSearchResult by_worst = select_pessimistic_move(
                position->board, position->to_move, corner_value, worst, SearchBudget{}, SearchDeadline{});
            if (!by_normal.chosen_index.has_value() || !by_worst.chosen_index.has_value()) {
                continue;
            }
            const Position normal_move = by_normal.candidates[*by_normal.chosen_index].move;
            const Position worst_move = by_worst.candidates[*by_worst.chosen_index].move;
            if (normal_move == worst_move) {
                continue;
            }
            const double normal_score = *candidate_of(by_worst, normal_move).score;
            const double worst_score = *candidate_of(by_worst, worst_move).score;
            if (worst_score > normal_score) {
                return CatastropheFixture{position->board, position->to_move, normal_move, worst_move, normal_score,
                                          worst_score};
            }
        }
    }
    return std::nullopt;
}

// 通常方式と worst-case 方式の違いを固定局面で確かめる（破局の fixture で改善すること）
void test_worst_case_policy_improves_catastrophe_fixture() {
    const std::optional<CatastropheFixture> fixture = find_catastrophe_fixture();
    KADOKA_REQUIRE(fixture.has_value());
    KADOKA_REQUIRE(fixture->worst_case_worst_score > fixture->normal_worst_score);
}

// 方式を差し替えると、同じ入力でも選ぶ手が変わる（policy の差し替え）
void test_policy_swap_changes_choice() {
    const std::optional<CatastropheFixture> fixture = find_catastrophe_fixture();
    KADOKA_REQUIRE(fixture.has_value());

    PessimisticOptions normal;
    normal.scoring = PessimisticScoring::kNormalValue;
    const PessimisticSearchResult by_normal = select_pessimistic_move(
        fixture->board, fixture->to_move, corner_value, normal, SearchBudget{}, SearchDeadline{});
    KADOKA_REQUIRE(by_normal.decision.kind == AIDecisionKind::Move);
    KADOKA_REQUIRE(by_normal.decision.move.has_value());
    KADOKA_REQUIRE(*by_normal.decision.move == fixture->normal_move);
    KADOKA_REQUIRE(by_normal.metrics.search_nodes == 0);
    KADOKA_REQUIRE(by_normal.completed_depth == 0);

    PessimisticOptions worst;
    worst.scoring = PessimisticScoring::kWorstCase;
    const PessimisticSearchResult by_worst = select_pessimistic_move(
        fixture->board, fixture->to_move, corner_value, worst, SearchBudget{}, SearchDeadline{});
    KADOKA_REQUIRE(by_worst.decision.move.has_value());
    KADOKA_REQUIRE(*by_worst.decision.move == fixture->worst_case_move);
    KADOKA_REQUIRE(by_worst.is_exact());
    KADOKA_REQUIRE(by_worst.completed_depth == 1);
}

// 分位と CVaR の極端な alpha は worst-case と一致する（方式の境界の確認）
void test_quantile_and_cvar_reduce_to_worst_case_at_zero_alpha() {
    const std::optional<CatastropheFixture> fixture = find_catastrophe_fixture();
    KADOKA_REQUIRE(fixture.has_value());

    PessimisticOptions worst;
    worst.scoring = PessimisticScoring::kWorstCase;
    PessimisticOptions quantile;
    quantile.scoring = PessimisticScoring::kLowerQuantile;
    quantile.quantile_alpha = 0.0;
    PessimisticOptions cvar;
    cvar.scoring = PessimisticScoring::kCvar;
    cvar.quantile_alpha = 0.01;

    const auto run = [&](const PessimisticOptions& options) {
        return select_pessimistic_move(fixture->board, fixture->to_move, corner_value, options, SearchBudget{},
                                       SearchDeadline{});
    };
    const PessimisticSearchResult base = run(worst);
    const PessimisticSearchResult by_quantile = run(quantile);
    const PessimisticSearchResult by_cvar = run(cvar);
    for (std::size_t i = 0; i < base.candidates.size(); ++i) {
        KADOKA_REQUIRE(*by_quantile.candidates[i].score == *base.candidates[i].score);
        KADOKA_REQUIRE(*by_cvar.candidates[i].score == *base.candidates[i].score);
    }
}

// 探索の深さ2は深さ1より多くの葉を評価し、完了した深さを 2 と報告する（深さの境界）
void test_depth_two_evaluates_more_leaves() {
    Game game(8);
    const Board board = game.board();
    const Player to_move = game.current_player();

    PessimisticOptions depth_one;
    depth_one.scoring = PessimisticScoring::kWorstCase;
    PessimisticOptions depth_two = depth_one;
    depth_two.punishment_depth = 2;

    const PessimisticSearchResult one =
        select_pessimistic_move(board, to_move, corner_value, depth_one, SearchBudget{}, SearchDeadline{});
    const PessimisticSearchResult two =
        select_pessimistic_move(board, to_move, corner_value, depth_two, SearchBudget{}, SearchDeadline{});
    KADOKA_REQUIRE(one.is_exact() && two.is_exact());
    KADOKA_REQUIRE(one.completed_depth == 1);
    KADOKA_REQUIRE(two.completed_depth == 2);
    KADOKA_REQUIRE(two.metrics.search_nodes > one.metrics.search_nodes);
}

// ノード数の上限で探索が止まり、部分結果を exact として扱わず、fallback を返す
void test_node_budget_bounds_search_and_falls_back() {
    Game game(8);
    PessimisticOptions options;
    options.scoring = PessimisticScoring::kWorstCase;
    SearchBudget budget;
    budget.max_nodes = 2;

    const PessimisticSearchResult result =
        select_pessimistic_move(game.board(), game.current_player(), corner_value, options, budget, SearchDeadline{});
    KADOKA_REQUIRE(result.status == CompletionStatus::NodeLimit);
    KADOKA_REQUIRE(!result.is_exact());
    KADOKA_REQUIRE(result.metrics.search_nodes <= 2);
    KADOKA_REQUIRE(result.fallback_used);
    KADOKA_REQUIRE(result.decision.kind == AIDecisionKind::Move);
    KADOKA_REQUIRE(result.metrics.evaluated_candidates == 0);
    KADOKA_REQUIRE(result.completed_depth == 0);
}

// 期限（fake clock）で止まり、期限の無い予算は残り時間の換算で止まる
void test_deadline_stops_search_with_fake_clock() {
    Game game(8);
    PessimisticOptions options;
    options.scoring = PessimisticScoring::kWorstCase;

    // 呼び出しごとに 1 ms 進む時計。期限は 3 ms
    Clock::time_point fake{};
    const auto clock = [&]() {
        const Clock::time_point now = fake;
        fake += std::chrono::milliseconds(1);
        return now;
    };
    SearchDeadline deadline;
    deadline.deadline = Clock::time_point(std::chrono::milliseconds(3));
    const PessimisticSearchResult result =
        select_pessimistic_move(game.board(), game.current_player(), corner_value, options, SearchBudget{}, deadline,
                                clock);
    KADOKA_REQUIRE(result.status == CompletionStatus::Deadline);
    KADOKA_REQUIRE(!result.is_exact());
    KADOKA_REQUIRE(result.metrics.elapsed_ms > 0.0);

    // max_time_ms は期限が無い時だけ開始時刻から換算され、同じく止まる
    Clock::time_point fake_two{};
    const auto clock_two = [&]() {
        const Clock::time_point now = fake_two;
        fake_two += std::chrono::milliseconds(1);
        return now;
    };
    SearchBudget timed;
    timed.max_time_ms = 2;
    const PessimisticSearchResult by_time =
        select_pessimistic_move(game.board(), game.current_player(), corner_value, options, timed, SearchDeadline{},
                                clock_two);
    KADOKA_REQUIRE(by_time.status == CompletionStatus::Deadline);
}

// 遅延の指標は1手評価の件数と、確定した候補と探索の葉の件数を返す
void test_latency_metrics_are_reported() {
    Game game(8);
    PessimisticOptions options;
    options.scoring = PessimisticScoring::kWorstCase;

    Clock::time_point fake{};
    const auto clock = [&]() {
        const Clock::time_point now = fake;
        fake += std::chrono::microseconds(250);
        return now;
    };
    const PessimisticSearchResult result =
        select_pessimistic_move(game.board(), game.current_player(), corner_value, options, SearchBudget{},
                                SearchDeadline{}, clock);
    KADOKA_REQUIRE(result.status == CompletionStatus::Complete);
    KADOKA_REQUIRE(result.metrics.root_move_count == game.legal_moves().size());
    KADOKA_REQUIRE(result.metrics.one_ply_evaluations == result.metrics.root_move_count);
    KADOKA_REQUIRE(result.metrics.evaluated_candidates == result.metrics.root_move_count);
    KADOKA_REQUIRE(result.metrics.search_nodes > 0);
    KADOKA_REQUIRE(result.metrics.elapsed_ms > 0.0);
}

// 合法手が無い時は Pass を返し、探索をしない
void test_pass_when_no_legal_move() {
    Board full(8);
    for (std::size_t r = 0; r < 8; ++r) {
        for (std::size_t c = 0; c < 8; ++c) {
            full.set(Position{r, c}, Cell::White);
        }
    }
    PessimisticOptions options;
    const PessimisticSearchResult result =
        select_pessimistic_move(full, Player::Black, corner_value, options, SearchBudget{}, SearchDeadline{});
    KADOKA_REQUIRE(result.decision.kind == AIDecisionKind::Pass);
    KADOKA_REQUIRE(!result.chosen_index.has_value());
    KADOKA_REQUIRE(result.candidates.empty());
    KADOKA_REQUIRE(result.metrics.search_nodes == 0);
}

// 探索が破局を証明した手は、学習 risk の校正値が安全でも risk filter で選ばれない
void test_risk_filter_rejects_proven_catastrophe() {
    const std::optional<CatastropheFixture> fixture = find_catastrophe_fixture();
    KADOKA_REQUIRE(fixture.has_value());

    PessimisticOptions worst;
    worst.scoring = PessimisticScoring::kWorstCase;
    const PessimisticSearchResult base =
        select_pessimistic_move(fixture->board, fixture->to_move, corner_value, worst, SearchBudget{}, SearchDeadline{});

    // 最小スコアの手を破局とみなす。学習 risk は全手で安全（p_catastrophic 0）と言っている
    double threshold = std::numeric_limits<double>::infinity();
    for (const PessimisticCandidateScore& c : base.candidates) {
        threshold = std::min(threshold, *c.score);
    }
    PessimisticOptions guarded = worst;
    guarded.catastrophe_threshold = threshold;
    const PessimisticSearchResult search =
        select_pessimistic_move(fixture->board, fixture->to_move, corner_value, guarded, SearchBudget{}, SearchDeadline{});

    std::vector<DefensiveCandidate> calibrated;
    for (const PessimisticCandidateScore& c : search.candidates) {
        DefensiveCandidate candidate;
        candidate.move = c.move;
        candidate.risk.p_catastrophic = 0.0;
        candidate.risk.p_safe_within_regret = 0.9;
        candidate.routing.final_routing_confidence = 0.9;
        candidate.routing.calibrator_id = "test";
        calibrated.push_back(candidate);
    }
    RiskThresholdProfile profile;
    profile.profile_id = "test";

    const std::optional<DefensiveSelectionResult> filtered = apply_pessimistic_risk_filter(search, calibrated, profile);
    KADOKA_REQUIRE(filtered.has_value());
    KADOKA_REQUIRE(filtered->decision.kind == AIDecisionKind::Move);
    const Position chosen = *filtered->decision.move;
    KADOKA_REQUIRE(!candidate_of(search, chosen).proven_catastrophic);
    KADOKA_REQUIRE(*candidate_of(search, chosen).score > threshold);
}

// 探索が途中で止まった時は、学習 risk と部分結果を混ぜず nullopt を返す
void test_partial_search_is_not_mixed_with_risk() {
    Game game(8);
    PessimisticOptions options;
    options.scoring = PessimisticScoring::kWorstCase;
    SearchBudget budget;
    budget.max_nodes = 1;
    const PessimisticSearchResult search =
        select_pessimistic_move(game.board(), game.current_player(), corner_value, options, budget, SearchDeadline{});

    std::vector<DefensiveCandidate> calibrated;
    for (const PessimisticCandidateScore& c : search.candidates) {
        DefensiveCandidate candidate;
        candidate.move = c.move;
        candidate.risk.p_safe_within_regret = 0.9;
        candidate.routing.final_routing_confidence = 0.9;
        candidate.routing.calibrator_id = "test";
        calibrated.push_back(candidate);
    }
    RiskThresholdProfile profile;
    profile.profile_id = "test";
    KADOKA_REQUIRE(!apply_pessimistic_risk_filter(search, calibrated, profile).has_value());
}

// リスクの重みが探索の評価に反映され、同じスコアでも p_catastrophic の高い手を避けること
void test_risk_weight_changes_choice_with_same_scores() {
    Game game(8);
    const std::vector<Position> moves = game.legal_moves();
    KADOKA_REQUIRE(moves.size() >= 2);

    // 手0はスコアが最大だが p_catastrophic が 0.3。手1はスコアが少し低く、危険は 0
    PessimisticSearchResult search;
    search.status = CompletionStatus::Complete;
    std::vector<DefensiveCandidate> calibrated;
    for (std::size_t i = 0; i < moves.size(); ++i) {
        PessimisticCandidateScore c;
        c.move = moves[i];
        c.one_ply = 0.0;
        c.score = i == 0 ? 10.0 : (i == 1 ? 9.0 : 1.0);
        c.complete = true;
        search.candidates.push_back(c);

        DefensiveCandidate candidate;
        candidate.move = moves[i];
        candidate.risk.p_catastrophic = i == 0 ? 0.3 : 0.0;
        candidate.risk.p_safe_within_regret = 0.9;
        candidate.routing.final_routing_confidence = 0.9;
        candidate.routing.calibrator_id = "test";
        calibrated.push_back(candidate);
    }
    RiskThresholdProfile profile;
    profile.profile_id = "test";

    // 重み 0 は従来どおりスコアが最大の手（手0）を選ぶ
    const std::optional<DefensiveSelectionResult> neutral = apply_pessimistic_risk_filter(search, calibrated, profile, 0.0);
    KADOKA_REQUIRE(neutral.has_value());
    KADOKA_REQUIRE(neutral->chosen_index == std::optional<std::size_t>{0});

    // 重み 5 では 10 − 5 × 0.3 = 8.5 < 9 となり、危険の無い手1を選ぶ
    const std::optional<DefensiveSelectionResult> weighted = apply_pessimistic_risk_filter(search, calibrated, profile, 5.0);
    KADOKA_REQUIRE(weighted.has_value());
    KADOKA_REQUIRE(weighted->chosen_index == std::optional<std::size_t>{1});
    KADOKA_REQUIRE(weighted->decision.move == std::optional<Position>{moves[1]});

    // 負や非有限の重みは invalid_argument で拒否する
    KADOKA_REQUIRE(throws_invalid_argument([&] { return apply_pessimistic_risk_filter(search, calibrated, profile, -1.0); }));
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        return apply_pessimistic_risk_filter(search, calibrated, profile, std::numeric_limits<double>::quiet_NaN());
    }));
}

// 不正な設定と不正な評価値は invalid_argument で拒否する
void test_invalid_inputs_are_rejected() {
    Game game(8);
    PessimisticOptions options;
    options.punishment_depth = 3;
    KADOKA_REQUIRE(throws_invalid_argument([&]() {
        return select_pessimistic_move(game.board(), game.current_player(), corner_value, options, SearchBudget{},
                                       SearchDeadline{});
    }));

    PessimisticOptions bad_alpha;
    bad_alpha.scoring = PessimisticScoring::kLowerQuantile;
    bad_alpha.quantile_alpha = 1.5;
    KADOKA_REQUIRE(throws_invalid_argument([&]() {
        return select_pessimistic_move(game.board(), game.current_player(), corner_value, bad_alpha, SearchBudget{},
                                       SearchDeadline{});
    }));

    PessimisticOptions zero_cvar;
    zero_cvar.scoring = PessimisticScoring::kCvar;
    zero_cvar.quantile_alpha = 0.0;
    KADOKA_REQUIRE(throws_invalid_argument([&]() {
        return select_pessimistic_move(game.board(), game.current_player(), corner_value, zero_cvar, SearchBudget{},
                                       SearchDeadline{});
    }));

    const PositionValueFunction nan_value = [](const Board&, Player) {
        return std::numeric_limits<double>::quiet_NaN();
    };
    PessimisticOptions worst;
    KADOKA_REQUIRE(throws_invalid_argument([&]() {
        return select_pessimistic_move(game.board(), game.current_player(), nan_value, worst, SearchBudget{},
                                       SearchDeadline{});
    }));
}

// JSON は形式名・判断・停止理由・遅延指標と候補ごとの値を含む
void test_json_reports_decision_status_and_metrics() {
    Game game(8);
    PessimisticOptions options;
    options.scoring = PessimisticScoring::kWorstCase;
    const PessimisticSearchResult result =
        select_pessimistic_move(game.board(), game.current_player(), corner_value, options, SearchBudget{},
                                SearchDeadline{});
    const std::string json = pessimistic_search_to_json(result);
    KADOKA_REQUIRE(contains(json, "\"format\":\"kadoka.pessimistic_search.v1\""));
    KADOKA_REQUIRE(contains(json, "\"decision\":\"Move\""));
    KADOKA_REQUIRE(contains(json, "\"status\":\"Complete\""));
    KADOKA_REQUIRE(contains(json, "\"metrics\":{"));
    KADOKA_REQUIRE(contains(json, "\"score\":"));
    KADOKA_REQUIRE(contains(json, "\"proven_catastrophic\":false"));
    KADOKA_REQUIRE(pessimistic_scoring_name(PessimisticScoring::kCvar) == "cvar");
}

}  // namespace

int main() {
    test_worst_case_policy_improves_catastrophe_fixture();
    test_policy_swap_changes_choice();
    test_quantile_and_cvar_reduce_to_worst_case_at_zero_alpha();
    test_depth_two_evaluates_more_leaves();
    test_node_budget_bounds_search_and_falls_back();
    test_deadline_stops_search_with_fake_clock();
    test_latency_metrics_are_reported();
    test_pass_when_no_legal_move();
    test_risk_filter_rejects_proven_catastrophe();
    test_partial_search_is_not_mixed_with_risk();
    test_risk_weight_changes_choice_with_same_scores();
    test_invalid_inputs_are_rejected();
    test_json_reports_decision_status_and_metrics();
    return 0;
}
