#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/empty_region.hpp"
#include "kadoka_othello/parity_evaluator.hpp"
#include "kadoka_othello/rules.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::parity;
using kadoka::othello::region::EmptyRegionMap;
using kadoka::othello::region::RegionParity;

namespace {

/*
{
  "責務": { "board_from_rows": "8 行の文字列（. 空き・B 黒・W 白）から盤面を作る" }
}
*/
Board board_from_rows(const std::array<std::string, 8>& rows) {
    Board board(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            Cell cell = Cell::Empty;
            if (rows[row][col] == 'B') {
                cell = Cell::Black;
            } else if (rows[row][col] == 'W') {
                cell = Cell::White;
            }
            board.set(Position{row, col}, cell);
        }
    }
    return board;
}

/*
{
  "責務": { "inverted": "盤面の黒と白を入れ替える（色反転の対称性の検査用）" }
}
*/
Board inverted(const Board& board) {
    Board result(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            const Position p{row, col};
            Cell cell = board.at(p);
            if (cell == Cell::Black) {
                cell = Cell::White;
            } else if (cell == Cell::White) {
                cell = Cell::Black;
            }
            result.set(p, cell);
        }
    }
    return result;
}

/*
{
  "責務": { "striped_board": "空きの行が k 本（上から、奇数行は石で埋める）の盤面を作る。各空きの行は独立した領域になる" }
}
*/
Board striped_board(std::size_t k) {
    std::array<std::string, 8> rows;
    for (std::size_t row = 0; row < 8; ++row) {
        const bool empty_row = row % 2 == 0 && row / 2 < k;
        rows[row] = empty_row ? "........" : "WBWBWBWB";
    }
    return board_from_rows(rows);
}

/*
{
  "責務": { "split_board": "黒番で (0,2) に打つと、空き領域 {(0,0),(0,1),(0,2),(1,2)} が 2 つに割れる局面を作る" },
  "補足": ["(0,2) は合法（(0,3) の白を (0,4) の黒で挟む）。(0,5)-(0,7) は奇数の別領域で、(1,5) の白で相手が入れない形にする"]
}
*/
Board split_board() {
    return board_from_rows({
        "...WB...",
        "WW.BWWWB",
        "WBWBWBWB",
        "WBWBWBWB",
        "WBWBWBWB",
        "WBWBWBWB",
        "WBWBWBWB",
        "WBWBWBWB",
    });
}

/*
{
  "責務": { "find_candidate": "候補手の評価を手で探す（無ければ例外）" },
  "引数": { "list": "評価の一覧", "move": "探す手" },
  "戻り値": { "CandidateParity": "見つかった評価への参照" }
}
*/
const CandidateParity& find_candidate(const std::vector<CandidateParity>& list, Position move) {
    for (const CandidateParity& candidate : list) {
        if (candidate.move == move) {
            return candidate;
        }
    }
    throw std::runtime_error("candidate not found");
}

/*
{
  "責務": { "require_throws": "動作が例外を投げることを確認する" },
  "引数": { "action": "確認する動作" }
}
*/
void require_throws(const std::function<void()>& action) {
    bool thrown = false;
    try {
        action();
    } catch (const std::exception&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

/*
{
  "責務": { "near": "2 つの実数がほぼ等しいかを判定する（診断の 6 桁書式を考慮しない比較）" },
  "引数": { "lhs": "左", "rhs": "右" },
  "戻り値": { "bool": "差が 1e-9 以下なら true" }
}
*/
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) <= 1e-9;
}

