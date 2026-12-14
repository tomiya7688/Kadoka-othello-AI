#include "kadoka_othello/model_pack_benchmark.hpp"

#include <cmath>
#include <cstdio>
#include <stdexcept>

#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello {

namespace {

// 失敗の理由を invalid_argument として投げる
[[noreturn]] void reject(const std::string& reason) {
    throw std::invalid_argument("benchmark artifact: " + reason);
}

// 数値を、読み直して同じ値になる書式（17 桁）で書く
std::string number_text(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

// 任意の数値を、値があるときだけ JSON に書く
std::string optional_number(const std::optional<double>& value) {
    return value ? number_text(*value) : std::string("null");
}

std::string optional_uint(const std::optional<std::uint64_t>& value) {
    return value ? std::to_string(*value) : std::string("null");
}

const JsonValue& field(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonValue::Kind::Object) reject("オブジェクトではありません");
    const JsonValue* value = object.find(key);
    if (value == nullptr) reject(std::string(key) + " がありません");
    return *value;
}

double read_number(const JsonValue& value, const std::string& where) {
    if (value.kind != JsonValue::Kind::Number || !(value.number >= 0.0) || !std::isfinite(value.number)) {
        reject(where + " は 0 以上の数値にしてください");
    }
    return value.number;
}

std::optional<double> read_optional_number(const JsonValue& object, std::string_view key) {
    const JsonValue* value = object.find(key);
    if (value == nullptr || value->kind == JsonValue::Kind::Null) return std::nullopt;
    return read_number(*value, std::string(key));
}

std::optional<std::uint64_t> read_optional_uint(const JsonValue& object, std::string_view key) {
    const auto number = read_optional_number(object, key);
    if (!number) return std::nullopt;
    if (std::floor(*number) != *number) reject(std::string(key) + " は整数にしてください");
    return static_cast<std::uint64_t>(*number);
}

std::string read_text(const JsonValue& object, std::string_view key) {
    const JsonValue& value = field(object, key);
    if (value.kind != JsonValue::Kind::String) reject(std::string(key) + " は文字列にしてください");
    return value.string;
}

CacheState read_cache_state(const JsonValue& object) {
    const std::string name = read_text(object, "cache_state");
    if (name == "cold") return CacheState::Cold;
    if (name == "warm") return CacheState::Warm;
    reject("cache_state は cold か warm にしてください");
}

std::string_view cache_state_name(CacheState state) noexcept {
    return state == CacheState::Warm ? "warm" : "cold";
}

}  // namespace

std::string serialize_benchmark_artifact(const BenchmarkArtifact& artifact) {
    const auto& hardware = artifact.hardware;
    std::string out = "{\n";
    out += "  \"schema_id\": " + json_quote(kBenchmarkSchemaId) + ",\n";
    out += "  \"schema_version\": " + std::to_string(kBenchmarkSchemaVersion) + ",\n";
    out += "  \"hardware\": {";
    out += "\"cpu_name\": " + json_quote(hardware.cpu_name);
    out += ", \"cpu_threads\": " + std::to_string(hardware.cpu_threads);
    out += ", \"ram_mb\": " + optional_uint(hardware.ram_mb);
    out += ", \"gpu_name\": " + json_quote(hardware.gpu_name);
    out += ", \"vram_mb\": " + optional_uint(hardware.vram_mb);
    out += ", \"os_name\": " + json_quote(hardware.os_name) + "},\n";

    out += "  \"records\": [";
    for (std::size_t i = 0; i < artifact.records.size(); ++i) {
        const auto& record = artifact.records[i];
        out += (i > 0 ? ",\n    " : "\n    ");
        out += "{\"model_id\": " + json_quote(record.model_id);
        out += ", \"model_version\": " + json_quote(record.model_version);
        out += ", \"cache_state\": " + json_quote(cache_state_name(record.cache_state));
        out += ", \"artifact_size_bytes\": " + std::to_string(record.artifact_size_bytes);
        out += ", \"load_ms\": " + number_text(record.load_ms);
        out += ", \"peak_ram_mb\": " + optional_uint(record.peak_ram_mb);
        out += ", \"peak_vram_mb\": " + optional_uint(record.peak_vram_mb);
        out += ", \"move_ms\": " + number_text(record.move_ms);
        out += ", \"nodes_per_sec\": " + optional_number(record.nodes_per_sec);
        out += ", \"playouts_per_sec\": " + optional_number(record.playouts_per_sec);
        out += ", \"rating\": " + optional_number(record.rating) + "}";
    }
    out += artifact.records.empty() ? "]\n}\n" : "\n  ]\n}\n";
    return out;
}

