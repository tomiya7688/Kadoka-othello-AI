#include "kadoka_othello/candidate_verification.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/search_core.hpp"
#include "kadoka_othello/transposition_table.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
namespace cv = kadoka::othello::candidate_verification;
namespace core = kadoka::othello::search_core;

namespace {

/*
{
  "責務": { "initial_board": "指定した一辺の標準の初期局面を作る" },
  "引数": { "size": "盤面の一辺（4・6・8）" },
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
  "責務": { "random_position": "乱数を固定して数手進めた局面を作る（パスは相手番にする）。結果は seed で決まる" },
  "引数": { "size": "盤面の一辺", "seed": "乱数の種", "plies": "進める手数" },
  "戻り値": { "pair<Board, Player>": "盤面と手番" }
}
*/
std::pair<Board, Player> random_position(std::size_t size, std::uint32_t seed, int plies) {
    Board board = initial_board(size);
    Player side = Player::Black;
    std::mt19937 rng(seed);
    for (int i = 0; i < plies; ++i) {
        const auto legal = rules::legal_moves(board, side);
        if (legal.empty()) {
            if (!rules::has_legal_move(board, opponent(side))) break;
            side = opponent(side);
            continue;
        }
        rules::apply_move(board, legal[rng() % legal.size()], side);
        side = opponent(side);
    }
    return {board, side};
}

/*
{
  "責務": { "unlimited_context": "ノード上限も期限も持たない文脈を作る（全体を読み切る基準）" },
  "戻り値": { "SearchContext": "上限なしの文脈" }
}
*/
core::SearchContext unlimited_context() { return {}; }

/*
{
  "責務": { "make_options": "検証の読みの深さと候補の範囲を指定したオプションを作る" },
  "引数": {
    "shallow": "浅い読みの深さ",
    "verify": "検証の読みの深さ",
    "top_k": "検証する候補の数（0 なら全根手）",
    "null_window": "NWS を使うか"
  },
  "戻り値": { "VerificationOptions": "指定どおりのオプション" }
}
*/
cv::VerificationOptions make_options(std::uint32_t shallow, std::uint32_t verify, std::size_t top_k, bool null_window) {
    cv::VerificationOptions options;
    options.shallow_depth = shallow;
    options.verify_depth = verify;
    options.top_k = top_k;
    options.use_null_window = null_window;
    return options;
}

/*
{
  "責務": { "full_value_of": "全窓の根の読みで、指定した手の厳密な値を探す（検査の基準）" },
  "引数": { "reference": "全窓の根の読み", "move": "探す手" },
  "戻り値": { "int": "その手の値。見つからなければ例外" }
}
*/
int full_value_of(const core::SearchResult& reference, Position move) {
    for (const auto& entry : reference.root_moves) {
        if (entry.move == move) return entry.value;
    }
    throw std::runtime_error("move not found in the full-window reference");
}

/*
{
  "責務": { "test_full_window_matches_search_core": "全窓で全根手を検証すると、同じ深さの全窓探索と最善手・値が一致することを検査する" },
  "処理": "6x6 と 8x8 の固定局面で、検証の最善手・各候補の値を全窓探索と照合する"
}
*/
void test_full_window_matches_search_core() {
    const std::size_t sizes[] = {6, 8};
    for (const std::size_t size : sizes) {
        for (std::uint32_t seed = 1; seed <= 3; ++seed) {
            const auto [board, side] = random_position(size, seed, 8);
            const auto reference = core::search_root_fixed_depth(board, side, 3, unlimited_context());
            KADOKA_REQUIRE(reference.is_exact());
            const auto verdict = cv::verify_top_candidates(
                board, side, make_options(3, 3, cv::kAllRootMoves, false), unlimited_context());
            KADOKA_REQUIRE(verdict.is_exact());
            KADOKA_REQUIRE(verdict.shallow_best == reference.best_move);
            KADOKA_REQUIRE(verdict.verified_best == reference.best_move);
            KADOKA_REQUIRE(verdict.candidates.size() == reference.root_moves.size());
            for (const auto& candidate : verdict.candidates) {
                KADOKA_REQUIRE(candidate.exact);
                KADOKA_REQUIRE(candidate.verified_value == full_value_of(reference, candidate.move));
            }
            KADOKA_REQUIRE(verdict.null_window_probes == 0);
        }
    }
}

/*
{
  "責務": { "test_null_window_matches_full_window": "NWS を使っても、最善手と厳密な値は全窓と一致し、上界は真の値以上であることを検査する" },
  "処理": [
    "全窓で全根手を検証した結果と、NWS で全根手を検証した結果を、同じ局面で比べる",
    "厳密な候補の値は全窓の値と一致する",
    "上界の候補は、真の値以上で、最善値以下である"
  ]
}
*/
void test_null_window_matches_full_window() {
    std::size_t bounds_seen = 0;
    const std::size_t sizes[] = {6, 8};
    for (const std::size_t size : sizes) {
        for (std::uint32_t seed = 1; seed <= 4; ++seed) {
            const auto [board, side] = random_position(size, seed, 8);
            const auto reference = core::search_root_fixed_depth(board, side, 3, unlimited_context());
            KADOKA_REQUIRE(reference.is_exact());
            const auto verdict = cv::verify_top_candidates(
                board, side, make_options(3, 3, cv::kAllRootMoves, true), unlimited_context());
            KADOKA_REQUIRE(verdict.is_exact());
            KADOKA_REQUIRE(verdict.verified_best == reference.best_move);
            KADOKA_REQUIRE(verdict.verified_value == reference.value);
            KADOKA_REQUIRE(verdict.re_searches <= verdict.null_window_probes);
            if (verdict.candidates.size() > 1) KADOKA_REQUIRE(verdict.null_window_probes > 0);
            for (const auto& candidate : verdict.candidates) {
                const int truth = full_value_of(reference, candidate.move);
                if (candidate.exact) {
                    KADOKA_REQUIRE(candidate.verified_value == truth);
                } else {
                    ++bounds_seen;
                    KADOKA_REQUIRE(truth <= candidate.verified_value);
                    KADOKA_REQUIRE(candidate.verified_value <= *verdict.verified_value);
                }
            }
        }
    }
    // 上界の経路（NWS で最善を超えない候補）が実際に通ったことを確かめる
    KADOKA_REQUIRE(bounds_seen > 0);
}

/*
{
  "責務": { "test_deeper_verification_matches_deep_full": "浅い読みで並べ、深く検証した最善手・値が、同じ深さの全窓探索と一致することを検査する" },
  "処理": "6x6 の固定局面で、浅さ2・検証深さ4の結果を、深さ4の全窓探索と照合する。浅い最善手は深さ2の全窓探索と一致する"
}
*/
void test_deeper_verification_matches_deep_full() {
    for (std::uint32_t seed = 1; seed <= 3; ++seed) {
        const auto [board, side] = random_position(6, seed, 6);
        const auto shallow_ref = core::search_root_fixed_depth(board, side, 2, unlimited_context());
        const auto deep_ref = core::search_root_fixed_depth(board, side, 4, unlimited_context());
        KADOKA_REQUIRE(deep_ref.is_exact());
        const auto verdict = cv::verify_top_candidates(
            board, side, make_options(2, 4, cv::kAllRootMoves, true), unlimited_context());
        KADOKA_REQUIRE(verdict.is_exact());
        KADOKA_REQUIRE(verdict.shallow_best == shallow_ref.best_move);
        // 同点の深い最善手は浅い並びの先の手になりうるので、手は「深い全窓の最善値を持つ手」かで検査する
        KADOKA_REQUIRE(verdict.verified_best.has_value());
        KADOKA_REQUIRE(full_value_of(deep_ref, *verdict.verified_best) == deep_ref.value);
        KADOKA_REQUIRE(verdict.verified_value == deep_ref.value);
        KADOKA_REQUIRE(verdict.same_best == (verdict.verified_best == shallow_ref.best_move));
        KADOKA_REQUIRE(verdict.value_shift.has_value());
        KADOKA_REQUIRE(*verdict.value_shift == *verdict.verified_value - full_value_of(shallow_ref, *verdict.verified_best));
    }
}

/*
{
  "責務": { "test_top_k_limits_candidates": "top_k で検証する候補の数が決まり、1件なら浅い最善手をそのまま検証することを検査する" }
}
*/
void test_top_k_limits_candidates() {
    const auto [board, side] = random_position(6, 2, 8);
    const auto shallow_ref = core::search_root_fixed_depth(board, side, 2, unlimited_context());
    const auto one = cv::verify_top_candidates(board, side, make_options(2, 4, 1, true), unlimited_context());
    KADOKA_REQUIRE(one.is_exact());
    KADOKA_REQUIRE(one.candidates.size() == 1);
    KADOKA_REQUIRE(one.verified_best == shallow_ref.best_move);
    KADOKA_REQUIRE(one.same_best);

    const std::size_t legal = shallow_ref.root_moves.size();
    const auto three = cv::verify_top_candidates(board, side, make_options(2, 4, 3, true), unlimited_context());
    KADOKA_REQUIRE(three.candidates.size() == (legal < 3 ? legal : 3));
    // 候補は浅い値の大きい順に並ぶ
    for (std::size_t i = 1; i < three.candidates.size(); ++i) {
        KADOKA_REQUIRE(three.candidates[i - 1].shallow_value >= three.candidates[i].shallow_value);
    }
    const auto all = cv::verify_top_candidates(board, side, make_options(2, 4, cv::kAllRootMoves, true), unlimited_context());
    KADOKA_REQUIRE(all.candidates.size() == legal);
}

/*
{
  "責務": { "test_pass_terminal_and_forced": "パス・終局では候補無しの完了を、合法手1つでは手を1つだけ検証することを検査する" }
}
*/
void test_pass_terminal_and_forced() {
    // 4x4: 黒は (0,0) に打てず、白は打てる（黒が1手も打てない局面）
    Board pass_board(4);
    for (std::size_t r = 0; r < 4; ++r) {
        for (std::size_t c = 0; c < 4; ++c) pass_board.set(Position{r, c}, Cell::White);
    }
    pass_board.set(Position{0, 0}, Cell::Empty);
    pass_board.set(Position{0, 1}, Cell::Black);

    const auto pass = cv::verify_top_candidates(pass_board, Player::Black, make_options(2, 3, 0, true), unlimited_context());
    KADOKA_REQUIRE(pass.is_exact());
    KADOKA_REQUIRE(pass.candidates.empty());
    KADOKA_REQUIRE(!pass.verified_best.has_value());
    KADOKA_REQUIRE(!pass.shallow_best.has_value());

    // 同じ局面で白番にすると、白の合法手は (0,0) の1手だけ
    const auto forced = cv::verify_top_candidates(pass_board, Player::White, make_options(2, 3, 0, true), unlimited_context());
    KADOKA_REQUIRE(forced.is_exact());
    KADOKA_REQUIRE(forced.candidates.size() == 1);
    KADOKA_REQUIRE(forced.verified_best == (Position{0, 0}));

    // 盤面が全部埋まっていれば終局。候補は無い
    Board full_board(4);
    for (std::size_t r = 0; r < 4; ++r) {
        for (std::size_t c = 0; c < 4; ++c) full_board.set(Position{r, c}, Cell::Black);
    }
    const auto terminal = cv::verify_top_candidates(full_board, Player::Black, make_options(2, 3, 0, true), unlimited_context());
    KADOKA_REQUIRE(terminal.is_exact());
    KADOKA_REQUIRE(terminal.candidates.empty());
    KADOKA_REQUIRE(!terminal.verified_best.has_value());
}

/*
{
  "責務": { "test_node_limit_keeps_no_partial": "検証の途中でノード上限に達したら、部分的な最善手を残さないことを検査する" },
  "処理": [
    "浅い読みがちょうど完了する上限を、浅い読みのノード数から求める",
    "同じ上限で深く検証すると、検証は上限で止まり、最善手・候補は空になる"
  ]
}
*/
void test_node_limit_keeps_no_partial() {
    const auto [board, side] = random_position(6, 1, 6);
    const auto shallow_ref = core::search_root_fixed_depth(board, side, 2, unlimited_context());
    KADOKA_REQUIRE(shallow_ref.is_exact());

    core::SearchContext limited;
    limited.budget.max_nodes = shallow_ref.nodes;
    const auto verdict = cv::verify_top_candidates(board, side, make_options(2, 4, cv::kAllRootMoves, true), limited);
    KADOKA_REQUIRE(verdict.status == CompletionStatus::NodeLimit);
    KADOKA_REQUIRE(!verdict.is_exact());
    KADOKA_REQUIRE(!verdict.verified_best.has_value());
    KADOKA_REQUIRE(!verdict.verified_value.has_value());
    KADOKA_REQUIRE(verdict.candidates.empty());
    // 浅い読みは完了しているので、その結果は残る
    KADOKA_REQUIRE(verdict.shallow_best == shallow_ref.best_move);
}

/*
{
  "責務": { "test_repeatable_and_table_safe": "同じ入力なら結果は同じで、置換表を使っても最善手と値は変わらないことを検査する" }
}
*/
void test_repeatable_and_table_safe() {
    const auto [board, side] = random_position(8, 3, 10);
    const auto options = make_options(2, 3, 4, true);
    const auto first = cv::verify_top_candidates(board, side, options, unlimited_context());
    const auto second = cv::verify_top_candidates(board, side, options, unlimited_context());
    KADOKA_REQUIRE(first.verified_best == second.verified_best);
    KADOKA_REQUIRE(first.verified_value == second.verified_value);
    KADOKA_REQUIRE(first.nodes == second.nodes);
    KADOKA_REQUIRE(first.candidates.size() == second.candidates.size());

    TranspositionTable table(1 << 14);
    const auto cached = cv::verify_top_candidates(board, side, options, unlimited_context(), &table);
    KADOKA_REQUIRE(cached.is_exact());
    KADOKA_REQUIRE(cached.verified_best == first.verified_best);
    KADOKA_REQUIRE(cached.verified_value == first.verified_value);
}

/*
{
  "責務": { "test_cancelled_context_is_not_exact": "キャンセル済みの文脈では何も読まず、検証の結果を完了として返さないことを検査する" }
}
*/
void test_cancelled_context_is_not_exact() {
    const auto [board, side] = random_position(6, 1, 6);
    core::SearchContext cancelled;
    cancelled.deadline.cancelled = true;
    const auto verdict = cv::verify_top_candidates(board, side, make_options(2, 4, cv::kAllRootMoves, true), cancelled);
    KADOKA_REQUIRE(!verdict.is_exact());
    KADOKA_REQUIRE(verdict.status == CompletionStatus::Cancelled);
    KADOKA_REQUIRE(!verdict.verified_best.has_value());
    KADOKA_REQUIRE(verdict.candidates.empty());
}

/*
{
  "責務": { "test_invalid_depth_throws": "読みの深さに0を渡すと、不正な入力として例外を投げることを検査する" }
}
*/
void test_invalid_depth_throws() {
    const auto [board, side] = random_position(6, 1, 4);
    bool thrown = false;
    try {
        static_cast<void>(cv::verify_top_candidates(board, side, make_options(0, 3, 1, true), unlimited_context()));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

}  // namespace

int main() {
    test_full_window_matches_search_core();
    test_null_window_matches_full_window();
    test_deeper_verification_matches_deep_full();
    test_top_k_limits_candidates();
    test_pass_terminal_and_forced();
    test_node_limit_keeps_no_partial();
    test_repeatable_and_table_safe();
    test_cancelled_context_is_not_exact();
    test_invalid_depth_throws();
    return 0;
}
