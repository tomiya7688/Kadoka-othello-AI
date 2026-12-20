#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

#include "kadoka_othello/playout.hpp"

namespace kadoka::othello::gumbel_allocation {

/*
{
  "責務": { "Gumbel 配分": "少ない試行数でも候補手を比べやすくするため、候補の部分集合を Gumbel Top-k で選び、Sequential Halving で段階的に絞る純粋関数群（#166）" },
  "補足": [
    "Gumbel の乱数は探索資源の配分だけに使う内部 randomness。最終的な手の決め方（同点の tie-break）は変えない",
    "事前分布（policy prior）は一様とする。純粋モンテカルロには policy が無いため、log π は全候補で同じ値になる",
    "関数は盤面を見ず、候補数と試行上限と成績だけで決まる。乱数源は呼び出し側が渡す"
  ]
}
*/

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
    std::optional<std::uint64_t> budget) noexcept;

/*
{
  "責務": { "gumbel_top_k_indices": "Gumbel(0) の雑音を加えた値の上位 k 個の添字を選ぶ（#166）" },
  "処理": [
    "候補ごとに Gumbel(0) の標本 g = -log(-log(U)) を1つずつ引く（U は (0,1) の一様乱数）",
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
    std::mt19937_64& rng);

/*
{
  "責務": { "sequential_halving_phase_count": "候補数 m を残り 1 つまで半減させるのに必要な段階数を返す（#166）" },
  "処理": ["ceil(log2(m)) を返す。m が 1 以下なら 0"],
  "引数": { "m": "最初の候補数" },
  "戻り値": { "size_t": "段階数" }
}
*/
std::size_t sequential_halving_phase_count(std::size_t m) noexcept;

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
    std::size_t survivors) noexcept;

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
    std::vector<std::size_t> survivors);

}  // namespace kadoka::othello::gumbel_allocation
