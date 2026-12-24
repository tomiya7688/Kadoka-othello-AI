#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/pure_tree.hpp"

namespace kadoka::othello {

// 診断 source の値。木の統計で選んだ手か、未知局面の fallback で選んだ手かを表す
inline constexpr std::string_view kPureTreeSourceTree = "tree";
inline constexpr std::string_view kPureTreeSourceFallback = "fallback";

/*
{
  "責務": { "PureTreeChoice": "Pure Tree の1手の選択結果。手と、その手が木の統計由来かを保持する" },
  "フィールド": {
    "move": "選んだ手。合法手が無い時は空（パス）",
    "from_tree": "true なら木の訪問統計で選んだ。false なら fallback で選んだ",
    "matched_visits": "一致したノードの訪問数。木に一致が無い時は 0"
  },
  "補足": ["from_tree が false の時は matched_visits も 0 になる"]
}
*/
struct PureTreeChoice {
    std::optional<Position> move;
    bool from_tree{false};
    std::uint64_t matched_visits{0};
};

/*
{
  "責務": { "PureTreeAI": "Pure Tree だけで手を選ぶ AI。局面の鍵で木のノードを引き、訪問数の最も多い子の手を指す。木に無い局面は seed つきの乱数で fallback する（#114）" },
  "処理": [
    "作成時に、ノードの局面の鍵から添字への索引を作る（同じ鍵のノードが複数あれば、すべて索引に入れる）",
    "think では、現在の局面の鍵で索引を引き、一致したノードのうち訪問数が最も多いものを選ぶ",
    "一致したノードの子のうち、合法手で訪問数が最も多いものを指す。同数なら、後手の負けが多い（先手の勝ちが多い）子、さらに添字の小さい子を選ぶ",
    "木に一致が無い、または訪問のある子が無い時は、合法手から seed つきの乱数で1手を選ぶ",
    "合法手が無い時はパスを返す"
  ],
  "フィールド": {
    "tree_": "指す手の根拠となる木。作成後は変えない",
    "index_": "局面の鍵から、その鍵を持つノードの添字の並びへの索引",
    "rng_": "fallback 用の乱数。seed から決まるので、同じ seed と同じ入力で同じ手になる"
  },
  "補足": [
    "評価関数や手作りの評価を混ぜない。手の選択は木の統計と fallback だけで決まる",
    "盤面の大きさ・規則・手番は局面の鍵に含まれるため、違う規則の局面は索引に当たらず fallback になる",
    "乱数は std::uniform_int_distribution を使わず、剰余で添字を決める（処理系による差を出さないため。RandomAI と同じ方針）"
  ]
}
*/
class PureTreeAI final : public IAIEngine {
public:
    // 木を受け取り、局面の鍵の索引を作る
    // 引数: tree は指す手の根拠となる木（所有して保持する）。seed は fallback 用の乱数 seed
    // 副作用: 木の全ノードを1回読んで索引を作る
    explicit PureTreeAI(PureTree tree, std::uint64_t seed = 0);

    // AI の識別名（"pure_tree"）
    [[nodiscard]] std::string id() const override;

    // 現在の局面で1手を選ぶ
    // 引数: input は局面・手番・規則。board は null であってはならない
    // 戻り値: 選んだ手（合法手が無ければパス）
    // エラー: std::invalid_argument（board が null の時）
    [[nodiscard]] AIOutput think(const AIInput& input) override;

    // think と同じ手を選び、木由来か fallback かを診断に付けて返す
    // 引数・エラー: think と同じ
    // 戻り値: 選んだ手と診断（source・matched_visits）
    [[nodiscard]] AIInspection inspect(const AIInput& input) override;

    // 木を返す（学習後の木の検査に使う）
    [[nodiscard]] const PureTree& tree() const noexcept;

private:
    // 局面から1手を選ぶ。think と inspect の共通の実体
    // 引数: input は局面・手番・規則
    // 戻り値: 選択結果
    [[nodiscard]] PureTreeChoice choose(const AIInput& input);

    PureTree tree_;
    std::map<std::uint64_t, std::vector<PureTreeNodeId>> index_;
    std::mt19937_64 rng_;
};

}  // namespace kadoka::othello
