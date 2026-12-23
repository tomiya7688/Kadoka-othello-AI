#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/evaluator_core.hpp"
#include "kadoka_othello/evaluator_features.hpp"
#include "kadoka_othello/mobility_features.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/types.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::evalcore;
using namespace kadoka::othello::evalcore::features;

namespace {

/*
{
  "責務": { "board_from_rows": "行の文字列（B は黒、W は白、. は空き）から合成の盤面を作る（テスト用）" },
  "引数": { "size": "盤面の一辺", "rows": "行ごとの文字列（size 行・各 size 文字）" },
  "戻り値": { "Board": "作った盤面" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "行の数や文字が合わない時" }
}
*/
Board board_from_rows(std::size_t size, const std::vector<std::string>& rows) {
    if (rows.size() != size) {
        throw std::invalid_argument("board_from_rows: row count mismatch");
    }
    Board board(size);
    for (std::size_t r = 0; r < size; ++r) {
        if (rows[r].size() != size) {
            throw std::invalid_argument("board_from_rows: column count mismatch");
        }
        for (std::size_t c = 0; c < size; ++c) {
            // Board(size) は中央の 4 石を置くので、空きマスも明示的に書く
            const char ch = rows[r][c];
            if (ch == 'B') {
                board.set(Position{r, c}, Cell::Black);
            } else if (ch == 'W') {
                board.set(Position{r, c}, Cell::White);
            } else if (ch == '.') {
                board.set(Position{r, c}, Cell::Empty);
            } else {
                throw std::invalid_argument("board_from_rows: invalid cell");
            }
        }
    }
    return board;
}

/*
{
  "責務": { "initial_board": "指定サイズの初期配置（中央の 4 石）を作る（テスト用）" },
  "引数": { "size": "盤面の一辺（偶数）" },
  "戻り値": { "Board": "初期配置の盤面" },
  "副作用": "なし"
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
  "責務": { "invert_board": "盤面の黒と白を入れ替える（色反転のテスト用）" },
  "引数": { "board": "元の盤面" },
  "戻り値": { "Board": "色を入れ替えた盤面" },
  "副作用": "なし"
}
*/
Board invert_board(const Board& board) {
    Board inverted(board.size());
    for (std::size_t r = 0; r < board.size(); ++r) {
        for (std::size_t c = 0; c < board.size(); ++c) {
            const Position p{r, c};
            const Cell cell = board.at(p);
            if (cell == Cell::Black) {
                inverted.set(p, Cell::White);
            } else if (cell == Cell::White) {
                inverted.set(p, Cell::Black);
            } else {
                inverted.set(p, Cell::Empty);
            }
        }
    }
    return inverted;
}

/*
{
  "責務": { "transpose_board": "盤面を対角線で反転する（対称性のテスト用）" },
  "引数": { "board": "元の盤面" },
  "戻り値": { "Board": "転置した盤面" },
  "副作用": "なし"
}
*/
Board transpose_board(const Board& board) {
    Board transposed(board.size());
    for (std::size_t r = 0; r < board.size(); ++r) {
        for (std::size_t c = 0; c < board.size(); ++c) {
            transposed.set(Position{c, r}, board.at(Position{r, c}));
        }
    }
    return transposed;
}

/*
{
  "責務": { "single_feature_evaluator": "1 つの feature だけを持つ評価器を作る（盤面サイズ 6・8・10 の profile を持つ）" },
  "引数": {
    "id": "feature の識別子",
    "feature": "feature の実装",
    "enabled": "feature を有効にするか"
  },
  "戻り値": { "Evaluator": "作った評価器（weight は全 profile で 1）" },
  "副作用": "なし"
}
*/
Evaluator single_feature_evaluator(const std::string& id, std::shared_ptr<IEvalFeature> feature, bool enabled = true) {
    EvaluatorConfig config;
    config.evaluator_id = "features-" + id;
    config.features = {FeatureSetting{id, 1, enabled}};
    for (const std::size_t size : {6U, 8U, 10U}) {
        PhaseKnot knot;
        knot.position = 0.0;
        knot.weights = {{id, 1.0}};
        BoardProfile profile;
        profile.board_size = size;
        profile.knots = {knot};
        config.profiles.push_back(profile);
    }
    return Evaluator(config, {std::move(feature)});
}

// 6x6 の合成局面: 白が角に、黒が辺に 1 つだけ。黒は打てず、白は (0,2) に打てる
const std::vector<std::string> kPassRows = {
    "WB....",
    "......",
    "......",
    "......",
    "......",
    "......",
};

// 合成の中盤局面（6x6）。手番に依らず両側に合法手がある
const std::vector<std::string> kMidRows = {
    "..B...",
    ".BWW..",
    "..BW..",
    "...WB.",
    "......",
    "......",
};

/*
{
  "責務": { "test_mobility_values": "黒が打てず白が打てる局面で、合法手数の差と pass 圧の値を確かめる" },
  "処理": ["黒視点の mobility raw は -1（黒 0 手・白 1 手）、normalized は -1/36", "pass 圧は黒視点で -1、白視点で +1"],
  "副作用": "なし"
}
*/
void test_mobility_values() {
    const Board board = board_from_rows(6, kPassRows);
    const Evaluator mobility_eval = single_feature_evaluator(
        "mobility", make_mobility_feature(MobilityComponent::Mobility));
    const Evaluator pass_eval = single_feature_evaluator(
        "pass_pressure", make_mobility_feature(MobilityComponent::PassPressure));

    const ScoreBreakdown black = mobility_eval.evaluate(board, Player::Black);
    KADOKA_REQUIRE(black.features[0].raw == -1.0);
    KADOKA_REQUIRE(std::fabs(black.features[0].normalized - (-1.0 / 36.0)) < 1e-12);
    const ScoreBreakdown white = mobility_eval.evaluate(board, Player::White);
    KADOKA_REQUIRE(white.features[0].raw == 1.0);

    KADOKA_REQUIRE(pass_eval.evaluate(board, Player::Black).features[0].normalized == -1.0);
    KADOKA_REQUIRE(pass_eval.evaluate(board, Player::White).features[0].normalized == 1.0);
}

/*
{
  "責務": { "test_mobility_matches_direct": "adapter の値が mobility_features の直接の値と一致することを確かめる（既存の振る舞いを変えていない）" },
  "処理": ["中盤局面で 3 成分を求め、mobility::position_mobility の値と比べる"],
  "副作用": "なし"
}
*/
void test_mobility_matches_direct() {
    const Board board = board_from_rows(6, kMidRows);
    const mobility::PositionMobility direct = mobility::position_mobility(board, Player::Black);
    const Evaluator mobility_eval = single_feature_evaluator(
        "mobility", make_mobility_feature(MobilityComponent::Mobility));
    const Evaluator potential_eval = single_feature_evaluator(
        "potential_mobility", make_mobility_feature(MobilityComponent::PotentialMobility));
    const ScoreBreakdown m = mobility_eval.evaluate(board, Player::Black);
    const ScoreBreakdown p = potential_eval.evaluate(board, Player::Black);
    KADOKA_REQUIRE(m.features[0].raw == static_cast<double>(direct.mobility_diff));
    KADOKA_REQUIRE(m.features[0].normalized == direct.mobility_diff_normalized);
    KADOKA_REQUIRE(p.features[0].raw == static_cast<double>(direct.potential_diff));
    KADOKA_REQUIRE(p.features[0].normalized == direct.potential_diff_normalized);
}

/*
{
  "責務": { "test_color_inversion": "色を入れ替えて視点も入れ替えると、全成分の符号が反転することを確かめる" },
  "処理": ["黒視点の値 v に対し、白視点（同じ盤面）と色反転盤面の黒視点の値がともに -v になる"],
  "副作用": "なし"
}
*/
void test_color_inversion() {
    const Board board = board_from_rows(6, kMidRows);
    const Board inverted = invert_board(board);
    for (const MobilityComponent component :
         {MobilityComponent::Mobility, MobilityComponent::PotentialMobility, MobilityComponent::PassPressure}) {
        const std::shared_ptr<IEvalFeature> feature = make_mobility_feature(component);
        const Evaluator eval = single_feature_evaluator(feature->id(), feature);
        const double black_value = eval.evaluate(board, Player::Black).features[0].normalized;
        const double white_value = eval.evaluate(board, Player::White).features[0].normalized;
        const double inverted_value = eval.evaluate(inverted, Player::White).features[0].normalized;
        KADOKA_REQUIRE(white_value == -black_value);
        KADOKA_REQUIRE(inverted_value == black_value);
    }
}

/*
{
  "責務": { "test_symmetry": "盤面を転置しても値が変わらないことを確かめる（対称性）" },
  "副作用": "なし"
}
*/
void test_symmetry() {
    const Evaluator eval = single_feature_evaluator(
        "mobility", make_mobility_feature(MobilityComponent::Mobility));
    // 6x6 は中盤の合成局面、8x8・10x10 は初期配置を転置して比べる
    const std::vector<Board> boards = {board_from_rows(6, kMidRows), initial_board(8), initial_board(10)};
    for (const Board& board : boards) {
        const Board transposed = transpose_board(board);
        KADOKA_REQUIRE(eval.evaluate(board, Player::Black).features[0].normalized ==
                       eval.evaluate(transposed, Player::Black).features[0].normalized);
    }
}

/*
{
  "責務": { "test_three_board_sizes": "6x6・8x8・10x10 の初期局面で、値が有限かつ [-1, 1] に収まり、合法手数の差と一致することを確かめる" },
  "副作用": "なし"
}
*/
void test_three_board_sizes() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        const Board board = initial_board(size);
        const Evaluator eval = single_feature_evaluator(
            "mobility", make_mobility_feature(MobilityComponent::Mobility));
        const ScoreBreakdown breakdown = eval.evaluate(board, Player::Black);
        const FeatureResult& feature = breakdown.features[0];
        KADOKA_REQUIRE(std::isfinite(feature.normalized));
        KADOKA_REQUIRE(feature.normalized >= -1.0 && feature.normalized <= 1.0);
        const double expected = static_cast<double>(rules::legal_moves(board, Player::Black).size()) -
                                static_cast<double>(rules::legal_moves(board, Player::White).size());
        KADOKA_REQUIRE(feature.raw == expected);
    }
}

