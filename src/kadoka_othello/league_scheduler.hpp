#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "kadoka_othello/league.hpp"
#include "kadoka_othello/league_registry.hpp"

namespace kadoka::othello {

struct LeagueRegistryPairing {
    std::size_t first_entry{};
    std::size_t second_entry{};
};

[[nodiscard]] std::vector<LeagueRegistryPairing>
schedule_round_robin(
    const LeagueRegistry& registry,
    std::size_t board_size);

[[nodiscard]] std::vector<LeagueRegistryPairing>
schedule_random_matches(
    const LeagueRegistry& registry,
    std::size_t board_size,
    std::size_t pair_count,
    std::uint64_t seed);

[[nodiscard]] std::vector<LeagueRegistryPairing>
schedule_rating_band(
    const LeagueRegistry& registry,
    std::size_t board_size,
    std::size_t pair_count,
    double max_rating_gap,
    std::uint64_t seed);

[[nodiscard]] std::vector<LeagueRegistryPairing>
schedule_candidate_champion(
    const LeagueRegistry& registry,
    std::size_t board_size);

[[nodiscard]] std::vector<LeagueRegistryPairing>
schedule_candidate_hall_of_fame(
    const LeagueRegistry& registry,
    std::size_t board_size);

/*
{
  "責務": { "schedule_champion_hall_of_fame": "現チャンピオンと固定の履歴参加者（Hall of Fame）の組を作る。回帰の自動実行に使う（#197）" },
  "処理": [
    "同じ盤面の Champion 役と HallOfFame 役の全組を作る。組は {Champion, HallOfFame} の順",
    "Champion が無い、または HallOfFame が無い時は、回帰を空の結果で通さないため例外にする"
  ],
  "引数": {
    "registry": "参加者の Registry",
    "board_size": "盤面の一辺（6・8・10）"
  },
  "戻り値": "組の一覧。first が Champion、second が HallOfFame",
  "エラー": "盤面が 6・8・10 以外、または Champion か HallOfFame が無い時は std::invalid_argument"
}
*/
[[nodiscard]] std::vector<LeagueRegistryPairing>
schedule_champion_hall_of_fame(
    const LeagueRegistry& registry,
    std::size_t board_size);

[[nodiscard]] LeagueRunResult run_registry_schedule(
    LeagueRegistry& registry,
    std::size_t board_size,
    const std::vector<LeagueRegistryPairing>& pairings,
    const LeagueRunConfig& config,
    const LeagueRunOutputs& outputs = {});

}  // namespace kadoka::othello
