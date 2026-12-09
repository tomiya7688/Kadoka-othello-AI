#include "kadoka_othello/artifact_envelope.hpp"

#include <algorithm>
#include <map>
#include <set>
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

std::optional<ArtifactType> artifact_type_from_name(std::string_view name) noexcept {
    // 全種類を走査し、artifact_type_name と一致するものを返す
    constexpr ArtifactType kAll[] = {
        ArtifactType::Dataset,         ArtifactType::DatasetRecipe,  ArtifactType::TrainingRun,
        ArtifactType::Model,           ArtifactType::Book,           ArtifactType::Tree,
        ArtifactType::AIPackage,       ArtifactType::FullEngine,     ArtifactType::LeagueEvaluation,
        ArtifactType::Benchmark,       ArtifactType::PromotionDecision, ArtifactType::ModelPack,
    };
    for (const ArtifactType type : kAll) {
        if (artifact_type_name(type) == name) return type;
    }
    return std::nullopt;
}

ArtifactEnvelope migrate_envelope(
    const ArtifactEnvelope& source,
    std::uint32_t new_schema_version,
    std::string_view new_schema_id) {
    // 移行元が壊れていれば移行しない
    validate_envelope(source);
    if (new_schema_version <= source.schema_version) {
        throw std::invalid_argument("migration must raise the schema version");
    }

    // 移行元を唯一の親にし、既存の envelope は触らない
    ArtifactEnvelope migrated;
    migrated.schema_id = new_schema_id.empty() ? source.schema_id : std::string(new_schema_id);
    migrated.schema_version = new_schema_version;
    migrated.type = source.type;
    migrated.parents.push_back(ArtifactRef{source.type, source.fingerprint, std::nullopt});
    migrated.code_fingerprint = source.code_fingerprint;
    migrated.config_fingerprint = source.config_fingerprint;
    migrated.rules_identity = source.rules_identity;
    migrated.board_size = source.board_size;
    migrated.fingerprint = compute_envelope_fingerprint(migrated);
    return migrated;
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


std::vector<std::string> provenance_lineage(
    const std::vector<ArtifactEnvelope>& envelopes,
    std::string_view root_fingerprint) {
    // 先に集合全体を検査する。欠けた親や循環があれば、系譜を返さない
    check_provenance_graph(envelopes);
    std::map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < envelopes.size(); ++i) {
        index.emplace(envelopes[i].fingerprint, i);
    }
    const auto root_found = index.find(std::string(root_fingerprint));
    if (root_found == index.end()) {
        throw std::invalid_argument("lineage root is not in the provenance set");
    }
    const std::size_t root = root_found->second;

    // 親を先に積む後順の DFS。同じ祖先は visited で1回だけ通す
    std::vector<std::string> ordered;
    std::set<std::size_t> visited{root};
    std::vector<std::pair<std::size_t, std::size_t>> stack{{root, 0}};
    while (!stack.empty()) {
        const std::size_t node = stack.back().first;
        const std::size_t next = stack.back().second;
        const auto& parents = envelopes[node].parents;
        if (next == parents.size()) {
            if (node != root) ordered.push_back(envelopes[node].fingerprint);
            stack.pop_back();
            continue;
        }
        stack.back().second = next + 1;
        const auto found = index.find(parents[next].fingerprint);
        if (found == index.end()) {
            throw std::invalid_argument("artifact parent is not in the provenance set");
        }
        if (visited.insert(found->second).second) {
            stack.push_back({found->second, 0});
        }
    }
    return ordered;
}

std::vector<ArtifactType> provenance_lineage_types(
    const std::vector<ArtifactEnvelope>& envelopes,
    std::string_view root_fingerprint) {
    const std::vector<std::string> ancestors = provenance_lineage(envelopes, root_fingerprint);
    std::map<std::string, ArtifactType> type_of;
    for (const ArtifactEnvelope& envelope : envelopes) {
        type_of.emplace(envelope.fingerprint, envelope.type);
    }
    // 祖先を先に、根を最後に並べ、種類を初めての出現順に重複なく返す
    std::vector<ArtifactType> types;
    const auto add_type = [&types](ArtifactType type) {
        if (std::find(types.begin(), types.end(), type) == types.end()) types.push_back(type);
    };
    for (const std::string& fingerprint : ancestors) add_type(type_of.at(fingerprint));
    add_type(type_of.at(std::string(root_fingerprint)));
    return types;
}


void check_rules_compatibility(const std::vector<ArtifactEnvelope>& envelopes) {
    // 集合の形と親の存在は先に検査する
    check_provenance_graph(envelopes);
    std::map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < envelopes.size(); ++i) {
        index.emplace(envelopes[i].fingerprint, i);
    }
    for (const ArtifactEnvelope& child : envelopes) {
        for (const ArtifactRef& parent_ref : child.parents) {
            const ArtifactEnvelope& parent = envelopes[index.at(parent_ref.fingerprint)];
            if (parent.rules_identity != child.rules_identity) {
                throw std::invalid_argument(
                    "artifact parent and child use different rules: " + parent.rules_identity + " and " +
                    child.rules_identity);
            }
        }
    }
}

}  // namespace kadoka::othello
