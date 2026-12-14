#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/diagnostic_envelope.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/model_data.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "throws_invalid_argument": "例外 std::invalid_argument が投げられるかを確かめる" }
}
*/
template <typename Fn>
bool throws_invalid_argument(Fn&& fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": { "make_inspection": "Move の判断結果と候補・診断を持つ解析結果を作る" }
}
*/
AIInspection make_inspection(const Game& game) {
    AIInspection inspection;
    const auto legal = game.legal_moves();
    inspection.output = AIOutput(legal.front());
    inspection.output.decision = decision_from_move(legal.front());
    AICandidate first;
    first.move = legal.front();
    first.value = 0.25;
    first.policy = 0.5;
    first.q = -0.125;
    first.value_semantic = ScoreSemantic::Value;
    first.value_perspective = ScorePerspective::Black;
    inspection.candidates.push_back(first);
    AICandidate second;
    second.move = legal.back();
    second.value = 1.5;
    second.policy = 0.5;
    inspection.candidates.push_back(second);
    inspection.diagnostics.push_back(AIDiagnostic{"nodes", "250000"});
    inspection.diagnostics.push_back(AIDiagnostic{"unknown_key", "kept"});
    return inspection;
}

/*
{
  "責務": { "make_identity": "テスト用に fingerprint を持つ同一性を作る" },
  "戻り値": { "ModelRecordIdentity": "モデルとコードの fingerprint を持つ同一性" }
}
*/
ModelRecordIdentity make_identity() {
    ModelRecordIdentity identity;
    identity.model_fingerprint = fingerprint_bytes("model");
    identity.code_fingerprint = fingerprint_bytes("code");
    return identity;
}

/*
{
  "責務": { "write_line": "ModelRecord を codec で1行の文字列にする" },
  "引数": { "record": "書く記録" },
  "戻り値": { "string": "書き出した1行" }
}
*/
std::string write_line(const ModelRecord& record) {
    std::ostringstream output;
    KadokaJsonlCodec{}.write(output, record);
    return output.str();
}

/*
{
  "責務": { "test_move_round_trip_is_byte_stable": "Move の判断結果を make_model_record で作り、書いて読み直すと同じ行になることを確かめる（#446）" }
}
*/
void test_move_round_trip_is_byte_stable() {
    Game game(8, RulesetIdentity{GameVariant::Misere, 1});
    const ModelRecord record = make_model_record(game, "m1", "g1", make_inspection(game), make_identity());

    KADOKA_REQUIRE(record.decision.kind == AIDecisionKind::Move);
    KADOKA_REQUIRE(record.ruleset.variant == GameVariant::Misere);
    KADOKA_REQUIRE(record.diagnostics_schema_version == kAIInspectionSchemaVersion);

    const std::string line = write_line(record);
    KADOKA_REQUIRE(line.find("\"format_version\":\"kadoka.model_record.v2\"") != std::string::npos);
    KADOKA_REQUIRE(line.find("\"game_variant\":\"Misere\"") != std::string::npos ||
                   line.find("\"game_variant\":\"misere\"") != std::string::npos);

    const ModelRecord parsed = parse_model_record(line);
    KADOKA_REQUIRE(parsed.decision.kind == AIDecisionKind::Move);
    KADOKA_REQUIRE(parsed.decision.move.has_value());
    KADOKA_REQUIRE(parsed.ruleset.variant == GameVariant::Misere);
    KADOKA_REQUIRE(parsed.identity.model_fingerprint == record.identity.model_fingerprint);
    KADOKA_REQUIRE(parsed.candidates.size() == 2);
    KADOKA_REQUIRE(parsed.candidates[0].value.semantic == ScoreSemantic::Value);
    KADOKA_REQUIRE(parsed.candidates[0].value.perspective == ScorePerspective::Black);
    KADOKA_REQUIRE(parsed.candidates[0].q.has_value());
    KADOKA_REQUIRE(parsed.candidates[0].q->semantic == ScoreSemantic::Q);
    KADOKA_REQUIRE(!parsed.candidates[1].q.has_value());
    KADOKA_REQUIRE(parsed.diagnostics.size() == 2);
    KADOKA_REQUIRE(parsed.diagnostics[1].key == "unknown_key");

    KADOKA_REQUIRE(write_line(parsed) == line);
}

