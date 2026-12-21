#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/evaluator_core.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/types.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::evalcore;

namespace {

/*
{
  "責務": { "disc_value": "石数差を盤面マス数で割った値を feature の値にする（合成テスト用）" },
  "引数": { "context": "評価の文脈" },
  "戻り値": { "FeatureValue": "raw=石数差、normalized=石数差/マス数" },
  "副作用": "なし"
}
*/
FeatureValue disc_value(const EvaluationContext& context) {
    const double own = static_cast<double>(context.board->count(to_cell(context.side)));
    const double other = static_cast<double>(context.board->count(to_cell(opponent(context.side))));
    return FeatureValue{own - other, (own - other) / static_cast<double>(context.board_size * context.board_size)};
}

/*
{
  "責務": { "mobility_value": "着手可能数の差を正規化して feature の値にする（合成テスト用）" },
  "引数": { "context": "評価の文脈" },
  "戻り値": { "FeatureValue": "raw=着手可能数の差、normalized=差/(和+1)" },
  "副作用": "なし"
}
*/
FeatureValue mobility_value(const EvaluationContext& context) {
    const double own = static_cast<double>(rules::legal_moves(*context.board, context.side).size());
    const double other = static_cast<double>(rules::legal_moves(*context.board, opponent(context.side)).size());
    return FeatureValue{own - other, (own - other) / (own + other + 1.0)};
}

/*
{
  "責務": { "bad_value": "非有限の値を返す不正な feature（合成テスト用）" },
  "引数": { "context": "評価の文脈（使わない）" },
  "戻り値": { "FeatureValue": "NaN の値" },
  "副作用": "なし"
}
*/
FeatureValue bad_value(const EvaluationContext&) {
    return FeatureValue{0.0, std::numeric_limits<double>::quiet_NaN()};
}

/*
{
  "責務": { "make_knot": "phase の座標と disc・mobility の weight から knot を作る" },
  "引数": { "position": "座標", "disc": "disc の weight", "mobility": "mobility の weight" },
  "戻り値": { "PhaseKnot": "knot" },
  "副作用": "なし"
}
*/
PhaseKnot make_knot(double position, double disc, double mobility) {
    PhaseKnot knot;
    knot.position = position;
    knot.weights = {{"disc", disc}, {"mobility", mobility}};
    return knot;
}

/*
{
  "責務": { "make_profile": "盤面サイズ別の profile（終盤は disc、序盤は mobility を重視）を作る" },
  "引数": { "size": "盤面の一辺" },
  "戻り値": { "BoardProfile": "profile" },
  "副作用": "なし"
}
*/
BoardProfile make_profile(std::size_t size) {
    BoardProfile profile;
    profile.board_size = size;
    const double cells = static_cast<double>(size * size);
    profile.knots = {make_knot(0.0, 2.0, 0.0), make_knot(cells / 2.0, 1.0, 1.0), make_knot(cells, 0.0, 2.0)};
    profile.interactions = {InteractionSpec{"disc-x-mobility", "disc", "mobility", 0.5}};
    return profile;
}

/*
{
  "責務": { "make_config": "6x6・8x8・10x10 の profile を持つ設定を作る" },
  "戻り値": { "EvaluatorConfig": "設定" },
  "副作用": "なし"
}
*/
EvaluatorConfig make_config() {
    EvaluatorConfig config;
    config.evaluator_id = "synthetic";
    config.features = {FeatureSetting{"disc", 1, true}, FeatureSetting{"mobility", 2, true}};
    config.profiles = {make_profile(6), make_profile(8), make_profile(10)};
    return config;
}

/*
{
  "責務": { "make_features": "合成 feature の実装（disc 版1、mobility 版2）を作る" },
  "戻り値": { "vector<shared_ptr<IEvalFeature>>": "実装" },
  "副作用": "なし"
}
*/
std::vector<std::shared_ptr<IEvalFeature>> make_features() {
    return {std::make_shared<FunctionFeature>("disc", 1, &disc_value),
            std::make_shared<FunctionFeature>("mobility", 2, &mobility_value)};
}

/*
{
  "責務": { "board_from_cells": "n*n 文字（. 空き・B 黒・W 白）を行優先で盤面にする" },
  "引数": { "size": "盤面の一辺", "cells": "行優先の文字列" },
  "戻り値": { "Board": "盤面" },
  "副作用": "なし"
}
*/
Board board_from_cells(std::size_t size, const std::string& cells) {
    KADOKA_REQUIRE(cells.size() == size * size);
    Board board(size);
    for (std::size_t i = 0; i < cells.size(); ++i) {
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
  "責務": { "swap_colors": "盤面の黒と白を入れ替える" },
  "引数": { "board": "元の盤面" },
  "戻り値": { "Board": "色反転後の盤面" },
  "副作用": "なし"
}
*/
Board swap_colors(const Board& board) {
    Board out(board.size());
    for (std::size_t r = 0; r < board.size(); ++r) {
        for (std::size_t c = 0; c < board.size(); ++c) {
            const Cell cell = board.at(Position{r, c});
            Cell flipped = cell;
            if (cell == Cell::Black) {
                flipped = Cell::White;
            } else if (cell == Cell::White) {
                flipped = Cell::Black;
            }
            out.set(Position{r, c}, flipped);
        }
    }
    return out;
}

/*
{
  "責務": { "expect_invalid": "関数が std::invalid_argument を投げることを確かめる" },
  "引数": { "action": "実行する関数" },
  "副作用": "なし"
}
*/
void expect_invalid(const std::function<void()>& action) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

// 設定の文字列化と読み戻しが一致し、hash も一致する
void test_config_round_trip() {
    const EvaluatorConfig config = make_config();
    const std::string text = evaluator_config_to_text(config);
    const EvaluatorConfig parsed = evaluator_config_from_text(text);
    KADOKA_REQUIRE(evaluator_config_to_text(parsed) == text);
    KADOKA_REQUIRE(evaluator_config_hash(parsed) == evaluator_config_hash(config));
    KADOKA_REQUIRE(evaluator_config_hash(config).rfind("sha256:", 0) == 0);
    // weight を 1 つ変えると hash が変わる
    EvaluatorConfig changed = config;
    changed.profiles[0].knots[0].weights["disc"] = 2.5;
    KADOKA_REQUIRE(evaluator_config_hash(changed) != evaluator_config_hash(config));
    // 17 桁の書式で小数も欠けずに戻る
    changed.profiles[0].knots[0].weights["disc"] = 0.1 + 0.2;
    const EvaluatorConfig back = evaluator_config_from_text(evaluator_config_to_text(changed));
    KADOKA_REQUIRE(back.profiles[0].knots[0].weights.at("disc") == 0.1 + 0.2);
}

// 不正な設定は全て拒否される
void test_invalid_config() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    EvaluatorConfig c = make_config();
    c.profiles[0].knots[1].weights["disc"] = nan;
    expect_invalid([&] { validate_evaluator_config(c); });
    c = make_config();
    c.profiles[1].knots[0].weights["mobility"] = inf;
    expect_invalid([&] { validate_evaluator_config(c); });
    c = make_config();
    c.profiles[0].interactions[0].weight = nan;
    expect_invalid([&] { validate_evaluator_config(c); });
    c = make_config();
    c.evaluator_id = "Bad Id";
    expect_invalid([&] { validate_evaluator_config(c); });
    c = make_config();
    c.profiles[0].board_size = 7;
    expect_invalid([&] { validate_evaluator_config(c); });
    c = make_config();
    c.profiles[1].board_size = 6;  // 重複
    expect_invalid([&] { validate_evaluator_config(c); });
    c = make_config();
    c.profiles[0].knots[1].position = 0.0;  // 昇順でない
    expect_invalid([&] { validate_evaluator_config(c); });
    c = make_config();
    c.profiles[0].knots[0].weights.erase("mobility");  // weight 欠落
    expect_invalid([&] { validate_evaluator_config(c); });
    c = make_config();
    c.profiles[0].knots[0].weights["ghost"] = 1.0;  // 未知の feature
    expect_invalid([&] { validate_evaluator_config(c); });
    c = make_config();
    c.profiles[0].interactions[0].feature_b = "ghost";
    expect_invalid([&] { validate_evaluator_config(c); });
    c = make_config();
    c.features[0].version = 0;
    expect_invalid([&] { validate_evaluator_config(c); });
    c = make_config();
    c.schema_version = 99;
    expect_invalid([&] { validate_evaluator_config(c); });
    // 文字列の側の不正
    expect_invalid([] { (void)evaluator_config_from_text(""); });
    expect_invalid([] { (void)evaluator_config_from_text("kadoka-evaluator-config 1\nbogus line\n"); });
    std::string text = evaluator_config_to_text(make_config());
    const std::size_t at = text.find("knot 0 ");
    KADOKA_REQUIRE(at != std::string::npos);
    text.replace(at, 6, "knot x");
    expect_invalid([&] { (void)evaluator_config_from_text(text); });
    text = evaluator_config_to_text(make_config());
    const std::size_t nan_at = text.find("disc=2");
    KADOKA_REQUIRE(nan_at != std::string::npos);
    text.replace(nan_at, 6, "disc=nan");
    expect_invalid([&] { (void)evaluator_config_from_text(text); });
}

// feature の実装が無い・版が違う・検出器が違う時は構築できない。無効な feature は実装が無くてもよい
void test_missing_feature_and_version() {
    const EvaluatorConfig config = make_config();
    expect_invalid([&] { Evaluator e(config, {std::make_shared<FunctionFeature>("disc", 1, &disc_value)}); });
    expect_invalid([&] {
        Evaluator e(config,
                    {std::make_shared<FunctionFeature>("disc", 1, &disc_value),
                     std::make_shared<FunctionFeature>("mobility", 3, &mobility_value)});
    });
    EvaluatorConfig other_detector = config;
    other_detector.phase_detector = "ply";
    expect_invalid([&] { Evaluator e(other_detector, make_features()); });
    EvaluatorConfig disabled = config;
    disabled.features[1].enabled = false;
    Evaluator ok(disabled, {std::make_shared<FunctionFeature>("disc", 1, &disc_value)});
    const ScoreBreakdown breakdown = ok.evaluate(Board(8), Player::Black);
    KADOKA_REQUIRE(!breakdown.features[1].enabled);
    KADOKA_REQUIRE(breakdown.features[1].contribution == 0.0);
    KADOKA_REQUIRE(breakdown.features[1].weight == 0.0);
}

// 無効な feature は寄与 0 で、それを使う interaction も 0
void test_disabled_feature_contributes_zero() {
    const Evaluator on(make_config(), make_features());
    EvaluatorConfig off_config = make_config();
    off_config.features[0].enabled = false;
    const Evaluator off(off_config, make_features());
    const Board board = board_from_cells(8,
        "........"
        "........"
        "..BBW..."
        "...BWW.."
        "...WBB.."
        "....B..."
        "........"
        "........");
    const ScoreBreakdown a = on.evaluate(board, Player::Black);
    const ScoreBreakdown b = off.evaluate(board, Player::Black);
    KADOKA_REQUIRE(a.features[0].contribution != 0.0);
    KADOKA_REQUIRE(b.features[0].contribution == 0.0);
    KADOKA_REQUIRE(b.interactions[0].contribution == 0.0);
    KADOKA_REQUIRE(breakdown_total_matches(b));
    // 無効化しても有効な feature の値は変わらない
    KADOKA_REQUIRE(a.features[1].contribution == b.features[1].contribution);
}

// 6x6 / 8x8 / 10x10 の profile を盤面サイズで選び、無い盤面は拒否する
void test_board_size_profiles() {
    const Evaluator evaluator(make_config(), make_features());
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        Board board(size);
        const std::size_t mid = size / 2;
        board.set(Position{mid - 1, mid - 1}, Cell::White);
        board.set(Position{mid, mid}, Cell::White);
        board.set(Position{mid - 1, mid}, Cell::Black);
        board.set(Position{mid, mid - 1}, Cell::Black);
        const ScoreBreakdown breakdown = evaluator.evaluate(board, Player::Black);
        KADOKA_REQUIRE(breakdown.board_size == size);
        KADOKA_REQUIRE(breakdown.empties == size * size - 4);
        KADOKA_REQUIRE(breakdown_total_matches(breakdown));
    }
    // 8x8 だけの設定で 6x6 を評価しても、他サイズの profile は使われない
    EvaluatorConfig only8 = make_config();
    only8.profiles = {make_profile(8)};
    const Evaluator evaluator8(only8, make_features());
    expect_invalid([&] { (void)evaluator8.evaluate(Board(6), Player::Black); });
    // profile ごとに別の weight を持てる
    EvaluatorConfig varied = make_config();
    varied.profiles[0].knots = {make_knot(0.0, 5.0, 5.0)};
    const Evaluator evaluator_varied(varied, make_features());
    Board six(6);
    six.set(Position{2, 2}, Cell::White);
    six.set(Position{3, 3}, Cell::White);
    six.set(Position{2, 3}, Cell::Black);
    six.set(Position{3, 2}, Cell::Black);
    KADOKA_REQUIRE(evaluator_varied.evaluate(six, Player::Black).features[0].weight == 5.0);
}