/*
{
  "責務": { "test_disabled_feature_contributes_zero": "無効な mobility 成分は寄与 0 になることを確かめる" },
  "副作用": "なし"
}
*/
void test_disabled_feature_contributes_zero() {
    const Board board = board_from_rows(6, kMidRows);
    const Evaluator eval = single_feature_evaluator(
        "mobility", make_mobility_feature(MobilityComponent::Mobility), false);
    const ScoreBreakdown breakdown = eval.evaluate(board, Player::Black);
    KADOKA_REQUIRE(!breakdown.features[0].enabled);
    KADOKA_REQUIRE(breakdown.features[0].contribution == 0.0);
    KADOKA_REQUIRE(breakdown.total == 0.0);
}

/*
{
  "責務": { "test_feature_ids": "成分ごとの識別子と版が設計どおりであることを確かめる" },
  "副作用": "なし"
}
*/
void test_feature_ids() {
    KADOKA_REQUIRE(make_mobility_feature(MobilityComponent::Mobility)->id() == "mobility");
    KADOKA_REQUIRE(make_mobility_feature(MobilityComponent::PotentialMobility)->id() == "potential_mobility");
    KADOKA_REQUIRE(make_mobility_feature(MobilityComponent::PassPressure)->id() == "pass_pressure");
    KADOKA_REQUIRE(make_mobility_feature(MobilityComponent::Mobility)->version() == 1);
}

