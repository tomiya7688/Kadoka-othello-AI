#include "kadoka_othello/score_value.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::othello {

namespace {

// 視点を絶対的なプレイヤーへ解決する。RootPlayer は根のプレイヤーを使う。
Player resolve_player(ScorePerspective perspective, Player side_to_move, Player root_player) noexcept {
    switch (perspective) {
        case ScorePerspective::Black:
            return Player::Black;
        case ScorePerspective::White:
            return Player::White;
        case ScorePerspective::RootPlayer:
            return root_player;
        case ScorePerspective::None:
        case ScorePerspective::SideToMove:
            break;
    }
    // SideToMove の場合は局面の手番を使う（None は呼び出し側で除外する）
    return side_to_move;
}

}  // namespace

std::string_view to_string(ScoreSemantic semantic) noexcept {
    switch (semantic) {
        case ScoreSemantic::Heuristic:
            return "Heuristic";
        case ScoreSemantic::Value:
            return "Value";
        case ScoreSemantic::Q:
            return "Q";
        case ScoreSemantic::WinDrawLoss:
            return "WinDrawLoss";
        case ScoreSemantic::DiscDifference:
            return "DiscDifference";
    }
    return "Heuristic";
}

std::string_view to_string(ScorePerspective perspective) noexcept {
    switch (perspective) {
        case ScorePerspective::SideToMove:
            return "SideToMove";
        case ScorePerspective::Black:
            return "Black";
        case ScorePerspective::White:
            return "White";
        case ScorePerspective::RootPlayer:
            return "RootPlayer";
        case ScorePerspective::None:
            return "None";
    }
    return "SideToMove";
}

std::string_view to_string(ScoreCertainty certainty) noexcept {
    switch (certainty) {
        case ScoreCertainty::Estimated:
            return "Estimated";
        case ScoreCertainty::Exact:
            return "Exact";
    }
    return "Estimated";
}

std::optional<ScoreSemantic> parse_score_semantic(std::string_view text) noexcept {
    // 文字列の完全一致だけを受け付ける
    if (text == "Heuristic") return ScoreSemantic::Heuristic;
    if (text == "Value") return ScoreSemantic::Value;
    if (text == "Q") return ScoreSemantic::Q;
    if (text == "WinDrawLoss") return ScoreSemantic::WinDrawLoss;
    if (text == "DiscDifference") return ScoreSemantic::DiscDifference;
    return std::nullopt;
}

std::optional<ScorePerspective> parse_score_perspective(std::string_view text) noexcept {
    if (text == "SideToMove") return ScorePerspective::SideToMove;
    if (text == "Black") return ScorePerspective::Black;
    if (text == "White") return ScorePerspective::White;
    if (text == "RootPlayer") return ScorePerspective::RootPlayer;
    if (text == "None") return ScorePerspective::None;
    return std::nullopt;
}

std::optional<ScoreCertainty> parse_score_certainty(std::string_view text) noexcept {
    if (text == "Estimated") return ScoreCertainty::Estimated;
    if (text == "Exact") return ScoreCertainty::Exact;
    return std::nullopt;
}

bool validate_score(const ScoreValue& score) noexcept {
    // 数値が有限でなければ契約違反
    if (!std::isfinite(score.value)) return false;
    // 尺度IDは空を許さない
    if (score.scale_id.empty()) return false;

    switch (score.semantic) {
        case ScoreSemantic::Value:
        case ScoreSemantic::Q:
        case ScoreSemantic::WinDrawLoss:
            // 正規化された値は [-1, 1] に収まる必要がある
            return score.value >= -1.0 && score.value <= 1.0;
        case ScoreSemantic::DiscDifference:
            // 石数差は整数値である必要がある（盤面サイズ依存の値域は検査しない）
            return std::trunc(score.value) == score.value;
        case ScoreSemantic::Heuristic:
            return true;
    }
    return false;
}

ScoreValue convert_perspective(
    const ScoreValue& score,
    ScorePerspective target,
    Player side_to_move,
    Player root_player) {
    // None は基準を持たないので、同じ None への変換だけを許す
    if (score.perspective == ScorePerspective::None ||
        target == ScorePerspective::None) {
        if (score.perspective == target) return score;
        throw std::invalid_argument("a score without perspective cannot be converted");
    }

    // 変換前後の視点を絶対的なプレイヤーに解決する
    const Player from = resolve_player(score.perspective, side_to_move, root_player);
    const Player to = resolve_player(target, side_to_move, root_player);

    ScoreValue converted = score;
    converted.perspective = target;
    // 基準プレイヤーが入れ替わる時だけ符号を反転する
    if (from != to) {
        converted.value = -converted.value;
    }
    return converted;
}

ScoreValue negate_for_negamax(const ScoreValue& score) noexcept {
    ScoreValue negated = score;
    negated.value = -negated.value;
    return negated;
}

}  // namespace kadoka::othello
