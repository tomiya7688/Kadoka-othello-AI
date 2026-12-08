#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "kadoka_othello/league.hpp"
#include "kadoka_othello/league_registry.hpp"

namespace kadoka::othello {

struct LeagueRegistryPairing {
    std::size_t first_entry{};
    std::size_t second_entry{};
};

/*
{
  "責務": {
    "schedule_round_robin": "総当たりの組を作る。盤面と時間制御が一致する参加者だけを対象にする"
  },
  "引数": {
    "registry": "参加者の Registry",
    "board_size": "盤面の一辺（6・8・10）",
    "time_profile": "対象の時間制御プロファイル。省略時は未指定（空）の参加者を選ぶ（#193）"
  },
  "戻り値": "組の一覧（重複なし）",
  "エラー": "盤面が 6・8・10 以外、または対象が2人未満の時は std::invalid_argument"
}
*/
[[nodiscard]] std::vector<LeagueRegistryPairing>
schedule_round_robin(
    const LeagueRegistry& registry,
    std::size_t board_size,
    std::string_view time_profile = {});

/*
{
  "責務": {
    "schedule_random_matches": "盤面と時間制御が一致する参加者の組を、全組の一周を単位にして seed で並べる"
  },
  "引数": {
    "registry": "参加者の Registry",
    "board_size": "盤面の一辺（6・8・10）",
    "pair_count": "作る組の数",
    "seed": "並べ替えの seed",
    "time_profile": "対象の時間制御プロファイル。省略時は未指定（空）の参加者を選ぶ（#193）"
  },
  "戻り値": "組の一覧。周ごとに全組をちょうど一度ずつ含む",
  "エラー": "盤面が不正、対象が2人未満、pair_count が0の時は std::invalid_argument"
}
*/
[[nodiscard]] std::vector<LeagueRegistryPairing>
schedule_random_matches(
    const LeagueRegistry& registry,
    std::size_t board_size,
    std::size_t pair_count,
    std::uint64_t seed,
    std::string_view time_profile = {});

/*
{
  "責務": {
    "schedule_rating_band": "Rating の差が max_rating_gap 以内の組を、seed で並べる"
  },
  "引数": {
    "registry": "参加者の Registry",
    "board_size": "盤面の一辺（6・8・10）",
    "pair_count": "作る組の数",
    "max_rating_gap": "許す Rating の差（有限で0以上）",
    "seed": "並べ替えの seed",
    "time_profile": "対象の時間制御プロファイル。省略時は未指定（空）の参加者を選ぶ（#193）"
  },
  "戻り値": "組の一覧",
  "エラー": "盤面が不正、max_rating_gap が不正な時は std::invalid_argument"
}
*/
[[nodiscard]] std::vector<LeagueRegistryPairing>
schedule_rating_band(
    const LeagueRegistry& registry,
    std::size_t board_size,
    std::size_t pair_count,
    double max_rating_gap,
    std::uint64_t seed,
    std::string_view time_profile = {});

/*
{
  "責務": {
    "schedule_candidate_champion": "盤面と時間制御が一致する Candidate と Champion の全組を作る"
  },
  "引数": {
    "registry": "参加者の Registry",
    "board_size": "盤面の一辺（6・8・10）",
    "time_profile": "対象の時間制御プロファイル。省略時は未指定（空）の参加者を選ぶ（#193）"
  },
  "戻り値": "組の一覧。first が Candidate、second が Champion",
  "エラー": "組が無い時は std::invalid_argument"
}
*/
[[nodiscard]] std::vector<LeagueRegistryPairing>
schedule_candidate_champion(
    const LeagueRegistry& registry,
    std::size_t board_size,
    std::string_view time_profile = {});

/*
{
  "責務": {
    "schedule_candidate_hall_of_fame": "盤面と時間制御が一致する Candidate と Hall of Fame の全組を作る"
  },
  "引数": {
    "registry": "参加者の Registry",
    "board_size": "盤面の一辺（6・8・10）",
    "time_profile": "対象の時間制御プロファイル。省略時は未指定（空）の参加者を選ぶ（#193）"
  },
  "戻り値": "組の一覧。first が Candidate、second が Hall of Fame",
  "エラー": "組が無い時は std::invalid_argument"
}
*/
[[nodiscard]] std::vector<LeagueRegistryPairing>
schedule_candidate_hall_of_fame(
    const LeagueRegistry& registry,
    std::size_t board_size,
    std::string_view time_profile = {});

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
    std::size_t board_size,
    std::string_view time_profile = {});

/*
{
  "責務": {
    "run_registry_schedule": "Registry の参加者で schedule の対局を行い、結果を Registry に反映する（#193 で時間制御の混在を拒否）"
  },
  "処理": [
    "pairing に使う参加者の盤面と時間制御が全て同じことを確かめてから対局する",
    "時間制御が混ざる時は対局の前に拒否する"
  ],
  "エラー": "盤面が不正、pairing が空、自分自身との組、時間制御の混在の時は std::invalid_argument"
}
*/
[[nodiscard]] LeagueRunResult run_registry_schedule(
    LeagueRegistry& registry,
    std::size_t board_size,
    const std::vector<LeagueRegistryPairing>& pairings,
    const LeagueRunConfig& config,
    const LeagueRunOutputs& outputs = {});

}  // namespace kadoka::othello