/*
{
  "責務": { "test_frontier_values": "黒の空きマスが 1 つだけ残る局面で、前線石の数と割合の値を手計算の値と比べる（色反転の符号も確かめる）" },
  "処理": [
    "黒は 34 石のうち空きに接する 3 石（前線）、白は角の 1 石で前線 0",
    "黒視点: frontier -3、exposure -3、ratio -3/34。白視点は frontier +3、exposure 0、ratio +3/34"
  ],
  "副作用": "なし"
}
*/
void test_frontier_values() {
    const std::vector<std::string> rows = {
        ".BBBBB",
        "BBBBBB",
        "BBBBBB",
        "BBBBBB",
        "BBBBBB",
        "BBBBBW",
    };
    const Board board = board_from_rows(6, rows);
    const Evaluator frontier_eval = single_feature_evaluator(
        "frontier", make_frontier_feature(FrontierComponent::Frontier));
    const Evaluator exposure_eval = single_feature_evaluator(
        "exposure", make_frontier_feature(FrontierComponent::Exposure));
    const Evaluator ratio_eval = single_feature_evaluator(
        "frontier_ratio", make_frontier_feature(FrontierComponent::FrontierRatio));

    const ScoreBreakdown black_frontier = frontier_eval.evaluate(board, Player::Black);
    KADOKA_REQUIRE(black_frontier.features[0].raw == -3.0);
    KADOKA_REQUIRE(std::fabs(black_frontier.features[0].normalized - (-3.0 / 36.0)) < 1e-12);
    KADOKA_REQUIRE(exposure_eval.evaluate(board, Player::Black).features[0].raw == -3.0);
    KADOKA_REQUIRE(std::fabs(ratio_eval.evaluate(board, Player::Black).features[0].normalized - (-3.0 / 34.0)) < 1e-12);

    const ScoreBreakdown white_frontier = frontier_eval.evaluate(board, Player::White);
    KADOKA_REQUIRE(white_frontier.features[0].raw == 3.0);
    KADOKA_REQUIRE(exposure_eval.evaluate(board, Player::White).features[0].raw == 0.0);
    KADOKA_REQUIRE(std::fabs(ratio_eval.evaluate(board, Player::White).features[0].normalized - (3.0 / 34.0)) < 1e-12);
}

/*
{
  "責務": { "test_frontier_zero": "空きマスが無い盤面では、前線石の値が全て 0 になることを確かめる" },
  "副作用": "なし"
}
*/
void test_frontier_zero() {
    const std::vector<std::string> rows = {
        "BWBWBW",
        "WBWBWB",
        "BWBWBW",
        "WBWBWB",
        "BWBWBW",
        "WBWBWB",
    };
    const Board board = board_from_rows(6, rows);
    for (const FrontierComponent component :
         {FrontierComponent::Frontier, FrontierComponent::FrontierRatio, FrontierComponent::Exposure}) {
        const std::shared_ptr<IEvalFeature> feature = make_frontier_feature(component);
        const Evaluator eval = single_feature_evaluator(feature->id(), feature);
        KADOKA_REQUIRE(eval.evaluate(board, Player::Black).features[0].normalized == 0.0);
        KADOKA_REQUIRE(eval.evaluate(board, Player::White).features[0].raw == 0.0);
    }
}

/*
{
  "責務": { "test_frontier_color_inversion": "色を入れ替えて視点も入れ替えると、前線石の全成分の符号が反転することを確かめる" },
  "副作用": "なし"
}
*/
void test_frontier_color_inversion() {
    const Board board = board_from_rows(6, kMidRows);
    const Board inverted = invert_board(board);
    for (const FrontierComponent component :
         {FrontierComponent::Frontier, FrontierComponent::FrontierRatio, FrontierComponent::Exposure}) {
        const std::shared_ptr<IEvalFeature> feature = make_frontier_feature(component);
        const Evaluator eval = single_feature_evaluator(feature->id(), feature);
        const double black_value = eval.evaluate(board, Player::Black).features[0].normalized;
        const double white_value = eval.evaluate(board, Player::White).features[0].normalized;
        KADOKA_REQUIRE(eval.evaluate(inverted, Player::White).features[0].normalized == black_value);
        // 露出（exposure）は手番側の石数で負になるので、白視点は黒視点と同じ符号規則に従う
        if (component != FrontierComponent::Exposure) {
            KADOKA_REQUIRE(white_value == -black_value);
        } else {
            KADOKA_REQUIRE(black_value <= 0.0 && white_value <= 0.0);
        }
    }
}

