#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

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
    return 0;
}