// phase 補間: knot 上は表の値、間は線形、範囲外は端、境界で連続
void test_phase_interpolation() {
    const std::vector<PhaseKnot> knots = {make_knot(0.0, 4.0, 0.0), make_knot(10.0, 2.0, 1.0), make_knot(30.0, 0.0, 3.0)};
    KADOKA_REQUIRE(interpolate_weights(knots, 0.0, "disc") == 4.0);
    KADOKA_REQUIRE(interpolate_weights(knots, 10.0, "disc") == 2.0);
    KADOKA_REQUIRE(interpolate_weights(knots, 5.0, "disc") == 3.0);
    KADOKA_REQUIRE(interpolate_weights(knots, 20.0, "mobility") == 2.0);
    KADOKA_REQUIRE(interpolate_weights(knots, -5.0, "disc") == 4.0);
    KADOKA_REQUIRE(interpolate_weights(knots, 99.0, "mobility") == 3.0);
    // knot の前後で weight が飛ばない
    const double eps = 1e-9;
    KADOKA_REQUIRE(std::fabs(interpolate_weights(knots, 10.0 - eps, "disc") - interpolate_weights(knots, 10.0 + eps, "disc")) < 1e-6);
    expect_invalid([&] { (void)interpolate_weights(knots, 1.0, "ghost"); });
    expect_invalid([&] { (void)interpolate_weights(knots, std::numeric_limits<double>::quiet_NaN(), "disc"); });
    expect_invalid([&] { (void)interpolate_weights({}, 1.0, "disc"); });
    // 評価の中でも、空きマスの増減で weight が連続に変わる
    const Evaluator evaluator(make_config(), make_features());
    double previous = -1.0;
    Board board(8);
    board.set(Position{3, 3}, Cell::White);
    board.set(Position{4, 4}, Cell::White);
    board.set(Position{3, 4}, Cell::Black);
    board.set(Position{4, 3}, Cell::Black);
    for (std::size_t r = 0; r < 8; ++r) {
        for (std::size_t c = 0; c < 8; ++c) {
            if (board.at(Position{r, c}) != Cell::Empty) {
                continue;
            }
            board.set(Position{r, c}, Cell::Black);
            const double weight = evaluator.evaluate(board, Player::Black).features[0].weight;
            if (previous >= 0.0) {
                // 石を 1 つ置くごとの weight の変化は線形補間の 1 区間分（2/32）以下
                KADOKA_REQUIRE(std::fabs(weight - previous) <= 2.0 / 32.0 + 1e-12);
            }
            previous = weight;
        }
    }
}

