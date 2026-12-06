#include <cmath>
#include <limits>
#include <regex>
#include <stdexcept>
#include <string>

#include "kadoka_othello/relabel.hpp"
#include "kadoka_othello/relabel_record_schema.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 検査が通る最小の記録を作る（engine 1 件・候補 1 件）
RelabelRecord valid_record() {
    RelabelRecord record;
    record.game_id = "01ARZ3NDEKTSV4RRFFQ69G5FAY";
    record.ply = 3;
    record.board_size = 8;
    RelabelEngineResult engine;
    engine.model_id = "random";
    engine.model_version = "1";
    engine.rating = 1500.0;
    engine.rating_deviation = 350.0;
    engine.seed = 11;
    RelabelCandidateEvaluation candidate;
    candidate.move = Position{2, 3};
    candidate.policy = 0.5;
    candidate.q = 0.1;
    engine.candidates.push_back(candidate);
    record.engines.push_back(engine);
    record.disagreement.distinct_selected_moves = 1;
    return record;
}

// 適合する記録は違反を返さない
void test_valid_record_has_no_problems() {
    KADOKA_REQUIRE(validate_relabel_record_schema(valid_record()).empty());
}

// 同じ engine の結果が2つあれば重複として拒否する（engine 別の結果を潰さない）
void test_duplicate_engine_result_is_rejected() {
    RelabelRecord record = valid_record();
    record.engines.push_back(record.engines.front());
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());

    // seed が違えば別の結果として扱う
    record = valid_record();
    RelabelEngineResult other = record.engines.front();
    other.seed = 12;
    record.engines.push_back(other);
    KADOKA_REQUIRE(validate_relabel_record_schema(record).empty());
}

// 有限でない rating・非正の RD・不正な候補値を拒否する
void test_non_finite_metadata_is_rejected() {
    RelabelRecord record = valid_record();
    record.engines.front().rating = std::numeric_limits<double>::quiet_NaN();
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());

    record = valid_record();
    record.engines.front().rating_deviation = 0.0;
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());

    record = valid_record();
    record.engines.front().candidates.front().policy = 1.5;
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());
}

// 同じ engine が同じ手を2回持つ候補は拒否する
void test_duplicate_candidate_move_is_rejected() {
    RelabelRecord record = valid_record();
    record.engines.front().candidates.push_back(record.engines.front().candidates.front());
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());
}

// exact が未完了なのに after を exact とする記録は矛盾として拒否する
void test_exact_flags_must_be_consistent() {
    RelabelRecord record = valid_record();
    record.after.exact = true;
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());

    record = valid_record();
    record.exact.completed = true;
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());
    record.exact.selected_move = Position{2, 3};
    record.exact.final_disc_difference = 4;
    KADOKA_REQUIRE(validate_relabel_record_schema(record).empty());

    // 合法手がある局面で完了した exact は、選んだ手を持たなければ矛盾する
    record.legal_moves = {Position{2, 3}};
    record.exact.selected_move.reset();
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());

    // 手が無い局面（パス・終局）では、選んだ手が無くても石差があれば整合する
    record.legal_moves.clear();
    KADOKA_REQUIRE(validate_relabel_record_schema(record).empty());
}

// 相違の手数は engine の数以下でなければならず、盤面は 6・8・10 のみ
void test_distinct_moves_and_board_size() {
    RelabelRecord record = valid_record();
    record.disagreement.distinct_selected_moves = 2;
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());

    record = valid_record();
    record.board_size = 7;
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());
}


