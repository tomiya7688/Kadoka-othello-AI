#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/playout.hpp"
#include "kadoka_othello/selective_allocation.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

// 純粋モンテカルロ AI の識別子（#139）。時間制限は profile の id から決まる
inline constexpr std::string_view kPureMonteCarloEngineId = "kadoka.pure_monte_carlo";

// 標準の時間制限（ミリ秒）。UI や League はこの値から profile を作る
inline constexpr std::uint64_t kPureMonteCarloStandardTimeLimitsMs[] = {100, 500, 1000, 5000, 30000};

/*
{
  "責務": { "PureMonteCarloAllocation": "候補手への playout の配分方式を表す（#166）" },
  "値": {
    "RoundRobin": "全合法手へ順に1回ずつ playout する既定の方式（#139 の挙動そのもの）",
    "GumbelSequentialHalving": "Gumbel Top-k で候補の部分集合を選び、Sequential Halving で成績の悪い半分ずつ捨てる（#166）。既定では無効",
    "SelectiveNarrowing": "全合法手へ均等に initial_visits 回ずつ sample してから、絞り込み policy で候補を段階的に減らす（Selective MC）。既定では無効"
  }
}
*/
enum class PureMonteCarloAllocation {
    RoundRobin,
    GumbelSequentialHalving,
    SelectiveNarrowing,
};

/*
{
  "責務": { "PureMonteCarloConfig": "純粋モンテカルロ AI の設定（時間制限・試行上限・seed・配分方式）を保持する（#139, #166）" },
  "フィールド": {
    "time_limit_ms": "1手あたりの壁時計の制限時間（ミリ秒）。1 以上",
    "max_simulations": "playout 数の上限。未指定は時間だけで止める。テストと再現実験のための決定的な上限",
    "seed": "playout 用の乱数 seed。0 は OS の乱数を使う既存規約",
    "allocation": "候補への配分方式。既定は RoundRobin（既存の挙動を変えない）",
    "gumbel_top_k": "GumbelSequentialHalving の時に考慮する候補数の上限（Gumbel Top-k の k）。2 以上。既定 16",
    "selective_policy": "SelectiveNarrowing の時の絞り込み方式（TopK か ConfidenceBound）。既定 TopK",
    "selective_initial_visits": "SelectiveNarrowing の時の、初期均等 sampling で各候補へ与える playout 数。1 以上。既定 4。以後の各段階でも同じ数を与える",
    "selective_min_survivors": "SelectiveNarrowing の時に残す候補数の下限。1 以上。既定 2",
    "selective_confidence_z": "ConfidenceBound の信頼区間の係数。0 以上の有限値。既定 1.96（約95%）",
    "selective_adaptive": "true の時、絞り込みの各段階で候補ごとの playout 数を adaptive に決める（#90）。既定 false（全残存候補へ initial_visits 回ずつ与える従来の挙動）",
    "selective_exploration_floor": "selective_adaptive の時、残った候補へ段階ごとに必ず与える最低 playout 数。1 以上。既定 1",
    "selective_close_extra": "selective_adaptive の時、最良に近い候補へ段階ごとに追加する playout 数。0 以上。既定 2",
    "selective_max_share": "selective_adaptive の時、1段階の合計に対して1候補が占めてよい割合の上限。0 より大きく 1 以下。既定 0.5（1候補への誤集中を防ぐ guard）"
  },
  "補足": [
    "AI 実装は1本化し、時間制限だけを設定で変える（Profile ごとにコードを複製しない）",
    "max_simulations を指定すると、同じ seed で同じ結果になる（時間制限は影響しない）",
    "GumbelSequentialHalving は max_simulations を予算として使う。試行上限が 2 未満の時は round-robin に戻る（低予算の fallback）",
    "SelectiveNarrowing は max_simulations が候補数未満の時は round-robin に戻る（全合法手の最低観測を保つため）"
  ]
}
*/
struct PureMonteCarloConfig {
    std::uint64_t time_limit_ms{1000};
    std::optional<std::uint64_t> max_simulations;
    std::uint64_t seed{0};
    PureMonteCarloAllocation allocation{PureMonteCarloAllocation::RoundRobin};
    std::size_t gumbel_top_k{16};
    selective_allocation::SurvivorPolicy selective_policy{selective_allocation::SurvivorPolicy::TopK};
    std::uint64_t selective_initial_visits{4};
    std::size_t selective_min_survivors{2};
    double selective_confidence_z{1.96};
    bool selective_adaptive{false};
    std::uint64_t selective_exploration_floor{1};
    std::uint64_t selective_close_extra{2};
    double selective_max_share{0.5};
};

