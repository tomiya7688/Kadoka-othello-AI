#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/ai_decision.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/state.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "try_apply_decision": "AI の判断結果を対局に適用する。手は指し、パスは指せる時だけ行い、それ以外は失敗とする" },
  "処理": [
    "判断結果が不変条件を満たさなければ適用しない",
    "Move は手を指す。手が不正なら対局が拒否する",
    "Pass は合法手が無く、パスできる時だけ行う",
    "Error・Timeout・Cancelled は適用せず失敗とする"
  ],
  "引数": {
    "game": "適用先の対局",
    "decision": "AI の判断結果"
  },
  "戻り値": { "bool": "適用できた場合は true" }
}
*/
bool try_apply_decision(Game& game, const AIDecision& decision);

struct HeadlessConfig {
    std::size_t board_size{8};
    std::size_t games{1};
    std::uint64_t seed{0};
    std::size_t max_invalid_attempts_per_turn{1024};
    bool write_json_lines{true};
    bool collect_metrics{false};

    // 再試行の上限を超えた時の扱い。false なら例外で止める。true なら、
    // その手番の側が負けた（投了扱い）として対局を終え、次の対局へ進む。
    bool forfeit_on_retry_limit{false};

    // Optional explicit ID for a single-game Game Record. Empty means the
    // recorder generates a ULID.
    std::string record_game_id;
};

struct HeadlessAIMetrics {
    std::size_t calls{};
    double total_think_us{};
    double max_think_us{};
    std::uint64_t total_nodes{};
    std::uint64_t total_simulations{};
    std::size_t max_depth{};
    double total_search_effort{};
    std::size_t node_reports{};
    std::size_t simulation_reports{};
    std::size_t depth_reports{};
    std::size_t search_effort_reports{};
};

/*
{
  "責務": { "HeadlessSummary": "Headless の対局の集計。投了扱いの理由ごとの数を、勝敗とは別に持つ（#194）" },
  "処理": [
    "forfeits は投了扱いの全数を表す。その内訳は timeouts・ai_errors・ai_cancellations（AI の失敗）と、残りの再試行の上限による投了",
    "投了扱いの対局は勝敗にも含める。理由は内訳の項目で区別する"
  ],
  "フィールド": {
    "forfeits": "投了扱いの対局数（再試行の上限・時間切れ・AI の失敗を含む）",
    "timeouts": "時間切れで投了扱いになった対局数",
    "ai_errors": "AI の異常終了などで投了扱いになった対局数",
    "ai_cancellations": "中断で投了扱いになった対局数",
    "invalid_move_attempts": "Core が受理しなかった提案の数（再試行で解消したものも含む）"
  }
}
*/
struct HeadlessSummary {
    std::size_t games{};
    std::size_t black_wins{};
    std::size_t white_wins{};
    std::size_t draws{};
    // 投了扱いになった対局数。勝敗には含まれる。内訳は下の3つと再試行の上限。
    std::size_t forfeits{};
    std::size_t timeouts{};
    std::size_t ai_errors{};
    std::size_t ai_cancellations{};
    std::size_t total_black_discs{};
    std::size_t total_white_discs{};
    std::int64_t total_disc_difference{};
    std::size_t turns{};
    std::size_t ai_calls{};
    std::size_t invalid_move_attempts{};
    std::size_t turns_with_invalid_attempts{};
    std::size_t max_invalid_attempts_in_turn{};
    double total_ai_think_us{};
    double max_ai_think_us{};

    std::uint64_t total_nodes{};
    std::uint64_t total_simulations{};
    std::size_t max_depth{};
    double total_search_effort{};
    std::size_t node_reports{};
    std::size_t simulation_reports{};
    std::size_t depth_reports{};
    std::size_t search_effort_reports{};

    HeadlessAIMetrics black_ai_metrics;
    HeadlessAIMetrics white_ai_metrics;

    std::vector<std::size_t> invalid_attempt_histogram;
};

[[nodiscard]] HeadlessSummary run_games(
    const HeadlessConfig& config,
    AIPackage black,
    AIPackage white,
    std::ostream* dataset_output = nullptr,
    std::ostream* board_state_output = nullptr,
    std::ostream* game_aux_output = nullptr);

[[nodiscard]] HeadlessSummary run_random_games(
    const HeadlessConfig& config,
    std::ostream* dataset_output = nullptr,
    std::ostream* board_state_output = nullptr,
    std::ostream* game_aux_output = nullptr);

}  // namespace kadoka::othello
