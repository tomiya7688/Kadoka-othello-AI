#include "kadoka_othello/artifact_envelope.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <tuple>

#include "kadoka_othello/artifact_fingerprint.hpp"

namespace kadoka::othello {

namespace {

// fingerprint の算法の版。算法を変えたら版を上げ、既存の値と区別する
constexpr std::string_view kFingerprintAlgorithm = "fnv1a64-v1";

// 値を長さ付きで書く。区切り文字が値に含まれても別の envelope と混ざらない
void put(std::string& text, std::string_view key, std::string_view value) {
    text += key;
    text += '=';
    text += std::to_string(value.size());
    text += ':';
    text += value;
    text += '\n';
}

// 親参照を種類と fingerprint の順に並べ、locator を含めずに書き出す
std::string canonical_parents(const std::vector<ArtifactRef>& parents) {
    std::vector<std::pair<std::string, std::string>> items;
    items.reserve(parents.size());
    for (const ArtifactRef& parent : parents) {
        items.emplace_back(std::string(artifact_type_name(parent.type)), parent.fingerprint);
    }
    std::sort(items.begin(), items.end());

    std::string out;
    for (const auto& [type, fingerprint] : items) {
        if (!out.empty()) out += ';';
        out += type;
        out += '|';
        out += fingerprint;
    }
    return out;
}

// 親の fingerprint の形式が正しいか、親が自分を指さないかを確かめる
void check_parent_refs(const ArtifactEnvelope& envelope) {
    std::vector<std::string> seen;
    for (const ArtifactRef& parent : envelope.parents) {
        if (!is_valid_fingerprint(parent.fingerprint)) {
            throw std::invalid_argument("parent artifact fingerprint has an invalid form");
        }
        if (parent.fingerprint == envelope.fingerprint) {
            throw std::invalid_argument("artifact must not name itself as a parent");
        }
        if (std::find(seen.begin(), seen.end(), parent.fingerprint) != seen.end()) {
            throw std::invalid_argument("parent artifact fingerprint is duplicated");
        }
        seen.push_back(parent.fingerprint);
    }
}

}  // namespace

std::string_view artifact_type_name(ArtifactType type) noexcept {
    switch (type) {
        case ArtifactType::Dataset: return "dataset";
        case ArtifactType::DatasetRecipe: return "dataset_recipe";
        case ArtifactType::TrainingRun: return "training_run";
        case ArtifactType::Model: return "model";
        case ArtifactType::Book: return "book";
        case ArtifactType::Tree: return "tree";
        case ArtifactType::AIPackage: return "ai_package";
        case ArtifactType::FullEngine: return "full_engine";
        case ArtifactType::LeagueEvaluation: return "league_evaluation";
        case ArtifactType::Benchmark: return "benchmark";
        case ArtifactType::PromotionDecision: return "promotion_decision";
        case ArtifactType::ModelPack: return "model_pack";
    }
    return "dataset";
}

std::string canonical_envelope_text(const ArtifactEnvelope& envelope) {
    std::string text;
    put(text, "algorithm", kFingerprintAlgorithm);
    put(text, "schema_id", envelope.schema_id);
    put(text, "schema_version", std::to_string(envelope.schema_version));
    put(text, "type", artifact_type_name(envelope.type));
    put(text, "parents", canonical_parents(envelope.parents));
    put(text, "code_fingerprint", envelope.code_fingerprint);
    put(text, "config_fingerprint", envelope.config_fingerprint);
    put(text, "rules_identity", envelope.rules_identity);
    put(text, "board_size",
        envelope.board_size ? std::to_string(*envelope.board_size) : std::string("-"));
    return text;
}

std::string compute_envelope_fingerprint(const ArtifactEnvelope& envelope) {
    return fingerprint_bytes(canonical_envelope_text(envelope));
}

void validate_envelope(const ArtifactEnvelope& envelope) {
    if (envelope.schema_id.empty()) {
        throw std::invalid_argument("artifact envelope requires schema_id");
    }
    if (envelope.fingerprint != compute_envelope_fingerprint(envelope)) {
        throw std::invalid_argument("artifact envelope fingerprint does not match its content");
    }
    check_parent_refs(envelope);
}

void check_provenance_graph(const std::vector<ArtifactEnvelope>& envelopes) {
    // fingerprint から添字への対応。重複は拒否する
    std::map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < envelopes.size(); ++i) {
        validate_envelope(envelopes[i]);
        if (!index.emplace(envelopes[i].fingerprint, i).second) {
            throw std::invalid_argument("artifact envelope fingerprint is duplicated");
        }
    }

    // 親から子へ辿る DFS。0 は未訪問、1 は探索中、2 は完了
    std::vector<int> state(envelopes.size(), 0);
    for (std::size_t start = 0; start < envelopes.size(); ++start) {
        if (state[start] != 0) continue;
        std::vector<std::pair<std::size_t, std::size_t>> stack{{start, 0}};
        state[start] = 1;
        while (!stack.empty()) {
            auto& [node, next] = stack.back();
            const auto& parents = envelopes[node].parents;
            if (next == parents.size()) {
                state[node] = 2;
                stack.pop_back();
                continue;
            }
            const std::string& parent_fp = parents[next].fingerprint;
            ++next;
            const auto found = index.find(parent_fp);
            if (found == index.end()) {
                throw std::invalid_argument("artifact parent is not in the provenance set");
            }
            const std::size_t parent = found->second;
            if (state[parent] == 1) {
                throw std::invalid_argument("artifact provenance contains a cycle");
            }
            if (state[parent] == 0) {
                state[parent] = 1;
                stack.push_back({parent, 0});
            }
        }
    }
}

}  // namespace kadoka::othello
