#include "kadoka_othello/presentation.hpp"

#include <algorithm>
#include <utility>
#include <vector>

namespace kadoka::othello::presentation {

SettingsCharacterResolver::SettingsCharacterResolver(PresentationSettings settings)
    : settings_(std::move(settings)) {}

std::optional<CharacterId> SettingsCharacterResolver::resolve(Player side) const {
    // おばけモードが OFF なら、どの手番も既存の経路のまま
    if (!settings_.obake_mode) {
        return std::nullopt;
    }
    const CharacterId& name = side == Player::Black ? settings_.black_character : settings_.white_character;
    // 名前が空の時は演出しない（設定の欠けを既存の経路で補う）
    if (name.empty()) {
        return std::nullopt;
    }
    return name;
}

PresentationDispatcher::PresentationDispatcher(const CharacterResolver& resolver, PresentationSink* sink)
    : resolver_(&resolver), sink_(sink) {}

std::optional<MoveDecision> PresentationDispatcher::decide(const Game& game, Position position) {
    // Game 自身の合法手一覧で確かめる。コピーを作ると listener まで複製されるので使わない
    if (game.status() != GameStatus::Playing) {
        return std::nullopt;
    }
    const std::vector<Position> moves = game.legal_moves();
    if (std::find(moves.begin(), moves.end(), position) == moves.end()) {
        return std::nullopt;
    }
    MoveDecision decision;
    decision.move = Move{game.current_player(), position};
    decision.ply = game.ply();
    decision.actor_character = resolver_->resolve(game.current_player());
    if (decision.actor_character) {
        emit(PresentationEventType::MoveDecided, decision);
    }
    return decision;
}

bool PresentationDispatcher::apply(Game& game, const MoveDecision& decision) {
    // 決定の時点と盤面が違う時は反映しない（二重適用を防ぐ）
    if (game.ply() != decision.ply || game.current_player() != decision.move.player) {
        return false;
    }
    if (!game.play(decision.move.position)) {
        return false;
    }
    if (decision.actor_character) {
        emit(PresentationEventType::BoardApplied, decision);
    }
    return true;
}

bool PresentationDispatcher::submit(Game& game, Position position) {
    const std::optional<MoveDecision> decision = decide(game, position);
    if (!decision) {
        return false;
    }
    return apply(game, *decision);
}

void PresentationDispatcher::emit(PresentationEventType type, const MoveDecision& decision) const {
    if (sink_ == nullptr) {
        return;
    }
    sink_->on_event(PresentationEventRecord{type, decision});
}

}  // namespace kadoka::othello::presentation
