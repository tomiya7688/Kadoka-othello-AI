#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello {

enum class GameStatus { Playing, Finished };
enum class Winner { Black, White, Draw };

/*
{
  "責務": { "decide_winner": "石数と規則の種類から勝者を決める" },
  "処理": [
    "標準規則では石数の多い側を勝ちとする",
    "ミゼールでは石数の少ない側を勝ちとする",
    "同数は規則によらず引き分けとする"
  ],
  "引数": {
    "black_discs": "黒の石数",
    "white_discs": "白の石数",
    "variant": "勝敗規則の種類"
  },
  "戻り値": { "Winner": "勝者（Black / White / Draw）" }
}
*/
[[nodiscard]] Winner decide_winner(
    std::size_t black_discs,
    std::size_t white_discs,
    GameVariant variant) noexcept;

struct GameResult {
    std::size_t black_discs{};
    std::size_t white_discs{};
    Winner winner{Winner::Draw};
};

enum class GameEventType {
    MoveAccepted,
    InvalidMove,
    Pass,
    Terminal,
};

struct GameEvent {
    GameEventType type{GameEventType::InvalidMove};
    std::size_t ply{};
    Player actor{Player::Black};
    std::optional<Position> action;
    std::optional<GameResult> terminal_result;
};

using GameEventListener = std::function<void(const GameEvent&)>;
using GameEventListenerId = std::uint64_t;

/*
{
  "責務": { "ObserverFailure": "listener（observer）が投げた例外を、対局の結果とは別に記録する" },
  "処理": [
    "例外を捕捉した event の種類と ply、例外の説明を保持する",
    "対局の state（盤面・手番・ply・status）には影響させない"
  ],
  "フィールド": {
    "type": "例外を投げた listener に渡した event の種類",
    "ply": "event 時点の ply",
    "message": "例外の説明（std::exception::what() または不明な例外を示す文字列）"
  },
  "副作用": "Game の observer failure 一覧に追加される",
  "補足": "#147: Game::play / pass の戻り値と Core state は observer の成否に依らない"
}
*/
struct ObserverFailure {
    GameEventType type{GameEventType::InvalidMove};
    std::size_t ply{};
    std::string message;
};

/*
{
  "責務": { "GameConfig": "対局の盤面サイズと規則の識別子を1つにまとめる（#449）" },
  "フィールド": {
    "board_size": "盤面の一辺",
    "rules": "勝敗規則の識別子。リセットしても保持する"
  }
}
*/
struct GameConfig {
    std::size_t board_size{8};
    RulesetIdentity rules{};
};

class Game {
public:
    explicit Game(std::size_t board_size = 8);
    /*
    {
      "責務": { "Game(config)": "設定を指定して対局を作る。リセットしても設定は変わらない" },
      "引数": { "config": "盤面サイズと規則の識別子" }
    }
    */
    explicit Game(GameConfig config);
    /*
    {
      "責務": { "Game": "盤面サイズと規則の識別子を指定して対局を作る（標準・ミゼールのどちらも可）" },
      "補足": "規則の違いは勝敗の判定（decide_winner）だけに効き、合法手と反転は共有する（#318）"
    }
    */
    Game(std::size_t board_size, RulesetIdentity rules);
    [[nodiscard]] RulesetIdentity ruleset() const noexcept;
    [[nodiscard]] const Board& board() const noexcept;
    [[nodiscard]] Player current_player() const noexcept;
    [[nodiscard]] GameStatus status() const noexcept;
    [[nodiscard]] std::size_t ply() const noexcept;
    [[nodiscard]] const std::vector<Move>& history() const noexcept;
    [[nodiscard]] std::vector<Position> legal_moves() const;
    [[nodiscard]] bool can_pass() const;
    [[nodiscard]] std::optional<GameResult> result() const;
    bool play(Position position);
    bool pass();
    void reset();
    [[nodiscard]] GameEventListenerId add_event_listener(GameEventListener listener);
    void remove_event_listener(GameEventListenerId listener_id) noexcept;
    /*
    {
      "責務": { "observer_failures": "listener が投げて捕捉した例外の一覧を返す" },
      "処理": ["reset を跨いでも消さず、発生順に返す"],
      "戻り値": { "observer_failures": "発生順の ObserverFailure 一覧" },
      "補足": "状態遷移の成否とは別の診断情報。Game Record / GUI / logger の失敗はここへ集める（#147）"
    }
    */
    [[nodiscard]] const std::vector<ObserverFailure>& observer_failures() const noexcept;

private:
    void advance_turn();
    void update_finished_state();
    void emit_event(const GameEvent& event);
    void emit_terminal_if_finished(Player actor);

    Board board_;
    RulesetIdentity rules_;
    Player current_player_{Player::Black};
    GameStatus status_{GameStatus::Playing};
    std::size_t consecutive_passes_{0};
    std::size_t ply_{0};
    std::vector<Move> history_;
    /*
    {
      "責務": { "ListenerEntry": "購読中のlistenerのIDと呼び出し先を保持する" },
      "フィールド": {
        "id": "購読を識別するID（解除に使う）",
        "listener": "通知時に呼ぶcallback。通知開始時にsnapshotへ複製される"
      },
      "処理": ["add_event_listenerで作り、listeners_へ登録順に追加する", "emit_eventでIDとcallbackを通知用のsnapshotへ写す"]
    }
    */
    struct ListenerEntry {
        GameEventListenerId id{};
        GameEventListener listener;
    };

    std::vector<ListenerEntry> listeners_;
    GameEventListenerId next_listener_id_{1};
    std::vector<ObserverFailure> observer_failures_;
};

}  // namespace kadoka::othello
