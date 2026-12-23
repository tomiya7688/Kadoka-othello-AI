#include "kadoka_othello/hot_path_latency.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "kadoka_othello/evaluator_core.hpp"
#include "kadoka_othello/evaluator_features.hpp"
#include "kadoka_othello/json_escape.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/mobility_features.hpp"

namespace kadoka::othello::benchmark {

namespace {

/*
{
  "責務": { "require_finite_latency": "値が有限であることを確かめる。有限でなければ例外にする（NaN・Inf を結果に残さない）" },
  "引数": { "value": "確かめる値", "name": "エラーに書く項目名" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "値が有限でない時" }
}
*/
void require_finite_latency(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string("latency profile の値が有限でない: ") + name);
    }
}

/*
{
  "責務": { "latency_elapsed_us": "開始と終了の時刻からマイクロ秒を求める" },
  "引数": { "start": "開始時刻", "end": "終了時刻" },
  "戻り値": "経過時間（マイクロ秒）",
  "副作用": "なし"
}
*/
double latency_elapsed_us(std::chrono::steady_clock::time_point start, std::chrono::steady_clock::time_point end) {
    return std::chrono::duration<double, std::micro>(end - start).count();
}

/*
{
  "責務": { "nearest_rank": "昇順に並んだ列から、最近傍順位法で指定のパーセンタイルを求める" },
  "処理": "順位 ceil(p × n) を 1 始まりの位置として値を返す（n は個数）",
  "引数": {
    "sorted": "昇順に並んだ時間の列（空でないこと）",
    "p": "パーセンタイル（0 より大きく 1 以下）"
  },
  "戻り値": "パーセンタイルの値（マイクロ秒）",
  "副作用": "なし"
}
*/
double nearest_rank(const std::vector<double>& sorted, double p) {
    const auto rank = static_cast<std::size_t>(std::ceil(p * static_cast<double>(sorted.size())));
    const std::size_t index = std::min(sorted.size(), std::max<std::size_t>(rank, 1)) - 1;
    return sorted[index];
}

/*
{
  "責務": { "summarize_latency": "時間の列から、件数・p50・p95・p99・max・平均を求める" },
  "処理": "列を昇順に並べ、最近傍順位法で各パーセンタイルを求める。列が空なら全て 0",
  "引数": { "samples": "時間の列（マイクロ秒）" },
  "戻り値": "LatencyStats",
  "副作用": "なし（引数の列は copy して並べる）"
}
*/
LatencyStats summarize_latency(std::vector<double> samples) {
    LatencyStats stats;
    stats.samples = samples.size();
    if (samples.empty()) {
        return stats;
    }
    std::sort(samples.begin(), samples.end());
    double total = 0.0;
    for (double value : samples) {
        total += value;
    }
    stats.p50_us = nearest_rank(samples, 0.50);
    stats.p95_us = nearest_rank(samples, 0.95);
    stats.p99_us = nearest_rank(samples, 0.99);
    stats.max_us = samples.back();
    stats.mean_us = total / static_cast<double>(samples.size());
    require_finite_latency(stats.p50_us, "p50_us");
    require_finite_latency(stats.p95_us, "p95_us");
    require_finite_latency(stats.p99_us, "p99_us");
    require_finite_latency(stats.max_us, "max_us");
    require_finite_latency(stats.mean_us, "mean_us");
    return stats;
}

/*
{
  "責務": { "throughput_of": "評価回数と合計時間から、1 秒あたりの評価回数を求める" },
  "処理": "合計時間が 0 以下なら 0 を返す（時計の分解能より短い計測の除算を避ける）",
  "引数": {
    "evaluations": "評価回数",
    "total_us": "評価に使った合計時間（マイクロ秒）"
  },
  "戻り値": "1 秒あたりの評価回数",
  "副作用": "なし"
}
*/
double throughput_of(std::size_t evaluations, double total_us) {
    if (total_us <= 0.0) {
        return 0.0;
    }
    return static_cast<double>(evaluations) / (total_us / 1.0e6);
}

/*
{
  "責務": { "make_hardware_info": "計測環境の metadata をコンパイル時と実行時の情報から作る" },
  "戻り値": "HardwareInfo",
  "副作用": "なし"
}
*/
HardwareInfo make_hardware_info() {
    HardwareInfo info;
    info.hardware_concurrency = static_cast<std::size_t>(std::thread::hardware_concurrency());
#if defined(_WIN32)
    info.platform = "windows";
#elif defined(__APPLE__)
    info.platform = "macos";
#elif defined(__linux__)
    info.platform = "linux";
#else
    info.platform = "other";
#endif
#if defined(__clang__)
    info.compiler = std::string("clang ") + __clang_version__;
#elif defined(__GNUC__)
    info.compiler = std::string("gcc ") + __VERSION__;
#elif defined(_MSC_VER)
    info.compiler = "msvc " + std::to_string(_MSC_VER);
#else
    info.compiler = "unknown";
#endif
#if defined(NDEBUG)
    info.build_type = "release";
#else
    info.build_type = "debug";
#endif
    return info;
}

