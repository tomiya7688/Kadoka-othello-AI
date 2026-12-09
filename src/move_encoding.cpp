#include "kadoka_othello/move_encoding.hpp"

#include <stdexcept>

namespace kadoka::othello {
namespace {

// 対応する盤面の大きさ（6x6・8x8・10x10）
bool is_supported_board_size(std::size_t size) {
    return size == 6 || size == 8 || size == 10;
}

}  // namespace

void validate_move_encoding(const MoveEncoding& encoding) {
    if (encoding.name != kMoveEncodingRowMajorV1) {
        throw std::invalid_argument("move encoding name is not known: " + encoding.name);
    }
    if (!is_supported_board_size(encoding.board_size)) {
        throw std::invalid_argument("move encoding supports only 6, 8 and 10 board sizes");
    }
}

std::size_t policy_size(const MoveEncoding& encoding) {
    validate_move_encoding(encoding);
    return encoding.board_size * encoding.board_size + 1;
}

std::size_t pass_index(const MoveEncoding& encoding) {
    validate_move_encoding(encoding);
    return encoding.board_size * encoding.board_size;
}

std::size_t encode_move(const MoveEncoding& encoding, Position move) {
    validate_move_encoding(encoding);
    if (move.row >= encoding.board_size || move.col >= encoding.board_size) {
        throw std::invalid_argument("move is outside the board");
    }
    return move.row * encoding.board_size + move.col;
}

std::optional<Position> decode_move(const MoveEncoding& encoding, std::size_t index) {
    validate_move_encoding(encoding);
    if (index >= policy_size(encoding)) {
        throw std::invalid_argument("policy index is outside the policy");
    }
    if (index == pass_index(encoding)) return std::nullopt;
    return Position{index / encoding.board_size, index % encoding.board_size};
}

std::vector<bool> legal_policy_mask(
    const MoveEncoding& encoding,
    const std::vector<Position>& legal_moves) {
    std::vector<bool> mask(policy_size(encoding), false);
    if (legal_moves.empty()) {
        // 合法手が無い時は Pass だけが合法
        mask[pass_index(encoding)] = true;
        return mask;
    }
    for (const Position move : legal_moves) {
        mask[encode_move(encoding, move)] = true;
    }
    return mask;
}

}  // namespace kadoka::othello
