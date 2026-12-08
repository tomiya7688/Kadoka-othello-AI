#include "kadoka_othello/model_data.hpp"

#include <cmath>
#include <iomanip>
#include <ostream>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello {
namespace {

/*
{
  "責務": { "escape_json": "文字列を JSON の文字列の中身として安全な形にする" },
  "引数": { "value": "エスケープする文字列" },
  "戻り値": { "string": "引用符を除いたエスケープ済みの文字列" }
}
*/
std::string escape_json(const std::string& value) {
    std::string result;
    result.reserve(value.size());
    for (const char ch : value) {
        switch (ch) {
            case '\\': result += "\\\\"; break;
            case '"': result += "\\\""; break;
            case '\n': result += "\\n"; break;
            case '\r': result += "\\r"; break;
            case '\t': result += "\\t"; break;
            default: result += ch; break;
        }
    }
    return result;
}

/*
{
  "責務": { "player_name": "手番を JSON 用の文字列にする" },
  "引数": { "player": "手番" },
  "戻り値": { "string": "black または white" }
}
*/
const char* player_name(Player player) {
    return player == Player::Black ? "black" : "white";
}

/*
{
  "責務": { "parse_player_name": "JSON の文字列から手番を復元する" },
  "引数": { "value": "black または white" },
  "戻り値": { "Player": "復元した手番" },
  "エラー": { "invalid_argument": "未知の文字列の時" }
}
*/
Player parse_player_name(const std::string& value) {
    if (value == "black") return Player::Black;
    if (value == "white") return Player::White;
    throw std::invalid_argument("unknown player: " + value);
}

/*
{
  "責務": { "write_position": "手を {row, col} の JSON オブジェクトとして書く" },
  "引数": { "output": "書き出し先", "position": "書く手" },
  "副作用": "output へ書く"
}
*/
void write_position(std::ostream& output, Position position) {
    output << "{\"row\":" << position.row << ",\"col\":" << position.col << '}';
}

/*
{
  "責務": { "write_score": "型付きスコアを JSON オブジェクトとして書く（#446）" },
  "処理": ["value・semantic・perspective・certainty・scale_id の順に書く"],
  "引数": { "output": "書き出し先", "score": "書くスコア" },
  "副作用": "output へ書く"
}
*/
void write_score(std::ostream& output, const ScoreValue& score) {
    output << "{\"value\":" << std::setprecision(17) << score.value
           << ",\"semantic\":\"" << to_string(score.semantic) << '"'
           << ",\"perspective\":\"" << to_string(score.perspective) << '"'
           << ",\"certainty\":\"" << to_string(score.certainty) << '"'
           << ",\"scale_id\":\"" << escape_json(score.scale_id) << "\"}";
}

/*
{
  "責務": { "write_fingerprint": "fingerprint を文字列にする。未知（空）は null にする" },
  "引数": { "output": "書き出し先", "fingerprint": "書く fingerprint。空は未知" },
  "副作用": "output へ書く"
}
*/
void write_fingerprint(std::ostream& output, const std::string& fingerprint) {
    if (fingerprint.empty()) {
        output << "null";
        return;
    }
    output << '"' << escape_json(fingerprint) << '"';
}

/*
{
  "責務": { "write_decision": "判断結果を種類ごとの JSON オブジェクトとして書く（#446）" },
  "処理": [
    "Move だけ手を書く。Pass・Timeout・Cancelled は手を書かない",
    "Error は code と message を書く"
  ],
  "引数": { "output": "書き出し先", "decision": "書く判断結果（validate_ai_decision を通過済みであること）" },
  "副作用": "output へ書く"
}
*/
void write_decision(std::ostream& output, const AIDecision& decision) {
    output << "{\"kind\":\"" << to_string(decision.kind) << '"';
    if (decision.kind == AIDecisionKind::Move && decision.move) {
        output << ",\"move\":";
        write_position(output, *decision.move);
    }
    if (decision.kind == AIDecisionKind::Error && decision.error) {
        output << ",\"error\":{\"code\":\"" << escape_json(decision.error->code)
               << "\",\"message\":\"" << escape_json(decision.error->message) << "\"}";
    }
    output << '}';
}

/*
{
  "責務": { "check_record_for_write": "書き出す前に ModelRecord の契約を検査する（#446）" },
  "処理": [
    "判断結果が種類ごとの不変条件を満たすことを確認する",
    "盤面の大きさが board_size と一致することを確認する",
    "候補の value・Q のスコアと policy の範囲を確認する",
    "空でない fingerprint は形式を確認する"
  ],
  "引数": { "record": "検査する ModelRecord" },
  "エラー": { "invalid_argument": "契約を満たさない時" }
}
*/
void check_record_for_write(const ModelRecord& record) {
    if (!validate_ai_decision(record.decision)) {
        throw std::invalid_argument("model record decision violates its kind invariant");
    }
    if (record.board.size() != record.board_size * record.board_size) {
        throw std::invalid_argument("model record board size does not match board_size");
    }
    for (const auto& candidate : record.candidates) {
        if (!validate_score(candidate.value)) {
            throw std::invalid_argument("model record candidate value is invalid");
        }
        if (!std::isfinite(candidate.policy) || candidate.policy < 0.0 || candidate.policy > 1.0) {
            throw std::invalid_argument("model record candidate policy must be a probability");
        }
        if (candidate.q && !validate_score(*candidate.q)) {
            throw std::invalid_argument("model record candidate Q is invalid");
        }
    }
    const std::string* fingerprints[] = {
        &record.identity.model_fingerprint,
        &record.identity.code_fingerprint,
        &record.identity.config_fingerprint,
        &record.identity.feature_fingerprint,
    };
    for (const std::string* fingerprint : fingerprints) {
        if (!fingerprint->empty() && !is_valid_fingerprint(*fingerprint)) {
            throw std::invalid_argument("model record fingerprint has an invalid format");
        }
    }
}

/*
{
  "責務": { "read_position": "JSON の {row, col} を手として読む" },
  "引数": { "json": "読む JSON 値" },
  "戻り値": { "Position": "読んだ手" },
  "エラー": { "invalid_argument": "形式が違う時" }
}
*/
Position read_position(const JsonValue& json) {
    if (json.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("position must be an object");
    }
    const JsonValue* row = json.find("row");
    const JsonValue* col = json.find("col");
    if (!row || !col || row->kind != JsonValue::Kind::Number || col->kind != JsonValue::Kind::Number) {
        throw std::invalid_argument("position needs numeric row and col");
    }
    return Position{
        static_cast<std::size_t>(row->number),
        static_cast<std::size_t>(col->number),
    };
}

/*
{
  "責務": { "read_required": "必須の項目を探す" },
  "引数": { "object": "探すオブジェクト", "key": "項目名" },
  "戻り値": { "JsonValue": "見つかった値" },
  "エラー": { "invalid_argument": "項目が無い時" }
}
*/
const JsonValue& read_required(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("model record section must be an object");
    }
    const JsonValue* value = object.find(key);
    if (!value) {
        throw std::invalid_argument("model record is missing field: " + std::string(key));
    }
    return *value;
}

