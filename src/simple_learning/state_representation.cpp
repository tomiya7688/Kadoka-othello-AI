#include "simple_learning/state_representation.hpp"

#include <stdexcept>
#include <string>

namespace kadoka::othello::simple_learning {

std::size_t state_input_size(StateRepresentation representation) {
    switch (representation) {
        case StateRepresentation::kPositionOnly:
            return kInputSize;
        case StateRepresentation::kHistoryAware:
            return kHistoryAwareInputSize;
    }
    throw std::invalid_argument("未知の状態表現です");
}

std::string_view state_representation_name(StateRepresentation representation) {
    switch (representation) {
        case StateRepresentation::kPositionOnly:
            return kStateRepresentationPositionOnlyV1;
        case StateRepresentation::kHistoryAware:
            return kStateRepresentationHistoryAwareV1;
    }
    throw std::invalid_argument("未知の状態表現です");
}

StateRepresentation parse_state_representation(const std::string& name) {
    if (name == kStateRepresentationPositionOnlyV1) {
        return StateRepresentation::kPositionOnly;
    }
    if (name == kStateRepresentationHistoryAwareV1) {
        return StateRepresentation::kHistoryAware;
    }
    throw std::invalid_argument("知らない状態表現の識別子です: " + name);
}

std::vector<float> encode_state_input(
    const Board& board,
    Player side,
    const PathHistory& history,
    StateRepresentation representation) {
    // 局面の入力は既存の encode_position をそのまま使う（position-only の結果を変えないため）
    const EncodedPosition position = encode_position(board, side);
    std::vector<float> input(position.input.begin(), position.input.end());

    if (representation == StateRepresentation::kPositionOnly) {
        // position-only は経路を読まない
        return input;
    }

    // history-aware は経路の補助特徴を後ろに足す。範囲外の添字は encode_path_features が拒否する
    const PathFeatures path = encode_path_features(history);
    input.insert(input.end(), path.begin(), path.end());
    return input;
}

}  // namespace kadoka::othello::simple_learning
