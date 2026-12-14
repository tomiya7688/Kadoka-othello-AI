#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/late_evaluator.hpp"
#include "kadoka_othello/parity_evaluator.hpp"
#include "kadoka_othello/phase_profile.hpp"
#include "kadoka_othello/rules.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::late;
using namespace kadoka::othello::phase;

namespace {

/*
{
  "責務": { "board_from_cells": "64 個の文字（. 空き・B 黒・W 白）を行優先で盤面にする" }
}
*/
Board board_from_cells(const std::string& cells) {
    Board board(8);
    for (std::size_t i = 0; i < 64; ++i) {
        Cell cell = Cell::Empty;
        if (cells[i] == 'B') {
            cell = Cell::Black;
        } else if (cells[i] == 'W') {
            cell = Cell::White;
        }
        board.set(Position{i / 8, i % 8}, cell);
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

// 空き 2 つ（(0,0) と (0,7)）。黒は両方に打て、どちらも打った後は強制で終局する
const std::string kTwoEmptyCells =
    ".WBBBBB."
    "BBBBBBBW"
    "BBBBBBBB"
    "BBBBBBBB"
    "BBBBBBBB"
    "BBBBBBBB"
    "BBBBBBBB"
    "BBBBBBBB";

// 空き (0,0) の 1 つだけ。黒が打つと 32 対 32 の引き分けで終局する
const std::string kDrawCells =
    ".WBBBBBB"
    "BBBBBBBB"
    "BBBBBBBB"
    "BBBBBBBB"
    "WWWWWWWW"
    "WWWWWWWW"
    "WWWWWWWW"
    "WWWWWWWW";

/*
{
  "責務": { "candidate_at": "評価結果から指定した位置の候補を探す（無ければ例外）" },
  "引数": { "candidates": "評価結果", "move": "探す位置" },
  "戻り値": { "CandidateLate": "見つかった候補の評価" },
  "エラー": { "std::runtime_error": "候補が無い時" }
}
*/
CandidateLate candidate_at(const std::vector<CandidateLate>& candidates, Position move) {
    for (const CandidateLate& candidate : candidates) {
        if (candidate.move == move) {
            return candidate;
        }
    }
    throw std::runtime_error("指定の候補が見つかりません");
}

// late_alpha の ramp は phase（#327）の late_weight に従い、11 空き以上では disc 寄与が off になる
void test_late_ramp_follows_phase_alpha() {
    const PhaseProfileConfig profile{};
    const auto alpha_at = [&](std::size_t empties) {
        PhaseInput input{};
        input.empty_count = empties;
        input.ply = kMaxPly - empties;
        input.book_enabled = false;
        return detect_phase(input, profile).blend.late_weight;
    };

    // 11 空き以上は disc 寄与が完全に off（alpha = 0）
    KADOKA_REQUIRE(alpha_at(11) == 0.0);
    KADOKA_REQUIRE(alpha_at(12) == 0.0);
    KADOKA_REQUIRE(alpha_at(10) == 0.0);
    // 10 → 6 空きで単調に増える ramp
    KADOKA_REQUIRE(alpha_at(9) > 0.0);
    KADOKA_REQUIRE(alpha_at(9) < alpha_at(8));
    KADOKA_REQUIRE(alpha_at(8) < alpha_at(7));
    KADOKA_REQUIRE(alpha_at(7) < alpha_at(6));
    KADOKA_REQUIRE(std::abs(alpha_at(6) - 1.0) < 1e-12);

    // late_evaluation_enabled は alpha が 0 の時だけ false
    LateConfig config{};
    KADOKA_REQUIRE(!late_evaluation_enabled(0.0, config));
    KADOKA_REQUIRE(late_evaluation_enabled(alpha_at(9), config));
}

// alpha = 0 では disc と stable が寄与せず、parity だけが heuristic に残る（石数 greedy へ戻らない）
void test_no_disc_contribution_before_late_and_parity_remains() {
    const Board board = board_from_cells(kTwoEmptyCells);
    LateConfig config{};
    config.forced_line_enabled = false;
    const parity::ParityConfig parity_config{};

    const CandidateLate early = candidate_at(
        evaluate_late(board, Player::Black, 0.0, config, parity_config), Position{0, 0});
    KADOKA_REQUIRE(!early.exact_terminal);
    // disc_diff_after は 0 でない値でも、alpha = 0 では寄与しない
    KADOKA_REQUIRE(early.disc_diff_after != 0);
    KADOKA_REQUIRE(std::abs(early.heuristic_score - early.parity_component) < 1e-9);

    // alpha = 1 では disc と stable が足され、差分は重み付きの値と一致する
    const CandidateLate late = candidate_at(
        evaluate_late(board, Player::Black, 1.0, config, parity_config), Position{0, 0});
    const double expected = config.weights.disc_weight * late.disc_diff_after +
                            config.weights.stable_weight * late.proven_stable_delta;
    KADOKA_REQUIRE(std::abs((late.heuristic_score - late.parity_component) - expected) < 1e-9);

    // parity は alpha に依らず同じ寄与で残る（weight を 0 にした disc・stable 以外は alpha を見ない）
    LateWeights parity_only{};
    parity_only.disc_weight = 0.0;
    parity_only.stable_weight = 0.0;
    config.weights = parity_only;
    const CandidateLate a0 = candidate_at(
        evaluate_late(board, Player::Black, 0.0, config, parity_config), Position{0, 0});
    const CandidateLate a1 = candidate_at(
        evaluate_late(board, Player::Black, 1.0, config, parity_config), Position{0, 0});
    KADOKA_REQUIRE(std::abs(a0.late_score - a1.late_score) < 1e-12);
    KADOKA_REQUIRE(std::abs(a1.late_score - a1.parity_score) < 1e-9);
}

// 候補適用後に強制列が終局に達し、exact な勝敗と石差・Exact の semantic になる
void test_forced_chain_reaches_exact_terminal() {
    const Board board = board_from_cells(kTwoEmptyCells);
    LateConfig config{};
    const parity::ParityConfig parity_config{};

    // (0,0) の後、白は pass、黒の唯一の手で盤が埋まる（強制の pass と単独手の連鎖）
    const CandidateLate chain = candidate_at(
        evaluate_late(board, Player::Black, 0.5, config, parity_config), Position{0, 0});
    KADOKA_REQUIRE(chain.exact_terminal);
    KADOKA_REQUIRE(chain.forced_line.status == ForcedLineStatus::Terminal);
    KADOKA_REQUIRE(chain.forced_line.plies == 2);
    KADOKA_REQUIRE(chain.forced_line.wdl == LateWdl::Win);
    KADOKA_REQUIRE(chain.forced_line.exact_final_disc_diff == 64);
    KADOKA_REQUIRE(chain.score.certainty == ScoreCertainty::Exact);
    KADOKA_REQUIRE(chain.score.semantic == ScoreSemantic::DiscDifference);
    KADOKA_REQUIRE(chain.late_score >= 1000.0);

    // 強制列を止めると、同じ候補は heuristic の評価になる（exact と混ぜない）
    config.forced_line_enabled = false;
    const CandidateLate off = candidate_at(
        evaluate_late(board, Player::Black, 0.5, config, parity_config), Position{0, 0});
    KADOKA_REQUIRE(!off.exact_terminal);
    KADOKA_REQUIRE(off.forced_line.status == ForcedLineStatus::NotForced);
    KADOKA_REQUIRE(off.score.certainty == ScoreCertainty::Estimated);
    KADOKA_REQUIRE(off.score.semantic == ScoreSemantic::Heuristic);
}

// 上限 cap に達したら強制列を止め、終局を主張しない
void test_forced_line_cap_stops_resolver() {
    const Board board = board_from_cells(kTwoEmptyCells);
    const Board after = [&] {
        Board copy = board;
        rules::apply_move(copy, Position{0, 0}, Player::Black);
        return copy;
    }();

    LateConfig config{};
    config.max_forced_plies = 1;
    const ForcedLineResult capped = resolve_forced_line(after, Player::White, Player::Black, config);
    KADOKA_REQUIRE(capped.status == ForcedLineStatus::CapReached);
    KADOKA_REQUIRE(capped.plies == 1);
    KADOKA_REQUIRE(!capped.terminal);
    KADOKA_REQUIRE(capped.wdl == LateWdl::None);

    config.max_forced_plies = 2;
    const ForcedLineResult full = resolve_forced_line(after, Player::White, Player::Black, config);
    KADOKA_REQUIRE(full.status == ForcedLineStatus::Terminal);
    KADOKA_REQUIRE(full.plies == 2);

    // 上限は 64 を超えられない（fail closed）
    config.max_forced_plies = kMaxForcedPliesLimit + 1;
    bool threw = false;
    try {
        validate_late_config(config);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// 選択肢が 2 つ以上ある手番では、強制列は一歩も進めずに止まる（分岐は探索しない）
void test_branch_stops_forced_resolver() {
    const Board board = board_from_cells(kTwoEmptyCells);
    LateConfig config{};
    const ForcedLineResult branch = resolve_forced_line(board, Player::Black, Player::Black, config);
    KADOKA_REQUIRE(branch.status == ForcedLineStatus::NotForced);
    KADOKA_REQUIRE(branch.plies == 0);
    KADOKA_REQUIRE(!branch.terminal);
}

// 引き分けの終局（32 対 32）は exact な Draw として優先される
void test_draw_terminal_is_exact() {
    const Board board = board_from_cells(kDrawCells);
    LateConfig config{};
    const parity::ParityConfig parity_config{};
    const CandidateLate draw = candidate_at(
        evaluate_late(board, Player::Black, 1.0, config, parity_config), Position{0, 0});
    KADOKA_REQUIRE(draw.exact_terminal);
    KADOKA_REQUIRE(draw.forced_line.wdl == LateWdl::Draw);
    KADOKA_REQUIRE(draw.forced_line.exact_final_disc_diff == 0);
    KADOKA_REQUIRE(draw.score.certainty == ScoreCertainty::Exact);
    KADOKA_REQUIRE(draw.late_score == 1000.0);
}

// 確定石は角と、角から同色で連続する辺の石だけを数える（推測の安定石は数えない）
void test_proven_stable_has_no_false_positive() {
    // 角 (0,0) の黒と、その隣の辺の黒 (0,1) は確定。離れた (0,3) と内側 (1,1) は確定にしない
    Board board(8);
    board.set(Position{0, 0}, Cell::Black);
    board.set(Position{0, 1}, Cell::Black);
    board.set(Position{0, 3}, Cell::Black);
    board.set(Position{1, 1}, Cell::Black);
    const ProvenStableCounts counts = count_proven_stable(board, Player::Black);
    KADOKA_REQUIRE(counts.own == 2);
    KADOKA_REQUIRE(counts.opponent == 0);

    // 色を反転すると、同じ形の石は相手側の確定石として数える
    const ProvenStableCounts swapped = count_proven_stable(board, Player::White);
    KADOKA_REQUIRE(swapped.own == 0);
    KADOKA_REQUIRE(swapped.opponent == 2);

    // 角の隣の斜めの石は、横と縦が開いているので確定にしない
    Board diagonal(8);
    diagonal.set(Position{0, 0}, Cell::White);
    diagonal.set(Position{1, 1}, Cell::White);
    const ProvenStableCounts diag_counts = count_proven_stable(diagonal, Player::White);
    KADOKA_REQUIRE(diag_counts.own == 1);
}

// 色を入れ替えた局面と手番の入れ替えで、late_score が同じになる（対称性）
void test_color_inversion_symmetry() {
    const Board board = board_from_cells(kTwoEmptyCells);
    const Board flipped = inverted(board);
    LateConfig config{};
    const parity::ParityConfig parity_config{};
    const CandidateLate original = candidate_at(
        evaluate_late(board, Player::Black, 0.7, config, parity_config), Position{0, 0});
    const CandidateLate mirror = candidate_at(
        evaluate_late(flipped, Player::White, 0.7, config, parity_config), Position{0, 0});
    KADOKA_REQUIRE(std::abs(original.late_score - mirror.late_score) < 1e-9);
    KADOKA_REQUIRE(original.disc_diff_after == mirror.disc_diff_after);
    KADOKA_REQUIRE(original.proven_stable_delta == mirror.proven_stable_delta);
}

// 終局の候補は、heuristic の候補より必ず大きい late_score を持つ（WDL の優先）
void test_terminal_outranks_heuristic() {
    const Board board = board_from_cells(kTwoEmptyCells);
    LateConfig config{};
    const parity::ParityConfig parity_config{};
    const auto candidates = evaluate_late(board, Player::Black, 1.0, config, parity_config);
    const CandidateLate terminal = candidate_at(candidates, Position{0, 0});
    KADOKA_REQUIRE(terminal.exact_terminal);

    // (0,7) も強制の末端で終局になる。heuristic だけの候補と比べるため、強制列を切って比べる
    config.forced_line_enabled = false;
    const auto heuristic = evaluate_late(board, Player::Black, 1.0, config, parity_config);
    const CandidateLate estimated = candidate_at(heuristic, Position{0, 7});
    KADOKA_REQUIRE(!estimated.exact_terminal);
    KADOKA_REQUIRE(terminal.late_score > 500.0);
    KADOKA_REQUIRE(estimated.late_score <= 500.0);
    const auto best = select_best_late_candidate(candidates);
    KADOKA_REQUIRE(best.has_value());
    KADOKA_REQUIRE(candidates[*best].exact_terminal);
}

// 候補ゼロと同点の選択（先頭を優先する）
void test_select_and_diagnostics() {
    KADOKA_REQUIRE(!select_best_late_candidate({}).has_value());

    const Board board = board_from_cells(kTwoEmptyCells);
    const auto candidates = evaluate_late(board, Player::Black, 0.5, LateConfig{}, parity::ParityConfig{});
    const auto diagnostics = late_diagnostics(candidates.front());
    std::size_t found = 0;
    for (const AIDiagnostic& item : diagnostics) {
        if (item.key == "late.late_score" || item.key == "late.forced_line_terminal" ||
            item.key == "late.terminal_wdl" || item.key == "late.exact_final_disc_diff" ||
            item.key == "late.forced_line_plies") {
            ++found;
        }
    }
    KADOKA_REQUIRE(found == 5);
}

// 設定の検査と fingerprint: 強制列の有効条件と上限が fingerprint に入る（fail closed）
void test_config_validation_and_fingerprint() {
    LateConfig config{};
    validate_late_config(config);

    LateConfig empty_id{};
    empty_id.profile_id.clear();
    bool threw = false;
    try {
        validate_late_config(empty_id);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    LateConfig disabled = config;
    disabled.forced_line_enabled = false;
    KADOKA_REQUIRE(late_config_fingerprint(config) != late_config_fingerprint(disabled));

    LateConfig more = config;
    more.max_forced_plies = config.max_forced_plies + 1;
    KADOKA_REQUIRE(late_config_fingerprint(config) != late_config_fingerprint(more));
    KADOKA_REQUIRE(late_config_fingerprint(config) == late_config_fingerprint(LateConfig{}));
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"late_ramp_follows_phase_alpha", test_late_ramp_follows_phase_alpha},
        {"no_disc_contribution_before_late_and_parity_remains", test_no_disc_contribution_before_late_and_parity_remains},
        {"forced_chain_reaches_exact_terminal", test_forced_chain_reaches_exact_terminal},
        {"forced_line_cap_stops_resolver", test_forced_line_cap_stops_resolver},
        {"branch_stops_forced_resolver", test_branch_stops_forced_resolver},
        {"draw_terminal_is_exact", test_draw_terminal_is_exact},
        {"proven_stable_has_no_false_positive", test_proven_stable_has_no_false_positive},
        {"color_inversion_symmetry", test_color_inversion_symmetry},
        {"terminal_outranks_heuristic", test_terminal_outranks_heuristic},
        {"select_and_diagnostics", test_select_and_diagnostics},
        {"config_validation_and_fingerprint", test_config_validation_and_fingerprint},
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
