#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/pure_tree.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::tuned_tree {

/*
{
  "責務": { "tuned_tree": "Pure Tree の統計を使い、UCT/PUCT（任意の policy prior・任意の value・分散つき exploration）で選択する探索の名前空間（Issue #115）" },
  "補足": [
    "木の記憶は Pure Tree（PureTree）をそのまま使い、統計を二重に持たない",
    "選択は PUCT 形の式で、prior を省くと一様分布になる。value を省くと展開順は prior 順になる",
    "乱数は seed から作る内部の乱数だけを使い、同じ入力と seed なら同じ木になる",
    "Pure Tree（一様な playout の木）とは別の探索。同じ試行数での強さの比較（gate）は実対局が要るため本ファイルの範囲外"
  ]
}
*/

/*
{
  "責務": { "PolicyPriorFn": "局面の合法手ごとの事前分布（policy prior）を返す任意の関数の型" },
  "引数": {
    "board": "親の局面",
    "side_to_move": "親の手番（合法手を打つ側）",
    "legal_moves": "親の合法手（並びは合法手の列挙順）"
  },
  "戻り値": { "vector<double>": "合法手と同じ長さの非負の値。合計が 0 なら一様分布として扱う（正規化は探索側で行う）" }
}
*/
using PolicyPriorFn = std::function<std::vector<double>(const Board& board, Player side_to_move, const std::vector<Position>& legal_moves)>;

/*
{
  "責務": { "ValueFn": "局面の価値（手番側から見た勝率の推定、0 から 1）を返す任意の関数の型" },
  "引数": {
    "board": "評価する局面",
    "side_to_move": "評価する局面の手番"
  },
  "戻り値": { "double": "手番側から見た価値。0 は負け、0.5 は互角、1 は勝ち" },
  "補足": ["本探索では展開順の決定にだけ使う。統計（W/D/L）は playout の結果だけで決まる"]
}
*/
using ValueFn = std::function<double(const Board& board, Player side_to_move)>;

/*
{
  "責務": { "UnvisitedQInit": "未訪問（未展開）の合法手に、探索の選択で使う初期 Q の作り方（#169）" },
  "値": {
    "zero": "0 で置く（未訪問の手を最も選ばれにくくする）",
    "parent_value": "親ノードの平均価値（親の手番側から見た値）で置く",
    "network_value": "value 関数（ネットワークの推定）で置く。value が無ければ親の平均価値",
    "sibling_mean": "展開済みの兄弟の訪問数つき平均価値で置く。兄弟が無ければ親の平均価値",
    "conservative": "min(親の平均価値, network 推定) から conservative_margin を引き、0 以上に切る（過大評価を避ける）"
  },
  "補足": ["どの値も親の手番側から見た 0 から 1 の価値として扱う"]
}
*/
enum class UnvisitedQInit : std::uint8_t {
    zero,
    parent_value,
    network_value,
    sibling_mean,
    conservative,
};

/*
{
  "責務": { "ProgressiveStage": "progressive simulation の段階の 1 行。学習ステップがこの値以上になると、試行上限をこの値にする（#169）" },
  "フィールド": {
    "from_step": "この段階が始まる学習ステップ（以上）",
    "playouts": "この段階の試行上限（1 以上）"
  }
}
*/
struct ProgressiveStage {
    std::uint64_t from_step{0};
    std::uint64_t playouts{1};
};

/*
{
  "責務": { "TunedTreeConfig": "Tuned Tree 探索の設定。試行上限・乱数 seed・exploration 係数・分散の重み・任意の prior と value を持つ" },
  "フィールド": {
    "playout_limit": "探索の試行数の上限（1 回の選択・展開・playout・逆伝播が 1 試行）。1 以上",
    "seed": "乱数の seed。同じ seed なら同じ結果になる",
    "exploration_c": "PUCT の探索係数 c。0 なら探索項を消す",
    "variance_weight": "分散項の係数。0 なら分散を使わない（UCB-V 形の項を加える）",
    "prior": "policy prior の関数。空なら一様分布",
    "value": "value の関数。空なら展開順は prior 順",
    "unvisited_q": "未訪問の手の初期 Q の方式。空なら従来の展開順（全手展開してから PUCT）",
    "conservative_margin": "conservative 初期化で引く余裕（0 から 1）",
    "progressive_schedule": "progressive simulation の段階表（from_step 昇順）。空なら playout_limit を固定で使う",
    "training_step": "現在の学習ステップ。段階表の段階を選ぶのに使う"
  },
  "補足": ["設定は値ごと差し替えられる。探索中には変えない", "unvisited_q と progressive_schedule は既定で無効（従来の動きと一致する）"]
}
*/
struct TunedTreeConfig {
    std::uint64_t playout_limit{1000};
    std::uint64_t seed{1};
    double exploration_c{1.0};
    double variance_weight{0.0};
    PolicyPriorFn prior;
    ValueFn value;
    // 未訪問の手の初期 Q の作り方。空なら従来の「全手を展開してから PUCT」の動きを保つ（#169）
    std::optional<UnvisitedQInit> unvisited_q;
    // conservative 初期化で引く余裕（0 以上、1 以下）
    double conservative_margin{0.1};
    // progressive simulation の段階表（from_step 昇順）。空なら playout_limit を固定で使う（#169）
    std::vector<ProgressiveStage> progressive_schedule;
    // 現在の学習ステップ。progressive_schedule の段階を選ぶのに使う（#169）
    std::uint64_t training_step{0};
};

