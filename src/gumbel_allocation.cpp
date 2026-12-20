#include "kadoka_othello/gumbel_allocation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace kadoka::othello::gumbel_allocation {

namespace {

// 試行上限が無い時の1段階あたりの候補 1 つの playout 数（固定値）
constexpr std::uint64_t kUnboundedPhaseVisits = 8;

/*
{
  "責務": { "sample_gumbel": "Gumbel(0) の標本を1つ引く（#166）" },
  "処理": [
    "(0,1) の一様乱数 U を作る。0 になった時は最小の正の値へ置き換えて log が発散しないようにする",
    "-log(-log(U)) を返す"
  ],
  "引数": { "rng": "乱数源。内部状態を進める" },
  "戻り値": { "double": "Gumbel(0) の標本" },
  "副作用": "rng の内部状態を進める"
}
*/
double sample_gumbel(std::mt19937_64& rng) {
    double u = std::generate_canonical<double, std::numeric_limits<double>::digits>(rng);
    if (u <= 0.0) u = std::numeric_limits<double>::min();
    return -std::log(-std::log(u));
}

/*
{
  "責務": { "ranks_before": "2 つの候補の成績を比べ、前に並べるべき方が先なら真を返す（#166）" },
  "処理": [
    "試行数が 0 の候補は、試行のある候補より後ろに並べる",
    "勝率が高い方を前にする。同じなら平均石差が大きい方、それも同じなら試行数が多い方、それも同じなら添字の小さい方を前にする"
  ],
  "引数": {
    "a": "比べる候補の成績",
    "a_index": "a の添字",
    "b": "比べる候補の成績",
    "b_index": "b の添字"
  },
  "戻り値": { "bool": "a を b より前に並べるなら真" }
}
*/
bool ranks_before(
    const playout::PlayoutStats& a,
    std::size_t a_index,
    const playout::PlayoutStats& b,
    std::size_t b_index) noexcept {
    if ((a.playouts == 0) != (b.playouts == 0)) return a.playouts != 0;
    if (a.playouts == 0) return a_index < b_index;
    if (a.win_rate() != b.win_rate()) return a.win_rate() > b.win_rate();
    if (a.mean_disc_diff() != b.mean_disc_diff()) return a.mean_disc_diff() > b.mean_disc_diff();
    if (a.playouts != b.playouts) return a.playouts > b.playouts;
    return a_index < b_index;
}

}  // namespace

/*
{
  "責務": { "gumbel_candidate_count": "Gumbel Top-k で考慮する候補数を決める（#166）" },
  "処理": [
    "合法手の数・top_k・試行上限の三つのうち最も小さいものを返す",
    "試行上限が無い時は、合法手の数と top_k のうち小さい方を返す"
  ],
  "引数": {
    "legal_count": "合法手の数",
    "top_k": "考慮する候補数の上限（Gumbel Top-k の k）",
    "budget": "試行数の上限。未指定は無制限"
  },
  "戻り値": { "size_t": "考慮する候補数。2 未満なら Sequential Halving は行えない（呼び出し側が round-robin へ戻す）" }
}
*/
std::size_t gumbel_candidate_count(
    std::size_t legal_count,
    std::size_t top_k,
    std::optional<std::uint64_t> budget) noexcept {
    std::size_t count = std::min(legal_count, top_k);
    if (budget) {
        // 試行上限が候補数より小さい時は、上限の数だけ候補を考慮する（低予算の fallback）
        const std::uint64_t capped = std::min<std::uint64_t>(*budget, legal_count);
        count = std::min(count, static_cast<std::size_t>(capped));
    }
    return count;
}

