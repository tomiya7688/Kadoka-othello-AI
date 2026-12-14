#include "kadoka_othello/league_regression.hpp"

#include <algorithm>
#include <iomanip>
#include <map>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::othello {
namespace {

/*
{
  "責務": { "escape_json_string": "JSON の文字列に入れるため、引用符と制御文字を退避する（#197）" },
  "引数": { "value": "退避する文字列" },
  "戻り値": { "string": "前後の引用符を含まない、退避済みの文字列" }
}
*/
std::string escape_json_string(const std::string& value) {
    std::string escaped;
    escaped.reserve(value.size());
    for (const char ch : value) {
        switch (ch) {
        case '\\':
            escaped += "\\\\";
            break;
        case '"':
            escaped += "\\\"";
            break;
        case '\n':
            escaped += "\\n";
            break;
        case '\r':
            escaped += "\\r";
            break;
        case '\t':
            escaped += "\\t";
            break;
        default:
            escaped += ch;
            break;
        }
    }
    return escaped;
}

/*
{
  "責務": { "participant_id_of": "Registry の index から参加者 ID を取る（#197）" },
  "引数": {
    "registry": "参照する Registry",
    "index": "Registry の index"
  },
  "戻り値": "参加者 ID",
  "エラー": "index が範囲外の時は std::invalid_argument"
}
*/
const std::string& participant_id_of(const LeagueRegistry& registry, std::size_t index) {
    const auto& entries = registry.entries();
    if (index >= entries.size()) {
        throw std::invalid_argument("regression pairing references invalid entry index");
    }
    return entries[index].participant.participant_id;
}

} // namespace

LeagueRegressionReport build_league_regression_report(const LeagueRegistry& registry, std::size_t board_size,
                                                      const std::vector<LeagueRegistryPairing>& pairings,
                                                      const LeagueRunResult& result) {
    LeagueRegressionReport report;
    report.board_size = board_size;
    report.rating_pool = rating_pool_key_text(RatingPoolKey{board_size});

    // 組の行を先に作り、対局が無い組も 0 件の行として残す
    std::map<std::pair<std::string, std::string>, std::size_t> row_of;
    for (const LeagueRegistryPairing pairing : pairings) {
        const auto& entries = registry.entries();
        if (pairing.first_entry >= entries.size() || pairing.second_entry >= entries.size()) {
            throw std::invalid_argument("regression pairing references invalid entry index");
        }
        LeagueRegressionRow row;
        row.champion_participant_id = participant_id_of(registry, pairing.first_entry);
        row.opponent_participant_id = participant_id_of(registry, pairing.second_entry);
        row.opponent_checkpoint_id = entries[pairing.second_entry].checkpoint_id;
        const auto key = std::make_pair(row.champion_participant_id, row.opponent_participant_id);
        if (row_of.find(key) != row_of.end())
            continue;
        row_of.emplace(key, report.rows.size());
        report.rows.push_back(std::move(row));
    }

    for (const LeagueGameRecord& game : result.games) {
        // 組の向きに関わらず、チャンピオン側と履歴側を見分ける
        std::size_t row_index = 0;
        bool champion_is_black = false;
        bool found = false;
        for (const auto& [key, index] : row_of) {
            if (game.black_participant_id == key.first && game.white_participant_id == key.second) {
                row_index = index;
                champion_is_black = true;
                found = true;
                break;
            }
            if (game.white_participant_id == key.first && game.black_participant_id == key.second) {
                row_index = index;
                champion_is_black = false;
                found = true;
                break;
            }
        }
        if (!found) {
            throw std::runtime_error("regression game does not belong to any scheduled pairing");
        }

        LeagueRegressionRow& row = report.rows[row_index];
        ++row.games;
        const bool black_won = game.outcome == LeagueGameOutcome::BlackWin;
        const bool white_won = game.outcome == LeagueGameOutcome::WhiteWin;
        if (game.outcome == LeagueGameOutcome::Draw) {
            ++row.draws;
        } else if ((black_won && champion_is_black) || (white_won && !champion_is_black)) {
            ++row.wins;
        } else {
            ++row.losses;
        }

        // 失敗は負けた側に帰属させる。Unknown（v1 の記録）は数えない
        const bool failed =
            game.failure_reason != LeagueFailureReason::None && game.failure_reason != LeagueFailureReason::Unknown;
        if (failed && game.outcome != LeagueGameOutcome::Draw) {
            const bool champion_lost = black_won != champion_is_black;
            if (champion_lost) {
                ++row.champion_failures;
            } else {
                ++row.opponent_failures;
            }
        }
    }

    for (LeagueRegressionRow& row : report.rows) {
        if (row.games != row.wins + row.losses + row.draws) {
            throw std::runtime_error("regression W/L/D count must equal games");
        }
        row.score = row.games == 0 ? 0.0
                                   : (static_cast<double>(row.wins) + 0.5 * static_cast<double>(row.draws)) /
                                         static_cast<double>(row.games);
    }

    // 出力の順を固定する。組の順ではなく ID の順にする
    std::sort(report.rows.begin(), report.rows.end(),
              [](const LeagueRegressionRow& lhs, const LeagueRegressionRow& rhs) {
                  if (lhs.champion_participant_id != rhs.champion_participant_id) {
                      return lhs.champion_participant_id < rhs.champion_participant_id;
                  }
                  return lhs.opponent_participant_id < rhs.opponent_participant_id;
              });
    return report;
}

void write_league_regression_json(const LeagueRegressionReport& report, std::ostream& output) {
    std::ostringstream out;
    out << "{\"format\":\"" << kLeagueRegressionFormat << "\"" << ",\"board_size\":" << report.board_size
        << ",\"rating_pool\":\"" << escape_json_string(report.rating_pool) << "\"" << ",\"rows\":[";
    out << std::fixed << std::setprecision(6);
    for (std::size_t i = 0; i < report.rows.size(); ++i) {
        const LeagueRegressionRow& row = report.rows[i];
        if (i != 0)
            out << ",";
        out << "{\"champion_participant_id\":\"" << escape_json_string(row.champion_participant_id) << "\""
            << ",\"opponent_participant_id\":\"" << escape_json_string(row.opponent_participant_id) << "\""
            << ",\"opponent_checkpoint_id\":\"" << escape_json_string(row.opponent_checkpoint_id) << "\""
            << ",\"games\":" << row.games << ",\"wins\":" << row.wins << ",\"losses\":" << row.losses
            << ",\"draws\":" << row.draws << ",\"score\":" << row.score
            << ",\"champion_failures\":" << row.champion_failures << ",\"opponent_failures\":" << row.opponent_failures
            << "}";
    }
    out << "]}\n";
    output << out.str();
}

void require_league_registry_complete(const LeagueRegistryLoadResult& loaded) {
    if (loaded.unavailable.empty())
        return;

    std::string message = "league registry has unavailable entries; regression was not started:";
    for (const LeagueRegistryUnavailable& item : loaded.unavailable) {
        message += " [line " + std::to_string(item.line_number);
        if (!item.participant_id.empty()) {
            message += " " + item.participant_id;
        }
        message += ": " + item.reason + "]";
    }
    throw std::runtime_error(message);
}

} // namespace kadoka::othello
