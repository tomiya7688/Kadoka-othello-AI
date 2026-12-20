#include "kadoka_othello/league_scheduler.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <stdexcept>
#include <unordered_map>
#include <string_view>
#include <utility>

namespace kadoka::othello {
namespace {

/*
{
  "責務": { "in_schedule_group": "参加者が、指定の盤面と時間制御プロファイルの schedule に入るかを判定する（#193）" },
  "処理": [
    "盤面サイズが一致し、時間制御プロファイルが一致する時だけ true にする",
    "時間制御は文字列の完全一致で比べる。空文字は未指定を表す同じ値として扱う"
  ],
  "引数": {
    "entry": "判定する Registry エントリ",
    "board_size": "対象の盤面の一辺",
    "time_profile": "対象の時間制御プロファイル。空は未指定"
  },
  "戻り値": "同じ schedule の組に入るなら true"
}
*/
bool in_schedule_group(
    const LeagueRegistryEntry& entry,
    std::size_t board_size,
    std::string_view time_profile) {
    return entry.participant.config.board_size == board_size &&
           entry.participant.config.time_profile == time_profile;
}

/*
{
  "責務": { "eligible_entries": "盤面と時間制御が一致する Registry の参加者の添字を、登録順に集める（#193）" },
  "引数": {
    "registry": "参加者の Registry",
    "board_size": "対象の盤面の一辺",
    "time_profile": "対象の時間制御プロファイル。空は未指定"
  },
  "戻り値": "対象の参加者の添字の一覧"
}
*/
std::vector<std::size_t> eligible_entries(
    const LeagueRegistry& registry,
    std::size_t board_size,
    std::string_view time_profile) {
    std::vector<std::size_t> indexes;
    const auto& entries = registry.entries();
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (in_schedule_group(entries[i], board_size, time_profile)) {
            indexes.push_back(i);
        }
    }
    return indexes;
}

std::vector<LeagueRegistryPairing> all_pairs(
    const std::vector<std::size_t>& indexes) {
    std::vector<LeagueRegistryPairing> pairs;
    for (std::size_t first = 0; first < indexes.size(); ++first) {
        for (std::size_t second = first + 1; second < indexes.size(); ++second) {
            pairs.push_back({indexes[first], indexes[second]});
        }
    }
    return pairs;
}

/*
{
  "責務": { "repeat_shuffled_pairs": "対局の組を seed に従って並べ替えて繰り返し、指定の対局数の予定を作る" },
  "処理": [
    "組を Fisher-Yates で並べ替え、予定の末尾まで順に積む",
    "並べ替えは mt19937_64 の出力の剰余で決め、処理系の std::shuffle に依らない"
  ],
  "引数": {
    "pairs": "対局の組（空であってはならない）",
    "pair_count": "作る対局数（1 以上）",
    "seed": "並べ替えの seed（0 は 1 として扱う）"
  },
  "戻り値": { "vector<LeagueRegistryPairing>": "pair_count 件の対局予定" },
  "エラー": {
    "std::invalid_argument": "pair_count が 0、または pairs が空の時"
  }
}
*/
std::vector<LeagueRegistryPairing> repeat_shuffled_pairs(
    std::vector<LeagueRegistryPairing> pairs,
    std::size_t pair_count,
    std::uint64_t seed) {
    if (pair_count == 0) {
        throw std::invalid_argument("pair_count must be greater than zero");
    }
    if (pairs.empty()) {
        throw std::invalid_argument("no eligible league pairings");
    }

    std::mt19937_64 rng(seed == 0 ? 1 : seed);
    std::vector<LeagueRegistryPairing> schedule;
    schedule.reserve(pair_count);
    while (schedule.size() < pair_count) {
        // Fisher-Yates で並べ替える。std::shuffle は処理系で結果が違い、Windows と POSIX で League の対局順が食い違うため使わない
        for (std::size_t i = pairs.size() - 1; i > 0; --i) {
            const std::size_t j = static_cast<std::size_t>(rng() % (i + 1));
            std::swap(pairs[i], pairs[j]);
        }
        for (const LeagueRegistryPairing pair : pairs) {
            schedule.push_back(pair);
            if (schedule.size() == pair_count) break;
        }
    }
    return schedule;
}

void require_board_size(std::size_t board_size) {
    if (board_size != 6 && board_size != 8 && board_size != 10) {
        throw std::invalid_argument("league board size must be 6, 8 or 10");
    }
}

}  // namespace