/*
{
  "責務": { "test_frontier_symmetry": "盤面を転置しても前線石の値が変わらないことを確かめる（対称性）" },
  "副作用": "なし"
}
*/
void test_frontier_symmetry() {
    const Evaluator eval = single_feature_evaluator(
        "frontier", make_frontier_feature(FrontierComponent::Frontier));
    const std::vector<Board> boards = {board_from_rows(6, kMidRows), initial_board(8), initial_board(10)};
    for (const Board& board : boards) {
        KADOKA_REQUIRE(eval.evaluate(board, Player::Black).features[0].normalized ==
                       eval.evaluate(transpose_board(board), Player::Black).features[0].normalized);
    }
}

/*
{
  "責務": { "test_frontier_three_sizes": "6x6・8x8・10x10 の初期局面で、前線石の値が有限かつ [-1, 1] に収まり、中央 4 石は全て前線になることを確かめる" },
  "副作用": "なし"
}
*/
void test_frontier_three_sizes() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        const Board board = initial_board(size);
        const Evaluator frontier_eval = single_feature_evaluator(
            "frontier", make_frontier_feature(FrontierComponent::Frontier));
        const Evaluator exposure_eval = single_feature_evaluator(
            "exposure", make_frontier_feature(FrontierComponent::Exposure));
        const FeatureResult frontier = frontier_eval.evaluate(board, Player::Black).features[0];
        const FeatureResult exposure = exposure_eval.evaluate(board, Player::Black).features[0];
        KADOKA_REQUIRE(std::isfinite(frontier.normalized) && frontier.normalized >= -1.0 && frontier.normalized <= 1.0);
        KADOKA_REQUIRE(std::isfinite(exposure.normalized) && exposure.normalized >= -1.0 && exposure.normalized <= 0.0);
        // 中央 4 石（黒 2・白 2）は全て前線なので、手番側の前線は 2、差は 0
        KADOKA_REQUIRE(frontier.raw == 0.0);
        KADOKA_REQUIRE(exposure.raw == -2.0);
    }
}

/*
{
  "責務": { "test_frontier_ids": "前線石の成分ごとの識別子と版が設計どおりであることを確かめる" },
  "副作用": "なし"
}
*/
void test_frontier_ids() {
    KADOKA_REQUIRE(make_frontier_feature(FrontierComponent::Frontier)->id() == "frontier");
    KADOKA_REQUIRE(make_frontier_feature(FrontierComponent::FrontierRatio)->id() == "frontier_ratio");
    KADOKA_REQUIRE(make_frontier_feature(FrontierComponent::Exposure)->id() == "exposure");
    KADOKA_REQUIRE(make_frontier_feature(FrontierComponent::Exposure)->version() == 1);
}

/*
{
  "責務": { "corner_edge_evaluator": "隅・X/C・辺の成分を 1 つ持つ評価器を作る（テスト用）" },
  "引数": { "component": "成分" },
  "戻り値": { "Evaluator": "作った評価器" },
  "副作用": "なし"
}
*/
Evaluator corner_edge_evaluator(CornerEdgeComponent component) {
    const std::shared_ptr<IEvalFeature> feature = make_corner_edge_feature(component);
    return single_feature_evaluator(feature->id(), feature);
}

// 6x6: 白 (1,1) が隅 (0,0) の X、黒 (2,2) が対角線の先。黒は (0,0) に打てる
const std::vector<std::string> kCornerAccessRows = {
    "......",
    ".W....",
    "..B...",
    "......",
    "......",
    "......",
};

/*
{
  "責務": { "test_corner_values": "黒が隅を 1 つ持つ局面で、隅の石の差の raw と normalized を確かめる" },
  "処理": ["黒視点: raw 1、normalized 1/4。白視点は符号が反転する"],
  "副作用": "なし"
}
*/
void test_corner_values() {
    const Board board = board_from_rows(6, {"B.....", "......", "......", "......", "......", "......"});
    const Evaluator eval = corner_edge_evaluator(CornerEdgeComponent::Corner);
    const FeatureResult black = eval.evaluate(board, Player::Black).features[0];
    KADOKA_REQUIRE(black.raw == 1.0);
    KADOKA_REQUIRE(black.normalized == 0.25);
    KADOKA_REQUIRE(eval.evaluate(board, Player::White).features[0].normalized == -0.25);
}

/*
{
  "責務": { "test_corner_access_and_xc_risk": "黒が隅（0,0）に打てて、白の X が危険な局面で、打てる隅と危険な X/C の値を確かめる" },
  "処理": ["打てる隅: 黒 1・白 0（raw 1、normalized 1/4）", "危険な X/C: 白の X が 1（黒視点 raw 1、normalized 1/12）"],
  "副作用": "なし"
}
*/
void test_corner_access_and_xc_risk() {
    const Board board = board_from_rows(6, kCornerAccessRows);
    const Evaluator access = corner_edge_evaluator(CornerEdgeComponent::CornerAccess);
    const FeatureResult access_black = access.evaluate(board, Player::Black).features[0];
    KADOKA_REQUIRE(access_black.raw == 1.0);
    KADOKA_REQUIRE(access_black.normalized == 0.25);
    KADOKA_REQUIRE(access.evaluate(board, Player::White).features[0].normalized == -0.25);

    const Evaluator xc = corner_edge_evaluator(CornerEdgeComponent::XcRisk);
    const FeatureResult xc_black = xc.evaluate(board, Player::Black).features[0];
    KADOKA_REQUIRE(xc_black.raw == 1.0);
    KADOKA_REQUIRE(std::fabs(xc_black.normalized - 1.0 / 12.0) < 1e-12);
    KADOKA_REQUIRE(xc.evaluate(board, Player::White).features[0].normalized < 0.0);
}

