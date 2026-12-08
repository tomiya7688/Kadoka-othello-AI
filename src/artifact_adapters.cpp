#include "kadoka_othello/artifact_adapters.hpp"

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string_view>

#include "kadoka_othello/artifact_fingerprint.hpp"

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

}  // namespace kadoka::othello