/*
{
  "責務": { "PureMonteCarloCandidateStats": "1つの候補手について、playout の成績と手番の情報を保持する（#139）" },
  "フィールド": {
    "move": "候補の手",
    "stats": "この候補からの playout の成績（勝敗・石差・試行数）"
  }
}
*/
struct PureMonteCarloCandidateStats {
    Position move{};
    playout::PlayoutStats stats;
};

/*
{
  "責務": { "PureMonteCarloSearchResult": "1手の探索結果（選んだ手・候補別の成績・計測値）を保持する（#139）" },
  "フィールド": {
    "decision": "判断結果。合法手が無い時は Pass、それ以外は Move",
    "candidates": "全合法手の成績。合法手の順序を保つ",
    "total_playouts": "実行した playout の総数。candidates の試行数の合計と一致する",
    "fallback": "playout を1回も完了できず、先頭の合法手を返した時に true",
    "elapsed_ms": "探索に使った壁時計の時間（ミリ秒）。診断用で、判断には使わない",
    "simulations_per_sec": "playout の毎秒数。経過時間が 0 の時は 0",
    "gumbel_candidates": "Gumbel 配分で考慮した候補数（Top-k）。round-robin の時は 0。Top-k に選ばれなかった候補は playout を1回も受けない（永久除外）",
    "halving_rounds": "Sequential Halving で候補を半分に絞った段階数。round-robin の時は 0",
    "selective_stages": "SelectiveNarrowing で候補を絞った段階数（初期均等 sampling は含まない）。それ以外は 0",
    "selective_final_candidates": "SelectiveNarrowing で最後まで残った候補数。それ以外は 0",
    "selective_max_stage_visits": "adaptive 配分で、1段階に1候補へ与えた playout 数の最大。adaptive 以外は 0"
  },
  "補足": ["単一の合法手の時は playout を省略し、total_playouts は 0 になる"]
}
*/
struct PureMonteCarloSearchResult {
    AIDecision decision;
    std::vector<PureMonteCarloCandidateStats> candidates;
    std::uint64_t total_playouts{0};
    bool fallback{false};
    double elapsed_ms{0.0};
    double simulations_per_sec{0.0};
    // Gumbel 配分の時だけ使う診断（#166）。考慮した候補数（Top-k の m）と、半減を行った段階数
    std::size_t gumbel_candidates{0};
    std::size_t halving_rounds{0};
    // Selective MC の時だけ使う診断（絞った段階数と最後まで残った候補数）
    std::size_t selective_stages{0};
    std::size_t selective_final_candidates{0};
    // Selective MC の adaptive 配分の時だけ使う診断（#90）。段階ごとに候補へ与えた playout 数の最大（guard の確認用）
    std::uint64_t selective_max_stage_visits{0};
};

/*
{
  "責務": { "select_best_candidate": "候補の成績から最良の候補の添字を選ぶ（#139）" },
  "処理": [
    "試行数が 0 の候補は選ばない",
    "勝率が最も高い候補を選ぶ",
    "勝率が同じなら平均終局石差が大きい候補を選ぶ",
    "それも同じなら試行数が多い候補を選ぶ",
    "それも同じなら添字（合法手の順序）が小さい候補を選ぶ"
  ],
  "引数": { "candidates": "候補の成績。合法手の順序で並んでいること" },
  "戻り値": { "optional<size_t>": "選んだ候補の添字。試行された候補が無ければ空" },
  "補足": ["決め方は seed に依存せず、同じ成績なら必ず同じ手を選ぶ"]
}
*/
std::optional<std::size_t> select_best_candidate(
    const std::vector<PureMonteCarloCandidateStats>& candidates) noexcept;

