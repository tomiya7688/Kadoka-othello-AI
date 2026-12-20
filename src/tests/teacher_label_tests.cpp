#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/candidate_coverage.hpp"
#include "kadoka_othello/canonical_family.hpp"
#include "kadoka_othello/dataset_pool.hpp"
#include "kadoka_othello/family_label_merge.hpp"
#include "kadoka_othello/family_split.hpp"
#include "kadoka_othello/hard_negative.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/teacher_label_dataset.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

constexpr double kEps = 1e-9;

ScoreValue make_score(double value, const char* scale = "test.v1") {
    return ScoreValue{
        value,
        ScoreSemantic::Value,
        ScorePerspective::SideToMove,
        ScoreCertainty::Estimated,
        scale,
    };
}

RelabelCandidateEvaluation make_candidate(
    Position move,
    double value,
    std::optional<double> policy = std::nullopt) {
    RelabelCandidateEvaluation candidate;
    candidate.move = move;
    candidate.value = make_score(value);
    candidate.policy = policy;
    return candidate;
}

RelabelEngineResult make_engine(
    const std::string& model_id,
    bool legal,
    std::vector<RelabelCandidateEvaluation> candidates) {
    RelabelEngineResult engine;
    engine.model_id = model_id;
    engine.model_version = "1";
    engine.selected_move_legal = legal;
    engine.candidates = std::move(candidates);
    return engine;
}

RelabelRecord make_record() {
    RelabelRecord record;
    record.game_id = "game-1";
    record.ply = 10;
    record.board_size = 8;
    return record;
}

// 完全読みが完了した T0 の記録を作る（石差は手番側視点）
RelabelRecord make_exact_record() {
    RelabelRecord record = make_record();
    record.exact.attempted = true;
    record.exact.completed = true;
    record.exact.nodes = 100;
    record.exact.final_disc_difference = 4;
    record.exact.selected_move = Position{2, 3};
    for (auto [move, diff] : std::vector<std::pair<Position, double>>{
             {Position{2, 3}, 4.0},
             {Position{4, 4}, 4.0},
             {Position{0, 0}, 0.0},
             {Position{7, 7}, -2.0},
         }) {
        RelabelCandidateEvaluation candidate;
        candidate.move = move;
        candidate.value = ScoreValue{
            diff,
            ScoreSemantic::DiscDifference,
            ScorePerspective::SideToMove,
            ScoreCertainty::Exact,
            "disc_difference.v1",
        };
        candidate.exact = true;
        record.exact.candidates.push_back(candidate);
    }
    return record;
}

const TeacherLabelCandidate& find_candidate(
    const TeacherLabel& label,
    Position move) {
    for (const auto& candidate : label.candidates) {
        if (candidate.move == move) return candidate;
    }
    throw std::runtime_error("候補が見つかりません");
}

void test_t0_exact_is_preferred_and_keeps_ties() {
    const TeacherLabel label =
        build_teacher_label(make_exact_record(), "label-exact");

    KADOKA_REQUIRE(label.quality == TeacherQuality::T0Exact);
    KADOKA_REQUIRE(label.exact);
    KADOKA_REQUIRE(label.final_disc_difference.has_value());
    KADOKA_REQUIRE(*label.final_disc_difference == 4);
    // 同点の2手を両方残す
    KADOKA_REQUIRE(label.teacher_best_set.size() == 2);
    KADOKA_REQUIRE(label.selected_move.has_value());
    KADOKA_REQUIRE(*label.selected_move == (Position{2, 3}));
    KADOKA_REQUIRE(label.best_value.has_value());
    KADOKA_REQUIRE(label.best_value->semantic == ScoreSemantic::DiscDifference);

    const auto& best = find_candidate(label, Position{2, 3});
    KADOKA_REQUIRE(std::abs(*best.regret) < kEps);
    KADOKA_REQUIRE(*best.rank == 1);
    KADOKA_REQUIRE(!best.value_stddev.has_value());  // 完全読みは1件

    const auto& worst = find_candidate(label, Position{7, 7});
    KADOKA_REQUIRE(std::abs(*worst.regret - 6.0) < kEps);
    KADOKA_REQUIRE(*worst.rank == 4);

    const auto& middle = find_candidate(label, Position{0, 0});
    KADOKA_REQUIRE(std::abs(*middle.regret - 4.0) < kEps);
    KADOKA_REQUIRE(*middle.rank == 3);
    // 方策が無いので方策目標は作らない
    KADOKA_REQUIRE(!middle.policy_target.has_value());
}

void test_t2_ensemble_keeps_disagreement_and_normalizes_policy() {
    RelabelRecord record = make_record();
    const Position a{1, 1};
    const Position b{2, 2};
    record.engines.push_back(make_engine(
        "eng-a", true,
        {make_candidate(a, 0.2, 0.2), make_candidate(b, 0.5, 0.5)}));
    record.engines.push_back(make_engine(
        "eng-b", true,
        {make_candidate(a, 0.6, 0.4)}));

    const TeacherLabel label = build_teacher_label(record, "label-t2");

    KADOKA_REQUIRE(label.quality == TeacherQuality::T2StrongEnsemble);
    KADOKA_REQUIRE(!label.exact);
    // 平均 A=0.4、B=0.5 なので B が最善
    KADOKA_REQUIRE(label.selected_move.has_value());
    KADOKA_REQUIRE(*label.selected_move == b);
    KADOKA_REQUIRE(label.teacher_best_set.size() == 1);

    const auto& ca = find_candidate(label, a);
    KADOKA_REQUIRE(ca.engine_count == 2);
    KADOKA_REQUIRE(std::abs(*ca.value - 0.4) < kEps);
    // エンジン間の不一致（母集団標準偏差 0.2）を潰さずに残す
    KADOKA_REQUIRE(std::abs(*ca.value_stddev - 0.2) < kEps);
    KADOKA_REQUIRE(std::abs(*ca.regret - 0.1) < kEps);
    KADOKA_REQUIRE(*ca.rank == 2);
    // 方策は平均後に合計1へ正規化する（A=0.3, B=0.5）
    KADOKA_REQUIRE(std::abs(*ca.policy_target - 0.375) < kEps);

    const auto& cb = find_candidate(label, b);
    KADOKA_REQUIRE(cb.engine_count == 1);
    KADOKA_REQUIRE(!cb.value_stddev.has_value());
    KADOKA_REQUIRE(std::abs(*cb.policy_target - 0.625) < kEps);
    KADOKA_REQUIRE(*cb.rank == 1);
}

void test_illegal_engine_is_not_a_vote() {
    RelabelRecord record = make_record();
    const Position a{1, 1};
    record.engines.push_back(make_engine(
        "legal", true, {make_candidate(a, 0.3)}));
    // 不正な提案のエンジンは票にも候補にもしない
    record.engines.push_back(make_engine(
        "illegal", false, {make_candidate(Position{5, 5}, 9.0)}));

    const TeacherLabel label = build_teacher_label(record, "label-t3");

    KADOKA_REQUIRE(label.quality == TeacherQuality::T3SingleEngine);
    KADOKA_REQUIRE(label.candidates.size() == 1);
    KADOKA_REQUIRE(label.selected_move.has_value());
    KADOKA_REQUIRE(*label.selected_move == a);
}

void test_no_legal_engine_is_outcome_only() {
    RelabelRecord record = make_record();
    record.engines.push_back(make_engine(
        "illegal", false, {make_candidate(Position{1, 1}, 0.1)}));

    const TeacherLabel label = build_teacher_label(record, "label-t4");

    KADOKA_REQUIRE(label.quality == TeacherQuality::T4OutcomeOnly);
    KADOKA_REQUIRE(label.candidates.empty());
    KADOKA_REQUIRE(!label.selected_move.has_value());
}

void test_incomplete_exact_falls_back_to_engines() {
    RelabelRecord record = make_exact_record();
    record.exact.completed = false;
    record.exact.budget_exhausted = true;
    record.engines.push_back(make_engine(
        "eng", true, {make_candidate(Position{3, 3}, 0.7)}));

    const TeacherLabel label = build_teacher_label(record, "label-fallback");

    KADOKA_REQUIRE(label.quality == TeacherQuality::T3SingleEngine);
    KADOKA_REQUIRE(!label.exact);
    KADOKA_REQUIRE(!label.final_disc_difference.has_value());
}

void test_mismatched_scale_and_nan_are_excluded() {
    RelabelRecord record = make_record();
    const Position a{1, 1};
    const Position b{2, 2};
    record.engines.push_back(make_engine(
        "eng-a", true, {make_candidate(a, 0.5)}));
    RelabelCandidateEvaluation other_scale;
    other_scale.move = b;
    other_scale.value = make_score(7.0, "other.v2");
    RelabelCandidateEvaluation nan_value = make_candidate(b, 0.0);
    nan_value.value->value = std::numeric_limits<double>::quiet_NaN();
    // 同じ評価元に同じ手が2件あると1件目だけを採用するため、評価元を分ける
    record.engines.push_back(make_engine(
        "eng-b", true, {other_scale}));
    record.engines.push_back(make_engine(
        "eng-c", true, {nan_value}));

    const TeacherLabel label = build_teacher_label(record, "label-scale");

    KADOKA_REQUIRE(label.excluded_value_count == 2);
    // 採用されなかった B は値を持たず、regret も rank も持たない
    const auto& cb = find_candidate(label, b);
    KADOKA_REQUIRE(!cb.value.has_value());
    KADOKA_REQUIRE(!cb.regret.has_value());
    KADOKA_REQUIRE(!cb.rank.has_value());
    KADOKA_REQUIRE(*label.selected_move == a);
}