/*
{
  "責務": { "TunedTreeMetrics": "1 回の探索で集めた計測値。試行数・展開数・深さ・木のノード数を持つ" },
  "フィールド": {
    "playouts": "実行した playout（試行）の数。設定の上限と一致する",
    "expansions": "新しく作った子ノード（辺）の数",
    "max_depth": "選択が到達した最大の深さ（根は 0）",
    "node_count": "探索後の木のノード数（根を含む）",
    "root_visits": "根の訪問数。合法手がある時は playouts と一致する",
    "value_evaluations": "value 関数を呼んだ回数（展開順と未訪問 Q の推定に使う。計算量会計用）",
    "effective_playout_limit": "progressive schedule を適用した後の試行上限（provenance 用）"
  }
}
*/
struct TunedTreeMetrics {
    std::uint64_t playouts{0};
    std::uint64_t expansions{0};
    std::uint64_t max_depth{0};
    std::size_t node_count{0};
    std::uint64_t root_visits{0};
    std::uint64_t value_evaluations{0};
    std::uint64_t effective_playout_limit{0};
};

/*
{
  "責務": { "TunedTreeRootMove": "根の合法手 1 つ分の成績。着手・訪問数・根側から見た平均価値・分散・prior を持つ" },
  "フィールド": {
    "move": "根の着手",
    "visits": "この着手の辺を通った試行数",
    "value": "根の手番側から見た平均価値（0 から 1）。試行が無い時は 0.5",
    "variance": "根の手番側から見た価値の分散（母分散）。試行が無い時は 0",
    "prior": "探索で使った事前分布の値（正規化後）"
  }
}
*/
struct TunedTreeRootMove {
    Position move{};
    std::uint64_t visits{0};
    double value{0.5};
    double variance{0.0};
    double prior{0.0};
};

/*
{
  "責務": { "TunedTreeSearchResult": "探索の結果。選んだ手・根の合法手ごとの成績・計測値・木の直列化を持つ" },
  "フィールド": {
    "best_move": "選んだ手（訪問数が最大の子。同数なら平均価値、それも同じなら着手の順序が早い方）。合法手が無い時は空",
    "root_moves": "根の合法手ごとの成績（合法手の列挙順）",
    "metrics": "計測値",
    "tree_text": "探索後の Pure Tree の直列化（同じ入力・seed なら一致する）"
  }
}
*/
struct TunedTreeSearchResult {
    std::optional<Position> best_move;
    std::vector<TunedTreeRootMove> root_moves;
    TunedTreeMetrics metrics;
    std::string tree_text;
};

/*
{
  "責務": { "progressive_playout_limit": "学習ステップに応じた試行上限を返す（progressive simulation、#169）" },
  "処理": [
    "progressive_schedule が空なら playout_limit をそのまま返す",
    "空でなければ、training_step 以下で from_step が最大の段階の playouts を返す",
    "training_step がどの段階にも届かない時は、先頭の段階の playouts を返す"
  ],
  "引数": { "config": "探索の設定（schedule・training_step・playout_limit を使う）" },
  "戻り値": { "uint64_t": "この探索で使う試行上限" },
  "エラー": { "invalid_argument": "schedule が from_step 昇順でない、または playouts が 0 の段階を含む時" }
}
*/
[[nodiscard]] std::uint64_t progressive_playout_limit(const TunedTreeConfig& config);

