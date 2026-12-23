#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/confidence.hpp"
#include "kadoka_othello/diagnostic_envelope.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/model_data.hpp"
#include "kadoka_othello/relabel.hpp"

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
  "責務": { "make_inspection": "Move の判断結果と候補・診断を持つ解析結果を作る。合法手が無い局面（pass の局面）では Pass の判断結果を作る（#47）" },
  "処理": [
    "合法手が無ければ Pass の判断結果だけを持つ解析結果を返す",
    "合法手があれば先頭の手を Move の判断結果にし、先頭と末尾の手を候補にする"
  ]
}
*/
AIInspection make_inspection(const Game& game) {
    AIInspection inspection;
    const auto legal = game.legal_moves();
    if (legal.empty()) {
        // 手番側に合法手が無い時は pass の局面として扱う
        inspection.output.decision = decision_pass();
        return inspection;
    }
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

/*
{
  "責務": { "find_board_state": "Game Record の BoardState から game_id と ply が一致するものを探す" },
  "引数": { "record": "探す対象の Game Record", "ply": "探す手数" },
  "戻り値": { "BoardStateRecord": "見つかった BoardState。無ければ nullptr" }
}
*/
const BoardStateRecord* find_board_state(const GameRecord& record, std::size_t ply) {
    for (const auto& state : record.board_states) {
        if (state.game_id == record.game_id && state.ply == ply) return &state;
    }
    return nullptr;
}

/*
{
  "責務": { "test_model_record_ply_follows_game_record_across_pass": "pass を含む対局で ModelRecord の ply が Game::ply() と一致し、pass で1増え、違法手で増えず、Game Record の BoardState と game_id + ply で一致することを確かめる（#47）" },
  "処理": [
    "途中で pass が必要になる固定の手順で対局を進める",
    "各手番で ModelRecord を作り、ply・盤面・手番を Game Record の BoardState と照合する",
    "同じ game_id + ply で Confidence sample を作り、BoardState と結びつくことを確かめる",
    "同じ game_id + ply で Relabel 入力を作り、check_relabel_input が通ること、ply がずれた入力は拒否されることを確かめる"
  ]
}
*/
void test_model_record_ply_follows_game_record_across_pass() {
    // 4x4 の盤では 8 手で pass が必要になる（game_record_tests と同じ手順）
    Game game(4);
    GameRecordRecorder recorder(game, "01ARZ3NDEKTSV4RRFFQ69G5FAV");
    const std::string game_id = recorder.record().game_id;

    // 手番の AI 判断を模して ModelRecord を作り、Game Record の BoardState と照合する
    const auto check_join = [&]() {
        const ModelRecord record = make_model_record(game, "m1", game_id, make_inspection(game), make_identity());
        KADOKA_REQUIRE(record.ply == game.ply());

        const BoardStateRecord* state = find_board_state(recorder.record(), record.ply);
        KADOKA_REQUIRE(state != nullptr);
        KADOKA_REQUIRE(state->state.cells == record.board);
        KADOKA_REQUIRE(state->state.side_to_move == record.player);

        // Confidence sample を同じ game_id + ply で作り、同じ BoardState に結びつくことを確かめる
        ConfidenceSample sample;
        sample.game_id = game_id;
        sample.ply = record.ply;
        sample.board_size = game.board().size();
        KADOKA_REQUIRE(find_board_state(recorder.record(), sample.ply) == state);

        // Relabel 入力を同じ game_id + ply で作り、検査（check_relabel_input）を通ることを確かめる
        RelabelInput relabel;
        relabel.position.game_id = game_id;
        relabel.position.ply = record.ply;
        relabel.position.state = state->state;
        relabel.confidence = sample;
        check_relabel_input(relabel);

        // ply が1つでもずれた Relabel 入力は拒否されることを確かめる（join できないことの確認）
        RelabelInput shifted = relabel;
        shifted.position.ply = record.ply + 1;
        bool rejected = false;
        try {
            check_relabel_input(shifted);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        KADOKA_REQUIRE(rejected);
        return record;
    };

    // 違法手は ply を増やさない
    KADOKA_REQUIRE(!game.play({0, 0}));
    KADOKA_REQUIRE(check_join().ply == 0);

    const std::vector<Position> sequence{
        {0, 1}, {0, 0}, {1, 0}, {0, 2},
        {0, 3}, {2, 0}, {3, 0}, {2, 3},
    };
    for (const Position move : sequence) {
        KADOKA_REQUIRE(game.play(move));
        KADOKA_REQUIRE(check_join().ply == game.ply());
    }

    // pass の前後で ply は1増える
    KADOKA_REQUIRE(game.can_pass());
    const std::size_t before_pass = check_join().ply;
    KADOKA_REQUIRE(game.pass());
    KADOKA_REQUIRE(check_join().ply == before_pass + 1);

    // 残りを最後まで進め、pass を含めて全局面で一致することを確かめる
    while (game.status() == GameStatus::Playing) {
        if (game.can_pass()) {
            KADOKA_REQUIRE(game.pass());
        } else {
            const auto legal = game.legal_moves();
            KADOKA_REQUIRE(!legal.empty());
            KADOKA_REQUIRE(game.play(legal.front()));
        }
        KADOKA_REQUIRE(game.status() == GameStatus::Finished || check_join().ply == game.ply());
    }
    KADOKA_REQUIRE(game.ply() == recorder.record().board_states.back().ply);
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
        test_model_record_ply_follows_game_record_across_pass();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "model record tests: OK\n";
    return 0;
}
