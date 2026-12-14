#include "kadoka_othello/defensive_selection.hpp"
#include "test_support.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::othello;

namespace {

// 引数の関数が invalid_argument を投げるかを確かめる
template <typename Fn> bool throws_invalid_argument(Fn&& fn) {
    try {
        static_cast<void>(fn());
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// 文字列が含まれるかを判定する
bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

// 既定の閾値（hard 0.9・soft 0.5・信頼 0.5・安全 0.5・安全手最低 1）の profile を作る
RiskThresholdProfile default_profile() {
    RiskThresholdProfile profile;
    profile.profile_id = "test";
    return profile;
}

// 1件の候補を作る。行・列の位置と、校正済み p_catastrophic・p_safe・routing 信頼度を指定する
DefensiveCandidate candidate(std::size_t row, std::size_t col, double p_cat, double p_safe,
                             double routing_confidence = 0.9) {
    DefensiveCandidate c;
    c.move = Position{row, col};
    c.risk.p_catastrophic = p_cat;
    c.risk.p_safe_within_regret = p_safe;
    c.routing.final_routing_confidence = routing_confidence;
    c.routing.calibrator_id = "test";
    return c;
}

// 候補の位置が含まれる添字の集まりを、添字の列として比べる
bool same_indices(const std::vector<std::size_t>& actual, const std::vector<std::size_t>& expected) {
    return actual == expected;
}

void test_risky_candidates_are_removed_and_safe_move_is_chosen() {
    // 0 は hard reject、1 は安全、2 は中立。安全な 1 を選び、0 だけ除外される
    const std::vector<DefensiveCandidate> moves{
        candidate(0, 0, 0.95, 0.02),
        candidate(0, 1, 0.10, 0.90),
        candidate(0, 2, 0.30, 0.20),
    };
    const DefensiveSelectionResult result = select_defensive_move(moves, default_profile());
    KADOKA_REQUIRE(validate_ai_decision(result.decision));
    KADOKA_REQUIRE(result.decision.kind == AIDecisionKind::Move);
    KADOKA_REQUIRE(result.chosen_index.value() == 1);
    KADOKA_REQUIRE(same_indices(result.remaining_indices, {1, 2}));
    KADOKA_REQUIRE(result.candidates[0].removed);
    KADOKA_REQUIRE(result.candidates[0].reason == "hard_reject");
    KADOKA_REQUIRE(!result.candidates[1].removed);
    KADOKA_REQUIRE(result.candidates[1].reason == "safe");
    KADOKA_REQUIRE(result.diagnostics.hard_rejected_count == 1);
    KADOKA_REQUIRE(result.diagnostics.remaining_count == 2);
    KADOKA_REQUIRE(!result.diagnostics.all_risky);
    KADOKA_REQUIRE(!result.diagnostics.least_bad_used);
}

void test_untrusted_high_risk_is_not_removed() {
    // routing が低い候補は hard reject の根拠として信用せず、除外しない
    const std::vector<DefensiveCandidate> moves{
        candidate(1, 0, 0.97, 0.01, 0.1),
        candidate(1, 1, 0.20, 0.80),
    };
    const DefensiveSelectionResult result = select_defensive_move(moves, default_profile());
    KADOKA_REQUIRE(!result.candidates[0].removed);
    KADOKA_REQUIRE(!result.candidates[0].trusted);
    KADOKA_REQUIRE(result.candidates[0].soft_penalized);
    KADOKA_REQUIRE(result.chosen_index.value() == 1);
    KADOKA_REQUIRE(result.diagnostics.trusted_count == 1);
}

void test_all_risky_fixture_chooses_minimum_risk_move() {
    // 全候補が hard reject。最小の p_catastrophic の手（添字 1）を least_bad として選ぶ
    const std::vector<DefensiveCandidate> moves{
        candidate(2, 0, 0.97, 0.01),
        candidate(2, 1, 0.92, 0.01),
        candidate(2, 2, 0.99, 0.01),
    };
    const DefensiveSelectionResult result = select_defensive_move(moves, default_profile());
    KADOKA_REQUIRE(validate_ai_decision(result.decision));
    KADOKA_REQUIRE(result.chosen_index.value() == 1);
    KADOKA_REQUIRE(result.decision.move.value() == (Position{2, 1}));
    KADOKA_REQUIRE(result.diagnostics.least_bad_used);
    KADOKA_REQUIRE(result.diagnostics.all_risky);
    KADOKA_REQUIRE(result.diagnostics.hard_rejected_count == 3);
    // least_bad の時は全候補を残すため、候補集合は空にならない
    KADOKA_REQUIRE(same_indices(result.remaining_indices, {0, 1, 2}));
    for (const DefensiveCandidateDiagnostic& c : result.candidates) {
        KADOKA_REQUIRE(!c.removed);
    }
}

void test_few_safe_moves_fall_back_to_least_bad() {
    // 安全手は1件（添字 0）だけで、最低数が2なので足りない。全候補から最小 risk の手（添字 1）を選ぶ
    RiskThresholdProfile profile = default_profile();
    profile.minimum_safe_moves = 2;
    const std::vector<DefensiveCandidate> moves{
        candidate(3, 0, 0.30, 0.90),
        candidate(3, 1, 0.20, 0.10),
        candidate(3, 2, 0.45, 0.10),
    };
    const DefensiveSelectionResult result = select_defensive_move(moves, profile);
    KADOKA_REQUIRE(result.diagnostics.least_bad_used);
    KADOKA_REQUIRE(!result.diagnostics.all_risky);
    KADOKA_REQUIRE(result.diagnostics.safe_count == 1);
    KADOKA_REQUIRE(result.chosen_index.value() == 1);
    KADOKA_REQUIRE(same_indices(result.remaining_indices, {0, 1, 2}));
}

void test_normal_value_breaks_risk_ties_when_enabled() {
    // 同じ risk の2手。通常評価値が高い方（添字 1）を選ぶ。無効なら添字の小さい方
    std::vector<DefensiveCandidate> moves{
        candidate(4, 0, 0.95, 0.01),
        candidate(4, 1, 0.95, 0.01),
    };
    moves[0].normal_value = 0.1;
    moves[1].normal_value = 0.7;

    DefensiveSelectionOptions enabled;
    enabled.use_normal_value_tie_break = true;
    const DefensiveSelectionResult with_tie = select_defensive_move(moves, default_profile(), enabled);
    KADOKA_REQUIRE(with_tie.chosen_index.value() == 1);
    KADOKA_REQUIRE(with_tie.tie_break_by_normal_value_used);

    const DefensiveSelectionResult without_tie = select_defensive_move(moves, default_profile());
    KADOKA_REQUIRE(without_tie.chosen_index.value() == 0);
    KADOKA_REQUIRE(!without_tie.tie_break_by_normal_value_used);
}

void test_normal_value_tie_break_needs_values_for_all_tied_moves() {
    // 通常評価値が一部しか無い時は tie-break を使わず、添字の小さい方を選ぶ
    std::vector<DefensiveCandidate> moves{
        candidate(4, 2, 0.20, 0.80),
        candidate(4, 3, 0.20, 0.80),
    };
    moves[1].normal_value = 0.9;
    DefensiveSelectionOptions enabled;
    enabled.use_normal_value_tie_break = true;
    const DefensiveSelectionResult result = select_defensive_move(moves, default_profile(), enabled);
    KADOKA_REQUIRE(result.chosen_index.value() == 0);
    KADOKA_REQUIRE(!result.tie_break_by_normal_value_used);
}

void test_selection_is_deterministic_and_ties_use_lowest_index() {
    const std::vector<DefensiveCandidate> moves{
        candidate(5, 0, 0.20, 0.80),
        candidate(5, 1, 0.20, 0.80),
        candidate(5, 2, 0.20, 0.80),
    };
    const std::string first = defensive_selection_to_json(select_defensive_move(moves, default_profile()));
    for (int i = 0; i < 5; ++i) {
        KADOKA_REQUIRE(defensive_selection_to_json(select_defensive_move(moves, default_profile())) == first);
    }
    KADOKA_REQUIRE(select_defensive_move(moves, default_profile()).chosen_index.value() == 0);
}

void test_legal_pass_when_no_candidates() {
    // 合法手が無い時は Pass を返し、候補集合は空のまま
    const DefensiveSelectionResult result = select_defensive_move({}, default_profile());
    KADOKA_REQUIRE(validate_ai_decision(result.decision));
    KADOKA_REQUIRE(result.decision.kind == AIDecisionKind::Pass);
    KADOKA_REQUIRE(!result.chosen_index.has_value());
    KADOKA_REQUIRE(result.remaining_indices.empty());
    KADOKA_REQUIRE(defensive_selection_to_json(result).find("\"decision\":\"Pass\"") != std::string::npos);
}

void test_invalid_inputs_are_rejected() {
    std::vector<DefensiveCandidate> duplicated{candidate(6, 6, 0.1, 0.9), candidate(6, 6, 0.2, 0.8)};
    KADOKA_REQUIRE(throws_invalid_argument([&] { return select_defensive_move(duplicated, default_profile()); }));

    std::vector<DefensiveCandidate> non_finite{candidate(6, 7, 0.1, 0.9)};
    non_finite[0].normal_value = std::nan("");
    KADOKA_REQUIRE(throws_invalid_argument([&] { return select_defensive_move(non_finite, default_profile()); }));

    RiskThresholdProfile bad = default_profile();
    bad.least_bad_fallback = "random";
    const std::vector<DefensiveCandidate> one{candidate(6, 8, 0.1, 0.9)};
    KADOKA_REQUIRE(throws_invalid_argument([&] { return select_defensive_move(one, bad); }));
}

void test_json_reports_decision_and_diagnostics() {
    const std::vector<DefensiveCandidate> moves{
        candidate(7, 0, 0.95, 0.02),
        candidate(7, 1, 0.97, 0.02),
    };
    const std::string json = defensive_selection_to_json(select_defensive_move(moves, default_profile()));
    KADOKA_REQUIRE(contains(json, kDefensiveSelectionFormat));
    KADOKA_REQUIRE(contains(json, "\"least_bad_used\":true"));
    KADOKA_REQUIRE(contains(json, "\"all_risky\":true"));
    KADOKA_REQUIRE(contains(json, "\"chosen\":{\"row\":7,\"col\":0}"));
    KADOKA_REQUIRE(contains(json, "\"profile_id\":\"test\""));
}

}  // namespace

int main() {
    test_risky_candidates_are_removed_and_safe_move_is_chosen();
    test_untrusted_high_risk_is_not_removed();
    test_all_risky_fixture_chooses_minimum_risk_move();
    test_few_safe_moves_fall_back_to_least_bad();
    test_normal_value_breaks_risk_ties_when_enabled();
    test_normal_value_tie_break_needs_values_for_all_tied_moves();
    test_selection_is_deterministic_and_ties_use_lowest_index();
    test_legal_pass_when_no_candidates();
    test_invalid_inputs_are_rejected();
    test_json_reports_decision_and_diagnostics();
    return 0;
}