// total は component の総和と一致し、weight * normalized が各寄与になる
void test_component_sum() {
    const Evaluator evaluator(make_config(), make_features());
    const Board board = board_from_cells(8,
        "........"
        "...B...."
        "..BBW..."
        "...BWW.."
        "...WBB.."
        "....B..."
        "........"
        "........");
    for (const Player side : {Player::Black, Player::White}) {
        const ScoreBreakdown breakdown = evaluator.evaluate(board, side);
        KADOKA_REQUIRE(breakdown_total_matches(breakdown));
        double manual = 0.0;
        for (const FeatureResult& f : breakdown.features) {
            KADOKA_REQUIRE(f.contribution == f.weight * f.normalized);
            manual += f.contribution;
        }
        for (const InteractionResult& i : breakdown.interactions) {
            KADOKA_REQUIRE(i.contribution == i.weight * i.value);
            manual += i.contribution;
        }
        KADOKA_REQUIRE(manual == breakdown.total);
        KADOKA_REQUIRE(breakdown.config_hash == evaluator.config_hash());
        KADOKA_REQUIRE(breakdown.evaluator_version == "evalcore/1:synthetic:r1");
    }
    // 総和を壊した内訳は不一致になる
    ScoreBreakdown tampered = evaluator.evaluate(board, Player::Black);
    tampered.total += 0.5;
    KADOKA_REQUIRE(!breakdown_total_matches(tampered));
}

