#include "kadoka_othello/pessimistic_search.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "kadoka_othello/rules.hpp"

namespace kadoka::othello {
namespace {

using Clock = SearchDeadline::Clock;

// 手番の相手を返す
Player opponent_of(Player player) {
    return player == Player::Black ? Player::White : Player::Black;
}

// 盤上の位置を診断用の "r3c4" 形式の識別子にする
std::string move_identifier(Position move) {
    return "r" + std::to_string(move.row) + "c" + std::to_string(move.col);
}

// JSON の文字列値として書けるように、引用符と円記号を書き換える
std::string json_string(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
        }
        out += c;
    }
    out += '"';
    return out;
}

// 評価値が有限かを確かめ、非有限なら invalid_argument で拒否する
double checked_value(double value) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument("pessimistic search evaluation must be finite");
    }
    return value;
}

// 探索1回の作業状態。停止理由と作業量を保持し、葉の評価ごとに予算と期限を確かめる
struct SearchContext {
    const Board& root_board;
    Player root;
    const PositionValueFunction& value;
    const PessimisticOptions& options;
    const SearchBudget& budget;
    const SearchDeadline& deadline;
    const std::function<Clock::time_point()>& now;
    SearchWorkCounts work;
    CompletionStatus stop{CompletionStatus::Complete};
};

// 予算と期限を確かめてから、1つの葉を評価する。止まる時は nullopt を返し、停止理由を記録する
std::optional<double> leaf_value(SearchContext& context, const Board& board) {
    if (context.stop != CompletionStatus::Complete) {
        return std::nullopt;
    }
    context.stop = decide_completion(context.budget, context.deadline, context.work, context.now());
    if (context.stop != CompletionStatus::Complete) {
        return std::nullopt;
    }
    ++context.work.nodes;
    return checked_value(context.value(board, context.root));
}

// 相手の応手の後の値を返す。depth 2 では、根の側が返せるなら自分の最善の返しの値を使う
std::optional<double> punished_value(SearchContext& context, const Board& after_reply, int depth) {
    if (depth >= 2) {
        const std::vector<Position> ours = rules::legal_moves(after_reply, context.root);
        if (!ours.empty()) {
            std::optional<double> best;
            for (const Position answer : ours) {
                Board after_answer = after_reply;
                if (!rules::apply_move(after_answer, answer, context.root)) {
                    throw std::logic_error("pessimistic search answer must be legal");
                }
                const std::optional<double> value = leaf_value(context, after_answer);
                if (!value.has_value()) {
                    return std::nullopt;
                }
                best = best.has_value() ? std::max(*best, *value) : *value;
            }
            return best;
        }
    }
    return leaf_value(context, after_reply);
}

// 昇順に並べた値から、選択方式のスコアを決める（値が大きいほど良い、根の視点）
double score_values(std::vector<double> values, const PessimisticOptions& options) {
    std::sort(values.begin(), values.end());
    const std::size_t count = values.size();
    switch (options.scoring) {
        case PessimisticScoring::kWorstCase:
            return values.front();
        case PessimisticScoring::kLowerQuantile: {
            // alpha 分位の添字。alpha が 0 なら最小値、1 なら最大値になる
            const auto index = static_cast<std::size_t>(std::floor(options.quantile_alpha * static_cast<double>(count - 1)));
            return values[std::min(index, count - 1)];
        }
        case PessimisticScoring::kCvar: {
            // 最悪側 alpha 割（最低でも1件）の平均
            const auto tail = std::max<std::size_t>(
                1, static_cast<std::size_t>(std::ceil(options.quantile_alpha * static_cast<double>(count))));
            const double sum = std::accumulate(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(tail), 0.0);
            return sum / static_cast<double>(tail);
        }
        case PessimisticScoring::kNormalValue:
            break;
    }
    throw std::logic_error("normal value scoring does not use the search");
}

