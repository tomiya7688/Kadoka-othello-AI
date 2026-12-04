#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/family_split.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/teacher_label.hpp"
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
    return 0;
}
