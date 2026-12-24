#include "kadoka_othello/pure_tree_ai.hpp"

#include <stdexcept>
#include <utility>

#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "PureTreeAI::PureTreeAI": "木を所有し、局面の鍵から添字への索引を作る" },
  "処理": [
    "木を移動して保持する",
    "全ノードの局面の鍵を読み、同じ鍵のノードの添字を並べて索引に入れる",
    "乱数を seed で初期化する"
  ],
  "引数": {
    "tree": "指す手の根拠となる木",
    "seed": "fallback 用の乱数 seed"
  },
  "副作用": "木の全ノードを1回読む",
  "補足": ["索引は作成時の木を写したものなので、木を後から変えても索引は変わらない（木は const で公開する）"]
}
*/
PureTreeAI::PureTreeAI(PureTree tree, std::uint64_t seed)
    : tree_(std::move(tree)), rng_(seed) {
    const std::size_t count = tree_.node_count();
    for (PureTreeNodeId id = 0; id < count; ++id) {
        index_[tree_.node(id).position_key].push_back(id);
    }
}

/*
{
  "責務": { "PureTreeAI::id": "AI の識別名を返す" },
  "戻り値": { "string": "\"pure_tree\"" }
}
*/
std::string PureTreeAI::id() const {
    return "pure_tree";
}

/*
{
  "責務": { "PureTreeAI::tree": "保持している木を読み取り専用で返す" },
  "戻り値": { "PureTree": "木への参照（変更不可）" }
}
*/
const PureTree& PureTreeAI::tree() const noexcept {
    return tree_;
}

/*
{
  "責務": { "PureTreeAI::choose": "局面から木の統計か fallback で1手を選ぶ" },
  "処理": [
    "合法手を求める。無ければ手なしを返す",
    "局面の鍵を作り、索引を引く",
    "一致したノードのうち訪問数が最大のものの、合法な子の中で訪問数が最大の子を選ぶ（同数は後手の負けが多い子、さらに添字の小さい子）",
    "選べなければ、合法手から乱数で1手を選ぶ（fallback）"
  ],
  "引数": { "input": "局面・手番・規則。board は null であってはならない" },
  "戻り値": { "PureTreeChoice": "選択結果" },
  "エラー": { "std::invalid_argument": "board が null の時" }
}
*/
PureTreeChoice PureTreeAI::choose(const AIInput& input) {
    if (input.board == nullptr) {
        throw std::invalid_argument("PureTreeAI requires board input");
    }
    const std::vector<Position> legal = rules::legal_moves(*input.board, input.side_to_move);
    if (legal.empty()) {
        return PureTreeChoice{};
    }

    // 局面の鍵で木を引く（規則・盤面の大きさ・手番は鍵に含まれる）
    const PositionIdentity identity = make_position_identity(*input.board, input.side_to_move, input.rules);
    const std::uint64_t key = canonical_position_key(identity);
    const auto found = index_.find(key);
    if (found != index_.end()) {
        // 同じ鍵のノードが複数あれば、訪問数が最大のものを使う（同数なら添字が小さい方）
        std::optional<PureTreeNodeId> best_node;
        for (const PureTreeNodeId id : found->second) {
            if (!best_node || tree_.node(id).stats.visits > tree_.node(*best_node).stats.visits) {
                best_node = id;
            }
        }
        if (best_node && tree_.node(*best_node).stats.visits > 0) {
            // 子の中から、合法で訪問数が最大のものを選ぶ。子の losses は親の手番側の勝ちに当たる
            std::optional<PureTreeEdge> best_edge;
            for (const PureTreeEdge& edge : tree_.node(*best_node).children) {
                bool is_legal = false;
                for (const Position move : legal) {
                    if (move == edge.move) {
                        is_legal = true;
                        break;
                    }
                }
                if (!is_legal) continue;
                const PureTreeStats& stats = tree_.node(edge.child).stats;
                if (stats.visits == 0) continue;
                if (!best_edge) {
                    best_edge = edge;
                    continue;
                }
                const PureTreeStats& best_stats = tree_.node(best_edge->child).stats;
                if (stats.visits > best_stats.visits ||
                    (stats.visits == best_stats.visits && stats.losses > best_stats.losses)) {
                    best_edge = edge;
                }
            }
            if (best_edge) {
                return PureTreeChoice{best_edge->move, true, tree_.node(*best_node).stats.visits};
            }
        }
    }

    // 木に無い局面、または訪問のある子が無い局面は、seed つきの乱数で fallback する
    const std::size_t index = static_cast<std::size_t>(rng_() % legal.size());
    return PureTreeChoice{legal[index], false, 0};
}

/*
{
  "責務": { "PureTreeAI::think": "局面から1手を選び、判断結果として返す" },
  "処理": ["choose で手を選ぶ", "手があれば Move、無ければ Pass を返す"],
  "引数": { "input": "局面・手番・規則" },
  "戻り値": { "AIOutput": "選んだ手（合法手が無ければパス）" },
  "エラー": { "std::invalid_argument": "board が null の時" }
}
*/
AIOutput PureTreeAI::think(const AIInput& input) {
    const PureTreeChoice choice = choose(input);
    if (!choice.move) {
        AIOutput pass;
        pass.decision = decision_pass();
        return pass;
    }
    return AIOutput{*choice.move};
}

/*
{
  "責務": { "PureTreeAI::inspect": "think と同じ手を選び、木由来か fallback かの診断を付けて返す" },
  "処理": [
    "choose で手を選ぶ（think と同じ結果になる）",
    "診断 source に tree か fallback を入れ、matched_visits に一致ノードの訪問数を入れる"
  ],
  "引数": { "input": "局面・手番・規則" },
  "戻り値": { "AIInspection": "選んだ手と診断" },
  "エラー": { "std::invalid_argument": "board が null の時" },
  "補足": ["inspect は乱数を1回消費する（fallback の時）。think と同じ seed から始めた時、呼び方を変えると後の手が変わる"]
}
*/
AIInspection PureTreeAI::inspect(const AIInput& input) {
    const PureTreeChoice choice = choose(input);
    AIInspection inspection;
    if (choice.move) {
        inspection.output = AIOutput{*choice.move};
    } else {
        inspection.output.decision = decision_pass();
    }
    inspection.diagnostics.push_back(AIDiagnostic{
        "pure_tree.source",
        std::string(choice.from_tree ? kPureTreeSourceTree : kPureTreeSourceFallback)});
    inspection.diagnostics.push_back(AIDiagnostic{
        "pure_tree.matched_visits",
        std::to_string(choice.matched_visits)});
    return inspection;
}

}  // namespace kadoka::othello