/*
{
  "責務": { "test_safe_xc": "隅が埋まっている時は、隣の X/C を危険とみなさないことを確かめる（固定の悪手扱いをしない）" },
  "処理": ["黒が隅 (0,0) を持ち、白が X (1,1) にいる局面で、危険な X/C の値は 0"],
  "副作用": "なし"
}
*/
void test_safe_xc() {
    const Board board = board_from_rows(6, {"B.....", ".W....", "......", "......", "......", "......"});
    const Evaluator xc = corner_edge_evaluator(CornerEdgeComponent::XcRisk);
    KADOKA_REQUIRE(xc.evaluate(board, Player::Black).features[0].normalized == 0.0);
    KADOKA_REQUIRE(xc.evaluate(board, Player::White).features[0].normalized == 0.0);
}

/*
{
  "責務": { "test_edge_values": "辺（隅を除く）の石の差の raw と normalized を確かめる" },
  "処理": ["黒の辺の石 2、白の辺の石 1（隅ではない）: 黒視点 raw 1、normalized 1/16（辺のマス数 4 * (6 - 2) = 16）"],
  "副作用": "なし"
}
*/
void test_edge_values() {
    const Board board = board_from_rows(6, {"..BB..", "......", "......", "......", "......", ".W...."});
    const Evaluator eval = corner_edge_evaluator(CornerEdgeComponent::Edge);
    const FeatureResult black = eval.evaluate(board, Player::Black).features[0];
    KADOKA_REQUIRE(black.raw == 1.0);
    KADOKA_REQUIRE(black.normalized == 1.0 / 16.0);
    KADOKA_REQUIRE(eval.evaluate(board, Player::White).features[0].raw == -1.0);
}

/*
{
  "責務": { "test_corner_edge_color_inversion": "色を入れ替えて視点も入れ替えると、隅・X/C・辺の全成分の符号が反転することを確かめる" },
  "副作用": "なし"
}
*/
void test_corner_edge_color_inversion() {
    const std::vector<Board> boards = {board_from_rows(6, kCornerAccessRows), board_from_rows(6, kMidRows)};
    for (const Board& board : boards) {
        const Board inverted = invert_board(board);
        for (const CornerEdgeComponent component :
             {CornerEdgeComponent::Corner, CornerEdgeComponent::CornerAccess,
              CornerEdgeComponent::XcRisk, CornerEdgeComponent::Edge}) {
            const Evaluator eval = corner_edge_evaluator(component);
            const double black_value = eval.evaluate(board, Player::Black).features[0].normalized;
            KADOKA_REQUIRE(eval.evaluate(board, Player::White).features[0].normalized == -black_value);
            KADOKA_REQUIRE(eval.evaluate(inverted, Player::White).features[0].normalized == black_value);
        }
    }
}

/*
{
  "責務": { "test_corner_edge_symmetry": "盤面を転置しても隅・X/C・辺の値が変わらないことを確かめる（対称性）" },
  "副作用": "なし"
}
*/
void test_corner_edge_symmetry() {
    const Board board = board_from_rows(6, kCornerAccessRows);
    const Board transposed = transpose_board(board);
    for (const CornerEdgeComponent component :
         {CornerEdgeComponent::Corner, CornerEdgeComponent::CornerAccess,
          CornerEdgeComponent::XcRisk, CornerEdgeComponent::Edge}) {
        const Evaluator eval = corner_edge_evaluator(component);
        KADOKA_REQUIRE(eval.evaluate(board, Player::Black).features[0].normalized ==
                       eval.evaluate(transposed, Player::Black).features[0].normalized);
    }
}

/*
{
  "責務": { "test_corner_edge_three_sizes": "6x6・8x8・10x10 の初期局面で、全成分が有限かつ [-1, 1] に収まり、隅や辺がまだ無いので 0 になることを確かめる" },
  "副作用": "なし"
}
*/
void test_corner_edge_three_sizes() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        const Board board = initial_board(size);
        for (const CornerEdgeComponent component :
             {CornerEdgeComponent::Corner, CornerEdgeComponent::CornerAccess,
              CornerEdgeComponent::XcRisk, CornerEdgeComponent::Edge}) {
            const FeatureResult result = corner_edge_evaluator(component).evaluate(board, Player::Black).features[0];
            KADOKA_REQUIRE(std::isfinite(result.normalized));
            KADOKA_REQUIRE(result.normalized >= -1.0 && result.normalized <= 1.0);
            KADOKA_REQUIRE(result.raw == 0.0);
        }
    }
}