// 色を入れ替えて視点も入れ替えると同じ score になり、視点だけ変えると固定色では一致する
void test_color_inversion() {
    const Evaluator evaluator(make_config(), make_features());
    const Board board = board_from_cells(8,
        "........"
        "...B...."
        "..BBW..."
        "...BWW.."
        "...WBB.."
        "....B..."
        "........"
        "........");
    const Board inverted = swap_colors(board);
    const ScoreBreakdown a = evaluator.evaluate(board, Player::Black);
    const ScoreBreakdown b = evaluator.evaluate(inverted, Player::White);
    KADOKA_REQUIRE(a.total == b.total);
    // 固定色（黒）視点へ直す
    const ScoreBreakdown w = evaluator.evaluate(board, Player::White);
    KADOKA_REQUIRE(to_fixed_color_score(a.total, Player::Black, Player::Black) == a.total);
    KADOKA_REQUIRE(to_fixed_color_score(w.total, Player::White, Player::Black) == -w.total);
    // 対称な局面では視点を変えると符号が反転する（disc のみの設定）
    EvaluatorConfig disc_only = make_config();
    disc_only.features = {FeatureSetting{"disc", 1, true}};
    for (BoardProfile& profile : disc_only.profiles) {
        for (PhaseKnot& knot : profile.knots) {
            knot.weights.erase("mobility");
        }
        profile.interactions.clear();
    }
    const Evaluator disc_evaluator(disc_only, {std::make_shared<FunctionFeature>("disc", 1, &disc_value)});
    KADOKA_REQUIRE(disc_evaluator.evaluate(board, Player::Black).total == -disc_evaluator.evaluate(board, Player::White).total);
}

