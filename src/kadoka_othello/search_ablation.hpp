#pragma once

// 探索の ablation と nodes/latency benchmark runner（Issue #189）。
// 固定 benchmark corpus（#187）の各局面を、固定深さ・固定ノード数・固定時間の3条件で読み、
// 「同 depth の正しさ」と「同 wall-clock の実利」を別の表で出す。
// 木の再帰と根の入口は search_core::search_root_fixed_depth を再利用し、ここでは重複させない。
// 時間の計測値は報告用で、結果の正しさの検査には使わない（検査はノード数と値・最善手だけで行う）。

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/benchmark_corpus.hpp"
#include "kadoka_othello/search_budget.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::search_ablation {

/*
{
  "責務": { "kSearchAblationReportFormat・kSearchAblationReportVersion": "報告 JSON の形式名と版。形式を変えたら版を上げる" }
}
*/
inline constexpr const char* kSearchAblationReportFormat = "kadoka.search_ablation_report";
inline constexpr int kSearchAblationReportVersion = 1;

/*
{
  "責務": { "BenchmarkMode": "1回の計測がどの上限で止まるかを表す。3つを分けて報告する" },
  "処理": [
    "fixed_depth は全局面を同じ深さで読み、ノード数と値の正しさを比べる（決定的）",
    "fixed_node は同じノード上限の中で反復深化し、到達した完了深さを比べる（決定的）",
    "fixed_time は同じ時間上限の中で反復深化する。ノード数と完了深さは時計で変わるため検査しない"
  ]
}
*/
enum class BenchmarkMode {
    FixedDepth,
    FixedNode,
    FixedTime,
};

/*
{
  "責務": { "AblationSwitch": "比較の対象になる探索の機能。実装の有無を機能ごとに区別する" },
  "補足": ["実装されていない機能は、結果を作らず unsupported として報告する（偽の値を出さない）"]
}
*/
enum class AblationSwitch {
    TranspositionTable,
    AlphaBetaVsPvs,
    MoveOrdering,
    IterativeDeepening,
    Aspiration,
    ExactThreshold,
    ParityOrdering,
};

/*
{
  "責務": { "switch_name": "AblationSwitch の名前を報告用の文字列で返す" },
  "処理": ["列挙子ごとに固定の名前（snake_case）を返す"],
  "引数": { "value": "機能" },
  "戻り値": { "string": "報告 JSON で使う名前" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string switch_name(AblationSwitch value);

/*
{
  "責務": { "mode_name": "BenchmarkMode の名前を報告用の文字列で返す" },
  "処理": ["fixed_depth・fixed_node・fixed_time のいずれかを返す"],
  "引数": { "mode": "計測条件" },
  "戻り値": { "string": "報告 JSON で使う名前" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string mode_name(BenchmarkMode mode);

/*
{
  "責務": { "AblationConfig": "1つの比較条件。TT の on/off だけを実装済みの機能として持つ" },
  "フィールド": {
    "name": "報告で使う条件名（例: tt_on, tt_off）",
    "tt_enabled": "置換表を使うか"
  }
}
*/
struct AblationConfig {
    std::string name;
    bool tt_enabled{true};
};

/*
{
  "責務": { "RunOptions": "1回の計測の条件（深さ・上限・繰り返し・置換表の大きさ）" },
  "フィールド": {
    "mode": "計測条件",
    "depth": "fixed_depth の読みの深さ。fixed_node・fixed_time では反復深化の最大深さ",
    "max_nodes": "fixed_node の総ノード上限",
    "max_time_ms": "fixed_time の1局面あたりの時間上限（ミリ秒）",
    "repeats": "同じ局面を繰り返す回数。延べ時間の分布（p50/p95/p99）を取るため",
    "tt_entries": "置換表の要求件数"
  },
  "補足": ["repeats は1以上。0 にすると latency の分布が空になる"]
}
*/
struct RunOptions {
    BenchmarkMode mode{BenchmarkMode::FixedDepth};
    std::size_t depth{3};
    std::uint64_t max_nodes{200000};
    std::uint64_t max_time_ms{50};
    std::size_t repeats{3};
    std::size_t tt_entries{1U << 16};
};

