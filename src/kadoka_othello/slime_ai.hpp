#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/slime_memory.hpp"
#include "kadoka_othello/slime_recall.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

// スライムAI の既定の記憶表の魔素ノード数。有限容量の圧力を持たせるため、学習量に対して小さめにする
inline constexpr std::size_t kSlimeAIDefaultNodeCount = 256;

/*
{
  "責務": { "SlimeTurn": "1手分の方針の結果。選んだ指し手と、想起の内訳を持つ" },
  "フィールド": {
    "position": "選んだ指し手の位置",
    "lookup": "想起の結果（想起の種類・経路の記憶・フォールバックの有無）",
    "recalled_path_length": "想起の対象になった記憶の経路長（記憶が無い時は 0）。挿入で経路が変わる前の値",
    "learned": "今の局面と選んだ手を自己の経験として記憶表へ入れた結果"
  },
  "補足": ["lookup.move は合法手から選ばれ、position はそれと同じ位置になる"]
}
*/
struct SlimeTurn {
    Position position{};
    slime::LookupResult lookup;
    std::size_t recalled_path_length{0};
    slime::InsertResult learned;
};

/*
{
  "責務": { "slime_play_turn": "記憶表から1手を想起し、無ければ弱いフォールバックで選び、選んだ手を自己の経験として記憶する" },
  "処理": [
    "合法手を集め、局面の同一性を作る",
    "lookup_position で想起する。想起できなければ乱数で1手選ばれる",
    "選んだ手を Self の経験として記憶表へ入れる（同じ局面と手なら再経験になる）"
  ],
  "引数": {
    "store": "記憶表（想起と記憶の更新を行う）",
    "board": "今の盤面",
    "side": "手番",
    "rules": "勝敗規則の識別子",
    "timing": "想起の定数"
  },
  "戻り値": { "SlimeTurn": "選んだ指し手と内訳" },
  "副作用": { "store": "乱数・想起の累計・記憶が変わる" },
  "エラー": { "std::invalid_argument": "合法手が無い時（パスは呼び出し側で扱う）" },
  "補足": ["League では AI 実体ごとに記憶表を作るため、対局の間で記憶は持ち越さない（#444）"]
}
*/
[[nodiscard]] SlimeTurn slime_play_turn(
    slime::SlimeMemoryStore& store,
    const Board& board,
    Player side,
    RulesetIdentity rules,
    const slime::RecallTiming& timing);

/*
{
  "責務": { "SlimeAI": "スライム記憶を使う AI。局面の記憶を想起し、無ければ弱いフォールバックで指す" },
  "フィールド": {
    "store_": "この AI 実体が持つ記憶表。対局ごとに作られる",
    "timing_": "想起の定数"
  },
  "補足": [
    "記憶表は実体の中に置き、共有の可変状態を持たない（ClosureAIEngineFactory の規則）",
    "think は局面の状態を変えず、記憶表だけを更新する"
  ]
}
*/
class SlimeAI final : public IAIEngine {
public:
    /*
    {
      "責務": { "SlimeAI": "記憶表を作り、想起の定数を設定する" },
      "引数": {
        "node_count": "記憶表の魔素ノード数",
        "seed": "記憶表の乱数の種。同じ種なら同じ配置になる",
        "timing": "想起の定数"
      },
      "エラー": { "std::invalid_argument": "node_count が 0 の時" }
    }
    */
    explicit SlimeAI(
        std::size_t node_count = kSlimeAIDefaultNodeCount,
        std::uint64_t seed = 0,
        slime::RecallTiming timing = {});

    /*
    {
      "責務": { "id": "AI の識別子を返す" },
      "戻り値": { "string": "kadoka.slime" }
    }
    */
    [[nodiscard]] std::string id() const override;

    /*
    {
      "責務": { "think": "局面から1手を選ぶ" },
      "処理": ["slime_play_turn で想起・フォールバック・記憶を行う"],
      "引数": { "input": "盤面・手番・規則" },
      "戻り値": { "AIOutput": "選んだ指し手" },
      "副作用": { "store_": "記憶表が更新される" },
      "エラー": { "std::invalid_argument": "盤面が無い時、または合法手が無い時" }
    }
    */
    [[nodiscard]] AIOutput think(const AIInput& input) override;

    /*
    {
      "責務": { "store": "記憶表を読み取り専用で返す（検査と計測のため）" },
      "戻り値": { "const SlimeMemoryStore&": "この実体の記憶表" }
    }
    */
    [[nodiscard]] const slime::SlimeMemoryStore& store() const noexcept;

private:
    slime::SlimeMemoryStore store_;
    slime::RecallTiming timing_;
};

}  // namespace kadoka::othello