// 同じ入力を何度評価しても同じ内訳になる
void test_deterministic_repeat() {
    const Evaluator evaluator(make_config(), make_features());
    const Board board = board_from_cells(8,
        "........"
        "........"
        "..BBW..."
        "...BWW.."
        "...WBB.."
        "....B..."
        "........"
        "........");
    const ScoreBreakdown first = evaluator.evaluate(board, Player::Black);
    for (int i = 0; i < 20; ++i) {
        const ScoreBreakdown again = evaluator.evaluate(board, Player::Black);
        KADOKA_REQUIRE(again.total == first.total);
        KADOKA_REQUIRE(again.features[0].weight == first.features[0].weight);
    }
    // 同じ設定から作った別の評価器も同じ
    const Evaluator other(evaluator_config_from_text(evaluator_config_to_text(make_config())), make_features());
    KADOKA_REQUIRE(other.evaluate(board, Player::Black).total == first.total);
    KADOKA_REQUIRE(other.config_hash() == evaluator.config_hash());
}

// 不正な値を返す feature は評価を失敗させる
void test_invalid_feature_value_rejected() {
    EvaluatorConfig config = make_config();
    const Evaluator evaluator(config,
        {std::make_shared<FunctionFeature>("disc", 1, &bad_value),
         std::make_shared<FunctionFeature>("mobility", 2, &mobility_value)});
    bool thrown = false;
    try {
        (void)evaluator.evaluate(Board(8), Player::Black);
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

// 候補手ごとの内訳は合法手の数だけ出て、各総和が一致する
void test_candidate_breakdowns() {
    const Evaluator evaluator(make_config(), make_features());
    Board board(8);
    board.set(Position{3, 3}, Cell::White);
    board.set(Position{4, 4}, Cell::White);
    board.set(Position{3, 4}, Cell::Black);
    board.set(Position{4, 3}, Cell::Black);
    const std::vector<CandidateBreakdown> candidates = evaluator.evaluate_candidates(board, Player::Black);
    const std::vector<Position> moves = rules::legal_moves(board, Player::Black);
    KADOKA_REQUIRE(candidates.size() == moves.size());
    KADOKA_REQUIRE(candidates.size() == 4);
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        KADOKA_REQUIRE(candidates[i].move.row == moves[i].row && candidates[i].move.col == moves[i].col);
        KADOKA_REQUIRE(breakdown_total_matches(candidates[i].breakdown));
        KADOKA_REQUIRE(candidates[i].breakdown.empties == 59 - 0);
    }
}

// 既存の stable evaluator を feature として使え、既存の評価値を変えない
void test_stable_feature_adapter() {
    EvaluatorConfig config;
    config.evaluator_id = "stable-only";
    config.features = {FeatureSetting{"stable", 1, true}};
    PhaseKnot knot;
    knot.position = 0.0;
    knot.weights = {{"stable", 3.0}};
    BoardProfile profile;
    profile.board_size = 8;
    profile.knots = {knot};
    config.profiles = {profile};
    const Evaluator evaluator(config, {make_stable_feature()});
    const Board board = board_from_cells(8,
        "BBBB...."
        "B......."
        "........"
        "........"
        "........"
        "........"
        "........"
        "........");
    const ScoreBreakdown breakdown = evaluator.evaluate(board, Player::Black);
    const stable::StableEvaluation direct = stable::analyze_stable(board, Player::Black, stable::StableConfig{});
    KADOKA_REQUIRE(breakdown.features[0].normalized == direct.normalized_score);
    KADOKA_REQUIRE(breakdown.features[0].raw == static_cast<double>(direct.proven_diff));
    KADOKA_REQUIRE(breakdown.total == 3.0 * direct.normalized_score);
    KADOKA_REQUIRE(breakdown.total > 0.0);
}

// 診断は version・hash・feature・total を含む
void test_diagnostics() {
    const Evaluator evaluator(make_config(), make_features());
    const ScoreBreakdown breakdown = evaluator.evaluate(Board(8), Player::Black);
    const std::vector<AIDiagnostic> diagnostics = breakdown_diagnostics(breakdown);
    bool has_version = false, has_hash = false, has_total = false, has_feature = false, has_interaction = false;
    for (const AIDiagnostic& d : diagnostics) {
        has_version = has_version || (d.key == "evalcore.version" && d.value == "evalcore/1:synthetic:r1");
        has_hash = has_hash || (d.key == "evalcore.config_hash" && d.value == evaluator.config_hash());
        has_total = has_total || d.key == "evalcore.total";
        has_feature = has_feature || d.key == "evalcore.feature.disc";
        has_interaction = has_interaction || d.key == "evalcore.interaction.disc-x-mobility";
    }
    KADOKA_REQUIRE(has_version && has_hash && has_total && has_feature && has_interaction);
}

// 非学習: 基盤の実装が学習済みデータ・モデルへ依存する include を持たない
void test_no_learned_dependency() {
    // Windows の __FILE__ は区切りが \ なので、/ に揃えてから tests/ の位置を探す
    std::string here = __FILE__;
    std::replace(here.begin(), here.end(), '\\', '/');
    const std::string dir = here.substr(0, here.rfind("/tests/")) + "/kadoka_othello/";
    for (const std::string file : {"evaluator_core.hpp", "evaluator_core.cpp"}) {
        std::ifstream stream(dir + file);
        KADOKA_REQUIRE(stream.good());
        std::string line;
        while (std::getline(stream, line)) {
            if (line.rfind("#include", 0) != 0) {
                continue;
            }
            for (const std::string banned : {"model", "dataset", "checkpoint", "nnue", "torch", "simple_learning", "teacher"}) {
                KADOKA_REQUIRE(line.find(banned) == std::string::npos);
            }
        }
    }
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"config_round_trip", test_config_round_trip},
        {"invalid_config", test_invalid_config},
        {"missing_feature_and_version", test_missing_feature_and_version},
        {"disabled_feature_contributes_zero", test_disabled_feature_contributes_zero},
        {"board_size_profiles", test_board_size_profiles},
        {"phase_interpolation", test_phase_interpolation},
        {"component_sum", test_component_sum},
        {"color_inversion", test_color_inversion},
        {"deterministic_repeat", test_deterministic_repeat},
        {"invalid_feature_value_rejected", test_invalid_feature_value_rejected},
        {"candidate_breakdowns", test_candidate_breakdowns},
        {"stable_feature_adapter", test_stable_feature_adapter},
        {"diagnostics", test_diagnostics},
        {"no_learned_dependency", test_no_learned_dependency},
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