/*
{
  "責務": { "play_positions": "標準の開始局面から決定的に手を進め、各局面を検査用に集める" },
  "処理": ["合法手の (ply * 7) 番目を選ぶ。手番が無ければ相手へ回す。両者無しで終える"],
  "戻り値": { "vector<Board>": "途中の盤面の列（開始局面を含む）" }
}
*/
std::vector<std::pair<Board, Player>> play_positions(std::size_t max_plies) {
    Board board(8);
    board.set(Position{3, 3}, Cell::White);
    board.set(Position{4, 4}, Cell::White);
    board.set(Position{3, 4}, Cell::Black);
    board.set(Position{4, 3}, Cell::Black);

    std::vector<std::pair<Board, Player>> positions;
    Player side = Player::Black;
    for (std::size_t ply = 0; ply < max_plies; ++ply) {
        std::vector<Position> legal = rules::legal_moves(board, side);
        if (legal.empty()) {
            side = opponent(side);
            legal = rules::legal_moves(board, side);
            if (legal.empty()) {
                break;
            }
        }
        positions.emplace_back(board, side);
        const Position next = legal[(ply * 7) % legal.size()];
        KADOKA_REQUIRE(rules::apply_move(board, next, side));
        side = opponent(side);
    }
    return positions;
}

// ---------------------------------------------------------------------------
// decomposition
// ---------------------------------------------------------------------------

void test_decomposition_single_region() {
    // Board(8) は開始局面なので、全マスを空にした盤面を作る
    const Board empty = board_from_rows({
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
    });
    const EmptyRegionMap map = region::decompose_empty_regions(empty);
    KADOKA_REQUIRE(map.regions.size() == 1);
    KADOKA_REQUIRE(map.regions[0].size == 64);
    KADOKA_REQUIRE(map.regions[0].parity == RegionParity::Even);
    KADOKA_REQUIRE(map.regions[0].contains_corner);
    KADOKA_REQUIRE(map.odd_mask == 0);
    KADOKA_REQUIRE(map.even_mask == ~std::uint64_t{0});
    for (std::size_t i = 0; i < EmptyRegionMap::kSquareCount; ++i) {
        KADOKA_REQUIRE(map.region_of[i] == 0);
    }
}

void test_decomposition_diagonal_touch_is_separate() {
    // (0,0) と (1,1) は斜めにだけ接するので別の領域になる
    const Board board = board_from_rows({
        ".W......",
        "W.......",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
    });
    const EmptyRegionMap map = region::decompose_empty_regions(board);
    KADOKA_REQUIRE(map.regions.size() == 2);
    KADOKA_REQUIRE(region::region_id_at(map, Position{0, 0}) == 0);
    KADOKA_REQUIRE(region::region_id_at(map, Position{1, 1}) == 1);
    KADOKA_REQUIRE(map.regions[0].size == 1);
    KADOKA_REQUIRE(map.regions[0].parity == RegionParity::Odd);
    // (0,2)〜(0,7) も (1,1)〜 と 4 近傍でつながるので、大きい領域は 61 マス
    KADOKA_REQUIRE(map.regions[1].size == 61);
    KADOKA_REQUIRE(map.regions[1].parity == RegionParity::Odd);
    KADOKA_REQUIRE(region::region_id_at(map, Position{0, 1}) == -1);
    KADOKA_REQUIRE(region::region_id_at(map, Position{0, 2}) == 1);
    KADOKA_REQUIRE(region::region_id_at(map, Position{9, 0}) == -1);
}

void test_decomposition_ids_and_members_are_deterministic() {
    const Board board = split_board();
    const EmptyRegionMap first = region::decompose_empty_regions(board);
    const EmptyRegionMap second = region::decompose_empty_regions(board);
    KADOKA_REQUIRE(first.regions.size() == second.regions.size());
    for (std::size_t i = 0; i < first.regions.size(); ++i) {
        KADOKA_REQUIRE(first.regions[i].id == i);
        KADOKA_REQUIRE(first.regions[i].members == second.regions[i].members);
        KADOKA_REQUIRE(first.regions[i].mask == second.regions[i].mask);
        KADOKA_REQUIRE(first.regions[i].size == first.regions[i].members.size());
    }
    // 領域 0 は行優先で最初の空き (0,0) を含む
    KADOKA_REQUIRE(first.regions[0].members.front() == (Position{0, 0}));
    KADOKA_REQUIRE(first.region_of == second.region_of);
}