std::vector<LeagueRegistryPairing> schedule_round_robin(
    const LeagueRegistry& registry,
    std::size_t board_size,
    std::string_view time_profile) {
    require_board_size(board_size);
    const std::vector<std::size_t> indexes =
        eligible_entries(registry, board_size, time_profile);
    if (indexes.size() < 2) {
        throw std::invalid_argument(
            "round-robin requires at least two participants");
    }
    return all_pairs(indexes);
}

std::vector<LeagueRegistryPairing> schedule_random_matches(
    const LeagueRegistry& registry,
    std::size_t board_size,
    std::size_t pair_count,
    std::uint64_t seed,
    std::string_view time_profile) {
    require_board_size(board_size);
    const std::vector<std::size_t> indexes =
        eligible_entries(registry, board_size, time_profile);
    if (indexes.size() < 2) {
        throw std::invalid_argument(
            "random scheduler requires at least two participants");
    }
    return repeat_shuffled_pairs(
        all_pairs(indexes),
        pair_count,
        seed);
}

std::vector<LeagueRegistryPairing> schedule_rating_band(
    const LeagueRegistry& registry,
    std::size_t board_size,
    std::size_t pair_count,
    double max_rating_gap,
    std::uint64_t seed,
    std::string_view time_profile) {
    require_board_size(board_size);
    if (!std::isfinite(max_rating_gap) || max_rating_gap < 0.0) {
        throw std::invalid_argument(
            "max_rating_gap must be finite and non-negative");
    }

    const auto& entries = registry.entries();
    const std::vector<std::size_t> indexes =
        eligible_entries(registry, board_size, time_profile);
    std::vector<LeagueRegistryPairing> pairs;
    for (std::size_t first = 0; first < indexes.size(); ++first) {
        for (std::size_t second = first + 1;
             second < indexes.size();
             ++second) {
            const std::size_t lhs = indexes[first];
            const std::size_t rhs = indexes[second];
            if (std::abs(
                    entries[lhs].rating.rating -
                    entries[rhs].rating.rating) <= max_rating_gap) {
                pairs.push_back({lhs, rhs});
            }
        }
    }
    return repeat_shuffled_pairs(
        std::move(pairs),
        pair_count,
        seed);
}

std::vector<LeagueRegistryPairing> schedule_candidate_champion(
    const LeagueRegistry& registry,
    std::size_t board_size,
    std::string_view time_profile) {
    require_board_size(board_size);
    const auto& entries = registry.entries();
    std::vector<LeagueRegistryPairing> pairs;
    for (std::size_t candidate = 0;
         candidate < entries.size();
         ++candidate) {
        if (!in_schedule_group(entries[candidate], board_size, time_profile) ||
            entries[candidate].role != LeagueParticipantRole::Candidate) {
            continue;
        }
        for (std::size_t champion = 0;
             champion < entries.size();
             ++champion) {
            if (!in_schedule_group(entries[champion], board_size, time_profile) ||
                entries[champion].role != LeagueParticipantRole::Champion) {
                continue;
            }
            pairs.push_back({candidate, champion});
        }
    }
    if (pairs.empty()) {
        throw std::invalid_argument(
            "candidate/champion scheduler found no eligible pair");
    }
    return pairs;
}

std::vector<LeagueRegistryPairing> schedule_candidate_hall_of_fame(
    const LeagueRegistry& registry,
    std::size_t board_size,
    std::string_view time_profile) {
    require_board_size(board_size);
    const auto& entries = registry.entries();
    std::vector<LeagueRegistryPairing> pairs;
    for (std::size_t candidate = 0;
         candidate < entries.size();
         ++candidate) {
        if (!in_schedule_group(entries[candidate], board_size, time_profile) ||
            entries[candidate].role != LeagueParticipantRole::Candidate) {
            continue;
        }
        for (std::size_t historical = 0;
             historical < entries.size();
             ++historical) {
            if (!in_schedule_group(entries[historical], board_size, time_profile) ||
                entries[historical].role != LeagueParticipantRole::HallOfFame) {
                continue;
            }
            pairs.push_back({candidate, historical});
        }
    }
    if (pairs.empty()) {
        throw std::invalid_argument(
            "candidate/Hall-of-Fame scheduler found no eligible pair");
    }
    return pairs;
}

