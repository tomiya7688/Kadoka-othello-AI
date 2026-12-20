#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/late_evaluator.hpp"
#include "kadoka_othello/stable_evaluator.hpp"
#include "kadoka_othello/types.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::stable;

namespace {

/*
{
  "責務": { "board_from_cells": "n*n 文字（. 空き・B 黒・W 白）を行優先で盤面にする" },
  "引数": {
    "size": "盤面の一辺",
    "cells": "行優先の n*n 文字"
  },
  "戻り値": { "Board": "作った盤面" },
  "副作用": "なし"
}
*/
Board board_from_cells(std::size_t size, const std::string& cells) {
    KADOKA_REQUIRE(cells.size() == size * size);
    Board board(size);
    for (std::size_t i = 0; i < size * size; ++i) {
        Cell cell = Cell::Empty;
        if (cells[i] == 'B') {
            cell = Cell::Black;
        } else if (cells[i] == 'W') {
            cell = Cell::White;
        }
        board.set(Position{i / size, i % size}, cell);
    }
    return board;
}

/*
{
  "責務": { "transformed": "盤面の対称変換（8 通り）の 1 つを適用する" },
  "引数": {
    "board": "変換する盤面",
    "kind": "変換の番号（0 ～ 7）"
  },
  "戻り値": { "Board": "変換後の盤面" },
  "副作用": "なし"
}
*/
Board transformed(const Board& board, int kind) {
    const std::size_t n = board.size();
    Board result(n);
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            std::size_t r = row;
            std::size_t c = col;
            if (kind & 1) {
                c = n - 1 - c;
            }
            if (kind & 2) {
                r = n - 1 - r;
            }
            if (kind & 4) {
                std::swap(r, c);
            }
            result.set(Position{row, col}, board.at(Position{r, c}));
        }
    }
    return result;
}

/*
{
  "責務": { "inverted": "盤面の黒と白を入れ替える（色反転の対称性の検査用）" },
  "引数": { "board": "入れ替える盤面" },
  "戻り値": { "Board": "色を入れ替えた盤面" },
  "副作用": "なし"
}
*/
Board inverted(const Board& board) {
    const std::size_t n = board.size();
    Board result(n);
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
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
  "責務": { "random_board": "決まった種（LCG）から、空き・黒・白をランダムに並べた盤面を作る（検査用の合成局面）" },
  "引数": {
    "size": "盤面の一辺",
    "seed": "乱数の種"
  },
  "戻り値": { "Board": "作った盤面" },
  "副作用": "なし"
}
*/
Board random_board(std::size_t size, std::uint32_t seed) {
    Board board(size);
    std::uint32_t state = seed;
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            state = state * 1664525u + 1013904223u;
            const std::uint32_t pick = (state >> 16) % 3u;
            Cell cell = Cell::Empty;
            if (pick == 1) {
                cell = Cell::Black;
            } else if (pick == 2) {
                cell = Cell::White;
            }
            board.set(Position{row, col}, cell);
        }
    }
    return board;
}

/*
{
  "責務": { "test_corner_chain_is_proven_and_gap_stops_it": "角から同色で連なる辺だけが証明され、連なりが途切れた先は証明されないことを検査する" },
  "処理": ["8 マスの辺で BBBBW... を置き、角から続く 4 石だけが証明済みで、白の石は確定しないことを確かめる"],
  "副作用": "なし"
}
*/
void test_corner_chain_is_proven_and_gap_stops_it() {
    const Board board = board_from_cells(8, "BBBBW..." "........" "........" "........" "........" "........" "........" "........");
    const StableEvaluation result = analyze_stable(board, Player::Black, StableConfig{});
    for (std::size_t col = 0; col < 4; ++col) {
        KADOKA_REQUIRE(result.marks[col] == StableCertainty::Proven);
    }
    KADOKA_REQUIRE(result.marks[4] == StableCertainty::None);
    KADOKA_REQUIRE(result.counts.proven_own == 4);
    KADOKA_REQUIRE(result.counts.proven_opponent == 0);
    KADOKA_REQUIRE(result.counts.corner_own == 1);
    KADOKA_REQUIRE(result.counts.edge_own == 3);
    KADOKA_REQUIRE(result.proven_diff == 4);
    KADOKA_REQUIRE(result.edge_diff == 3);
}