/*
{
  "責務": { "test_corner_edge_ids": "隅・X/C・辺の成分ごとの識別子と版が設計どおりであることを確かめる" },
  "副作用": "なし"
}
*/
void test_corner_edge_ids() {
    KADOKA_REQUIRE(make_corner_edge_feature(CornerEdgeComponent::Corner)->id() == "corner");
    KADOKA_REQUIRE(make_corner_edge_feature(CornerEdgeComponent::CornerAccess)->id() == "corner_access");
    KADOKA_REQUIRE(make_corner_edge_feature(CornerEdgeComponent::XcRisk)->id() == "xc_risk");
    KADOKA_REQUIRE(make_corner_edge_feature(CornerEdgeComponent::Edge)->id() == "edge");
    KADOKA_REQUIRE(make_corner_edge_feature(CornerEdgeComponent::Edge)->version() == 1);
}

/*
{
  "責務": { "stable_evaluator": "安定石の feature（make_stable_feature）を 1 つ持つ評価器を作る（テスト用）" },
  "引数": { "config": "安定石評価の設定", "enabled": "feature を有効にするか" },
  "戻り値": { "Evaluator": "作った評価器" },
  "副作用": "なし"
}
*/
Evaluator stable_evaluator(const stable::StableConfig& config = stable::StableConfig{}, bool enabled = true) {
    return single_feature_evaluator(make_stable_feature(config)->id(), make_stable_feature(config), enabled);
}

// 角から連なる辺（黒 3 石）は証明済みに数える。隣が空いた辺（白 1 石の下）は安定と言えない
const std::vector<std::string> kStableRows = {
    "BBB...",
    "......",
    "......",
    "......",
    "......",
    "...W..",
};

/*
{
  "責務": { "test_stable_values": "角から連なる辺の石が証明済みとして数えられ、隣が空いた石は数えられないことを確かめる" },
  "処理": ["黒視点の raw（証明済みの石数差）は 3。白視点は -3（黒の証明済みの石が白の差になる）"],
  "副作用": "なし"
}
*/
void test_stable_values() {
    const Board board = board_from_rows(6, kStableRows);
    const Evaluator eval = stable_evaluator();
    const FeatureResult black = eval.evaluate(board, Player::Black).features[0];
    KADOKA_REQUIRE(black.raw == 3.0);
    KADOKA_REQUIRE(black.normalized > 0.0 && black.normalized <= 1.0);
    const stable::StableEvaluation direct = stable::analyze_stable(board, Player::Black, stable::StableConfig{});
    KADOKA_REQUIRE(black.normalized == direct.normalized_score);
    KADOKA_REQUIRE(eval.evaluate(board, Player::White).features[0].raw == -3.0);
}

/*
{
  "責務": { "test_stable_disabled": "安定石の成分を無効にすると寄与が 0 になることを確かめる" },
  "副作用": "なし"
}
*/
void test_stable_disabled() {
    const Board board = board_from_rows(6, kStableRows);
    const ScoreBreakdown breakdown = stable_evaluator(stable::StableConfig{}, false).evaluate(board, Player::Black);
    KADOKA_REQUIRE(breakdown.features[0].contribution == 0.0);
    KADOKA_REQUIRE(breakdown.total == 0.0);
}

/*
{
  "責務": { "test_stable_color_inversion": "色を入れ替えて視点も入れ替えると、安定石の値の符号が反転することを確かめる" },
  "副作用": "なし"
}
*/
void test_stable_color_inversion() {
    const Board board = board_from_rows(6, kStableRows);
    const Board inverted = invert_board(board);
    const Evaluator eval = stable_evaluator();
    const double black = eval.evaluate(board, Player::Black).features[0].normalized;
    KADOKA_REQUIRE(eval.evaluate(board, Player::White).features[0].normalized == -black);
    KADOKA_REQUIRE(eval.evaluate(inverted, Player::White).features[0].normalized == black);
}

/*
{
  "責務": { "test_stable_symmetry": "盤面を転置しても安定石の値が変わらないことを確かめる（対称性）" },
  "副作用": "なし"
}
*/
void test_stable_symmetry() {
    const Evaluator eval = stable_evaluator();
    const Board board = board_from_rows(6, kStableRows);
    KADOKA_REQUIRE(eval.evaluate(board, Player::Black).features[0].normalized ==
                   eval.evaluate(transpose_board(board), Player::Black).features[0].normalized);
}

/*
{
  "責務": { "test_stable_three_sizes": "6x6・8x8・10x10 の初期局面で、値が有限かつ [-1, 1] に収まり、安定石が無いので raw が 0 になることを確かめる" },
  "副作用": "なし"
}
*/
void test_stable_three_sizes() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        const FeatureResult result = stable_evaluator().evaluate(initial_board(size), Player::Black).features[0];
        KADOKA_REQUIRE(std::isfinite(result.normalized));
        KADOKA_REQUIRE(result.normalized >= -1.0 && result.normalized <= 1.0);
        KADOKA_REQUIRE(result.raw == 0.0);
    }
}

/*
{
  "責務": { "test_stable_ids": "安定石の feature の識別子と版（profile_version）が設計どおりであることを確かめる" },
  "副作用": "なし"
}
*/
void test_stable_ids() {
    const std::shared_ptr<IEvalFeature> feature = make_stable_feature();
    KADOKA_REQUIRE(feature->id() == "stable");
    KADOKA_REQUIRE(feature->version() == 1);
}

/*
{
  "責務": { "tempo_disc_evaluator": "終盤の parity・石差の成分を 1 つ持つ評価器を作る（テスト用）" },
  "引数": { "component": "成分" },
  "戻り値": { "Evaluator": "作った評価器" },
  "副作用": "なし"
}
*/
Evaluator tempo_disc_evaluator(TempoDiscComponent component) {
    const std::shared_ptr<IEvalFeature> feature = make_tempo_disc_feature(component);
    return single_feature_evaluator(feature->id(), feature);
}

