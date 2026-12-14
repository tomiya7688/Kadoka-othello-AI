#include "kadoka_othello/hard_negative.hpp"

#include "kadoka_othello/rules.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <vector>

namespace kadoka::othello {
namespace {

/*
{
  "責務": { "corner_positions": "盤の四隅を返す。盤のサイズに合わせる" },
  "引数": { "board": "対象の盤面" },
  "戻り値": { "array<Position, 4>": "左上・右上・左下・右下の順の四隅" }
}
*/
std::array<Position, 4> corner_positions(const Board& board) {
    const std::size_t last = board.size() - 1;
    return {{{0, 0}, {0, last}, {last, 0}, {last, last}}};
}

/*
{
  "責務": { "corner_mask": "相手が取れる角を、四隅の順のビット集合にする" },
  "引数": {
    "board": "対象の盤面",
    "player": "取る側"
  },
  "戻り値": { "unsigned": "取れる角に対応するビットを立てた値（四隅の順、bit 0 が左上）" },
  "補足": ["空でないマスは角として数えない"]
}
*/
unsigned corner_mask(const Board& board, Player player) {
    const auto corners = corner_positions(board);
    unsigned mask = 0;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        if (board.at(corners[i]) != Cell::Empty)
            continue;
        if (rules::is_legal_move(board, corners[i], player))
            mask |= 1u << i;
    }
    return mask;
}

/*
{
  "責務": { "sorted_unique": "手の一覧を位置の昇順に並べ、重複があれば拒否する" },
  "引数": { "moves": "入力の手の一覧" },
  "戻り値": { "vector<Position>": "昇順に並んだ手の一覧" },
  "エラー": "重複があれば std::invalid_argument"
}
*/
std::vector<Position> sorted_unique(std::vector<Position> moves) {
    std::sort(moves.begin(), moves.end(), [](Position lhs, Position rhs) {
        if (lhs.row != rhs.row)
            return lhs.row < rhs.row;
        return lhs.col < rhs.col;
    });
    if (std::adjacent_find(moves.begin(), moves.end()) != moves.end()) {
        throw std::invalid_argument("合法手に重複があります");
    }
    return moves;
}

} // namespace

bool gives_opponent_new_corner(const Board& board, Player player, Position move) {
    if (!rules::is_legal_move(board, move, player))
        return false;

    // 手を指す前に相手が既に取れる角は、この手による危険ではない
    const Player opp = opponent(player);
    const unsigned before = corner_mask(board, opp);

    Board after = board;
    if (!rules::apply_move(after, move, player))
        return false;
    const unsigned now = corner_mask(after, opp);

    // 手の後に取れる角のうち、前には取れなかったものを数える
    const unsigned added = now & ~before;
    std::size_t count = 0;
    for (unsigned bits = added; bits != 0; bits &= bits - 1)
        ++count;
    return count >= kHardNegativeMinNewCorners;
}

std::vector<Position> dangerous_looking_moves(const Board& board, Player player, const std::vector<Position>& legal) {
    std::vector<Position> dangerous;
    for (const Position move : sorted_unique(legal)) {
        if (gives_opponent_new_corner(board, player, move))
            dangerous.push_back(move);
    }
    return dangerous;
}

} // namespace kadoka::othello
