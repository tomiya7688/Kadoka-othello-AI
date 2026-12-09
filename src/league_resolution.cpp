#include "kadoka_othello/league_resolution.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::othello {

std::vector<ArtifactEnvelope> resolve_league_references(
    const ArtifactRegistry& registry,
    const LeagueGameRecord& record) {
    std::vector<std::string> wanted;
    for (const std::string& fingerprint : {record.black_participant_fingerprint, record.white_participant_fingerprint}) {
        if (!fingerprint.empty()) wanted.push_back(fingerprint);
    }
    if (record.metrics_ref) wanted.push_back(record.metrics_ref->fingerprint);

    std::vector<ArtifactEnvelope> resolved;
    for (const std::string& fingerprint : wanted) {
        if (!registry.contains(fingerprint)) {
            throw std::invalid_argument("league reference is not in the registry: " + fingerprint);
        }
        const bool already = std::any_of(resolved.begin(), resolved.end(), [&](const ArtifactEnvelope& envelope) {
            return envelope.fingerprint == fingerprint;
        });
        if (!already) resolved.push_back(registry.get(fingerprint));
    }
    return resolved;
}

}  // namespace kadoka::othello