// 1つの根の候補手について、相手の全応手の値からスコアを作る。途中で止まったら nullopt
std::optional<double> score_candidate(SearchContext& context, Position move) {
    Board after_move = context.root_board;
    if (!rules::apply_move(after_move, move, context.root)) {
        throw std::logic_error("root candidate must be legal");
    }

    // 相手に合法手が無ければ、相手はパスして根の側がそのまま手番を持つ
    const Player opponent = opponent_of(context.root);
    const std::vector<Position> replies = rules::legal_moves(after_move, opponent);
    std::vector<Board> after_replies;
    if (replies.empty()) {
        after_replies.push_back(after_move);
    } else {
        after_replies.reserve(replies.size());
        for (const Position reply : replies) {
            Board after_reply = after_move;
            if (!rules::apply_move(after_reply, reply, opponent)) {
                throw std::logic_error("opponent reply must be legal");
            }
            after_replies.push_back(std::move(after_reply));
        }
    }

    const int depth = context.options.punishment_depth;
    std::vector<double> values;
    values.reserve(after_replies.size());
    for (const Board& after_reply : after_replies) {
        const std::optional<double> value = punished_value(context, after_reply, depth);
        if (!value.has_value()) {
            return std::nullopt;
        }
        values.push_back(*value);
    }
    return score_values(std::move(values), context.options);
}

// 探索の設定を検証する。不正な設定は invalid_argument で拒否する
void validate_options(const PessimisticOptions& options) {
    if (options.punishment_depth != 1 && options.punishment_depth != 2) {
        throw std::invalid_argument("pessimistic punishment_depth must be 1 or 2");
    }
    if (!std::isfinite(options.quantile_alpha) || options.quantile_alpha < 0.0 || options.quantile_alpha > 1.0) {
        throw std::invalid_argument("pessimistic quantile_alpha must be within [0, 1]");
    }
    if (options.scoring == PessimisticScoring::kCvar && options.quantile_alpha <= 0.0) {
        throw std::invalid_argument("pessimistic cvar alpha must be greater than 0");
    }
    if (options.catastrophe_threshold.has_value() && !std::isfinite(*options.catastrophe_threshold)) {
        throw std::invalid_argument("pessimistic catastrophe_threshold must be finite");
    }
}

}  // namespace

std::string pessimistic_scoring_name(PessimisticScoring scoring) {
    switch (scoring) {
        case PessimisticScoring::kNormalValue:
            return "normal_value";
        case PessimisticScoring::kWorstCase:
            return "worst_case";
        case PessimisticScoring::kLowerQuantile:
            return "lower_quantile";
        case PessimisticScoring::kCvar:
            return "cvar";
    }
    throw std::invalid_argument("unknown pessimistic scoring");
}

bool PessimisticSearchResult::is_exact() const noexcept {
    // Complete 以外の停止理由を持つ結果は、途中までの部分結果である
    return status == CompletionStatus::Complete;
}