/*
{
  "責務": { "gumbel_top_k_indices": "Gumbel(0) の雑音を加えた値の上位 k 個の添字を選ぶ（#166）" },
  "処理": [
    "候補ごとに Gumbel(0) の標本 g を1つずつ引く",
    "g の大きい順に k 個を選ぶ。同値なら添字の小さい方を先にする",
    "選んだ添字を昇順に並べて返す。候補の全体を必ず1回ずつ引く（引く数は候補数で一定）"
  ],
  "引数": {
    "count": "候補の数",
    "k": "選ぶ個数。count 以下に切り詰める",
    "rng": "乱数源。同じ状態なら同じ結果になる（呼び出し側の状態を進める）"
  },
  "戻り値": { "vector<size_t>": "選んだ候補の添字（昇順）" },
  "副作用": "rng の内部状態を進める",
  "補足": ["k が 0 なら空を返す"]
}
*/
std::vector<std::size_t> gumbel_top_k_indices(
    std::size_t count,
    std::size_t k,
    std::mt19937_64& rng) {
    std::vector<std::pair<double, std::size_t>> keyed;
    keyed.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        keyed.emplace_back(sample_gumbel(rng), index);
    }
    // 雑音の大きい順。同値は添字の小さい方を先にする（決定的な順序）
    std::stable_sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first > b.first;
        return a.second < b.second;
    });
    const std::size_t take = std::min(k, count);
    std::vector<std::size_t> chosen;
    chosen.reserve(take);
    for (std::size_t i = 0; i < take; ++i) {
        chosen.push_back(keyed[i].second);
    }
    std::sort(chosen.begin(), chosen.end());
    return chosen;
}

/*
{
  "責務": { "sequential_halving_phase_count": "候補数 m を残り 1 つまで半減させるのに必要な段階数を返す（#166）" },
  "処理": ["ceil(log2(m)) を返す。m が 1 以下なら 0"],
  "引数": { "m": "最初の候補数" },
  "戻り値": { "size_t": "段階数" }
}
*/
std::size_t sequential_halving_phase_count(std::size_t m) noexcept {
    std::size_t phases = 0;
    while ((std::size_t{1} << phases) < m) {
        ++phases;
    }
    return phases;
}

/*
{
  "責務": { "sequential_halving_visits_per_candidate": "1段階で残りの各候補へ割り当てる playout 数を決める（#166）" },
  "処理": [
    "試行上限がある時は、上限を 段階数 × 残り候補数 で割った商（最低 1）を返す",
    "試行上限が無い時は、固定の既定値（kUnboundedPhaseVisits）を返す"
  ],
  "引数": {
    "budget": "試行数の上限。未指定は無制限",
    "phases": "段階数",
    "survivors": "この段階の開始時点で残っている候補数"
  },
  "戻り値": { "uint64_t": "候補 1 つあたりの playout 数（1 以上）" }
}
*/
std::uint64_t sequential_halving_visits_per_candidate(
    std::optional<std::uint64_t> budget,
    std::size_t phases,
    std::size_t survivors) noexcept {
    if (!budget) return kUnboundedPhaseVisits;
    const std::uint64_t divisor = static_cast<std::uint64_t>(phases == 0 ? 1 : phases) *
                                  static_cast<std::uint64_t>(survivors == 0 ? 1 : survivors);
    return std::max<std::uint64_t>(1, *budget / divisor);
}

/*
{
  "責務": { "halve_survivors": "残っている候補を成績の順に並べ、上位の半分（切り上げ）だけを残す（#166）" },
  "処理": [
    "成績の順序は select_best_candidate と同じ（勝率 → 平均石差 → 試行数 → 添字の小さい方）",
    "残す数は ceil(|survivors| / 2)。残す候補の添字は昇順に並べる"
  ],
  "引数": {
    "stats": "候補ごとの成績。添字は合法手の順序と一致すること",
    "survivors": "この段階の開始時点で残っている候補の添字"
  },
  "戻り値": { "vector<size_t>": "次の段階に残す候補の添字（昇順）" },
  "補足": ["試行数が 0 の候補は、成績が無いので最後に並ぶ"]
}
*/
std::vector<std::size_t> halve_survivors(
    const std::vector<playout::PlayoutStats>& stats,
    std::vector<std::size_t> survivors) {
    std::stable_sort(survivors.begin(), survivors.end(), [&stats](std::size_t a, std::size_t b) {
        return ranks_before(stats[a], a, stats[b], b);
    });
    const std::size_t keep = (survivors.size() + 1) / 2;
    survivors.resize(keep);
    std::sort(survivors.begin(), survivors.end());
    return survivors;
}

}  // namespace kadoka::othello::gumbel_allocation
