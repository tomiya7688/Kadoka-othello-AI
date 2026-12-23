#include "kadoka_othello/hot_path_benchmark.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/evaluator_core.hpp"
#include "kadoka_othello/evaluator_features.hpp"
#include "kadoka_othello/json_escape.hpp"
#include "kadoka_othello/mobility_features.hpp"

namespace kadoka::othello::benchmark {

namespace {

/*
{
  "責務": { "require_finite": "値が有限であることを確かめる。有限でなければ例外にする（NaN・Inf を結果に残さない）" },
  "引数": { "value": "確かめる値", "name": "エラーに書く項目名" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "値が有限でない時" }
}
*/
void require_finite(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string("hot path の値が有限でない: ") + name);
    }
}

/*
{
  "責務": { "elapsed_us": "開始と終了の時刻からマイクロ秒を求める" },
  "引数": { "start": "開始時刻", "end": "終了時刻" },
  "戻り値": "経過時間（マイクロ秒）",
  "副作用": "なし"
}
*/
double elapsed_us(std::chrono::steady_clock::time_point start, std::chrono::steady_clock::time_point end) {
    return std::chrono::duration<double, std::micro>(end - start).count();
}

/*
{
  "責務": { "percentile": "時間の列から、最近傍順位法で指定のパーセンタイルを求める" },
  "処理": "列を昇順に並べ、順位 ceil(p × n) を 1 始まりの位置として値を返す（n は個数、列が空なら 0）",
  "引数": {
    "samples": "時間の列（マイクロ秒）",
    "p": "パーセンタイル（0 より大きく 1 以下）"
  },
  "戻り値": "パーセンタイルの値（マイクロ秒）",
  "副作用": "なし（引数の列は copy して並べる）"
}
*/
double percentile(std::vector<double> samples, double p) {
    if (samples.empty()) {
        return 0.0;
    }
    std::sort(samples.begin(), samples.end());
    const auto rank = static_cast<std::size_t>(std::ceil(p * static_cast<double>(samples.size())));
    const std::size_t index = std::min(samples.size(), std::max<std::size_t>(rank, 1)) - 1;
    return samples[index];
}

/*
{
  "責務": { "side_text": "手番の色を JSON 用の文字列にする" },
  "引数": { "side": "手番の色" },
  "戻り値": "black または white",
  "副作用": "なし"
}
*/
std::string side_text(Player side) {
    return side == Player::Black ? "black" : "white";
}

/*
{
  "責務": { "measure_one": "1 局面について、mobility と frontier を repeat 回評価し、時間の列と最後の値を返す" },
  "処理": [
    "1 回ウォームアップのため評価する",
    "position_mobility を repeat 回評価し、1 回ごとの時間を記録する",
    "frontier feature の evaluate を repeat 回評価し、1 回ごとの時間を記録する",
    "最後の評価の値を局面の結果として使う"
  ],
  "引数": {
    "entry": "計測する corpus の局面",
    "repeat": "計測回数（1 以上）",
    "mobility_samples": "position_mobility の時間の列（出力先）",
    "frontier_samples": "frontier feature の時間の列（出力先）"
  },
  "戻り値": "HotPathPosition（時間の中央値は呼び出し側で入れる前の値として 0 を入れる）",
  "副作用": "mobility_samples と frontier_samples に時間を追加する",
  "エラー": { "std::invalid_argument": "値が有限でない時" }
}
*/
HotPathPosition measure_one(
    const BenchmarkEntry& entry,
    std::size_t repeat,
    std::vector<double>& mobility_samples,
    std::vector<double>& frontier_samples) {
    const Board& board = entry.board;
    const Player side = entry.side;

    evalcore::EvaluationContext context;
    context.board = &board;
    context.side = side;
    context.board_size = board.size();
    context.empties = board.count(Cell::Empty);

    const auto frontier_feature = evalcore::features::make_frontier_feature(
        evalcore::features::FrontierComponent::Frontier);

    // ウォームアップ（初回の割り当てや分岐予測の偏りを時間に含めない）
    (void)mobility::position_mobility(board, side);
    (void)frontier_feature->evaluate(context);

    mobility::PositionMobility last_mobility{};
    for (std::size_t i = 0; i < repeat; ++i) {
        const auto start = std::chrono::steady_clock::now();
        last_mobility = mobility::position_mobility(board, side);
        const auto end = std::chrono::steady_clock::now();
        mobility_samples.push_back(elapsed_us(start, end));
    }

    evalcore::FeatureValue last_frontier{};
    for (std::size_t i = 0; i < repeat; ++i) {
        const auto start = std::chrono::steady_clock::now();
        last_frontier = frontier_feature->evaluate(context);
        const auto end = std::chrono::steady_clock::now();
        frontier_samples.push_back(elapsed_us(start, end));
    }

    require_finite(last_frontier.raw, "frontier.raw");
    require_finite(last_frontier.normalized, "frontier.normalized");
    require_finite(last_mobility.mobility_diff_normalized, "mobility_diff_normalized");

    HotPathPosition result;
    result.id = entry.id;
    result.board_size = board.size();
    result.side = side_text(side);
    result.mobility_diff = last_mobility.mobility_diff;
    result.mobility_diff_normalized = last_mobility.mobility_diff_normalized;
    result.frontier = last_frontier.raw;
    result.frontier_normalized = last_frontier.normalized;
    return result;
}

