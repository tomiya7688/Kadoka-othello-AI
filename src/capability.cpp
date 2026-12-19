#include "kadoka_othello/capability.hpp"

#include <algorithm>
#include <array>
#include <optional>

namespace kadoka::othello {

namespace {

template <typename T>
bool contains(const std::vector<T>& values, const T& value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}

// 10x10 でプレイヤーが選べる AI の id（#153）。ここに無い AI は 10x10 のプレイヤーに出さない
// Simple Learning は package 化（#315）で追加した。Evaluate Learning は package 化された時点で追加する
constexpr std::array<std::string_view, 3> kTenByTenPlayerAllowlist{
    "kadoka.obake_kadoka",
    "kadoka.obake_maru",
    "kadoka.simple_learning",
};

}  // namespace

bool is_ten_by_ten_player_allowed(std::string_view ai_id) noexcept {
    for (const std::string_view allowed : kTenByTenPlayerAllowlist) {
        if (allowed == ai_id) return true;
    }
    return false;
}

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
    // 10x10 のプレイヤーは標準規則だけ（#153）。別規則は内部用途の役割で扱う
    if (request.role == AIRole::Player &&
        request.board_size == kTenByTenBoardSize &&
        request.variant != GameVariant::Standard) {
        return {false, CapabilityError::NotPlayerSelectableVariant};
    }
    return {true, CapabilityError::None};
}

CapabilityCheck check_mode_selection(
    std::string_view ai_id,
    const CapabilityDescriptor& capability,
    const MatchRequest& request) {
    const CapabilityCheck compatibility = check_compatibility(capability, request);
    if (!compatibility.ok) return compatibility;
    // 10x10 のプレイヤーは許可一覧の AI だけ。宣言の自己申告では通さない（#310）
    if (request.role == AIRole::Player &&
        request.board_size == kTenByTenBoardSize &&
        !is_ten_by_ten_player_allowed(ai_id)) {
        return {false, CapabilityError::ModePolicyDenied};
    }
    return {true, CapabilityError::None};
}

std::optional<AIRole> parse_ai_role_name(std::string_view name) noexcept {
    if (name == "player") return AIRole::Player;
    if (name == "benchmark") return AIRole::Benchmark;
    if (name == "teacher") return AIRole::Teacher;
    if (name == "relabeler") return AIRole::Relabeler;
    if (name == "trainer_support") return AIRole::TrainerSupport;
    return std::nullopt;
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
        case CapabilityError::NotPlayerSelectableVariant:
            return "not_player_selectable_variant";
        case CapabilityError::UnsupportedVariant:
            return "unsupported_variant";
        case CapabilityError::UnsupportedRole:
            return "unsupported_role";
        case CapabilityError::ModePolicyDenied:
            return "mode_policy_denied";
    }
    return "unsupported_capability_version";
}

}  // namespace kadoka::othello
