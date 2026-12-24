#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

// Pure Tree の直列化書式の版。書式を変える時はこの値を上げる
inline constexpr std::uint32_t kPureTreeFormatVersion = 1;

// ノードの添字。根は 0 で、子は追加された順に連番になる
using PureTreeNodeId = std::uint32_t;

// 根の添字
inline constexpr PureTreeNodeId kPureTreeRootId = 0;

// 親が無いことを表す添字（根の parent に入れる）
inline constexpr PureTreeNodeId kPureTreeNoParent = 0xffffffffU;

/*
{
  "責務": { "PureTreeStats": "1つのノードで集めた統計（訪問数・W/D/L・石差の合計）" },
  "フィールド": {
    "visits": "そのノードを通った対局数",
    "wins": "ノードの手番側から見た勝ちの数",
    "draws": "ノードの手番側から見た引き分けの数",
    "losses": "ノードの手番側から見た負けの数",
    "final_disc_diff_sum": "ノードの手番側から見た終局時の石差の合計（黒の石数 - 白の石数 を手番側の符号へ直したもの）"
  },
  "補足": [
    "不変条件: visits == wins + draws + losses",
    "統計は record_result で差分として加えるだけなので、再計算は要らない（incremental update）"
  ]
}
*/
struct PureTreeStats {
    std::uint64_t visits{0};
    std::uint64_t wins{0};
    std::uint64_t draws{0};
    std::uint64_t losses{0};
    std::int64_t final_disc_diff_sum{0};
};

/*
{
  "責務": { "PureTreeEdge": "親から子への辺。着手と子ノードへの link を持つ" },
  "フィールド": {
    "move": "親の局面での着手位置",
    "child": "子ノードの添字"
  },
  "補足": [
    "辺の統計は、link 先の子ノードの統計（その辺を通った対局数など）で表す。辺に別の統計は持たない"
  ]
}
*/
struct PureTreeEdge {
    Position move{};
    PureTreeNodeId child{kPureTreeRootId};
};

/*
{
  "責務": { "PureTreeNode": "経路（根からの着手列）で識別される1つの局面ノードと、その統計・子への辺" },
  "フィールド": {
    "parent": "親ノードの添字。根は kPureTreeNoParent",
    "move_from_parent": "親から、このノードへ来た着手位置。根では未使用（既定値）",
    "side_to_move": "このノードの局面の手番",
    "position_key": "局面の鍵（canonical_position_key の値）。対称な局面は同じ鍵になる",
    "stats": "このノードの統計",
    "children": "子への辺の並び。着手の追加順"
  },
  "補足": [
    "ノードの同一性は経路（根からの着手列）で決まる。同じ局面でも経路が違えば別のノード",
    "局面の同一性は position_key で判定する（対称変換で同じ局面は同じ鍵）"
  ]
}
*/
struct PureTreeNode {
    PureTreeNodeId parent{kPureTreeNoParent};
    Position move_from_parent{};
    Player side_to_move{Player::Black};
    std::uint64_t position_key{0};
    PureTreeStats stats{};
    std::vector<PureTreeEdge> children;
};

/*
{
  "責務": { "canonical_position_key": "局面の同一性の鍵。対称変換で同じになる局面は同じ鍵を返す（#113 の同一性方針）" },
  "処理": [
    "canonicalize_position_identity で正準形にする",
    "正準形の position_identity_hash を返す"
  ],
  "引数": { "identity": "局面の同一性（規則・盤面の大きさ・手番・盤面）" },
  "戻り値": { "uint64": "局面の鍵。版が変わるまで変わらない" },
  "補足": ["規則・手番・盤面の大きさが違う局面は、盤面が同じでも別の鍵になる"]
}
*/
[[nodiscard]] std::uint64_t canonical_position_key(const PositionIdentity& identity);

