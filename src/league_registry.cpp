#include "kadoka_othello/league_registry.hpp"

#include <algorithm>
#include <cctype>
#include <exception>
#include <iomanip>
#include <istream>
#include <map>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::othello {
namespace {

std::string escape_json(std::string_view value) {
    std::string escaped;
    escaped.reserve(value.size() + 8);
    for (const char ch : value) {
        switch (ch) {
            case '\\': escaped += "\\\\"; break;
            case '"': escaped += "\\\""; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default: escaped += ch; break;
        }
    }
    return escaped;
}

std::size_t find_value_start(
    std::string_view json,
    std::string_view key) {
    const std::string token = "\"" + std::string(key) + "\"";
    std::size_t search_from = 0;
    while (true) {
        const std::size_t key_pos = json.find(token, search_from);
        if (key_pos == std::string_view::npos) {
            throw std::invalid_argument(
                "league registry missing field: " +
                std::string(key));
        }

        std::size_t colon = key_pos + token.size();
        while (colon < json.size() &&
               std::isspace(static_cast<unsigned char>(json[colon]))) {
            ++colon;
        }
        if (colon < json.size() && json[colon] == ':') {
            std::size_t pos = colon + 1;
            while (pos < json.size() &&
                   std::isspace(static_cast<unsigned char>(json[pos]))) {
                ++pos;
            }
            return pos;
        }
        search_from = key_pos + token.size();
    }
}

std::string parse_string_at(
    std::string_view json,
    std::size_t pos) {
    if (pos >= json.size() || json[pos] != '"') {
        throw std::invalid_argument(
            "league registry expected string");
    }

    std::string result;
    for (++pos; pos < json.size(); ++pos) {
        const char ch = json[pos];
        if (ch == '"') return result;
        if (ch != '\\') {
            result += ch;
            continue;
        }
        if (++pos >= json.size()) {
            throw std::invalid_argument(
                "league registry unterminated escape");
        }
        switch (json[pos]) {
            case '\\': result += '\\'; break;
            case '"': result += '"'; break;
            case 'n': result += '\n'; break;
            case 'r': result += '\r'; break;
            case 't': result += '\t'; break;
            default:
                throw std::invalid_argument(
                    "league registry unsupported JSON escape");
        }
    }
    throw std::invalid_argument(
        "league registry unterminated string");
}

std::string read_string(
    std::string_view json,
    std::string_view key) {
    return parse_string_at(json, find_value_start(json, key));
}

/*
{
  "責務": { "read_optional_string": "任意項目を読む。項目が無い古い registry は空文字として扱う（#193）" },
  "引数": { "json": "registry の1行", "key": "項目名" },
  "戻り値": "項目の文字列。項目が無ければ空文字",
  "エラー": "項目があるのに値が壊れている時は read_string と同じ例外"
}
*/
std::string read_optional_string(
    std::string_view json,
    std::string_view key) {
    const std::string token = "\"" + std::string(key) + "\"";
    if (json.find(token) == std::string_view::npos) {
        return {};
    }
    return read_string(json, key);
}

std::uint64_t read_uint(
    std::string_view json,
    std::string_view key) {
    std::size_t pos = find_value_start(json, key);
    const std::size_t begin = pos;
    while (pos < json.size() &&
           std::isdigit(static_cast<unsigned char>(json[pos]))) {
        ++pos;
    }
    if (pos == begin) {
        throw std::invalid_argument(
            "league registry expected unsigned integer: " +
            std::string(key));
    }
    return std::stoull(std::string(json.substr(begin, pos - begin)));
}

double read_double(
    std::string_view json,
    std::string_view key) {
    std::size_t pos = find_value_start(json, key);
    const std::size_t begin = pos;
    while (pos < json.size()) {
        const char ch = json[pos];
        if (!(std::isdigit(static_cast<unsigned char>(ch)) ||
              ch == '-' || ch == '+' || ch == '.' ||
              ch == 'e' || ch == 'E')) {
            break;
        }
        ++pos;
    }
    if (pos == begin) {
        throw std::invalid_argument(
            "league registry expected number: " +
            std::string(key));
    }
    return std::stod(std::string(json.substr(begin, pos - begin)));
}

void validate_entry(const LeagueRegistryEntry& entry) {
    if (entry.participant.participant_id.empty()) {
        throw std::invalid_argument(
            "league registry participant_id must not be empty");
    }
    if (entry.participant.config.manifest_path.empty()) {
        throw std::invalid_argument(
            "league registry manifest_path must not be empty");
    }
    if (entry.participant.config.board_size != 6 &&
        entry.participant.config.board_size != 8 &&
        entry.participant.config.board_size != 10) {
        throw std::invalid_argument(
            "league registry board_size must be 6, 8 or 10");
    }
    if (!std::isfinite(entry.rating.rating) ||
        !std::isfinite(entry.rating.deviation) ||
        entry.rating.deviation <= 0.0) {
        throw std::invalid_argument(
            "league registry rating deviation must be positive and finite");
    }
    if (!std::isfinite(entry.rating.volatility) ||
        entry.rating.volatility <= 0.0) {
        throw std::invalid_argument(
            "league registry rating volatility must be positive and finite");
    }
    if (entry.rating.wins +
            entry.rating.losses +
            entry.rating.draws !=
        entry.rating.games) {
        throw std::invalid_argument(
            "league registry W/L/D count must equal games");
    }
}

}  // namespace

