#include "kadoka_othello/selective_allocation.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "kadoka_othello/gumbel_allocation.hpp"

namespace kadoka::othello::selective_allocation {

namespace {

/*
{
  "責務": { "standard_error": "勝率 p と試行数 n から、二項分布の標準誤差を求める" },
  "処理": ["試行数が 0 なら 0 を返す", "sqrt(p(1-p)/n) を返す"],
  "引数": { "stats": "候補の成績" },
  "戻り値": { "double": "標準誤差" }
}
*/
double standard_error(const playout::PlayoutStats& stats) noexcept {
    if (stats.playouts == 0) return 0.0;
    const double p = stats.win_rate();
    return std::sqrt(p * (1.0 - p) / static_cast<double>(stats.playouts));
}

}  // namespace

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
  "戻り値": { "double": "勝率の下限（0 以上 1 以下）" }
}
*/
double win_rate_lower_bound(const playout::PlayoutStats& stats, double z) noexcept {
    if (stats.playouts == 0) return 0.0;
    return std::max(0.0, stats.win_rate() - z * standard_error(stats));
}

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
double win_rate_upper_bound(const playout::PlayoutStats& stats, double z) noexcept {
    if (stats.playouts == 0) return 1.0;
    return std::min(1.0, stats.win_rate() + z * standard_error(stats));
}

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
    double confidence_z) {
    if (survivors.size() <= min_survivors) return survivors;

    if (policy == SurvivorPolicy::TopK) {
        // 半分に切り上げた後の数が下限を割るなら、これ以上は絞らない
        const std::size_t keep = (survivors.size() + 1) / 2;
        if (keep < min_survivors) return survivors;
        return gumbel_allocation::halve_survivors(stats, std::move(survivors));
    }

    // ConfidenceBound：残っている候補の下限の最大値を基準に、基準を上回る可能性のない候補を捨てる
    double best_lower = 0.0;
    for (const std::size_t index : survivors) {
        best_lower = std::max(best_lower, win_rate_lower_bound(stats[index], confidence_z));
    }
    std::vector<std::size_t> kept;
    kept.reserve(survivors.size());
    for (const std::size_t index : survivors) {
        if (win_rate_upper_bound(stats[index], confidence_z) >= best_lower) kept.push_back(index);
    }
    if (kept.size() < min_survivors) return survivors;
    return kept;
}

/*
{
  "責務": { "adaptive_stage_visits": "絞り込みの1段階で、残った候補それぞれへ与える playout 数を決める（Selective MC、#90）" },
  "処理": [
    "残った候補の下限の最大値を基準にする",
    "各残存候補へ exploration_floor を与え、上限が基準以上なら close_extra を加える",
    "合計の max_share 割合（切り上げ）と exploration_floor の大きい方を上限として頭打ちにする"
  ],
  "引数": { "stats": "候補ごとの成績", "survivors": "残っている候補の添字", "params": "方針" },
  "戻り値": { "vector<uint64_t>": "survivors と同じ順序の割り当て" }
}
*/
std::vector<std::uint64_t> adaptive_stage_visits(
    const std::vector<playout::PlayoutStats>& stats,
    const std::vector<std::size_t>& survivors,
    const AdaptiveVisitParams& params) {
    // 残った候補の下限の最大値を基準にする（これより上限が高い候補は、まだ最良の可能性がある）
    double best_lower = 0.0;
    for (const std::size_t index : survivors) {
        best_lower = std::max(best_lower, win_rate_lower_bound(stats[index], params.confidence_z));
    }
    // 探索の最低保証（floor）と、近い候補への追加分を決める
    std::vector<std::uint64_t> visits;
    visits.reserve(survivors.size());
    std::uint64_t total = 0;
    for (const std::size_t index : survivors) {
        const bool close = win_rate_upper_bound(stats[index], params.confidence_z) >= best_lower;
        const std::uint64_t value = params.exploration_floor + (close ? params.close_extra : 0);
        visits.push_back(value);
        total += value;
    }
    // 1候補が段階の合計の大半を占めないように頭打ちにする（floor は必ず残す）
    const double share_cap = std::ceil(static_cast<double>(total) * params.max_share);
    const std::uint64_t cap = std::max(
        params.exploration_floor,
        static_cast<std::uint64_t>(share_cap));
    for (std::uint64_t& value : visits) {
        value = std::min(value, cap);
    }
    return visits;
}

}  // namespace kadoka::othello::selective_allocation
