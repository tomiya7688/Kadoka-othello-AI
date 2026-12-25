#include "kadoka_othello/tuned_tree_gate.hpp"

#include <stdexcept>

#include "kadoka_othello/dan_strength_gate.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "evaluate_tuned_tree_gate": "Tuned Tree が同予算で Pure Tree を統計的に上回るかを判定する（#117）" },
  "処理": [
    "集計の内訳・min_games・z・予算の一致を検査し、合わなければ invalid_argument を投げる",
    "対局数が min_games に届かなければ Pending",
    "勝ち・引き分け・負けを dan_gate::MatchStat に詰め、Wilson 下限が score_threshold を超えれば Pass、それ以外は Fail"
  ],
  "引数": {
    "record": "判定する集計",
    "criteria": "判定の基準"
  },
  "戻り値": { "TunedTreeGateVerdict": "Pending・Pass・Fail のいずれか" },
  "エラー": { "std::invalid_argument": "内訳と対局数の不一致、予算の不一致、min_games が 0、z が正でない時" },
  "副作用": "なし"
}
*/
TunedTreeGateVerdict evaluate_tuned_tree_gate(
    const TunedTreeGateRecord& record,
    const TunedTreeGateCriteria& criteria) {
    if (criteria.min_games == 0) {
        throw std::invalid_argument("tuned tree gate min_games must be positive");
    }
    if (!(criteria.z > 0.0)) {
        throw std::invalid_argument("tuned tree gate z must be positive");
    }
    if (record.wins + record.draws + record.losses != record.games) {
        throw std::invalid_argument("tuned tree gate counts must add up to games");
    }
    // 同じ予算の比較だけを判定する。予算が違う集計は統計として比べられないので拒否する
    if (record.tuned_playouts != record.pure_playouts) {
        throw std::invalid_argument("tuned tree gate requires the same playout budget for both trees");
    }
    if (record.games < criteria.min_games) {
        return TunedTreeGateVerdict::Pending;
    }
    // 既存の Wilson 下限（#333）を使い、点数の偶然の偏りを見る
    const dan_gate::MatchStat stat{record.games, record.wins, record.draws, record.losses};
    const double lower = dan_gate::wilson_lower_bound(stat, criteria.z);
    return lower > criteria.score_threshold ? TunedTreeGateVerdict::Pass : TunedTreeGateVerdict::Fail;
}

/*
{
  "責務": { "tuned_tree_gate_verdict_name": "判定結果を表示・記録用の文字列にする（#117）" },
  "処理": ["Pending・Pass・Fail をそれぞれ pending・pass・fail に変換する"],
  "引数": { "verdict": "変換する判定結果" },
  "戻り値": { "string_view": "pending・pass・fail のいずれか" },
  "副作用": "なし"
}
*/
std::string_view tuned_tree_gate_verdict_name(TunedTreeGateVerdict verdict) noexcept {
    switch (verdict) {
        case TunedTreeGateVerdict::Pending:
            return "pending";
        case TunedTreeGateVerdict::Pass:
            return "pass";
        case TunedTreeGateVerdict::Fail:
            return "fail";
    }
    return "pending";
}

}  // namespace kadoka::othello