// 全項目を埋めた記録を作る（診断・exact 完了・制御文字を含む provenance・2^53 を超える seed）
RelabelRecord full_record() {
    RelabelRecord record = valid_record();
    record.side_to_move = Player::White;
    record.source_dataset_id = "dataset \"A\"\tline\x01";
    record.before.selected_move = Position{2, 3};
    record.before.value = ScoreValue{0.25, ScoreSemantic::Value, ScorePerspective::SideToMove, ScoreCertainty::Estimated, "x"};
    record.before.source = "engine:kadoka.test";
    record.confidence_before.confidence = 0.75;
    record.confidence_before.uncertainty = 0.125;
    record.confidence_before.reanalysis_priority = 3.0;
    record.confidence_before.exact_endgame_candidate = true;
    record.board_analysis.legal_move_count = 4;
    record.board_analysis.mobility_difference = -2;
    record.board_analysis.parity = 1;
    record.legal_moves = {Position{2, 3}, Position{3, 2}};
    record.engines.front().seed = (1ULL << 60) + 3ULL;
    record.engines.front().metrics.nodes = (1ULL << 55) + 7ULL;
    record.engines.front().metrics.depth = 6;
    record.engines.front().metrics.elapsed_ms = 12.5;
    record.engines.front().selected_move = Position{2, 3};
    record.engines.front().selected_move_legal = true;
    record.engines.front().diagnostics = {{"depth", "6"}, {"tt", "on"}};
    record.engines.front().candidates.front().value = ScoreValue{-0.3, ScoreSemantic::Value, ScorePerspective::SideToMove, ScoreCertainty::Estimated, "y"};
    record.disagreement.move_disagreement = 0.5;
    record.disagreement.selected_value_stddev = 0.0625;
    record.exact.attempted = true;
    record.exact.completed = true;
    record.exact.nodes = 1234;
    record.exact.selected_move = Position{2, 3};
    record.exact.final_disc_difference = -4;
    record.exact.candidates.push_back(RelabelCandidateEvaluation{Position{2, 3}, ScoreValue{-4.0, ScoreSemantic::DiscDifference, ScorePerspective::SideToMove, ScoreCertainty::Exact, "e"}, std::nullopt, std::nullopt, true});
    record.after.selected_move = Position{2, 3};
    record.after.value = ScoreValue{-4.0, ScoreSemantic::DiscDifference, ScorePerspective::SideToMove, ScoreCertainty::Exact, "e"};
    record.after.exact = true;
    record.after.source = "exact:kadoka.exact";
    record.provenance = {"relabel:v1", "line\nbreak"};
    return record;
}

// 書いた記録を読み戻すと、項目が一致し、書き直した JSON も同じになる（round-trip）
void test_round_trip_keeps_every_field() {
    const RelabelRecord original = full_record();
    const std::string json = relabel_record_to_json(original);
    const RelabelRecord restored = relabel_record_from_json(json);

    KADOKA_REQUIRE(restored.game_id == original.game_id);
    KADOKA_REQUIRE(restored.side_to_move == Player::White);
    KADOKA_REQUIRE(restored.source_dataset_id == original.source_dataset_id);
    KADOKA_REQUIRE(restored.engines.size() == 1);
    KADOKA_REQUIRE(restored.engines.front().seed == (1ULL << 60) + 3ULL);
    KADOKA_REQUIRE(restored.engines.front().metrics.nodes == (1ULL << 55) + 7ULL);
    KADOKA_REQUIRE(restored.engines.front().diagnostics.size() == 2);
    KADOKA_REQUIRE(restored.engines.front().candidates.front().value->value == -0.3);
    KADOKA_REQUIRE(restored.exact.final_disc_difference == -4);
    KADOKA_REQUIRE(restored.after.exact);
    KADOKA_REQUIRE(restored.provenance.size() == 2);
    KADOKA_REQUIRE(restored.provenance[1] == "line\nbreak");
    KADOKA_REQUIRE(restored.confidence_before.exact_endgame_candidate);
    KADOKA_REQUIRE(restored.board_analysis.mobility_difference == -2);

    // 読み戻した記録を書き直すと、元の JSON と一字違わず一致する
    KADOKA_REQUIRE(relabel_record_to_json(restored) == json);
}

