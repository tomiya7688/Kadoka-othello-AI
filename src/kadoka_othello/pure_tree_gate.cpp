#include "kadoka_othello/pure_tree_gate.hpp"

#include <stdexcept>

namespace kadoka::othello {

/*
{
  "責務": { "evaluate_random_gate": "Pure Tree の対局結果から Random 超えかを判定する" },
  "処理": [
    "勝ち・引き分け・負けの合計が対局数と一致するか、min_games が 0 でないかを確かめる",
    "対局数が min_games に届かなければ Pending",
    "2*wins + draws > games なら Pass（スコアが 0.5 を超える）、それ以外は Fail"
  ],
  "引数": {
    "record": "判定する集計",
    "criteria": "判定の基準"
  },
  "戻り値": { "PureTreeGateVerdict": "Pending・Pass・Fail のいずれか" },
  "エラー": { "std::invalid_argument": "合計と対局数が一致しない時、min_games が 0 の時" }
}
*/
PureTreeGateVerdict evaluate_random_gate(
    const PureTreeGateRecord& record,
    const PureTreeGateCriteria& criteria) {
    if (criteria.min_games == 0) {
        throw std::invalid_argument("pure tree gate min_games must be positive");
    }
    if (record.wins + record.draws + record.losses != record.games) {
        throw std::invalid_argument("pure tree gate counts must add up to games");
    }
    if (record.games < criteria.min_games) {
        return PureTreeGateVerdict::Pending;
    }
    // 浮動小数を使わず、スコア 2*(wins + draws/2) > games を整数で比べる
    const std::size_t doubled_score = 2 * record.wins + record.draws;
    return doubled_score > record.games ? PureTreeGateVerdict::Pass : PureTreeGateVerdict::Fail;
}

/*
{
  "責務": { "pure_tree_gate_verdict_name": "判定結果を表示・記録用の文字列にする" },
  "処理": ["Pending・Pass・Fail をそれぞれ pending・pass・fail に変換する"],
  "引数": { "verdict": "変換する判定結果" },
  "戻り値": { "string_view": "pending・pass・fail のいずれか" }
}
*/
std::string_view pure_tree_gate_verdict_name(PureTreeGateVerdict verdict) noexcept {
    switch (verdict) {
        case PureTreeGateVerdict::Pending:
            return "pending";
        case PureTreeGateVerdict::Pass:
            return "pass";
        case PureTreeGateVerdict::Fail:
            return "fail";
    }
    return "pending";
}

}  // namespace kadoka::othello
