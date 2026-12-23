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

}  // namespace kadoka::othello::selective_allocation
