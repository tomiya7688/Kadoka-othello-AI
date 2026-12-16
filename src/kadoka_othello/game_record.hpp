#pragma once

#include <cstddef>
#include <functional>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/ai_decision.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/game.hpp"

namespace kadoka::othello {

inline constexpr const char* kBoardStateRecordSchema = "kadoka.board_state";
inline constexpr const char* kGameAuxRecordSchema = "kadoka.game_aux";
inline constexpr std::size_t kGameRecordVersion = 1;

struct BoardStateRecord {
    std::string game_id;
    std::size_t ply{};
    CoreState state;
};

enum class GameAuxActionType {
    Move,
    Pass,
};

struct GameAuxAction {
    GameAuxActionType type{GameAuxActionType::Move};
    std::optional<Position> move;
};

/*
{
  "責務": { "GameAuxResult": "出来事の結果と理由を保持する（#448）" },
  "フィールド": {
    "status": "結果の種類（accepted・illegal・forfeited・error・timeout・cancelled・rejected など）",
    "reason": "安定した理由コード。既知の値だけを使う（is_known_game_aux_reason）",
    "detail": "AI が報告した失敗コードなど。理由の分岐には使わない。v1 では任意の追加キー"
  }
}
*/
struct GameAuxResult {
    std::string status;
    std::optional<std::string> reason;
    std::optional<std::string> detail;
};

// 出来事の理由コード。処理の分岐はこの文字列で行う（#448）
inline constexpr const char* kAuxReasonIllegalMove = "illegal_move";
inline constexpr const char* kAuxReasonInvalidAttemptLimit = "invalid_attempt_limit";
inline constexpr const char* kAuxReasonAiTimeout = "ai_timeout";
inline constexpr const char* kAuxReasonAiError = "ai_error";
inline constexpr const char* kAuxReasonAiCancelled = "ai_cancelled";
inline constexpr const char* kAuxReasonPassNotAllowed = "pass_not_allowed";

/*
{
  "責務": { "is_known_game_aux_reason": "理由コードが既知の値かを判定する" },
  "引数": { "reason": "検査する理由コード" },
  "戻り値": { "bool": "既知なら true" }
}
*/
[[nodiscard]] bool is_known_game_aux_reason(std::string_view reason) noexcept;

/*
{
  "責務": { "is_move_event_type": "GameAux の event_type が指し手の事象かを判定する" },
  "処理": [
    "Recorder が書く accepted_move（v1 仕様の正本の名前）と、外部取り込みが書く move を指し手とみなす",
    "読む側はこの判定だけを使い、名前の直接比較を各所に散らさない"
  ],
  "引数": { "event_type": "判定する GameAux の event_type" },
  "戻り値": { "bool": "指し手の事象なら true" },
  "補足": [
    "Recorder は accepted_move を書き続ける。v1 仕様と既存の JSONL を壊さないため、名前の統一は読む側で吸収する"
  ]
}
*/
[[nodiscard]] bool is_move_event_type(std::string_view event_type) noexcept;

/*
{
  "責務": { "GameAuxRecord": "GameAux JSONL の1行に当たる出来事の記録" },
  "フィールド": {
    "auto_move": "auto_move の超過処理で打たれた手の時だけ true。通常の手と他の出来事は false で、JSON には書かない（#454）"
  }
}
*/
struct GameAuxRecord {
    std::string game_id;
    std::size_t ply{};
    std::size_t event_index{};
    std::string event_type;
    std::optional<Player> actor;
    std::optional<GameAuxAction> action;
    std::optional<GameAuxResult> result;
    std::optional<GameResult> terminal;
    bool auto_move{false};
};

struct GameRecord {
    std::string game_id;
    std::vector<BoardStateRecord> board_states;
    std::vector<GameAuxRecord> aux_events;
};

using CoreTimeProvider = std::function<CoreTimeState()>;

[[nodiscard]] std::string generate_game_ulid();

[[nodiscard]] std::string board_state_record_to_json(
    const BoardStateRecord& record);
[[nodiscard]] std::string board_state_record_v2_to_json(
    const BoardStateRecord& record);
[[nodiscard]] std::string game_aux_record_to_json(
    const GameAuxRecord& record);

[[nodiscard]] BoardStateRecord parse_board_state_record_json(
    const std::string& json);
[[nodiscard]] GameAuxRecord parse_game_aux_record_json(
    const std::string& json);

/*
{
  "責務": { "validate_game_record": "Game Record が並びと識別子の不変条件を満たすかを検査する（#448）" },
  "処理": [
    "game_id が空でなく、すべての記録で同じである",
    "GameAux の event_index は 0 から順に1ずつ増える",
    "ply は盤面の記録と GameAux の記録の中で増えない",
    "terminal は高々1件で、最後の記録である",
    "forfeit は直後に terminal が続く",
    "理由コードは既知の値だけを使う",
    "ai_decision は結果を持つ",
    "auto_move の印は指し手の出来事だけが持つ"
  ],
  "引数": { "record": "検査する Game Record" },
  "戻り値": { "bool": "不変条件を満たせば true" }
}
*/
[[nodiscard]] bool validate_game_record(const GameRecord& record);

void write_game_record_jsonl(
    const GameRecord& record,
    std::ostream& board_state_output,
    std::ostream& game_aux_output);

[[nodiscard]] GameRecord read_game_record_jsonl(
    std::istream& board_state_input,
    std::istream& game_aux_input);

[[nodiscard]] std::vector<GameRecord> read_game_records_jsonl(
    std::istream& board_state_input,
    std::istream& game_aux_input);

class GameRecordRecorder {
public:
    explicit GameRecordRecorder(
        Game& game,
        std::string game_id = {},
        CoreTimeProvider time_provider = {});
    ~GameRecordRecorder();