/*
{
  "責務": { "ColdWarmSamples": "盤サイズごとに集めた cold（初回）と warm（繰り返し）の時間の標本を保持する" },
  "フィールド": {
    "mobility_cold": "position_mobility の初回の時間の列",
    "frontier_cold": "frontier feature の初回の時間の列",
    "mobility_warm": "position_mobility の繰り返しの時間の列",
    "frontier_warm": "frontier feature の繰り返しの時間の列"
  }
}
*/
struct ColdWarmSamples {
    std::vector<double> mobility_cold;
    std::vector<double> frontier_cold;
    std::vector<double> mobility_warm;
    std::vector<double> frontier_warm;
};

/*
{
  "責務": { "measure_latency_one": "1 局面について、mobility と frontier の初回（cold）と repeat 回（warm）の時間を測る" },
  "処理": [
    "ウォームアップの前に、position_mobility と frontier の初回の評価の時間を cold の標本に入れる",
    "1 回ウォームアップしてから、各評価対象を repeat 回評価し、1 回ごとの時間を warm の標本に入れる",
    "値の有限性を確かめる（時間の計測と値の出力を同じ呼び出しで行う）"
  ],
  "引数": {
    "entry": "計測する corpus の局面",
    "repeat": "warm の計測回数（1 以上）",
    "out": "cold と warm の標本の出力先"
  },
  "戻り値": "なし",
  "副作用": "out に時間を追加する。盤は変更しない",
  "エラー": { "std::invalid_argument": "値が有限でない時" }
}
*/
void measure_latency_one(const BenchmarkEntry& entry, std::size_t repeat, ColdWarmSamples& out) {
    const Board& board = entry.board;
    const Player side = entry.side;

    evalcore::EvaluationContext context;
    context.board = &board;
    context.side = side;
    context.board_size = board.size();
    context.empties = board.count(Cell::Empty);

    const auto frontier_feature = evalcore::features::make_frontier_feature(
        evalcore::features::FrontierComponent::Frontier);

    // cold: ウォームアップの前の初回の評価
    {
        const auto start = std::chrono::steady_clock::now();
        (void)mobility::position_mobility(board, side);
        const auto end = std::chrono::steady_clock::now();
        out.mobility_cold.push_back(latency_elapsed_us(start, end));
    }
    {
        const auto start = std::chrono::steady_clock::now();
        (void)frontier_feature->evaluate(context);
        const auto end = std::chrono::steady_clock::now();
        out.frontier_cold.push_back(latency_elapsed_us(start, end));
    }

    // warm: 1 回ウォームアップしてから repeat 回
    (void)mobility::position_mobility(board, side);
    (void)frontier_feature->evaluate(context);

    mobility::PositionMobility last_mobility{};
    for (std::size_t i = 0; i < repeat; ++i) {
        const auto start = std::chrono::steady_clock::now();
        last_mobility = mobility::position_mobility(board, side);
        const auto end = std::chrono::steady_clock::now();
        out.mobility_warm.push_back(latency_elapsed_us(start, end));
    }

    evalcore::FeatureValue last_frontier{};
    for (std::size_t i = 0; i < repeat; ++i) {
        const auto start = std::chrono::steady_clock::now();
        last_frontier = frontier_feature->evaluate(context);
        const auto end = std::chrono::steady_clock::now();
        out.frontier_warm.push_back(latency_elapsed_us(start, end));
    }

    require_finite_latency(last_frontier.raw, "frontier.raw");
    require_finite_latency(last_frontier.normalized, "frontier.normalized");
    require_finite_latency(last_mobility.mobility_diff_normalized, "mobility_diff_normalized");
}

/*
{
  "責務": { "json_num": "有限な数値を JSON の数として書く" },
  "引数": { "value": "書く値（有限であること）" },
  "戻り値": "数値の文字列",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "値が有限でない時" }
}
*/
std::string json_num(double value) {
    require_finite_latency(value, "json_num");
    std::ostringstream out;
    out << std::setprecision(12) << value;
    return out.str();
}

