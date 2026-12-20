#include "kadoka_othello/game.hpp"

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <utility>

namespace kadoka::othello {

/*
{
  "責務": { "Game(board_size)": "標準規則の対局を作る" },
  "処理": ["既定の規則（Standard）で Game(board_size, rules) に委譲する"],
  "引数": { "board_size": "盤面の一辺" }
}
*/
Game::Game(std::size_t board_size)
    : Game(board_size, RulesetIdentity{}) {}

/*
{
  "責務": { "Game(board_size, rules)": "盤面サイズと規則の識別子を指定して対局を作る" },
  "処理": [
    "盤面と規則を保持し、初期の終局状態を判定する"
  ],
  "引数": {
    "board_size": "盤面の一辺",
    "rules": "勝敗規則の識別子"
  }
}
*/
Game::Game(std::size_t board_size, RulesetIdentity rules)
    : board_(board_size), rules_(rules) {
    update_finished_state();
}

/*
{
  "責務": { "Game(config)": "設定から対局を作る" },
  "処理": ["盤面サイズと規則の識別子で Game(board_size, rules) に委譲する"],
  "引数": { "config": "盤面サイズと規則の識別子" }
}
*/
Game::Game(GameConfig config)
    : Game(config.board_size, config.rules) {}

RulesetIdentity Game::ruleset() const noexcept {
    return rules_;
}

const Board& Game::board() const noexcept {
    return board_;
}

Player Game::current_player() const noexcept {
    return current_player_;
}

GameStatus Game::status() const noexcept {
    return status_;
}

std::size_t Game::ply() const noexcept {
    return ply_;
}

const std::vector<Move>& Game::history() const noexcept {
    return history_;
}

std::vector<Position> Game::legal_moves() const {
    if (status_ == GameStatus::Finished) {
        return {};
    }
    return rules::legal_moves(board_, current_player_);
}

bool Game::can_pass() const {
    return status_ == GameStatus::Playing &&
           !rules::has_legal_move(board_, current_player_);
}

/*
{
  "責務": { "decide_winner": "石数と規則の種類から勝者を決める" },
  "処理": [
    "標準規則では石数の多い側、ミゼールでは石数の少ない側を勝ちとする",
    "同数は引き分けとする"
  ],
  "引数": {
    "black_discs": "黒の石数",
    "white_discs": "白の石数",
    "variant": "勝敗規則の種類"
  },
  "戻り値": { "Winner": "勝者（Black / White / Draw）" }
}
*/
Winner decide_winner(
    std::size_t black_discs,
    std::size_t white_discs,
    GameVariant variant) noexcept {
    if (black_discs == white_discs) return Winner::Draw;

    // 標準は多い側の勝ち、ミゼールは少ない側の勝ち
    const bool black_has_more = black_discs > white_discs;
    const bool black_wins = variant == GameVariant::Misere ? !black_has_more : black_has_more;
    return black_wins ? Winner::Black : Winner::White;
}

std::optional<GameResult> Game::result() const {
    if (status_ != GameStatus::Finished) {
        return std::nullopt;
    }

    const std::size_t black = board_.count(Cell::Black);
    const std::size_t white = board_.count(Cell::White);

    return GameResult{black, white, decide_winner(black, white, rules_.variant)};
}

bool Game::play(Position position) {
    if (status_ == GameStatus::Finished) {
        emit_event(GameEvent{
            GameEventType::InvalidMove,
            ply_,
            current_player_,
            position,
            std::nullopt,
        });
        return false;
    }

    const Player actor = current_player_;
    if (!rules::apply_move(board_, position, actor)) {
        emit_event(GameEvent{
            GameEventType::InvalidMove,
            ply_,
            actor,
            position,
            std::nullopt,
        });
        return false;
    }

    history_.push_back(Move{actor, position});
    consecutive_passes_ = 0;
    ++ply_;
    advance_turn();
    update_finished_state();
    emit_event(GameEvent{
        GameEventType::MoveAccepted,
        ply_,
        actor,
        position,
        std::nullopt,
    });
    emit_terminal_if_finished(actor);
    return true;
}

bool Game::pass() {
    if (!can_pass()) {
        return false;
    }

    const Player actor = current_player_;
    ++consecutive_passes_;
    ++ply_;
    advance_turn();
    update_finished_state();
    emit_event(GameEvent{
        GameEventType::Pass,
        ply_,
        actor,
        std::nullopt,
        std::nullopt,
    });
    emit_terminal_if_finished(actor);
    return true;
}

void Game::reset() {
    board_.reset();
    current_player_ = Player::Black;
    status_ = GameStatus::Playing;
    consecutive_passes_ = 0;
    ply_ = 0;
    history_.clear();
    update_finished_state();
}

GameEventListenerId Game::add_event_listener(GameEventListener listener) {
    const GameEventListenerId id = next_listener_id_++;
    listeners_.push_back(ListenerEntry{id, std::move(listener)});
    return id;
}

void Game::remove_event_listener(GameEventListenerId listener_id) noexcept {
    listeners_.erase(
        std::remove_if(
            listeners_.begin(),
            listeners_.end(),
            [listener_id](const ListenerEntry& entry) {
                return entry.id == listener_id;
            }),
        listeners_.end());
}

void Game::advance_turn() {
    current_player_ = opponent(current_player_);
}

void Game::update_finished_state() {
    if (board_.full() || consecutive_passes_ >= 2) {
        status_ = GameStatus::Finished;
        return;
    }

    const bool current_has_move = rules::has_legal_move(board_, current_player_);
    const bool other_has_move = rules::has_legal_move(board_, opponent(current_player_));
    status_ = (!current_has_move && !other_has_move)
        ? GameStatus::Finished
        : GameStatus::Playing;
}

/*
{
  "責務": { "Game::emit_event": "登録された listener へ event を通知する" },
  "処理": [
    "状態遷移の完了後に呼ばれ、listener の例外は外へ伝播させない",
    "例外を捕捉したら ObserverFailure として記録し、残りの listener への通知は続ける"
  ],
  "引数": { "event": "通知する event" },
  "副作用": "listener が投げた例外を observer_failures_ に追加する",
  "エラー": "listener の例外は捕捉して記録するため、呼び出し元へは投げない",
  "補足": "#147: observer の失敗を Core の合法着手・pass・終局の結果と矛盾させない"
}
*/
void Game::emit_event(const GameEvent& event) {
    for (const auto& entry : listeners_) {
        try {
            entry.listener(event);
        } catch (const std::exception& error) {
            observer_failures_.push_back(ObserverFailure{event.type, event.ply, error.what()});
        } catch (...) {
            observer_failures_.push_back(
                ObserverFailure{event.type, event.ply, "unknown exception in game event listener"});
        }
    }
}

/*
{
  "責務": { "Game::observer_failures": "listener の捕捉済み例外の一覧を返す" },
  "処理": ["observer_failures_ への参照を返す"],
  "戻り値": { "observer_failures": "発生順の ObserverFailure 一覧" }
}
*/
const std::vector<ObserverFailure>& Game::observer_failures() const noexcept {
    return observer_failures_;
}

/*
{
  "責務": { "Game::emit_terminal_if_finished": "終局済みなら Terminal event を通知する" },
  "処理": ["status が Finished の時だけ Terminal event を emit_event で通知する"],
  "引数": { "actor": "終局の契機になった手番側" },
  "副作用": "listener へ Terminal event を通知する"
}
*/
void Game::emit_terminal_if_finished(Player actor) {
    if (status_ != GameStatus::Finished) return;
    emit_event(GameEvent{
        GameEventType::Terminal,
        ply_,
        actor,
        std::nullopt,
        result(),
    });
}

}  // namespace kadoka::othello
