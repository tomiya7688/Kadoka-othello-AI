#include "kadoka_othello/turn_state.hpp"

namespace kadoka::othello::presentation {

TurnState TurnStateMachine::state() const noexcept {
    return state_;
}

bool TurnStateMachine::accepts_input() const noexcept {
    return state_ == TurnState::Idle;
}

std::size_t TurnStateMachine::rejected_inputs() const noexcept {
    return rejected_inputs_;
}

bool TurnStateMachine::begin_move(bool has_character, bool is_pass) {
    // Idle 以外（演出中・終局後）の入力は二重着手として拒否する
    if (state_ != TurnState::Idle) {
        ++rejected_inputs_;
        return false;
    }
    applied_for_move_ = false;
    // パスは着手の演出を通さない。キャラクターが無い時（OFF）も既存の経路として直接反映する
    has_character_ = has_character && !is_pass;
    state_ = has_character_ ? TurnState::MoveSelected : TurnState::ApplyingBoard;
    return true;
}

bool TurnStateMachine::advance() {
    switch (state_) {
    case TurnState::MoveSelected:
        state_ = TurnState::CharacterEntering;
        return true;
    case TurnState::CharacterEntering:
        state_ = TurnState::PlacingStone;
        return true;
    case TurnState::PlacingStone:
        state_ = TurnState::ApplyingBoard;
        return true;
    case TurnState::ApplyingBoard:
        // 反映が済むまでは先へ進めない（石を置く前に退場させない）
        if (!applied_for_move_) {
            return false;
        }
        state_ = has_character_ ? TurnState::CharacterLeaving : TurnState::TurnComplete;
        return true;
    case TurnState::CharacterLeaving:
        state_ = TurnState::TurnComplete;
        return true;
    default:
        return false;
    }
}

bool TurnStateMachine::request_apply() {
    if (state_ != TurnState::ApplyingBoard || applied_for_move_) {
        return false;
    }
    applied_for_move_ = true;
    return true;
}

bool TurnStateMachine::skip() {
    switch (state_) {
    case TurnState::MoveSelected:
    case TurnState::CharacterEntering:
    case TurnState::PlacingStone:
        // 反映の前に飛ばす時は、反映の段階へ進めて呼び出し側に1回だけ反映させる
        state_ = TurnState::ApplyingBoard;
        return true;
    case TurnState::CharacterLeaving:
        // 反映の後なので、退場を飛ばしてこの手を終える
        state_ = TurnState::TurnComplete;
        return true;
    default:
        return false;
    }
}

bool TurnStateMachine::finish_turn(bool game_finished) {
    if (state_ != TurnState::TurnComplete) {
        return false;
    }
    // 最終手の後は次の手番を始めない
    state_ = game_finished ? TurnState::GameFinished : TurnState::Idle;
    return true;
}

}  // namespace kadoka::othello::presentation
