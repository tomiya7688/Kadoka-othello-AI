#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace kadoka::othello {

// Tuned Tree と Pure Tree の同予算対局の判定結果。Pending は対局数が下限に届いていない時（#117）
enum class TunedTreeGateVerdict : std::uint8_t {
    Pending,
    Pass,
    Fail,
};

/*
{
  "責務": { "TunedTreeGateRecord": "Tuned Tree と Pure Tree の同予算対局の集計（1盤面・1 seed 分）を保持する（#117）" },
  "フィールド": {
    "games": "対局数",
    "wins": "Tuned Tree の勝ち数",
    "draws": "引き分け数",
    "losses": "Tuned Tree の負け数",
    "board_size": "盤面の一辺（6・8・10 のいずれか）",
    "seed": "この集計に使った seed（記録用。判定には使わない）",
    "tuned_playouts": "Tuned Tree の 1 手あたりの試行上限",
    "pure_playouts": "Pure Tree の 1 手あたりの試行上限。tuned_playouts と一致しなければ拒否する"
  },
  "補足": [
    "wins + draws + losses == games が成り立つこと",
    "合成データの集計にも使う。実測の集計は実対局の後に入れる"
  ]
}
*/
struct TunedTreeGateRecord {
    std::size_t games{0};
    std::size_t wins{0};
    std::size_t draws{0};
    std::size_t losses{0};
    std::size_t board_size{8};
    std::uint64_t seed{0};
    std::size_t tuned_playouts{0};
    std::size_t pure_playouts{0};
};

/*
{
  "責務": { "TunedTreeGateCriteria": "Pure Tree を統計的に上回るかの判定基準（対局数の下限・信頼度・閾値）を保持する（#117）" },
  "フィールド": {
    "min_games": "判定に必要な最小対局数。これに届かない集計は Pending になる。既定は #333 の kDanMinGames（200）",
    "z": "Wilson 区間の z 値。既定は 95% に対応する 1.96",
    "score_threshold": "得点率の Wilson 下限がこの値を超えたら上回ると判定する。既定は 0.5"
  },
  "補足": ["既定の値は実測の前の仮の基準。実測の設計で見直す"]
}
*/
struct TunedTreeGateCriteria {
    std::size_t min_games{200};
    double z{1.96};
    double score_threshold{0.5};
};

/*
{
  "責務": { "evaluate_tuned_tree_gate": "Tuned Tree が同予算で Pure Tree を統計的に上回るかを判定する（#117）" },
  "処理": [
    "勝ち・引き分け・負けの合計が対局数と一致するか、min_games が 0 でないか、z が正か、を確かめる。合わなければ拒否する",
    "tuned_playouts と pure_playouts が一致するかを確かめる。一致しなければ拒否する（同予算の比較だけを判定する）",
    "対局数が min_games に届かなければ Pending を返す",
    "得点率（勝ち 1・引き分け 0.5）の Wilson 下限（#333 の wilson_lower_bound）が score_threshold を超えれば Pass、そうでなければ Fail を返す"
  ],
  "引数": {
    "record": "判定する集計",
    "criteria": "判定の基準"
  },
  "戻り値": { "TunedTreeGateVerdict": "Pending・Pass・Fail のいずれか" },
  "エラー": {
    "std::invalid_argument": "勝ち・引き分け・負けの合計が対局数と一致しない時、予算が一致しない時、min_games が 0 の時、z が正でない時"
  },
  "副作用": "なし",
  "補足": ["点数の 0.5 超えだけでは判定せず、Wilson 下限で見るため、少ない対局の偶然の勝ち越しは Fail になる"]
}
*/
[[nodiscard]] TunedTreeGateVerdict evaluate_tuned_tree_gate(
    const TunedTreeGateRecord& record,
    const TunedTreeGateCriteria& criteria = TunedTreeGateCriteria{});

/*
{
  "責務": { "tuned_tree_gate_verdict_name": "判定結果を表示・記録用の文字列にする（#117）" },
  "処理": ["Pending・Pass・Fail をそれぞれ pending・pass・fail に変換する"],
  "引数": { "verdict": "変換する判定結果" },
  "戻り値": { "string_view": "pending・pass・fail のいずれか" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string_view tuned_tree_gate_verdict_name(TunedTreeGateVerdict verdict) noexcept;

}  // namespace kadoka::othello