void test_decomposition_split_by_move() {
    const Board board = split_board();
    const EmptyRegionMap before = region::decompose_empty_regions(board);
    KADOKA_REQUIRE(before.regions.size() == 2);
    KADOKA_REQUIRE(region::sorted_region_sizes(before) == (std::vector<std::size_t>{3, 4}));

    const Position move{0, 2};
    KADOKA_REQUIRE(rules::is_legal_move(board, move, Player::Black));
    const CandidateParity candidate = evaluate_parity_candidate(board, Player::Black, move, ParityConfig{});
    KADOKA_REQUIRE(candidate.entry_region_size == 4);
    KADOKA_REQUIRE(candidate.entry_region_parity == RegionParity::Even);
    // 元の size - 1 = 3 ではなく、割れた後の 3 領域を見る
    KADOKA_REQUIRE(candidate.region_count_after == 3);
    KADOKA_REQUIRE(candidate.region_sizes_after == (std::vector<std::size_t>{1, 2, 3}));
    KADOKA_REQUIRE(candidate.odd_region_count_after == 2);
    KADOKA_REQUIRE(candidate.even_region_count_after == 1);
    KADOKA_REQUIRE(candidate.two_square_region_count == 1);
}

void test_region_counts_one_to_four() {
    for (std::size_t k = 1; k <= 4; ++k) {
        const EmptyRegionMap map = region::decompose_empty_regions(striped_board(k));
        KADOKA_REQUIRE(map.regions.size() == k);
        KADOKA_REQUIRE(region::count_regions_by_parity(map, RegionParity::Even) == k);
        KADOKA_REQUIRE(region::count_regions_by_parity(map, RegionParity::Odd) == 0);
        for (const auto& region : map.regions) {
            KADOKA_REQUIRE(region.size == 8);
        }
    }
}

// ---------------------------------------------------------------------------
// parity
// ---------------------------------------------------------------------------

void test_odd_entry_preferred_over_even_entry() {
    // (0,5) は奇数領域（3 マス）へ入り、(0,2) は偶数領域（4 マス）へ入る
    const Board board = split_board();
    const ParityConfig config{};
    const CandidateParity odd_entry = evaluate_parity_candidate(board, Player::Black, Position{0, 5}, config);
    const CandidateParity even_entry = evaluate_parity_candidate(board, Player::Black, Position{0, 2}, config);
    KADOKA_REQUIRE(odd_entry.entry_region_parity == RegionParity::Odd);
    KADOKA_REQUIRE(even_entry.entry_region_parity == RegionParity::Even);
    KADOKA_REQUIRE(odd_entry.contributions.enter_odd > 0.0);
    KADOKA_REQUIRE(odd_entry.contributions.enter_even == 0.0);
    KADOKA_REQUIRE(even_entry.contributions.enter_even < 0.0);
    KADOKA_REQUIRE(even_entry.contributions.enter_odd == 0.0);
    KADOKA_REQUIRE(odd_entry.parity_score > even_entry.parity_score);
}

void test_even_wait_after_all_even_regions() {
    // (0,2) は奇数領域（3 マス）へ入り、着手後は 2 つの偶数領域だけになる
    const Board board = board_from_rows({
        "...WB..W",
        "WWBBWBWB",
        "WBWBWBWB",
        "WBWBWBWB",
        "WBWBWBWB",
        "WBWBWBWB",
        "WBWBWBWB",
        "WBWBWBWB",
    });
    const CandidateParity candidate = evaluate_parity_candidate(board, Player::Black, Position{0, 2}, ParityConfig{});
    KADOKA_REQUIRE(candidate.entry_region_parity == RegionParity::Odd);
    KADOKA_REQUIRE(candidate.odd_region_count_after == 0);
    KADOKA_REQUIRE(candidate.even_region_count_after == 2);
    KADOKA_REQUIRE(near(candidate.even_control, 1.0));
    KADOKA_REQUIRE(near(candidate.contributions.odd_after, 0.0));
    KADOKA_REQUIRE(near(candidate.reverse_parity_risk, 0.0));
    KADOKA_REQUIRE(near(candidate.parity_confidence, 1.0));
}

