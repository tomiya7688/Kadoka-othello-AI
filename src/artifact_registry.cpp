#include "kadoka_othello/artifact_registry.hpp"

#include <algorithm>
#include <set>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello {

void ArtifactRegistry::add(const ArtifactEnvelope& envelope) {
    validate_envelope(envelope);
    if (artifacts_.count(envelope.fingerprint) != 0) return;  // 同じ fingerprint は同じ内容なので何もしない
    for (const ArtifactRef& parent : envelope.parents) {
        if (artifacts_.count(parent.fingerprint) == 0) {
            throw std::invalid_argument("artifact parent is not registered");
        }
    }
    artifacts_.emplace(envelope.fingerprint, envelope);
    order_.push_back(envelope.fingerprint);
}

const ArtifactEnvelope& ArtifactRegistry::get(const std::string& fingerprint) const {
    const auto found = artifacts_.find(fingerprint);
    if (found == artifacts_.end()) {
        throw std::invalid_argument("artifact is not registered");
    }
    return found->second;
}

bool ArtifactRegistry::contains(const std::string& fingerprint) const noexcept {
    return artifacts_.count(fingerprint) != 0;
}

void ArtifactRegistry::set_alias(const std::string& role, const std::string& fingerprint) {
    if (role.empty()) {
        throw std::invalid_argument("alias role must not be empty");
    }
    if (!contains(fingerprint)) {
        throw std::invalid_argument("alias must point to a registered artifact");
    }
    const auto current = aliases_.find(role);
    if (current != aliases_.end()) {
        history_[role].push_back(current->second);
        current->second = fingerprint;
    } else {
        aliases_.emplace(role, fingerprint);
    }
}

const std::string& ArtifactRegistry::alias(const std::string& role) const {
    const auto found = aliases_.find(role);
    if (found == aliases_.end()) {
        throw std::invalid_argument("alias is not set: " + role);
    }
    return found->second;
}

void ArtifactRegistry::pin(const std::string& fingerprint) {
    if (!contains(fingerprint)) {
        throw std::invalid_argument("only registered artifacts can be pinned");
    }
    pinned_.insert(fingerprint);
}

void ArtifactRegistry::set_aliases(const std::vector<std::pair<std::string, std::string>>& changes) {
    // 検査を全部先に行い、1 つでも不正なら何も変えない（部分的な昇格を起こさない）
    std::set<std::string> roles;
    for (const auto& [role, fingerprint] : changes) {
        if (role.empty()) {
            throw std::invalid_argument("alias role must not be empty");
        }
        if (!roles.insert(role).second) {
            throw std::invalid_argument("alias role appears more than once in one change: " + role);
        }
        if (!contains(fingerprint)) {
            throw std::invalid_argument("alias must point to a registered artifact");
        }
    }
    for (const auto& [role, fingerprint] : changes) {
        set_alias(role, fingerprint);
    }
}

void ArtifactRegistry::rollback_alias(const std::string& role) {
    const auto found = history_.find(role);
    if (found == history_.end() || found->second.empty()) {
        throw std::invalid_argument("alias has no earlier artifact to roll back to");
    }
    aliases_[role] = found->second.back();
    found->second.pop_back();
}

std::vector<std::pair<std::string, std::string>> ArtifactRegistry::aliases_for_snapshot() const {
    return {aliases_.begin(), aliases_.end()};
}

std::vector<ArtifactEnvelope> ArtifactRegistry::envelopes_in_order() const {
    std::vector<ArtifactEnvelope> ordered;
    for (const std::string& fingerprint : order_) {
        ordered.push_back(artifacts_.at(fingerprint));
    }
    return ordered;
}

std::vector<std::string> ArtifactRegistry::retained_fingerprints() const {
    std::vector<std::string> roots;
    for (const auto& [role, fingerprint] : aliases_) {
        static_cast<void>(role);
        roots.push_back(fingerprint);
    }
    // 巻き戻し先（履歴）と固定された成果物も、保持の根にする
    for (const auto& [role, earlier] : history_) {
        static_cast<void>(role);
        roots.insert(roots.end(), earlier.begin(), earlier.end());
    }
    roots.insert(roots.end(), pinned_.begin(), pinned_.end());
    std::vector<ArtifactEnvelope> all;
    for (const auto& [fingerprint, envelope] : artifacts_) {
        static_cast<void>(fingerprint);
        all.push_back(envelope);
    }
    if (roots.empty()) return {};
    std::set<std::string> kept = protected_artifacts(all, roots);
    // 保持される成果物を評価した昇格の判定は、その根拠として一緒に残す（判定の依存を保護する・#431）
    bool grew = true;
    while (grew) {
        grew = false;
        for (const ArtifactEnvelope& envelope : all) {
            if (envelope.type != ArtifactType::PromotionDecision || kept.count(envelope.fingerprint) != 0) continue;
            for (const ArtifactRef& parent : envelope.parents) {
                if (kept.count(parent.fingerprint) != 0) {
                    for (const std::string& evidence : protected_artifacts(all, {envelope.fingerprint})) {
                        kept.insert(evidence);
                    }
                    grew = true;
                    break;
                }
            }
        }
    }
    return {kept.begin(), kept.end()};
}

