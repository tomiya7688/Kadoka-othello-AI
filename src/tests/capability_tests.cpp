#include <exception>
#include <iostream>

#include "kadoka_othello/capability.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 標準とミゼールの両方を、8・10の盤面で扱える AI の宣言
CapabilityDescriptor full_descriptor() {
    CapabilityDescriptor descriptor;
    descriptor.supported_board_sizes = {8, 10};
    descriptor.player_selectable_board_sizes = {8};
    descriptor.supported_variants = {GameVariant::Standard, GameVariant::Misere};
    descriptor.roles = {AIRole::Player, AIRole::Benchmark, AIRole::Teacher};
    return descriptor;
}

// 対応する組み合わせは通り、理由は構造化された値で返ることを確認する
void test_compatible_request_passes() {
    const auto result = check_compatibility(
        full_descriptor(), MatchRequest{8, GameVariant::Misere, AIRole::Player});
    KADOKA_REQUIRE(result.ok);
    KADOKA_REQUIRE(result.error == CapabilityError::None);
}

// 盤面・規則・役割・選択可能性の拒否理由を、順番どおりに確認する
void test_each_refusal_has_a_structured_reason() {
    const auto descriptor = full_descriptor();

    KADOKA_REQUIRE(check_compatibility(descriptor, MatchRequest{6, GameVariant::Standard, AIRole::Benchmark})
                       .error == CapabilityError::UnsupportedBoardSize);
    KADOKA_REQUIRE(check_compatibility(descriptor, MatchRequest{7, GameVariant::Standard, AIRole::Benchmark})
                       .error == CapabilityError::InvalidBoardSize);
    KADOKA_REQUIRE(check_compatibility(descriptor, MatchRequest{2, GameVariant::Standard, AIRole::Benchmark})
                       .error == CapabilityError::InvalidBoardSize);

    CapabilityDescriptor standard_only = descriptor;
    standard_only.supported_variants = {GameVariant::Standard};
    KADOKA_REQUIRE(check_compatibility(standard_only, MatchRequest{8, GameVariant::Misere, AIRole::Benchmark})
                       .error == CapabilityError::UnsupportedVariant);

    CapabilityDescriptor no_teacher = descriptor;
    no_teacher.roles = {AIRole::Player};
    KADOKA_REQUIRE(check_compatibility(no_teacher, MatchRequest{8, GameVariant::Standard, AIRole::Teacher})
                       .error == CapabilityError::UnsupportedRole);

    // 10x10 は対応しているが、プレイヤーには選ばせない
    KADOKA_REQUIRE(check_compatibility(descriptor, MatchRequest{10, GameVariant::Standard, AIRole::Player})
                       .error == CapabilityError::NotPlayerSelectable);
    // 同じ 10x10 でも、対局の役割（ベンチマーク）なら使える
    KADOKA_REQUIRE(check_compatibility(descriptor, MatchRequest{10, GameVariant::Standard, AIRole::Benchmark}).ok);
}

// 10x10 のプレイヤーは標準規則だけ。ミゼールは拒否し、内部用途の役割では通す（#153）
void test_ten_by_ten_player_is_standard_only() {
    CapabilityDescriptor ten_player = full_descriptor();
    ten_player.player_selectable_board_sizes = {8, 10};
    KADOKA_REQUIRE(check_compatibility(ten_player, MatchRequest{10, GameVariant::Standard, AIRole::Player}).ok);
    KADOKA_REQUIRE(check_compatibility(ten_player, MatchRequest{10, GameVariant::Misere, AIRole::Player})
                       .error == CapabilityError::NotPlayerSelectableVariant);
    KADOKA_REQUIRE(check_compatibility(ten_player, MatchRequest{10, GameVariant::Misere, AIRole::Benchmark}).ok);
    KADOKA_REQUIRE(capability_error_name(CapabilityError::NotPlayerSelectableVariant)
                   == "not_player_selectable_variant");
}

// 10x10 の許可一覧は AI の id で決まる。一覧に無い id は既定で拒否される
void test_ten_by_ten_allowlist_by_id() {
    KADOKA_REQUIRE(is_ten_by_ten_player_allowed("kadoka.obake_kadoka"));
    KADOKA_REQUIRE(is_ten_by_ten_player_allowed("kadoka.obake_maru"));
    KADOKA_REQUIRE(!is_ten_by_ten_player_allowed("kadoka.random"));
    KADOKA_REQUIRE(!is_ten_by_ten_player_allowed(""));
}

// 未知の宣言の版は、盤面や規則に関係なく拒否する
void test_unknown_capability_version_is_rejected() {
    CapabilityDescriptor future = full_descriptor();
    future.capability_version = 2;
    KADOKA_REQUIRE(check_compatibility(future, MatchRequest{8, GameVariant::Standard, AIRole::Player})
                       .error == CapabilityError::UnsupportedCapabilityVersion);
}

void test_check_role_and_names() {
    KADOKA_REQUIRE(check_role(full_descriptor(), AIRole::Teacher));
    KADOKA_REQUIRE(!check_role(full_descriptor(), AIRole::Relabeler));
    KADOKA_REQUIRE(capability_error_name(CapabilityError::NotPlayerSelectable) == "not_player_selectable");
    KADOKA_REQUIRE(capability_error_name(CapabilityError::None) == "none");
}

}  // namespace

int main() {
    try {
        test_compatible_request_passes();
        test_each_refusal_has_a_structured_reason();
        test_ten_by_ten_player_is_standard_only();
        test_ten_by_ten_allowlist_by_id();
        test_unknown_capability_version_is_rejected();
        test_check_role_and_names();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "capability tests: OK\n";
    return 0;
}