void test_even_control_and_two_square_pair() {
    // 分割後は {(0,0),(0,1)}（偶数・2 マス）・{(1,2)}（奇数）・{(0,5),(0,6),(0,7)}（奇数）
    const Board board = split_board();
    const CandidateParity candidate = evaluate_parity_candidate(board, Player::Black, Position{0, 2}, ParityConfig{});
    KADOKA_REQUIRE(candidate.two_square_region_count == 1);
    KADOKA_REQUIRE(near(candidate.even_control, 2.0 / 6.0));
    KADOKA_REQUIRE(candidate.odd_region_count_after == 2);
}

void test_parity_terms_match_the_formula() {
    const Board board = split_board();
    const ParityConfig config{};
    for (const CandidateParity& candidate : evaluate_parity(board, Player::Black, config)) {
        const ParityContributions& c = candidate.contributions;
        const double classic = c.enter_odd + c.enter_even + c.odd_after + c.even_control + c.same_region;
        KADOKA_REQUIRE(near(candidate.classic_parity_score, classic));
        KADOKA_REQUIRE(near(candidate.parity_score, candidate.parity_confidence * classic + c.pass_flip));
        KADOKA_REQUIRE(near(candidate.score.value, candidate.parity_score));
    }
}

void test_select_best_prefers_first_on_tie() {
    std::vector<CandidateParity> list(2);
    list[0].parity_score = 1.0;
    list[1].parity_score = 1.0;
    KADOKA_REQUIRE(select_best_parity_candidate(list) == std::optional<std::size_t>{0});
    list[1].parity_score = 2.0;
    KADOKA_REQUIRE(select_best_parity_candidate(list) == std::optional<std::size_t>{1});
    KADOKA_REQUIRE(!select_best_parity_candidate({}).has_value());
}

void test_phase_gate() {
    const ParityConfig config{};
    KADOKA_REQUIRE(!parity_evaluation_enabled(0.0, config));
    KADOKA_REQUIRE(!parity_evaluation_enabled(0.005, config));
    KADOKA_REQUIRE(parity_evaluation_enabled(0.5, config));
    KADOKA_REQUIRE(parity_evaluation_enabled(1.0, config));
    require_throws([&] { (void)parity_evaluation_enabled(1.5, config); });
    require_throws([&] { (void)parity_evaluation_enabled(std::nan(""), config); });
}

// ---------------------------------------------------------------------------
// pass and reverse parity
// ---------------------------------------------------------------------------

void test_immediate_pass_detected_and_classic_terms_off() {
    // (0,2) で白の合法手が 0 になる。黒は (7,5) へもう一度打てる
    const Board board = board_from_rows({
        "...WB...",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
        "......WB",
    });
    const CandidateParity candidate = evaluate_parity_candidate(board, Player::Black, Position{0, 2}, ParityConfig{});
    KADOKA_REQUIRE(candidate.immediate_pass);
    KADOKA_REQUIRE(near(candidate.pass_effect, 1.0));
    KADOKA_REQUIRE(near(candidate.classic_parity_score, 0.0));
    KADOKA_REQUIRE(near(candidate.contributions.enter_even, 0.0));
    KADOKA_REQUIRE(near(candidate.contributions.odd_after, 0.0));
    // 交互着手の前提を使わず、pass の加点だけが score になる
    KADOKA_REQUIRE(near(candidate.parity_score, ParityConfig{}.weights.pass_flip));
    KADOKA_REQUIRE(candidate.opponent_accessible_region_ids.empty());
}