/*
{
  "責務": { "pure_monte_carlo_profile_id": "時間制限から profile の識別子を作る（#139）" },
  "処理": ["kadoka.pure_monte_carlo.<ms>ms の形式の文字列を返す"],
  "引数": { "time_limit_ms": "1手の制限時間（ミリ秒）" },
  "戻り値": { "string": "profile の識別子" }
}
*/
std::string pure_monte_carlo_profile_id(std::uint64_t time_limit_ms);

/*
{
  "責務": { "parse_pure_monte_carlo_profile_id": "profile の識別子から制限時間（ミリ秒）を読む（#139）" },
  "処理": [
    "kadoka.pure_monte_carlo.<ms>ms の形式だけを受理する",
    "ms は 1 以上 60000 以下の 10 進の桁だけを許す（符号・空白・接頭辞は拒否）"
  ],
  "引数": { "id": "読む識別子" },
  "戻り値": { "optional<uint64_t>": "制限時間（ミリ秒）。形式が違う時は空" },
  "補足": ["builtin の factory が package の id から時間制限を決めるために使う"]
}
*/
std::optional<std::uint64_t> parse_pure_monte_carlo_profile_id(std::string_view id) noexcept;

/*
{
  "責務": { "PureMonteCarloAI": "評価関数・定石・通常探索を使わず、一様ランダム playout の勝率だけで着手を決める AI（#139）" },
  "処理": [
    "合法手を全て候補にし、候補へ round-robin で playout を割り当てる",
    "制限時間（壁時計）か playout 上限に達したら止める。実行中の playout は完了させて集計する",
    "最良の候補は select_best_candidate で選ぶ",
    "playout を1回も完了できなかった時は先頭の合法手を返す（fallback）"
  ],
  "フィールド": {
    "config_": "時間制限・試行上限・seed",
    "rng_": "playout の乱数源（AI 実体ごとに持つ）"
  },
  "補足": [
    "playout の共通処理は playout::run_random_playout に分離し、この AI はそれを使う reference user",
    "AI 実体は対局ごとに作る。乱数の状態は実体が持ち、対局の間で共有しない"
  ]
}
*/
class PureMonteCarloAI final : public IAIEngine {
public:
    // 設定を検査して AI を作る。time_limit_ms が 0 の時や max_simulations が 0 の時は例外
    explicit PureMonteCarloAI(PureMonteCarloConfig config);

    [[nodiscard]] std::string id() const override;
    [[nodiscard]] AIOutput think(const AIInput& input) override;
    [[nodiscard]] AIInspection inspect(const AIInput& input) override;

    /*
    {
      "責務": { "search": "1手の探索を行い、候補別の成績と計測値を返す（#139）" },
      "処理": [
        "盤面の合法手を列挙し、0 個なら Pass、1 個なら playout 無しで返す",
        "期限は設定の制限時間と input.time_control の判断期限の早い方にする",
        "期限を過ぎていなければ、候補を順に1回ずつ playout して次の round へ進む",
        "配分が round-robin の時は、候補を順に1回ずつ playout する。GumbelSequentialHalving の時は Gumbel Top-k と Sequential Halving で候補を絞りながら playout する（#166）",
        "期限切れか playout 上限で止め、select_best_candidate で手を選ぶ（Gumbel の時は生き残った候補の中から選ぶ）"
      ],
      "引数": { "input": "盤面・手番・時間の情報" },
      "戻り値": { "PureMonteCarloSearchResult": "判断結果と候補別の成績" },
      "副作用": "乱数の状態を進める。壁時計を読む",
      "エラー": { "invalid_argument": "盤面が無い時" }
    }
    */
    [[nodiscard]] PureMonteCarloSearchResult search(const AIInput& input);

private:
    PureMonteCarloConfig config_;
    std::mt19937_64 rng_;
};

/*
{
  "責務": { "make_pure_monte_carlo_factory_config": "profile の識別子と seed から設定を作る（#139）" },
  "処理": ["識別子を解析し、制限時間を設定へ入れる", "解析できない識別子は空を返す"],
  "引数": { "id": "profile の識別子", "seed": "playout の seed" },
  "戻り値": { "optional<PureMonteCarloConfig>": "設定。識別子が不正なら空" }
}
*/
std::optional<PureMonteCarloConfig> make_pure_monte_carlo_config(std::string_view id, std::uint64_t seed) noexcept;

}  // namespace kadoka::othello