/*
{
  "責務": { "test_fully_stable_edge_counts_every_disc": "同色で埋まった辺は、角から連なるため全て証明済みになることを検査する" },
  "処理": ["8x8 の上の辺を全部黒にし、辺の 8 石が証明済みになることを確かめる"],
  "副作用": "なし"
}
*/
void test_fully_stable_edge_counts_every_disc() {
    const Board board = board_from_cells(8, "BBBBBBBB" "........" "........" "........" "........" "........" "........" "........");
    const StableEvaluation result = analyze_stable(board, Player::Black, StableConfig{});
    for (std::size_t col = 0; col < 8; ++col) {
        KADOKA_REQUIRE(result.marks[col] == StableCertainty::Proven);
    }
    KADOKA_REQUIRE(result.proven_diff == 8);
    KADOKA_REQUIRE(result.corner_diff == 2);
    KADOKA_REQUIRE(result.edge_diff == 6);
}

/*
{
  "責務": { "test_apparent_edge_disc_is_not_stable": "辺にあるように見えても、隣が空きや別色なら確定しないことを検査する（false positive を作らない）" },
  "処理": [
    "角の黒の隣に白、離れた黒の石を置き、角の黒だけが証明済みになることを確かめる",
    "白の石は隣が別色のため確定しないことを確かめる"
  ],
  "副作用": "なし"
}
*/
void test_apparent_edge_disc_is_not_stable() {
    const Board board = board_from_cells(8, "BW.B...." "........" "........" "........" "........" "........" "........" "........");
    const StableEvaluation result = analyze_stable(board, Player::Black, StableConfig{});
    KADOKA_REQUIRE(result.marks[0] == StableCertainty::Proven);
    KADOKA_REQUIRE(result.marks[1] == StableCertainty::None);
    KADOKA_REQUIRE(result.marks[3] == StableCertainty::None);
    KADOKA_REQUIRE(result.counts.proven_own == 1);
    KADOKA_REQUIRE(result.counts.proven_opponent == 0);
    KADOKA_REQUIRE(result.edge_diff == 0);
}

/*
{
  "責務": { "test_both_corners_stabilize_independently": "両端の角からそれぞれ連なる石が、間の空きで分けられていても証明されることを検査する" },
  "処理": ["上の辺を BBB.BBBB にし、空きの両側の 7 石が証明済みで、空きは None であることを確かめる"],
  "副作用": "なし"
}
*/
void test_both_corners_stabilize_independently() {
    const Board board = board_from_cells(8, "BBB.BBBB" "........" "........" "........" "........" "........" "........" "........");
    const StableEvaluation result = analyze_stable(board, Player::Black, StableConfig{});
    for (std::size_t col = 0; col < 8; ++col) {
        const StableCertainty expected = col == 3 ? StableCertainty::None : StableCertainty::Proven;
        KADOKA_REQUIRE(result.marks[col] == expected);
    }
    KADOKA_REQUIRE(result.proven_diff == 7);
    KADOKA_REQUIRE(result.corner_diff == 2);
    KADOKA_REQUIRE(result.edge_diff == 5);
}

/*
{
  "責務": { "test_symmetry_preserves_counts": "盤面を 8 通りの対称変換しても、証明済みの石数が変わらないことを検査する" },
  "処理": ["合成の 8x8 局面を 8 通りに変換し、own と opponent の証明済み石数が元と一致することを確かめる"],
  "副作用": "なし"
}
*/
void test_symmetry_preserves_counts() {
    const Board base = board_from_cells(8, "BBW....." "B.W....W" "BBBW...." "........" ".....B.W" "........" "W......." "BB....WW");
    const StableEvaluation expected = analyze_stable(base, Player::Black, StableConfig{});
    for (int kind = 0; kind < 8; ++kind) {
        const StableEvaluation actual = analyze_stable(transformed(base, kind), Player::Black, StableConfig{});
        KADOKA_REQUIRE(actual.counts.proven_own == expected.counts.proven_own);
        KADOKA_REQUIRE(actual.counts.proven_opponent == expected.counts.proven_opponent);
        KADOKA_REQUIRE(actual.counts.corner_own == expected.counts.corner_own);
        KADOKA_REQUIRE(actual.counts.edge_own == expected.counts.edge_own);
    }
}