/*
{
  "責務": { "median_of": "時間の列の中央値を求める（局面ごとの代表値）" },
  "引数": { "samples": "時間の列（マイクロ秒）" },
  "戻り値": "中央値（マイクロ秒）。列が空なら 0",
  "副作用": "なし"
}
*/
double median_of(const std::vector<double>& samples) {
    return percentile(samples, 0.5);
}

/*
{
  "責務": { "json_number": "有限な数値を JSON の数として書く" },
  "引数": { "value": "書く値（有限であること）" },
  "戻り値": "数値の文字列",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "値が有限でない時" }
}
*/
std::string json_number(double value) {
    require_finite(value, "json_number");
    std::ostringstream out;
    out << std::setprecision(12) << value;
    return out.str();
}

}  // namespace

HotPathReport measure_hot_path(const std::vector<BenchmarkEntry>& entries, std::size_t repeat) {
    if (repeat == 0) {
        throw std::invalid_argument("hot path の計測回数は 1 以上である必要がある");
    }

    HotPathReport report;
    report.repeat = repeat;
    report.positions.reserve(entries.size());

    // 盤サイズ・評価対象ごとの全時間を集める（要約の p50・p95 用）
    struct Bucket {
        std::size_t board_size;
        std::string metric;
        std::vector<double> samples;
    };
    std::vector<Bucket> buckets;

    for (const BenchmarkEntry& entry : entries) {
        std::vector<double> mobility_samples;
        std::vector<double> frontier_samples;
        mobility_samples.reserve(repeat);
        frontier_samples.reserve(repeat);

        HotPathPosition position = measure_one(entry, repeat, mobility_samples, frontier_samples);
        position.mobility_us_median = median_of(mobility_samples);
        position.frontier_us_median = median_of(frontier_samples);
        report.positions.push_back(position);

        const std::size_t size = entry.board.size();
        auto bucket_for = [&buckets, size](const std::string& metric) -> Bucket& {
            for (Bucket& bucket : buckets) {
                if (bucket.board_size == size && bucket.metric == metric) {
                    return bucket;
                }
            }
            buckets.push_back(Bucket{size, metric, {}});
            return buckets.back();
        };
        auto& mobility_bucket = bucket_for("position_mobility");
        mobility_bucket.samples.insert(mobility_bucket.samples.end(), mobility_samples.begin(), mobility_samples.end());
        auto& frontier_bucket = bucket_for("frontier");
        frontier_bucket.samples.insert(frontier_bucket.samples.end(), frontier_samples.begin(), frontier_samples.end());
    }

    for (const Bucket& bucket : buckets) {
        HotPathSummary summary;
        summary.board_size = bucket.board_size;
        summary.metric = bucket.metric;
        summary.samples = bucket.samples.size();
        summary.p50_us = percentile(bucket.samples, 0.5);
        summary.p95_us = percentile(bucket.samples, 0.95);
        require_finite(summary.p50_us, "summary.p50_us");
        require_finite(summary.p95_us, "summary.p95_us");
        report.summary.push_back(summary);
    }
    return report;
}

std::string serialize_hot_path_report(const HotPathReport& report) {
    std::ostringstream out;
    out << "{\n";
    out << "  \"format\": \"" << kHotPathFormat << "\",\n";
    out << "  \"version\": " << kHotPathVersion << ",\n";
    out << "  \"data_role\": \"benchmark\",\n";
    out << "  \"timing_note\": \"時間は実行環境に依存する参考値であり、期待値ではない\",\n";
    out << "  \"repeat\": " << report.repeat << ",\n";
    out << "  \"position_count\": " << report.positions.size() << ",\n";
    out << "  \"positions\": [\n";
    for (std::size_t i = 0; i < report.positions.size(); ++i) {
        const HotPathPosition& p = report.positions[i];
        out << "    {"
            << "\"id\": \"" << json_escape_string(p.id) << "\", "
            << "\"board_size\": " << p.board_size << ", "
            << "\"side\": \"" << p.side << "\", "
            << "\"mobility_diff\": " << p.mobility_diff << ", "
            << "\"mobility_diff_normalized\": " << json_number(p.mobility_diff_normalized) << ", "
            << "\"frontier\": " << json_number(p.frontier) << ", "
            << "\"frontier_normalized\": " << json_number(p.frontier_normalized) << ", "
            << "\"mobility_us_median\": " << json_number(p.mobility_us_median) << ", "
            << "\"frontier_us_median\": " << json_number(p.frontier_us_median) << "}";
        out << (i + 1 < report.positions.size() ? ",\n" : "\n");
    }
    out << "  ],\n";
    out << "  \"summary\": [\n";
    for (std::size_t i = 0; i < report.summary.size(); ++i) {
        const HotPathSummary& s = report.summary[i];
        out << "    {"
            << "\"board_size\": " << s.board_size << ", "
            << "\"metric\": \"" << json_escape_string(s.metric) << "\", "
            << "\"samples\": " << s.samples << ", "
            << "\"p50_us\": " << json_number(s.p50_us) << ", "
            << "\"p95_us\": " << json_number(s.p95_us) << "}";
        out << (i + 1 < report.summary.size() ? ",\n" : "\n");
    }
    out << "  ]\n";
    out << "}\n";
    return out.str();
}

}  // namespace kadoka::othello::benchmark