// 空の任意項目（null）と空の並びも読み戻せる
void test_round_trip_accepts_empty_optional_fields() {
    RelabelRecord record = valid_record();
    const std::string json = relabel_record_to_json(record);
    const RelabelRecord restored = relabel_record_from_json(json);
    KADOKA_REQUIRE(!restored.before.value.has_value());
    KADOKA_REQUIRE(!restored.exact.selected_move.has_value());
    KADOKA_REQUIRE(!restored.engines.front().metrics.nodes.has_value());
    KADOKA_REQUIRE(relabel_record_to_json(restored) == json);
}

// 版が v1・v2 以外の記録と、版の無い記録は拒否する（#206）
void test_unknown_format_is_rejected() {
    const std::string json = relabel_record_to_json(full_record());
    std::string v3 = json;
    const std::string v2_name = "kadoka.relabel_record.v2";
    v3.replace(v3.find(v2_name), v2_name.size(), "kadoka.relabel_record.v3");
    bool rejected = false;
    try {
        (void)relabel_record_from_json(v3);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    std::string no_format = json;
    const std::string format_item = "\"format\":\"kadoka.relabel_record.v2\",";
    no_format.erase(no_format.find(format_item), format_item.size());
    rejected = false;
    try {
        (void)relabel_record_from_json(no_format);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// v1 の記録（ScoreValue が数値だけ）は既定値で読め、書き直すと v2 になる。再読込は同じ JSON になる（#206）
void test_v1_record_is_read_with_defaults() {
    const std::string json = relabel_record_to_json(full_record());
    // v2 のオブジェクトを数値へ戻して v1 の記録を作る（テスト用の変換）
    const std::regex score_object(
        "\\{\"value\":([^,]+),\"semantic\":\"[^\"]*\",\"perspective\":\"[^\"]*\",\"certainty\":\"[^\"]*\",\"scale_id\":\"[^\"]*\"\\}");
    std::string v1 = std::regex_replace(json, score_object, "$1");
    const std::string v2_name = "kadoka.relabel_record.v2";
    v1.replace(v1.find(v2_name), v2_name.size(), "kadoka.relabel_record.v1");
    KADOKA_REQUIRE(v1 != json);

    const RelabelRecord converted = relabel_record_from_json(v1);
    KADOKA_REQUIRE(converted.before.value.has_value());
    KADOKA_REQUIRE(converted.before.value->semantic == ScoreSemantic::Heuristic);
    KADOKA_REQUIRE(converted.before.value->scale_id.empty());

    const std::string rewritten = relabel_record_to_json(converted);
    KADOKA_REQUIRE(rewritten.find("\"format\":\"kadoka.relabel_record.v2\"") != std::string::npos);
    KADOKA_REQUIRE(relabel_record_to_json(relabel_record_from_json(rewritten)) == rewritten);
}

// 不正な JSON（末尾の余分な文字）と、schema に違反する記録は拒否する
void test_invalid_json_and_schema_violations_are_rejected() {
    const std::string json = relabel_record_to_json(full_record());
    bool rejected = false;
    try {
        (void)relabel_record_from_json(json + "x");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    // 同じ engine の結果が2つある記録は、書けても読み戻しで拒否する
    RelabelRecord duplicate = valid_record();
    duplicate.engines.push_back(duplicate.engines.front());
    rejected = false;
    try {
        (void)relabel_record_from_json(relabel_record_to_json(duplicate));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 診断のキーが重複した記録は schema 検査で拒否する
void test_duplicate_diagnostic_key_is_rejected() {
    RelabelRecord record = valid_record();
    record.engines.front().diagnostics = {{"depth", "6"}, {"depth", "7"}};
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());
}

}  // namespace

int main() {
    test_v1_record_is_read_with_defaults();
    test_valid_record_has_no_problems();
    test_duplicate_engine_result_is_rejected();
    test_non_finite_metadata_is_rejected();
    test_duplicate_candidate_move_is_rejected();
    test_exact_flags_must_be_consistent();
    test_distinct_moves_and_board_size();
    test_round_trip_keeps_every_field();
    test_round_trip_accepts_empty_optional_fields();
    test_unknown_format_is_rejected();
    test_invalid_json_and_schema_violations_are_rejected();
    test_duplicate_diagnostic_key_is_rejected();
    return 0;
}