/*
{
  "責務": { "row_key_less": "行を盤サイズ・評価対象・段階の順に並べるための比較" },
  "引数": { "a": "比較する行", "b": "比較する行" },
  "戻り値": "a が b より前に並ぶ時 true",
  "副作用": "なし"
}
*/
bool row_key_less(const LatencyProfileRow& a, const LatencyProfileRow& b) {
    return std::tie(a.board_size, a.metric, a.phase) < std::tie(b.board_size, b.metric, b.phase);
}

}  // namespace

LatencyProfileReport measure_latency_profile(const std::vector<BenchmarkEntry>& entries, std::size_t repeat) {
    if (repeat == 0) {
        throw std::invalid_argument("latency profile の計測回数は 1 以上である必要がある");
    }

    LatencyProfileReport report;
    report.repeat = repeat;
    report.position_count = entries.size();
    report.hardware = make_hardware_info();

    // 盤サイズごとに、cold・warm の標本を集める
    struct Bucket {
        std::size_t board_size{};
        ColdWarmSamples samples;
    };
    std::vector<Bucket> buckets;

    for (const BenchmarkEntry& entry : entries) {
        const std::size_t size = entry.board.size();
        auto it = std::find_if(buckets.begin(), buckets.end(), [size](const Bucket& b) { return b.board_size == size; });
        if (it == buckets.end()) {
            buckets.push_back(Bucket{size, {}});
            it = buckets.end() - 1;
        }
        measure_latency_one(entry, repeat, it->samples);
    }

    for (const Bucket& bucket : buckets) {
        const struct {
            const char* metric;
            const char* phase;
            const std::vector<double>* samples;
        } groups[] = {
            {"frontier", "cold", &bucket.samples.frontier_cold},
            {"frontier", "warm", &bucket.samples.frontier_warm},
            {"position_mobility", "cold", &bucket.samples.mobility_cold},
            {"position_mobility", "warm", &bucket.samples.mobility_warm},
        };
        for (const auto& group : groups) {
            LatencyProfileRow row;
            row.board_size = bucket.board_size;
            row.metric = group.metric;
            row.phase = group.phase;
            double total = 0.0;
            for (double value : *group.samples) {
                total += value;
            }
            row.latency = summarize_latency(*group.samples);
            row.evaluations_per_sec = throughput_of(group.samples->size(), total);
            require_finite_latency(row.evaluations_per_sec, "evaluations_per_sec");
            report.rows.push_back(row);
        }
    }
    std::sort(report.rows.begin(), report.rows.end(), row_key_less);
    return report;
}

std::string serialize_latency_profile(const LatencyProfileReport& report) {
    std::ostringstream out;
    out << "{\n";
    out << "  \"format\": \"" << kLatencyProfileFormat << "\",\n";
    out << "  \"version\": " << kLatencyProfileVersion << ",\n";
    out << "  \"data_role\": \"benchmark\",\n";
    out << "  \"timing_note\": \"時間と throughput は実行環境に依存する参考値であり、期待値ではない。回帰は warm の p95 の相対比だけで判定する\",\n";
    out << "  \"repeat\": " << report.repeat << ",\n";
    out << "  \"position_count\": " << report.position_count << ",\n";
    out << "  \"hardware\": {"
        << "\"hardware_concurrency\": " << report.hardware.hardware_concurrency << ", "
        << "\"platform\": \"" << json_escape_string(report.hardware.platform) << "\", "
        << "\"compiler\": \"" << json_escape_string(report.hardware.compiler) << "\", "
        << "\"build_type\": \"" << json_escape_string(report.hardware.build_type) << "\"},\n";
    out << "  \"rows\": [\n";
    for (std::size_t i = 0; i < report.rows.size(); ++i) {
        const LatencyProfileRow& r = report.rows[i];
        out << "    {"
            << "\"board_size\": " << r.board_size << ", "
            << "\"metric\": \"" << json_escape_string(r.metric) << "\", "
            << "\"phase\": \"" << json_escape_string(r.phase) << "\", "
            << "\"samples\": " << r.latency.samples << ", "
            << "\"p50_us\": " << json_num(r.latency.p50_us) << ", "
            << "\"p95_us\": " << json_num(r.latency.p95_us) << ", "
            << "\"p99_us\": " << json_num(r.latency.p99_us) << ", "
            << "\"max_us\": " << json_num(r.latency.max_us) << ", "
            << "\"mean_us\": " << json_num(r.latency.mean_us) << ", "
            << "\"evaluations_per_sec\": " << json_num(r.evaluations_per_sec) << "}";
        out << (i + 1 < report.rows.size() ? ",\n" : "\n");
    }
    out << "  ]\n";
    out << "}\n";
    return out.str();
}

