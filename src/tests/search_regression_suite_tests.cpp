// 探索の回帰 suite（Issue #186）。
// 固定の小さい合成局面で、探索どうしの一致（cross-engine）・決定性・診断項目の形を検査する。
// 既存の search_core / strong_search / transposition_table のテストとは重複させず、
// 「同じ局面を複数の探索経路で読んだ時の一致」と「診断 schema」だけを検査する。

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/search_core.hpp"
#include "kadoka_othello/strong_search.hpp"
#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/transposition_table.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
namespace core = kadoka::othello::search_core;
namespace strong = kadoka::othello::strong_search;

namespace {

// 窓の両端に使う十分大きい値（全窓）
constexpr int kFullWindow = 1000000000;

/*
{
  "責務": { "Fixture": "検査対象の固定局面。名前・盤面・手番を持つ" },
  "フィールド": {
    "name": "CI のログに出す局面の名前",
    "board": "盤面（合成の局面のみ）",
    "side": "手番"
  }
}
*/
struct Fixture {
    std::string name;
    Board board;
    Player side{Player::Black};
};

/*
{
  "責務": { "initial_board": "指定した一辺の標準の初期局面を作る" },
  "引数": { "size": "盤面の一辺（偶数）" },
  "戻り値": { "Board": "中央4マスに石を置いた盤面" }
}
*/
Board initial_board(std::size_t size) {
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
  "責務": { "play_seeded": "乱数の種を固定して指定手数だけ進めた局面を作る（合法手が無い時は手番だけ交代する）" },
  "処理": [
    "手番に合法手があれば乱数で1手選んで打つ",
    "合法手が無ければ何も打たずに手番を交代する（パス）",
    "同じ種と手数なら必ず同じ局面になる"
  ],
  "引数": { "size": "盤面の一辺", "seed": "乱数の種", "plies": "進める回数（パスも1回に数える）" },
  "戻り値": { "pair<Board, Player>": "進めた後の盤面と手番" }
}
*/
std::pair<Board, Player> play_seeded(std::size_t size, std::uint32_t seed, int plies) {
    Board board = initial_board(size);
    Player side = Player::Black;
    std::mt19937 rng(seed);
    for (int i = 0; i < plies; ++i) {
        const auto legal = rules::legal_moves(board, side);
        if (!legal.empty()) {
            rules::apply_move(board, legal[rng() % legal.size()], side);
        }
        side = opponent(side);
    }
    return {board, side};
}

/*
{
  "責務": { "empties_of": "盤面の空きマスの数を数える" },
  "引数": { "board": "盤面" },
  "戻り値": { "size_t": "Empty のマス数" }
}
*/
std::size_t empties_of(const Board& board) {
    const std::size_t n = board.size();
    return n * n - board.count(Cell::Black) - board.count(Cell::White);
}

/*
{
  "責務": { "naive_minimax": "枝刈りも置換表もない全探索で、手番側視点の固定深さの値を求める（検査の基準）" },
  "処理": [
    "手番に合法手が無ければ、直前もパスか相手も打てない時は石数差×終局係数で終局とし、そうでなければ相手番として読んで符号を反転する",
    "深さ0なら重み付き盤評価を返す",
    "それ以外は全合法手の最大値を返す"
  ],
  "引数": {
    "board": "盤面",
    "side": "手番",
    "depth": "残りの深さ",
    "previous_pass": "直前の手がパスだったか"
  },
  "戻り値": { "int": "手番側視点の値" }
}
*/
int naive_minimax(const Board& board, Player side, std::size_t depth, bool previous_pass) {
    const auto legal = rules::legal_moves(board, side);
    if (legal.empty()) {
        if (previous_pass || !rules::has_legal_move(board, opponent(side))) {
            return strong::kTerminalScale *
                (static_cast<int>(board.count(to_cell(side))) -
                 static_cast<int>(board.count(to_cell(opponent(side)))));
        }
        return -naive_minimax(board, opponent(side), depth, true);
    }
    if (depth == 0) return strong::weighted_static_evaluation(board, side);
    int best = -kFullWindow;
    for (const Position move : legal) {
        Board child = board;
        rules::apply_move(child, move, side);
        const int v = -naive_minimax(child, opponent(side), depth - 1, false);
        if (v > best) best = v;
    }
    return best;
}

/*
{
  "責務": { "alpha_beta_value": "strong_search の固定深さ alpha-beta（置換表は任意）で、指定した窓の値を求める" },
  "処理": "上限なしのカウンタで negamax_fixed_depth を呼び、値が返らなければ検査を失敗させる",
  "引数": {
    "board": "盤面",
    "side": "手番",
    "depth": "残りの深さ",
    "alpha": "窓の下限",
    "beta": "窓の上限",
    "table": "置換表。null なら使わない"
  },
  "戻り値": { "int": "窓の下での値（fail-soft の境界値を含む）" },
  "エラー": "上限なしなのに値が返らない時は KADOKA_REQUIRE で失敗する"
}
*/
int alpha_beta_value(
    const Board& board,
    Player side,
    std::size_t depth,
    int alpha,
    int beta,
    TranspositionTable* table) {
    strong::SearchCounter counter;
    const std::optional<int> value =
        strong::negamax_fixed_depth(board, side, depth, alpha, beta, false, counter, nullptr, table);
    KADOKA_REQUIRE(value.has_value());
    return *value;
}

/*
{
  "責務": { "find_fixture": "種と手数を固定して順に探し、述語を満たす最初の局面を固定の検査局面として返す" },
  "処理": "手数を from から to まで、種を1から300まで順に試し、最初に述語が真になった局面を返す（決定的）",
  "引数": {
    "name": "局面の名前",
    "size": "盤面の一辺",
    "plies_from": "探索する手数の下限",
    "plies_to": "探索する手数の上限",
    "pred": "局面を受け取り、採用するなら真を返す述語"
  },
  "戻り値": "見つかった Fixture",
  "エラー": "述語を満たす局面が無ければ KADOKA_REQUIRE で失敗する（fixture の前提が崩れたことを示す）"
}
*/
template <typename Pred>
Fixture find_fixture(
    const std::string& name,
    std::size_t size,
    int plies_from,
    int plies_to,
    Pred pred) {
    for (int plies = plies_from; plies <= plies_to; ++plies) {
        for (std::uint32_t seed = 1; seed <= 300; ++seed) {
            const auto [board, side] = play_seeded(size, seed, plies);
            if (pred(board, side)) return Fixture{name, board, side};
        }
    }
    KADOKA_REQUIRE(false);
    return Fixture{name, initial_board(size), Player::Black};
}

/*
{
  "責務": { "pass_position": "手番だけが打てない局面（パス局面）を固定で作る" },
  "戻り値": { "Fixture": "手番側に合法手が無く、相手には合法手がある6×6の局面" }
}
*/
Fixture pass_position() {
    return find_fixture("pass", 6, 4, 24, [](const Board& board, Player side) {
        return !rules::has_legal_move(board, side) && rules::has_legal_move(board, opponent(side));
    });
}

/*
{
  "責務": { "forced_position": "合法手が1つだけの局面を固定で作る（fast path の検査用）" },
  "戻り値": { "Fixture": "合法手がちょうど1つの6×6の局面" }
}
*/
Fixture forced_position() {
    return find_fixture("forced", 6, 6, 30, [](const Board& board, Player side) {
        return rules::legal_moves(board, side).size() == 1;
    });
}

/*
{
  "責務": { "corner_tactical_position": "角に打てる手を含み、合法手が2つ以上ある8×8の局面を固定で作る" },
  "戻り値": { "Fixture": "角の手を含む8×8の局面" }
}
*/
Fixture corner_tactical_position() {
    return find_fixture("corner tactical", 8, 6, 20, [](const Board& board, Player side) {
        const auto legal = rules::legal_moves(board, side);
        if (legal.size() < 2) return false;
        const std::size_t last = board.size() - 1;
        for (const Position move : legal) {
            const bool corner = (move.row == 0 || move.row == last) && (move.col == 0 || move.col == last);
            if (corner) return true;
        }
        return false;
    });
}

/*
{
  "責務": { "transposition_heavy_position": "置換表を使った探索で、再利用（usable_hits）が1回以上起きる6×6の局面を固定で作る" },
  "戻り値": { "Fixture": "深さ4の探索で置換表の再利用が起きる局面" }
}
*/
Fixture transposition_heavy_position() {
    return find_fixture("transposition-heavy", 6, 8, 24, [](const Board& board, Player side) {
        if (rules::legal_moves(board, side).size() < 2) return false;
        TranspositionTable table(1 << 12);
        (void)core::search_root_fixed_depth(board, side, 4, {}, &table);
        return table.stats().usable_hits > 0;
    });
}

/*
{
  "責務": { "parity_endgame_position": "空きマス数が奇数（5・7・9）の6×6終盤の局面を固定で作る" },
  "戻り値": { "Fixture": "空きマスが奇数で、合法手が2つ以上ある終盤" }
}
*/
Fixture parity_endgame_position() {
    return find_fixture("parity endgame", 6, 22, 28, [](const Board& board, Player side) {
        const std::size_t empties = empties_of(board);
        return empties % 2 == 1 && empties <= 9 && rules::legal_moves(board, side).size() >= 2;
    });
}

/*
{
  "責務": { "exact_endgame_position": "空きマスが6〜8の6×6終盤の局面を固定で作る（残り全部を読める量）" },
  "戻り値": { "Fixture": "空きマスが6〜8で、合法手が1つ以上ある終盤" }
}
*/
Fixture exact_endgame_position() {
    return find_fixture("exact endgame", 6, 24, 27, [](const Board& board, Player side) {
        const std::size_t empties = empties_of(board);
        return empties >= 6 && empties <= 8 && !rules::legal_moves(board, side).empty();
    });
}

/*
{
  "責務": { "check_root_search_agreement": "1つの局面の根を、置換表なし・ありの探索と基準の全探索で読み、値・最善手・根の手の並びが一致し、同じ入力で再現することを検査する" },
  "処理": [
    "置換表なしで固定深さに読み、完了（exact）であることを確認する",
    "新しい置換表を使って同じ深さに読み、値・最善手・根の手ごとの値が置換表なしと一致することを確認する",
    "置換表なしでもう一度読み、値・最善手・ノード数が1回目と同じことを確認する（決定性）",
    "根の各手について、全探索・alpha-beta（置換表なし・あり）の値が一致することを確認する"
  ],
  "引数": { "fixture": "検査する局面", "depth": "読む深さ" },
  "副作用": "置換表を1つ作って使う（呼び出し側には残らない）",
  "エラー": "不一致があれば KADOKA_REQUIRE で失敗する"
}
*/
void check_root_search_agreement(const Fixture& fixture, std::size_t depth) {
    const core::SearchResult plain = core::search_root_fixed_depth(fixture.board, fixture.side, depth, {});
    KADOKA_REQUIRE(plain.is_exact());

    TranspositionTable table(1 << 14);
    const core::SearchResult cached =
        core::search_root_fixed_depth(fixture.board, fixture.side, depth, {}, &table);
    KADOKA_REQUIRE(cached.is_exact());
    KADOKA_REQUIRE(cached.value == plain.value);
    KADOKA_REQUIRE(cached.best_move == plain.best_move);
    KADOKA_REQUIRE(cached.root_moves.size() == plain.root_moves.size());
    for (std::size_t i = 0; i < plain.root_moves.size(); ++i) {
        KADOKA_REQUIRE(cached.root_moves[i].move == plain.root_moves[i].move);
        KADOKA_REQUIRE(cached.root_moves[i].value == plain.root_moves[i].value);
    }

    // 決定性: 同じ入力・同じ設定で、値・最善手・ノード数が再現する
    const core::SearchResult again = core::search_root_fixed_depth(fixture.board, fixture.side, depth, {});
    KADOKA_REQUIRE(again.value == plain.value);
    KADOKA_REQUIRE(again.best_move == plain.best_move);
    KADOKA_REQUIRE(again.nodes == plain.nodes);

    // 根の各手: 基準の全探索と alpha-beta（置換表なし・あり）が一致する
    const auto legal = rules::legal_moves(fixture.board, fixture.side);
    if (legal.empty() || depth == 0) return;
    if (legal.size() == 1 && plain.forced) return;
    KADOKA_REQUIRE(plain.root_moves.size() == legal.size());
    for (const core::RootMoveResult& root : plain.root_moves) {
        Board child = fixture.board;
        rules::apply_move(child, root.move, fixture.side);
        const Player next = opponent(fixture.side);
        const int expected = -naive_minimax(child, next, depth - 1, false);
        KADOKA_REQUIRE(root.value == expected);
        KADOKA_REQUIRE(-alpha_beta_value(child, next, depth - 1, -kFullWindow, kFullWindow, nullptr) == expected);
        KADOKA_REQUIRE(-alpha_beta_value(child, next, depth - 1, -kFullWindow, kFullWindow, &table) == expected);
    }
}

/*
{
  "責務": { "check_window_behaviour": "根の各手の値について、窓の内側では正確な値を返し、窓の外側では境界の向きを守ることを検査する" },
  "処理": [
    "窓が値を含むなら、返る値は正確な値と一致する",
    "窓が値より上なら（fail-low）、返る値は窓の下限以下になる",
    "窓が値より下なら（fail-high）、返る値は窓の上限以上になる"
  ],
  "引数": { "fixture": "検査する局面", "depth": "根から読む深さ（1以上）" },
  "エラー": "境界の向きが崩れれば KADOKA_REQUIRE で失敗する"
}
*/
void check_window_behaviour(const Fixture& fixture, std::size_t depth) {
    const auto legal = rules::legal_moves(fixture.board, fixture.side);
    for (const Position move : legal) {
        Board child = fixture.board;
        rules::apply_move(child, move, fixture.side);
        const Player next = opponent(fixture.side);
        // 子の手番から見た値
        const int w = alpha_beta_value(child, next, depth - 1, -kFullWindow, kFullWindow, nullptr);
        // 値を含む窓: 正確な値
        KADOKA_REQUIRE(alpha_beta_value(child, next, depth - 1, w - 1, w + 1, nullptr) == w);
        // 値より上の窓（fail-low）: 返る値は下限以下
        KADOKA_REQUIRE(alpha_beta_value(child, next, depth - 1, w + 1, w + 2, nullptr) <= w + 1);
        // 値より下の窓（fail-high）: 返る値は上限以上
        KADOKA_REQUIRE(alpha_beta_value(child, next, depth - 1, w - 2, w - 1, nullptr) >= w - 1);
    }
}

/*
{
  "責務": { "check_diagnostics_schema": "完了した探索結果の診断項目が、規定の形（状態・深さ・値・手・フラグ・ノード数・PV・置換表統計）を満たすことを検査する" },
  "引数": {
    "fixture": "検査する局面",
    "depth": "読んだ深さ",
    "result": "探索結果",
    "table": "置換表。使わなかった時は null"
  },
  "エラー": "項目の形が崩れていれば KADOKA_REQUIRE で失敗する"
}
*/
void check_diagnostics_schema(
    const Fixture& fixture,
    std::size_t depth,
    const core::SearchResult& result,
    const TranspositionTable* table) {
    const auto legal = rules::legal_moves(fixture.board, fixture.side);
    const bool none = legal.empty();
    const bool opp_has = rules::has_legal_move(fixture.board, opponent(fixture.side));

    KADOKA_REQUIRE(result.status == CompletionStatus::Complete);
    KADOKA_REQUIRE(result.is_exact());
    KADOKA_REQUIRE(result.depth == depth);
    KADOKA_REQUIRE(result.value.has_value());
    KADOKA_REQUIRE(result.nodes > 0);
    KADOKA_REQUIRE(result.forced == (legal.size() == 1));
    KADOKA_REQUIRE(result.passed == (none && opp_has));
    KADOKA_REQUIRE(result.terminal == (none && !opp_has));
    // 手が決まる時は best_move が入り、パス・終局の時は空
    if (!none) {
        KADOKA_REQUIRE(result.best_move.has_value());
    } else {
        KADOKA_REQUIRE(!result.best_move.has_value());
    }
    // 根の手の値は、PV の長さが深さを超えない
    for (const core::RootMoveResult& root : result.root_moves) {
        KADOKA_REQUIRE(root.pv.size() <= depth);
    }
    // 置換表の統計は 再利用 ⊆ 参照・打ち切り ⊆ 再利用 の関係を守る
    if (table != nullptr) {
        const TranspositionStats& s = table->stats();
        KADOKA_REQUIRE(s.probes >= s.hits);
        KADOKA_REQUIRE(s.hits >= s.usable_hits);
        KADOKA_REQUIRE(s.usable_hits >= s.cutoffs);
    }
}

/*
{
  "責務": { "check_incomplete_schema": "上限で打ち切った探索が、exact として扱われず値・最善手を出さないことを検査する" },
  "引数": { "board": "盤面", "side": "手番" },
  "エラー": "打ち切りの結果が完了扱いになれば KADOKA_REQUIRE で失敗する"
}
*/
void check_incomplete_schema(const Board& board, Player side) {
    core::SearchContext ctx;
    ctx.budget.max_nodes = 0;
    const core::SearchResult none = core::search_root_fixed_depth(board, side, 3, ctx);
    KADOKA_REQUIRE(none.status == CompletionStatus::NodeLimit);
    KADOKA_REQUIRE(!none.is_exact());
    KADOKA_REQUIRE(!none.value.has_value());
    KADOKA_REQUIRE(!none.best_move.has_value());
    KADOKA_REQUIRE(none.root_moves.empty());
    KADOKA_REQUIRE(none.nodes == 0);
}

/*
{
  "責務": { "make_state": "盤面と手番から反復深化探索の入力（CoreState）を作る" },
  "引数": { "board": "盤面", "side": "手番" },
  "戻り値": { "CoreState": "その局面の状態" }
}
*/
CoreState make_state(const Board& board, Player side) {
    CoreStateView view;
    view.board = &board;
    view.side_to_move = side;
    return make_core_state(view);
}

/*
{
  "責務": { "check_iterative_trace": "反復深化の各反復が、固定深さの根の探索と値で一致し、同じ入力で同じ trace になることを検査する" },
  "処理": [
    "深さ1から max_depth まで、反復が順に完了していることを確認する",
    "各反復の最善手が合法手であり、その手の根の値が固定深さの根の値と一致することを確認する",
    "同じ入力でもう一度実行し、各反復の深さ・最善手・根の値・ノード数が一致することを確認する"
  ],
  "引数": { "fixture": "検査する局面", "max_depth": "最大の深さ" },
  "エラー": "不一致があれば KADOKA_REQUIRE で失敗する"
}
*/
void check_iterative_trace(const Fixture& fixture, std::uint32_t max_depth) {
    const CoreState state = make_state(fixture.board, fixture.side);
    strong::StrongSearchOptions options;
    options.max_depth = max_depth;
    options.max_nodes = strong::kUnlimitedNodes;
    const StrongSearchTrace trace = strong::run_iterative_deepening(state, options);
    const StrongSearchTrace again = strong::run_iterative_deepening(state, options);

    KADOKA_REQUIRE(trace.iterations.size() == max_depth);
    KADOKA_REQUIRE(again.iterations.size() == trace.iterations.size());
    const auto legal = rules::legal_moves(fixture.board, fixture.side);
    for (std::size_t i = 0; i < trace.iterations.size(); ++i) {
        const StrongSearchTraceIteration& it = trace.iterations[i];
        const StrongSearchTraceIteration& ag = again.iterations[i];
        KADOKA_REQUIRE(it.depth == static_cast<std::uint32_t>(i + 1));
        KADOKA_REQUIRE(it.completed);
        // 決定性: 同じ入力なら同じ反復の結果になる
        KADOKA_REQUIRE(ag.depth == it.depth && ag.best_move == it.best_move);
        KADOKA_REQUIRE(ag.nodes == it.nodes && ag.root_values.size() == it.root_values.size());
        // 最善手は合法手で、固定深さの根の探索の値と一致する
        bool is_legal = false;
        for (const Position move : legal) {
            if (move == it.best_move) is_legal = true;
        }
        KADOKA_REQUIRE(is_legal);
        const core::SearchResult fixed =
            core::search_root_fixed_depth(fixture.board, fixture.side, it.depth, {});
        KADOKA_REQUIRE(fixed.is_exact() && fixed.value.has_value());
        // 反復の根の値の最大は、固定深さの根の値と一致する
        KADOKA_REQUIRE(!it.root_values.empty());
        double best_root = it.root_values.front().value.value;
        for (const StrongSearchRootValue& root : it.root_values) {
            if (root.value.value > best_root) best_root = root.value.value;
        }
        KADOKA_REQUIRE(best_root == static_cast<double>(*fixed.value));
    }
}

// 4・6・8の盤面で、合成の固定局面の根が基準の全探索・alpha-beta・置換表と一致する（cross-engine）
void test_cross_engine_on_fixed_fixtures() {
    const std::vector<Fixture> fixtures = {
        pass_position(),
        forced_position(),
        corner_tactical_position(),
        transposition_heavy_position(),
        parity_endgame_position(),
        exact_endgame_position(),
    };
    for (const Fixture& fixture : fixtures) {
        const std::size_t depth = fixture.name == "exact endgame" ? empties_of(fixture.board) : 3;
        check_root_search_agreement(fixture, depth);
        check_window_behaviour(fixture, depth >= 2 ? 2 : 1);
    }
    // 4×4 と 8×8 の盤でも、同じ形の検査を行う（盤面の一辺を変えても一致する）
    for (const std::size_t size : {4U, 8U}) {
        for (std::uint32_t seed = 1; seed <= 3; ++seed) {
            const auto [board, side] = play_seeded(size, seed, size == 4 ? 4 : 12);
            if (rules::legal_moves(board, side).size() < 2) continue;
            const Fixture fixture{"size " + std::to_string(size), board, side};
            check_root_search_agreement(fixture, size == 4 ? 3 : 2);
            check_window_behaviour(fixture, 2);
        }
    }
}

// pass・double pass（相手番のパスが直前にある終局）は、終局の値として扱われ、パス局面の探索が一致する
void test_pass_and_double_pass_fixtures() {
    const Fixture pass = pass_position();
    const auto legal = rules::legal_moves(pass.board, pass.side);
    KADOKA_REQUIRE(legal.empty());
    const core::SearchResult r = core::search_root_fixed_depth(pass.board, pass.side, 3, {});
    KADOKA_REQUIRE(r.is_exact());
    KADOKA_REQUIRE(r.passed);
    KADOKA_REQUIRE(!r.terminal);
    KADOKA_REQUIRE(!r.best_move.has_value());
    KADOKA_REQUIRE(r.value.has_value());
    KADOKA_REQUIRE(*r.value == -naive_minimax(pass.board, opponent(pass.side), 3, false));

    // 直前もパスの状態（double pass）は、手番側に手があっても終局として石数差を返す
    strong::SearchCounter counter;
    const std::optional<int> term = strong::negamax_fixed_depth(
        pass.board, pass.side, 3, -kFullWindow, kFullWindow, true, counter, nullptr, nullptr);
    KADOKA_REQUIRE(term.has_value());
    KADOKA_REQUIRE(*term == naive_minimax(pass.board, pass.side, 3, true));
}

// 3つの盤面サイズで、同じ入力なら同じ結果（決定性）。上限付きの探索も同じ打ち切り位置で止まる
void test_determinism_on_three_sizes() {
    for (const std::size_t size : {4U, 6U, 8U}) {
        for (std::uint32_t seed = 11; seed <= 13; ++seed) {
            const auto [board, side] = play_seeded(size, seed, size == 4 ? 3 : 10);
            if (rules::legal_moves(board, side).empty()) continue;
            const Fixture fixture{"determinism", board, side};
            check_root_search_agreement(fixture, 2);

            core::SearchContext limited;
            limited.budget.max_nodes = 50;
            const core::SearchResult a = core::search_root_fixed_depth(board, side, 3, limited);
            const core::SearchResult b = core::search_root_fixed_depth(board, side, 3, limited);
            KADOKA_REQUIRE(a.status == b.status);
            KADOKA_REQUIRE(a.nodes == b.nodes);
            KADOKA_REQUIRE(a.root_moves.size() == b.root_moves.size());
            KADOKA_REQUIRE(a.provisional_move == b.provisional_move);
        }
    }
}

// 診断項目の schema: 完了・打ち切り・置換表の統計が、規定の形を満たす
void test_diagnostics_schema() {
    const Fixture fixtures[] = {
        forced_position(),
        corner_tactical_position(),
        transposition_heavy_position(),
    };
    for (const Fixture& fixture : fixtures) {
        const core::SearchResult plain = core::search_root_fixed_depth(fixture.board, fixture.side, 3, {});
        check_diagnostics_schema(fixture, 3, plain, nullptr);

        TranspositionTable table(1 << 12);
        const core::SearchResult cached =
            core::search_root_fixed_depth(fixture.board, fixture.side, 3, {}, &table);
        check_diagnostics_schema(fixture, 3, cached, &table);
        KADOKA_REQUIRE(cached.value == plain.value);
    }
    check_incomplete_schema(corner_tactical_position().board, corner_tactical_position().side);
}

// 反復深化の trace: 固定深さの根の値と一致し、同じ入力で同じ結果になる
void test_iterative_trace_agreement() {
    check_iterative_trace(corner_tactical_position(), 2);
    check_iterative_trace(transposition_heavy_position(), 3);
    const Fixture midgame{"midgame 8x8", play_seeded(8, 7, 14).first, play_seeded(8, 7, 14).second};
    if (!rules::legal_moves(midgame.board, midgame.side).empty()) {
        check_iterative_trace(midgame, 2);
    }
}

// 時間の打ち切り（timeout smoke）: 期限切れは何も読まず Deadline で返り、exact にならない
void test_timeout_smoke() {
    const Fixture fixture = corner_tactical_position();
    const auto t0 = SearchDeadline::Clock::time_point{} + std::chrono::seconds(50);
    core::SearchContext ctx;
    ctx.now_fn = [] { return SearchDeadline::Clock::time_point{} + std::chrono::seconds(50); };
    ctx.deadline.deadline = t0;
    const core::SearchResult r = core::search_root_fixed_depth(fixture.board, fixture.side, 3, ctx);
    KADOKA_REQUIRE(r.status == CompletionStatus::Deadline);
    KADOKA_REQUIRE(!r.is_exact());
    KADOKA_REQUIRE(!r.value.has_value());
    KADOKA_REQUIRE(r.nodes == 0);
}

}  // namespace

int main() {
    test_cross_engine_on_fixed_fixtures();
    test_pass_and_double_pass_fixtures();
    test_determinism_on_three_sizes();
    test_diagnostics_schema();
    test_iterative_trace_agreement();
    test_timeout_smoke();
    return 0;
}
