#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/search_budget.hpp"
#include "kadoka_othello/types.hpp"

// standard Othello の exact solver の共通契約（#382）。
// misère（負けた方が勝ち）は終局の効用が逆なので、この名前空間の型・関数を使わない。
// misère は別の名前空間（kadoka::misere）で自前の契約を持つ。
namespace kadoka::othello::standard_exact {

/*
{
  "責務": { "kStandardExactSolverName・kBitboardExactSolverVersion": "ビットボード版 exact solver の名前と版。provenance に入れ、版が違う結果を取り違えないようにする" },
  "補足": ["solver の意味（値・pass・探索順）を変えたら版を上げる", "relabel の kExactSolverName（配列版）とは別の solver として区別する"]
}
*/
inline constexpr const char* kBitboardExactSolverName = "kadoka-bitboard-exact";
inline constexpr int kBitboardExactSolverVersion = 1;

/*
{
  "責務": { "ExactWdl": "手番側視点の勝敗引分け。石差の符号だけから決まる" },
  "フィールド": { "Loss": "石差が負", "Draw": "石差が 0", "Win": "石差が正" }
}
*/
enum class ExactWdl : std::uint8_t {
    Loss,
    Draw,
    Win,
};

/*
{
  "責務": { "wdl_from_disc_difference": "手番側視点の最終石差から WDL を決める唯一の関数" },
  "処理": ["正なら Win、0 なら Draw、負なら Loss を返す"],
  "引数": { "disc_difference": "手番側の石数マイナス相手の石数（空きマスは数えない）" },
  "戻り値": { "ExactWdl": "手番側視点の勝敗引分け" },
  "副作用": "なし"
}
*/
[[nodiscard]] ExactWdl wdl_from_disc_difference(int disc_difference) noexcept;

/*
{
  "責務": { "ExactSolverProvenance": "結果を作った solver の識別と設定を保持する" },
  "フィールド": {
    "solver_name": "solver の名前",
    "solver_version": "solver の版",
    "max_nodes": "要求したノード上限",
    "board_size": "盤の一辺"
  }
}
*/
struct ExactSolverProvenance {
    std::string solver_name;
    int solver_version{};
    std::uint64_t max_nodes{};
    std::size_t board_size{};
};

/*
{
  "責務": { "ExactSolveRequest": "exact solver への入力。盤・手番・ノード上限・要求する出力を持つ" },
  "フィールド": {
    "board": "根の盤面",
    "side": "根の手番",
    "max_nodes": "ノード上限。0 なら直ちに打ち切り exact にしない",
    "want_best_moves": "最善手集合を返すか",
    "want_move_values": "合法手ごとの石差を返すか"
  }
}
*/
struct ExactSolveRequest {
    Board board{8};
    Player side{Player::Black};
    std::uint64_t max_nodes{};
    bool want_best_moves{true};
    bool want_move_values{false};
};

/*
{
  "責務": { "ExactMoveValue": "合法手1つの厳密な最終石差" },
  "フィールド": { "move": "指した手", "disc_difference": "その手の後の最終石差（根の手番側視点）" }
}
*/
struct ExactMoveValue {
    Position move{};
    int disc_difference{};
};

/*
{
  "責務": { "ExactSolveResult": "exact solver の出力。exact が偽の時は値を持たない" },
  "フィールド": {
    "exact": "根の値が厳密に求まったか。部分結果は偽",
    "status": "停止理由（完了は Complete、ノード上限は NodeLimit）",
    "wdl": "手番側視点の勝敗引分け。exact が偽なら空",
    "disc_difference": "手番側視点の最終石差。exact が偽なら空",
    "best_moves": "石差が最大の手（盤のマス順）。pass・終局・未要求・exact が偽なら空",
    "move_values": "合法手ごとの石差（盤のマス順）。未要求・pass・終局・exact が偽なら空",
    "root_pass": "根の手番側だけ合法手が無く、相手が指す pass の根か",
    "terminal": "両者とも合法手が無い終局か",
    "nodes": "使ったノード数",
    "provenance": "solver 名・版・設定"
  }
}
*/
struct ExactSolveResult {
    bool exact{false};
    CompletionStatus status{CompletionStatus::NodeLimit};
    std::optional<ExactWdl> wdl;
    std::optional<int> disc_difference;
    std::vector<Position> best_moves;
    std::vector<ExactMoveValue> move_values;
    bool root_pass{false};
    bool terminal{false};
    std::uint64_t nodes{};
    ExactSolverProvenance provenance;
};

/*
{
  "責務": { "ExactSolver": "standard Othello の exact solver の抽象 I/F" },
  "補足": [
    "値は手番側視点の石差で、空きマスは数えない",
    "片側だけ合法手が無ければ pass、両者無ければ終局として扱う",
    "misère はこの I/F を実装しない"
  ]
}
*/
class ExactSolver {
public:
    virtual ~ExactSolver() = default;

    /*
    {
      "責務": { "solve": "根の局面を exact に解く" },
      "引数": { "request": "盤・手番・ノード上限・要求出力" },
      "戻り値": { "ExactSolveResult": "厳密な結果。打ち切りなら exact を偽にする" },
      "エラー": { "std::invalid_argument": "solver が扱えない盤サイズ" }
    }
    */
    [[nodiscard]] virtual ExactSolveResult solve(const ExactSolveRequest& request) const = 0;
};

/*
{
  "責務": { "BitboardExactSolver": "bitboard_exact::solve_root を ExactSolver 契約で包むアダプタ（一辺 8 以下）" },
  "補足": ["根の pass と終局はこのアダプタが処理し、bitboard_exact の挙動は変えない"]
}
*/
class BitboardExactSolver final : public ExactSolver {
public:
    /*
    {
      "責務": { "solve": "ビットボード版で根を解き、WDL・石差・最善手集合・provenance を契約どおりに返す" },
      "処理": [
        "盤サイズが 8 を超えれば拒否する",
        "ノード上限が 0 なら exact にせず返す",
        "両者に合法手が無ければ終局として石数差を返す",
        "手番側だけ合法手が無ければ相手番で解き、符号を反転する（pass）",
        "それ以外は全合法手の最大石差を根の値とし、最大の手を最善手集合にする"
      ],
      "引数": { "request": "盤・手番・ノード上限・要求出力" },
      "戻り値": { "ExactSolveResult": "契約に沿った結果" },
      "エラー": { "std::invalid_argument": "盤の一辺が 8 を超える" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] ExactSolveResult solve(const ExactSolveRequest& request) const override;
};

}  // namespace kadoka::othello::standard_exact