const char* league_participant_role_name(
    LeagueParticipantRole role) noexcept {
    switch (role) {
        case LeagueParticipantRole::Standard:
            return "standard";
        case LeagueParticipantRole::Champion:
            return "champion";
        case LeagueParticipantRole::Candidate:
            return "candidate";
        case LeagueParticipantRole::HallOfFame:
            return "hall_of_fame";
    }
    return "unknown";
}

LeagueParticipantRole parse_league_participant_role(
    std::string_view value) {
    if (value == "standard") {
        return LeagueParticipantRole::Standard;
    }
    if (value == "champion") {
        return LeagueParticipantRole::Champion;
    }
    if (value == "candidate") {
        return LeagueParticipantRole::Candidate;
    }
    if (value == "hall_of_fame") {
        return LeagueParticipantRole::HallOfFame;
    }
    throw std::invalid_argument(
        "unknown league participant role: " +
        std::string(value));
}

void LeagueRegistry::register_entry(
    LeagueRegistryEntry entry) {
    validate_entry(entry);
    if (find(entry.participant.participant_id) != nullptr) {
        throw std::invalid_argument(
            "duplicate league participant_id: " +
            entry.participant.participant_id);
    }
    entries_.push_back(std::move(entry));
}

const LeagueRegistryEntry* LeagueRegistry::find(
    const std::string& participant_id) const noexcept {
    for (const auto& entry : entries_) {
        if (entry.participant.participant_id ==
            participant_id) {
            return &entry;
        }
    }
    return nullptr;
}

/*
{
  "責務": { "find_entry": "内部の登録簿から参加者を探し、変更可能な参照を返す。外へは出さない（#58）" },
  "処理": [
    "participant_id が一致する最初のエントリを線形に探す",
    "見つからなければ nullptr を返す"
  ],
  "引数": { "participant_id": "探す参加者 ID" },
  "戻り値": "見つかったエントリへの参照。無ければ nullptr",
  "副作用": { "entries_": "返した参照を通してのみ変更されうる。呼び出し元は本クラスのメンバ関数に限る" }
}
*/
LeagueRegistryEntry* LeagueRegistry::find_entry(
    const std::string& participant_id) noexcept {
    for (auto& entry : entries_) {
        if (entry.participant.participant_id ==
            participant_id) {
            return &entry;
        }
    }
    return nullptr;
}

/*
{
  "責務": { "entries": "登録順の参加者の一覧を読み取り専用で返す。変更は set_role・set_rating などの関数に限る（#58）" },
  "処理": ["内部の登録簿への const 参照を返す"],
  "戻り値": "登録簿への const 参照。挿入・削除・並べ替えはできない",
  "補足": ["例外を投げない"]
}
*/
const std::vector<LeagueRegistryEntry>&
LeagueRegistry::entries() const noexcept {
    return entries_;
}