void test_empty_label_id_is_rejected() {
    bool thrown = false;
    try {
        (void)build_teacher_label(make_record(), "");
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

void test_upgrade_keeps_history_and_rejects_bad_upgrades() {
    RelabelRecord weak = make_record();
    weak.engines.push_back(make_engine(
        "eng", true, {make_candidate(Position{1, 1}, 0.1)}));
    const TeacherLabel t3 = build_teacher_label(weak, "label-v1");

    RelabelRecord stronger = make_record();
    stronger.engines.push_back(make_engine(
        "a", true, {make_candidate(Position{1, 1}, 0.1)}));
    stronger.engines.push_back(make_engine(
        "b", true, {make_candidate(Position{1, 1}, 0.3)}));
    const TeacherLabel t2 = build_teacher_label(stronger, "unused");

    const TeacherLabel upgraded = upgrade_teacher_label(t3, t2, "label-v2");
    KADOKA_REQUIRE(upgraded.label_id == "label-v2");
    KADOKA_REQUIRE(upgraded.label_version == 2);
    KADOKA_REQUIRE(upgraded.parent_label_id.has_value());
    KADOKA_REQUIRE(*upgraded.parent_label_id == "label-v1");
    KADOKA_REQUIRE(upgraded.quality == TeacherQuality::T2StrongEnsemble);
    KADOKA_REQUIRE(upgraded.history.size() == 1);
    KADOKA_REQUIRE(upgraded.history[0].label_id == "label-v1");
    KADOKA_REQUIRE(upgraded.history[0].quality == TeacherQuality::T3SingleEngine);
    KADOKA_REQUIRE(upgraded.history[0].label_version == 1);

    // 同格や下位への置換は拒否する
    bool same_quality_rejected = false;
    try {
        (void)upgrade_teacher_label(t3, t3, "label-bad");
    } catch (const std::invalid_argument&) {
        same_quality_rejected = true;
    }
    KADOKA_REQUIRE(same_quality_rejected);

    // T0 は下位のラベルで上書きできない
    const TeacherLabel exact = build_teacher_label(make_exact_record(), "label-t0");
    bool t0_overwrite_rejected = false;
    try {
        (void)upgrade_teacher_label(exact, t2, "label-bad2");
    } catch (const std::invalid_argument&) {
        t0_overwrite_rejected = true;
    }
    KADOKA_REQUIRE(t0_overwrite_rejected);

    // 別の局面への昇格は拒否する
    TeacherLabel other_position = t2;
    other_position.ply = 11;
    bool other_position_rejected = false;
    try {
        (void)upgrade_teacher_label(t3, other_position, "label-bad3");
    } catch (const std::invalid_argument&) {
        other_position_rejected = true;
    }
    KADOKA_REQUIRE(other_position_rejected);
}

void test_json_contains_teacher_fields() {
    const std::string json = teacher_label_to_json(
        build_teacher_label(make_exact_record(), "label-json"));

    KADOKA_REQUIRE(json.find("\"format\":\"kadoka.teacher_label.v1\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"teacher_quality\":\"T0_exact\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"regret\":") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"policy_target\":null") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"history\":[]") != std::string::npos);
    KADOKA_REQUIRE(json.find("nan") == std::string::npos);
    KADOKA_REQUIRE(json.find('\n') == std::string::npos);
}

// 6x6 の非対称な盤面（8対称形がすべて別の盤面になる）
Board make_asymmetric_board() {
    Board board(6);
    board.set(Position{0, 1}, Cell::Black);
    board.set(Position{1, 4}, Cell::White);
    board.set(Position{2, 2}, Cell::Black);
    board.set(Position{5, 0}, Cell::White);
    board.set(Position{3, 5}, Cell::Black);
    return board;
}

// 盤面の各マスを対称変換で移した盤面（マス単位で移す。family_id の計算とは独立）
Board transform_board_cells(const Board& board, BoardSymmetry symmetry) {
    const std::size_t n = board.size();
    Board out(n);
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            const Position from{row, col};
            if (board.at(from) != Cell::Empty) {
                out.set(map_position_under_symmetry(symmetry, from, n), board.at(from));
            }
        }
    }
    return out;
}

// 文字列の一箇所を置き換える（無ければ失敗させる）
std::string replace_once(std::string text, const std::string& from, const std::string& to) {
    const std::size_t at = text.find(from);
    KADOKA_REQUIRE(at != std::string::npos);
    KADOKA_REQUIRE(text.find(from, at + 1) == std::string::npos);
    return text.replace(at, from.size(), to);
}

// 2 件のエンジンが一致しない評価を持つ記録（T2・policy・stddev を含む）
RelabelRecord make_ensemble_record() {
    RelabelRecord record = make_record();
    record.engines.push_back(make_engine("a", true, {
        make_candidate(Position{2, 3}, 0.5, 0.7),
        make_candidate(Position{4, 4}, -0.25, 0.3),
    }));
    record.engines.push_back(make_engine("b", true, {
        make_candidate(Position{2, 3}, 0.75, 0.6),
        make_candidate(Position{4, 4}, -0.5, 0.4),
    }));
    return record;
}

void test_family_id_json_round_trip_keeps_uint64() {
    // uint64 の最大値は number で書くと精度を失うため、文字列で往復できることを確かめる
    const std::uint64_t family = 18446744073709551615ULL;
    const TeacherLabel label = build_teacher_label(make_ensemble_record(), "label-fam", family);
    KADOKA_REQUIRE(label.family_id && *label.family_id == family);

    const std::string json = teacher_label_to_json(label);
    KADOKA_REQUIRE(json.find("\"family_id\":\"18446744073709551615\"") != std::string::npos);

    const TeacherLabel back = teacher_label_from_json(json);
    KADOKA_REQUIRE(back.family_id && *back.family_id == family);
    KADOKA_REQUIRE(back.quality == TeacherQuality::T2StrongEnsemble);
    KADOKA_REQUIRE(teacher_label_to_json(back) == json);
}

void test_upgraded_label_round_trip_with_history() {
    const std::uint64_t family = 4242ULL;
    const TeacherLabel parent = build_teacher_label(make_record(), "label-parent", family);
    const TeacherLabel stronger = build_teacher_label(make_ensemble_record(), "label-child");
    const TeacherLabel child = upgrade_teacher_label(parent, stronger, "label-child");
    // 昇格先が family を持たなければ親から引き継ぐ
    KADOKA_REQUIRE(child.family_id && *child.family_id == family);

    const std::string json = teacher_label_to_json(child);
    const TeacherLabel back = teacher_label_from_json(json);
    KADOKA_REQUIRE(back.history.size() == 1);
    KADOKA_REQUIRE(back.parent_label_id && *back.parent_label_id == "label-parent");
    KADOKA_REQUIRE(teacher_label_to_json(back) == json);
}

