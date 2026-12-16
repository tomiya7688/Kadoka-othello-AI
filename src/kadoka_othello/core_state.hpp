#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/time_control.hpp"

namespace kadoka::othello {

inline constexpr const char* kCoreStateFormat = "kadoka.core_state.v1";
inline constexpr const char* kCoreStateFormatV2 = "kadoka.core_state.v2";

/*
{
  "責務": { "GameVariant": "ゲームの勝敗規則の種類（標準・ミゼール）を表す" }
}
*/
enum class GameVariant : std::uint8_t {
    Standard,
    Misere,
};

/*
{
  "責務": { "RulesetIdentity": "同じ盤面・手番でも規則が違えば評価が変わるため、規則の識別子を保持する" },
  "フィールド": {
    "variant": "勝敗規則の種類",
    "rules_version": "規則の版。既定は1"
  }
}
*/
struct RulesetIdentity {
    GameVariant variant{GameVariant::Standard};
    std::uint32_t rules_version{1};
};

struct CoreTimeState {
    std::optional<std::uint64_t> black_remaining_ms;
    std::optional<std::uint64_t> white_remaining_ms;
    std::optional<std::uint64_t> move_limit_ms;
};

/*
{
  "責務": { "CoreStateView": "盤面・手番・時間・規則への参照を持つ読み取り用の状態。AIInput の実体" },
  "フィールド": {
    "board": "盤面への参照",
    "side_to_move": "手番",
    "time": "従来の時間の値（直列化の対象）",
    "rules": "規則の識別子",
    "time_control": "この手番の時間制御のスナップショット。空は従来どおり（無制限と同じ）。直列化しない"
  },
  "補足": ["time_control は monotonic clock の時刻を含むため JSON へは書かない（#454）"]
}
*/
struct CoreStateView {
    const Board* board{nullptr};
    Player side_to_move{Player::Black};
    CoreTimeState time;
    RulesetIdentity rules;
    std::optional<TimeControlSnapshot> time_control;
};

struct CoreState {
    std::size_t board_size{};
    std::vector<Cell> cells;
    Player side_to_move{Player::Black};
    CoreTimeState time;
    RulesetIdentity rules;
};

/*
{
  "責務": { "game_variant_name": "勝敗規則の種類を JSON 用の文字列にする" },
  "引数": { "variant": "変換する規則の種類" },
  "戻り値": { "string_view": "standard または misere" }
}
*/
[[nodiscard]] std::string_view game_variant_name(GameVariant variant) noexcept;

/*
{
  "責務": { "parse_game_variant": "JSON の文字列から勝敗規則の種類を復元する" },
  "引数": { "value": "standard または misere" },
  "戻り値": { "GameVariant": "復元した規則の種類" },
  "エラー": { "invalid_argument": "未知の規則名" }
}
*/
[[nodiscard]] GameVariant parse_game_variant(std::string_view value);

[[nodiscard]] CoreState make_core_state(const CoreStateView& view);
[[nodiscard]] Board board_from_core_state(const CoreState& state);
[[nodiscard]] std::string core_state_to_json(const CoreStateView& view);
[[nodiscard]] std::string core_state_to_json(const CoreState& state);
[[nodiscard]] CoreState parse_core_state_json(std::string_view json);

/*
{
  "責務": { "core_state_v2_to_json": "規則の識別子を含む v2 形式の JSON を作る" },
  "引数": { "view": "書き出す盤面・手番・時間・規則", "state": "書き出す正規化済みの状態" },
  "戻り値": { "string": "kadoka.core_state.v2 形式の JSON" }
}
*/
[[nodiscard]] std::string core_state_v2_to_json(const CoreStateView& view);
[[nodiscard]] std::string core_state_v2_to_json(const CoreState& state);

/*
{
  "責務": { "core_state_protocol_json": "外部 AI へ送る状態の JSON を作る。標準規則は従来の v1、それ以外は v2 にする" },
  "処理": [
    "規則が標準なら v1 で書き出す（既存の外部 AI との互換を保つ）",
    "規則が標準以外なら v2 で書き出す（v1 では規則が失われるため）"
  ],
  "引数": { "view": "外部 AI へ送る盤面・手番・時間・規則" },
  "戻り値": { "string": "kadoka.core_state.v1 または v2 の JSON" }
}
*/
[[nodiscard]] std::string core_state_protocol_json(const CoreStateView& view);

/*
{
  "責務": { "migrate_core_state_v1_to_v2": "v1 の状態を v2 として扱うため、規則を標準（Standard）に明示する" },
  "引数": { "state": "v1 から読み込んだ状態" },
  "戻り値": { "CoreState": "規則が Standard の状態" },
  "補足": ["v1 は標準ルールだけを表せるため、ミゼールの状態を v1 へ変換することはできない"]
}
*/
[[nodiscard]] CoreState migrate_core_state_v1_to_v2(CoreState state);

}  // namespace kadoka::othello
