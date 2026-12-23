#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "kadoka_othello/benchmark_corpus.hpp"

// hot path の計測（Issue #175・#176）。固定 benchmark corpus の局面に対し、mobility と frontier の
// 評価 1 回あたりの時間を測り、件数と値を含む JSON にする。時間は実行環境に依存する参考値であり、
// 期待値にはしない。テストは時間の大小を検査せず、件数・有限性・形式だけを検査する。
namespace kadoka::othello::benchmark {

/*
{
  "責務": { "kHotPathFormat・kHotPathVersion": "hot path 計測 JSON の形式名と版。形式を変えたら版を上げる" }
}
*/
inline constexpr const char* kHotPathFormat = "kadoka.hot_path_benchmark";
inline constexpr int kHotPathVersion = 1;

/*
{
  "責務": { "HotPathPosition": "1 局面ぶんの計測結果。値（raw・normalized）と、1 回あたりの時間の中央値を保持する" },
  "フィールド": {
    "id": "corpus 上の局面 id",
    "board_size": "盤の一辺（6・8・10）",
    "side": "手番（black・white）",
    "mobility_diff": "position_mobility の mobility_diff（raw）",
    "mobility_diff_normalized": "position_mobility の mobility_diff_normalized",
    "frontier": "frontier feature の raw 値（手番側から見た値）",
    "frontier_normalized": "frontier feature の normalized 値（[-1, 1]）",
    "mobility_us_median": "position_mobility 1 回の時間の中央値（マイクロ秒。環境依存）",
    "frontier_us_median": "frontier feature の evaluate 1 回の時間の中央値（マイクロ秒。環境依存）"
  }
}
*/
struct HotPathPosition {
    std::string id;
    std::size_t board_size{};
    std::string side;
    long long mobility_diff{};
    double mobility_diff_normalized{};
    double frontier{};
    double frontier_normalized{};
    double mobility_us_median{};
    double frontier_us_median{};
};

/*
{
  "責務": { "HotPathSummary": "盤サイズと評価対象ごとの時間の要約（p50・p95）を保持する" },
  "フィールド": {
    "board_size": "盤の一辺",
    "metric": "評価対象の名前（position_mobility・frontier）",
    "samples": "計測した 1 回ごとの時間の個数（局面数 × repeat）",
    "p50_us": "時間の 50 パーセンタイル（マイクロ秒。環境依存）",
    "p95_us": "時間の 95 パーセンタイル（マイクロ秒。環境依存）"
  }
}
*/
struct HotPathSummary {
    std::size_t board_size{};
    std::string metric;
    std::size_t samples{};
    double p50_us{};
    double p95_us{};
};

/*
{
  "責務": { "HotPathReport": "計測全体の結果。局面ごとの結果と、盤サイズ・評価対象ごとの要約を保持する" },
  "フィールド": {
    "repeat": "1 局面あたりの計測回数",
    "positions": "局面ごとの結果（corpus の局面数と同じ件数）",
    "summary": "盤サイズと評価対象ごとの要約"
  }
}
*/
struct HotPathReport {
    std::size_t repeat{};
    std::vector<HotPathPosition> positions;
    std::vector<HotPathSummary> summary;
};

/*
{
  "責務": { "measure_hot_path": "corpus の各局面で mobility と frontier の評価時間と値を測り、報告にまとめる" },
  "処理": [
    "局面ごとに 1 回ウォームアップしてから repeat 回、position_mobility と frontier feature を評価し、1 回ごとの時間を記録する",
    "値は最後の評価の結果を使う（時間の計測と値の出力を同じ呼び出しで行う）",
    "局面ごとの時間の中央値と、盤サイズ・評価対象ごとの p50・p95 を求める"
  ],
  "引数": {
    "entries": "parse_benchmark_corpus で読んだ corpus の局面",
    "repeat": "1 局面あたりの計測回数（1 以上）"
  },
  "戻り値": "HotPathReport。entries と同じ件数の positions を持つ",
  "副作用": "なし（盤は変更しない。時間は実行環境に依存する）",
  "エラー": { "std::invalid_argument": "repeat が 0 の時、または値が有限でない時" }
}
*/
[[nodiscard]] HotPathReport measure_hot_path(const std::vector<BenchmarkEntry>& entries, std::size_t repeat);

/*
{
  "責務": { "serialize_hot_path_report": "計測報告を JSON の文字列にする（キーの並びは固定）" },
  "処理": "形式名・版・注記・局面の配列・要約の配列を、固定の順序で書く。数値は有限であることを確かめてから書く",
  "引数": { "report": "計測報告" },
  "戻り値": "JSON の文字列",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "数値が有限でない時（NaN・Inf は JSON に書かない）" }
}
*/
[[nodiscard]] std::string serialize_hot_path_report(const HotPathReport& report);

}  // namespace kadoka::othello::benchmark