/*
{
  "責務": { "read_count_value": "非負の整数の値を読む" },
  "引数": { "value": "読む JSON 値" },
  "戻り値": { "size_t": "読んだ整数" },
  "エラー": { "invalid_argument": "数値でない・負・整数でない時" }
}
*/
std::size_t read_count_value(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Number || value.number < 0.0 || std::floor(value.number) != value.number) {
        throw std::invalid_argument("expected a non-negative integer");
    }
    return static_cast<std::size_t>(value.number);
}

/*
{
  "責務": { "read_score_value": "JSON オブジェクトから型付きスコアを読む（#446）" },
  "処理": ["semantic・perspective・certainty の文字列を型に戻す", "読んだ後に validate_score で契約を確かめる"],
  "引数": { "json": "読む JSON 値" },
  "戻り値": { "ScoreValue": "読んだスコア" },
  "エラー": { "invalid_argument": "形式が違う・未知の名前・契約違反の時" }
}
*/
ScoreValue read_score_value(const JsonValue& json) {
    if (json.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("score must be an object");
    }
    const JsonValue& value = read_required(json, "value");
    const JsonValue& semantic = read_required(json, "semantic");
    const JsonValue& perspective = read_required(json, "perspective");
    const JsonValue& certainty = read_required(json, "certainty");
    const JsonValue& scale_id = read_required(json, "scale_id");
    if (value.kind != JsonValue::Kind::Number || semantic.kind != JsonValue::Kind::String ||
        perspective.kind != JsonValue::Kind::String || certainty.kind != JsonValue::Kind::String ||
        scale_id.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("score fields have the wrong JSON type");
    }
    const auto parsed_semantic = parse_score_semantic(semantic.string);
    const auto parsed_perspective = parse_score_perspective(perspective.string);
    const auto parsed_certainty = parse_score_certainty(certainty.string);
    if (!parsed_semantic || !parsed_perspective || !parsed_certainty) {
        throw std::invalid_argument("score has an unknown semantic, perspective, or certainty");
    }
    ScoreValue score;
    score.value = value.number;
    score.semantic = *parsed_semantic;
    score.perspective = *parsed_perspective;
    score.certainty = *parsed_certainty;
    score.scale_id = scale_id.string;
    if (!validate_score(score)) {
        throw std::invalid_argument("score violates its contract");
    }
    return score;
}

