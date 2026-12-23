#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/benchmark_corpus.hpp"
#include "kadoka_othello/hot_path_benchmark.hpp"
#include "kadoka_othello/hot_path_latency.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/process_launcher.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::benchmark;

namespace {

/*
{
  "責務": { "corpus_file_text": "リポジトリの固定 corpus ファイルの内容を読む（CRLF は LF に揃える）" },
  "戻り値": { "string": "corpus の JSON 全文" },
  "エラー": { "runtime_error": "ファイルを開けない時" },
  "副作用": "なし"
}
*/
std::string corpus_file_text() {
    const std::string path = std::string(KADOKA_REPO_ROOT) + "/evaluation/benchmark-corpus/benchmark_corpus_v1.json";
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("corpus を開けない: " + path);
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    std::string text;
    for (char c : buffer.str()) {
        if (c != '\r') text.push_back(c);
    }
    return text;
}

/*
{
  "責務": { "count_by_size": "局面一覧を盤サイズごとの件数に数える（検査の期待値）" },
  "引数": { "entries": "局面一覧" },
  "戻り値": "盤の一辺から件数への対応",
  "副作用": "なし"
}
*/
std::map<std::size_t, std::size_t> count_by_size(const std::vector<benchmark::BenchmarkEntry>& entries) {
    std::map<std::size_t, std::size_t> counts;
    for (const auto& entry : entries) {
        ++counts[entry.board.size()];
    }
    return counts;
}

/*
{
  "責務": { "test_measure_counts_match_corpus": "corpus の全局面を計測し、件数・盤サイズごとの件数・要約の samples が一致することを確かめる" },
  "処理": "parse → measure_hot_path（repeat 2）し、positions の件数と盤サイズごとの件数、summary の samples（件数 × repeat）を corpus と比べる",
  "エラー": { "test requirement failed": "件数が一致しない時" }
}
*/
void test_measure_counts_match_corpus() {
    const auto entries = benchmark::parse_benchmark_corpus(corpus_file_text());
    KADOKA_REQUIRE(entries.size() == 88);

    const std::size_t repeat = 2;
    const auto report = measure_hot_path(entries, repeat);
    KADOKA_REQUIRE(report.repeat == repeat);
    KADOKA_REQUIRE(report.positions.size() == entries.size());

    const auto expected = count_by_size(entries);
    KADOKA_REQUIRE(expected.at(6) == 30);
    KADOKA_REQUIRE(expected.at(8) == 30);
    KADOKA_REQUIRE(expected.at(10) == 28);

    std::map<std::size_t, std::size_t> measured;
    for (std::size_t i = 0; i < report.positions.size(); ++i) {
        KADOKA_REQUIRE(report.positions[i].id == entries[i].id);
        ++measured[report.positions[i].board_size];
    }
    KADOKA_REQUIRE(measured == expected);

    // 要約は盤サイズ 3 種 × 評価対象 2 種 = 6 件で、samples は局面数 × repeat
    KADOKA_REQUIRE(report.summary.size() == 6);
    for (const auto& summary : report.summary) {
        KADOKA_REQUIRE(summary.samples == expected.at(summary.board_size) * repeat);
    }
}

/*
{
  "責務": { "test_json_counts_and_finite_values": "報告を JSON にし、再び読んで件数と有限性を確かめる（時間の大小は検査しない）" },
  "処理": "serialize → parse_json_strict。positions の件数が corpus の局面数と一致し、値の欄（数値）がすべて有限であることを確かめる",
  "エラー": { "test requirement failed": "件数が一致しない時、または値が有限でない時" }
}
*/
void test_json_counts_and_finite_values() {
    const auto entries = benchmark::parse_benchmark_corpus(corpus_file_text());
    const auto report = measure_hot_path(entries, 1);
    const std::string text = serialize_hot_path_report(report);

    const JsonValue root = parse_json_strict(text);
    KADOKA_REQUIRE(root.kind == JsonValue::Kind::Object);
    KADOKA_REQUIRE(root.find("format") != nullptr && root.find("format")->string == kHotPathFormat);
    KADOKA_REQUIRE(root.find("data_role") != nullptr && root.find("data_role")->string == "benchmark");

    const JsonValue* count = root.find("position_count");
    const JsonValue* positions = root.find("positions");
    KADOKA_REQUIRE(count != nullptr && static_cast<std::size_t>(count->number) == entries.size());
    KADOKA_REQUIRE(positions != nullptr && positions->kind == JsonValue::Kind::Array);
    KADOKA_REQUIRE(positions->array.size() == entries.size());

    const char* numeric_fields[] = {
        "board_size",
        "mobility_diff",
        "mobility_diff_normalized",
        "frontier",
        "frontier_normalized",
        "mobility_us_median",
        "frontier_us_median",
    };
    for (const JsonValue& position : positions->array) {
        KADOKA_REQUIRE(position.kind == JsonValue::Kind::Object);
        for (const char* field : numeric_fields) {
            const JsonValue* value = position.find(field);
            KADOKA_REQUIRE(value != nullptr);
            KADOKA_REQUIRE(value->kind == JsonValue::Kind::Number);
            KADOKA_REQUIRE(std::isfinite(value->number));
        }
    }

    const JsonValue* summary = root.find("summary");
    KADOKA_REQUIRE(summary != nullptr && summary->array.size() == 6);
    for (const JsonValue& row : summary->array) {
        KADOKA_REQUIRE(std::isfinite(row.find("p50_us")->number));
        KADOKA_REQUIRE(std::isfinite(row.find("p95_us")->number));
    }
}

/*
{
  "責務": { "test_rejects_zero_repeat": "計測回数 0 を拒否する（黙って空の結果を返さない）" },
  "エラー": { "test requirement failed": "例外が投げられない時" }
}
*/
void test_rejects_zero_repeat() {
    const auto entries = benchmark::parse_benchmark_corpus(corpus_file_text());
    bool thrown = false;
    try {
        (void)measure_hot_path(entries, 0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

/*
{
  "責務": { "test_tool_writes_full_report": "CLI ツールを実行し、出力ファイルの件数と形式を確かめる（ツールの配線の検査）" },
  "引数": { "tool": "ツールの実行ファイルのパス（ctest が渡す）" },
  "処理": "run_process_and_wait でツールを corpus と回数 1 を引数配列で shell を介さず実行し、出力ファイルを読んで件数を確かめる（#27）",
  "エラー": { "test requirement failed": "ツールが失敗した時、または件数が一致しない時" }
}
*/
void test_tool_writes_full_report(const std::string& tool) {
    const auto output = test::temp_root() / "hot_path_report.json";
    const std::string corpus = std::string(KADOKA_REPO_ROOT) + "/evaluation/benchmark-corpus/benchmark_corpus_v1.json";
    KADOKA_REQUIRE(kadoka::othello::run_process_and_wait(tool, {corpus, "1", output.string()}) == 0);

    std::ifstream in(output, std::ios::binary);
    KADOKA_REQUIRE(static_cast<bool>(in));
    std::ostringstream buffer;
    buffer << in.rdbuf();
    const JsonValue root = parse_json_strict(buffer.str());
    const JsonValue* positions = root.find("positions");
    KADOKA_REQUIRE(positions != nullptr);
    KADOKA_REQUIRE(positions->array.size() == 88);
}

/*
{
  "責務": { "find_row": "latency profile から盤サイズ・評価対象・段階の行を探す（検査用）" },
  "引数": { "report": "latency profile", "size": "盤の一辺", "metric": "評価対象", "phase": "段階" },
  "戻り値": "見つかった行。無ければ test requirement failed になる",
  "副作用": "なし"
}
*/
const LatencyProfileRow& find_row(const LatencyProfileReport& report, std::size_t size, const std::string& metric, const std::string& phase) {
    for (const auto& row : report.rows) {
        if (row.board_size == size && row.metric == metric && row.phase == phase) {
            return row;
        }
    }
    KADOKA_REQUIRE(false);
    return report.rows.front();
}

/*
{
  "責務": { "test_latency_profile_counts_and_order": "latency profile の行数・件数・段階ごとの標本数と、パーセンタイルの順序を確かめる（時間の大小は検査しない）" },
  "処理": "measure_latency_profile（repeat 2）。行は 3 盤サイズ × 2 評価対象 × 2 段階 = 12。cold は局面数、warm は局面数 × repeat。p50 ≤ p95 ≤ p99 ≤ max を確かめる",
  "エラー": { "test requirement failed": "件数・順序・有限性が合わない時" }
}
*/
void test_latency_profile_counts_and_order() {
    const auto entries = benchmark::parse_benchmark_corpus(corpus_file_text());
    const std::size_t repeat = 2;
    const auto report = measure_latency_profile(entries, repeat);
    KADOKA_REQUIRE(report.repeat == repeat);
    KADOKA_REQUIRE(report.position_count == entries.size());
    KADOKA_REQUIRE(report.rows.size() == 12);

    const auto expected = count_by_size(entries);
    for (const auto& row : report.rows) {
        const std::size_t positions = expected.at(row.board_size);
        const std::size_t want = row.phase == "cold" ? positions : positions * repeat;
        KADOKA_REQUIRE(row.latency.samples == want);
        KADOKA_REQUIRE(std::isfinite(row.latency.p50_us));
        KADOKA_REQUIRE(row.latency.p50_us <= row.latency.p95_us);
        KADOKA_REQUIRE(row.latency.p95_us <= row.latency.p99_us);
        KADOKA_REQUIRE(row.latency.p99_us <= row.latency.max_us);
        KADOKA_REQUIRE(std::isfinite(row.latency.mean_us));
        KADOKA_REQUIRE(std::isfinite(row.evaluations_per_sec));
        KADOKA_REQUIRE(row.evaluations_per_sec >= 0.0);
    }
}

/*
{
  "責務": { "test_latency_profile_json": "latency profile を JSON にし、再び読んで形式・行数・有限性を確かめる" },
  "エラー": { "test requirement failed": "形式名・行数・数値の有限性が合わない時" }
}
*/
void test_latency_profile_json() {
    const auto entries = benchmark::parse_benchmark_corpus(corpus_file_text());
    const auto report = measure_latency_profile(entries, 1);
    const JsonValue root = parse_json_strict(serialize_latency_profile(report));
    KADOKA_REQUIRE(root.find("format") != nullptr && root.find("format")->string == kLatencyProfileFormat);
    KADOKA_REQUIRE(root.find("data_role") != nullptr && root.find("data_role")->string == "benchmark");
    KADOKA_REQUIRE(root.find("position_count") != nullptr && static_cast<std::size_t>(root.find("position_count")->number) == entries.size());
    const JsonValue* hardware = root.find("hardware");
    KADOKA_REQUIRE(hardware != nullptr && hardware->kind == JsonValue::Kind::Object);
    KADOKA_REQUIRE(hardware->find("build_type") != nullptr && !hardware->find("build_type")->string.empty());
    const JsonValue* rows = root.find("rows");
    KADOKA_REQUIRE(rows != nullptr && rows->array.size() == 12);
    for (const JsonValue& row : rows->array) {
        for (const char* field : {"board_size", "samples", "p50_us", "p95_us", "p99_us", "max_us", "mean_us", "evaluations_per_sec"}) {
            const JsonValue* value = row.find(field);
            KADOKA_REQUIRE(value != nullptr && value->kind == JsonValue::Kind::Number && std::isfinite(value->number));
        }
    }
}

/*
{
  "責務": { "test_regression_same_baseline_passes": "同じ報告を基準にすると、比が 1 付近になり合格することを確かめる" },
  "処理": "報告を JSON にして warm の行を読み直し、同じ報告と比べる。上限比 kDefaultP95MaxRatio で合格、比は 1 付近",
  "エラー": { "test requirement failed": "不合格、または比が 1 から離れている時" }
}
*/
void test_regression_same_baseline_passes() {
    const auto entries = benchmark::parse_benchmark_corpus(corpus_file_text());
    const auto report = measure_latency_profile(entries, 1);
    const auto baseline = parse_latency_profile_rows(serialize_latency_profile(report));
    KADOKA_REQUIRE(baseline.size() == 6);
    const auto result = compare_p95_regression(report, baseline, kDefaultP95MaxRatio);
    KADOKA_REQUIRE(result.passed);
    KADOKA_REQUIRE(result.missing.empty());
    KADOKA_REQUIRE(result.rows.size() == 6);
    for (const auto& row : result.rows) {
        KADOKA_REQUIRE(std::fabs(row.ratio - 1.0) < 1e-6);
    }
}

/*
{
  "責務": { "synthetic_report": "判定の検査用に、p95 を固定値で持つ latency profile を作る（時間に依存しない）" },
  "引数": { "p95": "全行の warm の p95（マイクロ秒）" },
  "戻り値": "盤サイズ 6・8 の warm 行を 2 評価対象ずつ持つ報告",
  "副作用": "なし"
}
*/
LatencyProfileReport synthetic_report(double p95) {
    LatencyProfileReport report;
    report.repeat = 1;
    for (std::size_t size : {6, 8}) {
        for (const char* metric : {"frontier", "position_mobility"}) {
            LatencyProfileRow row;
            row.board_size = size;
            row.metric = metric;
            row.phase = "warm";
            row.latency.samples = 1;
            row.latency.p95_us = p95;
            report.rows.push_back(row);
        }
    }
    return report;
}

/*
{
  "責務": { "test_regression_threshold_fails_slowdown": "p95 が上限比を超える時に不合格、以下なら合格になることを固定値で確かめる" },
  "処理": "基準の p95 を 10、現在を 16（比 1.6）と 12（比 1.2）にし、上限比 1.5 で判定する",
  "エラー": { "test requirement failed": "判定が期待と違う時" }
}
*/
void test_regression_threshold_fails_slowdown() {
    const auto baseline = parse_latency_profile_rows(serialize_latency_profile(synthetic_report(10.0)));
    const auto slow = compare_p95_regression(synthetic_report(16.0), baseline, 1.5);
    KADOKA_REQUIRE(!slow.passed);
    KADOKA_REQUIRE(slow.rows.size() == 4);
    const auto fine = compare_p95_regression(synthetic_report(12.0), baseline, 1.5);
    KADOKA_REQUIRE(fine.passed);
}

/*
{
  "責務": { "test_regression_rejects_missing_rows": "基準と現在で行が片方だけの時に不合格にする（黙って通さない）" },
  "エラー": { "test requirement failed": "欠けた行を見逃した時" }
}
*/
void test_regression_rejects_missing_rows() {
    auto baseline = parse_latency_profile_rows(serialize_latency_profile(synthetic_report(10.0)));
    baseline.pop_back();
    const auto result = compare_p95_regression(synthetic_report(10.0), baseline, 1.5);
    KADOKA_REQUIRE(!result.passed);
    KADOKA_REQUIRE(!result.missing.empty());
}

/*
{
  "責務": { "test_regression_rejects_bad_input": "上限比の不正（1 以下・NaN）と、形式違いの基準を拒否する" },
  "エラー": { "test requirement failed": "例外が投げられない時" }
}
*/
void test_regression_rejects_bad_input() {
    const auto baseline = parse_latency_profile_rows(serialize_latency_profile(synthetic_report(10.0)));
    bool thrown = false;
    try {
        (void)compare_p95_regression(synthetic_report(10.0), baseline, 1.0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);

    thrown = false;
    try {
        (void)compare_p95_regression(synthetic_report(10.0), baseline, std::nan(""));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);

    thrown = false;
    try {
        const auto entries = benchmark::parse_benchmark_corpus(corpus_file_text());
        (void)parse_latency_profile_rows(serialize_hot_path_report(measure_hot_path(entries, 1)));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

/*
{
  "責務": { "test_latency_tool_gate": "latency ツールを実行し、基準なしは成功、基準の p95 が極小なら不合格（終了コード 3）になることを確かめる" },
  "引数": { "tool": "ツールの実行ファイルのパス（ctest が渡す）" },
  "処理": "corpus と回数 1 で profile を書く。その profile を基準にして成功（上限比 1000000）を確かめる。p95 を 1e-9 にした基準では終了コード 3 になることを確かめる",
  "エラー": { "test requirement failed": "終了コードが期待と違う時、または出力が読めない時" }
}
*/
void test_latency_tool_gate(const std::string& tool) {
    const std::string corpus = std::string(KADOKA_REPO_ROOT) + "/evaluation/benchmark-corpus/benchmark_corpus_v1.json";
    const auto profile = test::temp_root() / "latency_profile.json";
    KADOKA_REQUIRE(run_process_and_wait(tool, {corpus, "1", profile.string()}) == 0);

    std::ifstream in(profile, std::ios::binary);
    KADOKA_REQUIRE(static_cast<bool>(in));
    std::ostringstream buffer;
    buffer << in.rdbuf();

    KADOKA_REQUIRE(run_process_and_wait(tool, {corpus, "1", (test::temp_root() / "latency_profile2.json").string(), profile.string(), "1000000"}) == 0);

    const auto tight = test::temp_root() / "latency_baseline_tight.json";
    {
        std::ofstream out(tight, std::ios::binary);
        out << serialize_latency_profile(synthetic_report(1.0e-9));
    }
    KADOKA_REQUIRE(run_process_and_wait(tool, {corpus, "1", (test::temp_root() / "latency_profile3.json").string(), tight.string(), "1.5"}) == 3);
}

}  // namespace

int main(int argc, char** argv) {
    const std::string tool = argc >= 2 ? argv[1] : "";
    const std::string latency_tool = argc >= 3 ? argv[2] : "";
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"measure_counts_match_corpus", test_measure_counts_match_corpus},
        {"json_counts_and_finite_values", test_json_counts_and_finite_values},
        {"rejects_zero_repeat", test_rejects_zero_repeat},
        {"latency_profile_counts_and_order", test_latency_profile_counts_and_order},
        {"latency_profile_json", test_latency_profile_json},
        {"regression_same_baseline_passes", test_regression_same_baseline_passes},
        {"regression_threshold_fails_slowdown", test_regression_threshold_fails_slowdown},
        {"regression_rejects_missing_rows", test_regression_rejects_missing_rows},
        {"regression_rejects_bad_input", test_regression_rejects_bad_input},
        {"latency_tool_gate", [&latency_tool] {
             if (latency_tool.empty()) {
                 throw std::runtime_error("latency ツールのパスが無い");
             }
             test_latency_tool_gate(latency_tool);
         }},
        {"tool_writes_full_report", [&tool] {
             if (tool.empty()) {
                 throw std::runtime_error("ツールのパスが無い");
             }
             test_tool_writes_full_report(tool);
         }},
    };

    int failed = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[PASS] " << name << '\n';
        } catch (const std::exception& error) {
            ++failed;
            std::cout << "[FAIL] " << name << ": " << error.what() << '\n';
        }
    }
    return failed == 0 ? 0 : 1;
}
