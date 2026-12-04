#include "kadoka_othello/capability.hpp"

#include <algorithm>

namespace kadoka::othello {

namespace {

template <typename T>
bool contains(const std::vector<T>& values, const T& value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}

}  // namespace

CapabilityCheck check_compatibility(
    const CapabilityDescriptor& capability,
    const MatchRequest& request) {
    if (capability.capability_version != 1) {
        return {false, CapabilityError::UnsupportedCapabilityVersion};
    }
    // リーグの盤面の制約と同じ（偶数で4以上）
    if (request.board_size < 4 || request.board_size % 2 != 0) {
        return {false, CapabilityError::InvalidBoardSize};
    }
    if (!contains(capability.supported_board_sizes, request.board_size)) {
        return {false, CapabilityError::UnsupportedBoardSize};
    }
    if (!contains(capability.supported_variants, request.variant)) {
        return {false, CapabilityError::UnsupportedVariant};
    }
    if (!contains(capability.roles, request.role)) {
        return {false, CapabilityError::UnsupportedRole};
    }
    if (request.role == AIRole::Player &&
        !contains(capability.player_selectable_board_sizes, request.board_size)) {
        return {false, CapabilityError::NotPlayerSelectable};
    }
    return {true, CapabilityError::None};
}

bool check_role(const CapabilityDescriptor& capability, AIRole role) {
    return contains(capability.roles, role);
}

std::string_view capability_error_name(CapabilityError error) noexcept {
    switch (error) {
        case CapabilityError::None:
            return "none";
        case CapabilityError::UnsupportedCapabilityVersion:
            return "unsupported_capability_version";
        case CapabilityError::InvalidBoardSize:
            return "invalid_board_size";
        case CapabilityError::UnsupportedBoardSize:
            return "unsupported_board_size";
        case CapabilityError::NotPlayerSelectable:
            return "not_player_selectable";
        case CapabilityError::UnsupportedVariant:
            return "unsupported_variant";
        case CapabilityError::UnsupportedRole:
            return "unsupported_role";
    }
    return "unsupported_capability_version";
}

}  // namespace kadoka::othello
