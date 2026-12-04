#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "kadoka_othello/core_state.hpp"

namespace kadoka::othello {

// AI をどの役割で使うか（#456）
enum class AIRole {
    Player,
    Benchmark,
    Teacher,
    Relabeler,
    TrainerSupport,
};

/*
{
  "責務": { "CapabilityDescriptor": "AI が対応する盤面・規則・役割を宣言する（#456）" },
  "フィールド": {
    "supported_board_sizes": "対応する盤面の一辺",
    "player_selectable_board_sizes": "プレイヤーが対局で選べる盤面の一辺（対応の部分集合）",
    "supported_variants": "対応する勝敗規則",
    "roles": "使ってよい役割",
    "capability_version": "宣言の版。現在は 1"
  },
  "補足": ["実行資源（CPU・GPU・メモリ）は別の RuntimeRequirements で表し、ここには混ぜない"]
}
*/
struct CapabilityDescriptor {
    std::vector<std::size_t> supported_board_sizes;
    std::vector<std::size_t> player_selectable_board_sizes;
    std::vector<GameVariant> supported_variants;
    std::vector<AIRole> roles;
    std::uint32_t capability_version{1};
};

/*
{
  "責務": { "MatchRequest": "対局が要求する盤面・規則・役割を表す" },
  "フィールド": {
    "board_size": "盤面の一辺",
    "variant": "勝敗規則",
    "role": "AI の役割"
  }
}
*/
struct MatchRequest {
    std::size_t board_size{8};
    GameVariant variant{GameVariant::Standard};
    AIRole role{AIRole::Player};
};

// 互換性の判定で返す理由。分岐はこの値で行う（#456）
enum class CapabilityError {
    None,
    UnsupportedCapabilityVersion,
    InvalidBoardSize,
    UnsupportedBoardSize,
    NotPlayerSelectable,
    NotPlayerSelectableVariant,
    UnsupportedVariant,
    UnsupportedRole,
};

/*
{
  "責務": { "CapabilityCheck": "互換性の判定結果と、拒否の理由を保持する" },
  "フィールド": {
    "ok": "対局に使えるなら true",
    "error": "拒否の理由。ok のときは None"
  }
}
*/
struct CapabilityCheck {
    bool ok{false};
    CapabilityError error{CapabilityError::UnsupportedCapabilityVersion};
};

/*
{
  "責務": { "check_compatibility": "AI の宣言が対局の要求を満たすかを判定する（#456）" },
  "処理": [
    "宣言の版が 1 であることを確かめる",
    "盤面の一辺が偶数で4以上であることを確かめる（リーグの盤面の制約と同じ）",
    "盤面の一辺・規則・役割の順に対応を確かめる",
    "役割が Player の時は、盤面の一辺がプレイヤーの選択可能な一覧に入っていることも確かめる",
    "役割が Player で盤面が 10x10 の時は、規則が標準であることも確かめる（10x10 のプレイヤーは標準規則だけ）"
  ],
  "引数": {
    "capability": "AI の宣言",
    "request": "対局の要求"
  },
  "戻り値": { "CapabilityCheck": "判定結果と理由" }
}
*/
[[nodiscard]] CapabilityCheck check_compatibility(
    const CapabilityDescriptor& capability,
    const MatchRequest& request);

// 10x10 の対局でプレイヤーが選べるのは標準規則だけ（#153・#456）
inline constexpr std::size_t kTenByTenBoardSize = 10;

/*
{
  "責務": { "is_ten_by_ten_player_allowed": "10x10 をプレイヤーに選ばせてよい AI かを、AI の id で判定する（#153）" },
  "処理": [
    "10x10 の許可一覧（Obake Kadoka・Obake Maru）に id が入っているかを調べる",
    "一覧に無い AI は、宣言で 10x10 を選択可能にしても拒否する（安全側の既定値）"
  ],
  "引数": { "ai_id": "AI package の id（manifest の id）" },
  "戻り値": { "bool": "許可一覧に入っていれば true" },
  "補足": [
    "一覧は capability.cpp の内部に持つ。役割 Benchmark・Teacher などの内部用途は、この一覧に関係なく対応盤面で使える",
    "読み込み時（migrate_v1_capability・validate_player_allowlist）に適用し、check_compatibility は id を見ない"
  ]
}
*/
[[nodiscard]] bool is_ten_by_ten_player_allowed(std::string_view ai_id) noexcept;

/*
{
  "責務": { "check_role": "AI の宣言がその役割を許しているかを判定する" },
  "引数": {
    "capability": "AI の宣言",
    "role": "確かめる役割"
  },
  "戻り値": { "bool": "許していれば true" }
}
*/
[[nodiscard]] bool check_role(const CapabilityDescriptor& capability, AIRole role);

/*
{
  "責務": { "capability_error_name": "理由の値を診断用の文字列にする" },
  "引数": { "error": "理由" },
  "戻り値": { "string_view": "理由の名前" }
}
*/
[[nodiscard]] std::string_view capability_error_name(CapabilityError error) noexcept;

}  // namespace kadoka::othello
