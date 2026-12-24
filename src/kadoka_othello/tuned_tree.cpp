#include "kadoka_othello/tuned_tree.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <stdexcept>
#include <vector>

#include "kadoka_othello/playout.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::tuned_tree {

namespace {

/*
{
  "責務": { "mean_value": "統計から、統計の手番側から見た平均価値（勝ち 1・引き分け 0.5・負け 0）を求める" },
  "引数": { "stats": "統計" },
  "戻り値": { "double": "平均価値。試行が無い時は 0.5（互角として扱う）" }
}
*/
double mean_value(const PureTreeStats& stats) noexcept {
    if (stats.visits == 0) {
        return 0.5;
    }
    return (static_cast<double>(stats.wins) + 0.5 * static_cast<double>(stats.draws)) /
           static_cast<double>(stats.visits);
}

/*
{
  "責務": { "value_variance": "統計から、価値の母分散を求める（価値は 0・0.5・1 の離散値なので W/D/L から直接求まる）" },
  "処理": ["E[x^2] = (勝ち + 引き分け/4) / 訪問数 を求め、平均の二乗を引く。誤差で負になれば 0 にする"],
  "引数": { "stats": "統計" },
  "戻り値": { "double": "分散。試行が無い時は 0" }
}
*/
double value_variance(const PureTreeStats& stats) noexcept {
    if (stats.visits == 0) {
        return 0.0;
    }
    const double visits = static_cast<double>(stats.visits);
    const double second_moment =
        (static_cast<double>(stats.wins) + 0.25 * static_cast<double>(stats.draws)) / visits;
    const double mean = mean_value(stats);
    const double variance = second_moment - mean * mean;
    return variance > 0.0 ? variance : 0.0;
}

/*
{
  "責務": { "normalized_priors": "合法手ごとの事前分布を、合計 1 の値の並びにする" },
  "処理": [
    "prior 関数が無ければ一様分布（1 / 合法手の数）にする",
    "prior 関数があれば呼び、長さと値（有限で 0 以上）を検査する",
    "合計が 0 なら一様分布にする。そうでなければ合計で割る"
  ],
  "引数": {
    "config": "探索の設定（prior を使う）",
    "board": "親の局面",
    "side": "親の手番",
    "legal": "親の合法手"
  },
  "戻り値": { "vector<double>": "合法手と同じ長さの、合計 1 の事前分布" },
  "エラー": { "invalid_argument": "prior 関数の戻り値の長さが合わない、または負・非有限の値を含む時" }
}
*/
std::vector<double> normalized_priors(
    const TunedTreeConfig& config,
    const Board& board,
    Player side,
    const std::vector<Position>& legal) {
    const std::size_t count = legal.size();
    std::vector<double> raw(count, 1.0);
    if (config.prior) {
        raw = config.prior(board, side, legal);
        if (raw.size() != count) {
            throw std::invalid_argument("prior の長さが合法手の数と一致しない");
        }
        for (const double value : raw) {
            if (!std::isfinite(value) || value < 0.0) {
                throw std::invalid_argument("prior に負または非有限の値がある");
            }
        }
    }
    double sum = 0.0;
    for (const double value : raw) {
        sum += value;
    }
    if (sum <= 0.0) {
        return std::vector<double>(count, 1.0 / static_cast<double>(count));
    }
    for (double& value : raw) {
        value /= sum;
    }
    return raw;
}

/*
{
  "責務": { "parent_perspective_value": "子の統計の平均価値を、親の手番側から見た値へ直す" },
  "処理": ["子の手番が親と同じ（パス）なら平均価値をそのまま返し、違えば 1 から引く"],
  "引数": {
    "stats": "子の統計（子の手番側から見たもの）",
    "same_side": "子の手番が親と同じか"
  },
  "戻り値": { "double": "親の手番側から見た平均価値" }
}
*/
double parent_perspective_value(const PureTreeStats& stats, bool same_side) noexcept {
    const double value = mean_value(stats);
    return same_side ? value : 1.0 - value;
}

/*
{
  "責務": { "pick_expansion": "未展開の合法手のうち、展開すべき 1 手を選ぶ" },
  "処理": [
    "未展開の合法手ごとに、展開の優先度を作る。value があれば親の手番から見た価値、無ければ 0",
    "優先度が大きい手を選ぶ。同じなら prior が大きい方、それも同じなら合法手の順序が早い方"
  ],
  "引数": {
    "config": "探索の設定（value を使う）",
    "tree_node": "展開する親ノードの辺（既に展開済みの手を含む）",
    "board": "親の局面",
    "side": "親の手番",
    "legal": "親の合法手",
    "priors": "合法手ごとの事前分布",
    "value_evaluations": "value 関数を呼んだ回数の計測（呼んだ分だけ増える）"
  },
  "戻り値": { "optional<size_t>": "選んだ合法手の添字。未展開の手が無ければ空" }
}
*/
std::optional<std::size_t> pick_expansion(
    const TunedTreeConfig& config,
    const PureTreeNode& tree_node,
    const Board& board,
    Player side,
    const std::vector<Position>& legal,
    const std::vector<double>& priors,
    std::uint64_t& value_evaluations) {
    std::optional<std::size_t> best;
    double best_value = -std::numeric_limits<double>::infinity();
    double best_prior = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < legal.size(); ++i) {
        bool expanded = false;
        for (const PureTreeEdge& edge : tree_node.children) {
            if (edge.move == legal[i]) {
                expanded = true;
                break;
            }
        }
        if (expanded) {
            continue;
        }
        double value = 0.0;
        if (config.value) {
            Board child_board = board;
            rules::apply_move(child_board, legal[i], side);
            const Player next = rules::has_legal_move(child_board, opponent(side)) ? opponent(side) : side;
            const double child_value = config.value(child_board, next);
            ++value_evaluations;
            value = next == side ? child_value : 1.0 - child_value;
        }
        const double prior = priors[i];
        if (!best.has_value() || value > best_value || (value == best_value && prior > best_prior)) {
            best = i;
            best_value = value;
            best_prior = prior;
        }
    }
    return best;
}


