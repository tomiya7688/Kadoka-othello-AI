#include "kadoka_othello/rules.hpp"

#include <array>
#include <utility>

namespace kadoka::othello::rules {
namespace {

constexpr std::array<std::pair<int, int>, 8> kDirections{{
    {-1, -1}, {-1, 0}, {-1, 1},
    {0, -1},           {0, 1},
    {1, -1},  {1, 0},  {1, 1},
}};

bool in_bounds_signed(const Board& board, int row, int col) noexcept {
    return row >= 0 && col >= 0 &&
           row < static_cast<int>(board.size()) &&
           col < static_cast<int>(board.size());
}

/*
{
  "責務": { "capture_run_length": "1方向の光線を調べ、着手で挟める相手の石の数を求める" },
  "処理": [
    "着手位置の隣から方向に沿って盤外まで進む",
    "相手の石が続く間は数えて進む",
    "続いた石の後が自分の石ならその数を返し、空や盤外なら0を返す"
  ],
  "引数": {
    "board": "調べる盤面",
    "position": "着手しようとするマス",
    "dr": "行方向の増分（-1, 0, 1）",
    "dc": "列方向の増分（-1, 0, 1）",
    "own": "手番側の石",
    "enemy": "相手側の石"
  },
  "戻り値": { "run": "挟める相手の石の数。挟めない時は0" },
  "副作用": {},
  "エラー": {},
  "補足": [
    "方向ごとに一時vectorを作らず、件数だけを返すため heap 確保をしない",
    "挟める石の座標は呼び出し側が同じ方向を再走査して求める"
  ]
}
*/
int capture_run_length(
    const Board& board,
    Position position,
    int dr,
    int dc,
    Cell own,
    Cell enemy) {
    int run = 0;
    // 着手位置の隣から1マスずつ進む
    int row = static_cast<int>(position.row) + dr;
    int col = static_cast<int>(position.col) + dc;

    while (in_bounds_signed(board, row, col)) {
        const Position current{
            static_cast<std::size_t>(row),
            static_cast<std::size_t>(col),
        };
        const Cell cell = board.at(current);

        // 相手の石が続く間は挟める候補として数える
        if (cell == enemy) {
            ++run;
            row += dr;
            col += dc;
            continue;
        }

        // 自分の石で閉じた時だけ挟めたことになる。空や盤外で閉じた時は挟めない
        if (cell == own && run > 0) {
            return run;
        }
        return 0;
    }

    // 盤外まで届いた時は挟めない
    return 0;
}

}  // namespace

/*
{
  "責務": { "flips_for_move": "手番側が指した時に裏返る相手の石の位置を全方向分まとめて求める" },
  "処理": [
    "着手マスが盤内の空きでなければ空の結果を返す",
    "8方向それぞれについて挟める石の数を求める",
    "挟める石の数だけ、着手位置から方向に沿った座標を結果へ直接追加する"
  ],
  "引数": {
    "board": "現在の盤面",
    "position": "着手するマス",
    "player": "着手する側"
  },
  "戻り値": { "flips": "裏返る相手の石の位置。合法でなければ空" },
  "副作用": {},
  "エラー": {},
  "補足": [
    "方向ごとの一時vectorは作らない",
    "合法か否かだけを知りたい時は is_legal_move を使う"
  ]
}
*/
std::vector<Position> flips_for_move(
    const Board& board,
    Position position,
    Player player) {
    std::vector<Position> flips;

    if (!board.in_bounds(position) || board.at(position) != Cell::Empty) {
        return flips;
    }

    const Cell own = to_cell(player);
    const Cell enemy = to_cell(opponent(player));

    for (const auto [dr, dc] : kDirections) {
        const int run = capture_run_length(board, position, dr, dc, own, enemy);
        // 挟める石の座標を着手位置から順に結果へ追加する
        for (int step = 1; step <= run; ++step) {
            flips.push_back(Position{
                static_cast<std::size_t>(static_cast<int>(position.row) + dr * step),
                static_cast<std::size_t>(static_cast<int>(position.col) + dc * step),
            });
        }
    }

    return flips;
}

/*
{
  "責務": { "is_legal_move": "指定の側がマスに打てるか（1つでも石を裏返せるか）を判定する" },
  "処理": [
    "着手マスが盤内の空きでなければ不合法とする",
    "8方向を順に調べ、挟める方向が1つでもあれば合法とする",
    "裏返す石の座標は作らない"
  ],
  "引数": {
    "board": "現在の盤面",
    "position": "判定するマス",
    "player": "着手する側"
  },
  "戻り値": { "legal": "合法ならtrue" },
  "副作用": {},
  "エラー": {},
  "補足": [
    "合法手の有無だけを調べるため、方向ごとの一時vectorを確保しない",
    "結果は flips_for_move の結果が空か否かと一致する"
  ]
}
*/
bool is_legal_move(
    const Board& board,
    Position position,
    Player player) {
    if (!board.in_bounds(position) || board.at(position) != Cell::Empty) {
        return false;
    }

    const Cell own = to_cell(player);
    const Cell enemy = to_cell(opponent(player));

    // 1方向でも挟めれば合法なので、見つけた時点で打ち切る
    for (const auto [dr, dc] : kDirections) {
        if (capture_run_length(board, position, dr, dc, own, enemy) > 0) {
            return true;
        }
    }
    return false;
}

std::vector<Position> legal_moves(
    const Board& board,
    Player player) {
    std::vector<Position> moves;

    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            const Position position{row, col};
            if (is_legal_move(board, position, player)) {
                moves.push_back(position);
            }
        }
    }

    return moves;
}

bool has_legal_move(
    const Board& board,
    Player player) {
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            if (is_legal_move(board, {row, col}, player)) {
                return true;
            }
        }
    }
    return false;
}

bool apply_move(
    Board& board,
    Position position,
    Player player) {
    const auto flips = flips_for_move(board, position, player);
    if (flips.empty()) {
        return false;
    }

    const Cell cell = to_cell(player);
    board.set(position, cell);
    for (const Position flipped : flips) {
        board.set(flipped, cell);
    }

    return true;
}

}  // namespace kadoka::othello::rules
