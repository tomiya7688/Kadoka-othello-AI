#include <cmath>
#include <exception>
#include <iostream>
#include <stdexcept>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/score_value.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

ScoreValue make_score(
    double value,
    ScoreSemantic semantic,
    ScorePerspective perspective) {
    ScoreValue score;
    score.value = value;
    score.semantic = semantic;
    score.perspective = perspective;
    score.scale_id = "test.v1";
    return score;
}

// 列挙値の文字列表現が往復変換で元に戻ることを確認する
void test_enum_string_round_trip() {
    const ScoreSemantic semantics[] = {
        ScoreSemantic::Heuristic, ScoreSemantic::Value, ScoreSemantic::Q,
        ScoreSemantic::WinDrawLoss, ScoreSemantic::DiscDifference};
    for (const auto semantic : semantics) {
        const auto parsed = parse_score_semantic(to_string(semantic));
        KADOKA_REQUIRE(parsed.has_value());
        KADOKA_REQUIRE(*parsed == semantic);
    }

    const ScorePerspective perspectives[] = {
        ScorePerspective::SideToMove, ScorePerspective::Black,
        ScorePerspective::White, ScorePerspective::RootPlayer};
    for (const auto perspective : perspectives) {
        const auto parsed = parse_score_perspective(to_string(perspective));
        KADOKA_REQUIRE(parsed.has_value());
        KADOKA_REQUIRE(*parsed == perspective);
    }

    const ScoreCertainty certainties[] = {ScoreCertainty::Estimated, ScoreCertainty::Exact};
    for (const auto certainty : certainties) {
        const auto parsed = parse_score_certainty(to_string(certainty));
        KADOKA_REQUIRE(parsed.has_value());
        KADOKA_REQUIRE(*parsed == certainty);
    }
}

// 未知の文字列・大文字小文字違いは復元できないことを確認する
void test_unknown_strings_are_rejected() {
    KADOKA_REQUIRE(!parse_score_semantic("value").has_value());
    KADOKA_REQUIRE(!parse_score_semantic("").has_value());
    KADOKA_REQUIRE(!parse_score_perspective("root").has_value());
    KADOKA_REQUIRE(!parse_score_certainty("exact").has_value());
}

// 値域と有限性の境界を確認する
void test_validate_score_bounds() {
    const auto value_score = make_score(1.0, ScoreSemantic::Value, ScorePerspective::SideToMove);
    KADOKA_REQUIRE(validate_score(value_score));
    KADOKA_REQUIRE(validate_score(make_score(-1.0, ScoreSemantic::Q, ScorePerspective::Black)));
    KADOKA_REQUIRE(!validate_score(make_score(1.0001, ScoreSemantic::Value, ScorePerspective::Black)));
    KADOKA_REQUIRE(!validate_score(make_score(-1.5, ScoreSemantic::WinDrawLoss, ScorePerspective::White)));

    // 有限数でない値は拒否する
    KADOKA_REQUIRE(!validate_score(make_score(std::nan(""), ScoreSemantic::Heuristic, ScorePerspective::Black)));
    KADOKA_REQUIRE(!validate_score(make_score(HUGE_VAL, ScoreSemantic::Heuristic, ScorePerspective::Black)));

    // 石数差は整数だけを許す（正規化値へ暗黙変換しないための検査）
    KADOKA_REQUIRE(validate_score(make_score(12.0, ScoreSemantic::DiscDifference, ScorePerspective::Black)));
    KADOKA_REQUIRE(!validate_score(make_score(0.5, ScoreSemantic::DiscDifference, ScorePerspective::Black)));
    // 石数差は [-1, 1] に縛られない
    KADOKA_REQUIRE(validate_score(make_score(-40.0, ScoreSemantic::DiscDifference, ScorePerspective::Black)));

    // 尺度IDが空なら拒否する
    ScoreValue no_scale = make_score(0.0, ScoreSemantic::Value, ScorePerspective::Black);
    no_scale.scale_id.clear();
    KADOKA_REQUIRE(!validate_score(no_scale));
}

// 色反転（手番の入れ替わり）で符号が反転することを確認する
void test_convert_perspective_color_inversion() {
    // 黒番の局面で、黒基準のスコア +0.5 は白基準では -0.5 になる
    const auto black_score = make_score(0.5, ScoreSemantic::Value, ScorePerspective::Black);
    const auto as_white = convert_perspective(black_score, ScorePerspective::White, Player::Black, Player::Black);
    KADOKA_REQUIRE(as_white.perspective == ScorePerspective::White);
    KADOKA_REQUIRE(std::abs(as_white.value + 0.5) < 1e-12);
    // semantic・scale_id・certainty は保持する
    KADOKA_REQUIRE(as_white.semantic == ScoreSemantic::Value);
    KADOKA_REQUIRE(as_white.scale_id == "test.v1");

    // 同じ視点への変換は符号を変えない
    const auto same = convert_perspective(black_score, ScorePerspective::Black, Player::White, Player::Black);
    KADOKA_REQUIRE(std::abs(same.value - 0.5) < 1e-12);
}