/*
{
  "責務": { "set_role": "登録済みの参加者の役割を検査付きで変える（#58）" },
  "処理": [
    "participant_id に一致する参加者を探し、無ければ例外にする",
    "役割を書き換える。役割には他の不変条件が無いため、検査は存在確認だけ"
  ],
  "引数": {
    "participant_id": "役割を変える参加者 ID",
    "role": "新しい役割"
  },
  "副作用": { "entries_": "対象参加者の role を書き換える" },
  "エラー": { "std::invalid_argument": "participant_id の参加者が登録簿に無い" },
  "補足": ["Champion の役割の一括変更は、呼び出し側が既存の set_league_roles で行う"]
}
*/
void LeagueRegistry::set_role(
    const std::string& participant_id,
    LeagueParticipantRole role) {
    LeagueRegistryEntry* entry = find_entry(participant_id);
    if (entry == nullptr) {
        throw std::invalid_argument(
            "participant missing while changing League role: " +
            participant_id);
    }
    entry->role = role;
}

/*
{
  "責務": { "set_rating": "登録済みの参加者の Rating を、登録と同じ検査を通して変える（#58）" },
  "処理": [
    "participant_id に一致する参加者を探し、無ければ例外にする",
    "複製を作り、新しい Rating を入れて validate_entry で検査する",
    "検査が通った時だけ、登録簿の参加者に反映する"
  ],
  "引数": {
    "participant_id": "Rating を変える参加者 ID",
    "rating": "新しい Rating（rating・RD・volatility・対局数・勝ち・負け・引き分け）"
  },
  "副作用": { "entries_": "検査が通った時だけ対象参加者の rating を書き換える" },
  "エラー": {
    "std::invalid_argument": "参加者が無い、または Rating が検査に通らない（RD・volatility が正の有限値でない、W/L/D と games が一致しない）"
  },
  "補足": ["検査に通らない時は何も変えない（失敗時も登録簿は元のまま）"]
}
*/
void LeagueRegistry::set_rating(
    const std::string& participant_id,
    const LeagueRating& rating) {
    LeagueRegistryEntry* entry = find_entry(participant_id);
    if (entry == nullptr) {
        throw std::invalid_argument(
            "participant missing while changing League rating: " +
            participant_id);
    }
    // 検査は複製に対して行い、通った時だけ反映する
    LeagueRegistryEntry candidate = *entry;
    candidate.rating = rating;
    validate_entry(candidate);
    entry->rating = rating;
}

/*
{
  "責務": { "apply_run_result": "対局結果の各参加者の Rating を登録簿へ反映する（#195）" },
  "処理": [
    "結果の表の各参加者が登録簿にあるかを先に確認する",
    "ある参加者の Rating を set_rating で検査付きに書き換える"
  ],
  "引数": { "result": "対局の結果。表に参加者ごとの Rating を持つ" },
  "副作用": { "entries_": "表の参加者の rating を書き換える" },
  "エラー": { "std::invalid_argument": "表に登録簿に無い参加者がある。また Rating が検査に通らない" }
}
*/
void LeagueRegistry::apply_run_result(
    const LeagueRunResult& result) {
    for (const auto& table_entry : result.table) {
        if (find(table_entry.participant.participant_id) == nullptr) {
            throw std::invalid_argument(
                "league result contains participant missing from registry: " +
                table_entry.participant.participant_id);
        }
        set_rating(table_entry.participant.participant_id,
                   table_entry.rating);
    }
}