void test_legacy_json_without_family_id_is_readable() {
    const TeacherLabel label = build_teacher_label(make_exact_record(), "label-legacy");
    KADOKA_REQUIRE(!label.family_id);
    const std::string json = teacher_label_to_json(label);
    KADOKA_REQUIRE(json.find("\"family_id\":null") != std::string::npos);

    // family_id の項目が無い旧形式も読め、空の family_id として扱われる
    const std::string legacy = replace_once(json, "\"family_id\":null,", "");
    KADOKA_REQUIRE(legacy.find("family_id") == std::string::npos);
    const TeacherLabel back = teacher_label_from_json(legacy);
    KADOKA_REQUIRE(!back.family_id);
    KADOKA_REQUIRE(back.quality == TeacherQuality::T0Exact);
    // 旧形式を読んで書き直すと、family_id が null として現れる
    KADOKA_REQUIRE(teacher_label_to_json(back) == json);

    // 旧形式のラベルは family 単位で分割できないため拒否する
    bool rejected = false;
    try {
        (void)assign_teacher_label_splits({back}, FamilySplitRule{1, 100});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

void test_family_id_number_and_bad_format_are_rejected() {
    const std::string json = teacher_label_to_json(build_teacher_label(make_exact_record(), "label-bad"));

    // family_id は数値で書かれていれば精度の問題があるため拒否する
    bool number_rejected = false;
    try {
        (void)teacher_label_from_json(replace_once(json, "\"family_id\":null", "\"family_id\":12"));
    } catch (const std::invalid_argument&) {
        number_rejected = true;
    }
    KADOKA_REQUIRE(number_rejected);

    bool text_rejected = false;
    try {
        (void)teacher_label_from_json(replace_once(json, "\"family_id\":null", "\"family_id\":\"12a\""));
    } catch (const std::invalid_argument&) {
        text_rejected = true;
    }
    KADOKA_REQUIRE(text_rejected);

    bool format_rejected = false;
    try {
        (void)teacher_label_from_json(replace_once(json, "kadoka.teacher_label.v1", "kadoka.other.v1"));
    } catch (const std::invalid_argument&) {
        format_rejected = true;
    }
    KADOKA_REQUIRE(format_rejected);
}

void test_family_id_is_shared_by_symmetric_positions() {
    const Board board = make_asymmetric_board();
    const RulesetIdentity rules{};
    const std::uint64_t family = teacher_label_family_id(board, Player::Black, rules);

    const BoardSymmetry all[] = {
        BoardSymmetry::Identity,       BoardSymmetry::Rotate90,     BoardSymmetry::Rotate180, BoardSymmetry::Rotate270,
        BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical, BoardSymmetry::Transpose, BoardSymmetry::AntiTranspose,
    };
    for (BoardSymmetry symmetry : all) {
        const Board image = transform_board_cells(board, symmetry);
        KADOKA_REQUIRE(teacher_label_family_id(image, Player::Black, rules) == family);
    }

    // 色の入れ替え（手番）と規則が違えば別の family になる
    KADOKA_REQUIRE(teacher_label_family_id(board, Player::White, rules) != family);
    KADOKA_REQUIRE(teacher_label_family_id(board, Player::Black, RulesetIdentity{GameVariant::Standard, 2}) != family);

    // 石を1つ動かした別の局面は別の family になる
    Board other = make_asymmetric_board();
    other.set(Position{0, 1}, Cell::Empty);
    other.set(Position{0, 2}, Cell::Black);
    KADOKA_REQUIRE(teacher_label_family_id(other, Player::Black, rules) != family);
}

void test_split_connection_keeps_families_on_one_side() {
    // 6 局面（それぞれ8対称形）を、family_id 付きのラベルとして分割する
    std::vector<TeacherLabel> labels;
    std::vector<std::uint64_t> expected_families;
    const BoardSymmetry all[] = {
        BoardSymmetry::Identity,       BoardSymmetry::Rotate90,     BoardSymmetry::Rotate180, BoardSymmetry::Rotate270,
        BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical, BoardSymmetry::Transpose, BoardSymmetry::AntiTranspose,
    };
    for (std::size_t k = 0; k < 6; ++k) {
        Board base(6);
        base.set(Position{k, (k * 2) % 6}, Cell::Black);
        base.set(Position{(k + 2) % 6, 3}, Cell::White);
        base.set(Position{5 - k, 1}, Cell::Black);
        for (BoardSymmetry symmetry : all) {
            const Board image = transform_board_cells(base, symmetry);
            const std::uint64_t family = teacher_label_family_id(image, Player::Black, RulesetIdentity{});
            RelabelRecord record = make_record();
            record.game_id = "game-" + std::to_string(labels.size());
            labels.push_back(build_teacher_label(record, "label-" + std::to_string(labels.size()), family));
            expected_families.push_back(family);
        }
    }

    std::vector<std::uint64_t> family_ids;
    for (const TeacherLabel& label : labels) family_ids.push_back(*label.family_id);
    const std::vector<std::uint64_t> unique_families = [&] {
        auto copy = family_ids;
        std::sort(copy.begin(), copy.end());
        copy.erase(std::unique(copy.begin(), copy.end()), copy.end());
        return copy;
    }();
    KADOKA_REQUIRE(unique_families.size() >= 3);

    const FamilySplitRule rule{2024, 300};
    const std::vector<FamilySplitSide> sides = assign_teacher_label_splits(labels, rule);
    KADOKA_REQUIRE(sides.size() == labels.size());
    KADOKA_REQUIRE(std::count(sides.begin(), sides.end(), FamilySplitSide::Validation) > 0);
    KADOKA_REQUIRE(std::count(sides.begin(), sides.end(), FamilySplitSide::Train) > 0);

    // 同じ family（8対称形）が必ず同じ側に入り、跨がりは0件
    KADOKA_REQUIRE(find_cross_split_families(family_ids, sides).empty());
    require_no_cross_split_families(family_ids, sides);

    // 検査が働くことの確認: 1件だけ側を反転させると跨がりとして検出される
    std::vector<FamilySplitSide> broken = sides;
    broken[0] = broken[0] == FamilySplitSide::Train ? FamilySplitSide::Validation : FamilySplitSide::Train;
    KADOKA_REQUIRE(!find_cross_split_families(family_ids, broken).empty());
}

// 最善手の列（深さ1から）から反復深化の記録を作る。最終深さの最善手が根の値の最大になる
StrongSearchRecord make_search_record(const std::vector<Position>& best_per_depth) {
    StrongSearchRecord search;
    for (std::size_t index = 0; index < best_per_depth.size(); ++index) {
        StrongSearchDepthEntry entry;
        entry.depth = static_cast<std::uint32_t>(index + 1);
        entry.best_move = best_per_depth[index];
        entry.pv = {best_per_depth[index], Position{5, 5}};
        entry.nodes = 1000 * (index + 1);
        search.depths.push_back(entry);
    }

    // 最終の最善手は 5.0、残りの1手目は 3.0、2手目以降は -1.0（score gap は 2.0）
    const Position final_best = best_per_depth.back();
    double next_other = 3.0;
    for (Position move : {Position{2, 3}, Position{4, 4}, Position{0, 0}}) {
        StrongSearchRootValue root;
        root.move = move;
        root.value = make_score(move == final_best ? 5.0 : next_other);
        root.lower_bound = root.value.value - 1.0;
        root.upper_bound = root.value.value + 1.0;
        if (move != final_best) next_other = -1.0;
        search.root_values.push_back(root);
    }
    return search;
}

// 同じ手を最後まで指す、安定した12深さの記録
StrongSearchRecord make_stable_search_record() {
    return make_search_record(std::vector<Position>(12, Position{2, 3}));
}

// 合法な2つのエンジン結果を持つ記録（T2 への戻り先を確かめるため）
RelabelRecord make_engine_record() {
    RelabelRecord record = make_record();
    record.engines.push_back(make_engine("a", true, {make_candidate(Position{2, 3}, 1.0)}));
    record.engines.push_back(make_engine("b", true, {make_candidate(Position{2, 3}, 1.5)}));
    return record;
}

bool judgement_is(const StrongSearchRecord& search, StrongSearchVerdict verdict) {
    return judge_strong_search(search).verdict == verdict;
}

void test_deep_stable_search_is_t1() {
    const StrongSearchRecord search = make_stable_search_record();
    const StrongSearchJudgement judgement = judge_strong_search(search);
    KADOKA_REQUIRE(judgement.verdict == StrongSearchVerdict::Accepted);
    KADOKA_REQUIRE(judgement.summary.has_value());
    const StrongSearchSummary& summary = *judgement.summary;
    KADOKA_REQUIRE(summary.completed_depth == 12);
    KADOKA_REQUIRE(summary.stable_depth_count == 12);
    KADOKA_REQUIRE(summary.nodes == 12000);
    KADOKA_REQUIRE(summary.best_move == (Position{2, 3}));
    KADOKA_REQUIRE(summary.pv.size() == 2);
    KADOKA_REQUIRE(summary.score_gap && std::abs(*summary.score_gap - 2.0) < kEps);
    KADOKA_REQUIRE(std::abs(summary.best_lower_bound - 4.0) < kEps);
    KADOKA_REQUIRE(std::abs(summary.best_upper_bound - 6.0) < kEps);

    const TeacherLabel label = build_strong_teacher_label(make_record(), search, "label-t1", 77);
    KADOKA_REQUIRE(label.quality == TeacherQuality::T1StrongDeterministic);
    KADOKA_REQUIRE(!label.exact);
    KADOKA_REQUIRE(label.family_id && *label.family_id == 77);
    KADOKA_REQUIRE(label.strong_search.has_value());
    KADOKA_REQUIRE(label.selected_move == (Position{2, 3}));
    const std::vector<Position> expected_best_set{Position{2, 3}};
    KADOKA_REQUIRE(label.teacher_best_set == expected_best_set);
    KADOKA_REQUIRE(label.best_value && std::abs(label.best_value->value - 5.0) < kEps);
    KADOKA_REQUIRE(label.candidates.size() == 3);
    // 候補は最終深さの根の値だけから作るため、評価元は1つ
    KADOKA_REQUIRE(find_candidate(label, Position{2, 3}).engine_count == 1);
    KADOKA_REQUIRE(std::abs(*find_candidate(label, Position{2, 3}).regret) < kEps);
    KADOKA_REQUIRE(std::abs(*find_candidate(label, Position{4, 4}).regret - 2.0) < kEps);
    KADOKA_REQUIRE(find_candidate(label, Position{4, 4}).rank == 2);
}

void test_shallow_search_falls_back_to_engines() {
    // 完了深さが kT1MinCompletedDepth 未満なら T1 にしない
    const StrongSearchRecord shallow = make_search_record(
        std::vector<Position>(kT1MinCompletedDepth - 1, Position{2, 3}));
    KADOKA_REQUIRE(judgement_is(shallow, StrongSearchVerdict::DepthTooShallow));
    const TeacherLabel label = build_strong_teacher_label(make_engine_record(), shallow, "label-shallow");
    KADOKA_REQUIRE(label.quality == TeacherQuality::T2StrongEnsemble);
    KADOKA_REQUIRE(!label.strong_search.has_value());

    // ちょうど最小の深さなら T1 になる（境界の確認）
    const StrongSearchRecord minimum = make_search_record(
        std::vector<Position>(kT1MinCompletedDepth, Position{2, 3}));
    KADOKA_REQUIRE(judgement_is(minimum, StrongSearchVerdict::Accepted));
}

void test_best_move_flip_across_depths_is_not_t1() {
    // 最終深さで最善手が反転（末尾の安定が1深さ）
    std::vector<Position> one_flip(9, Position{2, 3});
    one_flip.push_back(Position{4, 4});
    one_flip.push_back(Position{2, 3});
    one_flip.push_back(Position{4, 4});
    KADOKA_REQUIRE(judgement_is(make_search_record(one_flip), StrongSearchVerdict::BestMoveUnstable));

    // 末尾の安定が2深さでは足りない（kT1MinStableDepthCount は3）
    std::vector<Position> two_stable(9, Position{2, 3});
    two_stable.push_back(Position{2, 3});
    two_stable.push_back(Position{4, 4});
    two_stable.push_back(Position{4, 4});
    KADOKA_REQUIRE(judgement_is(make_search_record(two_stable), StrongSearchVerdict::BestMoveUnstable));

    // 末尾の安定がちょうど3深さなら採用し、安定深さ数は3になる
    std::vector<Position> three_stable(9, Position{2, 3});
    three_stable.push_back(Position{2, 3});
    three_stable.push_back(Position{4, 4});
    three_stable.push_back(Position{4, 4});
    three_stable.push_back(Position{4, 4});
    const StrongSearchJudgement judgement = judge_strong_search(make_search_record(three_stable));
    KADOKA_REQUIRE(judgement.verdict == StrongSearchVerdict::Accepted);
    KADOKA_REQUIRE(judgement.summary->stable_depth_count == 3);
}

void test_non_contiguous_depths_are_not_t1() {
    StrongSearchRecord search = make_stable_search_record();
    search.depths.erase(search.depths.begin());
    KADOKA_REQUIRE(judgement_is(search, StrongSearchVerdict::DepthNotContiguous));
    KADOKA_REQUIRE(judgement_is(StrongSearchRecord{}, StrongSearchVerdict::NoDepth));
}

void test_incomplete_bounds_or_scale_are_not_t1() {
    // 最善手の下限が無い（境界が不完全）
    StrongSearchRecord missing_bound = make_stable_search_record();
    missing_bound.root_values[0].lower_bound.reset();
    KADOKA_REQUIRE(judgement_is(missing_bound, StrongSearchVerdict::RootValuesIncomplete));
    const TeacherLabel label = build_strong_teacher_label(make_engine_record(), missing_bound, "label-bound");
    KADOKA_REQUIRE(label.quality == TeacherQuality::T2StrongEnsemble);

    // 値が上限を超える（境界の不整合）
    StrongSearchRecord outside = make_stable_search_record();
    outside.root_values[0].upper_bound = 4.0;
    KADOKA_REQUIRE(judgement_is(outside, StrongSearchVerdict::RootValuesIncomplete));

    // 尺度が違う根の値は混ぜない
    StrongSearchRecord scale = make_stable_search_record();
    scale.root_values[1].value = make_score(3.0, "other.v1");
    KADOKA_REQUIRE(judgement_is(scale, StrongSearchVerdict::RootValuesIncomplete));

    // 最善手が根の値の最大でない
    StrongSearchRecord not_max = make_stable_search_record();
    not_max.root_values[0].value = make_score(1.0);
    not_max.root_values[0].lower_bound = 0.0;
    not_max.root_values[0].upper_bound = 2.0;
    KADOKA_REQUIRE(judgement_is(not_max, StrongSearchVerdict::RootValuesIncomplete));
}

void test_missing_pv_or_nodes_are_not_t1() {
    StrongSearchRecord no_pv = make_stable_search_record();
    no_pv.depths.back().pv.clear();
    KADOKA_REQUIRE(judgement_is(no_pv, StrongSearchVerdict::PvInvalid));

    StrongSearchRecord wrong_pv = make_stable_search_record();
    wrong_pv.depths.back().pv = {Position{4, 4}};
    KADOKA_REQUIRE(judgement_is(wrong_pv, StrongSearchVerdict::PvInvalid));

    StrongSearchRecord no_nodes = make_stable_search_record();
    no_nodes.depths.back().nodes.reset();
    KADOKA_REQUIRE(judgement_is(no_nodes, StrongSearchVerdict::NodesMissing));
}

void test_exact_stays_t0_even_with_deep_search() {
    const StrongSearchRecord search = make_stable_search_record();
    KADOKA_REQUIRE(judge_strong_search(search).verdict == StrongSearchVerdict::Accepted);

    const TeacherLabel label = build_strong_teacher_label(make_exact_record(), search, "label-exact");
    KADOKA_REQUIRE(label.quality == TeacherQuality::T0Exact);
    KADOKA_REQUIRE(label.exact);
    KADOKA_REQUIRE(!label.strong_search.has_value());
    KADOKA_REQUIRE(label.selected_move == (Position{2, 3}));
}

void test_t1_json_round_trip_keeps_search_summary() {
    const TeacherLabel label = build_strong_teacher_label(
        make_record(), make_stable_search_record(), "label-t1-json", 5);
    const std::string json = teacher_label_to_json(label);

    KADOKA_REQUIRE(json.find("\"teacher_quality\":\"T1_strong_deterministic\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"completed_depth\":12") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"nodes\":\"12000\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"stable_depth_count\":12") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"score_gap\":2") != std::string::npos);
    KADOKA_REQUIRE(json.find("nan") == std::string::npos);

    const TeacherLabel read = teacher_label_from_json(json);
    KADOKA_REQUIRE(read.strong_search.has_value());
    KADOKA_REQUIRE(read.strong_search->completed_depth == 12);
    KADOKA_REQUIRE(read.strong_search->nodes == 12000);
    KADOKA_REQUIRE(read.strong_search->stable_depth_count == 12);
    KADOKA_REQUIRE(read.strong_search->pv == (std::vector<Position>{Position{2, 3}, Position{5, 5}}));
    KADOKA_REQUIRE(read.strong_search->score_gap && std::abs(*read.strong_search->score_gap - 2.0) < kEps);
    KADOKA_REQUIRE(teacher_label_to_json(read) == json);

    // T1 なのに strong_search が無い JSON は拒否する
    TeacherLabel without = label;
    without.strong_search.reset();
    bool rejected = false;
    try {
        (void)teacher_label_from_json(teacher_label_to_json(without));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    // strong_search の無い旧形式（T2）は読め、書き直すと null になる
    const TeacherLabel t2 = build_teacher_label(make_engine_record(), "label-t2-json");
    const std::string t2_json = teacher_label_to_json(t2);
    KADOKA_REQUIRE(t2_json.find("\"strong_search\":null") != std::string::npos);
    const std::string legacy = replace_once(t2_json, "\"strong_search\":null,", "");
    KADOKA_REQUIRE(teacher_label_to_json(teacher_label_from_json(legacy)) == t2_json);
}


// 8 通りの対称変換（検査で全部を回すため）
constexpr BoardSymmetry kAllSymmetries[] = {
    BoardSymmetry::Identity,       BoardSymmetry::Rotate90,     BoardSymmetry::Rotate180, BoardSymmetry::Rotate270,
    BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical, BoardSymmetry::Transpose, BoardSymmetry::AntiTranspose,
};

// 盤面の指定した手で教師ラベルを作り、正準形（family・正準手）を付ける。
// 着手の正準形を検査するため、選んだ手だけ差し替える（評価値の整合は検査対象外）
TeacherLabel labeled_at_move(const Board& board, Position move) {
    TeacherLabel label = build_teacher_label(make_exact_record(), "label-canonical");
    label.board_size = board.size();
    label.selected_move = move;
    label.teacher_best_set = {move};
    const CanonicalFamily family = make_canonical_family(make_position_identity(board, Player::Black, RulesetIdentity{}));
    return with_canonical_position(std::move(label), family);
}

void test_canonical_move_is_same_across_eight_symmetries() {
    // 元の局面の石の位置を、8対称形それぞれで写した手は、正準形で同じ手になり、同じ石の位置を指す
    const Board base = make_asymmetric_board();
    const std::size_t n = base.size();
    const Position stone{0, 1};  // 黒石のマス
    KADOKA_REQUIRE(base.at(stone) == Cell::Black);
    const std::uint64_t family = make_canonical_family(make_position_identity(base, Player::Black, RulesetIdentity{})).family_id;

    std::optional<Position> expected;
    for (BoardSymmetry symmetry : kAllSymmetries) {
        const Board image = transform_board_cells(base, symmetry);
        const Position image_move = map_position_under_symmetry(symmetry, stone, n);
        const TeacherLabel label = labeled_at_move(image, image_move);
        KADOKA_REQUIRE(label.family_id && *label.family_id == family);
        KADOKA_REQUIRE(label.canonical_transform.has_value());
        KADOKA_REQUIRE(label.canonical_move.has_value());
        if (!expected) expected = label.canonical_move;
        KADOKA_REQUIRE(*label.canonical_move == *expected);

        // 正準形の盤面で、正準手は元の石と同じ色の石を指す
        const CanonicalFamily canonical = make_canonical_family(make_position_identity(image, Player::Black, RulesetIdentity{}));
        const char expected_char = 'B';
        KADOKA_REQUIRE(canonical.canonical.board[label.canonical_move->row * n + label.canonical_move->col] == expected_char);
    }
}

void test_canonical_move_json_round_trip_and_inverse() {
    const Board base = make_asymmetric_board();
    const std::size_t n = base.size();
    for (BoardSymmetry symmetry : kAllSymmetries) {
        const Board image = transform_board_cells(base, symmetry);
        const Position image_move = map_position_under_symmetry(symmetry, Position{0, 1}, n);
        const TeacherLabel label = labeled_at_move(image, image_move);

        // JSON へ書き、読み直すと正準手と対称変換が同じ値に戻る
        const std::string json = teacher_label_to_json(label);
        const std::string name(board_symmetry_name(*label.canonical_transform));
        KADOKA_REQUIRE(json.find("\"canonical_transform\":\"" + name + "\"") != std::string::npos);
        const TeacherLabel back = teacher_label_from_json(json);
        KADOKA_REQUIRE(back.canonical_transform && *back.canonical_transform == *label.canonical_transform);
        KADOKA_REQUIRE(back.canonical_move && *back.canonical_move == *label.canonical_move);
        KADOKA_REQUIRE(teacher_label_to_json(back) == json);

        // 逆写像で正準手を元の手（selected_move）へ戻せる
        const Position raw = map_move_from_canonical(*back.canonical_transform, *back.canonical_move, n);
        KADOKA_REQUIRE(back.selected_move && raw == *back.selected_move);
        KADOKA_REQUIRE(raw == image_move);
    }
}

void test_legacy_json_without_canonical_fields_is_readable() {
    // 正準形の項目が無い旧形式は空として読め、書き直すと null になる
    const TeacherLabel plain = build_teacher_label(make_exact_record(), "legacy-canonical");
    const std::string json = teacher_label_to_json(plain);
    KADOKA_REQUIRE(json.find("\"canonical_transform\":null,\"canonical_move\":null") != std::string::npos);
    const std::string legacy = replace_once(json, "\"canonical_transform\":null,\"canonical_move\":null,", "");
    KADOKA_REQUIRE(legacy.find("\"canonical_") == std::string::npos);
    const TeacherLabel back = teacher_label_from_json(legacy);
    KADOKA_REQUIRE(!back.canonical_transform && !back.canonical_move);
    KADOKA_REQUIRE(teacher_label_to_json(back) == json);

    // family_id は有るが正準形の項目が無い旧形式も読める
    const TeacherLabel with_family = build_teacher_label(make_exact_record(), "legacy-family", 77ULL);
    const std::string family_json = teacher_label_to_json(with_family);
    const std::string family_legacy =
        replace_once(family_json, "\"canonical_transform\":null,\"canonical_move\":null,", "");
    const TeacherLabel family_back = teacher_label_from_json(family_legacy);
    KADOKA_REQUIRE(family_back.family_id && *family_back.family_id == 77ULL);
    KADOKA_REQUIRE(!family_back.canonical_move);
}

void test_invalid_symmetry_name_and_inconsistent_move_are_rejected() {
    const Board base = make_asymmetric_board();
    const TeacherLabel label = labeled_at_move(transform_board_cells(base, BoardSymmetry::Rotate90),
                                               Position{1, 2});
    const std::string json = teacher_label_to_json(label);
    const std::string name(board_symmetry_name(*label.canonical_transform));

    auto rejected = [](const std::string& text) {
        try {
            (void)teacher_label_from_json(text);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };

    // 未知の対称変換の識別子は拒否する
    KADOKA_REQUIRE(rejected(replace_once(json, "\"canonical_transform\":\"" + name + "\"",
                                         "\"canonical_transform\":\"rotate45\"")));
    // 大文字や別名も受け付けない
    KADOKA_REQUIRE(rejected(replace_once(json, "\"canonical_transform\":\"" + name + "\"",
                                         "\"canonical_transform\":\"Rotate90\"")));
    // 正準手が元の手と変換から作られた値と違えば拒否する
    const std::size_t n = label.board_size;
    const Position cm = *label.canonical_move;
    const std::string old_move = "\"canonical_move\":{\"row\":" + std::to_string(cm.row) +
                                 ",\"col\":" + std::to_string(cm.col) + "}";
    const std::string bad_move = "\"canonical_move\":{\"row\":" + std::to_string((cm.row + 1) % n) +
                                 ",\"col\":" + std::to_string(cm.col) + "}";
    KADOKA_REQUIRE(rejected(replace_once(json, old_move, bad_move)));
    // 変換が無いのに正準手があれば拒否する
    KADOKA_REQUIRE(rejected(replace_once(json, "\"canonical_transform\":\"" + name + "\"",
                                         "\"canonical_transform\":null")));
    // 変換が有るのに正準手が無ければ拒否する
    KADOKA_REQUIRE(rejected(replace_once(json, old_move, "\"canonical_move\":null")));

    // 対称変換の名前は全8種で往復する
    for (BoardSymmetry symmetry : kAllSymmetries) {
        KADOKA_REQUIRE(board_symmetry_from_name(board_symmetry_name(symmetry)) == symmetry);
    }
    bool unknown_rejected = false;
    try {
        (void)board_symmetry_from_name("rotate45");
    } catch (const std::invalid_argument&) {
        unknown_rejected = true;
    }
    KADOKA_REQUIRE(unknown_rejected);
}

void test_upgrade_inherits_canonical_transform_for_same_family() {
    // 8x8 の盤面で親に正準形を付け、family の無い昇格先は親の変換を引き継ぎ正準手を作り直す
    Board board(8);
    board.set(Position{0, 1}, Cell::Black);
    board.set(Position{3, 4}, Cell::White);
    board.set(Position{6, 2}, Cell::Black);
    const CanonicalFamily family = make_canonical_family(make_position_identity(board, Player::Black, RulesetIdentity{}));
    RelabelRecord single = make_record();  // 合法なエンジンが1つだけの記録（T3）
    single.engines.push_back(make_engine("a", true, {make_candidate(Position{2, 3}, 1.0)}));
    const TeacherLabel parent = with_canonical_position(build_teacher_label(single, "parent-canonical"), family);
    KADOKA_REQUIRE(parent.quality == TeacherQuality::T3SingleEngine);
    KADOKA_REQUIRE(parent.canonical_move.has_value());

    const TeacherLabel stronger = build_teacher_label(make_ensemble_record(), "stronger-canonical");
    KADOKA_REQUIRE(!stronger.family_id);
    const TeacherLabel child = upgrade_teacher_label(parent, stronger, "child-canonical");
    KADOKA_REQUIRE(child.family_id && *child.family_id == family.family_id);
    KADOKA_REQUIRE(child.canonical_transform && *child.canonical_transform == *parent.canonical_transform);
    KADOKA_REQUIRE(child.selected_move && child.canonical_move);
    KADOKA_REQUIRE(*child.canonical_move ==
                   map_move_to_canonical(*child.canonical_transform, *child.selected_move, child.board_size));

    // 別の family_id が付いた正準形は、付与の時点で拒否する
    bool mismatch_rejected = false;
    try {
        (void)with_canonical_position(build_teacher_label(make_record(), "other", 5ULL), family);
    } catch (const std::invalid_argument&) {
        mismatch_rejected = true;
    }
    KADOKA_REQUIRE(mismatch_rejected);
}

// ---- 3 board size 統合検証（6x6 / 8x8 / 10x10） ----
// 盤面 → canonical family → TeacherLabel → 候補 coverage → 重複統合 → family 単位の分割 → JSON
// の一連を、盤面サイズごとに通して確かめる。サイズは校正・昇格・confidence と同じ 6・8・10。

constexpr std::size_t kIntegrationSizes[] = {6, 8, 10};

// 統合検証の coverage 予算。上限を小さくして制限付きの選択（負例・hard negative の枠）を通す
// 既定の上限 12 以下の局面は全合法手になり、負例の枠が生じないため
const CandidateCoverageBudget kIntegrationBudget{6, 2, 1, 50, 100};

constexpr BoardSymmetry kIntegrationSymmetries[] = {
    BoardSymmetry::Identity,       BoardSymmetry::Rotate90,     BoardSymmetry::Rotate180, BoardSymmetry::Rotate270,
    BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical, BoardSymmetry::Transpose, BoardSymmetry::AntiTranspose,
};

// 統合検証の局面。played は基準局面での着手（合法手の1つ）
struct IntegrationState {
    Board board;
    Player side;
    Position played;
};

// 1つの局面から作ったラベルと、その候補 coverage の選択結果
struct BuiltIntegrationLabel {
    TeacherLabel label;
    CandidateCoverage coverage;
};

// 合法手が上限を超える盤面を含むよう、決まった乱数で対局を進めて局面を集める（パスは手番を飛ばす）
std::vector<IntegrationState> sample_integration_states(std::size_t n, std::uint32_t seed) {
    std::vector<IntegrationState> states;
    Board board(n);
    Player side = Player::Black;
    std::uint32_t rng = seed;
    for (std::size_t ply = 0; ply < 12; ++ply) {
        std::vector<Position> moves = rules::legal_moves(board, side);
        if (moves.empty()) {
            side = opponent(side);
            moves = rules::legal_moves(board, side);
            if (moves.empty()) break;
        }
        rng = rng * 1103515245U + 12345U;
        const Position chosen = moves[(rng >> 8) % moves.size()];
        if (ply % 3 == 0) states.push_back(IntegrationState{board, side, chosen});
        KADOKA_REQUIRE(rules::apply_move(board, chosen, side));
        side = opponent(side);
    }
    return states;
}

// 基準局面を対称変換した像。盤面と着手を同じ変換で移す
IntegrationState integration_image(const IntegrationState& base, BoardSymmetry symmetry) {
    const std::size_t n = base.board.size();
    return IntegrationState{
        transform_board_cells(base.board, symmetry),
        base.side,
        map_position_under_symmetry(symmetry, base.played, n),
    };
}

// 局面から「family → 候補 coverage → 2 エンジンの記録 → T2 ラベル → 正準形」を組む
BuiltIntegrationLabel build_integration_label(const IntegrationState& state, const std::string& label_id,
                                              const RulesetIdentity& rules) {
    const std::size_t n = state.board.size();
    const std::vector<Position> legal = rules::legal_moves(state.board, state.side);
    KADOKA_REQUIRE(!legal.empty());
    KADOKA_REQUIRE(std::find(legal.begin(), legal.end(), state.played) != legal.end());

    CandidateCoverageInput input;
    input.legal_moves = legal;
    input.played_move = state.played;
    for (const Position move : legal) {
        input.ordering.push_back(MoveScore{move, static_cast<double>(move.row * n + move.col)});
        input.policy.push_back(MoveScore{move, 1.0 / static_cast<double>(legal.size())});
    }
    input.dangerous_moves = dangerous_looking_moves(state.board, state.side, legal);
    input.budget = kIntegrationBudget;
    input.game_id = "integration-" + label_id;
    input.ply = 10;
    input.root_seed = 7;
    CandidateCoverage coverage = select_candidate_coverage(input);

    // 2 エンジンとも同じ値・同じ着手を返す（T2 として合意させる）
    RelabelRecord record;
    record.game_id = input.game_id;
    record.ply = 10;
    record.board_size = n;
    for (const char* model : {"engine-a", "engine-b"}) {
        RelabelEngineResult engine;
        engine.model_id = model;
        engine.model_version = "1";
        engine.selected_move = state.played;
        engine.selected_move_legal = true;
        for (const CoverageCandidate& candidate : coverage.candidates) {
            const double value = candidate.move == state.played ? 1.0 : 0.25;
            engine.candidates.push_back(make_candidate(candidate.move, value));
        }
        record.engines.push_back(engine);
    }

    const CanonicalFamily family = make_canonical_family(make_position_identity(state.board, state.side, rules));
    TeacherLabel label = build_teacher_label(record, label_id, family.family_id);
    return BuiltIntegrationLabel{with_canonical_position(std::move(label), family), std::move(coverage)};
}

// 正準形の文字列から盤面を作り直す（'B' は黒、'W' は白、それ以外は空）
Board integration_board_from_identity(const PositionIdentity& identity) {
    const std::size_t n = identity.board_size;
    Board board(n);
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            const char ch = identity.board[row * n + col];
            Cell cell = Cell::Empty;
            if (ch == 'B') cell = Cell::Black;
            if (ch == 'W') cell = Cell::White;
            board.set(Position{row, col}, cell);
        }
    }
    return board;
}