/*
{
  "責務": { "network_estimate": "未展開の手を指した後の局面の value を、親の手番側から見た値として返す" },
  "処理": [
    "value 関数が無ければ何も返さない（呼び出し側が親の平均価値などで代える）",
    "value 関数があれば子の局面の手番で評価し、親の手番側へ直す。呼んだ回数を 1 増やす"
  ],
  "引数": {
    "config": "探索の設定（value を使う）",
    "board": "親の局面",
    "side": "親の手番",
    "move": "評価する手",
    "value_evaluations": "value 関数を呼んだ回数の計測"
  },
  "戻り値": { "optional<double>": "親の手番側から見た value。value 関数が無い時は空" }
}
*/
std::optional<double> network_estimate(
    const TunedTreeConfig& config,
    const Board& board,
    Player side,
    Position move,
    std::uint64_t& value_evaluations) {
    if (!config.value) {
        return std::nullopt;
    }
    Board child_board = board;
    rules::apply_move(child_board, move, side);
    const Player next = rules::has_legal_move(child_board, opponent(side)) ? opponent(side) : side;
    const double child_value = config.value(child_board, next);
    ++value_evaluations;
    return next == side ? child_value : 1.0 - child_value;
}

/*
{
  "責務": { "pick_unvisited_expansion": "未訪問（未展開）の手の初期 Q を使い、展開済みの子と同じ点数で比べて、未展開の手を選ぶかを決める（#169）" },
  "処理": [
    "親の平均価値と、展開済みの兄弟の訪問数つき平均価値を求める",
    "未展開の手ごとに、network 推定（必要な方式の時だけ value を呼ぶ）から初期 Q を作り、未訪問の点数を求める",
    "展開済みの子の PUCT 点数の最大と比べ、未展開の最大の方が大きい時だけその手の添字を返す（同点は子を選ぶ）"
  ],
  "引数": {
    "config": "探索の設定（unvisited_q・exploration_c・conservative_margin・value を使う）",
    "tree": "木（子の統計を読む）",
    "node": "親ノードの ID",
    "board": "親の局面",
    "side": "親の手番",
    "legal": "親の合法手",
    "priors": "合法手ごとの事前分布",
    "value_evaluations": "value 関数を呼んだ回数の計測"
  },
  "戻り値": { "optional<size_t>": "展開する合法手の添字。空なら展開済みの子へ降りる" },
  "補足": ["unvisited_q が空の時は呼ばない（従来の pick_expansion を使う）"]
}
*/
std::optional<std::size_t> pick_unvisited_expansion(
    const TunedTreeConfig& config,
    const PureTree& tree,
    PureTreeNodeId node,
    const Board& board,
    Player side,
    const std::vector<Position>& legal,
    const std::vector<double>& priors,
    std::uint64_t& value_evaluations) {
    const PureTreeNode& current = tree.node(node);
    const std::uint64_t parent_visits = current.stats.visits;
    const double parent_value = mean_value(current.stats);

    // 展開済みの子の最大点数と、兄弟の訪問数つき平均（親の手番側から見た値）
    double best_child_score = -std::numeric_limits<double>::infinity();
    double sibling_sum = 0.0;
    double sibling_weight = 0.0;
    for (const PureTreeEdge& edge : current.children) {
        const PureTreeNode& child = tree.node(edge.child);
        const bool same_side = child.side_to_move == side;
        double prior = 0.0;
        for (std::size_t k = 0; k < legal.size(); ++k) {
            if (legal[k] == edge.move) {
                prior = priors[k];
                break;
            }
        }
        best_child_score = std::max(
            best_child_score,
            puct_score(child.stats, same_side, parent_visits, prior, config));
        const double weight = static_cast<double>(child.stats.visits);
        sibling_sum += weight * parent_perspective_value(child.stats, same_side);
        sibling_weight += weight;
    }
    const double sibling_mean_value = sibling_weight > 0.0 ? sibling_sum / sibling_weight : parent_value;

    // 未展開の手の最大点数（同点は合法手の順序が早い方）
    const UnvisitedQInit init = *config.unvisited_q;
    const bool needs_network = init == UnvisitedQInit::network_value || init == UnvisitedQInit::conservative;
    std::optional<std::size_t> best;
    double best_unvisited_score = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < legal.size(); ++i) {
        bool expanded = false;
        for (const PureTreeEdge& edge : current.children) {
            if (edge.move == legal[i]) {
                expanded = true;
                break;
            }
        }
        if (expanded) {
            continue;
        }
        double network_value = parent_value;
        if (needs_network) {
            const std::optional<double> estimate = network_estimate(config, board, side, legal[i], value_evaluations);
            if (estimate.has_value()) {
                network_value = *estimate;
            }
        }
        const double q = unvisited_q_estimate(
            init, parent_value, sibling_mean_value, network_value, config.conservative_margin);
        const double score = unvisited_puct_score(q, priors[i], parent_visits, config.exploration_c);
        if (!best.has_value() || score > best_unvisited_score) {
            best = i;
            best_unvisited_score = score;
        }
    }
    if (best.has_value() && best_unvisited_score > best_child_score) {
        return best;
    }
    return std::nullopt;
}

}  // namespace

