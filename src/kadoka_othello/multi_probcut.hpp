#pragma once

// 校正済み Multi-ProbCut（MPC 型 selective pruning, Issue #162）の校正・根の探索・比較実験。
// 校正は固定の合成局面（決定的な乱数）から最小二乗で求め、固定閾値の手書き MPC は使わない。
// 切りの判定本体は strong_search::negamax_impl（try_probcut）にあり、ここはそれを呼ぶ側だけを持つ。
// 既定では MPC は無効で、この層の関数を呼ばない限り探索の結果は従来と同じ。

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/probcut_config.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::multi_probcut {

/*
{
  "責務": { "SyntheticPosition": "校正と実験に使う、決定的に作った局面と手番" },
  "フィールド": { "board": "盤面（8x8）", "side": "手番" }
}
*/
struct SyntheticPosition {
    Board board{8};
    Player side{Player::Black};
};

/*
{
  "責務": { "make_synthetic_positions": "初期局面から決定的な乱数で合法手を選び、中盤の局面を count 個作る" },
  "処理": [
    "splitmix64 を seed から作り、各局面の手数を 8〜30 手の範囲で決める",
    "手番側に合法手が無ければパスし、両者とも無ければその局面は捨てる",
    "同じ seed と count なら、常に同じ局面の並びを返す"
  ],
  "引数": {
    "count": "作る局面の数",
    "seed": "乱数の種。校正と実験で別の種を使い、保留データを分ける"
  },
  "戻り値": { "vector<SyntheticPosition>": "count 個の局面（終局の局面は含まない）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<SyntheticPosition> make_synthetic_positions(std::size_t count, std::uint64_t seed);

/*
{
  "責務": { "default_calibration": "既定の校正（(浅い,深い) = (2,4)・(3,5)）を合成局面から求め、一度だけ計算して返す" },
  "処理": [
    "校正用の局面（seed 0x162・60 局面）を作る。3個に1個を検証データ、残りを訓練データにする",
    "各組について、浅い値と深い値を negamax_pvs_fixed_depth で全窓に読む（PVS の値は全窓の厳密値と一致する）",
    "訓練データで deep ≈ slope*shallow + intercept を最小二乗で求め、検証データの残差の RMS を sigma にする",
    "訓練データが 16 未満、または slope が正でない組は valid を偽にする"
  ],
  "戻り値": { "const vector<ProbCutEntry>&": "浅い深さの順に並んだ校正の組" },
  "副作用": "初回の呼び出しで探索を行う（静的な変数に保存し、以後は再計算しない）",
  "補足": ["実際の係数と sigma は doc/multi-probcut.md に記録している"]
}
*/
[[nodiscard]] const std::vector<probcut::ProbCutEntry>& default_calibration();

/*
{
  "責務": { "enabled_default_config": "既定の校正を使う、有効な MPC の設定を作る" },
  "戻り値": { "ProbCutConfig": "enabled が真で、entries に default_calibration() を入れた設定（confidence・min_empties・value_limit は既定値）" }
}
*/
[[nodiscard]] probcut::ProbCutConfig enabled_default_config();

/*
{
  "責務": { "RootProbCutResult": "根の1回の探索の結果（最善手・値・ノード数）" },
  "フィールド": {
    "has_move": "根に合法手があるか",
    "best_move": "最善手（同点は生成順で先に出た手）",
    "value": "最善手の手番側視点の値（根の厳密な値。MPC が有効でも、切りで誤った値になり得る）",
    "nodes": "探索で使ったノード数（浅い探索・監査の分を含む）"
  }
}
*/
struct RootProbCutResult {
    bool has_move{false};
    Position best_move{};
    int value{0};
    std::uint64_t nodes{0};
};

/*
{
  "責務": { "search_root_probcut": "根の全合法手を alpha-beta（根の窓を狭めながら）で読み、MPC の設定の有無で比べられる結果を返す" },
  "処理": [
    "根の各手を、これまでの最良値を alpha として読む。最良値より大きい手だけが最善の候補になる（最善手と最善値は窓の外の境界に影響されない）",
    "子の節は strong_search::negamax_fixed_depth で読み、config が有効なら MPC が子孫の節で働く",
    "根の節では MPC を適用しない（根は常に厳密に読む）"
  ],
  "引数": {
    "board": "根の盤面",
    "side": "根の手番",
    "depth": "根の手を含む読みの深さ（1 以上）",
    "config": "MPC の設定。null なら MPC を使わない",
    "stats": "MPC の統計の書き出し先。null なら書かない"
  },
  "戻り値": { "RootProbCutResult": "合法手が無ければ has_move が偽" },
  "副作用": "stats の件数を増やす"
}
*/
[[nodiscard]] RootProbCutResult search_root_probcut(
    const Board& board,
    Player side,
    std::size_t depth,
    const probcut::ProbCutConfig* config,
    probcut::ProbCutStats* stats);

/*
{
  "責務": { "ProbCutExperimentRow": "1局面で、MPC の無効と有効を比べた結果" },
  "フィールド": {
    "index": "局面の番号",
    "off_move": "MPC 無効の最善手", "off_value": "MPC 無効の値", "off_nodes": "MPC 無効のノード数",
    "on_move": "MPC 有効の最善手", "on_value": "MPC 有効の値", "on_nodes": "MPC 有効のノード数",
    "same_move": "最善手が一致したか", "same_value": "値が一致したか",
    "stats": "MPC 有効の探索の試行・採用・監査の件数"
  }
}
*/
struct ProbCutExperimentRow {
    std::size_t index{0};
    Position off_move{};
    int off_value{0};
    std::uint64_t off_nodes{0};
    Position on_move{};
    int on_value{0};
    std::uint64_t on_nodes{0};
    bool same_move{false};
    bool same_value{false};
    probcut::ProbCutStats stats{};
};

/*
{
  "責務": { "ProbCutExperimentSummary": "実験の行の集計（一致率・平均の値の差・ノード数の比・統計の合計）" },
  "フィールド": {
    "positions": "局面数",
    "same_move_count": "最善手が一致した局面数",
    "same_value_count": "値が一致した局面数",
    "mean_abs_value_diff": "値の差の絶対値の平均",
    "off_nodes_total": "MPC 無効のノード数の合計",
    "on_nodes_total": "MPC 有効のノード数の合計",
    "node_ratio": "on_nodes_total ÷ off_nodes_total（0 なら 0）",
    "stats_total": "MPC 有効の統計の合計"
  }
}
*/
struct ProbCutExperimentSummary {
    std::size_t positions{0};
    std::size_t same_move_count{0};
    std::size_t same_value_count{0};
    double mean_abs_value_diff{0.0};
    std::uint64_t off_nodes_total{0};
    std::uint64_t on_nodes_total{0};
    double node_ratio{0.0};
    probcut::ProbCutStats stats_total{};
};

/*
{
  "責務": { "run_probcut_experiment": "同じ局面の集合で、MPC 無効と有効の根の探索を行い、局面ごとの差を返す" },
  "処理": [
    "各局面について search_root_probcut を config なし（無効）と config あり（有効）で1回ずつ読む",
    "最善手・値・ノード数を並べ、一致の有無を記録する"
  ],
  "引数": {
    "positions": "局面の集合（make_synthetic_positions の結果など）",
    "depth": "根の読みの深さ",
    "config": "有効にする MPC の設定（enabled は真で渡す）"
  },
  "戻り値": { "vector<ProbCutExperimentRow>": "局面の順の行" },
  "副作用": "なし（統計は行の中に入れる）"
}
*/
[[nodiscard]] std::vector<ProbCutExperimentRow> run_probcut_experiment(
    const std::vector<SyntheticPosition>& positions,
    std::size_t depth,
    const probcut::ProbCutConfig& config);

/*
{
  "責務": { "summarize_probcut_experiment": "実験の行を集計する" },
  "引数": { "rows": "run_probcut_experiment の行" },
  "戻り値": { "ProbCutExperimentSummary": "一致率・平均の差・ノード数の比・統計の合計" }
}
*/
[[nodiscard]] ProbCutExperimentSummary summarize_probcut_experiment(const std::vector<ProbCutExperimentRow>& rows);

}  // namespace kadoka::othello::multi_probcut
