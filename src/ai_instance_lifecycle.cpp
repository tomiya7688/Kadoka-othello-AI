#include "kadoka_othello/ai_instance_lifecycle.hpp"

#include <set>
#include <stdexcept>
#include <vector>
#include <utility>

namespace kadoka::othello {

AIInstanceLifecycle::AIInstanceLifecycle(std::string instance_id) : instance_id_(std::move(instance_id)) {
    if (instance_id_.empty()) {
        throw std::invalid_argument("AI instance requires an id");
    }
}

void AIInstanceLifecycle::start_match(std::uint64_t match_seed) {
    if (phase_ != AIInstancePhase::Created && phase_ != AIInstancePhase::Ready) {
        throw std::invalid_argument("a match can start only from created or ready");
    }
    ++epoch_;
    match_seed_ = match_seed;
    phase_ = AIInstancePhase::InMatch;
}

void AIInstanceLifecycle::end_match() {
    if (phase_ != AIInstancePhase::InMatch) {
        throw std::invalid_argument("no match is running");
    }
    // 対局の seed を消す。次の対局は新しい epoch で始まる
    match_seed_.reset();
    phase_ = AIInstancePhase::Ready;
}

void AIInstanceLifecycle::release() {
    if (phase_ == AIInstancePhase::InMatch) {
        throw std::invalid_argument("end the running match before releasing the instance");
    }
    if (phase_ == AIInstancePhase::Released) {
        throw std::invalid_argument("AI instance is already released");
    }
    phase_ = AIInstancePhase::Released;
}

AIStateToken AIInstanceLifecycle::issue_token() const {
    if (phase_ != AIInstancePhase::InMatch) {
        throw std::invalid_argument("state tokens are issued only during a match");
    }
    return AIStateToken{instance_id_, epoch_};
}

void AIInstanceLifecycle::require_current(const AIStateToken& token) const {
    if (phase_ != AIInstancePhase::InMatch) {
        throw std::invalid_argument("state token used outside a running match");
    }
    if (token.instance_id != instance_id_) {
        throw std::invalid_argument("state token belongs to another AI instance");
    }
    if (token.epoch != epoch_) {
        throw std::invalid_argument("state token is from an earlier match");
    }
}

void check_batch_isolation(const std::vector<AIInstanceLifecycle>& instances) {
    std::set<std::string> ids;
    for (const AIInstanceLifecycle& instance : instances) {
        if (instance.instance_id().empty()) {
            throw std::invalid_argument("batch contains an AI instance without an id");
        }
        if (!ids.insert(instance.instance_id()).second) {
            throw std::invalid_argument("batch shares one AI instance between matches: " + instance.instance_id());
        }
    }
}

}  // namespace kadoka::othello