/*
{
  "責務": { "PositionMetrics": "1局面・1条件での計測結果" },
  "フィールド": {
    "id": "corpus の局面 ID",
    "category": "corpus の分類",
    "board_size": "盤の一辺",
    "completed_depth": "完了した最大の深さ（1つも完了しなければ 0）",
    "value": "完了した深さの手番側視点の値。未完了なら空",
    "best_move": "完了した深さの最善手。未完了なら空",
    "best_in_expected": "exact annotation がある時、最善手がその最善手集合に入るか。無ければ空",
    "exact_solved": "完了深さが1以上で、結果が exact として使えたか",
    "nodes": "使ったノード数の合計（反復深化の全呼び出しの和）",
    "tt_probes・tt_hits・tt_cutoffs": "置換表の参照数・ヒット数・打ち切り数",
    "latency_ns": "繰り返しごとの経過時間（ナノ秒。報告用で検査しない）"
  }
}
*/
struct PositionMetrics {
    std::string id;
    std::string category;
    std::size_t board_size{0};
    std::size_t completed_depth{0};
    std::optional<int> value;
    std::optional<Position> best_move;
    std::optional<bool> best_in_expected;
    bool exact_solved{false};
    std::uint64_t nodes{0};
    std::uint64_t tt_probes{0};
    std::uint64_t tt_hits{0};
    std::uint64_t tt_cutoffs{0};
    std::vector<std::uint64_t> latency_ns;
};

/*
{
  "責務": { "ConfigSummary": "1つの条件・1つの計測条件での局面全体の集計" },
  "フィールド": {
    "config": "比較条件の名前",
    "mode": "計測条件",
    "positions": "計測した局面数",
    "nodes_total・nodes_mean": "ノード数の総和と平均",
    "nodes_per_sec": "総ノード数を総経過時間で割った値（報告用）",
    "latency_p50_ns・latency_p95_ns・latency_p99_ns": "繰り返しごとの経過時間の分位点（報告用）",
    "tt_hit_rate・tt_cutoff_rate": "置換表の参照のうち、ヒットと打ち切りの割合。参照が無ければ空",
    "mean_completed_depth": "局面ごとの完了深さの平均",
    "exact_solved": "exact として使えた局面数",
    "best_set_matches": "exact annotation を持つ局面のうち最善手が最善手集合に入った数",
    "best_set_checked": "best_set_matches の母数（exact annotation を持つ局面数）",
    "values": "局面ごとの値（TT on/off の正しさ比較に使う。局面 ID 順）"
  }
}
*/
struct ConfigSummary {
    std::string config;
    BenchmarkMode mode{BenchmarkMode::FixedDepth};
    std::size_t positions{0};
    std::uint64_t nodes_total{0};
    double nodes_mean{0.0};
    double nodes_per_sec{0.0};
    std::uint64_t latency_p50_ns{0};
    std::uint64_t latency_p95_ns{0};
    std::uint64_t latency_p99_ns{0};
    std::optional<double> tt_hit_rate;
    std::optional<double> tt_cutoff_rate;
    double mean_completed_depth{0.0};
    std::size_t exact_solved{0};
    std::size_t best_set_matches{0};
    std::size_t best_set_checked{0};
    std::vector<std::optional<int>> values;
};

/*
{
  "責務": { "RegressionThreshold": "候補条件が基準条件から悪化してよい上限を表す（設定可能）" },
  "フィールド": {
    "max_nodes_ratio": "候補のノード数の総和が基準の何倍まで許されるか（fixed_depth の比較に使う。1.0 なら増やせない）",
    "max_depth_drop": "局面ごとの平均完了深さが基準より何深さまで下がってよいか（fixed_node・fixed_time の比較に使う）"
  }
}
*/
struct RegressionThreshold {
    double max_nodes_ratio{1.05};
    double max_depth_drop{0.25};
};

/*
{
  "責務": { "compute_percentile": "昇順の標本から、最近順位法で分位点を返す" },
  "処理": [
    "標本が空なら 0 を返す",
    "順位は ceil(p × 件数) を 1 始まりで求め、範囲に収める",
    "標本は引数のコピーを昇順に並べてから使う"
  ],
  "引数": { "samples": "標本（順不同でよい）", "percent": "分位点（0〜100）" },
  "戻り値": { "uint64": "分位点の値" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::uint64_t compute_percentile(std::vector<std::uint64_t> samples, double percent);

/*
{
  "責務": { "run_position": "1局面を指定の条件で読み、計測結果を返す" },
  "処理": [
    "fixed_depth は指定の深さを1回読む",
    "fixed_node・fixed_time は深さ1から反復深化し、上限に達する直前の完了深さを記録する",
    "置換表は繰り返しごとに clear してから使う。tt_enabled が偽なら置換表を渡さない",
    "経過時間は繰り返しごとに測り、latency_ns に積む"
  ],
  "引数": {
    "entry": "corpus の1局面",
    "config": "比較条件",
    "options": "計測条件"
  },
  "戻り値": { "PositionMetrics": "局面1件分の計測結果" },
  "副作用": "置換表を作って使う（呼び出しごとに新しく作る）",
  "エラー": "std::invalid_argument: repeats が 0 の時"
}
*/
[[nodiscard]] PositionMetrics run_position(
    const benchmark::BenchmarkEntry& entry,
    const AblationConfig& config,
    const RunOptions& options);