bool contains_move(const std::vector<Position>& moves, Position move) {
    return std::find(moves.begin(), moves.end(), move) != moves.end();
}

// 盤面の大きさごとに、ラベル化から正準手の逆写像・coverage・JSON 往復まで通ることを確かめる
void test_integration_pipeline_for_each_board_size() {
    const RulesetIdentity rules{};
    std::size_t hard_negative_count = 0;

    for (const std::size_t n : kIntegrationSizes) {
        for (const std::uint32_t seed : {11U, 23U}) {
            for (const IntegrationState& base : sample_integration_states(n, seed)) {
                const CanonicalFamily family = make_canonical_family(make_position_identity(base.board, base.side, rules));
                KADOKA_REQUIRE(family.family_id == teacher_label_family_id(base.board, base.side, rules));

                const BuiltIntegrationLabel built = build_integration_label(base, "base", rules);
                const TeacherLabel& label = built.label;
                KADOKA_REQUIRE(label.board_size == n);
                KADOKA_REQUIRE(label.family_id == family.family_id);
                KADOKA_REQUIRE(label.quality == TeacherQuality::T2StrongEnsemble);
                KADOKA_REQUIRE(label.selected_move && *label.selected_move == base.played);

                // 正準手は family の変換で写した手と一致し、逆写像で元の手へ戻る
                const Position expected_canonical = map_move_to_canonical(family.transform_from_raw, base.played, n);
                KADOKA_REQUIRE(label.canonical_move && *label.canonical_move == expected_canonical);
                KADOKA_REQUIRE(map_move_from_canonical(*label.canonical_transform, *label.canonical_move, n) == base.played);

                // 正準形の盤面では、正準手が合法である
                const Board canonical_board = integration_board_from_identity(family.canonical);
                KADOKA_REQUIRE(contains_move(
                    rules::legal_moves(canonical_board, family.canonical.side_to_move), *label.canonical_move));

                // 候補 coverage: 着手を含み、上限以下で、重複がなく、全て合法手である
                const std::vector<Position> legal = rules::legal_moves(base.board, base.side);
                const std::vector<CoverageCandidate>& candidates = built.coverage.candidates;
                KADOKA_REQUIRE(!candidates.empty());
                KADOKA_REQUIRE(candidates.size() <= kIntegrationBudget.max_candidates);
                bool played_included = false;
                for (std::size_t i = 0; i < candidates.size(); ++i) {
                    KADOKA_REQUIRE(contains_move(legal, candidates[i].move));
                    for (std::size_t j = i + 1; j < candidates.size(); ++j) {
                        KADOKA_REQUIRE(!(candidates[i].move == candidates[j].move));
                    }
                    if (candidates[i].move == base.played) played_included = true;
                    // 危険な手の枠で選んだ手は、危険と判定された手の中からだけ選ばれる
                    for (CandidateReason reason : candidates[i].reasons) {
                        if (reason != CandidateReason::HardNegative) continue;
                        ++hard_negative_count;
                        KADOKA_REQUIRE(contains_move(
                            dangerous_looking_moves(base.board, base.side, legal), candidates[i].move));
                    }
                }
                KADOKA_REQUIRE(played_included);

                // JSON の往復で family_id・正準手・変換・盤面サイズが保たれ、書き直すと同じ文字列になる
                const std::string json = teacher_label_to_json(label);
                const TeacherLabel restored = teacher_label_from_json(json);
                KADOKA_REQUIRE(restored.family_id == label.family_id);
                KADOKA_REQUIRE(restored.canonical_move == label.canonical_move);
                KADOKA_REQUIRE(restored.canonical_transform == label.canonical_transform);
                KADOKA_REQUIRE(restored.board_size == n);
                KADOKA_REQUIRE(teacher_label_to_json(restored) == json);
            }
        }
    }
    // 危険な手の枠（hard negative）が、実際の盤面サイズの局面で選ばれることを確かめる
    KADOKA_REQUIRE(hard_negative_count > 0);
}

