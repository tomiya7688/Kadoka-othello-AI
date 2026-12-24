#include "kadoka_othello/tuned_tree.hpp"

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
    "priors": "合法手ごとの事前分布"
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
    const std::vector<double>& priors) {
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

}  // namespace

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
    if (config.playout_limit == 0) {
        throw std::invalid_argument("playout_limit は 1 以上が必要");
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

    for (std::uint64_t iteration = 0; iteration < config.playout_limit; ++iteration) {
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

            const std::optional<std::size_t> expansion = pick_expansion(config, current, board, side, legal, priors);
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