std::vector<std::string> ArtifactRegistry::collect(const std::vector<std::string>& candidates) {
    for (const std::string& fingerprint : candidates) {
        if (!contains(fingerprint)) {
            throw std::invalid_argument("collect candidate is not registered");
        }
    }
    const std::vector<std::string> kept_list = retained_fingerprints();
    const std::set<std::string> kept(kept_list.begin(), kept_list.end());
    std::set<std::string> to_remove;
    for (const std::string& fingerprint : candidates) {
        if (kept.count(fingerprint) == 0) to_remove.insert(fingerprint);
    }
    // 残る成果物が消す成果物を親に持つなら、何も消さずに拒否する（親の参照を壊さない）
    for (const auto& [fingerprint, envelope] : artifacts_) {
        if (to_remove.count(fingerprint) != 0) continue;
        for (const ArtifactRef& parent : envelope.parents) {
            if (to_remove.count(parent.fingerprint) != 0) {
                throw std::invalid_argument("a remaining artifact still depends on a collected one");
            }
        }
    }
    std::vector<std::string> removed;
    for (const std::string& fingerprint : to_remove) {
        if (artifacts_.erase(fingerprint) != 0) {
            removed.push_back(fingerprint);
            order_.erase(std::find(order_.begin(), order_.end(), fingerprint));
        }
    }
    return removed;
}

std::string registry_snapshot_text(const ArtifactRegistry& registry) {
    // 役割の現在の指す先だけを、1 行目に書く。履歴は保存しない
    std::string text = "{\"format\":\"kadoka.registry_snapshot.v1\",\"aliases\":{";
    bool first = true;
    for (const auto& [role, fingerprint] : registry.aliases_for_snapshot()) {
        if (!first) text += ",";
        first = false;
        text += "\"" + role + "\":\"" + fingerprint + "\"";
    }
    text += "}}\n";
    // 成果物は親が先に来る順に書く（読み直しで親が先に登録されるように）
    for (const ArtifactEnvelope& envelope : registry.envelopes_in_order()) {
        text += artifact_metadata_json(envelope, ArtifactProvenance{}) + "\n";
    }
    return text;
}

ArtifactRegistry load_registry_snapshot(const std::string& text) {
    std::istringstream lines(text);
    std::string header;
    if (!std::getline(lines, header)) {
        throw std::invalid_argument("registry snapshot is empty");
    }
    const JsonValue root = parse_json_strict(header);
    const JsonValue* format = root.find("format");
    const JsonValue* aliases = root.find("aliases");
    if (root.kind != JsonValue::Kind::Object || format == nullptr || format->string != "kadoka.registry_snapshot.v1" ||
        aliases == nullptr || aliases->kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("registry snapshot header is not recognized");
    }
    ArtifactRegistry registry;
    std::string line;
    while (std::getline(lines, line)) {
        if (line.empty()) continue;
        // 記録の読み直しで fingerprint を照合してから登録する（親は add が未登録なら拒否する）
        registry.add(parse_artifact_record_json(line).envelope);
    }
    for (const auto& [role, value] : aliases->object) {
        if (value.kind != JsonValue::Kind::String) {
            throw std::invalid_argument("registry snapshot alias must name a fingerprint");
        }
        registry.set_alias(role, value.string);
    }
    return registry;
}

std::string deletion_audit_json(
    const std::vector<std::string>& removed,
    const std::string& reason,
    const std::string& at) {
    if (removed.empty()) {
        throw std::invalid_argument("a deletion audit record needs at least one removed artifact");
    }
    if (reason.empty()) {
        throw std::invalid_argument("a deletion audit record needs a reason");
    }
    ArtifactProvenance stamp;
    stamp.created_at = at;
    validate_provenance(stamp);  // 時刻の形式（UTC の RFC3339）を、出所の情報と同じ規則で確かめる
    std::string out = "{\"format\":\"kadoka.deletion_audit.v1\",\"at\":\"" + at + "\",\"reason\":\"" + reason +
                      "\",\"removed\":[";
    for (std::size_t index = 0; index < removed.size(); ++index) {
        if (index > 0) out += ",";
        out += "\"" + removed[index] + "\"";
    }
    return out + "]}";
}

}  // namespace kadoka::othello