/*
{
  "責務": { "PureTree": "経路で識別される学習可能な木。ノードごとに W/D/L・石差・訪問数を持ち、対局結果を根から葉まで差分で加える" },
  "処理": [
    "根の局面から作る。最初は子のない空の木（全ノードの統計は 0）",
    "add_child で着手を辺として追加し、record_result で対局結果を経路へ加える",
    "serialize と parse で、版つきの書式に相互変換する"
  ],
  "フィールド": {
    "rules": "木全体の勝敗規則（根の局面と同じ）",
    "board_size": "木全体の盤面の一辺（6・8・10 などの偶数）",
    "nodes": "ノードの並び。添字 0 が根"
  },
  "補足": [
    "規則の違う局面を同じ木へ入れない（add_child は局面の鍵で確かめる）",
    "統計の向きはノードの手番側。勝敗は規則（標準・misère）で決める"
  ]
}
*/
class PureTree {
public:
    // 根の局面から、子のない空の木を作る
    // 引数: root は根の局面。盤面の一辺が受理できる値であること
    // エラー: invalid_argument（盤面の一辺が受理できない時）
    explicit PureTree(const PositionIdentity& root);

    // 辺（着手）を追加し、子ノードの添字を返す。同じ着手の辺が既にあれば既存の子を返す
    // 引数: parent は親ノード、move は親の局面での着手、child_identity は着手後の局面
    // エラー: out_of_range（親の添字が無い）、invalid_argument（着手が盤面の外、規則・盤面の大きさが違う、既存の辺と局面の鍵が違う）
    PureTreeNodeId add_child(PureTreeNodeId parent, Position move, const PositionIdentity& child_identity);

    // 対局結果を、葉から根までの全ノードへ加える（incremental update）
    // 引数: leaf は対局の終局に対応するノード、final_disc_diff_black は終局時の黒の石数 - 白の石数
    // エラー: out_of_range（葉の添字が無い）
    void record_result(PureTreeNodeId leaf, std::int64_t final_disc_diff_black);

    // ノードを返す
    // エラー: out_of_range（添字が無い）
    [[nodiscard]] const PureTreeNode& node(PureTreeNodeId id) const;

    // 経路（根からの着手列）で子ノードを探す。無ければ nullopt
    [[nodiscard]] std::optional<PureTreeNodeId> find_path(const std::vector<Position>& moves) const;

    // 根から node までの着手列を返す
    // エラー: out_of_range（添字が無い）
    [[nodiscard]] std::vector<Position> path_moves(PureTreeNodeId id) const;

    // ノード数（根を含む）
    [[nodiscard]] std::size_t node_count() const noexcept;

    // 盤面の一辺
    [[nodiscard]] std::size_t board_size() const noexcept;

    // 勝敗規則
    [[nodiscard]] RulesetIdentity rules() const noexcept;

    // 版つきの書式の文字列にする。1行目はヘッダ、2行目以降はノードごとに1行
    [[nodiscard]] std::string serialize() const;

    // serialize の結果から木を復元する。書式・添字・統計の不変条件を検査する
    // エラー: invalid_argument（書式の誤り、版の違い、添字や統計の不整合）
    [[nodiscard]] static PureTree parse(const std::string& text);

private:
    // 復元用の内部コンストラクタ。nodes の検査は parse が行う
    PureTree(RulesetIdentity rules, std::size_t board_size, std::vector<PureTreeNode> nodes);

    RulesetIdentity rules_{};
    std::size_t board_size_{8};
    std::vector<PureTreeNode> nodes_;
};

/*
{
  "責務": { "pure_tree_outcome_for": "終局の石差を、ノードの手番側から見た勝敗へ直す" },
  "処理": [
    "石差を手番側の符号へ直す（黒番なら石差、白番なら符号を反転）",
    "標準規則は石差が正なら勝ち、負なら負け。misère は石数が少ない側が勝つので符号を逆にする",
    "同じ石数は引き分け"
  ],
  "引数": {
    "side_to_move": "ノードの手番",
    "final_disc_diff_black": "終局時の黒の石数 - 白の石数",
    "variant": "勝敗規則の種類"
  },
  "戻り値": { "int": "1 は勝ち、0 は引き分け、-1 は負け" }
}
*/
[[nodiscard]] int pure_tree_outcome_for(Player side_to_move, std::int64_t final_disc_diff_black, GameVariant variant) noexcept;

}  // namespace kadoka::othello