BenchmarkArtifact parse_benchmark_artifact(std::string_view json) {
    const JsonValue root = parse_json_strict(json);
    if (read_text(root, "schema_id") != kBenchmarkSchemaId) reject("schema_id が計測の成果物ではありません");
    if (read_number(field(root, "schema_version"), "schema_version") != kBenchmarkSchemaVersion) {
        reject("未対応の schema_version です");
    }

    BenchmarkArtifact artifact;
    const JsonValue& hardware = field(root, "hardware");
    artifact.hardware.cpu_name = read_text(hardware, "cpu_name");
    artifact.hardware.cpu_threads = static_cast<std::uint32_t>(read_number(field(hardware, "cpu_threads"), "cpu_threads"));
    artifact.hardware.ram_mb = read_optional_uint(hardware, "ram_mb");
    artifact.hardware.gpu_name = read_text(hardware, "gpu_name");
    artifact.hardware.vram_mb = read_optional_uint(hardware, "vram_mb");
    artifact.hardware.os_name = read_text(hardware, "os_name");

    const JsonValue& records = field(root, "records");
    if (records.kind != JsonValue::Kind::Array) reject("records は配列にしてください");
    for (const auto& item : records.array) {
        ModelBenchmarkRecord record;
        record.model_id = read_text(item, "model_id");
        record.model_version = read_text(item, "model_version");
        record.cache_state = read_cache_state(item);
        record.artifact_size_bytes = static_cast<std::uint64_t>(read_number(field(item, "artifact_size_bytes"), "artifact_size_bytes"));
        record.load_ms = read_number(field(item, "load_ms"), "load_ms");
        record.peak_ram_mb = read_optional_uint(item, "peak_ram_mb");
        record.peak_vram_mb = read_optional_uint(item, "peak_vram_mb");
        record.move_ms = read_number(field(item, "move_ms"), "move_ms");
        record.nodes_per_sec = read_optional_number(item, "nodes_per_sec");
        record.playouts_per_sec = read_optional_number(item, "playouts_per_sec");
        record.rating = read_optional_number(item, "rating");
        artifact.records.push_back(std::move(record));
    }
    return artifact;
}

bool is_same_benchmark_hardware(const BenchmarkHardware& a, const BenchmarkHardware& b) {
    // 不明（空・nullopt）の項目は一致しないものとして扱う
    if (a.cpu_name.empty() || a.cpu_name != b.cpu_name) return false;
    if (a.cpu_threads != b.cpu_threads) return false;
    if (!a.ram_mb || !b.ram_mb || *a.ram_mb != *b.ram_mb) return false;
    if (a.gpu_name != b.gpu_name) return false;
    if (a.vram_mb != b.vram_mb) return false;
    return true;
}

std::vector<RegressionFinding> compare_benchmarks(
    const BenchmarkArtifact& baseline,
    const BenchmarkArtifact& current,
    double tolerance) {
    std::vector<RegressionFinding> findings;

    // 比の判定。higher_is_worse が真なら、増えた時に悪化とみなす
    const auto check = [&](const ModelBenchmarkRecord& before, const std::string& metric,
                           double old_value, double new_value, bool higher_is_worse) {
        if (old_value <= 0.0) return;  // 前回が 0 の比は意味が無いので比べない
        const double ratio = new_value / old_value;
        const bool worse = higher_is_worse ? ratio > 1.0 + tolerance : ratio < 1.0 - tolerance;
        if (worse) {
            findings.push_back(RegressionFinding{before.model_id, before.cache_state, metric, old_value, new_value, ratio});
        }
    };

    for (const auto& before : baseline.records) {
        for (const auto& after : current.records) {
            if (after.model_id != before.model_id || after.cache_state != before.cache_state) continue;
            check(before, "load_ms", before.load_ms, after.load_ms, true);
            check(before, "move_ms", before.move_ms, after.move_ms, true);
            if (before.peak_ram_mb && after.peak_ram_mb) {
                check(before, "peak_ram_mb", static_cast<double>(*before.peak_ram_mb),
                      static_cast<double>(*after.peak_ram_mb), true);
            }
            if (before.nodes_per_sec && after.nodes_per_sec) {
                check(before, "nodes_per_sec", *before.nodes_per_sec, *after.nodes_per_sec, false);
            }
            break;  // 同じ id と状態の記録は 1 件だけ比べる
        }
    }
    return findings;
}

}  // namespace kadoka::othello