// 8対称形のラベルを作り、重複統合が family と正準手ごとに1件へまとめることを確かめる
void test_integration_merge_collapses_symmetric_images_per_size() {
    const RulesetIdentity rules{};
    for (const std::size_t n : kIntegrationSizes) {
        for (const IntegrationState& base : sample_integration_states(n, 11U)) {
            const CanonicalFamily base_family = make_canonical_family(make_position_identity(base.board, base.side, rules));

            std::vector<FamilyLabelInput> inputs;
            std::vector<TeacherLabel> image_labels;
            std::set<std::size_t> canonical_keys;
            for (std::size_t index = 0; index < 8; ++index) {
                const IntegrationState image = integration_image(base, kIntegrationSymmetries[index]);
                const CanonicalFamily family = make_canonical_family(make_position_identity(image.board, image.side, rules));
                KADOKA_REQUIRE(family.family_id == base_family.family_id);

                const BuiltIntegrationLabel built = build_integration_label(image, "image-" + std::to_string(index), rules);
                KADOKA_REQUIRE(built.label.canonical_move.has_value());
                canonical_keys.insert(built.label.canonical_move->row * n + built.label.canonical_move->col);
                image_labels.push_back(built.label);
                inputs.push_back(FamilyLabelInput{built.label, family.transform_from_raw});
            }

            // 同じ family・同じ正準手のラベルは1件になり、残りは除外として理由と内容が残る
            const FamilyLabelMergeResult merged = merge_family_labels(inputs);
            KADOKA_REQUIRE(merged.group_count == canonical_keys.size());
            KADOKA_REQUIRE(merged.kept.size() == merged.group_count);
            KADOKA_REQUIRE(merged.kept.size() + merged.exclusions.size() == 8);
            for (const TeacherLabel& kept : merged.kept) {
                KADOKA_REQUIRE(kept.family_id == base_family.family_id);
            }
        }
    }
}

