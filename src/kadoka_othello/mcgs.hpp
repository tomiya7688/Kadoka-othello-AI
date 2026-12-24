#pragma once

// Monte Carlo Graph Search（MCGS）の実験実装（Issue #168）。
// Tuned Tree（木）の探索を、同一局面を 1 ノードへ統合する DAG へ一般化する。
// 統計は「ノードの値の集計（W/D/L・石差）」と「辺の訪問数」と「prior」に分けて持つ。

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/pure_tree.hpp"
#include "kadoka_othello/tuned_tree.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::mcgs {

// グラフ内のノードの添字。根は 0
using NodeId = std::uint32_t;

// 根の添字
inline constexpr NodeId kRootNode = 0;

/*
{
  "責務": { "McgsConfig": "MCGS 探索の設定。試行上限・seed・PUCT 係数・分散の重み・統合と対称の切り替え・任意の prior と value を持つ" },
  "フィールド": {
    "playout_limit": "試行数の上限（選択・展開・playout・逆伝播が 1 試行）。1 以上",
    "seed": "乱数の seed。同じ seed・同じ設定なら結果は一致する",
    "exploration_c": "PUCT の探索係数 c",
    "variance_weight": "分散項の係数。0 なら分散を使わない",
    "merge_transpositions": "true なら同一局面を 1 ノードへ統合する（DAG）。false なら経路ごとにノードを作る（木と同じ・ablation 用）",
    "use_symmetry": "true なら D4 の 8 対称を同一視する（正準形の鍵）。false なら盤面そのものを鍵にする",
    "prior": "policy prior の関数。空なら一様分布",
    "value": "value の関数。空なら展開順は prior 順"
  },
  "補足": [
    "prior と value の型は Tuned Tree と同じものを使う",
    "merge_transpositions=false かつ use_symmetry=false の時、Tuned Tree と同じ入力で同じ訪問数になる（テストで確かめる）"
  ]
}
*/
struct McgsConfig {
    std::uint64_t playout_limit{1000};
    std::uint64_t seed{1};
    double exploration_c{1.0};
    double variance_weight{0.0};
    bool merge_transpositions{true};
    bool use_symmetry{true};
    tuned_tree::PolicyPriorFn prior;
    tuned_tree::ValueFn value;
};

/*
{
  "責務": { "McgsEdge": "親ノードから子ノードへの辺。着手（正準形の座標）・子への link・辺の訪問数を持つ" },
  "フィールド": {
    "move": "親の正準形での着手位置（対称変換で移した後の座標）",
    "child": "子ノードの添字。複数の親が同じ子を指しうる（DAG）",
    "visits": "この辺を通った試行数（辺ローカル。子の値の集計とは別に持つ）"
  },
  "補足": ["辺の訪問数は、親からこの子を選んだ回数だけを数える。子の全訪問数を共有しない（PUCT の意味を保つため）"]
}
*/
struct McgsEdge {
    Position move{};
    NodeId child{kRootNode};
    std::uint64_t visits{0};
};

/*
{
  "責務": { "McgsNode": "1 つの局面（手番を含む）を表すノード。値の集計・出る辺・同一局面の鍵を持つ" },
  "フィールド": {
    "key": "局面の鍵（正準形の直列化文字列、または盤面そのものの直列化）。同一局面の判定に使う",
    "side_to_move": "ノードの手番。パスの後は同じ手番になるが、鍵に手番を含めるので別の局面として区別する",
    "stones": "石の数。1 手ごとに 1 増えるので、辺の向きと非循環の検査に使う",
    "stats": "ノードの値の集計（訪問数・W/D/L・石差の合計）。全ての親から共有する",
    "edges": "出ている辺の並び（追加順）"
  }
}
*/
struct McgsNode {
    std::string key;
    Player side_to_move{Player::Black};
    std::uint32_t stones{0};
    PureTreeStats stats{};
    std::vector<McgsEdge> edges;
};