/*
{
  "責務": { "read_decision": "JSON から判断結果を種類ごとに読む（#446）" },
  "処理": [
    "kind の名前から種類を決める",
    "Move は手が必要、Pass は手を持たない、Error は code が必要",
    "読んだ後に validate_ai_decision で不変条件を確かめる"
  ],
  "引数": { "json": "decision の JSON 値" },
  "戻り値": { "AIDecision": "読んだ判断結果" },
  "エラー": { "invalid_argument": "種類が未知・形式が違う・不変条件に反する時" }
}
*/
AIDecision read_decision(const JsonValue& json) {
    if (json.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("decision must be an object");
    }
    const JsonValue& kind = read_required(json, "kind");
    if (kind.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("decision kind must be a string");
    }
    AIDecision decision;
    if (kind.string == "Move") {
        decision.kind = AIDecisionKind::Move;
        decision.move = read_position(read_required(json, "move"));
    } else if (kind.string == "Pass") {
        decision.kind = AIDecisionKind::Pass;
    } else if (kind.string == "Error") {
        decision.kind = AIDecisionKind::Error;
        const JsonValue& error = read_required(json, "error");
        const JsonValue& code = read_required(error, "code");
        const JsonValue& message = read_required(error, "message");
        if (code.kind != JsonValue::Kind::String || message.kind != JsonValue::Kind::String) {
            throw std::invalid_argument("decision error fields must be strings");
        }
        decision.error = AIError{code.string, message.string};
    } else if (kind.string == "Timeout") {
        decision.kind = AIDecisionKind::Timeout;
    } else if (kind.string == "Cancelled") {
        decision.kind = AIDecisionKind::Cancelled;
    } else {
        throw std::invalid_argument("unknown decision kind: " + kind.string);
    }
    if (!validate_ai_decision(decision)) {
        throw std::invalid_argument("decision violates its kind invariant");
    }
    return decision;
}

/*
{
  "責務": { "read_fingerprint": "identity の fingerprint を読む。null は未知（空）" },
  "引数": { "json": "読む JSON 値" },
  "戻り値": { "string": "読んだ fingerprint。未知は空" },
  "エラー": { "invalid_argument": "文字列でも null でもない・形式が違う時" }
}
*/
std::string read_fingerprint(const JsonValue& json) {
    if (json.kind == JsonValue::Kind::Null) return {};
    if (json.kind != JsonValue::Kind::String || !is_valid_fingerprint(json.string)) {
        throw std::invalid_argument("fingerprint has an invalid format");
    }
    return json.string;
}