std::string league_registry_entry_to_json(
    const LeagueRegistryEntry& entry) {
    validate_entry(entry);

    std::ostringstream out;
    out << "{\"format\":\"" << kLeagueRegistryFormat << "\""
        << ",\"participant_id\":\""
        << escape_json(entry.participant.participant_id) << "\""
        << ",\"role\":\""
        << league_participant_role_name(entry.role) << "\""
        << ",\"checkpoint_id\":\""
        << escape_json(entry.checkpoint_id) << "\""
        << ",\"manifest_path\":\""
        << escape_json(entry.participant.config.manifest_path) << "\""
        << ",\"board_size\":"
        << entry.participant.config.board_size
        << ",\"seed\":"
        << entry.participant.config.seed
        << ",\"config_hash\":\""
        << escape_json(entry.participant.config.config_hash) << "\"";
    // 未指定の時は項目を書かない（既存の registry の形式と同じ）
    if (!entry.participant.config.time_profile.empty()) {
        out << ",\"time_profile\":\""
            << escape_json(entry.participant.config.time_profile) << "\"";
    }
    out << ",\"rating\":" << std::setprecision(17)
        << entry.rating.rating
        << ",\"deviation\":" << std::setprecision(17)
        << entry.rating.deviation
        << ",\"volatility\":" << std::setprecision(17)
        << entry.rating.volatility
        << ",\"rating_algorithm\":\"" << kGlicko2Algorithm << "\""
        << ",\"games\":" << entry.rating.games
        << ",\"wins\":" << entry.rating.wins
        << ",\"losses\":" << entry.rating.losses
        << ",\"draws\":" << entry.rating.draws
        << '}';
    return out.str();
}

LeagueRegistryEntry parse_league_registry_entry_json(
    std::string_view json) {
    if (read_string(json, "format") !=
        kLeagueRegistryFormat) {
        throw std::invalid_argument(
            "unsupported league registry format");
    }

    LeagueParticipantConfig config;
    config.manifest_path =
        read_string(json, "manifest_path");
    config.board_size = static_cast<std::size_t>(
        read_uint(json, "board_size"));
    config.seed = read_uint(json, "seed");
    config.config_hash =
        read_string(json, "config_hash");
    config.time_profile = read_optional_string(json, "time_profile");

    LeagueRegistryEntry entry;
    entry.participant =
        load_league_participant(std::move(config));
    const std::string stored_participant_id =
        read_string(json, "participant_id");
    if (stored_participant_id !=
        entry.participant.participant_id) {
        throw std::invalid_argument(
            "league registry participant fingerprint no longer matches package/config: " +
            stored_participant_id);
    }

    entry.role = parse_league_participant_role(
        read_string(json, "role"));
    entry.checkpoint_id =
        read_string(json, "checkpoint_id");
    entry.rating.rating = read_double(json, "rating");
    entry.rating.deviation =
        read_double(json, "deviation");
    // #195 以前の行には volatility と rating_algorithm が無い。既定値として読む
    if (json.find("\"rating_algorithm\"") != std::string_view::npos) {
        if (read_string(json, "rating_algorithm") != kGlicko2Algorithm) {
            throw std::invalid_argument(
                "unsupported league registry rating_algorithm");
        }
    }
    entry.rating.volatility =
        json.find("\"volatility\"") != std::string_view::npos
            ? read_double(json, "volatility")
            : 0.06;
    entry.rating.games = static_cast<std::size_t>(
        read_uint(json, "games"));
    entry.rating.wins = static_cast<std::size_t>(
        read_uint(json, "wins"));
    entry.rating.losses = static_cast<std::size_t>(
        read_uint(json, "losses"));
    entry.rating.draws = static_cast<std::size_t>(
        read_uint(json, "draws"));

    validate_entry(entry);
    return entry;
}

void write_league_registry_jsonl(
    const LeagueRegistry& registry,
    std::ostream& output) {
    for (const auto& entry : registry.entries()) {
        output << league_registry_entry_to_json(entry)
               << '\n';
    }
}

LeagueRegistry read_league_registry_jsonl(
    std::istream& input) {
    LeagueRegistry registry;
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty()) continue;
        registry.register_entry(
            parse_league_registry_entry_json(line));
    }
    return registry;
}

LeagueRegistryLoadResult read_league_registry_jsonl_checked(
    std::istream& input) {
    LeagueRegistryLoadResult loaded;
    std::string line;
    std::size_t line_number = 0;
    while (std::getline(input, line)) {
        ++line_number;
        if (line.empty()) continue;
        try {
            loaded.registry.register_entry(
                parse_league_registry_entry_json(line));
        } catch (const std::exception& error) {
            // 読めない行も、読めた範囲の同一性と役割を添えて残す
            LeagueRegistryUnavailable unavailable;
            unavailable.line_number = line_number;
            unavailable.reason = error.what();
            try {
                unavailable.participant_id = read_string(line, "participant_id");
            } catch (const std::exception&) {
                // 同一性が読めない行は、空の ID のまま残す
            }
            try {
                unavailable.role = parse_league_participant_role(
                    read_string(line, "role"));
            } catch (const std::exception&) {
                // 役割が読めない行は、未設定のまま残す
            }
            loaded.unavailable.push_back(std::move(unavailable));
        }
    }
    return loaded;
}

