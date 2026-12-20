#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/search_budget.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::bitboard_exact {

/*
{
  "責務": { "BitboardExactMove": "合法手1つの完全読みの結果を保持する（ビットボード版）" },
  "フィールド": {
    "move": "指した手",
    "disc_difference": "手を指した後の完全読みの最終石差（手番側視点。手番側の石数マイナス相手の石数）"
  }
}
*/
struct BitboardExactMove {
    Position move{};
    int disc_difference{};
};

/*
{
  "責務": { "BitboardExactResult": "根の完全読みの結果を保持する（ビットボード版）。意味は holdout の ExactRootResult と同じ" },
  "フィールド": {
    "completed": "全ての合法手の厳密値が求まったか",
    "budget_exhausted": "ノード上限に達して打ち切ったか",
    "nodes": "使ったノード数の合計（全ての合法手の合計）",
    "moves": "求まった合法手の厳密値。completed が偽の時は空になる"
  }
}
*/
struct BitboardExactResult {
    bool completed{false};
    bool budget_exhausted{false};
    std::uint64_t nodes{};
    std::vector<BitboardExactMove> moves;
};

/*
{
  "責務": { "ExactSearchOptions": "完全読みの枝刈りと手の並べ替えの使用を指定する（#163）" },
  "フィールド": {
    "stability_cutoff": "確定石の数から石差の範囲を求め、窓の外に出るなら探索せずに切る枝刈りを使うか",
    "parity_ordering": "空きマスの連結領域の偶奇で、奇数の領域に入る手を先に読むか。測定でノード数が増えたため既定は偽"
  },
  "補足": [
    "どちらを切っても値（石差）は変わらず、ノード数の増減だけが変わる。既定は確定石の枝刈りだけ使う",
    "切った時の結果を比べられるように、枝刈りを個別に止められるようにしている"
  ]
}
*/
struct ExactSearchOptions {
    bool stability_cutoff{true};
    bool parity_ordering{false};
};

/*
{
  "責務": { "supports_board_size": "ビットボード版が扱える盤面サイズかを返す" },
  "処理": ["一辺が 8 以下（64 マス以内）の盤面なら扱える。6 と 8 がこれに当たる"],
  "引数": { "size": "盤の一辺" },
  "戻り値": { "bool": "扱えれば true" },
  "副作用": "なし",
  "補足": ["一辺が 10 以上の盤面は 64 ビットに入らないため、配列版を使う"]
}
*/
[[nodiscard]] bool supports_board_size(std::size_t size) noexcept;

/*
{
  "責務": { "solve_root": "手番側の全合法手について、終局までの厳密な石差をビットボードの完全読みで求める" },
  "処理": [
    "盤を手番側と相手のビットに直し、8 マス幅の固定のビット配置で扱う",
    "合法手は、指した後の相手の合法手が少ない順に並べて読む（同数なら盤のマス順）",
    "置換表（局面の完全な鍵で照合）と PVS（2 手目以降は null window）で読む",
    "全合法手の合計ノード数が max_nodes に達したら打ち切り、completed を偽にする"
  ],
  "引数": {
    "board": "根の盤面（一辺は 8 以下）",
    "side": "根の手番（この側が指す）",
    "max_nodes": "全合法手の合計ノード上限。0 なら直ちに打ち切る"
  },
  "戻り値": { "BitboardExactResult": "厳密値の結果。合法手が無い時は completed を真にし moves を空にする" },
  "エラー": { "std::invalid_argument": "盤の一辺が 8 を超える" },
  "副作用": "なし（時間は使わず、ノード数だけで打ち切るため同じ入力なら結果は再現する）",
  "補足": [
    "値の意味（手番側視点の石数差。空きマスは数えない）と、ノード上限の意味は配列版の solve_exact_root と同じ",
    "置換表は固定大きさで、max_nodes から決まる。鍵が違えば上書きする（決定的）"
  ]
}
*/
[[nodiscard]] BitboardExactResult solve_root(
    const Board& board,
    Player side,
    std::uint64_t max_nodes);

