#include "kadoka_othello/ai_match_factory.hpp"

#include <stdexcept>
#include <utility>

namespace kadoka::othello {

AIMatchFactory::AIMatchFactory(PackageDescriptor descriptor) : descriptor_(std::move(descriptor)) {
    if (descriptor_.package_id.empty() || descriptor_.package_fingerprint.empty()) {
        throw std::invalid_argument("AI package descriptor requires an id and a fingerprint");
    }
}

AIInstanceLifecycle AIMatchFactory::begin_match(std::uint64_t match_seed) {
    ++matches_started_;
    AIInstanceLifecycle instance(descriptor_.package_id + "#" + std::to_string(matches_started_));
    instance.start_match(match_seed);
    return instance;
}

}  // namespace kadoka::othello
