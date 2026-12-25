#include "kadoka_othello/tree_exact_bridge.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

#include "kadoka_othello/bitboard_exact.hpp"
#include "kadoka_othello/relabel_internal.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::tree_exact {

namespace {

/*
{
  "責務": { "is_bitboard_size": "盤の一辺が bitboard 版の exact solver で扱える（8 以下）かを判定する" },
  "引数": { "size": "盤の一辺" },
  "戻り値": { "bool": "扱えれば真" },
  "副作用": "なし"
}
*/
bool is_bitboard_size(std::size_t size) noexcept {
    // bitboard 版は 64 マス以内（一辺 8 以下）の盤だけを扱う
    return size <= 8;
}

/*
{
  "責務": { "wdl_value": "手番側視点の WDL を、学習の例の value（-1・0・1）へ写す" },
  "引数": { "wdl": "手番側視点の勝敗引分け" },
  "戻り値": { "double": "勝ちは 1、引き分けは 0、負けは -1" },
  "副作用": "なし"
}
*/
double wdl_value(standard_exact::ExactWdl wdl) noexcept {
    switch (wdl) {
        case standard_exact::ExactWdl::Win:
            return 1.0;
        case standard_exact::ExactWdl::Draw:
            return 0.0;
        case standard_exact::ExactWdl::Loss:
            break;
    }
    return -1.0;
}

/*
{
  "責務": { "replay_node_board": "根からの着手列を再生して、指定したノードの盤面と手番を復元する" },
  "処理": [
    "親の添字をたどって根から対象ノードまでの添字列を作り、根から順に辺の着手を適用する",
    "各辺の着手者は親ノードに保存された手番を使う（パスの有無を木の保存値で決めるため）",
    "合法でない着手を再生したら木と盤面が合わないので例外にする"
  ],
  "引数": {
    "tree": "Pure Tree",
    "root_board": "木の根の盤面",
    "node": "復元するノードの添字"
  },
  "戻り値": { "Board": "そのノードの盤面" },
  "エラー": { "std::invalid_argument": "着手が合法でなく再生できない時" },
  "副作用": "なし（root_board の複製を使う）"
}
*/
Board replay_node_board(const PureTree& tree, const Board& root_board, PureTreeNodeId node) {
    // 根から対象ノードまでの添字列を、親をたどって作る
    std::vector<PureTreeNodeId> chain;
    for (PureTreeNodeId cursor = node; cursor != kPureTreeRootId; cursor = tree.node(cursor).parent) {
        chain.push_back(cursor);
    }
    chain.push_back(kPureTreeRootId);
    std::reverse(chain.begin(), chain.end());

    Board board = root_board;
    for (std::size_t step = 1; step < chain.size(); ++step) {
        // 辺の着手者は親ノードの手番（木に保存された値）
        const PureTreeNode& parent = tree.node(chain[step - 1]);
        const PureTreeNode& child = tree.node(chain[step]);
        if (!rules::apply_move(board, child.move_from_parent, parent.side_to_move)) {
            throw std::invalid_argument("木の経路が盤面と合わない（着手が合法でない）");
        }
    }
    return board;
}

/*
{
  "責務": { "count_nonempty": "盤の石の数（黒と白の合計）を数える" },
  "引数": { "board": "数える盤面" },
  "戻り値": { "size_t": "石の数" },
  "副作用": "なし"
}
*/
std::size_t count_nonempty(const Board& board) noexcept {
    return board.count(Cell::Black) + board.count(Cell::White);
}

}  // namespace

TreeExactLookup lookup_tree_exact(
    const Board& board,
    Player side,
    const TreeExactPolicy& policy,
    std::uint64_t remaining_nodes,
    const standard_exact::ExactSolver& solver) {
    TreeExactLookup lookup;

    // bitboard 版が扱えない盤は投入せず、理由だけを残す
    if (!is_bitboard_size(board.size())) {
        lookup.decision.invest = false;
        lookup.decision.reason = kReasonBoardTooLargeForBitboard;
        return lookup;
    }

    // exact_handoff の判定へ渡す特徴（空き・分岐・奇数の空き領域・残り予算）
    ExactHandoffInput input;
    input.board_size = board.size();
    input.empties = board.count(Cell::Empty);
    input.legal_branching = rules::legal_moves(board, side).size();
    input.odd_parity_regions = relabel_internal::count_odd_empty_regions(board);
    input.remaining_nodes = remaining_nodes;
    input.tt_ready = policy.tt_ready;
    input.empty_threshold = policy.empty_threshold;
    lookup.decision = decide_exact_handoff(input);
    if (!lookup.decision.invest) {
        return lookup;
    }

    // 投入する時は最善手集合と合法手ごとの石差を要求する。上限は方針と残り予算の小さい方
    standard_exact::ExactSolveRequest request;
    request.board = board;
    request.side = side;
    request.max_nodes = std::min(policy.max_nodes, remaining_nodes);
    request.want_best_moves = true;
    request.want_move_values = true;
    const standard_exact::ExactSolveResult result = solver.solve(request);

    lookup.exact = result.exact;
    lookup.wdl = result.wdl;
    lookup.disc_difference = result.disc_difference;
    lookup.best_moves = result.best_moves;
    lookup.root_pass = result.root_pass;
    lookup.terminal = result.terminal;
    lookup.nodes = result.nodes;
    // 打ち切りの時は部分結果を exact として残さない
    if (!result.exact) {
        lookup.wdl.reset();
        lookup.disc_difference.reset();
        lookup.best_moves.clear();
    }
    return lookup;
}