/*
{
  "責務": { "McgsMetrics": "1 回の探索で集めた計測値。試行・統合・ノード数・辺数・対称の計算回数などを持つ" },
  "フィールド": {
    "playouts": "実行した playout の数（上限と一致する）",
    "expansions": "新しく作った辺の数（展開の回数）",
    "transposition_hits": "展開した辺の先が既存のノードだった回数（統合で節約したノード作成）",
    "new_nodes": "新しく作ったノードの数（根を除く）",
    "max_depth": "選択が到達した最大の深さ（根は 0）",
    "node_count": "探索後のノード数（根を含む）",
    "edge_count": "探索後の辺の数",
    "shared_nodes": "親が 2 つ以上あるノードの数（多親の DAG 辺の数の目安）",
    "pass_edges": "手番が変わらない辺の数（相手がパスしたため同じ側がもう一度打つ辺）",
    "canonicalizations": "正準化（対称変換 8 通りの比較）を行った回数",
    "root_visits": "根の訪問数（playout 数と一致する）"
  }
}
*/
struct McgsMetrics {
    std::uint64_t playouts{0};
    std::uint64_t expansions{0};
    std::uint64_t transposition_hits{0};
    std::uint64_t new_nodes{0};
    std::uint64_t max_depth{0};
    std::size_t node_count{0};
    std::size_t edge_count{0};
    std::size_t shared_nodes{0};
    std::size_t pass_edges{0};
    std::uint64_t canonicalizations{0};
    std::uint64_t root_visits{0};
};

/*
{
  "責務": { "McgsSearchResult": "MCGS の結果。選んだ手・根の合法手ごとの成績・計測値を持つ" },
  "フィールド": {
    "best_move": "選んだ手（訪問数が最大の辺。同数なら平均価値、それも同じなら合法手の順序が早い方）。合法手が無い時は空",
    "root_moves": "根の合法手ごとの成績（Tuned Tree と同じ形式。合法手の列挙順）",
    "metrics": "計測値"
  }
}
*/
struct McgsSearchResult {
    std::optional<Position> best_move;
    std::vector<tuned_tree::TunedTreeRootMove> root_moves;
    McgsMetrics metrics;
};

/*
{
  "責務": { "McgsGraph": "局面を鍵で引く DAG のノード表。統合の有無を切り替え、値の集計と辺を管理する" },
  "処理": [
    "intern で局面のノードを探し、無ければ作る（統合しない時は常に作る）",
    "add_edge で親から子への辺を足す（多親を許す）",
    "record_path で経路上の全ノードへ対局結果を差分で加える",
    "check_invariants で、訪問数の合計・辺の向き（石数が 1 増える）・鍵の一意性を検査する"
  ],
  "補足": [
    "石数が必ず 1 増える辺だけを作るので、グラフは非循環である（循環の検査は石数の比較で行う）",
    "パスは相手番の合法手が無い時に同じ側が続けて打つ形なので、辺は必ず 1 手分の石数の増加を持つ"
  ]
}
*/
class McgsGraph {
public:
    /*
    {
      "責務": { "McgsGraph(merge, board_size, rules)": "統合の有無・盤面の一辺・規則を決めて、空のグラフを作る（根は探索が intern で作る）" },
      "引数": {
        "merge": "同じ鍵のノードを 1 つにするか",
        "board_size": "盤面の一辺",
        "rules": "勝敗規則の識別子"
      },
      "副作用": "なし（ノードは intern で作る）"
    }
    */
    McgsGraph(bool merge, std::size_t board_size, RulesetIdentity rules);

    /*
    {
      "責務": { "intern": "局面の鍵でノードを探し、無ければ作る。統合しない時は常に新しいノードを作る" },
      "引数": {
        "key": "局面の鍵",
        "side_to_move": "手番",
        "stones": "石の数"
      },
      "戻り値": { "pair<NodeId, bool>": "ノードの添字と、既存のノードを再利用したか（true なら既存）" },
      "副作用": "統合する時は鍵の表を更新する"
    }
    */
    std::pair<NodeId, bool> intern(const std::string& key, Player side_to_move, std::uint32_t stones);

    /*
    {
      "責務": { "add_edge": "親から子への辺を追加する。同じ着手の辺が既にあれば既存の辺を返す" },
      "引数": {
        "parent": "親ノード",
        "move": "親の正準形での着手位置",
        "child": "子ノード"
      },
      "戻り値": { "size_t": "辺の添字（親の edges の中の位置）" },
      "エラー": { "out_of_range": "親または子の添字が無い", "logic_error": "子の石数が親の石数より 1 多くない時（非循環の前提が崩れている）" }
    }
    */
    std::size_t add_edge(NodeId parent, Position move, NodeId child);