/*
{
  "責務": { "test_color_inversion_flips_sign": "色を反転し手番も入れ替えると、差の符号だけが反転することを検査する" },
  "処理": ["合成局面で、黒番の評価と白番（色反転後の黒番）の評価の差が符号反転していることを確かめる"],
  "副作用": "なし"
}
*/
void test_color_inversion_flips_sign() {
    const Board base = board_from_cells(8, "BBW....." "B.W....W" "BBBW...." "........" ".....B.W" "........" "W......." "BB....WW");
    const StableConfig config{};
    const StableEvaluation black = analyze_stable(base, Player::Black, config);
    const StableEvaluation white = analyze_stable(base, Player::White, config);
    const StableEvaluation flipped = analyze_stable(inverted(base), Player::White, config);
    KADOKA_REQUIRE(black.proven_diff == -white.proven_diff);
    KADOKA_REQUIRE(black.proven_diff == flipped.proven_diff);
    KADOKA_REQUIRE(black.estimated_diff == -white.estimated_diff);
    KADOKA_REQUIRE(black.corner_diff == flipped.corner_diff);
    KADOKA_REQUIRE(std::abs(black.normalized_score + white.normalized_score) < 1e-12);
}

/*
{
  "責務": { "test_three_board_sizes": "6・8・10 の 3 つの盤面サイズで、角の両端の石が同じ規則で証明され、score が盤のマス数で正規化されることを検査する" },
  "処理": [
    "各サイズで、上の辺の両端 2 石ずつを黒にして、中央を空きにする",
    "証明済みの石数は 4、score は 4 / マス数 になることを確かめる"
  ],
  "副作用": "なし"
}
*/
void test_three_board_sizes() {
    for (std::size_t size : {6u, 8u, 10u}) {
        std::string cells(size * size, '.');
        cells[0] = cells[1] = 'B';
        cells[size - 2] = cells[size - 1] = 'B';
        const Board board = board_from_cells(size, cells);
        const StableEvaluation result = analyze_stable(board, Player::Black, StableConfig{});
        KADOKA_REQUIRE(result.proven_diff == 4);
        KADOKA_REQUIRE(result.corner_diff == 2);
        KADOKA_REQUIRE(result.edge_diff == 2);
        const double expected = 4.0 / static_cast<double>(size * size);
        KADOKA_REQUIRE(std::abs(result.normalized_score - expected) < 1e-12);
    }
}

/*
{
  "責務": { "test_estimated_is_separate_from_proven": "証明できないが 8 近傍が埋まった石は Estimated になり、証明済みの数に入らないことを検査する" },
  "処理": [
    "中央の黒を、埋まった混色の 8 近傍で囲み、証明は無いことを確かめる",
    "estimate_enabled が true なら Estimated として estimated_diff に入り、false なら数えないことを確かめる"
  ],
  "副作用": "なし"
}
*/
void test_estimated_is_separate_from_proven() {
    const Board board = board_from_cells(8,
        "........"
        "........"
        "..WBW..."
        "..BBW..."
        "..WBW..."
        "........"
        "........"
        "........");
    StableConfig config{};
    const StableEvaluation with_estimate = analyze_stable(board, Player::Black, config);
    KADOKA_REQUIRE(with_estimate.marks[3 * 8 + 3] == StableCertainty::Estimated);
    KADOKA_REQUIRE(with_estimate.proven_diff == 0);
    KADOKA_REQUIRE(with_estimate.estimated_diff == 1);
    const double expected_score = 0.25 / 64.0;
    KADOKA_REQUIRE(std::abs(with_estimate.normalized_score - expected_score) < 1e-12);

    config.estimate_enabled = false;
    const StableEvaluation without_estimate = analyze_stable(board, Player::Black, config);
    KADOKA_REQUIRE(without_estimate.marks[3 * 8 + 3] == StableCertainty::None);
    KADOKA_REQUIRE(without_estimate.estimated_diff == 0);
    KADOKA_REQUIRE(without_estimate.proven_diff == 0);
}

