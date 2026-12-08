#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::othello {

/*
{
  "責務": { "EngineBenchmarkSample": "engine 1 件の読み込みと評価の計測値を保持する（#204）" },
  "フィールド": {
    "engine_key": "計測した engine の key（manifest の id と version から作る）",
    "failed": "読み込みに失敗したか。失敗した時は評価を行わず、時間は 0",
    "load_ms": "読み込みにかかった時間（ミリ秒）。読み込み済みの key なら再利用の時間",
    "evaluations": "評価を行った回数",
    "evaluate_ms_total": "評価に使った時間の合計（ミリ秒）",
    "evaluate_ms_max": "1 回の評価の最大時間（ミリ秒）"
  },
  "補足": ["時間は steady_clock で測る。CI の計測値は揺れるため、合否の閾値には使わない"]
}
*/
struct EngineBenchmarkSample {
    std::string engine_key;
    bool failed{false};
    double load_ms{0.0};
    std::size_t evaluations{0};
    double evaluate_ms_total{0.0};
    double evaluate_ms_max{0.0};
};

/*
{
  "責務": { "EngineBenchmarkReport": "engine ごとの計測の一覧を保持する（#204）" },
  "フィールド": {
    "samples": "key の順に並んだ計測。同じ key を2回並べれば2件になる"
  }
}
*/
struct EngineBenchmarkReport {
    std::vector<EngineBenchmarkSample> samples;
};

}  // namespace kadoka::othello