void test_no_pass_when_opponent_can_reply() {
    const CandidateParity candidate = evaluate_parity_candidate(split_board(), Player::Black, Position{0, 2}, ParityConfig{});
    KADOKA_REQUIRE(!candidate.immediate_pass);
    KADOKA_REQUIRE(near(candidate.pass_effect, 0.0));
    KADOKA_REQUIRE(!candidate.opponent_accessible_region_ids.empty());
}

void test_reverse_parity_from_inaccessible_odd_region() {
    // 白は奇数領域 {(0,5),(0,6),(0,7)} へ入れない（(1,5) が白で、斜めと縦の挟みが成立しない）
    const Board board = board_from_rows({
        "...WB...",
        "WW.BWWWB",
        "WBWBWBWB",
        "WBWBWBWB",
        "WBWBWBWB",
        "WBWBWBWB",
        "WBWBWBWB",
        "WBWBWBWB",
    });
    const CandidateParity candidate = evaluate_parity_candidate(board, Player::Black, Position{0, 2}, ParityConfig{});
    const EmptyRegionMap after_map = region::decompose_empty_regions([&] {
        Board after = board;
        KADOKA_REQUIRE(rules::apply_move(after, Position{0, 2}, Player::Black));
        return after;
    }());
    const int unreachable_id = region::region_id_at(after_map, Position{0, 5});
    KADOKA_REQUIRE(unreachable_id >= 0);
    KADOKA_REQUIRE(!std::binary_search(candidate.opponent_accessible_region_ids.begin(),
                                       candidate.opponent_accessible_region_ids.end(),
                                       static_cast<std::size_t>(unreachable_id)));
    // 奇数領域 2 つのうち 1 つが相手に届かない
    KADOKA_REQUIRE(near(candidate.reverse_parity_risk, 0.5));
    KADOKA_REQUIRE(near(candidate.parity_confidence, 0.5));
    KADOKA_REQUIRE(near(candidate.parity_score, 0.5 * candidate.classic_parity_score));
}

// ---------------------------------------------------------------------------
// reply pairability and diagnostics
// ---------------------------------------------------------------------------

void test_reply_pairability_counts_same_region_replies() {
    // (1,2) へ白が返せる。候補 (0,2) が触れた領域 {(0,0),(0,1)} と {(1,2)} のうち後者への返しが 1 つ
    const CandidateParity candidate = evaluate_parity_candidate(split_board(), Player::Black, Position{0, 2}, ParityConfig{});
    KADOKA_REQUIRE(candidate.reply_pairability >= 1);
    KADOKA_REQUIRE(candidate.small_region_reply_count >= candidate.reply_pairability);
}

void test_invalid_inputs_are_errors() {
    const Board board = split_board();
    require_throws([&] { (void)evaluate_parity_candidate(board, Player::Black, Position{7, 7}, ParityConfig{}); });
    ParityConfig bad{};
    bad.profile_id = "";
    require_throws([&] { validate_parity_config(bad); });
    bad = ParityConfig{};
    bad.profile_id = "bad id";
    require_throws([&] { validate_parity_config(bad); });
    bad = ParityConfig{};
    bad.profile_version = 0;
    require_throws([&] { validate_parity_config(bad); });
    bad = ParityConfig{};
    bad.min_parity_weight = 2.0;
    require_throws([&] { validate_parity_config(bad); });
    bad = ParityConfig{};
    bad.weights.enter_odd = std::numeric_limits<double>::infinity();
    require_throws([&] { validate_parity_config(bad); });
    bad = ParityConfig{};
    bad.weights.reverse_confidence_penalty = 1.5;
    require_throws([&] { validate_parity_config(bad); });
    require_throws([&] { (void)region::decompose_empty_regions(Board(6)); });
}