/*
{
  "責務": { "solve_root (options)": "枝刈りと並べ替えの使用を指定して、手番側の全合法手の厳密な石差を求める（#163）" },
  "処理": [
    "options の枝刈りと並べ替えを使う以外は、引数だけの solve_root と同じ",
    "値は options によらず同じになる（枝刈りは窓の外の値だけを切るため）。ノード数だけが変わる"
  ],
  "引数": {
    "board": "根の盤面（一辺は 8 以下）",
    "side": "根の手番（この側が指す）",
    "max_nodes": "全合法手の合計ノード上限。0 なら直ちに打ち切る",
    "options": "枝刈りと並べ替えの使用"
  },
  "戻り値": { "BitboardExactResult": "厳密値の結果" },
  "エラー": { "std::invalid_argument": "盤の一辺が 8 を超える" },
  "副作用": "なし"
}
*/
[[nodiscard]] BitboardExactResult solve_root(
    const Board& board,
    Player side,
    std::uint64_t max_nodes,
    const ExactSearchOptions& options);

/*
{
  "責務": { "proven_stable_discs": "指定した側の石のうち、反転しないと証明できる石（確定石）をマス集合で返す（#163）" },
  "処理": [
    "確定石の判定は stable_evaluator の compute_proven_mask と同じ保守的な規則で行う（4 本の線の各々で、片側が盤外か同色の確定石）",
    "最小不動点を、ビット演算の反復で求める"
  ],
  "引数": {
    "board": "判定する盤面（一辺は 8 以下）",
    "owner": "確定石を調べる側"
  },
  "戻り値": { "uint64_t": "確定石のマス集合（マスの添字は row * 8 + col）" },
  "エラー": { "std::invalid_argument": "盤の一辺が 8 を超える" },
  "副作用": "なし",
  "補足": ["近似の確定石（辺の接続だけで見る等）は使わない。下限の見積もりとして確かな集合だけを返す"]
}
*/
[[nodiscard]] std::uint64_t proven_stable_discs(const Board& board, Player owner);

/*
{
  "責務": { "exact_completion_status": "ビットボード版の完全読みの結果を、探索の停止理由（CompletionStatus）へ写す" },
  "処理": [
    "completed が真なら Complete を返す（全ての合法手の厳密値が求まった）",
    "completed が偽なら NodeLimit を返す（ノード上限などで途中で打ち切った。部分結果を exact として扱わない）"
  ],
  "引数": { "result": "solve_root が返した完全読みの結果" },
  "戻り値": { "CompletionStatus": "Complete か NodeLimit のどちらか" },
  "副作用": "なし",
  "補足": [
    "写像は停止理由を共有型で表すための対応だけで、教師や記録の値は変えない",
    "budget_exhausted は見ない。completed だけで判定する"
  ]
}
*/
[[nodiscard]] CompletionStatus exact_completion_status(const BitboardExactResult& result);

/*
{
  "責務": { "kSmallEmptiesMaxEmpties": "小さい完全読み（solve_small_root）が扱う空きマスの上限" },
  "補足": ["上限を超える局面は solve_small_root が std::invalid_argument で拒否する。通常の solve_root は対象外にしない"]
}
*/
inline constexpr std::size_t kSmallEmptiesMaxEmpties = 4;

/*
{
  "責務": { "solve_small_root": "空きマスが 4 以下の局面を、置換表・枝刈り・並べ替えなしで全て読み、全合法手の厳密な石差を求める（#185）" },
  "処理": [
    "盤を手番側と相手のビットに直し、合法手を盤のマス順に読む",
    "各合法手について、指した後の局面を枝刈りなしの全探索で読む。両者とも打てなければ終局（石差は空きを数えない）",
    "片側だけ打てる時は pass として相手番で読み、符号を反転する",
    "訪れた局面数の合計が max_nodes に達したら打ち切り、completed を偽にする"
  ],
  "引数": {
    "board": "根の盤面（一辺は 8 以下、空きマスは 4 以下）",
    "side": "根の手番（この側が指す）",
    "max_nodes": "訪れた局面数の合計上限。0 なら直ちに打ち切る"
  },
  "戻り値": { "BitboardExactResult": "solve_root と同じ意味の厳密値の結果。nodes は訪れた局面数の合計" },
  "エラー": {
    "std::invalid_argument": "盤の一辺が 8 を超える、または空きマスが kSmallEmptiesMaxEmpties を超える"
  },
  "副作用": "なし（同じ入力なら結果は再現する）",
  "補足": [
    "探索の順序と枝刈りが solve_root と違うため、ノード数は一致しない。値・手の並び・completed が一致することを solve_root との比較テストで確かめる",
    "合法手が無い根は completed を真にし moves を空にする（solve_root と同じ）"
  ]
}
*/
[[nodiscard]] BitboardExactResult solve_small_root(
    const Board& board,
    Player side,
    std::uint64_t max_nodes);

}  // namespace kadoka::othello::bitboard_exact
