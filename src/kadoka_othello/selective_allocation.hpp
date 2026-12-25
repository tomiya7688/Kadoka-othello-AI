#pragma once

#include <cstddef>
#include <vector>

#include "kadoka_othello/playout.hpp"

namespace kadoka::othello::selective_allocation {

/*
{
  "責務": { "SurvivorPolicy": "途中段階で候補を絞る方式を表す（Selective MC）" },
  "値": {
    "TopK": "成績の順に上位の半分（切り上げ）を残す。gumbel_allocation::halve_survivors と同じ順序を使う",
    "ConfidenceBound": "勝率の信頼区間の上限が、残っている候補の中で最も高い下限を下回る候補を捨てる"
  },
  "補足": ["どちらも残す数が min_survivors を下回る時は絞らず、そのまま次の段階へ進む"]
}
*/
enum class SurvivorPolicy {
    TopK,
    ConfidenceBound,
};

/*
{
  "責務": { "win_rate_lower_bound": "勝率の信頼区間の下限を、正規近似の標準誤差で求める" },
  "処理": [
    "試行数が 0 の候補は下限 0 とする",
    "勝率 p と試行数 n から se = sqrt(p(1-p)/n) を求め、max(0, p - z * se) を返す"
  ],
  "引数": {
    "stats": "候補の成績",
    "z": "信頼区間の幅を決める係数（1.96 で約95%）。0 以上"
  },
  "戻り値": { "double": "勝率の下限（0 以上 1 以下）" },
  "補足": ["引き分けは 0.5 勝として数える（PlayoutStats::win_rate と同じ）"]
}
*/
double win_rate_lower_bound(const playout::PlayoutStats& stats, double z) noexcept;

/*
{
  "責務": { "win_rate_upper_bound": "勝率の信頼区間の上限を、正規近似の標準誤差で求める" },
  "処理": [
    "試行数が 0 の候補は上限 1 とする",
    "勝率 p と試行数 n から se = sqrt(p(1-p)/n) を求め、min(1, p + z * se) を返す"
  ],
  "引数": {
    "stats": "候補の成績",
    "z": "信頼区間の幅を決める係数。0 以上"
  },
  "戻り値": { "double": "勝率の上限（0 以上 1 以下）" }
}
*/
double win_rate_upper_bound(const playout::PlayoutStats& stats, double z) noexcept;

/*
{
  "責務": { "narrow_survivors": "残っている候補から、次の段階へ残す候補を policy で選ぶ（Selective MC）" },
  "処理": [
    "survivors が min_survivors 以下なら何もせず返す",
    "TopK の時は、残す数 ceil(n/2) が min_survivors 以上なら gumbel_allocation::halve_survivors で上位の半分を残す。下回るなら絞らない",
    "ConfidenceBound の時は、残っている候補の下限の最大値以上の上限を持つ候補だけを残す。残す数が min_survivors を下回るなら絞らない",
    "残す候補の添字は昇順に並べる"
  ],
  "引数": {
    "stats": "候補ごとの成績。添字は合法手の順序と一致すること",
    "survivors": "この段階の開始時点で残っている候補の添字（昇順）",
    "policy": "絞り込み方式",
    "min_survivors": "残す候補の下限。1 以上",
    "confidence_z": "ConfidenceBound の信頼区間の係数。0 以上"
  },
  "戻り値": { "vector<size_t>": "次の段階に残す候補の添字（昇順）。絞れなかった時は survivors と同じ" },
  "補足": ["TopK の順序は gumbel_allocation の順序（勝率 → 平均石差 → 試行数 → 添字）と同じ"]
}
*/
std::vector<std::size_t> narrow_survivors(
    const std::vector<playout::PlayoutStats>& stats,
    std::vector<std::size_t> survivors,
    SurvivorPolicy policy,
    std::size_t min_survivors,
    double confidence_z);

/*
{
  "責務": { "AdaptiveVisitParams": "絞り込みの段階で残った候補へ配る playout 数の方針を保持する（Selective MC の adaptive 配分、#90）" },
  "フィールド": {
    "exploration_floor": "残った候補それぞれへ、段階ごとに必ず与える最低 playout 数。1 以上",
    "close_extra": "最良に近い候補（上限が残りの最良の下限以上の候補）へ、追加で与える playout 数。0 以上",
    "max_share": "1段階の合計に対して1候補が占めてよい割合の上限。0 より大きく 1 以下。1候補への誤集中を防ぐ guard",
    "confidence_z": "近さを判定する信頼区間の係数。0 以上の有限値"
  },
  "補足": ["既定の Selective 配分（全候補へ同じ initial_visits 回）は、この方針を使わない時の挙動"]
}
*/
struct AdaptiveVisitParams {
    std::uint64_t exploration_floor{1};
    std::uint64_t close_extra{2};
    double max_share{0.5};
    double confidence_z{1.96};
};

/*
{
  "責務": { "adaptive_stage_visits": "絞り込みの1段階で、残った候補それぞれへ与える playout 数を決める（Selective MC、#90）" },
  "処理": [
    "残った候補の下限の最大値を基準にする（試行 0 の候補の下限は 0）",
    "各残存候補へ exploration_floor を与える",
    "上限が基準以上の候補（最良に近い候補）へ close_extra を追加する",
    "1候補の割り当てを、段階の合計の max_share 割合（切り上げ）と exploration_floor の大きい方で頭打ちにする（誤集中の guard）",
    "残存候補の順序（survivors の順）に対応する割り当てを返す"
  ],
  "引数": {
    "stats": "候補ごとの成績。添字は合法手の順序と一致すること",
    "survivors": "この段階で残っている候補の添字",
    "params": "探索の最低保証・追加資源・guard の方針"
  },
  "戻り値": { "vector<uint64_t>": "survivors と同じ長さの、候補ごとの追加 playout 数（1以上）" },
  "補足": ["割り当ての合計は呼び出し側の予算（期限・試行上限）で別途止まる。この関数は予算を見ない"]
}
*/
std::vector<std::uint64_t> adaptive_stage_visits(
    const std::vector<playout::PlayoutStats>& stats,
    const std::vector<std::size_t>& survivors,
    const AdaptiveVisitParams& params);

}  // namespace kadoka::othello::selective_allocation