/*
{
  "責務": { "summarize": "局面ごとの計測結果を、条件ごとの集計に変える" },
  "処理": [
    "ノード数の総和・平均、完了深さの平均、exact 解決数を数える",
    "置換表の参照があれば、ヒット率と打ち切り率を割合で出す",
    "latency は全繰り返しの標本を集めて p50・p95・p99 を出す",
    "nodes_per_sec は総ノード数を総経過時間（秒）で割る。総時間が0なら0"
  ],
  "引数": {
    "config": "比較条件",
    "options": "計測条件",
    "metrics": "局面ごとの計測結果（ID 順）"
  },
  "戻り値": { "ConfigSummary": "集計結果" },
  "副作用": "なし"
}
*/
[[nodiscard]] ConfigSummary summarize(
    const AblationConfig& config,
    const RunOptions& options,
    const std::vector<PositionMetrics>& metrics);

/*
{
  "責務": { "BenchmarkRun": "1つの条件・1つの計測条件での、局面ごとの結果と集計の組" },
  "フィールド": {
    "metrics": "局面ごとの計測結果（corpus の並び順）",
    "summary": "metrics を集計した結果"
  }
}
*/
struct BenchmarkRun {
    std::vector<PositionMetrics> metrics;
    ConfigSummary summary;
};

/*
{
  "責務": { "run_benchmark": "corpus 全体を1つの条件・1つの計測条件で計測し、局面ごとの結果と集計を返す（BenchmarkRun）" },
  "処理": [
    "entries の順に run_position を呼ぶ",
    "全局面の結果を summarize に渡して集計する"
  ],
  "引数": {
    "entries": "固定 benchmark corpus の局面",
    "config": "比較条件",
    "options": "計測条件"
  },
  "戻り値": { "BenchmarkRun": "局面ごとの結果と、その集計" },
  "副作用": "置換表を局面ごとに作る"
}
*/
[[nodiscard]] BenchmarkRun run_benchmark(
    const std::vector<benchmark::BenchmarkEntry>& entries,
    const AblationConfig& config,
    const RunOptions& options);

/*
{
  "責務": { "check_tt_correctness": "同じ深さで、置換表あり・なしの値と最善手が一致するかを確かめる（fixed_depth 専用）" },
  "処理": [
    "局面 ID で両方の結果を対応づける",
    "完了深さ・値・最善手が全局面で一致すれば空を返す",
    "一致しない局面の ID と理由を並べて返す"
  ],
  "引数": { "with_tt": "置換表ありの結果", "without_tt": "置換表なしの結果" },
  "戻り値": { "vector<string>": "不一致の説明。空なら一致" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<std::string> check_tt_correctness(
    const std::vector<PositionMetrics>& with_tt,
    const std::vector<PositionMetrics>& without_tt);

/*
{
  "責務": { "check_regression": "候補の集計が、基準から閾値を超えて悪化していないかを確かめる" },
  "処理": [
    "fixed_depth なら、候補のノード数の総和が基準の max_nodes_ratio 倍を超えたら違反とする",
    "fixed_node・fixed_time なら、平均完了深さが基準より max_depth_drop を超えて下がったら違反とする",
    "基準と候補で局面数が違う時は、比較せず違反として報告する"
  ],
  "引数": {
    "baseline": "基準条件の集計",
    "candidate": "候補条件の集計",
    "threshold": "悪化の上限"
  },
  "戻り値": { "vector<string>": "違反の説明。空なら閾値内" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<std::string> check_regression(
    const ConfigSummary& baseline,
    const ConfigSummary& candidate,
    const RegressionThreshold& threshold);

/*
{
  "責務": { "serialize_report": "計測結果を機械可読な JSON 文字列にする" },
  "処理": [
    "format・version・盤サイズごとの局面数・未実装の機能の一覧を先頭に書く",
    "各条件の集計を summaries に、局面ごとの結果を positions に、ID 順で書く",
    "数値の浮動小数は固定の桁数で書く"
  ],
  "引数": {
    "runs": "条件ごとの計測結果",
    "unsupported": "未実装の機能（報告に残すが結果は作らない）"
  },
  "戻り値": { "string": "JSON 文字列" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string serialize_report(
    const std::vector<BenchmarkRun>& runs,
    const std::vector<AblationSwitch>& unsupported);

/*
{
  "責務": { "unsupported_switches": "まだ search_core に無い機能の一覧を返す" },
  "処理": ["TranspositionTable 以外の AblationSwitch を返す"],
  "戻り値": { "vector<AblationSwitch>": "未実装の機能" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<AblationSwitch> unsupported_switches();

}  // namespace kadoka::othello::search_ablation