/*
{
  "責務": { "parse_model_record_v2": "kadoka.model_record.v2 の1行を読む（#446）" },
  "引数": { "json": "読んだ JSON オブジェクト" },
  "戻り値": { "ModelRecord": "v2 の記録" },
  "エラー": { "invalid_argument": "契約を満たさない時" }
}
*/
ModelRecord parse_model_record_v2(const JsonValue& json) {
    ModelRecord record;
    record.format_version = std::string(kModelRecordV2);
    record.model_id = read_required(json, "model_id").string;
    record.game_id = read_required(json, "game_id").string;
    record.ply = read_count_value(read_required(json, "ply"));
    record.board_size = read_count_value(read_required(json, "board_size"));
    record.player = parse_player_name(read_required(json, "player").string);

    const JsonValue& ruleset = read_required(json, "ruleset");
    record.ruleset.variant = parse_game_variant(read_required(ruleset, "game_variant").string);
    record.ruleset.rules_version = static_cast<std::uint32_t>(read_count_value(read_required(ruleset, "rules_version")));

    for (const JsonValue& cell : read_required(json, "board").array) {
        const std::size_t value = read_count_value(cell);
        if (value > 2) throw std::invalid_argument("board cell must be 0, 1, or 2");
        record.board.push_back(static_cast<Cell>(value));
    }
    if (record.board.size() != record.board_size * record.board_size) {
        throw std::invalid_argument("model record board size does not match board_size");
    }

    for (const JsonValue& move : read_required(json, "legal_moves").array) {
        record.legal_moves.push_back(read_position(move));
    }

    record.decision = read_decision(read_required(json, "decision"));

    for (const JsonValue& item : read_required(json, "candidates").array) {
        CandidateEvaluation candidate;
        candidate.move = read_position(read_required(item, "move"));
        candidate.value = read_score_value(read_required(item, "value"));
        const JsonValue& policy = read_required(item, "policy");
        if (policy.kind != JsonValue::Kind::Number) {
            throw std::invalid_argument("candidate policy must be a number");
        }
        candidate.policy = policy.number;
        const JsonValue& q = read_required(item, "q");
        if (q.kind != JsonValue::Kind::Null) {
            candidate.q = read_score_value(q);
        }
        record.candidates.push_back(std::move(candidate));
    }

    const JsonValue& identity = read_required(json, "identity");
    record.identity.model_fingerprint = read_fingerprint(read_required(identity, "model_fingerprint"));
    record.identity.code_fingerprint = read_fingerprint(read_required(identity, "code_fingerprint"));
    record.identity.config_fingerprint = read_fingerprint(read_required(identity, "config_fingerprint"));
    record.identity.feature_fingerprint = read_fingerprint(read_required(identity, "feature_fingerprint"));
    record.identity.input_contract = read_required(identity, "input_contract").string;
    record.identity.move_encoding = read_required(identity, "move_encoding").string;

    record.diagnostics_schema_version =
        static_cast<std::uint32_t>(read_count_value(read_required(json, "diagnostics_schema_version")));
    for (const auto& [key, value] : read_required(json, "diagnostics").object) {
        if (value.kind != JsonValue::Kind::String) {
            throw std::invalid_argument("diagnostic value must be a string");
        }
        record.diagnostics.push_back(AIDiagnostic{key, value.string});
    }
    return record;
}