// 6x6: 空きが 3 マス（(0,4)・(0,5)・(1,5) の 1 領域、奇数）。黒 33 石・白 0 石
const std::vector<std::string> kParityOddRows = {
    "BBBB..",
    "BBBBB.",
    "BBBBBB",
    "BBBBBB",
    "BBBBBB",
    "BBBBBB",
};

// 6x6: 空きは奇数の 1 領域（(2,4)）と偶数の 1 領域（(5,4)・(5,5)）
const std::vector<std::string> kParityMixedRows = {
    "BBBBBB",
    "BBBBBB",
    "BBBB.B",
    "BBBBBB",
    "BBBBBB",
    "BBBB..",
};

/*
{
  "責務": { "test_region_parity_values": "奇数の領域と偶数の領域の数から、parity の raw と normalized を確かめる" },
  "処理": ["奇数 1 領域: raw 1、normalized 1", "奇数 1・偶数 1: raw 0、normalized 0"],
  "副作用": "なし"
}
*/
void test_region_parity_values() {
    const Evaluator eval = tempo_disc_evaluator(TempoDiscComponent::RegionParity);
    const FeatureResult odd = eval.evaluate(board_from_rows(6, kParityOddRows), Player::Black).features[0];
    KADOKA_REQUIRE(odd.raw == 1.0);
    KADOKA_REQUIRE(odd.normalized == 1.0);
    const FeatureResult mixed = eval.evaluate(board_from_rows(6, kParityMixedRows), Player::Black).features[0];
    KADOKA_REQUIRE(mixed.raw == 0.0);
    KADOKA_REQUIRE(mixed.normalized == 0.0);
}

/*
{
  "責務": { "test_region_parity_three_sizes": "6x6・8x8・10x10 の初期局面（空きは 1 つの連結領域で偶数）で、raw が -1 になることを確かめる" },
  "副作用": "なし"
}
*/
void test_region_parity_three_sizes() {
    const Evaluator eval = tempo_disc_evaluator(TempoDiscComponent::RegionParity);
    for (const std::size_t size : {6U, 8U, 10U}) {
        const FeatureResult result = eval.evaluate(initial_board(size), Player::Black).features[0];
        KADOKA_REQUIRE(result.raw == -1.0);
        KADOKA_REQUIRE(result.normalized == -1.0);
    }
}

/*
{
  "責務": { "test_empty_parity_values": "空きマス数の偶奇と終盤の重みから、empty_parity の値を確かめる" },
  "処理": ["空き 3（奇数）: raw 1、normalized は 1 - 3/36", "空き 32（偶数・6x6 初期）: raw -1、normalized は -(1 - 32/36)"],
  "副作用": "なし"
}
*/
void test_empty_parity_values() {
    const Evaluator eval = tempo_disc_evaluator(TempoDiscComponent::EmptyParity);
    const FeatureResult odd = eval.evaluate(board_from_rows(6, kParityOddRows), Player::Black).features[0];
    KADOKA_REQUIRE(odd.raw == 1.0);
    KADOKA_REQUIRE(std::fabs(odd.normalized - (1.0 - 3.0 / 36.0)) < 1e-12);
    const FeatureResult even = eval.evaluate(initial_board(6), Player::Black).features[0];
    KADOKA_REQUIRE(even.raw == -1.0);
    KADOKA_REQUIRE(std::fabs(even.normalized + (1.0 - 32.0 / 36.0)) < 1e-12);
}

/*
{
  "責務": { "test_late_disc_values": "石差を終盤の重みで掛けた値を確かめる（黒 33・白 0 の局面）" },
  "処理": ["黒視点: raw 33、normalized は (33/36) * (33/36)。白視点は raw -33 と符号が反転する"],
  "副作用": "なし"
}
*/
void test_late_disc_values() {
    const Evaluator eval = tempo_disc_evaluator(TempoDiscComponent::LateDisc);
    const Board board = board_from_rows(6, kParityOddRows);
    const FeatureResult black = eval.evaluate(board, Player::Black).features[0];
    KADOKA_REQUIRE(black.raw == 33.0);
    KADOKA_REQUIRE(std::fabs(black.normalized - (33.0 / 36.0) * (33.0 / 36.0)) < 1e-12);
    const FeatureResult white = eval.evaluate(board, Player::White).features[0];
    KADOKA_REQUIRE(white.raw == -33.0);
    KADOKA_REQUIRE(white.normalized == -black.normalized);
}

/*
{
  "責務": { "test_tempo_disc_color_inversion": "色を入れ替えると、反転した盤面の白視点が元の黒視点と一致することを確かめる（parity は手番側の前提のため同じ視点の対応で検査する）" },
  "副作用": "なし"
}
*/
void test_tempo_disc_color_inversion() {
    const Board board = board_from_rows(6, kMidRows);
    const Board inverted = invert_board(board);
    for (const TempoDiscComponent component :
         {TempoDiscComponent::RegionParity, TempoDiscComponent::EmptyParity, TempoDiscComponent::LateDisc}) {
        const Evaluator eval = tempo_disc_evaluator(component);
        KADOKA_REQUIRE(eval.evaluate(inverted, Player::White).features[0].normalized ==
                       eval.evaluate(board, Player::Black).features[0].normalized);
    }
    // 石差だけは視点を入れ替えると符号が反転する
    const Evaluator late = tempo_disc_evaluator(TempoDiscComponent::LateDisc);
    KADOKA_REQUIRE(late.evaluate(board, Player::White).features[0].normalized ==
                   -late.evaluate(board, Player::Black).features[0].normalized);
}

