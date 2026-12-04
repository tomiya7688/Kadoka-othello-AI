#pragma once

#include "kadoka_othello/league.hpp"

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::othello {

/*
{
  "責務": { "LeagueMetricsFilter": "集計の対象を盤面と時間設定の fingerprint で絞る（#196）" },
  "フィールド": {
    "board_size": "この盤面の対局だけを集計する。未設定なら全盤面",
    "time_profile_fingerprint": "この時間設定の fingerprint の対局だけを集計する。未設定なら全て"
  },
  "補足": ["絞り込みは記録の項目の一致だけで行う。規則や版の解釈はしない"]
}
*/
struct LeagueMetricsFilter {
    std::optional<std::size_t> board_size;
    std::optional<std::string> time_profile_fingerprint;
};

/*
{
  "責務": { "LeagueResourceHint":
"参加者の資源量を外から渡す差し込み口。モデルサイズ・メモリは記録に無いため既定では未設定（#196）" }, "フィールド": {
    "model_bytes": "モデルの大きさ（バイト）",
    "peak_memory_bytes": "実行時の最大メモリ（バイト）"
  },
  "補足": ["値が無い項目は成果物で null になる。0 とは区別する"]
}
*/
struct LeagueResourceHint {
    std::optional<std::uint64_t> model_bytes;
    std::optional<std::uint64_t> peak_memory_bytes;
};

/*
{
  "責務": { "LeagueMetricsOptions": "集計の設定。絞り込みと、参加者ごとの資源量の差し込み口を持つ（#196）" },
  "フィールド": {
    "filter": "対象の絞り込み",
    "resources": "参加者 ID から資源量への対応。記録に無い値を外から渡す"
  }
}
*/
struct LeagueMetricsOptions {
    LeagueMetricsFilter filter;
    std::map<std::string, LeagueResourceHint> resources;
};

/*
{
  "責務": { "LeagueWdl": "勝ち・負け・引き分けの数を1つの側（全体・色別）について表す（#196）" },
  "補足": ["負けは相手の勝ちを数える。投了扱いの対局も勝敗に含める（#194）"]
}
*/
struct LeagueWdl {
    std::size_t wins{};
    std::size_t losses{};
    std::size_t draws{};
};

/*
{
  "責務": { "LeagueMetricTotal": "報告があった回数と合計を持つ。報告が無い時は合計を未設定として扱う（#196）" },
  "フィールド": {
    "reports": "その指標を報告した AI 呼び出しの回数",
    "total": "報告の合計。reports が 0 の時は意味を持たない"
  },
  "補足": ["0 の合計（報告あり）と未報告を区別するため、件数を必ず持つ"]
}
*/
struct LeagueMetricTotal {
    std::size_t reports{};
    double total{};
};

/*
{
  "責務": { "LeagueParticipantMetrics": "1 参加者の勝敗・石差・失敗率・AI の集計を表す（#196）" },
  "処理": [
    "勝敗は参加者の側から数える。失敗は負けた側に帰属させ、引き分けの失敗は unattributed_failures に数える",
    "AI の集計は、手番側の記録（black_ai・white_ai）がある対局だけで作る"
  ],
  "フィールド": {
    "score": "勝ち 1・引き分け 0.5 の平均",
    "timeout_rate・ai_error_rate・forfeit_rate": "対局数に対する割合。投了の内訳は failure の理由ごと",
    "latency_p50_us・latency_p95_us": "1 呼び出しごとの標本が記録に無いため、現在は常に未設定（後続）",
    "max_depth": "報告された最大の深さ。報告が無ければ未設定"
  }
}
*/
struct LeagueParticipantMetrics {
    std::string participant_id;
    std::size_t games{};
    LeagueWdl overall;
    LeagueWdl as_black;
    LeagueWdl as_white;
    double score{};
    std::int64_t disc_difference{};
    double mean_disc_difference{};
    std::size_t timeouts{};
    std::size_t ai_errors{};
    std::size_t ai_cancellations{};
    std::size_t retry_limit_forfeits{};
    std::size_t unattributed_failures{};
    double timeout_rate{};
    double ai_error_rate{};
    double forfeit_rate{};
    std::size_t games_with_ai_metrics{};
    std::size_t ai_calls{};
    double think_total_us{};
    double think_max_us{};
    std::optional<double> think_mean_us;
    LeagueMetricTotal nodes;
    LeagueMetricTotal simulations;
    LeagueMetricTotal search_effort;
    std::optional<std::size_t> max_depth;
    std::optional<double> latency_p50_us;
    std::optional<double> latency_p95_us;
    LeagueResourceHint resources;
};

/*
{
  "責務": { "LeaguePoolMetrics": "絞り込んだ対局全体の結果・失敗・不正な提案の集計を表す（#196）" },
  "フィールド": {
    "invalid_attempts_per_ai_call": "不正な提案の数を AI 呼び出し数で割った値。呼び出しが 0 の時は未設定",
    "unknown_failure_games": "v1 の記録など、失敗の理由が分からない対局の数"
  }
}
*/
struct LeaguePoolMetrics {
    std::size_t games{};
    std::size_t black_wins{};
    std::size_t white_wins{};
    std::size_t draws{};
    std::size_t timeouts{};
    std::size_t ai_errors{};
    std::size_t ai_cancellations{};
    std::size_t retry_limit_forfeits{};
    std::size_t unknown_failure_games{};
    std::size_t turns{};
    std::size_t ai_calls{};
    std::size_t invalid_attempts{};
    std::optional<double> invalid_attempts_per_ai_call;
    std::size_t total_black_discs{};
    std::size_t total_white_discs{};
};

/*
{
  "責務": { "LeaguePairMetrics": "同じ2参加者の対局（色を入れ替えた対局を含む）の直接対決の結果を表す（#196）" },
  "処理": [
    "first は participant_id の小さい方。勝敗と石差は first の側から数える",
    "色を入れ替えた2局は、同じ組の対局として合算する（paired の結果）"
  ]
}
*/
struct LeaguePairMetrics {
    std::string first_participant_id;
    std::string second_participant_id;
    std::size_t games{};
    LeagueWdl first;
    std::int64_t first_disc_difference{};
};

/*
{
  "責務": { "LeagueMetricsSummary": "絞り込んだ記録から作る集計の全体。参加者と組は ID の順に並ぶ（#196）" },
  "フィールド": {
    "input_games": "絞り込み前の対局数",
    "used_games": "絞り込み後の対局数"
  },
  "補足": ["同じ記録と設定からは同じ集計になる。記録の順は参加者の並びに影響しない"]
}
*/
struct LeagueMetricsSummary {
    LeagueMetricsFilter filter;
    std::size_t input_games{};
    std::size_t used_games{};
    LeaguePoolMetrics pool;
    std::vector<LeagueParticipantMetrics> participants;
    std::vector<LeaguePairMetrics> pairs;
};

/*
{
  "責務": { "league_record_matches": "対局の記録が絞り込みに合うかを調べる（#196）" },
  "引数": { "game": "調べる対局の記録", "filter": "絞り込み条件" },
  "戻り値": { "bool": "両方の条件に合うなら true。未設定の条件は合う扱い" }
}
*/
[[nodiscard]] bool league_record_matches(const LeagueGameRecord& game, const LeagueMetricsFilter& filter) noexcept;

/*
{
  "責務": { "summarize_league_games": "対局の記録の列から、絞り込んだ集計を作る（#196）" },
  "処理": [
    "絞り込みに合う対局だけを数える",
    "勝敗・石差・失敗の帰属・手番側の AI 集計を参加者ごとに足す",
    "参加者と組は ID の順に並べ、記録の順には依らない形にする"
  ],
  "引数": {
    "games": "対局の記録の列（kadoka.league_game.v1/v2 から読んだもの）",
    "options": "絞り込みと資源量の差し込み口"
  },
  "戻り値": { "LeagueMetricsSummary": "集計の全体" },
  "補足": ["記録に無い指標は未設定・件数 0 として出し、0 と混同しない"]
}
*/
[[nodiscard]] LeagueMetricsSummary summarize_league_games(const std::vector<LeagueGameRecord>& games,
                                                          const LeagueMetricsOptions& options = {});

/*
{
  "責務": { "write_league_summary_json": "集計を機械可読な JSON の成果物として書く（#196）" },
  "処理": [
    "format は kadoka.league_summary.v1。項目の順序と数値の書式を固定し、同じ集計から同じバイト列を作る",
    "未設定の値は null にする"
  ],
  "引数": {
    "output": "書き出し先",
    "summary": "書く集計",
    "input_fingerprint": "入力の game log 全体の fingerprint。空なら null"
  },
  "副作用": "output へ JSON を書く（末尾に改行を付ける）",
  "補足": ["入力の game log と絞り込み条件が分かれば、同じ成果物を再計算できる"]
}
*/
void write_league_summary_json(std::ostream& output, const LeagueMetricsSummary& summary,
                               const std::string& input_fingerprint);

} // namespace kadoka::othello