// SideToMove は局面の手番で解決されることを確認する
void test_convert_perspective_side_to_move_resolution() {
    // 手番が白の局面で、手番基準のスコア +0.25 は黒基準では -0.25
    const auto side_score = make_score(0.25, ScoreSemantic::Q, ScorePerspective::SideToMove);
    const auto as_black = convert_perspective(side_score, ScorePerspective::Black, Player::White, Player::Black);
    KADOKA_REQUIRE(std::abs(as_black.value + 0.25) < 1e-12);

    // 手番が黒なら手番基準から黒基準への変換は符号を変えない
    const auto as_black_when_black = convert_perspective(side_score, ScorePerspective::Black, Player::Black, Player::Black);
    KADOKA_REQUIRE(std::abs(as_black_when_black.value - 0.25) < 1e-12);
}

// RootPlayer は根のプレイヤーで解決されることを確認する
void test_convert_perspective_root_player_resolution() {
    // 根が白の探索で、根基準のスコア +0.75 は黒基準では -0.75
    const auto root_score = make_score(0.75, ScoreSemantic::WinDrawLoss, ScorePerspective::RootPlayer);
    const auto as_black = convert_perspective(root_score, ScorePerspective::Black, Player::Black, Player::White);
    KADOKA_REQUIRE(std::abs(as_black.value + 0.75) < 1e-12);

    // 根が黒なら根基準から黒基準への変換は符号を変えない
    const auto same = convert_perspective(root_score, ScorePerspective::Black, Player::White, Player::Black);
    KADOKA_REQUIRE(std::abs(same.value - 0.75) < 1e-12);
}

// 変換を2回行うと元の値に戻ることを確認する（符号の対称性）
void test_convert_perspective_is_involutive() {
    const auto original = make_score(-0.3, ScoreSemantic::Value, ScorePerspective::White);
    const auto once = convert_perspective(original, ScorePerspective::Black, Player::Black, Player::White);
    const auto twice = convert_perspective(once, ScorePerspective::White, Player::Black, Player::White);
    KADOKA_REQUIRE(std::abs(twice.value - original.value) < 1e-12);
    KADOKA_REQUIRE(twice.perspective == ScorePerspective::White);
}

// negamax の符号反転が value だけを変えることを確認する
void test_negate_for_negamax() {
    ScoreValue exact = make_score(12.0, ScoreSemantic::DiscDifference, ScorePerspective::SideToMove);
    exact.certainty = ScoreCertainty::Exact;
    const auto negated = negate_for_negamax(exact);
    KADOKA_REQUIRE(std::abs(negated.value + 12.0) < 1e-12);
    KADOKA_REQUIRE(negated.semantic == ScoreSemantic::DiscDifference);
    KADOKA_REQUIRE(negated.perspective == ScorePerspective::SideToMove);
    KADOKA_REQUIRE(negated.certainty == ScoreCertainty::Exact);
    KADOKA_REQUIRE(negated.scale_id == "test.v1");
}

// AICandidate の既定契約（未確定の仮定）と、位置引数の初期化が従来どおり動くことを確認する
void test_ai_candidate_default_contract() {
    const AICandidate legacy{Position{2, 3}, 0.42, 0.70};
    KADOKA_REQUIRE(legacy.move == (Position{2, 3}));
    KADOKA_REQUIRE(std::abs(legacy.value - 0.42) < 1e-12);
    KADOKA_REQUIRE(legacy.value_semantic == ScoreSemantic::Heuristic);
    KADOKA_REQUIRE(legacy.value_perspective == ScorePerspective::SideToMove);
    KADOKA_REQUIRE(!legacy.q.has_value());
}