/*
{
  "責務": { "league_rating_views": "Registry の参加者を盤面と時間制御ごとの表に分ける（#195）" },
  "処理": [
    "各参加者の盤面と時間制御から pool の文字列を作り、同じ pool の参加者を一つの表にまとめる",
    "表は盤面の昇順、同じ盤面は時間制御の文字列の昇順に並べる",
    "各表の行は rating の高い順に並べ、同点は participant_id の昇順にする"
  ],
  "引数": { "registry": "参加者の Registry" },
  "戻り値": "pool ごとの表の一覧。参加者が無ければ空",
  "エラー": "時間制御が英数字・._- 以外を含む時は std::invalid_argument（rating_pool_key_text と同じ）",
  "補足": ["読み取りだけで、Registry は変えない。表示の入口（CLI）は未追加"]
}
*/
std::vector<LeagueRatingView> league_rating_views(const LeagueRegistry& registry) {
    // 盤面と時間制御の組を、表の並び順の鍵にする
    std::map<std::pair<std::size_t, std::string>, LeagueRatingView> grouped;
    for (const LeagueRegistryEntry& entry : registry.entries()) {
        const LeagueParticipantConfig& config = entry.participant.config;
        const RatingPoolKey key{
            config.board_size, GameVariant::Standard, AIRole::Benchmark, 1, config.time_profile,
        };
        auto [it, inserted] = grouped.try_emplace(std::make_pair(config.board_size, config.time_profile));
        if (inserted) {
            it->second.board_size = config.board_size;
            it->second.time_profile = config.time_profile;
            it->second.pool = rating_pool_key_text(key);
        }
        LeagueRatingViewRow row;
        row.participant_id = entry.participant.participant_id;
        row.role = entry.role;
        row.rating = entry.rating;
        it->second.rows.push_back(std::move(row));
    }

    std::vector<LeagueRatingView> views;
    views.reserve(grouped.size());
    for (auto& group : grouped) {
        LeagueRatingView& view = group.second;
        // 高い rating を先に出す。同点は ID の昇順で、表示の順を毎回同じにする
        std::sort(view.rows.begin(), view.rows.end(), [](const LeagueRatingViewRow& a, const LeagueRatingViewRow& b) {
            if (a.rating.rating != b.rating.rating) {
                return a.rating.rating > b.rating.rating;
            }
            return a.participant_id < b.participant_id;
        });
        views.push_back(std::move(view));
    }
    return views;
}

/*
{
  "責務": { "write_league_rating_view_text": "Rating の表を、タブ区切りの文字で出力する（#195）" },
  "処理": [
    "1行目に見出し（pool と各列の名前）を書く",
    "各行を participant_id・役割・rating・RD・σ・対局数・勝ち・負け・引き分けの順に書く"
  ],
  "引数": {
    "view": "出力する表",
    "output": "出力先"
  },
  "副作用": { "output": "文字列を書き込む。入力の表は変えない" }
}
*/
void write_league_rating_view_text(const LeagueRatingView& view, std::ostream& output) {
    // 数値の桁は固定にせず、有効桁17で書く（既存の registry と同じ精度）
    output << "# pool=" << view.pool << "\n";
    output << "participant_id\trole\trating\tdeviation\tvolatility\tgames\twins\tlosses\tdraws\n";
    output << std::setprecision(17);
    for (const LeagueRatingViewRow& row : view.rows) {
        output << row.participant_id << '\t' << league_participant_role_name(row.role) << '\t' << row.rating.rating
               << '\t' << row.rating.deviation << '\t' << row.rating.volatility << '\t' << row.rating.games << '\t'
               << row.rating.wins << '\t' << row.rating.losses << '\t' << row.rating.draws << '\n';
    }
}

}  // namespace kadoka::othello
