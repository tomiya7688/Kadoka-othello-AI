#include "kadoka_othello/artifact_registry.hpp"

#include <set>
#include <stdexcept>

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

void ArtifactRegistry::rollback_alias(const std::string& role) {
    const auto found = history_.find(role);
    if (found == history_.end() || found->second.empty()) {
        throw std::invalid_argument("alias has no earlier artifact to roll back to");
    }
    aliases_[role] = found->second.back();
    found->second.pop_back();
}

std::vector<std::string> ArtifactRegistry::retained_fingerprints() const {
    std::vector<std::string> roots;
    for (const auto& [role, fingerprint] : aliases_) {
        static_cast<void>(role);
        roots.push_back(fingerprint);
    }
    std::vector<ArtifactEnvelope> all;
    for (const auto& [fingerprint, envelope] : artifacts_) {
        static_cast<void>(fingerprint);
        all.push_back(envelope);
    }
    if (roots.empty()) return {};
    const std::set<std::string> kept = protected_artifacts(all, roots);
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
        if (artifacts_.erase(fingerprint) != 0) removed.push_back(fingerprint);
    }
    return removed;
}

}  // namespace kadoka::othello
