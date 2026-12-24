#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace kadoka::othello {

// Random 超えの判定結果。Pending は対局数が判定の下限に届いていない時
enum class PureTreeGateVerdict : std::uint8_t {
    Pending,
    Pass,
    Fail,
};

/*
{
  "責務": { "PureTreeGateRecord": "Pure Tree と Random の対局結果の集計（1盤面・1 seed 分）を保持する（#114）" },
  "フィールド": {
    "games": "対局数",
    "wins": "Pure Tree の勝ち数",
    "draws": "引き分け数",
    "losses": "Pure Tree の負け数",
    "board_size": "盤面の一辺（6・8・10 のいずれか）",
    "seed": "この集計に使った seed（記録用。判定には使わない）"
  },
  "補足": [
    "wins + draws + losses == games が成り立つこと",
    "合成データの集計にも使う。実測の集計は実対局の後に入れる"
  ]
}
*/
struct PureTreeGateRecord {
    std::size_t games{0};
    std::size_t wins{0};
    std::size_t draws{0};
    std::size_t losses{0};
    std::size_t board_size{8};
    std::uint64_t seed{0};
};

/*
{
  "責務": { "PureTreeGateCriteria": "Random 超えの判定の基準（対局数の下限）を保持する" },
  "フィールド": {
    "min_games": "判定に必要な最小対局数。これに届かない集計は Pending になる。既定は 200"
  },
  "補足": ["既定の値は実測の前の仮の基準。実測の設計で見直す"]
}
*/
struct PureTreeGateCriteria {
    std::size_t min_games{200};
};

/*
{
  "責務": { "evaluate_random_gate": "Pure Tree の対局結果から Random 超えかを判定する" },
  "処理": [
    "wins + draws + losses == games を確かめる。合わなければ拒否する",
    "games が min_games に届かなければ Pending を返す",
    "スコア（勝ち 1・引き分け 0.5）が 0.5 を超えれば Pass、そうでなければ Fail を返す（整数の 2*wins + draws > games で比べる）"
  ],
  "引数": {
    "record": "判定する集計",
    "criteria": "判定の基準"
  },
  "戻り値": { "PureTreeGateVerdict": "Pending・Pass・Fail のいずれか" },
  "エラー": {
    "std::invalid_argument": "勝ち・引き分け・負けの合計が対局数と一致しない時、または min_games が 0 の時"
  },
  "補足": ["Random 同士の対局の期待スコアは 0.5 なので、0.5 を超えるかで判定する。統計的な信頼区間は見ない（対局数の下限で代える）"]
}
*/
[[nodiscard]] PureTreeGateVerdict evaluate_random_gate(
    const PureTreeGateRecord& record,
    const PureTreeGateCriteria& criteria = PureTreeGateCriteria{});

/*
{
  "責務": { "pure_tree_gate_verdict_name": "判定結果を表示・記録用の文字列にする" },
  "引数": { "verdict": "変換する判定結果" },
  "戻り値": { "string_view": "pending・pass・fail のいずれか" }
}
*/
[[nodiscard]] std::string_view pure_tree_gate_verdict_name(PureTreeGateVerdict verdict) noexcept;

}  // namespace kadoka::othello
