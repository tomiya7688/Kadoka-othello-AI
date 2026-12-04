#pragma once

#include <cstddef>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/league.hpp"

namespace kadoka::othello {

inline constexpr const char* kLeagueRegistryFormat =
    "kadoka.league_registry.v1";

// Rating の計算方法の版（#195）。rating の再計算にはこの版の手順を使う
inline constexpr const char* kGlicko2Algorithm = "glicko2.v1";

enum class LeagueParticipantRole {
    Standard,
    Champion,
    Candidate,
    HallOfFame,
};

struct LeagueRegistryEntry {
    LeagueParticipant participant;
    LeagueRating rating;
    LeagueParticipantRole role{LeagueParticipantRole::Standard};

    // Optional human-readable checkpoint/generation identifier. Participant
    // identity still comes from package/config content fingerprinting.
    std::string checkpoint_id;
};

class LeagueRegistry {
public:
    void register_entry(LeagueRegistryEntry entry);

    [[nodiscard]] const LeagueRegistryEntry* find(
        const std::string& participant_id) const noexcept;
    [[nodiscard]] LeagueRegistryEntry* find(
        const std::string& participant_id) noexcept;

    [[nodiscard]] const std::vector<LeagueRegistryEntry>& entries()
        const noexcept;
    [[nodiscard]] std::vector<LeagueRegistryEntry>& entries() noexcept;

    void apply_run_result(const LeagueRunResult& result);

private:
    std::vector<LeagueRegistryEntry> entries_;
};

[[nodiscard]] const char* league_participant_role_name(
    LeagueParticipantRole role) noexcept;
[[nodiscard]] LeagueParticipantRole parse_league_participant_role(
    std::string_view value);

[[nodiscard]] std::string league_registry_entry_to_json(
    const LeagueRegistryEntry& entry);
[[nodiscard]] LeagueRegistryEntry parse_league_registry_entry_json(
    std::string_view json);

void write_league_registry_jsonl(
    const LeagueRegistry& registry,
    std::ostream& output);

[[nodiscard]] LeagueRegistry read_league_registry_jsonl(
    std::istream& input);

/*
{
  "責務": { "LeagueRegistryUnavailable": "読み込めなかった Registry の1行を表す。黙って捨てず、理由と一緒に残す（#197）" },
  "フィールド": {
    "line_number": "行番号（1 始まり）",
    "participant_id": "行から読めた参加者 ID。読めなければ空",
    "role": "行から読めた役割。読めなければ未設定",
    "reason": "読めなかった理由（manifest の欠落・fingerprint の不一致・形式の誤りなど）"
  },
  "補足": ["manifest を削除・差し替えた参加者はここに入る。読めない行があるRegistryは回帰を開始しない"]
}
*/
struct LeagueRegistryUnavailable {
    std::size_t line_number{};
    std::string participant_id;
    std::optional<LeagueParticipantRole> role;
    std::string reason;
};

/*
{
  "責務": { "LeagueRegistryLoadResult": "検査付きで読んだ Registry。読めた行と読めなかった行を分けて持つ（#197）" },
  "フィールド": {
    "registry": "読めた行だけから作った Registry",
    "unavailable": "読めなかった行の一覧。行番号の昇順"
  }
}
*/
struct LeagueRegistryLoadResult {
    LeagueRegistry registry;
    std::vector<LeagueRegistryUnavailable> unavailable;
};

/*
{
  "責務": { "read_league_registry_jsonl_checked": "Registry を1行ずつ読み、読めない行を捨てずに一覧にする（#197）" },
  "処理": [
    "空でない各行を parse_league_registry_entry_json で読む",
    "読めた行は register_entry で登録する。重複した participant_id も読めない行として扱う",
    "読めない行は、読めた範囲の participant_id・役割と理由を付けて unavailable に残す"
  ],
  "引数": { "input": "Registry の JSONL の入力" },
  "戻り値": { "LeagueRegistryLoadResult": "読めた Registry と、読めなかった行の一覧" },
  "補足": ["入力を書き換えない。読めない行があっても例外にせず、呼び出し側が扱いを決める"]
}
*/
[[nodiscard]] LeagueRegistryLoadResult read_league_registry_jsonl_checked(
    std::istream& input);

}  // namespace kadoka::othello