PessimisticSearchResult select_pessimistic_move(
    const Board& board,
    Player to_move,
    const PositionValueFunction& value,
    const PessimisticOptions& options,
    const SearchBudget& budget,
    const SearchDeadline& deadline,
    const std::function<Clock::time_point()>& now) {
    validate_options(options);
    const std::function<Clock::time_point()> clock = now ? now : []() { return Clock::now(); };

    const Clock::time_point start = clock();
    PessimisticSearchResult result;
    const std::vector<Position> moves = rules::legal_moves(board, to_move);
    result.metrics.root_move_count = moves.size();

    // 合法手が無い時は、パスだけが取りうる行動である
    if (moves.empty()) {
        result.decision = decision_pass();
        result.metrics.elapsed_ms = std::chrono::duration<double, std::milli>(clock() - start).count();
        return result;
    }

    // 1手評価は予算の対象外。合法手の件数分だけ評価し、探索順と fallback に使う
    result.candidates.reserve(moves.size());
    for (const Position move : moves) {
        Board after_move = board;
        if (!rules::apply_move(after_move, move, to_move)) {
            throw std::logic_error("root candidate must be legal");
        }
        PessimisticCandidateScore candidate;
        candidate.move = move;
        candidate.one_ply = checked_value(value(after_move, to_move));
        ++result.metrics.one_ply_evaluations;
        result.candidates.push_back(candidate);
    }

    if (options.scoring == PessimisticScoring::kNormalValue) {
        // 比較用の既定方式は、相手の応手を見ない1手評価をそのままスコアにする
        for (PessimisticCandidateScore& candidate : result.candidates) {
            candidate.score = candidate.one_ply;
            candidate.complete = true;
        }
    } else {
        // 期限の換算。max_time_ms は期限が無い時だけ開始時刻から換算する
        SearchDeadline effective = deadline;
        if (budget.max_time_ms.has_value() && !effective.deadline.has_value()) {
            effective.deadline = deadline_from_remaining_ms(*budget.max_time_ms, start);
        }

        SearchContext context{board, to_move, value, options, budget, effective, clock, SearchWorkCounts{}};

        // 1手評価の高い順に探索し、止まっても良い候補から先に確定させる（同値は添字の小さい方）
        std::vector<std::size_t> order(result.candidates.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::stable_sort(order.begin(), order.end(), [&](std::size_t lhs, std::size_t rhs) {
            return result.candidates[lhs].one_ply > result.candidates[rhs].one_ply;
        });

        for (const std::size_t index : order) {
            const std::optional<double> score = score_candidate(context, result.candidates[index].move);
            if (!score.has_value()) {
                break;
            }
            result.candidates[index].score = *score;
            result.candidates[index].complete = true;
        }
        result.status = context.stop;
        result.metrics.search_nodes = context.work.nodes;
    }

    // 破局の判定と、確定した候補の数
    for (PessimisticCandidateScore& candidate : result.candidates) {
        if (candidate.complete) {
            ++result.metrics.evaluated_candidates;
            candidate.proven_catastrophic =
                options.catastrophe_threshold.has_value() && *candidate.score <= *options.catastrophe_threshold;
        }
    }
    const bool all_complete = result.metrics.evaluated_candidates == result.candidates.size();
    if (all_complete && options.scoring != PessimisticScoring::kNormalValue) {
        result.completed_depth = options.punishment_depth;
    }

    // 選択。破局と証明された手は後回しにし、残りはスコアが最大の手（同点は添字の小さい方）
    std::optional<std::size_t> chosen;
    for (std::size_t i = 0; i < result.candidates.size(); ++i) {
        const PessimisticCandidateScore& candidate = result.candidates[i];
        if (!candidate.complete) {
            continue;
        }
        if (!chosen.has_value()) {
            chosen = i;
            continue;
        }
        const PessimisticCandidateScore& best = result.candidates[*chosen];
        const auto key = [](const PessimisticCandidateScore& c) {
            return std::make_tuple(c.proven_catastrophic ? 1 : 0, -*c.score);
        };
        if (key(candidate) < key(best)) {
            chosen = i;
        }
    }

    // 1件も確定しなければ、1手評価の最大の手を fallback に使う
    if (!chosen.has_value()) {
        result.fallback_used = true;
        std::size_t best = 0;
        for (std::size_t i = 1; i < result.candidates.size(); ++i) {
            if (result.candidates[i].one_ply > result.candidates[best].one_ply) {
                best = i;
            }
        }
        chosen = best;
    }

    result.chosen_index = chosen;
    result.decision = decision_from_move(result.candidates[*chosen].move);
    result.metrics.elapsed_ms = std::chrono::duration<double, std::milli>(clock() - start).count();
    return result;
}

std::optional<DefensiveSelectionResult> apply_pessimistic_risk_filter(
    const PessimisticSearchResult& search,
    const std::vector<DefensiveCandidate>& calibrated,
    const RiskThresholdProfile& profile,
    const double risk_weight) {
    if (!std::isfinite(risk_weight) || risk_weight < 0.0) {
        throw std::invalid_argument("risk_weight must be a finite non-negative number");
    }
    // 途中で止まった探索の部分結果は学習 risk と混ぜない
    for (const PessimisticCandidateScore& candidate : search.candidates) {
        if (!candidate.complete) {
            return std::nullopt;
        }
    }
    if (calibrated.size() != search.candidates.size()) {
        throw std::invalid_argument("calibrated candidates must match the searched root moves");
    }

    // 校正値と探索の結果を1つの候補にする。探索が証明した破局は p_catastrophic を 1 に上書きする
    std::vector<DefensiveCandidate> candidates;
    std::vector<const PessimisticCandidateScore*> scores;
    candidates.reserve(calibrated.size());
    scores.reserve(calibrated.size());
    for (const DefensiveCandidate& input : calibrated) {
        const auto found = std::find_if(search.candidates.begin(), search.candidates.end(),
                                        [&](const PessimisticCandidateScore& c) { return c.move == input.move; });
        if (found == search.candidates.end()) {
            throw std::invalid_argument("calibrated candidate is not a searched root move");
        }
        DefensiveCandidate candidate = input;
        if (found->proven_catastrophic) {
            candidate.risk.p_catastrophic = 1.0;
            candidate.risk.p_safe_within_regret = 0.0;
        }
        candidate.normal_value = found->score;
        candidates.push_back(candidate);
        scores.push_back(&*found);
    }

    DefensiveSelectionResult selection = select_defensive_move(candidates, profile);
    if (selection.diagnostics.least_bad_used) {
        return selection;
    }

    // 除外後に残った候補から、証明された破局を後回しにし、リスク調整後の効用が最大の手を選ぶ
    // 効用は score − risk_weight × p_catastrophic。risk_weight が 0 なら score と一致する
    const auto utility = [&](const std::size_t index) {
        return *scores[index]->score - risk_weight * candidates[index].risk.p_catastrophic;
    };
    std::optional<std::size_t> chosen;
    for (const std::size_t index : selection.remaining_indices) {
        if (!chosen.has_value()) {
            chosen = index;
            continue;
        }
        const auto key = [&](const std::size_t i) {
            return std::make_tuple(scores[i]->proven_catastrophic ? 1 : 0, -utility(i));
        };
        if (key(index) < key(*chosen)) {
            chosen = index;
        }
    }
    if (!chosen.has_value()) {
        throw std::logic_error("risk filter must leave at least one candidate");
    }
    selection.chosen_index = chosen;
    selection.decision = decision_from_move(candidates[*chosen].move);
    return selection;
}

std::string pessimistic_search_to_json(const PessimisticSearchResult& result) {
    std::ostringstream out;
    out.precision(17);
    out << "{\"format\":" << json_string(kPessimisticSearchFormat);
    out << ",\"decision\":" << json_string(std::string(to_string(result.decision.kind)));
    if (result.chosen_index.has_value() && result.decision.move.has_value()) {
        out << ",\"chosen\":{\"row\":" << result.decision.move->row << ",\"col\":" << result.decision.move->col << "}";
    } else {
        out << ",\"chosen\":null";
    }
    out << ",\"status\":" << json_string(std::string(to_string(result.status)));
    out << ",\"completed_depth\":" << result.completed_depth;
    out << ",\"fallback_used\":" << (result.fallback_used ? "true" : "false");

    const PessimisticLatencyMetrics& m = result.metrics;
    out << ",\"metrics\":{\"elapsed_ms\":" << m.elapsed_ms
        << ",\"root_move_count\":" << m.root_move_count
        << ",\"one_ply_evaluations\":" << m.one_ply_evaluations
        << ",\"search_nodes\":" << m.search_nodes
        << ",\"evaluated_candidates\":" << m.evaluated_candidates << "}";

    out << ",\"candidates\":[";
    for (std::size_t i = 0; i < result.candidates.size(); ++i) {
        const PessimisticCandidateScore& c = result.candidates[i];
        if (i > 0) {
            out << ",";
        }
        out << "{\"move\":" << json_string(move_identifier(c.move))
            << ",\"one_ply\":" << c.one_ply
            << ",\"score\":";
        if (c.score.has_value()) {
            out << *c.score;
        } else {
            out << "null";
        }
        out << ",\"complete\":" << (c.complete ? "true" : "false")
            << ",\"proven_catastrophic\":" << (c.proven_catastrophic ? "true" : "false") << "}";
    }
    out << "]}";
    return out.str();
}

}  // namespace kadoka::othello