std::vector<LeagueRegistryPairing> schedule_champion_hall_of_fame(
    const LeagueRegistry& registry,
    std::size_t board_size,
    std::string_view time_profile) {
    require_board_size(board_size);
    const auto& entries = registry.entries();
    std::vector<LeagueRegistryPairing> pairs;
    bool has_champion = false;
    bool has_hall_of_fame = false;
    for (std::size_t champion = 0; champion < entries.size(); ++champion) {
        if (!in_schedule_group(entries[champion], board_size, time_profile) ||
            entries[champion].role != LeagueParticipantRole::Champion) {
            continue;
        }
        has_champion = true;
        for (std::size_t historical = 0;
             historical < entries.size();
             ++historical) {
            if (!in_schedule_group(entries[historical], board_size, time_profile) ||
                entries[historical].role != LeagueParticipantRole::HallOfFame) {
                continue;
            }
            has_hall_of_fame = true;
            pairs.push_back({champion, historical});
        }
    }
    if (!has_champion) {
        throw std::invalid_argument(
            "champion/Hall-of-Fame regression requires a champion");
    }
    if (!has_hall_of_fame) {
        throw std::invalid_argument(
            "champion/Hall-of-Fame regression requires a Hall-of-Fame participant");
    }
    return pairs;
}

LeagueRunResult run_registry_schedule(
    LeagueRegistry& registry,
    std::size_t board_size,
    const std::vector<LeagueRegistryPairing>& pairings,
    const LeagueRunConfig& config,
    const LeagueRunOutputs& outputs) {
    require_board_size(board_size);
    if (pairings.empty()) {
        throw std::invalid_argument(
            "registry schedule must contain at least one pairing");
    }

    const auto& entries = registry.entries();
    std::vector<std::size_t> registry_indexes;
    std::unordered_map<std::size_t, std::size_t> local_index;
    // 1回の schedule は時間制御が一つだけ。最初に見た値と比べる（#193）
    std::string schedule_time_profile;
    bool has_schedule_time_profile = false;
    // 同じ schedule（同じ pool）で強制される時間制御は全員同じ。最初の参加者と比べる
    const LeagueParticipant* first_participant = nullptr;

    auto add_entry = [&](std::size_t registry_index) {
        if (registry_index >= entries.size()) {
            throw std::invalid_argument(
                "registry schedule references invalid entry index");
        }
        if (entries[registry_index].participant.config.board_size !=
            board_size) {
            throw std::invalid_argument(
                "registry schedule mixes board sizes");
        }
        const std::string& profile =
            entries[registry_index].participant.config.time_profile;
        if (!has_schedule_time_profile) {
            schedule_time_profile = profile;
            has_schedule_time_profile = true;
        } else if (profile != schedule_time_profile) {
            throw std::invalid_argument(
                "registry schedule mixes time profiles");
        }
        const LeagueParticipant& current = entries[registry_index].participant;
        require_time_profile_matches_control(current, first_participant);
        if (first_participant == nullptr) first_participant = &current;
        if (local_index.find(registry_index) != local_index.end()) return;
        const std::size_t local = registry_indexes.size();
        registry_indexes.push_back(registry_index);
        local_index.emplace(registry_index, local);
    };

    for (const LeagueRegistryPairing pairing : pairings) {
        if (pairing.first_entry == pairing.second_entry) {
            throw std::invalid_argument(
                "registry schedule cannot pair participant with itself");
        }
        add_entry(pairing.first_entry);
        add_entry(pairing.second_entry);
    }

    std::vector<LeagueParticipant> participants;
    std::vector<LeagueRating> ratings;
    participants.reserve(registry_indexes.size());
    ratings.reserve(registry_indexes.size());
    for (const std::size_t registry_index : registry_indexes) {
        participants.push_back(entries[registry_index].participant);
        ratings.push_back(entries[registry_index].rating);
    }

    std::vector<LeaguePairing> local_pairings;
    local_pairings.reserve(pairings.size());
    for (const LeagueRegistryPairing pairing : pairings) {
        local_pairings.push_back({
            local_index.at(pairing.first_entry),
            local_index.at(pairing.second_entry),
        });
    }

    LeagueRunResult result = run_league_schedule(
        participants,
        ratings,
        local_pairings,
        config,
        outputs);
    registry.apply_run_result(result);
    return result;
}

}  // namespace kadoka::othello
