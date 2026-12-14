#include <map>
#include "kadoka_othello/position_identity.hpp"

#include <array>
#include <stdexcept>

namespace kadoka::othello {

namespace {

constexpr std::array<BoardSymmetry, 8> kAllSymmetries{
    BoardSymmetry::Identity,
    BoardSymmetry::Rotate90,
    BoardSymmetry::Rotate180,
    BoardSymmetry::Rotate270,
    BoardSymmetry::FlipHorizontal,
    BoardSymmetry::FlipVertical,
    BoardSymmetry::Transpose,
    BoardSymmetry::AntiTranspose,
};

// マス (row, col) を対称変換で移した先のマスを返す
Position map_position(BoardSymmetry symmetry, Position from, std::size_t n) noexcept {
    const std::size_t last = n - 1;
    switch (symmetry) {
        case BoardSymmetry::Identity:
            return from;
        case BoardSymmetry::Rotate90:
            return Position{from.col, last - from.row};
        case BoardSymmetry::Rotate180:
            return Position{last - from.row, last - from.col};
        case BoardSymmetry::Rotate270:
            return Position{last - from.col, from.row};
        case BoardSymmetry::FlipHorizontal:
            return Position{from.row, last - from.col};
        case BoardSymmetry::FlipVertical:
            return Position{last - from.row, from.col};
        case BoardSymmetry::Transpose:
            return Position{from.col, from.row};
        case BoardSymmetry::AntiTranspose:
            return Position{last - from.col, last - from.row};
    }
    return from;
}

char cell_char(Cell cell) noexcept {
    switch (cell) {
        case Cell::Black:
            return 'B';
        case Cell::White:
            return 'W';
        case Cell::Empty:
            break;
    }
    return '.';
}

const char* player_text(Player player) noexcept {
    return player == Player::Black ? "black" : "white";
}

}  // namespace

Position map_position_under_symmetry(BoardSymmetry symmetry, Position position, std::size_t board_size) noexcept {
    return map_position(symmetry, position, board_size);
}

PositionIdentity make_position_identity(
    const Board& board,
    Player side_to_move,
    RulesetIdentity rules) {
    PositionIdentity identity;
    identity.rules = rules;
    identity.board_size = board.size();
    identity.side_to_move = side_to_move;
    identity.board.reserve(board.size() * board.size());
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            identity.board.push_back(cell_char(board.at(Position{row, col})));
        }
    }
    return identity;
}

std::string serialize_position_identity(const PositionIdentity& identity) {
    std::string text = "kadoka.position.v1";
    text += "|rules=";
    text += game_variant_name(identity.rules.variant);
    text += ":" + std::to_string(identity.rules.rules_version);
    text += "|size=" + std::to_string(identity.board_size);
    text += "|side=";
    text += player_text(identity.side_to_move);
    text += "|board=";
    text += identity.board;
    return text;
}

std::uint64_t position_identity_hash(const PositionIdentity& identity) {
    // FNV-1a 64 bit。版を変えない限り値は変わらない
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const unsigned char byte : serialize_position_identity(identity)) {
        hash ^= byte;
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

PositionIdentity apply_symmetry(
    const PositionIdentity& identity,
    BoardSymmetry symmetry) {
    const std::size_t n = identity.board_size;
    if (identity.board.size() != n * n) {
        throw std::invalid_argument("position identity board size does not match");
    }

    PositionIdentity mapped = identity;
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            const Position target = map_position(symmetry, Position{row, col}, n);
            mapped.board[target.row * n + target.col] = identity.board[row * n + col];
        }
    }
    return mapped;
}

CanonicalPositionIdentity canonicalize_position_identity(
    const PositionIdentity& identity) {
    CanonicalPositionIdentity best;
    bool has_best = false;
    for (const BoardSymmetry symmetry : kAllSymmetries) {
        PositionIdentity candidate = apply_symmetry(identity, symmetry);
        if (!has_best || candidate.board < best.canonical.board) {
            best.canonical = std::move(candidate);
            best.transform_from_raw = symmetry;
            has_best = true;
        }
    }
    best.canonicalization_version = 1;
    return best;
}


std::vector<std::size_t> canonical_first_occurrence(const std::vector<PositionIdentity>& identities) {
    std::vector<std::size_t> representative(identities.size());
    std::map<std::string, std::size_t> first_at;
    for (std::size_t index = 0; index < identities.size(); ++index) {
        const CanonicalPositionIdentity canonical = canonicalize_position_identity(identities[index]);
        const std::string key = serialize_position_identity(canonical.canonical);
        const auto found = first_at.emplace(key, index);
        representative[index] = found.first->second;
    }
    return representative;
}

}  // namespace kadoka::othello
