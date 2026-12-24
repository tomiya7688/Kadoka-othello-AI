#include "kadoka_othello/mcgs.hpp"

#include <cmath>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/playout.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::mcgs {

namespace {

/*
{
  "責務": { "mean_value": "統計から、統計の手番側から見た平均価値（勝ち 1・引き分け 0.5・負け 0）を求める" },
  "引数": { "stats": "値の集計" },
  "戻り値": { "double": "平均価値。試行が無い時は 0.5" }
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
  "責務": { "value_variance": "値の集計から、価値の母分散を求める（価値は 0・0.5・1 の離散値）" },
  "処理": ["E[x^2] = (勝ち + 引き分け/4) / 訪問数 から平均の二乗を引く。誤差で負なら 0 にする"],
  "引数": { "stats": "値の集計" },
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
  "責務": { "parent_perspective_value": "子の値の集計の平均を、親の手番側から見た値へ直す" },
  "引数": {
    "stats": "子の値の集計（子の手番側から見たもの）",
    "same_side": "子の手番が親と同じか（パスの時だけ真）"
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
  "責務": { "edge_puct_score": "親から子への辺の選択点数を返す。Q は子ノードの共有の値、探索項は辺の訪問数を使う" },
  "処理": [
    "辺の訪問数が 0 なら無限大（未訪問の辺を優先する）",
    "Q は子ノードの値の集計から、親の手番側の値へ直す",
    "探索項は c · prior · sqrt(親の訪問数) / (1 + 辺の訪問数)、分散項は Tuned Tree と同じ式で辺の訪問数を使う"
  ],
  "引数": {
    "child": "子ノードの値の集計",
    "same_side": "子の手番が親と同じか",
    "parent_visits": "親ノードの訪問数（値の集計）",
    "edge_visits": "この辺を通った試行数",
    "prior": "この辺の事前分布（正規化後）",
    "config": "探索の設定（exploration_c と variance_weight を使う）"
  },
  "戻り値": { "double": "選択点数。大きいほど選ばれやすい" }
}
*/
double edge_puct_score(
    const PureTreeStats& child,
    bool same_side,
    std::uint64_t parent_visits,
    std::uint64_t edge_visits,
    double prior,
    const McgsConfig& config) noexcept {
    if (edge_visits == 0) {
        return std::numeric_limits<double>::infinity();
    }
    const double visits = static_cast<double>(edge_visits);
    const double ln_parent = parent_visits > 0 ? std::log(static_cast<double>(parent_visits)) : 0.0;
    const double q = parent_perspective_value(child, same_side);
    const double explore = config.exploration_c * prior *
                           std::sqrt(static_cast<double>(parent_visits)) / (1.0 + visits);
    const double variance = config.variance_weight > 0.0
                                ? config.variance_weight * std::sqrt(value_variance(child) * ln_parent / visits)
                                : 0.0;
    return q + explore + variance;
}

/*
{
  "責務": { "normalized_priors": "合法手ごとの事前分布を、合計 1 の値の並びにする" },
  "処理": [
    "prior 関数が無ければ一様分布にする",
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
  "エラー": { "invalid_argument": "prior の長さが合わない、または負・非有限の値を含む時" }
}
*/
std::vector<double> normalized_priors(
    const McgsConfig& config,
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
  "責務": { "transform_for": "局面を正準形へ移す対称変換を求める（対称を使わない時は恒等変換）" },
  "処理": [
    "use_symmetry が偽なら恒等変換を返す",
    "真なら canonicalize_position_identity で正準化し、その時の変換を返す（計算回数を数える）"
  ],
  "引数": {
    "board": "局面の盤面",
    "side": "手番",
    "rules": "勝敗規則",
    "use_symmetry": "対称を使うか",
    "metrics": "計算回数を数える計測値"
  },
  "戻り値": { "BoardSymmetry": "元の盤面から正準形への変換" }
}
*/
BoardSymmetry transform_for(
    const Board& board,
    Player side,
    RulesetIdentity rules,
    bool use_symmetry,
    McgsMetrics& metrics) {
    if (!use_symmetry) {
        return BoardSymmetry::Identity;
    }
    ++metrics.canonicalizations;
    return canonicalize_position_identity(make_position_identity(board, side, rules)).transform_from_raw;
}

/*
{
  "責務": { "keyed_identity": "局面の同一性から、ノード表の鍵（正準形の直列化または盤面そのもの）を作る" },
  "処理": [
    "対称を使う時は正準形の直列化を鍵にする。使わない時は盤面そのものの直列化を鍵にする",
    "手番は同じ局面の判定に入る（盤面が同じでも手番が違えば別の鍵になる）"
  ],
  "引数": {
    "identity": "局面の同一性",
    "use_symmetry": "対称を使うか"
  },
  "戻り値": { "string": "局面の鍵（正確な比較に使う文字列）" }
}
*/
std::string keyed_identity(const PositionIdentity& identity, bool use_symmetry) {
    if (!use_symmetry) {
        return serialize_position_identity(identity);
    }
    return serialize_position_identity(canonicalize_position_identity(identity).canonical);
}

/*
{
  "責務": { "count_stones": "局面の同一性の盤面から石の数（黒と白）を数える" },
  "引数": { "identity": "局面の同一性" },
  "戻り値": { "uint32": "石の数" }
}
*/
std::uint32_t count_stones(const PositionIdentity& identity) {
    std::uint32_t stones = 0;
    for (const char cell : identity.board) {
        if (cell == 'B' || cell == 'W') {
            ++stones;
        }
    }
    return stones;
}

/*
{
  "責務": { "pick_expansion": "未展開の合法手のうち、展開すべき 1 手を選ぶ" },
  "処理": [
    "辺の着手（正準形の座標）と比べ、まだ辺の無い合法手だけを候補にする",
    "value があれば親の手番から見た価値、無ければ 0 で優先度を作る。同点なら prior が大きい方、それも同じなら合法手の順序が早い方"
  ],
  "引数": {
    "config": "探索の設定（value を使う）",
    "edges": "親の既存の辺",
    "board": "親の局面",
    "side": "親の手番",
    "legal": "親の合法手（実際の盤面の座標）",
    "canonical_legal": "合法手を親の正準形の座標へ移したもの（legal と同じ順）",
    "priors": "合法手ごとの事前分布"
  },
  "戻り値": { "optional<size_t>": "選んだ合法手の添字。未展開の手が無ければ空" }
}
*/
std::optional<std::size_t> pick_expansion(
    const McgsConfig& config,
    const std::vector<McgsEdge>& edges,
    const Board& board,
    Player side,
    const std::vector<Position>& legal,
    const std::vector<Position>& canonical_legal,
    const std::vector<double>& priors) {
    std::optional<std::size_t> best;
    double best_value = -std::numeric_limits<double>::infinity();
    double best_prior = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < legal.size(); ++i) {
        bool expanded = false;
        for (const McgsEdge& edge : edges) {
            if (edge.move == canonical_legal[i]) {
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

McgsGraph::McgsGraph(bool merge, std::size_t board_size, RulesetIdentity rules)
    : merge_(merge), board_size_(board_size), rules_(rules) {}

std::pair<NodeId, bool> McgsGraph::intern(const std::string& key, Player side_to_move, std::uint32_t stones) {
    if (merge_) {
        const auto found = index_.find(key);
        if (found != index_.end()) {
            return {found->second, true};
        }
    }
    McgsNode created;
    created.key = key;
    created.side_to_move = side_to_move;
    created.stones = stones;
    nodes_.push_back(std::move(created));
    const NodeId id = static_cast<NodeId>(nodes_.size() - 1);
    if (merge_) {
        index_.emplace(key, id);
    }
    return {id, false};
}

std::size_t McgsGraph::add_edge(NodeId parent, Position move, NodeId child) {
    if (child >= nodes_.size()) {
        throw std::out_of_range("mcgs child id is out of range");
    }
    McgsNode& from = nodes_.at(parent);
    // 辺は必ず石数が 1 増える向きにだけ張る（非循環の前提）
    if (nodes_[child].stones != from.stones + 1) {
        throw std::logic_error("mcgs edge must increase the stone count by one");
    }
    for (std::size_t index = 0; index < from.edges.size(); ++index) {
        if (from.edges[index].move == move) {
            return index;
        }
    }
    from.edges.push_back(McgsEdge{move, child, 0});
    return from.edges.size() - 1;
}

void McgsGraph::record_path(const std::vector<NodeId>& path, std::int64_t final_disc_diff_black, GameVariant variant) {
    // 経路上の全ノードへ、ノードの手番側から見た結果を差分で加える（record_result と同じ向き）
    for (const NodeId id : path) {
        McgsNode& current = nodes_.at(id);
        const int outcome = pure_tree_outcome_for(current.side_to_move, final_disc_diff_black, variant);
        current.stats.visits += 1;
        if (outcome > 0) {
            current.stats.wins += 1;
        } else if (outcome < 0) {
            current.stats.losses += 1;
        } else {
            current.stats.draws += 1;
        }
        const std::int64_t side_diff =
            current.side_to_move == Player::Black ? final_disc_diff_black : -final_disc_diff_black;
        current.stats.final_disc_diff_sum += side_diff;
    }
}

const McgsNode& McgsGraph::node(NodeId id) const {
    return nodes_.at(id);
}

McgsNode& McgsGraph::node_mut(NodeId id) {
    return nodes_.at(id);
}

std::size_t McgsGraph::node_count() const noexcept {
    return nodes_.size();
}

bool McgsGraph::merge_transpositions() const noexcept {
    return merge_;
}

bool McgsGraph::check_invariants(std::string& reason) const {
    // 各ノードの内部の検査と、辺の向き・子の訪問数の検査
    std::vector<std::uint64_t> incoming(nodes_.size(), 0);
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        const McgsNode& current = nodes_[i];
        if (current.stats.visits != current.stats.wins + current.stats.draws + current.stats.losses) {
            reason = "visits が wins + draws + losses と一致しない";
            return false;
        }
        std::uint64_t out_visits = 0;
        for (std::size_t j = 0; j < current.edges.size(); ++j) {
            const McgsEdge& edge = current.edges[j];
            if (edge.child >= nodes_.size()) {
                reason = "辺の子の添字が範囲外";
                return false;
            }
            if (nodes_[edge.child].stones != current.stones + 1) {
                reason = "辺が石数を 1 増やしていない（非循環の前提が崩れている）";
                return false;
            }
            for (std::size_t k = 0; k < j; ++k) {
                if (current.edges[k].move == edge.move) {
                    reason = "同じ親に同じ着手の辺が 2 つある";
                    return false;
                }
            }
            out_visits += edge.visits;
            incoming[edge.child] += edge.visits;
        }
        if (out_visits > current.stats.visits) {
            reason = "辺の訪問数の合計がノードの訪問数を超える";
            return false;
        }
    }
    for (std::size_t i = 1; i < nodes_.size(); ++i) {
        // 根以外は、必ず入ってくる辺の訪問数の合計と訪問数が一致する（多親でも二重に数えない）
        if (incoming[i] != nodes_[i].stats.visits) {
            reason = "子の訪問数が入ってくる辺の訪問数の合計と一致しない";
            return false;
        }
    }
    if (merge_) {
        if (index_.size() != nodes_.size()) {
            reason = "統合時の鍵の数がノード数と一致しない";
            return false;
        }
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            const auto found = index_.find(nodes_[i].key);
            if (found == index_.end() || found->second != i) {
                reason = "同じ鍵のノードが複数ある（統合が崩れている）";
                return false;
            }
        }
    }
    return true;
}

std::size_t McgsGraph::count_shared_nodes() const {
    std::vector<std::size_t> in_degree(nodes_.size(), 0);
    for (const McgsNode& current : nodes_) {
        for (const McgsEdge& edge : current.edges) {
            in_degree[edge.child] += 1;
        }
    }
    std::size_t shared = 0;
    for (const std::size_t degree : in_degree) {
        if (degree >= 2) {
            ++shared;
        }
    }
    return shared;
}

std::size_t McgsGraph::count_edges() const {
    std::size_t total = 0;
    for (const McgsNode& current : nodes_) {
        total += current.edges.size();
    }
    return total;
}

std::size_t McgsGraph::count_pass_edges() const {
    std::size_t total = 0;
    for (const McgsNode& current : nodes_) {
        for (const McgsEdge& edge : current.edges) {
            if (nodes_[edge.child].side_to_move == current.side_to_move) {
                ++total;
            }
        }
    }
    return total;
}

McgsSearchResult run_mcgs_search(
    const Board& root_board,
    Player root_side,
    RulesetIdentity rules,
    const McgsConfig& config) {
    if (config.playout_limit == 0) {
        throw std::invalid_argument("playout_limit は 1 以上が必要");
    }

    McgsSearchResult result;
    McgsMetrics& metrics = result.metrics;
    McgsGraph graph(config.merge_transpositions, root_board.size(), rules);
    const PositionIdentity root_identity = make_position_identity(root_board, root_side, rules);
    const NodeId root = graph.intern(keyed_identity(root_identity, config.use_symmetry),
                                     root_side,
                                     count_stones(root_identity))
                            .first;
    const std::vector<Position> root_legal = rules::legal_moves(root_board, root_side);
    if (root_legal.empty()) {
        // 合法手が無い根は探索しない（best_move は空）
        metrics.node_count = graph.node_count();
        return result;
    }

    std::mt19937_64 rng(config.seed);
    for (std::uint64_t iteration = 0; iteration < config.playout_limit; ++iteration) {
        // 選択と展開：未展開の手があれば 1 手展開して止まり、無ければ PUCT で子へ降りる
        NodeId node = root;
        Board board = root_board;
        std::vector<NodeId> path{root};
        std::uint64_t depth = 0;
        while (true) {
            const Player side = graph.node(node).side_to_move;
            const std::vector<Position> legal = rules::legal_moves(board, side);
            if (legal.empty()) {
                // 合法手が無い葉は、そのまま playout（パスを含む）から評価する
                break;
            }
            const BoardSymmetry transform = transform_for(board, side, rules, config.use_symmetry, metrics);
            std::vector<Position> canonical_legal;
            canonical_legal.reserve(legal.size());
            for (const Position move : legal) {
                canonical_legal.push_back(map_position_under_symmetry(transform, move, board.size()));
            }
            const std::vector<double> priors = normalized_priors(config, board, side, legal);

            const std::optional<std::size_t> expansion = pick_expansion(
                config, graph.node(node).edges, board, side, legal, canonical_legal, priors);
            if (expansion.has_value()) {
                const Position move = legal[*expansion];
                Board child_board = board;
                rules::apply_move(child_board, move, side);
                const Player next = rules::has_legal_move(child_board, opponent(side)) ? opponent(side) : side;
                const PositionIdentity child_identity = make_position_identity(child_board, next, rules);
                const std::string child_key = keyed_identity(child_identity, config.use_symmetry);
                if (config.use_symmetry) {
                    ++metrics.canonicalizations;
                }
                const auto [child, reused] = graph.intern(child_key, next, count_stones(child_identity));
                if (reused) {
                    ++metrics.transposition_hits;
                } else {
                    ++metrics.new_nodes;
                }
                const std::size_t edge_index = graph.add_edge(node, canonical_legal[*expansion], child);
                graph.node_mut(node).edges[edge_index].visits += 1;
                ++metrics.expansions;
                path.push_back(child);
                node = child;
                board = child_board;
                ++depth;
                break;
            }

            // 全手展開済みなので、PUCT が最大の辺へ降りる（同点は辺の追加順が早い方）
            const McgsNode& current = graph.node(node);
            std::optional<std::size_t> best_edge;
            NodeId best_child = root;
            Position best_move{};
            double best_score = -std::numeric_limits<double>::infinity();
            for (std::size_t j = 0; j < current.edges.size(); ++j) {
                const McgsEdge& edge = current.edges[j];
                double prior = 0.0;
                Position raw_move{};
                for (std::size_t k = 0; k < legal.size(); ++k) {
                    if (canonical_legal[k] == edge.move) {
                        prior = priors[k];
                        raw_move = legal[k];
                        break;
                    }
                }
                const McgsNode& child = graph.node(edge.child);
                const double score = edge_puct_score(
                    child.stats,
                    child.side_to_move == side,
                    current.stats.visits,
                    edge.visits,
                    prior,
                    config);
                if (!best_edge.has_value() || score > best_score) {
                    best_edge = j;
                    best_score = score;
                    best_child = edge.child;
                    best_move = raw_move;
                }
            }
            if (!best_edge.has_value()) {
                throw std::logic_error("mcgs: 全手展開済みなのに辺が無い");
            }
            graph.node_mut(node).edges[*best_edge].visits += 1;
            rules::apply_move(board, best_move, side);
            path.push_back(best_child);
            node = best_child;
            ++depth;
        }
        if (depth > metrics.max_depth) {
            metrics.max_depth = depth;
        }

        // 葉から一様 playout で終局させ、経路上の全ノードへ結果を差分で加える
        const Player leaf_side = graph.node(node).side_to_move;
        const GameResult outcome = playout::run_random_playout(board, leaf_side, rules.variant, rng);
        const std::int64_t diff_black =
            static_cast<std::int64_t>(outcome.black_discs) - static_cast<std::int64_t>(outcome.white_discs);
        graph.record_path(path, diff_black, rules.variant);
        ++metrics.playouts;
    }

    // 不変条件を最後に検査する（違反は実験結果を信用できないので例外にする）
    std::string reason;
    if (!graph.check_invariants(reason)) {
        throw std::logic_error("mcgs の不変条件に違反: " + reason);
    }

    // 根の合法手ごとの成績を集める（合法手の列挙順）
    const std::vector<double> root_priors = normalized_priors(config, root_board, root_side, root_legal);
    const BoardSymmetry root_transform = transform_for(root_board, root_side, rules, config.use_symmetry, metrics);
    const McgsNode& root_node = graph.node(root);
    for (std::size_t i = 0; i < root_legal.size(); ++i) {
        tuned_tree::TunedTreeRootMove entry;
        entry.move = root_legal[i];
        entry.prior = root_priors[i];
        entry.value = 0.5;
        const Position canonical_move = map_position_under_symmetry(root_transform, root_legal[i], root_board.size());
        for (const McgsEdge& edge : root_node.edges) {
            if (edge.move != canonical_move) {
                continue;
            }
            const McgsNode& child = graph.node(edge.child);
            entry.visits = edge.visits;
            entry.value = parent_perspective_value(child.stats, child.side_to_move == root_side);
            entry.variance = value_variance(child.stats);
            break;
        }
        result.root_moves.push_back(entry);
    }

    // 選ぶ手は訪問数が最大のもの（同数なら平均価値、それも同じなら合法手の順序が早い方）
    std::size_t best_index = 0;
    for (std::size_t i = 1; i < result.root_moves.size(); ++i) {
        const tuned_tree::TunedTreeRootMove& candidate = result.root_moves[i];
        const tuned_tree::TunedTreeRootMove& current_best = result.root_moves[best_index];
        if (candidate.visits > current_best.visits ||
            (candidate.visits == current_best.visits && candidate.value > current_best.value)) {
            best_index = i;
        }
    }
    result.best_move = result.root_moves[best_index].move;

    metrics.root_visits = root_node.stats.visits;
    metrics.node_count = graph.node_count();
    metrics.edge_count = graph.count_edges();
    metrics.shared_nodes = graph.count_shared_nodes();
    metrics.pass_edges = graph.count_pass_edges();
    return result;
}

}  // namespace kadoka::othello::mcgs