/*
{
  "責務": { "unvisited_q_estimate": "未訪問の手の初期 Q を、指定の方式で 0 から 1 の値として返す（#169）" },
  "処理": [
    "方式ごとに、zero は 0、parent_value は親の平均価値、network_value は network 推定、sibling_mean は兄弟の平均、conservative は min(親, network) から margin を引いて 0 以上に切る"
  ],
  "引数": {
    "init": "初期化の方式",
    "parent_value": "親の手番側から見た平均価値（0 から 1）",
    "sibling_mean": "展開済みの兄弟の平均価値。兄弟が無い時は parent_value を渡す",
    "network_value": "value 関数による推定（親の手番側から見た値）。value が無い時は parent_value を渡す",
    "conservative_margin": "conservative で引く余裕"
  },
  "戻り値": { "double": "初期 Q（0 から 1）" }
}
*/
[[nodiscard]] double unvisited_q_estimate(
    UnvisitedQInit init,
    double parent_value,
    double sibling_mean,
    double network_value,
    double conservative_margin) noexcept;

/*
{
  "責務": { "unvisited_puct_score": "未訪問（未展開）の手の選択点数を、PUCT 形の式で返す（#169）" },
  "処理": ["初期 Q + c · prior · sqrt(親の訪問数)（子の訪問数は 0 として扱う）"],
  "引数": {
    "q": "初期 Q（親の手番側から見た値）",
    "prior": "この手の事前分布（正規化後）",
    "parent_visits": "親の訪問数",
    "exploration_c": "探索係数 c"
  },
  "戻り値": { "double": "選択点数。大きいほど選ばれやすい" }
}
*/
[[nodiscard]] double unvisited_puct_score(double q, double prior, std::uint64_t parent_visits, double exploration_c) noexcept;

/*
{
  "責務": { "puct_score": "1 つの子の選択点数を返す（UCT/PUCT の式に分散項を加えたもの）" },
  "処理": [
    "親の手番から見た平均価値 Q を求める（子の手番が親と違えば 1 - 子の平均価値）",
    "探索項 c · prior · sqrt(親の訪問数) / (1 + 子の訪問数) を加える",
    "variance_weight が正なら、分散項 variance_weight · sqrt(分散 · ln(親の訪問数) / 子の訪問数) を加える"
  ],
  "引数": {
    "child": "子ノードの統計（子の手番側から見たもの）",
    "child_side_is_parent_side": "子の手番が親の手番と同じか（パスの時だけ真）",
    "parent_visits": "親の訪問数",
    "prior": "この子の事前分布（正規化後、0 以上）",
    "config": "探索の設定（exploration_c と variance_weight だけを使う）"
  },
  "戻り値": { "double": "選択点数。大きいほど選ばれやすい" },
  "補足": ["子の訪問数が 0 の時は探索項を無限大として扱う（未訪問の子を優先する）"]
}
*/
[[nodiscard]] double puct_score(
    const PureTreeStats& child,
    bool child_side_is_parent_side,
    std::uint64_t parent_visits,
    double prior,
    const TunedTreeConfig& config) noexcept;

/*
{
  "責務": { "run_tuned_tree_search": "Pure Tree を木の記憶として、PUCT の選択・展開・playout・逆伝播を試行上限まで繰り返し、根の手を選ぶ（Issue #115）" },
  "処理": [
    "根の合法手を、prior の大きい順に 1 つずつ展開する（展開は 1 試行 1 手）",
    "全ての合法手を展開し終えたノードでは、puct_score が最大の子へ降りる",
    "葉（展開した子、または合法手が無いノード）から一様 playout で終局させ、石差を葉から根まで加える",
    "試行上限まで繰り返し、最後に根の子の訪問数で手を選ぶ",
    "unvisited_q が空の時は上の展開順。値があれば、未展開の手と展開済みの子を同じ点数で比べ、最大の方へ進む（#169）",
    "試行上限は progressive_playout_limit で決める（schedule が空なら playout_limit）"
  ],
  "引数": {
    "root_board": "根の盤面（呼び出し側の盤面は変更しない）",
    "root_side": "根の手番",
    "rules": "勝敗規則の識別子",
    "config": "探索の設定"
  },
  "戻り値": { "TunedTreeSearchResult": "選んだ手・根の成績・計測値・木の直列化" },
  "副作用": "内部の乱数（seed から作る）と木を使う。呼び出し側の状態は変えない",
  "エラー": { "invalid_argument": "試行上限が 0、schedule が不正、盤面の一辺が受理できない時（PureTree の構築で検出する）" },
  "補足": [
    "試行数 = playout 数。根の訪問数は合法手がある時に試行数と一致する",
    "合法手が無い根は best_move を空にして、playout だけを行わず返す"
  ]
}
*/
[[nodiscard]] TunedTreeSearchResult run_tuned_tree_search(
    const Board& root_board,
    Player root_side,
    RulesetIdentity rules,
    const TunedTreeConfig& config);

}  // namespace kadoka::othello::tuned_tree