std::uint64_t progressive_playout_limit(const TunedTreeConfig& config) {
    if (config.progressive_schedule.empty()) {
        return config.playout_limit;
    }
    std::uint64_t previous_step = 0;
    for (std::size_t i = 0; i < config.progressive_schedule.size(); ++i) {
        const ProgressiveStage& stage = config.progressive_schedule[i];
        if (stage.playouts == 0) {
            throw std::invalid_argument("progressive_schedule の playouts は 1 以上が必要");
        }
        if (i > 0 && stage.from_step <= previous_step) {
            throw std::invalid_argument("progressive_schedule は from_step の昇順で、重複が無いこと");
        }
        previous_step = stage.from_step;
    }
    // 先頭より前のステップは先頭の段階を使う。届いた段階のうち最後（最大の from_step）を選ぶ
    std::uint64_t limit = config.progressive_schedule.front().playouts;
    for (const ProgressiveStage& stage : config.progressive_schedule) {
        if (stage.from_step <= config.training_step) {
            limit = stage.playouts;
        }
    }
    return limit;
}

double unvisited_q_estimate(
    UnvisitedQInit init,
    double parent_value,
    double sibling_mean,
    double network_value,
    double conservative_margin) noexcept {
    switch (init) {
        case UnvisitedQInit::zero:
            return 0.0;
        case UnvisitedQInit::parent_value:
            return parent_value;
        case UnvisitedQInit::network_value:
            return network_value;
        case UnvisitedQInit::sibling_mean:
            return sibling_mean;
        case UnvisitedQInit::conservative: {
            const double base = std::min(parent_value, network_value);
            const double lowered = base - conservative_margin;
            return lowered > 0.0 ? lowered : 0.0;
        }
    }
    return 0.0;
}