// 3 サイズの局面の8対称形を family 単位で分割し、跨がりが0件で、JSON 往復を通ることを確かめる
void test_integration_split_keeps_each_size_family_on_one_side() {
    const RulesetIdentity rules{};
    std::vector<TeacherLabel> labels;
    std::vector<std::uint64_t> family_ids;
    std::map<std::size_t, std::size_t> per_size;

    for (const std::size_t n : kIntegrationSizes) {
        for (const std::uint32_t seed : {11U, 23U}) {
            for (const IntegrationState& base : sample_integration_states(n, seed)) {
                for (BoardSymmetry symmetry : kIntegrationSymmetries) {
                    const IntegrationState image = integration_image(base, symmetry);
                    const BuiltIntegrationLabel built =
                        build_integration_label(image, "split-" + std::to_string(labels.size()), rules);
                    labels.push_back(built.label);
                    family_ids.push_back(*built.label.family_id);
                    ++per_size[n];
                }
            }
        }
    }
    KADOKA_REQUIRE(per_size.size() == 3);

    const FamilySplitRule rule{2024, 300};
    const std::vector<FamilySplitSide> sides = assign_teacher_label_splits(labels, rule);
    KADOKA_REQUIRE(sides.size() == labels.size());
    KADOKA_REQUIRE(std::count(sides.begin(), sides.end(), FamilySplitSide::Validation) > 0);
    KADOKA_REQUIRE(std::count(sides.begin(), sides.end(), FamilySplitSide::Train) > 0);
    require_no_cross_split_families(family_ids, sides);

    // 同じ family_id のラベルは、サイズに関係なく同じ側に入る
    for (std::size_t i = 0; i < labels.size(); ++i) {
        for (std::size_t j = i + 1; j < labels.size(); ++j) {
            if (family_ids[i] == family_ids[j]) KADOKA_REQUIRE(sides[i] == sides[j]);
        }
    }
}

// 盤面サイズを含めて family_id を区別し、別サイズの局面が同じ family_id を持たないことを確かめる
void test_integration_family_ids_do_not_collide_across_sizes() {
    const RulesetIdentity rules{};
    std::map<std::uint64_t, std::string> identity_by_family;
    std::map<std::string, std::uint64_t> family_by_identity;

    for (const std::size_t n : kIntegrationSizes) {
        // 盤面が空の局面（サイズだけが違う）
        const Board empty(n);
        const CanonicalFamily empty_family = make_canonical_family(make_position_identity(empty, Player::Black, rules));
        KADOKA_REQUIRE(empty_family.canonical.board_size == n);
        for (const std::uint32_t seed : {11U, 23U, 37U}) {
            for (const IntegrationState& base : sample_integration_states(n, seed)) {
                const CanonicalFamily family = make_canonical_family(make_position_identity(base.board, base.side, rules));
                const std::string identity = serialize_position_identity(family.canonical);
                KADOKA_REQUIRE(identity.find("|size=" + std::to_string(n) + "|") != std::string::npos);

                // 同じ正準形は同じ family_id、違う正準形は違う family_id（この標本では衝突しない）
                const auto by_identity = family_by_identity.find(identity);
                if (by_identity == family_by_identity.end()) {
                    family_by_identity.emplace(identity, family.family_id);
                } else {
                    KADOKA_REQUIRE(by_identity->second == family.family_id);
                }
                const auto by_family = identity_by_family.find(family.family_id);
                if (by_family == identity_by_family.end()) {
                    identity_by_family.emplace(family.family_id, identity);
                } else {
                    KADOKA_REQUIRE(by_family->second == identity);
                }
            }
        }
    }
    KADOKA_REQUIRE(family_by_identity.size() == identity_by_family.size());
    KADOKA_REQUIRE(family_by_identity.size() > 3);
}

// 完了した反復は全て探索の記録へ写し、最後の完了反復の根の値だけを残す
StrongSearchTrace make_trace_from_record(const StrongSearchRecord& search, std::size_t incomplete_depth_index) {
    StrongSearchTrace trace;
    for (std::size_t index = 0; index < search.depths.size(); ++index) {
        StrongSearchTraceIteration iteration;
        iteration.depth = search.depths[index].depth;
        iteration.best_move = search.depths[index].best_move;
        iteration.pv = search.depths[index].pv;
        iteration.nodes = search.depths[index].nodes;
        iteration.completed = index != incomplete_depth_index;
        // 根の値は最終深さだけ正しい値を持ち、途中の反復には別の（使われない）値を入れる
        if (index + 1 == search.depths.size()) {
            iteration.root_values = search.root_values;
        } else {
            StrongSearchRootValue stale;
            stale.move = Position{0, 0};
            stale.value = make_score(-100.0);
            stale.lower_bound = -101.0;
            stale.upper_bound = -99.0;
            iteration.root_values = {stale};
        }
        trace.iterations.push_back(std::move(iteration));
    }
    return trace;
}