    GameRecordRecorder(const GameRecordRecorder&) = delete;
    GameRecordRecorder& operator=(const GameRecordRecorder&) = delete;
    GameRecordRecorder(GameRecordRecorder&&) = delete;
    GameRecordRecorder& operator=(GameRecordRecorder&&) = delete;

    [[nodiscard]] const GameRecord& record() const noexcept;

    /*
    {
      "責務": { "record_ai_decision": "AI の判断結果のうち、Core が受理しなかったものを Runner の出来事として記録する（#448）" },
      "処理": [
        "Move は書かない。手の受理と拒否は Core の出来事（accepted_move・illegal_move）として既に記録される",
        "Pass が指せない時は pass_not_allowed として書く",
        "Error・Timeout・Cancelled は、それぞれの理由で ai_decision として書く"
      ],
      "引数": {
        "ply": "判断を求めた時点の手数",
        "actor": "判断した側",
        "decision": "AI の判断結果"
      }
    }
    */
    void record_ai_decision(std::size_t ply, Player actor, const AIDecision& decision);

    /*
    {
      "責務": { "record_forfeit": "再試行の上限などで側が投了したことを記録し、対局を終局として書く（#448）" },
      "処理": [
        "forfeit を投了した側（actor）と理由で書く",
        "勝者は相手側とし、石数は投了時点の盤面から terminal として書く"
      ],
      "引数": {
        "ply": "投了した時点の手数",
        "loser": "投了した側",
        "reason": "既知の理由コード"
      },
      "副作用": ["GameAux に forfeit と terminal を追加する"]
    }
    */
    void record_forfeit(std::size_t ply, Player loser, std::string reason);

    /*
    {
      "責務": { "mark_last_move_auto": "直前に受理した手を、auto_move で打たれた手として印を付ける（#454）" },
      "処理": ["後ろから探して最初の指し手の出来事に auto_move を立てる"],
      "副作用": ["その出来事の auto_move を true にする"],
      "エラー": "std::logic_error（指し手の出来事がまだ無い時）"
    }
    */
    void mark_last_move_auto();

private:
    [[nodiscard]] CoreTimeState current_time() const;
    void append_board_state(std::size_t ply);
    void on_event(const GameEvent& event);
    void append_aux(
        std::size_t ply,
        std::string event_type,
        std::optional<Player> actor,
        std::optional<GameAuxAction> action,
        std::optional<GameAuxResult> result,
        std::optional<GameResult> terminal);

    Game* game_{nullptr};
    GameEventListenerId listener_id_{};
    CoreTimeProvider time_provider_;
    GameRecord record_;
    std::size_t next_event_index_{};
};

}  // namespace kadoka::othello