/*
{
  "責務": { "parse_model_record_v1": "kadoka.model_record.v1 の1行を読み、v2 の形へ移行する（#446）" },
  "処理": [
    "規則は標準・版 1、同一性は空、診断の版は 1 とする",
    "selected_move が合法手に含まれれば Move、含まれなければ Pass とする（v1 は Pass を 0,0 として書いていた）",
    "候補の value と Q は Heuristic・SideToMove・Estimated・unspecified scale のスコアにする"
  ],
  "引数": { "json": "読んだ v1 の JSON オブジェクト" },
  "戻り値": { "ModelRecord": "v2 へ移行した記録" },
  "エラー": { "invalid_argument": "形式が違う時" }
}
*/
ModelRecord parse_model_record_v1(const JsonValue& json) {
    ModelRecord record;
    record.format_version = std::string(kModelRecordV2);
    record.model_id = read_required(json, "model_id").string;
    record.game_id = read_required(json, "game_id").string;
    record.ply = read_count_value(read_required(json, "ply"));
    record.board_size = read_count_value(read_required(json, "board_size"));
    record.player = parse_player_name(read_required(json, "player").string);
    record.ruleset = RulesetIdentity{};

    for (const JsonValue& cell : read_required(json, "board").array) {
        const std::size_t value = read_count_value(cell);
        if (value > 2) throw std::invalid_argument("board cell must be 0, 1, or 2");
        record.board.push_back(static_cast<Cell>(value));
    }
    if (record.board.size() != record.board_size * record.board_size) {
        throw std::invalid_argument("model record board size does not match board_size");
    }

    for (const JsonValue& move : read_required(json, "legal_moves").array) {
        record.legal_moves.push_back(read_position(move));
    }

    // v1 は Pass を区別せず 0,0 の手として書いた。合法手に無い手は Pass とみなし、手を捏造しない
    const Position selected = read_position(read_required(json, "selected_move"));
    bool selected_is_legal = false;
    for (const Position& move : record.legal_moves) {
        if (move == selected) selected_is_legal = true;
    }
    record.decision = selected_is_legal ? decision_from_move(selected) : decision_pass();

    for (const JsonValue& item : read_required(json, "candidates").array) {
        CandidateEvaluation candidate;
        candidate.move = read_position(read_required(item, "move"));
        const JsonValue& value = read_required(item, "value");
        const JsonValue& policy = read_required(item, "policy");
        if (value.kind != JsonValue::Kind::Number || policy.kind != JsonValue::Kind::Number) {
            throw std::invalid_argument("v1 candidate value and policy must be numbers");
        }
        candidate.value = ScoreValue{
            value.number,
            ScoreSemantic::Heuristic,
            ScorePerspective::SideToMove,
            ScoreCertainty::Estimated,
            std::string(kAICandidateUnspecifiedScaleId),
        };
        candidate.policy = policy.number;
        const JsonValue& q = read_required(item, "q");
        if (q.kind == JsonValue::Kind::Number) {
            candidate.q = ScoreValue{
                q.number,
                ScoreSemantic::Q,
                ScorePerspective::SideToMove,
                ScoreCertainty::Estimated,
                std::string(kAICandidateUnspecifiedScaleId),
            };
        }
        record.candidates.push_back(std::move(candidate));
    }

    record.diagnostics_schema_version = 1;
    for (const auto& [key, value] : read_required(json, "diagnostics").object) {
        if (value.kind != JsonValue::Kind::String) {
            throw std::invalid_argument("diagnostic value must be a string");
        }
        record.diagnostics.push_back(AIDiagnostic{key, value.string});
    }
    return record;
}

}  // namespace

std::string KadokaJsonlCodec::id() const {
    return "kadoka.jsonl.v2";
}