void test_trace_converts_completed_iterations_only() {
    const StrongSearchRecord source = make_stable_search_record();
    // 13 深さ目は止まった反復として末尾に足す。T1 の記録には入らない
    StrongSearchTrace trace = make_trace_from_record(source, source.depths.size());
    StrongSearchTraceIteration unfinished;
    unfinished.depth = 13;
    unfinished.best_move = Position{4, 4};
    unfinished.pv = {Position{4, 4}};
    unfinished.completed = false;
    trace.iterations.push_back(unfinished);

    const StrongSearchRecord converted = strong_search_record_from_trace(trace);
    KADOKA_REQUIRE(converted.depths.size() == 12);
    KADOKA_REQUIRE(converted.depths.back().depth == 12);
    KADOKA_REQUIRE(converted.depths.back().best_move == (Position{2, 3}));
    KADOKA_REQUIRE(converted.depths.back().pv == source.depths.back().pv);
    KADOKA_REQUIRE(converted.depths.back().nodes == source.depths.back().nodes);
    KADOKA_REQUIRE(converted.root_values.size() == source.root_values.size());
    KADOKA_REQUIRE(judge_strong_search(converted).verdict == StrongSearchVerdict::Accepted);

    const TeacherLabel label = build_strong_teacher_label_from_trace(make_record(), trace, "label-trace", 91);
    KADOKA_REQUIRE(label.quality == TeacherQuality::T1StrongDeterministic);
    KADOKA_REQUIRE(label.family_id && *label.family_id == 91);
    KADOKA_REQUIRE(label.selected_move == (Position{2, 3}));
    KADOKA_REQUIRE(label.strong_search && label.strong_search->completed_depth == 12);
    KADOKA_REQUIRE(label.strong_search && label.strong_search->nodes == 12000);
}

void test_trace_gap_from_incomplete_iteration_is_not_t1() {
    // 中ほどの反復が止まっていれば、深さが連続せず T1 にはならない
    const StrongSearchRecord source = make_stable_search_record();
    const StrongSearchTrace trace = make_trace_from_record(source, 4);
    const StrongSearchRecord converted = strong_search_record_from_trace(trace);
    KADOKA_REQUIRE(converted.depths.size() == 11);
    KADOKA_REQUIRE(judge_strong_search(converted).verdict == StrongSearchVerdict::DepthNotContiguous);

    const TeacherLabel label = build_strong_teacher_label_from_trace(make_engine_record(), trace, "label-gap");
    KADOKA_REQUIRE(label.quality == TeacherQuality::T2StrongEnsemble);
    KADOKA_REQUIRE(!label.strong_search.has_value());
}

void test_trace_without_completed_iteration_falls_back() {
    StrongSearchTrace empty;
    KADOKA_REQUIRE(strong_search_record_from_trace(empty).depths.empty());
    KADOKA_REQUIRE(judge_strong_search(strong_search_record_from_trace(empty)).verdict == StrongSearchVerdict::NoDepth);

    // 完了した反復が無ければ、エンジン結果から T2 を作る
    StrongSearchTrace stopped_at_once;
    StrongSearchTraceIteration first;
    first.depth = 1;
    first.best_move = Position{2, 3};
    first.pv = {Position{2, 3}};
    first.completed = false;
    stopped_at_once.iterations.push_back(first);
    const TeacherLabel label = build_strong_teacher_label_from_trace(make_engine_record(), stopped_at_once, "label-none");
    KADOKA_REQUIRE(label.quality == TeacherQuality::T2StrongEnsemble);
}

void test_trace_exact_stays_t0() {
    RelabelRecord record = make_exact_record();
    const TeacherLabel label = build_strong_teacher_label_from_trace(
        record, make_trace_from_record(make_stable_search_record(), 99), "label-trace-exact");
    KADOKA_REQUIRE(label.quality == TeacherQuality::T0Exact);
    KADOKA_REQUIRE(label.exact);
}

void test_trace_rejects_empty_label_id() {
    bool rejected = false;
    try {
        (void)build_strong_teacher_label_from_trace(make_record(), StrongSearchTrace{}, "");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 8対称形を含む6局面の教師ラベルを作る。各局面は family_id を持つ
std::vector<TeacherLabel> make_family_labels() {
    std::vector<TeacherLabel> labels;
    const BoardSymmetry all[] = {
        BoardSymmetry::Identity,       BoardSymmetry::Rotate90,     BoardSymmetry::Rotate180, BoardSymmetry::Rotate270,
        BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical, BoardSymmetry::Transpose, BoardSymmetry::AntiTranspose,
    };
    for (std::size_t k = 0; k < 6; ++k) {
        Board base(6);
        base.set(Position{k, (k * 2) % 6}, Cell::Black);
        base.set(Position{(k + 2) % 6, 3}, Cell::White);
        base.set(Position{5 - k, 1}, Cell::Black);
        for (BoardSymmetry symmetry : all) {
            const Board image = transform_board_cells(base, symmetry);
            const std::uint64_t family = teacher_label_family_id(image, Player::Black, RulesetIdentity{});
            RelabelRecord record = make_record();
            record.game_id = "game-" + std::to_string(labels.size());
            labels.push_back(build_teacher_label(record, "label-" + std::to_string(labels.size()), family));
        }
    }
    return labels;
}

// 行の JSON から family_id を読み、側ごとの集合にする
std::set<std::uint64_t> families_in_jsonl(const std::string& jsonl) {
    std::set<std::uint64_t> families;
    std::istringstream lines(jsonl);
    std::string line;
    while (std::getline(lines, line)) {
        const TeacherLabel label = teacher_label_from_json(line);
        KADOKA_REQUIRE(label.family_id.has_value());
        families.insert(*label.family_id);
    }
    return families;
}

void test_split_artifact_keeps_each_family_on_one_side() {
    const std::vector<TeacherLabel> labels = make_family_labels();
    const FamilySplitRule rule{2024, 300};
    const TeacherLabelSplitArtifact artifact = build_family_split_teacher_artifact(labels, rule);

    KADOKA_REQUIRE(artifact.train_label_count + artifact.validation_label_count == labels.size());
    KADOKA_REQUIRE(artifact.train_label_count > 0);
    KADOKA_REQUIRE(artifact.validation_label_count > 0);

    // 各側の JSON Lines の行数が件数と一致し、family の集合が両側で交わらない
    const std::set<std::uint64_t> train = families_in_jsonl(artifact.train_jsonl);
    const std::set<std::uint64_t> validation = families_in_jsonl(artifact.validation_jsonl);
    std::vector<std::uint64_t> common;
    std::set_intersection(train.begin(), train.end(), validation.begin(), validation.end(), std::back_inserter(common));
    KADOKA_REQUIRE(common.empty());
    KADOKA_REQUIRE(train.size() == artifact.train_family_count);
    KADOKA_REQUIRE(validation.size() == artifact.validation_family_count);
    KADOKA_REQUIRE(train.size() + validation.size() == 6);

    // 分割の記録は kadoka.family_split.v1 の1行で、relabel_history 用の行は要点を持つ
    KADOKA_REQUIRE(artifact.split_manifest.find("kadoka.family_split.v1") != std::string::npos);
    const std::string expected_prefix =
        "family_split=kadoka.family_split.v1;seed=2024;validation_permille=300;train_families=" +
        std::to_string(artifact.train_family_count) +
        ";validation_families=" + std::to_string(artifact.validation_family_count) +
        ";cross_split_families=0";
    KADOKA_REQUIRE(artifact.relabel_history_line == expected_prefix);

    // 同じ入力なら同じ内容になる（決定的）
    const TeacherLabelSplitArtifact again = build_family_split_teacher_artifact(labels, rule);
    KADOKA_REQUIRE(again.train_jsonl == artifact.train_jsonl);
    KADOKA_REQUIRE(again.validation_jsonl == artifact.validation_jsonl);
}

void test_split_artifact_rejects_missing_family() {
    std::vector<TeacherLabel> labels = make_family_labels();
    labels.back().family_id.reset();
    bool rejected = false;
    try {
        (void)build_family_split_teacher_artifact(labels, FamilySplitRule{1, 100});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

void test_split_artifact_empty_input_is_empty() {
    const TeacherLabelSplitArtifact artifact = build_family_split_teacher_artifact({}, FamilySplitRule{5, 100});
    KADOKA_REQUIRE(artifact.train_jsonl.empty());
    KADOKA_REQUIRE(artifact.validation_jsonl.empty());
    KADOKA_REQUIRE(artifact.train_label_count == 0);
    KADOKA_REQUIRE(artifact.validation_label_count == 0);
    KADOKA_REQUIRE(artifact.relabel_history_line.find("train_families=0;validation_families=0;cross_split_families=0") != std::string::npos);
}

DatasetEntry make_parent_entry(const std::vector<TeacherLabel>& labels) {
    DatasetEntry parent;
    parent.dataset_id = "parent-dataset";
    parent.usage = DatasetUsage::Training;
    parent.provenance.source_type = "test";
    parent.provenance.board_size = 6;
    parent.provenance.created_at = "2026-01-01T00:00:00Z";
    parent.provenance.license = "test";
    for (const TeacherLabel& label : labels) {
        parent.provenance.game_ids.push_back(label.game_id);
    }
    return parent;
}

void test_dataset_split_keeps_families_on_one_side() {
    const std::vector<TeacherLabel> labels = make_family_labels();
    const DatasetEntry parent = make_parent_entry(labels);
    const TeacherLabelDatasetEntries entries = make_family_split_teacher_datasets(
        parent, "train-id", "validation-id", "run-1", "2026-02-01T00:00:00Z", labels, FamilySplitRule{2024, 300});

    // usage は側に応じて決まり、派生の元は親になる
    KADOKA_REQUIRE(entries.train.usage == DatasetUsage::Training);
    KADOKA_REQUIRE(entries.validation.usage == DatasetUsage::Validation);
    KADOKA_REQUIRE(entries.train.provenance.source_type == "derived");
    KADOKA_REQUIRE(entries.validation.provenance.parent_dataset == std::optional<std::string>("parent-dataset"));

    // 派生 Entry の game_id は側ごとに分かれ、合計は入力の対局数と一致する
    std::set<std::string> train_games(entries.train.provenance.game_ids.begin(), entries.train.provenance.game_ids.end());
    std::set<std::string> validation_games(
        entries.validation.provenance.game_ids.begin(), entries.validation.provenance.game_ids.end());
    std::vector<std::string> shared;
    std::set_intersection(train_games.begin(), train_games.end(), validation_games.begin(), validation_games.end(), std::back_inserter(shared));
    KADOKA_REQUIRE(shared.empty());
    KADOKA_REQUIRE(train_games.size() + validation_games.size() == labels.size());

    // 分割の記録が両側の relabel_history に残り、同じ family は同じ側の JSON Lines にだけ入る
    const std::string& split_line = entries.artifact.relabel_history_line;
    KADOKA_REQUIRE(std::find(entries.train.provenance.relabel_history.begin(),
                             entries.train.provenance.relabel_history.end(),
                             split_line) != entries.train.provenance.relabel_history.end());
    KADOKA_REQUIRE(std::find(entries.validation.provenance.relabel_history.begin(),
                             entries.validation.provenance.relabel_history.end(),
                             split_line) != entries.validation.provenance.relabel_history.end());
    const std::set<std::uint64_t> train = families_in_jsonl(entries.artifact.train_jsonl);
    const std::set<std::uint64_t> validation = families_in_jsonl(entries.artifact.validation_jsonl);
    std::vector<std::uint64_t> common;
    std::set_intersection(train.begin(), train.end(), validation.begin(), validation.end(), std::back_inserter(common));
    KADOKA_REQUIRE(common.empty());
    KADOKA_REQUIRE(train.size() + validation.size() == 6);

    // 同じ入力なら派生 Entry も同じ内容になる
    const TeacherLabelDatasetEntries again = make_family_split_teacher_datasets(
        parent, "train-id", "validation-id", "run-1", "2026-02-01T00:00:00Z", labels, FamilySplitRule{2024, 300});
    KADOKA_REQUIRE(dataset_entry_to_json(again.train) == dataset_entry_to_json(entries.train));
    KADOKA_REQUIRE(dataset_entry_to_json(again.validation) == dataset_entry_to_json(entries.validation));
}

// 例外が出ることを確かめる（出なければ失敗）
template <typename Action>
bool throws_invalid_argument(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

void test_dataset_split_rejects_missing_family_and_empty_side() {
    const std::vector<TeacherLabel> labels = make_family_labels();
    const DatasetEntry parent = make_parent_entry(labels);

    // family_id の無いラベルは拒否する
    std::vector<TeacherLabel> missing = labels;
    missing.back().family_id.reset();
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        (void)make_family_split_teacher_datasets(parent, "t", "v", "run", "2026-02-01T00:00:00Z", missing, FamilySplitRule{1, 300});
    }));

    // 1 family（8対称形）だけでは validation 側が空になるため拒否する（空の Dataset は作らない）
    const std::vector<TeacherLabel> one_family(labels.begin(), labels.begin() + 8);
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        (void)make_family_split_teacher_datasets(parent, "t", "v", "run", "2026-02-01T00:00:00Z", one_family, FamilySplitRule{1, 300});
    }));

    // 空の入力・同じ ID・空の run_id も拒否する
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        (void)make_family_split_teacher_datasets(parent, "t", "v", "run", "2026-02-01T00:00:00Z", {}, FamilySplitRule{1, 300});
    }));
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        (void)make_family_split_teacher_datasets(parent, "same", "same", "run", "2026-02-01T00:00:00Z", labels, FamilySplitRule{1, 300});
    }));
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        (void)make_family_split_teacher_datasets(parent, "t", "v", "", "2026-02-01T00:00:00Z", labels, FamilySplitRule{1, 300});
    }));
}

