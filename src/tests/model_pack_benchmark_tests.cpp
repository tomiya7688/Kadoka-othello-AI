#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/model_pack_benchmark.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 機械情報と、cold・warm の計測を 1 件ずつ持つ成果物を作る
BenchmarkArtifact sample_artifact() {
    BenchmarkArtifact artifact;
    artifact.hardware.cpu_name = "test-cpu";
    artifact.hardware.cpu_threads = 8;
    artifact.hardware.ram_mb = 16384;
    artifact.hardware.gpu_name = "";
    artifact.hardware.vram_mb = std::nullopt;
    artifact.hardware.os_name = "linux";

    ModelBenchmarkRecord cold;
    cold.model_id = "adv.alpha";
    cold.model_version = "1.0.0";
    cold.cache_state = CacheState::Cold;
    cold.artifact_size_bytes = 4096;
    cold.load_ms = 120.5;
    cold.peak_ram_mb = 1024;
    cold.move_ms = 300.25;
    cold.nodes_per_sec = 50000.0;
    artifact.records.push_back(cold);

    ModelBenchmarkRecord warm = cold;
    warm.cache_state = CacheState::Warm;
    warm.load_ms = 0.0;
    warm.move_ms = 80.0;
    warm.nodes_per_sec = 200000.0;
    warm.rating = 1234.5;
    artifact.records.push_back(warm);
    return artifact;
}

// 機械可読の JSON として書け、読み直すと同じ内容になり、未計測は null と書く（#340）
void test_machine_readable_round_trip() {
    const auto artifact = sample_artifact();
    const auto text = serialize_benchmark_artifact(artifact);

    // 外部のツールが読めるよう、厳密な JSON として読めることを確かめる
    const JsonValue root = parse_json_strict(text);
    KADOKA_REQUIRE(root.find("schema_id") != nullptr);
    KADOKA_REQUIRE(text.find("\"vram_mb\": null") != std::string::npos);
    KADOKA_REQUIRE(text.find("\"playouts_per_sec\": null") != std::string::npos);

    const auto again = parse_benchmark_artifact(text);
    KADOKA_REQUIRE(serialize_benchmark_artifact(again) == text);
    KADOKA_REQUIRE(again.hardware.cpu_threads == 8);
    KADOKA_REQUIRE(!again.hardware.vram_mb.has_value());
    KADOKA_REQUIRE(again.records.size() == 2);
    KADOKA_REQUIRE(again.records[1].cache_state == CacheState::Warm);
    KADOKA_REQUIRE(again.records[1].rating.has_value() && *again.records[1].rating == 1234.5);
    KADOKA_REQUIRE(!again.records[0].rating.has_value());
}

// 不正な識別名・状態・負の値は拒否する（#340）
void test_invalid_artifacts_are_rejected() {
    const auto text = serialize_benchmark_artifact(sample_artifact());
    const auto expect_rejected = [](const std::string& json) {
        bool rejected = false;
        try {
            (void)parse_benchmark_artifact(json);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        KADOKA_REQUIRE(rejected);
    };
    auto replaced = [&](const std::string& from, const std::string& to) {
        std::string copy = text;
        const auto pos = copy.find(from);
        KADOKA_REQUIRE(pos != std::string::npos);
        copy.replace(pos, from.size(), to);
        return copy;
    };
    expect_rejected(replaced("kadoka.model_pack_benchmark", "other"));
    expect_rejected(replaced("\"schema_version\": 1", "\"schema_version\": 9"));
    expect_rejected(replaced("\"cache_state\": \"warm\"", "\"cache_state\": \"hot\""));
    expect_rejected(replaced("\"load_ms\": 120.5", "\"load_ms\": -1"));
}

// 機械構成が同じかは、不明な項目を含めて安全側に判定する（#340）
void test_hardware_identity() {
    const auto a = sample_artifact().hardware;
    auto b = a;
    KADOKA_REQUIRE(is_same_benchmark_hardware(a, b));
    b.cpu_threads = 16;
    KADOKA_REQUIRE(!is_same_benchmark_hardware(a, b));

    // 機械名が空なら、同じとはみなさない
    auto unnamed = a;
    unnamed.cpu_name = "";
    KADOKA_REQUIRE(!is_same_benchmark_hardware(unnamed, unnamed));
    // メモリが不明なら、同じとはみなさない
    auto unknown_ram = a;
    unknown_ram.ram_mb = std::nullopt;
    KADOKA_REQUIRE(!is_same_benchmark_hardware(unknown_ram, unknown_ram));
}

// 前回と比べて許容を超えた悪化だけを返す。cold と warm は混ぜない（#340）
void test_regression_comparison() {
    const auto baseline = sample_artifact();

    auto current = baseline;
    // cold の読み込みが 30% 遅い（許容 20% を超える）
    current.records[0].load_ms = baseline.records[0].load_ms * 1.3;
    // warm の推論速度が 10% 落ちた（許容内）
    current.records[1].nodes_per_sec = *baseline.records[1].nodes_per_sec * 0.9;

    const auto findings = compare_benchmarks(baseline, current, 0.2);
    KADOKA_REQUIRE(findings.size() == 1);
    KADOKA_REQUIRE(findings[0].metric == "load_ms");
    KADOKA_REQUIRE(findings[0].cache_state == CacheState::Cold);
    KADOKA_REQUIRE(findings[0].ratio > 1.2);

    // 推論速度が 25% 落ちれば、ノード数の悪化として返る
    current = baseline;
    current.records[1].nodes_per_sec = *baseline.records[1].nodes_per_sec * 0.75;
    const auto slower = compare_benchmarks(baseline, current, 0.2);
    KADOKA_REQUIRE(slower.size() == 1);
    KADOKA_REQUIRE(slower[0].metric == "nodes_per_sec");
    KADOKA_REQUIRE(slower[0].cache_state == CacheState::Warm);

    // 対応する記録が無ければ比べない
    BenchmarkArtifact empty_current;
    empty_current.hardware = baseline.hardware;
    KADOKA_REQUIRE(compare_benchmarks(baseline, empty_current, 0.2).empty());
    KADOKA_REQUIRE(compare_benchmarks(baseline, baseline, 0.2).empty());
}

}  // namespace

int main() {
    try {
        test_machine_readable_round_trip();
        test_invalid_artifacts_are_rejected();
        test_hardware_identity();
        test_regression_comparison();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "model pack benchmark tests: OK\n";
    return 0;
}
