#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>

#include "kadoka_othello/bitboard_exact.hpp"
#include "kadoka_othello/board.hpp"

using namespace kadoka::othello;

/*
{
  "責務": { "main": "標準の初期局面（先手番）を、指定の盤の一辺とノード上限でビットボードの完全読みにかけ、結果を key=value で出す" },
  "処理": [
    "引数: 盤の一辺（既定 6）と、ノード上限（既定 200000000）。CTest には入れない手動ツール",
    "初期配置の盤で bitboard_exact::solve_root を呼ぶ",
    "完了の有無・ノード数・経過時間・最善の石差（先手視点）を出す"
  ],
  "引数": { "argc": "引数の数", "argv": "盤の一辺、ノード上限（省略可）" },
  "戻り値": { "int": "終了コード。成功時は 0、引数が不正な時は 2" },
  "副作用": "標準出力に結果を書く。ファイルは作らない"
}
*/
int main(int argc, char** argv) {
    std::size_t size = 6;
    std::uint64_t budget = 200000000ULL;
    if (argc > 1) {
        size = static_cast<std::size_t>(std::strtoull(argv[1], nullptr, 10));
    }
    if (argc > 2) {
        budget = std::strtoull(argv[2], nullptr, 10);
    }
    if (size < 4 || size > 8 || size % 2 != 0 || budget == 0) {
        std::cerr << "usage: kadoka_bitboard_exact_tool [size 4|6|8] [max_nodes>0]\n";
        return 2;
    }

    Board start(size);
    start.reset();
    const auto begin = std::chrono::steady_clock::now();
    const bitboard_exact::BitboardExactResult result =
        bitboard_exact::solve_root(start, Player::Black, budget);
    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - begin).count();

    int best = 0;
    bool has_best = false;
    for (const bitboard_exact::BitboardExactMove& move : result.moves) {
        if (!has_best || move.disc_difference > best) {
            best = move.disc_difference;
            has_best = true;
        }
    }
    std::cout << "size=" << size
              << " max_nodes=" << budget
              << " completed=" << (result.completed ? 1 : 0)
              << " budget_exhausted=" << (result.budget_exhausted ? 1 : 0)
              << " nodes=" << result.nodes
              << " ms=" << elapsed_ms;
    if (result.completed && has_best) {
        std::cout << " best_disc_difference=" << best;
    }
    std::cout << "\n";
    return 0;
}