/*
{
  "責務": { "test_matches_late_proven_primitive": "合成の局面（決まった乱数）で、本モジュールの証明済み石数が late evaluator の確定石と一致することを検査する" },
  "処理": [
    "8x8 の局面を 300 通り作り、黒番と白番の証明済み石数を late::count_proven_stable と比べる",
    "角から連なる辺の mask は、証明済みの mask の部分集合であることを確かめる"
  ],
  "副作用": "なし"
}
*/
void test_matches_late_proven_primitive() {
    for (std::uint32_t seed = 1; seed <= 300; ++seed) {
        const Board board = random_board(8, seed);
        for (Player side : {Player::Black, Player::White}) {
            const StableEvaluation result = analyze_stable(board, side, StableConfig{});
            const auto late_counts = late::count_proven_stable(board, side);
            KADOKA_REQUIRE(result.counts.proven_own == late_counts.own);
            KADOKA_REQUIRE(result.counts.proven_opponent == late_counts.opponent);
        }
        const auto proven = compute_proven_mask(board);
        const auto edge = compute_corner_edge_mask(board);
        for (std::size_t index = 0; index < proven.size(); ++index) {
            KADOKA_REQUIRE(!edge[index] || proven[index]);
        }
    }
}

/*
{
  "責務": { "test_config_validation_fails_closed": "安定石評価の設定の不正（空の id・使えない文字・版 0・負や非有限の weight）を例外にすることを検査する" },
  "処理": ["不正な設定 6 通りで validate_stable_config が std::invalid_argument を投げることを確かめる"],
  "副作用": "なし"
}
*/
void test_config_validation_fails_closed() {
    std::vector<StableConfig> invalid;
    StableConfig base{};

    StableConfig empty_id = base;
    empty_id.profile_id = "";
    invalid.push_back(empty_id);

    StableConfig bad_char = base;
    bad_char.profile_id = "stable v1";
    invalid.push_back(bad_char);

    StableConfig zero_version = base;
    zero_version.profile_version = 0;
    invalid.push_back(zero_version);

    StableConfig negative = base;
    negative.weights.estimated = -0.1;
    invalid.push_back(negative);

    StableConfig nan_weight = base;
    nan_weight.weights.proven = std::nan("");
    invalid.push_back(nan_weight);

    StableConfig inf_weight = base;
    inf_weight.weights.proven = HUGE_VAL;
    invalid.push_back(inf_weight);

    for (const auto& config : invalid) {
        bool thrown = false;
        try {
            validate_stable_config(config);
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        KADOKA_REQUIRE(thrown);
        bool analyze_thrown = false;
        try {
            (void)analyze_stable(Board(8), Player::Black, config);
        } catch (const std::invalid_argument&) {
            analyze_thrown = true;
        }
        KADOKA_REQUIRE(analyze_thrown);
    }
    validate_stable_config(base);
}

/*
{
  "責務": { "test_diagnostics_keys_and_values": "診断のキーの順と値（正規化 score は 6 桁）を検査する" },
  "処理": ["角だけの局面で診断を出し、キーの並びと proven_diff・score の文字列を確かめる"],
  "副作用": "なし"
}
*/
void test_diagnostics_keys_and_values() {
    const Board board = board_from_cells(8, "B......." "........" "........" "........" "........" "........" "........" "........");
    const StableEvaluation result = analyze_stable(board, Player::Black, StableConfig{});
    const auto diagnostics = stable_diagnostics(result);
    const std::vector<std::string> keys = {
        "stable.proven_diff",
        "stable.estimated_diff",
        "stable.corner_diff",
        "stable.edge_diff",
        "stable.components",
        "stable.normalized_score",
    };
    KADOKA_REQUIRE(diagnostics.size() == keys.size());
    for (std::size_t i = 0; i < keys.size(); ++i) {
        KADOKA_REQUIRE(diagnostics[i].key == keys[i]);
    }
    KADOKA_REQUIRE(diagnostics[0].value == "1");
    KADOKA_REQUIRE(diagnostics[5].value == "0.015625");
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"corner_chain_is_proven_and_gap_stops_it", test_corner_chain_is_proven_and_gap_stops_it},
        {"fully_stable_edge_counts_every_disc", test_fully_stable_edge_counts_every_disc},
        {"apparent_edge_disc_is_not_stable", test_apparent_edge_disc_is_not_stable},
        {"both_corners_stabilize_independently", test_both_corners_stabilize_independently},
        {"symmetry_preserves_counts", test_symmetry_preserves_counts},
        {"color_inversion_flips_sign", test_color_inversion_flips_sign},
        {"three_board_sizes", test_three_board_sizes},
        {"estimated_is_separate_from_proven", test_estimated_is_separate_from_proven},
        {"matches_late_proven_primitive", test_matches_late_proven_primitive},
        {"config_validation_fails_closed", test_config_validation_fails_closed},
        {"diagnostics_keys_and_values", test_diagnostics_keys_and_values},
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