/*
{
  "責務": { "test_tempo_disc_symmetry": "盤面を転置しても parity と石差の値が変わらないことを確かめる（対称性）" },
  "副作用": "なし"
}
*/
void test_tempo_disc_symmetry() {
    const std::vector<Board> boards = {board_from_rows(6, kParityMixedRows), board_from_rows(6, kMidRows)};
    for (const Board& board : boards) {
        for (const TempoDiscComponent component :
             {TempoDiscComponent::RegionParity, TempoDiscComponent::EmptyParity, TempoDiscComponent::LateDisc}) {
            const Evaluator eval = tempo_disc_evaluator(component);
            KADOKA_REQUIRE(eval.evaluate(board, Player::Black).features[0].normalized ==
                           eval.evaluate(transpose_board(board), Player::Black).features[0].normalized);
        }
    }
}

/*
{
  "責務": { "test_tempo_disc_three_sizes": "6x6・8x8・10x10 の初期局面で、全成分が有限かつ [-1, 1] に収まることを確かめる" },
  "副作用": "なし"
}
*/
void test_tempo_disc_three_sizes() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        const Board board = initial_board(size);
        for (const TempoDiscComponent component :
             {TempoDiscComponent::RegionParity, TempoDiscComponent::EmptyParity, TempoDiscComponent::LateDisc}) {
            const double value = tempo_disc_evaluator(component).evaluate(board, Player::Black).features[0].normalized;
            KADOKA_REQUIRE(std::isfinite(value) && value >= -1.0 && value <= 1.0);
        }
    }
}

/*
{
  "責務": { "test_tempo_disc_ids": "parity・石差の成分ごとの識別子と版が設計どおりであることを確かめる" },
  "副作用": "なし"
}
*/
void test_tempo_disc_ids() {
    KADOKA_REQUIRE(make_tempo_disc_feature(TempoDiscComponent::RegionParity)->id() == "region_parity");
    KADOKA_REQUIRE(make_tempo_disc_feature(TempoDiscComponent::EmptyParity)->id() == "empty_parity");
    KADOKA_REQUIRE(make_tempo_disc_feature(TempoDiscComponent::LateDisc)->id() == "late_disc");
    KADOKA_REQUIRE(make_tempo_disc_feature(TempoDiscComponent::LateDisc)->version() == 1);
}

/*
{
  "責務": { "test_stable_diagnostics": "安定石の成分が score breakdown の診断（evalcore.feature.stable）に現れることを確かめる" },
  "副作用": "なし"
}
*/
void test_stable_diagnostics() {
    const ScoreBreakdown breakdown = stable_evaluator().evaluate(board_from_rows(6, kStableRows), Player::Black);
    bool found = false;
    for (const AIDiagnostic& diagnostic : breakdown_diagnostics(breakdown)) {
        found = found || diagnostic.key == "evalcore.feature.stable";
    }
    KADOKA_REQUIRE(found);
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"mobility_values", test_mobility_values},
        {"mobility_matches_direct", test_mobility_matches_direct},
        {"color_inversion", test_color_inversion},
        {"symmetry", test_symmetry},
        {"three_board_sizes", test_three_board_sizes},
        {"disabled_feature_contributes_zero", test_disabled_feature_contributes_zero},
        {"feature_ids", test_feature_ids},
        {"frontier_values", test_frontier_values},
        {"frontier_zero", test_frontier_zero},
        {"frontier_color_inversion", test_frontier_color_inversion},
        {"frontier_symmetry", test_frontier_symmetry},
        {"frontier_three_sizes", test_frontier_three_sizes},
        {"frontier_ids", test_frontier_ids},
        {"corner_values", test_corner_values},
        {"corner_access_and_xc_risk", test_corner_access_and_xc_risk},
        {"safe_xc", test_safe_xc},
        {"edge_values", test_edge_values},
        {"corner_edge_color_inversion", test_corner_edge_color_inversion},
        {"corner_edge_symmetry", test_corner_edge_symmetry},
        {"corner_edge_three_sizes", test_corner_edge_three_sizes},
        {"corner_edge_ids", test_corner_edge_ids},
        {"stable_values", test_stable_values},
        {"stable_disabled", test_stable_disabled},
        {"stable_color_inversion", test_stable_color_inversion},
        {"stable_symmetry", test_stable_symmetry},
        {"stable_three_sizes", test_stable_three_sizes},
        {"stable_ids", test_stable_ids},
        {"stable_diagnostics", test_stable_diagnostics},
        {"region_parity_values", test_region_parity_values},
        {"region_parity_three_sizes", test_region_parity_three_sizes},
        {"empty_parity_values", test_empty_parity_values},
        {"late_disc_values", test_late_disc_values},
        {"tempo_disc_color_inversion", test_tempo_disc_color_inversion},
        {"tempo_disc_symmetry", test_tempo_disc_symmetry},
        {"tempo_disc_three_sizes", test_tempo_disc_three_sizes},
        {"tempo_disc_ids", test_tempo_disc_ids},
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