    /*
    {
      "責務": { "record_path": "経路上の全ノードへ、対局の結果を差分で加える" },
      "処理": ["各ノードの手番側から見た勝ち・引き分け・負けと石差を加える（record_result と同じ向き）"],
      "引数": {
        "path": "根から葉までのノードの添字の並び",
        "final_disc_diff_black": "終局時の黒の石数 - 白の石数",
        "variant": "勝敗規則"
      }
    }
    */
    void record_path(const std::vector<NodeId>& path, std::int64_t final_disc_diff_black, GameVariant variant);

    /*
    {
      "責務": { "node": "ノードを返す" },
      "エラー": { "out_of_range": "添字が無い" }
    }
    */
    [[nodiscard]] const McgsNode& node(NodeId id) const;

    /*
    {
      "責務": { "node_mut": "ノードを書き換え可能な参照で返す（探索が辺の訪問数を増やすため）" },
      "エラー": { "out_of_range": "添字が無い" }
    }
    */
    [[nodiscard]] McgsNode& node_mut(NodeId id);

    /*
    {
      "責務": { "node_count": "ノード数（根を含む）を返す" }
    }
    */
    [[nodiscard]] std::size_t node_count() const noexcept;

    /*
    {
      "責務": { "merge_transpositions": "同じ鍵を 1 ノードへ統合するかを返す" }
    }
    */
    [[nodiscard]] bool merge_transpositions() const noexcept;

    /*
    {
      "責務": { "check_invariants": "グラフの不変条件を検査する。違反があれば理由を reason へ書く" },
      "処理": [
        "各ノードで visits == wins + draws + losses",
        "各ノードで、辺の訪問数の合計 <= ノードの訪問数",
        "各辺で、子の石数 == 親の石数 + 1（非循環）",
        "同じ親に同じ着手の辺が 2 つ無い",
        "統合する時は、鍵が一意である"
      ],
      "引数": { "reason": "違反した時の理由を書く出力先" },
      "戻り値": { "bool": "全て満たせば true" }
    }
    */
    [[nodiscard]] bool check_invariants(std::string& reason) const;

    /*
    {
      "責務": { "count_shared_nodes": "親が 2 つ以上あるノードの数を数える" },
      "戻り値": { "size_t": "多親のノードの数" }
    }
    */
    [[nodiscard]] std::size_t count_shared_nodes() const;

    /*
    {
      "責務": { "count_edges": "全ノードの辺の数を数える" },
      "戻り値": { "size_t": "辺の数" }
    }
    */
    [[nodiscard]] std::size_t count_edges() const;

    /*
    {
      "責務": { "count_pass_edges": "手番が変わらない辺（パス相当）の数を数える" },
      "戻り値": { "size_t": "パス相当の辺の数" }
    }
    */
    [[nodiscard]] std::size_t count_pass_edges() const;

private:
    bool merge_{true};
    std::size_t board_size_{8};
    RulesetIdentity rules_{};
    std::vector<McgsNode> nodes_;
    std::unordered_map<std::string, NodeId> index_;  // 統合時の鍵から添字への表（鍵は正確な文字列で比べる）
};

/*
{
  "責務": { "run_mcgs_search": "根の局面から MCGS を試行上限まで行い、根の手を選ぶ（Issue #168 の実験）" },
  "処理": [
    "各試行で、PUCT に従って既存の辺を降り、未展開の合法手があれば 1 手展開して止まる",
    "展開先の局面が既にあれば統合して既存のノードへ辺を張る（merge_transpositions の時）",
    "葉から一様 playout で終局させ、経路上の全ノードへ結果を加える",
    "試行上限まで繰り返し、根の辺の訪問数が最大の手を選ぶ"
  ],
  "引数": {
    "root_board": "根の盤面（呼び出し側の盤面は変えない）",
    "root_side": "根の手番",
    "rules": "勝敗規則の識別子",
    "config": "探索の設定"
  },
  "戻り値": { "McgsSearchResult": "選んだ手・根の成績・計測値" },
  "副作用": "内部の乱数（seed から作る）とグラフを使う。呼び出し側の状態は変えない",
  "エラー": { "invalid_argument": "playout_limit が 0、または盤面の一辺が受理できない時" },
  "補足": [
    "merge_transpositions=false かつ use_symmetry=false の時は Tuned Tree と同じ選択規則で動く（同じ seed なら同じ訪問数）",
    "PUCT の親の訪問数はノードの集計、子の探索項は辺の訪問数を使う"
  ]
}
*/
[[nodiscard]] McgsSearchResult run_mcgs_search(
    const Board& root_board,
    Player root_side,
    RulesetIdentity rules,
    const McgsConfig& config);

}  // namespace kadoka::othello::mcgs
