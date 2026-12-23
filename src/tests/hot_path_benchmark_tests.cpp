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

}  // namespace

int main(int argc, char** argv) {
    const std::string tool = argc >= 2 ? argv[1] : "";
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"measure_counts_match_corpus", test_measure_counts_match_corpus},
        {"json_counts_and_finite_values", test_json_counts_and_finite_values},
        {"rejects_zero_repeat", test_rejects_zero_repeat},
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