/*
{
  "責務": { "test_pass_round_trip_does_not_fabricate_move": "Pass は手を捏造せず、selected_move も書かないことを確かめる（pass round-trip）" }
}
*/
void test_pass_round_trip_does_not_fabricate_move() {
    ModelRecord record;
    record.model_id = "m1";
    record.game_id = "g1";
    record.ply = 7;
    record.board_size = 4;
    record.board.assign(16, Cell::Empty);
    record.decision = decision_pass();

    const std::string line = write_line(record);
    KADOKA_REQUIRE(line.find("selected_move") == std::string::npos);
    KADOKA_REQUIRE(line.find("\"kind\":\"Pass\"}") != std::string::npos);

    const ModelRecord parsed = parse_model_record(line);
    KADOKA_REQUIRE(parsed.decision.kind == AIDecisionKind::Pass);
    KADOKA_REQUIRE(!parsed.decision.move.has_value());
    KADOKA_REQUIRE(parsed.ply == 7);
    KADOKA_REQUIRE(write_line(parsed) == line);
}

/*
{
  "責務": { "test_error_decision_round_trip": "Error は安定した code を持ち、手を持たないことを確かめる" }
}
*/
// モデル記録の同一性は、既知なら Model の参照に、未知なら参照無しになる（#457）
void test_model_identity_maps_to_artifact_ref() {
    ModelRecordIdentity unknown;
    KADOKA_REQUIRE(!model_artifact_ref(unknown).has_value());

    ModelRecordIdentity known;
    known.model_fingerprint = fingerprint_bytes("model bytes");
    const std::optional<ArtifactRef> ref = model_artifact_ref(known);
    KADOKA_REQUIRE(ref.has_value());
    KADOKA_REQUIRE(ref->type == ArtifactType::Model);
    KADOKA_REQUIRE(ref->fingerprint == known.model_fingerprint);
    KADOKA_REQUIRE(!ref->locator.has_value());

    ModelRecordIdentity malformed;
    malformed.model_fingerprint = "sha256:abc";
    bool rejected = false;
    try {
        (void)model_artifact_ref(malformed);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

void test_error_decision_round_trip() {
    ModelRecord record;
    record.board_size = 4;
    record.board.assign(16, Cell::Empty);
    record.decision = decision_error("model_unavailable", "model missing");

    const ModelRecord parsed = parse_model_record(write_line(record));
    KADOKA_REQUIRE(parsed.decision.kind == AIDecisionKind::Error);
    KADOKA_REQUIRE(parsed.decision.error.has_value());
    KADOKA_REQUIRE(parsed.decision.error->code == "model_unavailable");
    KADOKA_REQUIRE(!parsed.decision.move.has_value());
}

/*
{
  "責務": { "test_invalid_records_are_rejected": "判断結果と項目の不変条件に反する記録は書かず、読みも拒否することを確かめる" }
}
*/
void test_invalid_records_are_rejected() {
    ModelRecord bad_move;
    bad_move.board_size = 4;
    bad_move.board.assign(16, Cell::Empty);
    bad_move.decision.kind = AIDecisionKind::Move;
    KADOKA_REQUIRE(throws_invalid_argument([&] { write_line(bad_move); }));

    ModelRecord bad_fingerprint;
    bad_fingerprint.board_size = 4;
    bad_fingerprint.board.assign(16, Cell::Empty);
    bad_fingerprint.decision = decision_pass();
    bad_fingerprint.identity.model_fingerprint = "sha256:not-valid";
    KADOKA_REQUIRE(throws_invalid_argument([&] { write_line(bad_fingerprint); }));

    KADOKA_REQUIRE(throws_invalid_argument([] {
        static_cast<void>(parse_model_record(R"({"format_version":"kadoka.model_record.v3"})"));
    }));
    // Pass に手があるのは不変条件違反として拒否する
    KADOKA_REQUIRE(throws_invalid_argument([] {
        static_cast<void>(parse_model_record(R"({"format_version":"kadoka.model_record.v2","model_id":"m","game_id":"g","ply":0,"board_size":4,"player":"black","board":[0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],"ruleset":{"game_variant":"Standard","rules_version":1},"legal_moves":[],"decision":{"kind":"Pass","move":{"row":0,"col":0}},"candidates":[],"identity":{"model_fingerprint":null,"code_fingerprint":null,"config_fingerprint":null,"feature_fingerprint":null,"input_contract":"kadoka.core_state.v1","move_encoding":"kadoka.move.row_col.v1"},"diagnostics_schema_version":2,"diagnostics":{}})"));
    }));
}

/*
{
  "責務": { "test_v1_migrates_to_v2": "v1 の記録を v2 へ移行する。合法手なら Move、合法手に無ければ Pass とし、候補の意味は既定値にすることを確かめる（#446）" }
}
*/
void test_v1_migrates_to_v2() {
    const std::string board = "[0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0]";
    const std::string move_line =
        "{\"format_version\":\"kadoka.model_record.v1\",\"model_id\":\"old\",\"game_id\":\"g\",\"ply\":0,"
        "\"board_size\":4,\"player\":\"black\",\"board\":" + board + ","
        "\"legal_moves\":[{\"row\":1,\"col\":2}],\"selected_move\":{\"row\":1,\"col\":2},"
        "\"candidates\":[{\"move\":{\"row\":1,\"col\":2},\"value\":0.5,\"policy\":1,\"q\":null}],"
        "\"diagnostics\":{\"nodes\":\"10\"}}";
    const ModelRecord migrated = parse_model_record(move_line);
    KADOKA_REQUIRE(migrated.format_version == "kadoka.model_record.v2");
    KADOKA_REQUIRE(migrated.ruleset.variant == GameVariant::Standard);
    KADOKA_REQUIRE(migrated.decision.kind == AIDecisionKind::Move);
    KADOKA_REQUIRE(migrated.decision.move == (Position{1, 2}));
    KADOKA_REQUIRE(migrated.candidates.size() == 1);
    KADOKA_REQUIRE(migrated.candidates[0].value.semantic == ScoreSemantic::Heuristic);
    KADOKA_REQUIRE(migrated.candidates[0].value.scale_id == std::string(kAICandidateUnspecifiedScaleId));
    KADOKA_REQUIRE(!migrated.candidates[0].q.has_value());
    KADOKA_REQUIRE(migrated.diagnostics_schema_version == 1);
    KADOKA_REQUIRE(migrated.identity.model_fingerprint.empty());

    // 合法手が無い v1 の記録は Pass とし、0,0 の手を捏造しない
    const std::string pass_line =
        "{\"format_version\":\"kadoka.model_record.v1\",\"model_id\":\"old\",\"game_id\":\"g\",\"ply\":5,"
        "\"board_size\":4,\"player\":\"white\",\"board\":" + board + ","
        "\"legal_moves\":[],\"selected_move\":{\"row\":0,\"col\":0},"
        "\"candidates\":[],\"diagnostics\":{}}";
    const ModelRecord passed = parse_model_record(pass_line);
    KADOKA_REQUIRE(passed.decision.kind == AIDecisionKind::Pass);
    KADOKA_REQUIRE(!passed.decision.move.has_value());
    KADOKA_REQUIRE(write_line(passed).find("selected_move") == std::string::npos);
}

/*
{
  "責務": { "test_envelope_does_not_enter_record_jsonl": "inspect の envelope は ModelRecord の JSONL へ混ざらず、診断の key/value は往復で保たれることを確かめる（#387）" }
}
*/
void test_envelope_does_not_enter_record_jsonl() {
    Game game(8, RulesetIdentity{GameVariant::Misere, 1});
    AIInspection plain = make_inspection(game);
    AIInspection with_envelope = make_inspection(game);
    KADOKA_REQUIRE(attach_diagnostic_envelope(with_envelope, fingerprint_bytes("config")));
    KADOKA_REQUIRE(with_envelope.envelope != nullptr);

    const std::string plain_line = write_line(make_model_record(game, "m1", "g1", plain, make_identity()));
    const std::string line = write_line(make_model_record(game, "m1", "g1", with_envelope, make_identity()));

    // envelope の有無で、記録の JSONL は1バイトも変わらない
    KADOKA_REQUIRE(line == plain_line);
    KADOKA_REQUIRE(line.find("kadoka.diagnostics") == std::string::npos);
    KADOKA_REQUIRE(line.find("\"sections\"") == std::string::npos);

    // 診断の key/value は、JSONL の往復で変わらない
    const ModelRecord parsed = parse_model_record(line);
    KADOKA_REQUIRE(parsed.diagnostics.size() == with_envelope.diagnostics.size());
    for (std::size_t i = 0; i < parsed.diagnostics.size(); ++i) {
        KADOKA_REQUIRE(parsed.diagnostics[i].key == with_envelope.diagnostics[i].key);
        KADOKA_REQUIRE(parsed.diagnostics[i].value == with_envelope.diagnostics[i].value);
    }
    KADOKA_REQUIRE(write_line(parsed) == line);
}

}  // namespace

int main() {
    try {
        test_model_identity_maps_to_artifact_ref();
        test_move_round_trip_is_byte_stable();
        test_pass_round_trip_does_not_fabricate_move();
        test_error_decision_round_trip();
        test_invalid_records_are_rejected();
        test_v1_migrates_to_v2();
        test_envelope_does_not_enter_record_jsonl();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "model record tests: OK\n";
    return 0;
}
