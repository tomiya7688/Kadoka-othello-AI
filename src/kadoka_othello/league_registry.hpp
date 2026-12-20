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

/*
{
  "責務": { "LeagueRegistry": "League の参加者の登録簿。登録・役割・Rating の変更を検査付きの関数に限り、内部の vector を外へ可変で渡さない（#58）" },
  "フィールド": {
    "entries_": "登録順の参加者の一覧。外からは読み取り専用の参照だけで見せる"
  },
  "処理": [
    "登録は register_entry で検査してから追加する",
    "役割と Rating の変更は set_role・set_rating で検査し、検査が通った時だけ反映する",
    "対局結果の反映は apply_run_result が set_rating を通して行う"
  ],
  "補足": [
    "entries() は const 参照のみ。挿入・削除・並べ替えは外からできない",
    "find は const のみ。既存の参加者を書き換える経路は set_role・set_rating に限る"
  ]
}
*/
class LeagueRegistry {
public:
    void register_entry(LeagueRegistryEntry entry);

    [[nodiscard]] const LeagueRegistryEntry* find(
        const std::string& participant_id) const noexcept;

    [[nodiscard]] const std::vector<LeagueRegistryEntry>& entries()
        const noexcept;

    void set_role(const std::string& participant_id,
                  LeagueParticipantRole role);
    void set_rating(const std::string& participant_id,
                    const LeagueRating& rating);

    void apply_run_result(const LeagueRunResult& result);

private:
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
    [[nodiscard]] LeagueRegistryEntry* find_entry(
        const std::string& participant_id) noexcept;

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

/*
{
  "責務": { "LeagueRatingViewRow": "Registry の1参加者の Rating を、表示用の1行として表す（#195）" },
  "フィールド": {
    "participant_id": "参加者 ID",
    "role": "参加者の役割",
    "rating": "Rating（rating・RD・volatility・対局数・勝ち・負け・引き分け）"
  }
}
*/
struct LeagueRatingViewRow {
    std::string participant_id;
    LeagueParticipantRole role{LeagueParticipantRole::Standard};
    LeagueRating rating;
};

/*
{
  "責務": { "LeagueRatingView": "盤面と時間制御が同じ Rating の単位（pool）の表示用の表（#195）" },
  "フィールド": {
    "board_size": "盤面の一辺",
    "time_profile": "時間制御プロファイル。空は未指定",
    "pool": "この表の Rating の単位（rating_pool_key_text の文字列）",
    "rows": "rating の高い順。同点は participant_id の昇順"
  },
  "補足": ["時間制御が違う参加者は別の表になる。Rating の単位と同じ分け方を使う"]
}
*/
struct LeagueRatingView {
    std::size_t board_size{};
    std::string time_profile;
    std::string pool;
    std::vector<LeagueRatingViewRow> rows;
};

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
[[nodiscard]] std::vector<LeagueRatingView> league_rating_views(const LeagueRegistry& registry);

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
void write_league_rating_view_text(const LeagueRatingView& view, std::ostream& output);

}  // namespace kadoka::othello
