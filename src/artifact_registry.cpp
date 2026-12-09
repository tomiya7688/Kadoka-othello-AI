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

}  // namespace kadoka::othello