// 候補の数値の契約（有限数・policy は 0〜1）を確認する（#450）
// None は符号の基準を持たず、他の視点へ変換できないことを確認する（#450）
void test_none_perspective_contract() {
    const auto parsed = parse_score_perspective(to_string(ScorePerspective::None));
    KADOKA_REQUIRE(parsed.has_value());
    KADOKA_REQUIRE(*parsed == ScorePerspective::None);

    const auto none_score = make_score(0.4, ScoreSemantic::Heuristic, ScorePerspective::None);
    KADOKA_REQUIRE(validate_score(none_score));

    // 同じ None への変換は値を変えない
    const auto same = convert_perspective(none_score, ScorePerspective::None, Player::Black, Player::Black);
    KADOKA_REQUIRE(std::abs(same.value - 0.4) < 1e-12);

    // None と他の視点の間の変換は拒否する
    bool threw_to_black = false;
    try {
        static_cast<void>(convert_perspective(none_score, ScorePerspective::Black, Player::Black, Player::Black));
    } catch (const std::invalid_argument&) {
        threw_to_black = true;
    }
    KADOKA_REQUIRE(threw_to_black);

    bool threw_from_black = false;
    const auto black_score = make_score(0.4, ScoreSemantic::Value, ScorePerspective::Black);
    try {
        static_cast<void>(convert_perspective(black_score, ScorePerspective::None, Player::Black, Player::Black));
    } catch (const std::invalid_argument&) {
        threw_from_black = true;
    }
    KADOKA_REQUIRE(threw_from_black);
}

void test_ai_candidate_validation() {
    AICandidate ok{Position{2, 3}, 0.4, 0.5};
    KADOKA_REQUIRE(validate_ai_candidate(ok));
    ok.policy = 0.0;
    KADOKA_REQUIRE(validate_ai_candidate(ok));
    ok.policy = 1.0;
    KADOKA_REQUIRE(validate_ai_candidate(ok));
    ok.q = -3.0;  // Q の値域は意味に依存するため、ここでは有限数であれば受理する
    KADOKA_REQUIRE(validate_ai_candidate(ok));

    AICandidate bad_policy{Position{2, 3}, 0.4, 1.0001};
    KADOKA_REQUIRE(!validate_ai_candidate(bad_policy));
    bad_policy.policy = -0.1;
    KADOKA_REQUIRE(!validate_ai_candidate(bad_policy));
    bad_policy.policy = std::nan("");
    KADOKA_REQUIRE(!validate_ai_candidate(bad_policy));

    AICandidate bad_value{Position{2, 3}, HUGE_VAL, 0.5};
    KADOKA_REQUIRE(!validate_ai_candidate(bad_value));

    AICandidate bad_q{Position{2, 3}, 0.1, 0.5};
    bad_q.q = std::nan("");
    KADOKA_REQUIRE(!validate_ai_candidate(bad_q));
}

}  // namespace

// 候補の型付きスコア（ScoreValue）への読み取りと、inspection の版を確認する（#450）
void test_candidate_typed_score() {
    AICandidate legacy{Position{2, 3}, 0.42, 0.70};
    const ScoreValue value = candidate_value_score(legacy);
    KADOKA_REQUIRE(std::abs(value.value - 0.42) < 1e-12);
    KADOKA_REQUIRE(value.semantic == ScoreSemantic::Heuristic);
    KADOKA_REQUIRE(value.perspective == ScorePerspective::SideToMove);
    KADOKA_REQUIRE(value.certainty == ScoreCertainty::Estimated);
    KADOKA_REQUIRE(value.scale_id == kAICandidateUnspecifiedScaleId);
    KADOKA_REQUIRE(validate_score(value));

    // Q を提供しない候補は空を返す
    KADOKA_REQUIRE(!candidate_q_score(legacy).has_value());

    // Q を提供する候補は Q の意味で読む。視点は value と同じ
    legacy.q = 0.3;
    legacy.value_perspective = ScorePerspective::None;
    const auto q = candidate_q_score(legacy);
    KADOKA_REQUIRE(q.has_value());
    KADOKA_REQUIRE(std::abs(q->value - 0.3) < 1e-12);
    KADOKA_REQUIRE(q->semantic == ScoreSemantic::Q);
    KADOKA_REQUIRE(q->perspective == ScorePerspective::None);

    // inspection の版は v2 で始まる
    const AIInspection inspection;
    KADOKA_REQUIRE(inspection.schema_version == kAIInspectionSchemaVersion);
    KADOKA_REQUIRE(kAIInspectionSchemaVersion == 2);
}

int main() {
    try {
        test_enum_string_round_trip();
        test_unknown_strings_are_rejected();
        test_validate_score_bounds();
        test_convert_perspective_color_inversion();
        test_convert_perspective_side_to_move_resolution();
        test_convert_perspective_root_player_resolution();
        test_convert_perspective_is_involutive();
        test_negate_for_negamax();
        test_ai_candidate_default_contract();
        test_ai_candidate_validation();
        test_none_perspective_contract();
        test_candidate_typed_score();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "score value tests: OK\n";
    return 0;
}
