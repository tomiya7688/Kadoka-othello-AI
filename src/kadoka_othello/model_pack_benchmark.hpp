#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::othello {

// benchmark artifact の schema の識別名と版（#340）
inline constexpr std::string_view kBenchmarkSchemaId = "kadoka.model_pack_benchmark";
inline constexpr std::uint32_t kBenchmarkSchemaVersion = 1;

// 計測の状態。cold は読み込み直後の 1 回目、warm は読み込み済みで繰り返した時（#340）
enum class CacheState : std::uint8_t {
    Cold,
    Warm,
};

/*
{
  "責務": { "BenchmarkHardware": "計測した機械の情報。数値を比べられるかの判断に使う（#340）" },
  "フィールド": {
    "cpu_name": "CPU の名前（不明なら空）",
    "cpu_threads": "CPU のスレッド数",
    "ram_mb": "メモリ量（MB）。不明なら nullopt",
    "gpu_name": "GPU の名前（無ければ空）",
    "vram_mb": "VRAM 量（MB）。無い・不明なら nullopt",
    "os_name": "OS の名前（不明なら空）"
  }
}
*/
struct BenchmarkHardware {
    std::string cpu_name;
    std::uint32_t cpu_threads{1};
    std::optional<std::uint64_t> ram_mb;
    std::string gpu_name;
    std::optional<std::uint64_t> vram_mb;
    std::string os_name;
};

/*
{
  "責務": { "ModelBenchmarkRecord": "1 つのモデルの 1 回の計測結果。未計測の項目は nullopt で残す（#340）" },
  "フィールド": {
    "model_id": "モデルの id",
    "model_version": "モデルの版",
    "cache_state": "cold または warm",
    "artifact_size_bytes": "成果物のバイト数",
    "load_ms": "読み込み時間（ミリ秒）",
    "peak_ram_mb": "読み込みと推論のピーク時のメモリ（MB）",
    "peak_vram_mb": "ピーク時の VRAM（MB）",
    "move_ms": "1 手あたりの時間（ミリ秒）",
    "nodes_per_sec": "1 秒あたりの探索ノード数",
    "playouts_per_sec": "1 秒あたりのプレイアウト数",
    "rating": "対局から得た rating（リンク用。未計測は nullopt）"
  }
}
*/
struct ModelBenchmarkRecord {
    std::string model_id;
    std::string model_version;
    CacheState cache_state{CacheState::Cold};
    std::uint64_t artifact_size_bytes{0};
    double load_ms{0.0};
    std::optional<std::uint64_t> peak_ram_mb;
    std::optional<std::uint64_t> peak_vram_mb;
    double move_ms{0.0};
    std::optional<double> nodes_per_sec;
    std::optional<double> playouts_per_sec;
    std::optional<double> rating;
};

/*
{
  "責務": { "BenchmarkArtifact": "計測結果の成果物（機械が読む JSON）。機械情報と計測の一覧を持つ（#340）" },
  "フィールド": {
    "hardware": "計測した機械の情報",
    "records": "計測の一覧"
  },
  "補足": ["schema_id と schema_version は書き出し時に固定の値を使う"]
}
*/
struct BenchmarkArtifact {
    BenchmarkHardware hardware;
    std::vector<ModelBenchmarkRecord> records;
};

/*
{
  "責務": { "serialize_benchmark_artifact": "計測の成果物を、機械が読める JSON の文字列にする（#340）" },
  "処理": [
    "schema_id・schema_version・機械情報・計測の一覧を、固定の順序で書く",
    "値が無い項目は null と書く（未計測を 0 と混同させない）"
  ],
  "引数": { "artifact": "書き出す計測の成果物" },
  "戻り値": { "string": "JSON の文字列" }
}
*/
[[nodiscard]] std::string serialize_benchmark_artifact(const BenchmarkArtifact& artifact);

/*
{
  "責務": { "parse_benchmark_artifact": "計測の成果物の JSON を厳密に読む（#340）" },
  "処理": [
    "parse_json_strict で読み、schema_id と schema_version を確かめる",
    "cache_state は cold か warm だけを受け付ける",
    "数値は 0 以上であることを確かめる"
  ],
  "引数": { "json": "計測の成果物の JSON 文字列" },
  "戻り値": { "BenchmarkArtifact": "読んだ計測の成果物" },
  "エラー": { "invalid_argument": "JSON・識別名・版・値のどれかが不正な時" }
}
*/
[[nodiscard]] BenchmarkArtifact parse_benchmark_artifact(std::string_view json);

/*
{
  "責務": { "RegressionFinding": "前回の計測と比べて悪化した項目 1 件（#340）" },
  "フィールド": {
    "model_id": "モデルの id",
    "cache_state": "比べた計測の状態",
    "metric": "悪化した項目の名前（load_ms・move_ms・peak_ram_mb・nodes_per_sec など）",
    "baseline": "前回の値",
    "current": "今回の値",
    "ratio": "今回の値を前回の値で割った比"
  }
}
*/
struct RegressionFinding {
    std::string model_id;
    CacheState cache_state{CacheState::Cold};
    std::string metric;
    double baseline{0.0};
    double current{0.0};
    double ratio{0.0};
};

/*
{
  "責務": { "is_same_benchmark_hardware": "2 つの計測の機械が、数値を比べられる同じ構成かを判定する（#340）" },
  "処理": [
    "CPU の名前・スレッド数・メモリ量・GPU の名前・VRAM 量が一致すれば同じとみなす",
    "不明（空や nullopt）の項目は、一致しないものとして扱う（安全側）"
  ],
  "引数": { "a": "1 つ目の機械", "b": "2 つ目の機械" },
  "戻り値": { "bool": "同じ構成とみなせれば true" }
}
*/
[[nodiscard]] bool is_same_benchmark_hardware(const BenchmarkHardware& a, const BenchmarkHardware& b);

/*
{
  "責務": { "compare_benchmarks": "前回と今回の計測を、同じ id と計測の状態ごとに比べ、許容を超えた悪化を返す（#340）" },
  "処理": [
    "model_id と cache_state が一致する記録の組だけを比べる（対応の無い記録は比べない）",
    "時間とメモリは大きいほど悪い。ノード数は小さいほど悪い",
    "悪化の比が 1 + tolerance を超えた（ノード数は 1 - tolerance を下回った）時だけ返す"
  ],
  "引数": {
    "baseline": "前回の計測",
    "current": "今回の計測",
    "tolerance": "許容する比（例: 0.2 は 20% まで）"
  },
  "戻り値": { "vector<RegressionFinding>": "悪化した項目の一覧（無ければ空）" },
  "補足": ["機械構成が違う計測の比較は、呼び出し側で is_same_benchmark_hardware を確かめてから行う"]
}
*/
[[nodiscard]] std::vector<RegressionFinding> compare_benchmarks(
    const BenchmarkArtifact& baseline,
    const BenchmarkArtifact& current,
    double tolerance);

}  // namespace kadoka::othello