void KadokaJsonlCodec::write(std::ostream& output, const ModelRecord& record) const {
    check_record_for_write(record);

    output << '{';
    output << "\"format_version\":\"" << escape_json(std::string(kModelRecordV2)) << "\",";
    output << "\"model_id\":\"" << escape_json(record.model_id) << "\",";
    output << "\"game_id\":\"" << escape_json(record.game_id) << "\",";
    output << "\"ply\":" << record.ply << ',';
    output << "\"board_size\":" << record.board_size << ',';
    output << "\"player\":\"" << player_name(record.player) << "\",";

    output << "\"board\":[";
    for (std::size_t i = 0; i < record.board.size(); ++i) {
        if (i != 0) output << ',';
        output << static_cast<int>(record.board[i]);
    }
    output << "],";

    output << "\"ruleset\":{\"game_variant\":\"" << game_variant_name(record.ruleset.variant)
           << "\",\"rules_version\":" << record.ruleset.rules_version << "},";

    output << "\"legal_moves\":[";
    for (std::size_t i = 0; i < record.legal_moves.size(); ++i) {
        if (i != 0) output << ',';
        write_position(output, record.legal_moves[i]);
    }
    output << "],";

    // Pass や Error では selected_move を書かず、判断結果の種類だけで表す
    output << "\"decision\":";
    write_decision(output, record.decision);
    output << ',';

    output << "\"candidates\":[";
    for (std::size_t i = 0; i < record.candidates.size(); ++i) {
        if (i != 0) output << ',';
        const CandidateEvaluation& candidate = record.candidates[i];
        output << '{' << "\"move\":";
        write_position(output, candidate.move);
        output << ",\"value\":";
        write_score(output, candidate.value);
        output << ",\"policy\":" << std::setprecision(17) << candidate.policy;
        output << ",\"q\":";
        if (candidate.q) {
            write_score(output, *candidate.q);
        } else {
            output << "null";
        }
        output << '}';
    }
    output << "],";

    output << "\"identity\":{";
    output << "\"model_fingerprint\":";
    write_fingerprint(output, record.identity.model_fingerprint);
    output << ",\"code_fingerprint\":";
    write_fingerprint(output, record.identity.code_fingerprint);
    output << ",\"config_fingerprint\":";
    write_fingerprint(output, record.identity.config_fingerprint);
    output << ",\"feature_fingerprint\":";
    write_fingerprint(output, record.identity.feature_fingerprint);
    output << ",\"input_contract\":\"" << escape_json(record.identity.input_contract) << "\"";
    output << ",\"move_encoding\":\"" << escape_json(record.identity.move_encoding) << "\"";
    output << "},";

    output << "\"diagnostics_schema_version\":" << record.diagnostics_schema_version << ',';
    output << "\"diagnostics\":{";
    for (std::size_t i = 0; i < record.diagnostics.size(); ++i) {
        if (i != 0) output << ',';
        output << '"' << escape_json(record.diagnostics[i].key) << "\":\""
               << escape_json(record.diagnostics[i].value) << '"';
    }
    output << "}}\n";
}

ModelRecord make_model_record(
    const Game& game,
    const std::string& model_id,
    const std::string& game_id,
    const AIInspection& inspection,
    const ModelRecordIdentity& identity) {
    ModelRecord record;
    record.model_id = model_id;
    record.game_id = game_id;
    record.ply = game.history().size();
    record.board_size = game.board().size();
    record.player = game.current_player();
    record.ruleset = game.ruleset();
    record.legal_moves = game.legal_moves();
    record.decision = inspection.output.decision;
    record.identity = identity;
    record.diagnostics_schema_version = inspection.schema_version;
    record.diagnostics = inspection.diagnostics;
    for (const auto& candidate : inspection.candidates) {
        record.candidates.push_back({
            candidate.move,
            candidate_value_score(candidate),
            candidate.policy,
            candidate_q_score(candidate),
        });
    }

    record.board.reserve(record.board_size * record.board_size);
    for (std::size_t row = 0; row < record.board_size; ++row) {
        for (std::size_t col = 0; col < record.board_size; ++col) {
            record.board.push_back(game.board().at({row, col}));
        }
    }

    return record;
}

ModelRecord parse_model_record(std::string_view line) {
    const JsonValue json = parse_json_strict(line);
    if (json.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("model record must be a JSON object");
    }
    const JsonValue& format = read_required(json, "format_version");
    if (format.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("model record format_version must be a string");
    }
    if (format.string == kModelRecordV2) return parse_model_record_v2(json);
    if (format.string == kModelRecordV1) return parse_model_record_v1(json);
    throw std::invalid_argument("unsupported model record format: " + format.string);
}

std::optional<ArtifactRef> model_artifact_ref(const ModelRecordIdentity& identity) {
    // 未知のモデルは参照にしない（空の fingerprint を黙って渡さない）
    if (identity.model_fingerprint.empty()) return std::nullopt;
    if (!is_valid_fingerprint(identity.model_fingerprint)) {
        throw std::invalid_argument("model fingerprint has an invalid form");
    }
    return ArtifactRef{ArtifactType::Model, identity.model_fingerprint, std::nullopt};
}

}  // namespace kadoka::othello
