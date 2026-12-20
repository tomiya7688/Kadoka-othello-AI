#include "kadoka_othello/search_ablation.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/benchmark_corpus.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
namespace ab = kadoka::othello::search_ablation;
namespace corpus = kadoka::othello::benchmark;

namespace {

// 盤サイズが指定の局面だけを、先頭から件数まで取り出す（テストを速く保つため）
std::vector<corpus::BenchmarkEntry> pick_entries(const std::vector<corpus::BenchmarkEntry>& all, std::size_t size,
                                                 std::size_t count) {
    std::vector<corpus::BenchmarkEntry> picked;
    for (const corpus::BenchmarkEntry& entry : all) {
        if (entry.board.size() == size) {
            picked.push_back(entry);
            if (picked.size() == count) break;
        }
    }
    return picked;
}

ab::RunOptions depth_options(std::size_t depth) {
    ab::RunOptions options;
    options.mode = ab::BenchmarkMode::FixedDepth;
    options.depth = depth;
    options.repeats = 1;
    return options;
}

// 名前の対応が報告に使う文字列と一致するか
void test_names() {
    KADOKA_REQUIRE(ab::mode_name(ab::BenchmarkMode::FixedDepth) == "fixed_depth");
    KADOKA_REQUIRE(ab::mode_name(ab::BenchmarkMode::FixedNode) == "fixed_node");
    KADOKA_REQUIRE(ab::mode_name(ab::BenchmarkMode::FixedTime) == "fixed_time");
    KADOKA_REQUIRE(ab::switch_name(ab::AblationSwitch::TranspositionTable) == "transposition_table");
    KADOKA_REQUIRE(ab::switch_name(ab::AblationSwitch::AlphaBetaVsPvs) == "alpha_beta_vs_pvs");
}

// 分位点は最近順位法で決まる（順不同の入力でも同じ）
void test_percentile() {
    std::vector<std::uint64_t> samples;
    for (std::uint64_t v = 100; v >= 1; --v) samples.push_back(v);
    KADOKA_REQUIRE(ab::compute_percentile(samples, 50.0) == 50);
    KADOKA_REQUIRE(ab::compute_percentile(samples, 95.0) == 95);
    KADOKA_REQUIRE(ab::compute_percentile(samples, 99.0) == 99);
    KADOKA_REQUIRE(ab::compute_percentile(samples, 100.0) == 100);
    KADOKA_REQUIRE(ab::compute_percentile({}, 50.0) == 0);
    KADOKA_REQUIRE(ab::compute_percentile({7}, 99.0) == 7);
}

// 固定深さのノード数と値・最善手は、同じ入力なら何度読んでも同じ（時間は含めない）
void test_fixed_depth_is_deterministic() {
    const auto entries = pick_entries(corpus::generate_benchmark_corpus(), 6, 4);
    KADOKA_REQUIRE(!entries.empty());
    for (const bool tt : {true, false}) {
        const ab::AblationConfig config{tt ? "tt_on" : "tt_off", tt};
        for (const corpus::BenchmarkEntry& entry : entries) {
            const ab::PositionMetrics a = ab::run_position(entry, config, depth_options(2));
            const ab::PositionMetrics b = ab::run_position(entry, config, depth_options(2));
            KADOKA_REQUIRE(a.nodes == b.nodes);
            KADOKA_REQUIRE(a.value == b.value);
            KADOKA_REQUIRE(a.best_move == b.best_move);
            KADOKA_REQUIRE(a.completed_depth == 2);
            KADOKA_REQUIRE(a.latency_ns.size() == 1);
        }
    }
}

// 置換表の有無で値と最善手は変わらず、置換表ありだけ参照が起きる
void test_tt_ablation_keeps_values() {
    const auto entries = pick_entries(corpus::generate_benchmark_corpus(), 8, 6);
    KADOKA_REQUIRE(!entries.empty());
    const ab::RunOptions options = depth_options(3);
    const ab::BenchmarkRun on = ab::run_benchmark(entries, {"tt_on", true}, options);
    const ab::BenchmarkRun off = ab::run_benchmark(entries, {"tt_off", false}, options);
    const auto problems = ab::check_tt_correctness(on.metrics, off.metrics);
    KADOKA_REQUIRE(problems.empty());
    KADOKA_REQUIRE(on.summary.tt_hit_rate.has_value());
    KADOKA_REQUIRE(!off.summary.tt_hit_rate.has_value());
    KADOKA_REQUIRE(!off.summary.tt_cutoff_rate.has_value());
    std::uint64_t probes = 0;
    for (const ab::PositionMetrics& m : off.metrics) probes += m.tt_probes;
    KADOKA_REQUIRE(probes == 0);
}

// ノード上限の中で読むので、総ノード数は上限を超えず、上限0なら何も完了しない
void test_fixed_node_budget() {
    const auto entries = pick_entries(corpus::generate_benchmark_corpus(), 6, 4);
    ab::RunOptions options;
    options.mode = ab::BenchmarkMode::FixedNode;
    options.depth = 6;
    options.repeats = 1;
    const ab::AblationConfig config{"tt_on", true};

    options.max_nodes = 0;
    for (const corpus::BenchmarkEntry& entry : entries) {
        const ab::PositionMetrics m = ab::run_position(entry, config, options);
        KADOKA_REQUIRE(m.completed_depth == 0);
        KADOKA_REQUIRE(m.nodes == 0);
        KADOKA_REQUIRE(!m.value.has_value());
    }

    options.max_nodes = 3000;
    for (const corpus::BenchmarkEntry& entry : entries) {
        const ab::PositionMetrics a = ab::run_position(entry, config, options);
        const ab::PositionMetrics b = ab::run_position(entry, config, options);
        KADOKA_REQUIRE(a.nodes <= options.max_nodes);
        KADOKA_REQUIRE(a.nodes == b.nodes && a.completed_depth == b.completed_depth);
        KADOKA_REQUIRE(a.completed_depth <= options.depth);
    }
}

// 時間上限の条件でも、完了深さは上限の深さを超えず、件数の検査だけを行う（時間の値は検査しない）
void test_fixed_time_runs() {
    const auto entries = pick_entries(corpus::generate_benchmark_corpus(), 6, 2);
    ab::RunOptions options;
    options.mode = ab::BenchmarkMode::FixedTime;
    options.depth = 4;
    options.max_time_ms = 1;
    options.repeats = 2;
    const ab::BenchmarkRun run = ab::run_benchmark(entries, {"tt_on", true}, options);
    KADOKA_REQUIRE(run.metrics.size() == entries.size());
    for (const ab::PositionMetrics& m : run.metrics) {
        KADOKA_REQUIRE(m.completed_depth <= options.depth);
        KADOKA_REQUIRE(m.latency_ns.size() == 2);
    }
}

// repeats が 0 の計測は、空の分布を出さずに拒否する
void test_zero_repeats_rejected() {
    const auto entries = pick_entries(corpus::generate_benchmark_corpus(), 6, 1);
    ab::RunOptions options = depth_options(1);
    options.repeats = 0;
    bool thrown = false;
    try {
        (void)ab::run_position(entries.front(), {"tt_on", true}, options);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

// 報告は形式名・版・未実装の機能・条件名・局面ごとの欄を含み、TT は未実装に入らない
void test_report_format() {
    const auto entries = pick_entries(corpus::generate_benchmark_corpus(), 6, 2);
    const ab::RunOptions options = depth_options(2);
    std::vector<ab::BenchmarkRun> runs;
    runs.push_back(ab::run_benchmark(entries, {"tt_off", false}, options));
    runs.push_back(ab::run_benchmark(entries, {"tt_on", true}, options));
    const std::string report = ab::serialize_report(runs, ab::unsupported_switches());
    KADOKA_REQUIRE(report.find("\"format\": \"kadoka.search_ablation_report\"") != std::string::npos);
    KADOKA_REQUIRE(report.find("\"version\": 1") != std::string::npos);
    KADOKA_REQUIRE(report.find("\"config\": \"tt_on\"") != std::string::npos);
    KADOKA_REQUIRE(report.find("\"config\": \"tt_off\"") != std::string::npos);
    KADOKA_REQUIRE(report.find("\"alpha_beta_vs_pvs\"") != std::string::npos);
    KADOKA_REQUIRE(report.find("\"transposition_table\"") == std::string::npos);
    KADOKA_REQUIRE(report.find("\"latency_p99_ns\"") != std::string::npos);
    KADOKA_REQUIRE(report.find("\"positions_by_board_size\": {\"6\": 2}") != std::string::npos);
    KADOKA_REQUIRE(report.find("\"id\": \"" + entries.front().id + "\"") != std::string::npos);
}

// 基準との比較: ノード数の倍率と、平均完了深さの低下の閾値を、設定どおりに判定する
void test_regression_threshold() {
    ab::ConfigSummary base;
    base.config = "tt_off";
    base.positions = 4;
    base.nodes_total = 100;
    base.mean_completed_depth = 3.0;

    ab::ConfigSummary cand = base;
    cand.config = "tt_on";
    cand.nodes_total = 104;
    ab::RegressionThreshold threshold;
    threshold.max_nodes_ratio = 1.05;
    KADOKA_REQUIRE(ab::check_regression(base, cand, threshold).empty());
    cand.nodes_total = 106;
    KADOKA_REQUIRE(!ab::check_regression(base, cand, threshold).empty());
    threshold.max_nodes_ratio = 1.10;
    KADOKA_REQUIRE(ab::check_regression(base, cand, threshold).empty());

    ab::ConfigSummary deep = base;
    deep.mode = ab::BenchmarkMode::FixedNode;
    deep.mean_completed_depth = 2.8;
    threshold.max_depth_drop = 0.25;
    KADOKA_REQUIRE(ab::check_regression(base, deep, threshold).empty());
    deep.mean_completed_depth = 2.5;
    KADOKA_REQUIRE(!ab::check_regression(base, deep, threshold).empty());

    ab::ConfigSummary other = base;
    other.positions = 5;
    KADOKA_REQUIRE(!ab::check_regression(base, other, threshold).empty());
}

}  // namespace

int main() {
    test_names();
    test_percentile();
    test_regression_threshold();
    test_zero_repeats_rejected();
    test_fixed_depth_is_deterministic();
    test_tt_ablation_keeps_values();
    test_fixed_node_budget();
    test_fixed_time_runs();
    test_report_format();
    return 0;
}
