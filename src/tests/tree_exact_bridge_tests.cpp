#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/bitboard_exact.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/exact_solver.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/pure_tree.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/training_sample.hpp"
#include "kadoka_othello/tree_exact_bridge.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
namespace bridge = kadoka::othello::tree_exact;
namespace exact = kadoka::othello::standard_exact;
namespace bitboard = kadoka::othello::bitboard_exact;

namespace {

// 完全読みの共通のノード上限（合成の小さい局面だけを読むので十分大きい）
constexpr std::uint64_t kBudget = 10000000ULL;

/*
{
  "責務": { "other_player": "手番の相手を返す" },
  "引数": { "side": "手番" },
  "戻り値": { "Player": "相手の手番" },
  "副作用": "なし"
}
*/
Player other_player(Player side) {
    return side == Player::Black ? Player::White : Player::Black;
}

/*
{
  "責務": { "endgame_board": "初期局面から決定的に指し進め、空きマスが target_empties 以下になった局面を作る（合成データ）" },
  "処理": [
    "手番に合法手が無ければ相手番へ移る（両者とも無ければ止める）",
    "合法手のうち、残りの空きマス数を添字にした手を選んで指す（決定的）"
  ],
  "引数": {
    "size": "盤の一辺",
    "target_empties": "この空きマス数以下になったら止める",
    "side": "最初の手番（戻り値の手番は、止めた時点の手番）"
  },
  "戻り値": { "pair<Board, Player>": "作った盤面と、その局面の手番" },
  "副作用": "なし"
}
*/
std::pair<Board, Player> endgame_board(std::size_t size, std::size_t target_empties, Player side) {
    Board board(size);
    board.reset();
    while (board.count(Cell::Empty) > target_empties) {
        std::vector<Position> legal = rules::legal_moves(board, side);
        if (legal.empty()) {
            const Player other = other_player(side);
            if (rules::legal_moves(board, other).empty()) {
                break;
            }
            side = other;
            continue;
        }
        const Position move = legal[board.count(Cell::Empty) % legal.size()];
        rules::apply_move(board, move, side);
        side = other_player(side);
    }
    return {board, side};
}

/*
{
  "責務": { "solve_root_best": "solve_root の結果から、手番側視点の最善の石差を取り出す（合法手が無い時は nullopt）" },
  "引数": { "result": "solve_root の結果" },
  "戻り値": { "optional<int>": "最善の石差。合法手が無い時は空" },
  "副作用": "なし"
}
*/
std::optional<int> solve_root_best(const bitboard::BitboardExactResult& result) {
    std::optional<int> best;
    for (const bitboard::BitboardExactMove& move : result.moves) {
        if (!best.has_value() || move.disc_difference > *best) {
            best = move.disc_difference;
        }
    }
    return best;
}

/*
{
  "責務": { "test_lookup_matches_bitboard_exact": "exact 投入の結果が、ビットボード版の完全読み（solve_root）の最善値と一致する（合成局面）" },
  "処理": [
    "6 と 8 の盤で、空きマス 8 以下の局面を作る（決定的）",
    "手番に合法手がある局面だけ、lookup の石差と solve_root の最善値を比べる"
  ],
  "引数": {},
  "戻り値": { "void": "なし" },
  "副作用": "なし"
}
*/
void test_lookup_matches_bitboard_exact() {
    const exact::BitboardExactSolver solver;
    bridge::TreeExactPolicy policy;
    policy.empty_threshold = 12;
    policy.max_nodes = kBudget;

    std::size_t compared = 0;
    for (const std::size_t size : {6u, 8u}) {
        for (const std::size_t target : {8u, 6u}) {
            const auto [board, side] = endgame_board(size, target, Player::Black);
            if (rules::legal_moves(board, side).empty()) {
                continue;
            }
            const bridge::TreeExactLookup lookup = bridge::lookup_tree_exact(board, side, policy, kBudget, solver);
            KADOKA_REQUIRE(lookup.decision.invest);
            KADOKA_REQUIRE(lookup.exact);
            KADOKA_REQUIRE(lookup.disc_difference.has_value());

            const bitboard::BitboardExactResult direct = bitboard::solve_root(board, side, kBudget);
            KADOKA_REQUIRE(direct.completed);
            KADOKA_REQUIRE(solve_root_best(direct).has_value());
            KADOKA_REQUIRE(*lookup.disc_difference == *solve_root_best(direct));
            KADOKA_REQUIRE(!lookup.best_moves.empty());
            ++compared;
        }
    }
    // 比べた局面が 0 だと一致を確かめたことにならない
    KADOKA_REQUIRE(compared > 0);
}

/*
{
  "責務": { "test_small_root_agrees_with_full_read": "空きマス 4 以下の局面で、solve_small_root の最善値が solve_root と一致し、lookup も同じ値を返す" },
  "引数": {},
  "戻り値": { "void": "なし" },
  "副作用": "なし"
}
*/
void test_small_root_agrees_with_full_read() {
    const exact::BitboardExactSolver solver;
    bridge::TreeExactPolicy policy;
    policy.max_nodes = kBudget;
    for (const std::size_t size : {6u, 8u}) {
        const auto [board, side] = endgame_board(size, 4, Player::White);
        if (rules::legal_moves(board, side).empty()) {
            continue;
        }
        const bitboard::BitboardExactResult small = bitboard::solve_small_root(board, side, kBudget);
        const bitboard::BitboardExactResult full = bitboard::solve_root(board, side, kBudget);
        KADOKA_REQUIRE(small.completed && full.completed);
        KADOKA_REQUIRE(solve_root_best(small) == solve_root_best(full));
        const bridge::TreeExactLookup lookup = bridge::lookup_tree_exact(board, side, policy, kBudget, solver);
        KADOKA_REQUIRE(lookup.exact);
        KADOKA_REQUIRE(*lookup.disc_difference == *solve_root_best(full));
    }
}

/*
{
  "責務": { "test_rejections_keep_reasons": "投入しない時は、理由を残して exact を引かない（盤サイズ・閾値・予算）" },
  "引数": {},
  "戻り値": { "void": "なし" },
  "副作用": "なし"
}
*/
void test_rejections_keep_reasons() {
    const exact::BitboardExactSolver solver;
    bridge::TreeExactPolicy policy;
    policy.max_nodes = kBudget;

    // 一辺 10 は bitboard 版の対象外。exact は引かない
    Board big(10);
    big.reset();
    const bridge::TreeExactLookup big_lookup = bridge::lookup_tree_exact(big, Player::Black, policy, kBudget, solver);
    KADOKA_REQUIRE(!big_lookup.decision.invest);
    KADOKA_REQUIRE(big_lookup.decision.reason == bridge::kReasonBoardTooLargeForBitboard);
    KADOKA_REQUIRE(!big_lookup.exact);

    // 空きマスが閾値より多い局面は投入しない
    Board open(8);
    open.reset();
    policy.empty_threshold = 12;
    const bridge::TreeExactLookup open_lookup = bridge::lookup_tree_exact(open, Player::Black, policy, kBudget, solver);
    KADOKA_REQUIRE(!open_lookup.decision.invest);
    KADOKA_REQUIRE(open_lookup.decision.reason == "empties_above_threshold");
    KADOKA_REQUIRE(!open_lookup.exact);

    // 残り予算が 0 なら投入しない（exact は引かない）
    const auto [board, side] = endgame_board(8, 8, Player::Black);
    const bridge::TreeExactLookup none = bridge::lookup_tree_exact(board, side, policy, 0, solver);
    KADOKA_REQUIRE(!none.exact);
    KADOKA_REQUIRE(!none.decision.invest);
}

/*
{
  "責務": { "test_sample_from_lookup_and_json": "exact の結果から作った学習の例が検査を通り、JSON Lines の 1 行を読み直すと同じ内容になる" },
  "引数": {},
  "戻り値": { "void": "なし" },
  "副作用": "なし"
}
*/
void test_sample_from_lookup_and_json() {
    const exact::BitboardExactSolver solver;
    bridge::TreeExactPolicy policy;
    policy.max_nodes = kBudget;
    const auto [board, side] = endgame_board(8, 8, Player::Black);
    if (rules::legal_moves(board, side).empty()) {
        return;
    }
    const bridge::TreeExactLookup lookup = bridge::lookup_tree_exact(board, side, policy, kBudget, solver);
    const std::optional<TrainingSample> sample = bridge::training_sample_from_exact_lookup(
        lookup, board, side, 40, "pure-tree-node-test", "tree-test");
    KADOKA_REQUIRE(sample.has_value());
    KADOKA_REQUIRE(sample->target_source == TargetSource::Exact);
    KADOKA_REQUIRE(sample->teacher_quality == TeacherQuality::T0Exact);
    KADOKA_REQUIRE(!sample->policy.empty());
    KADOKA_REQUIRE(sample->value.has_value());
    KADOKA_REQUIRE(sample->final_disc_difference.has_value());
    validate_training_sample(*sample);

    // 読み直しても同じ内容になる（記録の往復）
    const std::string line = training_sample_to_json(*sample);
    const TrainingSample back = training_sample_from_json(line);
    KADOKA_REQUIRE(back.label_id == sample->label_id);
    KADOKA_REQUIRE(back.game_id == sample->game_id);
    KADOKA_REQUIRE(back.ply == sample->ply);
    KADOKA_REQUIRE(back.policy.size() == sample->policy.size());
    KADOKA_REQUIRE(back.final_disc_difference == sample->final_disc_difference);
    KADOKA_REQUIRE(back.value == sample->value);
}

/*
{
  "責務": { "test_handoff_without_exact_gives_no_sample": "exact が引けない時（投入しない・打ち切り）は学習の例を作らない" },
  "引数": {},
  "戻り値": { "void": "なし" },
  "副作用": "なし"
}
*/
void test_handoff_without_exact_gives_no_sample() {
    const exact::BitboardExactSolver solver;
    bridge::TreeExactPolicy policy;
    const auto [board, side] = endgame_board(8, 8, Player::Black);
    const bridge::TreeExactLookup lookup = bridge::lookup_tree_exact(board, side, policy, 0, solver);
    KADOKA_REQUIRE(!lookup.exact);
    KADOKA_REQUIRE(!bridge::training_sample_from_exact_lookup(lookup, board, side, 0, "x", "y").has_value());
}

/*
{
  "責務": { "build_endgame_tree": "終盤の局面を根に、合法手ごとの子を 1 段だけ持つ Pure Tree を作る（合成データ・各子に 1 対局の結果を加える）" },
  "引数": {
    "board": "根の盤面",
    "side": "根の手番"
  },
  "戻り値": { "PureTree": "作った木" },
  "副作用": "なし"
}
*/
PureTree build_endgame_tree(const Board& board, Player side) {
    const RulesetIdentity rules{};
    PureTree tree(make_position_identity(board, side, rules));
    const std::vector<Position> legal = rules::legal_moves(board, side);
    for (const Position move : legal) {
        Board child = board;
        rules::apply_move(child, move, side);
        const PureTreeNodeId id = tree.add_child(kPureTreeRootId, move, make_position_identity(child, other_player(side), rules));
        tree.record_result(id, 2);
    }
    return tree;
}

/*
{
  "責務": { "test_collect_is_deterministic_and_matches_jsonl": "木の終盤のノードから exact の学習の例を集め、同じ入力なら同じ結果になり、JSON Lines が例と 1 対 1 に対応する" },
  "引数": {},
  "戻り値": { "void": "なし" },
  "副作用": "なし"
}
*/
void test_collect_is_deterministic_and_matches_jsonl() {
    const exact::BitboardExactSolver solver;
    const auto [board, side] = endgame_board(6, 10, Player::Black);
    if (rules::legal_moves(board, side).empty()) {
        return;
    }
    const PureTree tree = build_endgame_tree(board, side);

    bridge::TreeExactPolicy policy;
    policy.empty_threshold = 12;
    policy.max_nodes = kBudget;
    policy.budget_nodes = kBudget;

    const bridge::TreeExactCollectResult first = bridge::collect_tree_exact_samples(tree, board, side, policy, solver, "tree-test");
    const bridge::TreeExactCollectResult second = bridge::collect_tree_exact_samples(tree, board, side, policy, solver, "tree-test");

    // 根と子の全ノードを走査し、盤面は全て 12 以下の空きマスなので投入の対象になる
    KADOKA_REQUIRE(first.report.nodes_seen == tree.node_count());
    KADOKA_REQUIRE(first.report.candidates == tree.node_count());
    KADOKA_REQUIRE(first.report.skipped_by_threshold == 0);
    KADOKA_REQUIRE(first.report.exact_hits == first.samples.size());
    KADOKA_REQUIRE(!first.samples.empty());

    // 同じ入力なら結果は一致する
    KADOKA_REQUIRE(first.samples.size() == second.samples.size());
    for (std::size_t i = 0; i < first.samples.size(); ++i) {
        KADOKA_REQUIRE(training_sample_to_json(first.samples[i]) == training_sample_to_json(second.samples[i]));
    }

    // JSON Lines は例と同じ行数になり、各行を読み直せる
    const std::string jsonl = bridge::tree_exact_samples_to_jsonl(first.samples);
    std::size_t lines = 0;
    std::size_t start = 0;
    while (start < jsonl.size()) {
        const std::size_t end = jsonl.find('\n', start);
        KADOKA_REQUIRE(end != std::string::npos);
        const TrainingSample back = training_sample_from_json(jsonl.substr(start, end - start));
        KADOKA_REQUIRE(back.label_id == first.samples[lines].label_id);
        start = end + 1;
        ++lines;
    }
    KADOKA_REQUIRE(lines == first.samples.size());
}

/*
{
  "責務": { "test_collect_respects_budget_and_visits": "訪問数の下限と予算の上限を守り、使い切った後は投入しない" },
  "引数": {},
  "戻り値": { "void": "なし" },
  "副作用": "なし"
}
*/
void test_collect_respects_budget_and_visits() {
    const exact::BitboardExactSolver solver;
    const auto [board, side] = endgame_board(6, 10, Player::Black);
    if (rules::legal_moves(board, side).empty()) {
        return;
    }
    const PureTree tree = build_endgame_tree(board, side);

    // 訪問数の下限を超えるノードが無いなら、何も引かない
    bridge::TreeExactPolicy policy;
    policy.min_visits = 1000000;
    const bridge::TreeExactCollectResult none = bridge::collect_tree_exact_samples(tree, board, side, policy, solver, "t");
    KADOKA_REQUIRE(none.samples.empty());
    KADOKA_REQUIRE(none.report.candidates == 0);

    // 予算が 0 なら対象は数えるが、exact は 1 つも引かない
    policy.min_visits = 1;
    policy.budget_nodes = 0;
    const bridge::TreeExactCollectResult zero = bridge::collect_tree_exact_samples(tree, board, side, policy, solver, "t");
    KADOKA_REQUIRE(zero.samples.empty());
    KADOKA_REQUIRE(zero.report.invested == 0);
    KADOKA_REQUIRE(zero.report.skipped_by_budget == tree.node_count());
    KADOKA_REQUIRE(zero.report.nodes_used == 0);
}

/*
{
  "責務": { "test_root_mismatch_is_rejected": "根の盤面・手番が木と一致しない時は収集せず例外にする" },
  "引数": {},
  "戻り値": { "void": "なし" },
  "副作用": "なし"
}
*/
void test_root_mismatch_is_rejected() {
    const exact::BitboardExactSolver solver;
    const auto [board, side] = endgame_board(6, 10, Player::Black);
    if (rules::legal_moves(board, side).empty()) {
        return;
    }
    const PureTree tree = build_endgame_tree(board, side);
    bridge::TreeExactPolicy policy;
    bool threw_side = false;
    try {
        (void)bridge::collect_tree_exact_samples(tree, board, other_player(side), policy, solver, "t");
    } catch (const std::invalid_argument&) {
        threw_side = true;
    }
    KADOKA_REQUIRE(threw_side);

    bool threw_size = false;
    Board wrong(8);
    wrong.reset();
    try {
        (void)bridge::collect_tree_exact_samples(tree, wrong, side, policy, solver, "t");
    } catch (const std::invalid_argument&) {
        threw_size = true;
    }
    KADOKA_REQUIRE(threw_size);
}

}  // namespace

int main() {
    test_lookup_matches_bitboard_exact();
    test_small_root_agrees_with_full_read();
    test_rejections_keep_reasons();
    test_sample_from_lookup_and_json();
    test_handoff_without_exact_gives_no_sample();
    test_collect_is_deterministic_and_matches_jsonl();
    test_collect_respects_budget_and_visits();
    test_root_mismatch_is_rejected();
    return 0;
}