void test_diagnostics_cover_candidate() {
    const CandidateParity candidate = evaluate_parity_candidate(split_board(), Player::Black, Position{0, 2}, ParityConfig{});
    const std::vector<AIDiagnostic> diagnostics = parity_diagnostics(candidate);
    KADOKA_REQUIRE(diagnostics.size() == 29);
    KADOKA_REQUIRE(diagnostics.front().key == "parity.entry.region_id");
    KADOKA_REQUIRE(diagnostics.back().key == "parity.score");
    bool has_sizes = false;
    bool has_ids = false;
    for (const AIDiagnostic& item : diagnostics) {
        has_sizes = has_sizes || item.key == "parity.region_sizes_after";
        has_ids = has_ids || item.key == "parity.opponent_accessible_region_ids";
    }
    KADOKA_REQUIRE(has_sizes);
    KADOKA_REQUIRE(has_ids);
}

// ---------------------------------------------------------------------------
// safety over played positions
// ---------------------------------------------------------------------------

void test_invariants_over_played_positions() {
    const ParityConfig config{};
    for (const auto& [board, side] : play_positions(40)) {
        const EmptyRegionMap map = region::decompose_empty_regions(board);
        std::size_t empties = 0;
        for (const auto& region : map.regions) {
            empties += region.size;
        }
        KADOKA_REQUIRE(empties == board.count(Cell::Empty));

        const std::vector<CandidateParity> candidates = evaluate_parity(board, side, config);
        KADOKA_REQUIRE(candidates.size() == rules::legal_moves(board, side).size());

        // 色反転の対称性：黒番の評価と、色を入れ替えた白番の評価は同じ
        const std::vector<CandidateParity> mirrored = evaluate_parity(inverted(board), opponent(side), config);
        KADOKA_REQUIRE(mirrored.size() == candidates.size());
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            KADOKA_REQUIRE(std::isfinite(candidates[i].parity_score));
            KADOKA_REQUIRE(candidates[i].entry_region_id < map.regions.size());
            KADOKA_REQUIRE(candidates[i].parity_confidence >= 0.0 && candidates[i].parity_confidence <= 1.0);
            KADOKA_REQUIRE(candidates[i].even_control >= 0.0 && candidates[i].even_control <= 1.0);
            KADOKA_REQUIRE(candidates[i].reverse_parity_risk >= 0.0 && candidates[i].reverse_parity_risk <= 1.0);
            KADOKA_REQUIRE(near(candidates[i].parity_score, mirrored[i].parity_score));
            KADOKA_REQUIRE(candidates[i].move == mirrored[i].move);
        }
    }
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"decomposition_single_region", test_decomposition_single_region},
        {"decomposition_diagonal_touch_is_separate", test_decomposition_diagonal_touch_is_separate},
        {"decomposition_ids_and_members_are_deterministic", test_decomposition_ids_and_members_are_deterministic},
        {"decomposition_split_by_move", test_decomposition_split_by_move},
        {"region_counts_one_to_four", test_region_counts_one_to_four},
        {"odd_entry_preferred_over_even_entry", test_odd_entry_preferred_over_even_entry},
        {"even_wait_after_all_even_regions", test_even_wait_after_all_even_regions},
        {"even_control_and_two_square_pair", test_even_control_and_two_square_pair},
        {"parity_terms_match_the_formula", test_parity_terms_match_the_formula},
        {"select_best_prefers_first_on_tie", test_select_best_prefers_first_on_tie},
        {"phase_gate", test_phase_gate},
        {"immediate_pass_detected_and_classic_terms_off", test_immediate_pass_detected_and_classic_terms_off},
        {"no_pass_when_opponent_can_reply", test_no_pass_when_opponent_can_reply},
        {"reverse_parity_from_inaccessible_odd_region", test_reverse_parity_from_inaccessible_odd_region},
        {"reply_pairability_counts_same_region_replies", test_reply_pairability_counts_same_region_replies},
        {"invalid_inputs_are_errors", test_invalid_inputs_are_errors},
        {"diagnostics_cover_candidate", test_diagnostics_cover_candidate},
        {"invariants_over_played_positions", test_invariants_over_played_positions},
    };

    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[ OK ] " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "[FAIL] " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