std::vector<LatencyProfileRow> parse_latency_profile_rows(const std::string& text) {
    const JsonValue root = parse_json_strict(text);
    if (json_string_of(json_member(root, "format"), "format") != kLatencyProfileFormat) {
        throw std::invalid_argument("基準の形式名が latency profile ではない");
    }
    if (static_cast<int>(json_number_of(json_member(root, "version"), "version")) != kLatencyProfileVersion) {
        throw std::invalid_argument("基準の版が対応していない");
    }

    std::vector<LatencyProfileRow> rows;
    for (const JsonValue& item : json_array_of(json_member(root, "rows"), "rows")) {
        const JsonValue& object = json_object_of(item, "row");
        if (json_string_of(json_member(object, "phase"), "phase") != "warm") {
            continue;
        }
        LatencyProfileRow row;
        row.board_size = static_cast<std::size_t>(json_number_of(json_member(object, "board_size"), "board_size"));
        row.metric = json_string_of(json_member(object, "metric"), "metric");
        row.phase = "warm";
        row.latency.p95_us = json_number_of(json_member(object, "p95_us"), "p95_us");
        rows.push_back(row);
    }
    return rows;
}

RegressionResult compare_p95_regression(
    const LatencyProfileReport& current,
    const std::vector<LatencyProfileRow>& baseline_rows,
    double max_ratio) {
    if (!std::isfinite(max_ratio) || max_ratio <= 1.0) {
        throw std::invalid_argument("上限比は 1 より大きく有限である必要がある");
    }

    RegressionResult result;
    result.max_ratio = max_ratio;
    result.passed = true;

    std::vector<bool> used(baseline_rows.size(), false);
    for (const LatencyProfileRow& row : current.rows) {
        if (row.phase != "warm") {
            continue;
        }
        const auto found = std::find_if(baseline_rows.begin(), baseline_rows.end(), [&row](const LatencyProfileRow& b) {
            return b.board_size == row.board_size && b.metric == row.metric;
        });
        const std::string label = std::to_string(row.board_size) + "x" + std::to_string(row.board_size) + " " + row.metric;
        if (found == baseline_rows.end()) {
            result.missing.push_back("基準に無い行: " + label);
            result.passed = false;
            continue;
        }
        used[static_cast<std::size_t>(found - baseline_rows.begin())] = true;

        const double base = found->latency.p95_us;
        if (!std::isfinite(base) || base <= 0.0) {
            throw std::invalid_argument("基準の p95 が 0 以下のため比較できない: " + label);
        }
        RegressionRow out;
        out.board_size = row.board_size;
        out.metric = row.metric;
        out.baseline_p95_us = base;
        out.current_p95_us = row.latency.p95_us;
        out.ratio = row.latency.p95_us / base;
        require_finite_latency(out.ratio, "ratio");
        out.passed = out.ratio <= max_ratio;
        result.passed = result.passed && out.passed;
        result.rows.push_back(out);
    }
    for (std::size_t i = 0; i < baseline_rows.size(); ++i) {
        if (!used[i]) {
            result.missing.push_back("現在の計測に無い基準の行: " + std::to_string(baseline_rows[i].board_size) +
                                     "x" + std::to_string(baseline_rows[i].board_size) + " " + baseline_rows[i].metric);
            result.passed = false;
        }
    }
    return result;
}

std::string serialize_regression_result(const RegressionResult& result) {
    std::ostringstream out;
    out << "{\n";
    out << "  \"format\": \"" << kRegressionFormat << "\",\n";
    out << "  \"version\": " << kRegressionVersion << ",\n";
    out << "  \"max_ratio\": " << json_num(result.max_ratio) << ",\n";
    out << "  \"passed\": " << (result.passed ? "true" : "false") << ",\n";
    out << "  \"rows\": [\n";
    for (std::size_t i = 0; i < result.rows.size(); ++i) {
        const RegressionRow& r = result.rows[i];
        out << "    {"
            << "\"board_size\": " << r.board_size << ", "
            << "\"metric\": \"" << json_escape_string(r.metric) << "\", "
            << "\"baseline_p95_us\": " << json_num(r.baseline_p95_us) << ", "
            << "\"current_p95_us\": " << json_num(r.current_p95_us) << ", "
            << "\"ratio\": " << json_num(r.ratio) << ", "
            << "\"passed\": " << (r.passed ? "true" : "false") << "}";
        out << (i + 1 < result.rows.size() ? ",\n" : "\n");
    }
    out << "  ],\n";
    out << "  \"missing\": [";
    for (std::size_t i = 0; i < result.missing.size(); ++i) {
        out << (i == 0 ? "" : ", ") << "\"" << json_escape_string(result.missing[i]) << "\"";
    }
    out << "]\n";
    out << "}\n";
    return out.str();
}

}  // namespace kadoka::othello::benchmark
