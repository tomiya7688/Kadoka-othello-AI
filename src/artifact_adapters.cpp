#include "kadoka_othello/artifact_adapters.hpp"

#include <algorithm>
#include <set>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string_view>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/board.hpp"

namespace kadoka::othello {
namespace {

// 数を、丸め誤差なく同じ文字列になる形（17桁）で書く
std::string number_text(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.17g", value);
    return buffer;
}

std::string optional_number_text(const std::optional<double>& value) {
    return value ? number_text(*value) : std::string("none");
}

// キーと値を長さ付きで書く。区切りの位置によって曖昧にならない
std::string field(std::string_view key, const std::string& value) {
    return std::to_string(key.size()) + ":" + std::string(key) + "=" +
           std::to_string(value.size()) + ":" + value + "\n";
}

// 並びを個数付きで書く
std::string list_fields(std::string_view key, const std::vector<std::string>& items) {
    std::string text = field(std::string(key) + ".count", std::to_string(items.size()));
    for (std::size_t index = 0; index < items.size(); ++index) {
        text += field(std::string(key) + "." + std::to_string(index), items[index]);
    }
    return text;
}

std::vector<std::string> sorted_copy(std::vector<std::string> items) {
    std::sort(items.begin(), items.end());
    return items;
}

std::string model_ref_text(const std::optional<DatasetModelRef>& model) {
    if (!model) return "none";
    return model->model_id + "@" + model->model_version;
}

void require_fingerprint(const std::string& value, const char* what) {
    if (!is_valid_fingerprint(value)) {
        throw std::invalid_argument(std::string(what) + " has an invalid form");
    }
}

}  // namespace

std::string ruleset_identity_text(const RulesetIdentity& rules) {
    return std::string(game_variant_name(rules.variant)) + ".v" + std::to_string(rules.rules_version);
}

std::string dataset_provenance_fingerprint(const DatasetProvenance& provenance) {
    std::string text;
    text += field("source_type", provenance.source_type);
    text += field("board_size", std::to_string(provenance.board_size));
    text += field("generator_model", model_ref_text(provenance.generator_model));
    text += field("opponent_model", model_ref_text(provenance.opponent_model));
    text += field("parent_dataset", provenance.parent_dataset.value_or("none"));
    text += field("search_config", provenance.search_config);
    // 再ラベルの履歴は適用した順序に意味があるので、並べ替えない
    text += list_fields("relabel_history", provenance.relabel_history);
    // 対局 ID は集合として扱い、並びに依らないようにする
    text += list_fields("game_ids", sorted_copy(provenance.game_ids));
    return fingerprint_bytes("kadoka.dataset_provenance.config.v1\n" + text);
}

ArtifactEnvelope make_dataset_envelope(
    const DatasetProvenance& provenance,
    const std::string& code_fingerprint,
    const RulesetIdentity& rules,
    const std::vector<ArtifactRef>& parents) {
    require_fingerprint(code_fingerprint, "code_fingerprint");
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.dataset_provenance";
    envelope.schema_version = 1;
    envelope.type = ArtifactType::Dataset;
    envelope.parents = parents;
    envelope.code_fingerprint = code_fingerprint;
    envelope.config_fingerprint = dataset_provenance_fingerprint(provenance);
    envelope.rules_identity = ruleset_identity_text(rules);
    envelope.board_size = provenance.board_size;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

std::string promotion_decision_fingerprint(const PromotionDecision& decision) {
    std::string text;
    text += field("decision_id", decision.decision_id);
    text += field("promoted", decision.promoted ? "true" : "false");
    text += list_fields("reasons", decision.reasons);
    text += field("profile_id", decision.evaluation.profile_id);
    text += field("candidate_generation_id", decision.evaluation.candidate_generation_id);
    text += field("champion_generation_id", decision.evaluation.champion_generation_id);
    text += list_fields("game_ids", sorted_copy(decision.evaluation.game_ids));

    // 盤面ごとの指標は、評価の順に書く。数は省略せず、欠けた値は none と書く
    const auto& boards = decision.evaluation.board_metrics;
    text += field("board_metrics.count", std::to_string(boards.size()));
    for (std::size_t index = 0; index < boards.size(); ++index) {
        const PromotionBoardMetrics& m = boards[index];
        const std::string prefix = "board_metrics." + std::to_string(index) + ".";
        text += field(prefix + "board_size", std::to_string(m.board_size));
        text += field(prefix + "games", std::to_string(m.games));
        text += field(prefix + "score_rate", number_text(m.score_rate));
        text += field(prefix + "confidence_lower_bound", number_text(m.confidence_lower_bound));
        text += field(prefix + "confidence_upper_bound", number_text(m.confidence_upper_bound));
        text += field(prefix + "candidate_black_games", std::to_string(m.candidate_black_games));
        text += field(prefix + "candidate_black_score_rate", number_text(m.candidate_black_score_rate));
        text += field(prefix + "candidate_white_games", std::to_string(m.candidate_white_games));
        text += field(prefix + "candidate_white_score_rate", number_text(m.candidate_white_score_rate));
        text += field(prefix + "average_disc_difference", number_text(m.average_disc_difference));
        text += field(prefix + "min_disc_difference", std::to_string(m.min_disc_difference));
        text += field(prefix + "max_disc_difference", std::to_string(m.max_disc_difference));
        text += field(prefix + "average_think_us", number_text(m.average_think_us));
        text += field(prefix + "nodes_per_second", optional_number_text(m.nodes_per_second));
        text += field(prefix + "simulations_per_second", optional_number_text(m.simulations_per_second));
        text += field(prefix + "candidate_rating", number_text(m.candidate_rating));
        text += field(prefix + "champion_rating", number_text(m.champion_rating));
        text += field(prefix + "rating_delta", number_text(m.rating_delta));
    }

    const PromotionSupplementalMetrics& s = decision.evaluation.supplemental;
    text += field("supplemental.opening_out_score", optional_number_text(s.opening_out_score));
    text += field("supplemental.difficult_midgame_score", optional_number_text(s.difficult_midgame_score));
    text += field("supplemental.exact_endgame_accuracy", optional_number_text(s.exact_endgame_accuracy));
    text += field("supplemental.major_blunder_rate", optional_number_text(s.major_blunder_rate));
    return fingerprint_bytes("kadoka.promotion_decision.config.v1\n" + text);
}

ArtifactEnvelope make_promotion_decision_envelope(
    const PromotionDecision& decision,
    const std::string& code_fingerprint,
    const RulesetIdentity& rules,
    const std::vector<ArtifactRef>& parents) {
    require_fingerprint(code_fingerprint, "code_fingerprint");
    for (const ArtifactRef& parent : parents) {
        if (parent.type != ArtifactType::Model) {
            throw std::invalid_argument("promotion decision parents must be models");
        }
    }
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.promotion_decision";
    envelope.schema_version = 1;
    envelope.type = ArtifactType::PromotionDecision;
    envelope.parents = parents;
    envelope.code_fingerprint = code_fingerprint;
    envelope.config_fingerprint = promotion_decision_fingerprint(decision);
    envelope.rules_identity = ruleset_identity_text(rules);
    // 判定は盤面ごとの指標を複数持つので、盤面の一辺は空にする
    envelope.board_size = std::nullopt;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

namespace {

/*
{
  "責務": { "position_text": "手を行と列の組の文字列にする（#446）" },
  "引数": { "position": "書く手" },
  "戻り値": { "string": "例: 0,1" }
}
*/
std::string position_text(Position position) {
    return std::to_string(position.row) + "," + std::to_string(position.col);
}

/*
{
  "責務": { "score_text": "スコアの値・意味・視点・確からしさ・尺度を1つの文字列にする（#446）" },
  "処理": [
    "尺度（scale_id）が空なら拒否する。意味の無い数値を黙って比べないため",
    "値が有限でなければ拒否する"
  ],
  "引数": { "score": "書く型付きのスコア" },
  "戻り値": { "string": "値|意味|視点|確からしさ|尺度" },
  "エラー": { "invalid_argument": "尺度が空、または値が有限でない時" }
}
*/
std::string score_text(const ScoreValue& score) {
    if (score.scale_id.empty()) {
        throw std::invalid_argument("score scale_id must not be empty");
    }
    if (!std::isfinite(score.value)) {
        throw std::invalid_argument("score value must be finite");
    }
    return number_text(score.value) + "|" + std::string(to_string(score.semantic)) + "|" +
           std::string(to_string(score.perspective)) + "|" +
           std::string(to_string(score.certainty)) + "|" + score.scale_id;
}

/*
{
  "責務": { "board_text": "盤面をセルごとに1文字（0 空・1 黒・2 白）で書く（#446）" },
  "引数": { "board": "盤面のセル（行優先）" },
  "戻り値": { "string": "盤面と同じ長さの数字の列" }
}
*/
std::string board_text(const std::vector<Cell>& board) {
    std::string text;
    text.reserve(board.size());
    for (const Cell cell : board) {
        text.push_back(static_cast<char>('0' + static_cast<int>(cell)));
    }
    return text;
}

/*
{
  "責務": { "candidate_text": "候補1件の意味のある内容を1つの文字列にする（#446）" },
  "処理": ["手・型付きの value・方策・Q を書く", "Q が無ければ none と書く"],
  "引数": { "candidate": "書く候補" },
  "戻り値": { "string": "候補1件の canonical な文字列" }
}
*/
std::string candidate_text(const CandidateEvaluation& candidate) {
    std::string text = position_text(candidate.move) + "|" + score_text(candidate.value) + "|" +
                       number_text(candidate.policy) + "|";
    text += candidate.q ? score_text(*candidate.q) : std::string("none");
    return text;
}

/*
{
  "責務": { "decision_text": "判断結果の種類と、Move なら手（Pass・Error は手を捏造しない）を書く（#446）" },
  "処理": [
    "Move の時は手が必須。手が無ければ拒否する",
    "Move 以外は手を書かず、エラーの種類（無ければ none）だけを書く"
  ],
  "引数": { "decision": "書く判断結果" },
  "戻り値": { "string": "種類|手またはエラーの種類" },
  "エラー": { "invalid_argument": "Move なのに手が無い時" }
}
*/
std::string decision_text(const AIDecision& decision) {
    std::string text(to_string(decision.kind));
    text += "|";
    if (decision.kind == AIDecisionKind::Move) {
        if (!decision.move) {
            throw std::invalid_argument("move decision requires a move");
        }
        text += position_text(*decision.move);
    } else {
        // Pass などは手を持たない。エラーの種類は同一性に含め、表示用の文言は含めない
        text += decision.error ? decision.error->code : std::string("none");
    }
    return text;
}

}  // namespace

std::string model_record_fingerprint(const ModelRecord& record) {
    if (record.format_version != kModelRecordV2) {
        throw std::invalid_argument("model record fingerprint requires the v2 format");
    }
    if (!validate_ai_decision(record.decision)) {
        throw std::invalid_argument("model record decision violates its contract");
    }
    if (record.board.size() != record.board_size * record.board_size) {
        throw std::invalid_argument("model record board size does not match the board");
    }
    const ModelRecordIdentity& identity = record.identity;
    if (!identity.model_fingerprint.empty()) {
        require_fingerprint(identity.model_fingerprint, "model_fingerprint");
    }
    if (!identity.feature_fingerprint.empty()) {
        require_fingerprint(identity.feature_fingerprint, "feature_fingerprint");
    }

    std::string text;
    text += field("model_id", record.model_id);
    text += field("game_id", record.game_id);
    text += field("ply", std::to_string(record.ply));
    text += field("board_size", std::to_string(record.board_size));
    text += field("player", std::to_string(static_cast<int>(record.player)));
    text += field("board", board_text(record.board));
    text += field("ruleset", ruleset_identity_text(record.ruleset));
    // 合法手は盤面から決まる派生情報だが、並びに依らないように並べ替えて書く
    std::vector<std::string> legal;
    for (const Position& move : record.legal_moves) legal.push_back(position_text(move));
    text += list_fields("legal_moves", sorted_copy(std::move(legal)));
    text += field("decision", decision_text(record.decision));
    // 候補は手の位置とスコアの組として、並べ替えてから書く（書き出し順に依らないため）
    std::vector<std::string> candidates;
    for (const CandidateEvaluation& candidate : record.candidates) {
        candidates.push_back(candidate_text(candidate));
    }
    text += list_fields("candidates", sorted_copy(std::move(candidates)));
    text += field("identity.model_fingerprint", identity.model_fingerprint);
    text += field("identity.feature_fingerprint", identity.feature_fingerprint);
    text += field("identity.input_contract", identity.input_contract);
    text += field("identity.move_encoding", identity.move_encoding);
    return fingerprint_bytes("kadoka.model_record.content.v1\n" + text);
}

ArtifactEnvelope make_model_record_envelope(
    const ModelRecord& record,
    const std::vector<ArtifactRef>& parents) {
    // 内容の検査を兼ねて、記録の fingerprint を先に計算する
    const std::string content = model_record_fingerprint(record);
    if (!record.identity.code_fingerprint.empty()) {
        require_fingerprint(record.identity.code_fingerprint, "code_fingerprint");
    }

    // モデルが既知の時だけ、モデルの参照を先頭の親にする。未知のモデルを既知として扱わない
    std::vector<ArtifactRef> all_parents;
    if (const std::optional<ArtifactRef> model = model_artifact_ref(record.identity)) {
        all_parents.push_back(*model);
    }
    all_parents.insert(all_parents.end(), parents.begin(), parents.end());

    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.model_record";
    envelope.schema_version = 1;
    envelope.type = ArtifactType::Dataset;
    envelope.parents = std::move(all_parents);
    envelope.code_fingerprint = record.identity.code_fingerprint;
    envelope.config_fingerprint = content;
    envelope.rules_identity = ruleset_identity_text(record.ruleset);
    envelope.board_size = record.board_size;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

/*
{
  "責務": { "model_artifact_ref": "ModelRecordIdentity のモデル fingerprint を、共有の ArtifactRef（種類は Model）へ変換する（#457）" },
  "処理": [
    "model_fingerprint が空（未知）なら参照を作らない",
    "値があれば fingerprint の形式を確かめ、Model の参照にする（locator は空）"
  ],
  "引数": { "identity": "モデル記録の同一性" },
  "戻り値": { "optional<ArtifactRef>": "未知なら空、既知なら Model の参照" },
  "エラー": { "invalid_argument": "model_fingerprint の形式が正しくない時" }
}
*/
std::optional<ArtifactRef> model_artifact_ref(const ModelRecordIdentity& identity) {
    // 未知のモデルは参照にしない（空の fingerprint を黙って渡さない）
    if (identity.model_fingerprint.empty()) return std::nullopt;
    if (!is_valid_fingerprint(identity.model_fingerprint)) {
        throw std::invalid_argument("model fingerprint has an invalid form");
    }
    return ArtifactRef{ArtifactType::Model, identity.model_fingerprint, std::nullopt};
}

void check_records_share_ruleset(const std::vector<ModelRecord>& records) {
    if (records.empty()) return;
    const std::string expected = ruleset_identity_text(records.front().ruleset);
    for (const ModelRecord& record : records) {
        if (ruleset_identity_text(record.ruleset) != expected) {
            throw std::invalid_argument(
                "model records in one dataset must share a ruleset: " + expected + " and " +
                ruleset_identity_text(record.ruleset));
        }
    }
}

ArtifactEnvelope make_opening_book_envelope(
    const opening::OpeningBook& book,
    const std::string& code_fingerprint,
    const std::vector<ArtifactRef>& parents) {
    require_fingerprint(code_fingerprint, "code_fingerprint");
    require_fingerprint(book.fingerprint(), "opening book fingerprint");
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.opening_book";
    envelope.schema_version = 1;
    envelope.type = ArtifactType::Book;
    envelope.parents = parents;
    envelope.code_fingerprint = code_fingerprint;
    envelope.config_fingerprint = book.fingerprint();
    envelope.rules_identity = ruleset_identity_text(book.rules());
    envelope.board_size = book.board_size();
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

std::string training_run_fingerprint(const simple_learning::ArtifactMetadata& metadata) {
    if (metadata.model_id.empty()) {
        throw std::invalid_argument("training run requires a model_id");
    }
    std::string text;
    text += field("model_id", metadata.model_id);
    text += field("init_seed", std::to_string(metadata.init_seed));
    text += field("training_seed", std::to_string(metadata.training_seed));
    text += field("training_examples", std::to_string(metadata.training_examples));
    text += field("training_updates", std::to_string(metadata.training_updates));
    text += field("trainer_version", metadata.trainer_version);
    text += field("run_id", metadata.run_id);
    text += field("run_fingerprint", metadata.run_fingerprint);
    return fingerprint_bytes("kadoka.training_run.config.v1\n" + text);
}

ArtifactEnvelope make_training_run_envelope(
    const simple_learning::ArtifactMetadata& metadata,
    const std::string& code_fingerprint,
    const std::vector<ArtifactRef>& parents) {
    require_fingerprint(code_fingerprint, "code_fingerprint");
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.simple_learning.training_run";
    envelope.schema_version = 1;
    envelope.type = ArtifactType::TrainingRun;
    envelope.parents = parents;
    envelope.code_fingerprint = code_fingerprint;
    envelope.config_fingerprint = training_run_fingerprint(metadata);
    envelope.rules_identity = ruleset_identity_text(RulesetIdentity{GameVariant::Standard, 1});
    envelope.board_size = simple_learning::kBoardSize10;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

void check_record_input_contract(const ModelRecord& record, const InputContract& runtime) {
    validate_input_contract(runtime);
    if (record.identity.input_contract != runtime.name) {
        throw std::invalid_argument("model record input contract differs: " + record.identity.input_contract +
                                    " and " + runtime.name);
    }
    if (record.identity.move_encoding != runtime.move_encoding) {
        throw std::invalid_argument("model record move encoding differs: " + record.identity.move_encoding +
                                    " and " + runtime.move_encoding);
    }
    if (record.board_size != runtime.board_size) {
        throw std::invalid_argument("model record board size differs from the runtime input contract");
    }
}

RecordTrainingExample record_to_training_example(
    const ModelRecord& record,
    const RulesetIdentity& expected_ruleset) {
    if (record.ruleset.variant != expected_ruleset.variant ||
        record.ruleset.rules_version != expected_ruleset.rules_version) {
        throw std::invalid_argument("model record ruleset does not match the training ruleset");
    }
    if (record.board_size != simple_learning::kBoardSize10) {
        throw std::invalid_argument("training examples support only 10x10 boards");
    }
    if (record.board.size() != record.board_size * record.board_size) {
        throw std::invalid_argument("model record board size does not match the board");
    }
    if (!validate_ai_decision(record.decision)) {
        throw std::invalid_argument("model record decision violates its contract");
    }

    Board board(record.board_size);
    for (std::size_t row = 0; row < record.board_size; ++row) {
        for (std::size_t col = 0; col < record.board_size; ++col) {
            board.set(Position{row, col}, record.board[row * record.board_size + col]);
        }
    }

    RecordTrainingExample example;
    example.ruleset = record.ruleset;
    example.encoded = simple_learning::encode_position(board, record.player);
    switch (record.decision.kind) {
        case AIDecisionKind::Move: {
            const Position move = *record.decision.move;
            const std::size_t index = move.row * simple_learning::kBoardSize10 + move.col;
            if (index >= simple_learning::kPassIndex || !example.encoded.legal[index]) {
                throw std::invalid_argument("model record move is not legal for the position");
            }
            example.selected_index = index;
            break;
        }
        case AIDecisionKind::Pass:
            example.selected_index = simple_learning::kPassIndex;
            example.is_pass = true;
            break;
        default:
            throw std::invalid_argument("model record decision cannot be a training target");
    }
    return example;
}

void check_promotion_target(
    const ArtifactEnvelope& decision,
    const std::string& candidate_fingerprint,
    const std::string& promoted_fingerprint) {
    if (decision.type != ArtifactType::PromotionDecision) {
        throw std::invalid_argument("promotion target must be checked against a promotion decision");
    }
    const bool evaluated = std::any_of(decision.parents.begin(), decision.parents.end(), [&](const ArtifactRef& parent) {
        return parent.type == ArtifactType::Model && parent.fingerprint == candidate_fingerprint;
    });
    if (!evaluated) {
        throw std::invalid_argument("the candidate was not evaluated by this promotion decision");
    }
    // 評価した候補と同じ fingerprint だけを昇格させる（チャンピオンや別の版は拒否する）
    if (promoted_fingerprint != candidate_fingerprint) {
        throw std::invalid_argument("promotion must publish exactly the evaluated candidate fingerprint");
    }
}

std::string execution_environment_fingerprint(const ExecutionEnvironment& env) {
    if (env.os.empty() || env.arch.empty() || env.compiler.empty() || env.build_type.empty()) {
        throw std::invalid_argument("execution environment requires os, arch, compiler and build_type");
    }
    if (env.logical_cpus == 0) {
        throw std::invalid_argument("execution environment requires at least one logical cpu");
    }
    std::string text;
    text += field("os", env.os);
    text += field("arch", env.arch);
    text += field("compiler", env.compiler);
    text += field("build_type", env.build_type);
    text += field("cpu_model", env.cpu_model);
    text += field("logical_cpus", std::to_string(env.logical_cpus));
    return fingerprint_bytes("kadoka.execution_environment.v1\n" + text);
}

std::vector<std::string> environment_mismatches(
    const ExecutionEnvironment& expected,
    const ExecutionEnvironment& actual) {
    std::vector<std::string> names;
    if (expected.os != actual.os) names.push_back("os");
    if (expected.arch != actual.arch) names.push_back("arch");
    if (expected.compiler != actual.compiler) names.push_back("compiler");
    if (expected.build_type != actual.build_type) names.push_back("build_type");
    if (expected.cpu_model != actual.cpu_model) names.push_back("cpu_model");
    if (expected.logical_cpus != actual.logical_cpus) names.push_back("logical_cpus");
    return names;
}

void require_environment_match(const ExecutionEnvironment& expected, const ExecutionEnvironment& actual) {
    const std::vector<std::string> names = environment_mismatches(expected, actual);
    if (names.empty()) return;
    std::string list;
    for (const std::string& name : names) {
        if (!list.empty()) list += ", ";
        list += name;
    }
    throw std::invalid_argument("execution environment differs in: " + list);
}

std::vector<std::string> environment_warnings(
    const ExecutionEnvironment& expected,
    const ExecutionEnvironment& actual) {
    std::vector<std::string> warnings;
    if (expected.cpu_model != actual.cpu_model) {
        warnings.push_back("warning: hardware differs in cpu_model: " + expected.cpu_model + " and " + actual.cpu_model);
    }
    if (expected.logical_cpus != actual.logical_cpus) {
        warnings.push_back("warning: hardware differs in logical_cpus: " + std::to_string(expected.logical_cpus) +
                           " and " + std::to_string(actual.logical_cpus));
    }
    return warnings;
}

std::vector<std::string> check_fast_profile_promotion(
    const ExecutionEnvironment& expected,
    const ExecutionEnvironment& actual,
    bool fast_profile) {
    if (fast_profile) {
        // fast profile の昇格は、ハードウェアも含めて一致が必要。違えば拒否する
        require_environment_match(expected, actual);
        return {};
    }
    return environment_warnings(expected, actual);
}

std::string execution_environment_json(const ExecutionEnvironment& env) {
    const std::string fingerprint = execution_environment_fingerprint(env);  // 検査を兼ねる
    return "{\"format\":\"kadoka.execution_environment.v1\",\"os\":" + json_quote(env.os) +
           ",\"arch\":" + json_quote(env.arch) + ",\"compiler\":" + json_quote(env.compiler) +
           ",\"build_type\":" + json_quote(env.build_type) + ",\"cpu_model\":" + json_quote(env.cpu_model) +
           ",\"logical_cpus\":\"" + std::to_string(env.logical_cpus) + "\",\"fingerprint\":\"" + fingerprint +
           "\"}";
}

ExecutionEnvironment parse_execution_environment_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("execution environment record must be a JSON object");
    }
    static const std::set<std::string> known{"format", "os", "arch", "compiler", "build_type", "cpu_model",
                                             "logical_cpus", "fingerprint"};
    for (const auto& [key, value] : root.object) {
        static_cast<void>(value);
        if (known.count(key) == 0) {
            throw std::invalid_argument("execution environment record has an unknown key: " + key);
        }
    }
    const auto text_of = [&root](const char* key) -> std::string {
        const JsonValue* found = root.find(key);
        if (found == nullptr || found->kind != JsonValue::Kind::String) {
            throw std::invalid_argument(std::string("execution environment record needs a string ") + key);
        }
        return found->string;
    };
    if (text_of("format") != "kadoka.execution_environment.v1") {
        throw std::invalid_argument("unsupported execution environment format");
    }
    ExecutionEnvironment env;
    env.os = text_of("os");
    env.arch = text_of("arch");
    env.compiler = text_of("compiler");
    env.build_type = text_of("build_type");
    env.cpu_model = text_of("cpu_model");
    const std::string cpus = text_of("logical_cpus");
    if (cpus.empty() || cpus.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument("execution environment logical_cpus must be a decimal number");
    }
    env.logical_cpus = static_cast<std::size_t>(std::stoull(cpus));
    // 読んだ内容から fingerprint を導き直して照合する。書き換えられていれば拒否する
    if (execution_environment_fingerprint(env) != text_of("fingerprint")) {
        throw std::invalid_argument("execution environment fingerprint does not match its content");
    }
    return env;
}

ArtifactEnvelope make_benchmark_envelope(
    const std::vector<MetricDescriptor>& metrics,
    const std::string& code_fingerprint,
    const RulesetIdentity& rules,
    const std::vector<ArtifactRef>& parents) {
    require_fingerprint(code_fingerprint, "code_fingerprint");
    std::vector<std::string> keys;
    for (const MetricDescriptor& metric : metrics) {
        validate_metric_descriptor(metric);
        // 鍵は名前空間・名前・版・単位を含み、単位が変われば別の指標として扱う
        keys.push_back(metric_key(metric) + "|" + metric.unit);
    }
    std::string text;
    text += list_fields("metrics", sorted_copy(std::move(keys)));
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.benchmark";
    envelope.schema_version = 1;
    envelope.type = ArtifactType::Benchmark;
    envelope.parents = parents;
    envelope.code_fingerprint = code_fingerprint;
    envelope.config_fingerprint = fingerprint_bytes("kadoka.benchmark.config.v1\n" + text);
    envelope.rules_identity = ruleset_identity_text(rules);
    envelope.board_size = std::nullopt;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

ArtifactEnvelope make_relabel_recipe_envelope(
    const RelabelBudget& budget,
    const std::vector<RelabelEngineSpec>& engines,
    const std::string& code_fingerprint,
    const RulesetIdentity& rules,
    std::size_t board_size,
    const std::vector<ArtifactRef>& parents) {
    require_fingerprint(code_fingerprint, "code_fingerprint");
    std::string text;
    text += field("max_positions", std::to_string(budget.max_positions));
    text += field("max_engine_calls", std::to_string(budget.max_engine_calls));
    text += field("max_exact_nodes", std::to_string(budget.max_exact_nodes));
    text += field("max_elapsed_ms", std::to_string(budget.max_elapsed_ms));
    text += field("candidate_mode", std::to_string(static_cast<int>(budget.candidate_mode)));
    text += field("top_k", std::to_string(budget.top_k));
    text += field("enable_exact_endgame", budget.enable_exact_endgame ? "true" : "false");
    text += field("teacher_plan", budget.teacher_plan ? "set" : "none");
    // エンジンは並びに意味がある（先に読んだものが優先される）ので、並べ替えない
    text += field("engines.count", std::to_string(engines.size()));
    for (std::size_t index = 0; index < engines.size(); ++index) {
        const RelabelEngineSpec& engine = engines[index];
        const std::string prefix = "engines." + std::to_string(index) + ".";
        text += field(prefix + "seed", std::to_string(engine.seed));
        text += field(prefix + "rating", number_text(engine.rating));
        text += field(prefix + "rating_deviation", number_text(engine.rating_deviation));
        text += field(prefix + "search_config", engine.search_config);
    }
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.relabel_recipe";
    envelope.schema_version = 1;
    envelope.type = ArtifactType::DatasetRecipe;
    envelope.parents = parents;
    envelope.code_fingerprint = code_fingerprint;
    envelope.config_fingerprint = fingerprint_bytes("kadoka.relabel_recipe.config.v1\n" + text);
    envelope.rules_identity = ruleset_identity_text(rules);
    envelope.board_size = board_size;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

std::vector<PositionIdentity> model_record_positions(const std::vector<ModelRecord>& records) {
    std::vector<PositionIdentity> positions;
    for (const ModelRecord& record : records) {
        if (record.board.size() != record.board_size * record.board_size) {
            throw std::invalid_argument("model record board size does not match the board");
        }
        Board board(record.board_size);
        for (std::size_t row = 0; row < record.board_size; ++row) {
            for (std::size_t col = 0; col < record.board_size; ++col) {
                board.set(Position{row, col}, record.board[row * record.board_size + col]);
            }
        }
        positions.push_back(make_position_identity(board, record.player, record.ruleset));
    }
    return positions;
}

std::vector<ModelRecord> dedupe_model_records(const std::vector<ModelRecord>& records) {
    const std::vector<std::size_t> representative = canonical_first_occurrence(model_record_positions(records));
    std::vector<ModelRecord> kept;
    for (std::size_t index = 0; index < records.size(); ++index) {
        if (representative[index] == index) kept.push_back(records[index]);
    }
    return kept;
}

ArtifactEnvelope make_model_pack_envelope(
    const ModelPackManifest& manifest,
    const std::string& code_fingerprint,
    const std::vector<ArtifactRef>& parents) {
    validate_model_pack_manifest(manifest);
    require_fingerprint(code_fingerprint, "code_fingerprint");
    const std::string text = serialize_model_pack_manifest(manifest);
    std::vector<std::string> variants;
    for (const GameVariant variant : manifest.capability.supported_variants) {
        variants.push_back(std::string(game_variant_name(variant)) + ".v1");
    }
    std::sort(variants.begin(), variants.end());
    variants.erase(std::unique(variants.begin(), variants.end()), variants.end());
    std::string rules;
    for (const std::string& name : variants) {
        if (!rules.empty()) rules += "+";
        rules += name;
    }
    std::vector<std::size_t> sizes = manifest.capability.supported_board_sizes;
    std::sort(sizes.begin(), sizes.end());
    sizes.erase(std::unique(sizes.begin(), sizes.end()), sizes.end());
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.model_pack";
    envelope.schema_version = 1;
    envelope.type = ArtifactType::ModelPack;
    envelope.parents = parents;
    envelope.code_fingerprint = code_fingerprint;
    envelope.config_fingerprint = fingerprint_bytes("kadoka.model_pack.v1\n" + text);
    envelope.rules_identity = rules;
    envelope.board_size = sizes.size() == 1 ? std::optional<std::size_t>(sizes.front()) : std::nullopt;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

}  // namespace kadoka::othello
