#include "kadoka_othello/zobrist.hpp"

namespace kadoka::othello::zobrist {

namespace {

// 鍵の生成に使う固定の種（変えると置換表の hash が変わるため、変更は設計書と合わせて行う）
constexpr std::uint64_t kSeed = 0x6b61646f6b610001ULL;

/*
{
  "責務": { "splitmix64": "64 bit の値を混ぜて、別の散らばった 64 bit の値を返す（鍵の生成用）" },
  "引数": { "x": "入力の値" },
  "戻り値": { "uint64_t": "混ぜた値" },
  "副作用": "なし",
  "補足": ["constexpr なので、鍵の計算はコンパイル時にも実行時にも同じ結果になる"]
}
*/
constexpr std::uint64_t splitmix64(std::uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

/*
{
  "責務": { "cell_key": "盤面の一辺・マス・石の色ごとの鍵を返す" },
  "引数": {
    "size": "盤面の一辺",
    "row": "行",
    "col": "列",
    "player": "石の色（黒か白）"
  },
  "戻り値": { "uint64_t": "そのマスに、その色の石がある時の鍵" },
  "副作用": "なし"
}
*/
constexpr std::uint64_t cell_key(std::size_t size, std::size_t row, std::size_t col, Player player) {
    const std::uint64_t color = player == Player::Black ? 0 : 1;
    const std::uint64_t square = static_cast<std::uint64_t>(row) * 1024ULL + static_cast<std::uint64_t>(col);
    return splitmix64(splitmix64(kSeed + static_cast<std::uint64_t>(size)) + square * 4ULL + color);
}

/*
{
  "責務": { "size_key": "盤面の一辺の鍵を返す（空の盤面でも一辺ごとに hash を変える）" },
  "引数": { "size": "盤面の一辺" },
  "戻り値": { "uint64_t": "一辺の鍵" },
  "副作用": "なし"
}
*/
constexpr std::uint64_t size_key(std::size_t size) {
    return splitmix64(kSeed + 0x100ULL + static_cast<std::uint64_t>(size));
}

/*
{
  "責務": { "side_key": "手番の鍵を返す" },
  "引数": { "side_to_move": "手番" },
  "戻り値": { "uint64_t": "手番の鍵。黒と白で違う" },
  "副作用": "なし"
}
*/
constexpr std::uint64_t side_key(Player side_to_move) {
    return splitmix64(kSeed + 0x200ULL + (side_to_move == Player::Black ? 0ULL : 1ULL));
}

/*
{
  "責務": { "pass_key": "直前の手がパスだったことを表す鍵を返す" },
  "戻り値": { "uint64_t": "パスの鍵" },
  "副作用": "なし"
}
*/
constexpr std::uint64_t pass_key() {
    return splitmix64(kSeed + 0x300ULL);
}

}  // namespace

/*
{
  "責務": { "zobrist_hash": "盤面・手番・直前のパスの有無から、置換表で使う 64 bit の hash を作る" },
  "処理": [
    "黒石・白石のマスごとの鍵を、盤面の一辺を含めて xor する",
    "手番の鍵と、盤面の一辺の鍵を xor する",
    "直前の手がパスだった時は、パスの鍵を xor する（パス直後の局面は終局判定が変わるため別の鍵にする）"
  ],
  "引数": {
    "board": "盤面",
    "side_to_move": "手番",
    "previous_pass": "直前の手がパスだったか"
  },
  "戻り値": { "uint64_t": "局面の hash。空きマスは寄与しない" },
  "副作用": "なし"
}
*/
std::uint64_t zobrist_hash(const Board& board, Player side_to_move, bool previous_pass) {
    const std::size_t size = board.size();
    std::uint64_t hash = size_key(size) ^ side_key(side_to_move);
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            const Cell cell = board.at(Position{row, col});
            if (cell == Cell::Black) {
                hash ^= cell_key(size, row, col, Player::Black);
            } else if (cell == Cell::White) {
                hash ^= cell_key(size, row, col, Player::White);
            }
        }
    }
    if (previous_pass) {
        hash ^= pass_key();
    }
    return hash;
}

}  // namespace kadoka::othello::zobrist