std::optional<TrainingSample> training_sample_from_exact_lookup(
    const TreeExactLookup& lookup,
    const Board& board,
    Player side,
    std::size_t ply,
    std::string label_id,
    std::string game_id) {
    if (!lookup.exact || !lookup.wdl.has_value() || !lookup.disc_difference.has_value()) {
        return std::nullopt;
    }

    TrainingSample sample;
    sample.label_id = std::move(label_id);
    sample.game_id = std::move(game_id);
    sample.ply = ply;
    sample.board_size = board.size();
    sample.side_to_move = side;
    sample.target_source = TargetSource::Exact;
    sample.teacher_quality = TeacherQuality::T0Exact;

    // 最善手集合の一様分布を policy にする（pass・終局では最善手が無いので policy は空）
    if (!lookup.best_moves.empty()) {
        const double probability = 1.0 / static_cast<double>(lookup.best_moves.size());
        for (const Position& move : lookup.best_moves) {
            sample.policy.push_back(TrainingPolicyEntry{move, probability});
        }
    }

    sample.value = wdl_value(*lookup.wdl);
    sample.final_disc_difference = *lookup.disc_difference;
    sample.confidence = 1.0;
    sample.sample_weight = 1.0;
    validate_training_sample(sample);
    return sample;
}

TreeExactCollectResult collect_tree_exact_samples(
    const PureTree& tree,
    const Board& root_board,
    Player root_side,
    const TreeExactPolicy& policy,
    const standard_exact::ExactSolver& solver,
    std::string_view game_id) {
    // 根の盤面と手番が木と一致することを確かめる（ずれた木からは学習の例を作らない）
    if (root_board.size() != tree.board_size()) {
        throw std::invalid_argument("根の盤サイズが木と一致しない");
    }
    if (tree.node(kPureTreeRootId).side_to_move != root_side) {
        throw std::invalid_argument("根の手番が木と一致しない");
    }

    TreeExactCollectResult out;
    TreeExactCollectReport& report = out.report;
    std::uint64_t budget_remaining = policy.budget_nodes;

    // 添字の昇順に走査する。木の並びが決まっているので結果は決定的になる
    for (PureTreeNodeId id = 0; id < tree.node_count(); ++id) {
        ++report.nodes_seen;
        const PureTreeNode& node = tree.node(id);
        if (node.stats.visits < policy.min_visits) {
            continue;
        }
        ++report.candidates;

        const Board board = replay_node_board(tree, root_board, id);
        const std::size_t empties = board.count(Cell::Empty);
        if (empties > policy.empty_threshold) {
            ++report.skipped_by_threshold;
            continue;
        }
        if (budget_remaining == 0) {
            ++report.skipped_by_budget;
            continue;
        }

        const TreeExactLookup lookup = lookup_tree_exact(board, node.side_to_move, policy, budget_remaining, solver);
        if (!lookup.decision.invest) {
            ++report.skipped_by_decision;
            continue;
        }
        ++report.invested;
        report.nodes_used += lookup.nodes;
        budget_remaining -= std::min(lookup.nodes, budget_remaining);

        const std::size_t nonempty = count_nonempty(board);
        const std::size_t ply = nonempty >= 4 ? nonempty - 4 : 0;
        std::optional<TrainingSample> sample = training_sample_from_exact_lookup(
            lookup,
            board,
            node.side_to_move,
            ply,
            "pure-tree-node-" + std::to_string(id),
            std::string(game_id));
        if (sample.has_value()) {
            ++report.exact_hits;
            out.samples.push_back(std::move(*sample));
        }
    }
    return out;
}

std::string tree_exact_samples_to_jsonl(const std::vector<TrainingSample>& samples) {
    std::string text;
    for (const TrainingSample& sample : samples) {
        text += training_sample_to_json(sample);
        text += '\n';
    }
    return text;
}

}  // namespace kadoka::othello::tree_exact