// 書き出し先の一時ディレクトリを作る（既存なら消してから作る）
std::filesystem::path fresh_directory(const std::string& name) {
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / ("kadoka_teacher_label_dataset_" + name);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    std::filesystem::create_directories(directory);
    return directory;
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::ostringstream text;
    text << input.rdbuf();
    return text.str();
}

void test_dataset_write_creates_files_without_temporaries() {
    const std::vector<TeacherLabel> labels = make_family_labels();
    const DatasetEntry parent = make_parent_entry(labels);
    const TeacherLabelDatasetEntries entries = make_family_split_teacher_datasets(
        parent, "train-id", "validation-id", "run-1", "2026-02-01T00:00:00Z", labels, FamilySplitRule{2024, 300});

    const std::filesystem::path directory = fresh_directory("write");
    write_family_split_teacher_datasets(directory.string(), entries);

    const std::filesystem::path train_rows = directory / "train-id.teacher_labels.jsonl";
    const std::filesystem::path validation_rows = directory / "validation-id.teacher_labels.jsonl";
    const std::filesystem::path manifest = directory / "train-id.family_split.jsonl";
    const std::filesystem::path entries_file = directory / "train-id.dataset_entries.jsonl";
    KADOKA_REQUIRE(std::filesystem::exists(train_rows));
    KADOKA_REQUIRE(std::filesystem::exists(validation_rows));
    KADOKA_REQUIRE(std::filesystem::exists(manifest));
    KADOKA_REQUIRE(std::filesystem::exists(entries_file));
    KADOKA_REQUIRE(read_file(train_rows) == entries.artifact.train_jsonl);
    KADOKA_REQUIRE(read_file(validation_rows) == entries.artifact.validation_jsonl);

    // 派生 Entry の JSON Lines は2行で、読み戻すと usage と ID が一致する
    std::istringstream lines(read_file(entries_file));
    std::string first;
    std::string second;
    KADOKA_REQUIRE(static_cast<bool>(std::getline(lines, first)));
    KADOKA_REQUIRE(static_cast<bool>(std::getline(lines, second)));
    KADOKA_REQUIRE(parse_dataset_entry_json(first).usage == DatasetUsage::Training);
    KADOKA_REQUIRE(parse_dataset_entry_json(second).usage == DatasetUsage::Validation);

    // 一時ファイルは残らない
    for (const auto& item : std::filesystem::directory_iterator(directory)) {
        KADOKA_REQUIRE(item.path().extension() != ".tmp");
    }

    // 既存のファイルがあれば拒否し、内容を変えない（他のファイルも作らない）
    const std::filesystem::path other = fresh_directory("write_existing");
    {
        std::ofstream keep(other / "train-id.family_split.jsonl", std::ios::binary);
        keep << "keep";
    }
    bool rejected = false;
    try {
        write_family_split_teacher_datasets(other.string(), entries);
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
    KADOKA_REQUIRE(read_file(other / "train-id.family_split.jsonl") == "keep");
    KADOKA_REQUIRE(!std::filesystem::exists(other / "train-id.teacher_labels.jsonl"));
    KADOKA_REQUIRE(!std::filesystem::exists(other / "validation-id.teacher_labels.jsonl"));
}

void test_dataset_write_refused_input_creates_no_files() {
    // 拒否される入力では make が例外になり、書き出しへ進まない（ファイルは1つも作られない）
    std::vector<TeacherLabel> labels = make_family_labels();
    labels.back().family_id.reset();
    const DatasetEntry parent = make_parent_entry(labels);
    const std::filesystem::path directory = fresh_directory("refused");
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        const TeacherLabelDatasetEntries entries = make_family_split_teacher_datasets(
            parent, "train-id", "validation-id", "run-1", "2026-02-01T00:00:00Z", labels, FamilySplitRule{1, 300});
        write_family_split_teacher_datasets(directory.string(), entries);
    }));
    KADOKA_REQUIRE(std::filesystem::is_empty(directory));
}

}  // namespace

int main() {

    test_t0_exact_is_preferred_and_keeps_ties();
    test_t2_ensemble_keeps_disagreement_and_normalizes_policy();
    test_illegal_engine_is_not_a_vote();
    test_no_legal_engine_is_outcome_only();
    test_incomplete_exact_falls_back_to_engines();
    test_mismatched_scale_and_nan_are_excluded();
    test_empty_label_id_is_rejected();
    test_upgrade_keeps_history_and_rejects_bad_upgrades();
    test_json_contains_teacher_fields();
    test_family_id_json_round_trip_keeps_uint64();
    test_upgraded_label_round_trip_with_history();
    test_legacy_json_without_family_id_is_readable();
    test_family_id_number_and_bad_format_are_rejected();
    test_family_id_is_shared_by_symmetric_positions();
    test_split_connection_keeps_families_on_one_side();
    test_deep_stable_search_is_t1();
    test_shallow_search_falls_back_to_engines();
    test_best_move_flip_across_depths_is_not_t1();
    test_non_contiguous_depths_are_not_t1();
    test_incomplete_bounds_or_scale_are_not_t1();
    test_missing_pv_or_nodes_are_not_t1();
    test_exact_stays_t0_even_with_deep_search();
    test_t1_json_round_trip_keeps_search_summary();
    test_canonical_move_is_same_across_eight_symmetries();
    test_canonical_move_json_round_trip_and_inverse();
    test_legacy_json_without_canonical_fields_is_readable();
    test_invalid_symmetry_name_and_inconsistent_move_are_rejected();
    test_upgrade_inherits_canonical_transform_for_same_family();
    test_integration_pipeline_for_each_board_size();
    test_integration_merge_collapses_symmetric_images_per_size();
    test_integration_split_keeps_each_size_family_on_one_side();
    test_integration_family_ids_do_not_collide_across_sizes();
    test_trace_converts_completed_iterations_only();
    test_trace_gap_from_incomplete_iteration_is_not_t1();
    test_trace_without_completed_iteration_falls_back();
    test_trace_exact_stays_t0();
    test_trace_rejects_empty_label_id();
    test_split_artifact_keeps_each_family_on_one_side();
    test_split_artifact_rejects_missing_family();
    test_split_artifact_empty_input_is_empty();
    test_dataset_split_keeps_families_on_one_side();
    test_dataset_split_rejects_missing_family_and_empty_side();
    test_dataset_write_creates_files_without_temporaries();
    test_dataset_write_refused_input_creates_no_files();
    return 0;
}