double unvisited_puct_score(double q, double prior, std::uint64_t parent_visits, double exploration_c) noexcept {
    return q + exploration_c * prior * std::sqrt(static_cast<double>(parent_visits));
}

double puct_score(
    const PureTreeStats& child,
    bool child_side_is_parent_side,
    std::uint64_t parent_visits,
    double prior,
    const TunedTreeConfig& config) noexcept {
    if (child.visits == 0) {
        return std::numeric_limits<double>::infinity();
    }
    const double visits = static_cast<double>(child.visits);
    const double ln_parent = parent_visits > 0 ? std::log(static_cast<double>(parent_visits)) : 0.0;
    const double q = parent_perspective_value(child, child_side_is_parent_side);
    const double explore = config.exploration_c * prior *
                           std::sqrt(static_cast<double>(parent_visits)) / (1.0 + visits);
    const double variance = config.variance_weight > 0.0
                                ? config.variance_weight * std::sqrt(value_variance(child) * ln_parent / visits)
                                : 0.0;
    return q + explore + variance;
}

TunedTreeSearchResult run_tuned_tree_search(
    const Board& root_board,
    Player root_side,
    RulesetIdentity rules,
    const TunedTreeConfig& config) {
    // 試行上限は段階表から決める（段階表が空なら playout_limit）
    const std::uint64_t limit = progressive_playout_limit(config);
    if (limit == 0) {
        throw std::invalid_argument("playout_limit は 1 以上が必要");
    }
    if (config.unvisited_q.has_value() &&
        (!std::isfinite(config.conservative_margin) || config.conservative_margin < 0.0 ||
         config.conservative_margin > 1.0)) {
        throw std::invalid_argument("conservative_margin は 0 以上 1 以下が必要");
    }

    TunedTreeSearchResult result;
    PureTree tree(make_position_identity(root_board, root_side, rules));
    const std::vector<Position> root_legal = rules::legal_moves(root_board, root_side);
    if (root_legal.empty()) {
        // 合法手が無い根は探索しない（best_move は空）
        result.tree_text = tree.serialize();
        result.metrics.node_count = tree.node_count();
        return result;
    }

    std::mt19937_64 rng(config.seed);
    TunedTreeMetrics& metrics = result.metrics;
    metrics.effective_playout_limit = limit;

    for (std::uint64_t iteration = 0; iteration < limit; ++iteration) {
        // 選択と展開：未展開の手があれば 1 手展開して止まり、無ければ PUCT で子へ降りる
        PureTreeNodeId node = kPureTreeRootId;
        Board board = root_board;
        std::uint64_t depth = 0;
        while (true) {
            const PureTreeNode& current = tree.node(node);
            const Player side = current.side_to_move;
            const std::vector<Position> legal = rules::legal_moves(board, side);
            if (legal.empty()) {
                // 合法手が無い葉は、そのまま playout（パスを含む）から評価する
                break;
            }
            const std::vector<double> priors = normalized_priors(config, board, side, legal);

            // 未訪問 Q の方式があれば、未展開の手と展開済みの子を同じ点数で比べる。無ければ従来の展開順
            const std::optional<std::size_t> expansion =
                config.unvisited_q.has_value()
                    ? pick_unvisited_expansion(config, tree, node, board, side, legal, priors, metrics.value_evaluations)
                    : pick_expansion(config, current, board, side, legal, priors, metrics.value_evaluations);
            if (expansion.has_value()) {
                const Position move = legal[*expansion];
                Board child_board = board;
                rules::apply_move(child_board, move, side);
                const Player next = rules::has_legal_move(child_board, opponent(side)) ? opponent(side) : side;
                node = tree.add_child(node, move, make_position_identity(child_board, next, rules));
                board = child_board;
                ++metrics.expansions;
                ++depth;
                break;
            }

            // 全手展開済みなので、PUCT が最大の子へ降りる（同点は辺の追加順が早い方）
            std::optional<std::size_t> best_edge;
            PureTreeNodeId best_child = kPureTreeRootId;
            Position best_move{};
            double best_score = -std::numeric_limits<double>::infinity();
            for (std::size_t j = 0; j < current.children.size(); ++j) {
                const PureTreeEdge& edge = current.children[j];
                double prior = 0.0;
                for (std::size_t k = 0; k < legal.size(); ++k) {
                    if (legal[k] == edge.move) {
                        prior = priors[k];
                        break;
                    }
                }
                const PureTreeNode& child = tree.node(edge.child);
                const double score = puct_score(
                    child.stats,
                    child.side_to_move == side,
                    current.stats.visits,
                    prior,
                    config);
                if (!best_edge.has_value() || score > best_score) {
                    best_edge = j;
                    best_score = score;
                    best_child = edge.child;
                    best_move = edge.move;
                }
            }
            rules::apply_move(board, best_move, side);
            node = best_child;
            ++depth;
        }
        if (depth > metrics.max_depth) {
            metrics.max_depth = depth;
        }

        // 葉から一様 playout で終局させ、石差を葉から根まで加える（incremental update）
        const Player leaf_side = tree.node(node).side_to_move;
        const GameResult outcome = playout::run_random_playout(board, leaf_side, rules.variant, rng);
        const std::int64_t diff_black =
            static_cast<std::int64_t>(outcome.black_discs) - static_cast<std::int64_t>(outcome.white_discs);
        tree.record_result(node, diff_black);
        ++metrics.playouts;
    }

    // 根の合法手ごとの成績を集める（合法手の列挙順）
    const Player root_player = tree.node(kPureTreeRootId).side_to_move;
    const std::vector<double> root_priors = normalized_priors(config, root_board, root_player, root_legal);
    for (std::size_t i = 0; i < root_legal.size(); ++i) {
        TunedTreeRootMove entry;
        entry.move = root_legal[i];
        entry.prior = root_priors[i];
        entry.value = 0.5;
        for (const PureTreeEdge& edge : tree.node(kPureTreeRootId).children) {
            if (edge.move != root_legal[i]) {
                continue;
            }
            const PureTreeNode& child = tree.node(edge.child);
            const bool same_side = child.side_to_move == root_player;
            entry.visits = child.stats.visits;
            entry.value = parent_perspective_value(child.stats, same_side);
            entry.variance = value_variance(child.stats);
            break;
        }
        result.root_moves.push_back(entry);
    }

    // 選ぶ手は訪問数が最大のもの（同数なら平均価値、それも同じなら合法手の順序が早い方）
    std::size_t best_index = 0;
    for (std::size_t i = 1; i < result.root_moves.size(); ++i) {
        const TunedTreeRootMove& candidate = result.root_moves[i];
        const TunedTreeRootMove& current_best = result.root_moves[best_index];
        if (candidate.visits > current_best.visits ||
            (candidate.visits == current_best.visits && candidate.value > current_best.value)) {
            best_index = i;
        }
    }
    result.best_move = result.root_moves[best_index].move;

    metrics.root_visits = tree.node(kPureTreeRootId).stats.visits;
    metrics.node_count = tree.node_count();
    result.tree_text = tree.serialize();
    return result;
}

}  // namespace kadoka::othello::tuned_tree
