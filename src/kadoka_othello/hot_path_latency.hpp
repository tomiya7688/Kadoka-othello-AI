#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "kadoka_othello/benchmark_corpus.hpp"

// hot path の latency（p50・p95・p99・max）と throughput の profile、および p95 の regression 判定
// （Issue #99）。計測対象は #175・#176 の hot path（position_mobility と frontier feature）で、
// 固定 benchmark corpus の局面を使う。時間は実行環境に依存する参考値であり、期待値にはしない。
// 回帰の判定は基準の報告との相対比（現在の p95 ÷ 基準の p95）だけで行い、絶対値では判定しない。
namespace kadoka::othello::benchmark {

/*
{
  "責務": { "kLatencyProfileFormat・kLatencyProfileVersion": "latency profile JSON の形式名と版。形式を変えたら版を上げる" }
}
*/
inline constexpr const char* kLatencyProfileFormat = "kadoka.hot_path_latency_profile";
inline constexpr int kLatencyProfileVersion = 1;

/*
{
  "責務": { "kRegressionFormat・kRegressionVersion": "p95 regression 判定 JSON の形式名と版" }
}
*/
inline constexpr const char* kRegressionFormat = "kadoka.hot_path_regression";
inline constexpr int kRegressionVersion = 1;

/*
{
  "責務": { "kDefaultP95MaxRatio": "既定の p95 の上限比（現在の p95 ÷ 基準の p95 がこれを超えると不合格）。CLI で省略した時に使う" }
}
*/
inline constexpr double kDefaultP95MaxRatio = 1.5;

/*
{
  "責務": { "LatencyStats": "1 つの評価対象・段階・盤サイズの時間の要約（マイクロ秒。環境依存）を保持する" },
  "フィールド": {
    "samples": "計測した 1 回ごとの時間の個数",
    "p50_us": "50 パーセンタイル",
    "p95_us": "95 パーセンタイル（regression の判定に使う）",
    "p99_us": "99 パーセンタイル",
    "max_us": "最大値",
    "mean_us": "平均値"
  }
}
*/
struct LatencyStats {
    std::size_t samples{};
    double p50_us{};
    double p95_us{};
    double p99_us{};
    double max_us{};
    double mean_us{};
};

/*
{
  "責務": { "LatencyProfileRow": "盤サイズ・評価対象・段階（cold・warm）ごとの latency と throughput を保持する" },
  "フィールド": {
    "board_size": "盤の一辺",
    "metric": "評価対象の名前（position_mobility・frontier）",
    "phase": "段階。cold は各局面の初回の 1 回、warm は繰り返し計測した評価",
    "latency": "時間の要約",
    "evaluations_per_sec": "throughput（評価回数 ÷ 評価に使った合計時間。環境依存）"
  }
}
*/
struct LatencyProfileRow {
    std::size_t board_size{};
    std::string metric;
    std::string phase;
    LatencyStats latency;
    double evaluations_per_sec{};
};

/*
{
  "責務": { "HardwareInfo": "計測した環境の情報（比較の注意用の metadata）を保持する" },
  "フィールド": {
    "hardware_concurrency": "論理 CPU の数",
    "platform": "OS の名前（コンパイル時に決まる）",
    "compiler": "コンパイラの名前と版",
    "build_type": "release または debug（NDEBUG の有無）"
  }
}
*/
struct HardwareInfo {
    std::size_t hardware_concurrency{};
    std::string platform;
    std::string compiler;
    std::string build_type;
};

/*
{
  "責務": { "LatencyProfileReport": "latency profile 全体の結果。環境 metadata・件数・行の配列を保持する" },
  "フィールド": {
    "repeat": "1 局面あたりの warm 計測回数",
    "position_count": "計測した局面数（corpus の件数）",
    "hardware": "計測環境の metadata",
    "rows": "盤サイズ・評価対象・段階ごとの行"
  }
}
*/
struct LatencyProfileReport {
    std::size_t repeat{};
    std::size_t position_count{};
    HardwareInfo hardware;
    std::vector<LatencyProfileRow> rows;
};

/*
{
  "責務": { "RegressionRow": "1 つの（盤サイズ・評価対象）の warm p95 を基準と比べた結果を保持する" },
  "フィールド": {
    "board_size": "盤の一辺",
    "metric": "評価対象の名前",
    "baseline_p95_us": "基準の warm p95（マイクロ秒）",
    "current_p95_us": "現在の warm p95（マイクロ秒）",
    "ratio": "現在の p95 ÷ 基準の p95",
    "passed": "上限比以下なら true"
  }
}
*/
struct RegressionRow {
    std::size_t board_size{};
    std::string metric;
    double baseline_p95_us{};
    double current_p95_us{};
    double ratio{};
    bool passed{};
};

/*
{
  "責務": { "RegressionResult": "p95 regression 判定の全体結果。上限比と、行ごとの判定を保持する" },
  "フィールド": {
    "max_ratio": "使った上限比",
    "passed": "全行が合格で、かつ欠けた行が無い時に true",
    "rows": "比較した行",
    "missing": "基準にある、または現在の計測にある（片方だけの）行の説明。1 件でもあれば不合格"
  }
}
*/
struct RegressionResult {
    double max_ratio{};
    bool passed{};
    std::vector<RegressionRow> rows;
    std::vector<std::string> missing;
};

/*
{
  "責務": { "measure_latency_profile": "corpus の各局面で mobility と frontier の初回（cold）と繰り返し（warm）の時間を測り、latency と throughput の profile にまとめる" },
  "処理": [
    "局面ごとに、ウォームアップ前の初回の評価の時間を cold の標本にする（各評価対象につき 1 件）",
    "その後 1 回ウォームアップし、repeat 回の評価の時間を warm の標本にする",
    "盤サイズ・評価対象・段階ごとに標本を集め、p50・p95・p99・max・平均と、評価回数 ÷ 合計時間を求める",
    "hardware metadata を環境から読む"
  ],
  "引数": {
    "entries": "parse_benchmark_corpus で読んだ corpus の局面",
    "repeat": "1 局面あたりの warm 計測回数（1 以上）"
  },
  "戻り値": "LatencyProfileReport。rows は盤サイズ・評価対象・段階の順に並ぶ",
  "副作用": "なし（盤は変更しない。時間は実行環境に依存する）",
  "エラー": { "std::invalid_argument": "repeat が 0 の時、または値が有限でない時" }
}
*/
[[nodiscard]] LatencyProfileReport measure_latency_profile(const std::vector<BenchmarkEntry>& entries, std::size_t repeat);

/*
{
  "責務": { "serialize_latency_profile": "latency profile を JSON の文字列にする（キーの並びは固定）" },
  "処理": "形式名・版・注記・repeat・局面数・hardware・行の配列を固定の順序で書く。数値は有限であることを確かめてから書く",
  "引数": { "report": "latency profile の結果" },
  "戻り値": "JSON の文字列",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "数値が有限でない時" }
}
*/
[[nodiscard]] std::string serialize_latency_profile(const LatencyProfileReport& report);

/*
{
  "責務": { "parse_latency_profile_rows": "serialize_latency_profile の JSON（基準の報告）から warm の行を読む" },
  "処理": "parse_json_strict で読み、形式名と版を確かめ、rows の phase が warm の行を盤サイズ・評価対象・p95 として取り出す",
  "引数": { "text": "基準の JSON 全文" },
  "戻り値": "warm の行（LatencyProfileRow。p95 だけ意味を持つ）",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "形式名・版が違う時、または必要な項目が無い時" }
}
*/
[[nodiscard]] std::vector<LatencyProfileRow> parse_latency_profile_rows(const std::string& text);

/*
{
  "責務": { "compare_p95_regression": "現在の warm p95 を基準の warm p95 と比べ、上限比を超える行を不合格にする" },
  "処理": [
    "現在の warm の各行について、同じ盤サイズ・評価対象の基準の行を探す",
    "基準の行が無い、または現在の計測に無い基準の行があれば missing に書き、不合格にする",
    "ratio = 現在の p95 ÷ 基準の p95 を求め、max_ratio 以下なら合格にする"
  ],
  "引数": {
    "current": "現在の latency profile",
    "baseline_rows": "基準の warm の行（parse_latency_profile_rows の結果）",
    "max_ratio": "上限比（有限で 1 より大きい値）"
  },
  "戻り値": "RegressionResult",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "max_ratio が有限で 1 以下の時、基準の p95 が 0 以下の時" }
}
*/
[[nodiscard]] RegressionResult compare_p95_regression(
    const LatencyProfileReport& current,
    const std::vector<LatencyProfileRow>& baseline_rows,
    double max_ratio);

/*
{
  "責務": { "serialize_regression_result": "p95 regression 判定の結果を JSON の文字列にする（キーの並びは固定）" },
  "引数": { "result": "判定の結果" },
  "戻り値": "JSON の文字列",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "数値が有限でない時" }
}
*/
[[nodiscard]] std::string serialize_regression_result(const RegressionResult& result);

}  // namespace kadoka::othello::benchmark
