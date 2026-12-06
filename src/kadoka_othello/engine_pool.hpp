#pragma once

#include <chrono>
#include <cstddef>
#include <exception>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/relabel.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "EnginePoolStats": "engine pool の読み込み・再利用・失敗の回数を保持する（#204）" },
  "フィールド": {
    "loads": "package を実際に読み込んだ回数（key ごとに1回だけ増える）",
    "reuses": "読み込み済みの package を再利用した回数",
    "failures": "読み込みに失敗した key の数。失敗した key は再試行しない"
  }
}
*/
struct EnginePoolStats {
    std::size_t loads{};
    std::size_t reuses{};
    std::size_t failures{};
};

/*
{
  "責務": { "validate_relabel_engine_spec": "engine の metadata が有限で妥当かを検査する（#204）" },
  "処理": [
    "manifest_path が空でないことを確かめる",
    "rating が有限であることを確かめる",
    "rating_deviation が有限で正であることを確かめる（Glicko-2 の RD として扱えない値を拒否する）"
  ],
  "引数": { "spec": "検査する engine の指定" },
  "エラー": { "invalid_argument": "上記のいずれかを満たさない" },
  "副作用": "なし"
}
*/
void validate_relabel_engine_spec(const RelabelEngineSpec& spec);

/*
{
  "責務": { "EngineAdapterPool": "engine の package を key ごとに1回だけ読み込み、再利用する（#204）" },
  "処理": [
    "初回の acquire で loader を呼び、読み込んだ package を保持する",
    "同じ key の以後の acquire は保持している package を返す（局面ごとの再読込をしない）",
    "読み込みに失敗した key は失敗として記録し、以後は再試行せず失敗を返す。他の key には影響しない（失敗の隔離）"
  ],
  "型引数": { "Package": "読み込んだ package の型。移動できること" },
  "フィールド": {
    "loader_": "key から package を読み込む関数",
    "packages_": "読み込み済みの package。node を使うため返した参照は pool が生きている間有効",
    "failures_": "読み込みに失敗した key と理由",
    "stats_": "読み込み・再利用・失敗の回数"
  },
  "副作用": "loader を呼ぶ。読み込み済み・失敗の状態を変える",
  "補足": ["pool は relabel の1 run に1つ作り、局面ごとに作り直さない"]
}
*/
template <class Package>
class EngineAdapterPool {
public:
    using Loader = std::function<Package(const std::string& key)>;

    explicit EngineAdapterPool(Loader loader) : loader_(std::move(loader)) {}

    /*
    {
      "責務": { "try_acquire": "key の package を返す。読み込めない時は失敗を理由と共に返し、例外を投げない" },
      "処理": [
        "読み込み済みなら再利用として返す",
        "失敗済みの key なら、再試行せず記録した理由を返す",
        "未読込なら loader で読み込み、成功すれば保持して返す。失敗なら理由を記録する"
      ],
      "引数": {
        "key": "engine の識別子（manifest の id と version から作る）",
        "error": "失敗した時の理由の受け取り先"
      },
      "戻り値": { "Package*": "利用できる package。失敗時は nullptr" },
      "副作用": "未読込の key では loader を呼び、統計と状態を更新する"
    }
    */
    [[nodiscard]] Package* try_acquire(const std::string& key, std::string& error) {
        const auto loaded = packages_.find(key);
        if (loaded != packages_.end()) {
            ++stats_.reuses;
            return &loaded->second;
        }
        const auto failed = failures_.find(key);
        if (failed != failures_.end()) {
            error = failed->second;
            return nullptr;
        }
        try {
            auto inserted = packages_.emplace(key, loader_(key));
            ++stats_.loads;
            return &inserted.first->second;
        } catch (const std::exception& exception) {
            error = exception.what();
            failures_.emplace(key, error);
            ++stats_.failures;
            return nullptr;
        }
    }

    /*
    {
      "責務": { "stats": "読み込み・再利用・失敗の回数を返す" },
      "戻り値": { "EnginePoolStats": "現在の統計" }
    }
    */
    [[nodiscard]] EnginePoolStats stats() const noexcept { return stats_; }

private:
    Loader loader_;
    std::map<std::string, Package> packages_;
    std::map<std::string, std::string> failures_;
    EnginePoolStats stats_{};
};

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

/*
{
  "責務": { "benchmark_engine_pool": "engine の読み込みと評価の時間を計測する枠を回す（#204）" },
  "処理": [
    "key ごとに pool から package を取り、読み込みの時間を測る（読み込み済みなら再利用の時間）",
    "読み込みに失敗した key は失敗として記録し、評価を行わない（他の key は続ける）",
    "成功した key では評価を repetitions 回行い、1 回ごとの時間を測る"
  ],
  "型引数": { "Package": "pool が保持する package の型" },
  "引数": {
    "pool": "計測に使う pool（読み込みの回数も pool の統計に残る）",
    "keys": "計測する engine の key の並び",
    "repetitions": "1 engine あたりの評価の回数",
    "evaluate": "package に対して1回の評価を行う関数（差し込み口）"
  },
  "戻り値": { "EngineBenchmarkReport": "key の順の計測結果" },
  "副作用": "pool の読み込み・統計を更新する。evaluate の副作用は evaluate に従う"
}
*/
template <class Package>
EngineBenchmarkReport benchmark_engine_pool(
    EngineAdapterPool<Package>& pool,
    const std::vector<std::string>& keys,
    std::size_t repetitions,
    const std::function<void(Package&)>& evaluate) {
    using Clock = std::chrono::steady_clock;
    EngineBenchmarkReport report;
    for (const std::string& key : keys) {
        EngineBenchmarkSample sample;
        sample.engine_key = key;
        std::string error;
        const auto load_start = Clock::now();
        Package* package = pool.try_acquire(key, error);
        sample.load_ms = std::chrono::duration<double, std::milli>(Clock::now() - load_start).count();
        if (package == nullptr) {
            sample.failed = true;
            sample.load_ms = 0.0;
            report.samples.push_back(sample);
            continue;
        }
        for (std::size_t i = 0; i < repetitions; ++i) {
            const auto eval_start = Clock::now();
            evaluate(*package);
            const double ms = std::chrono::duration<double, std::milli>(Clock::now() - eval_start).count();
            sample.evaluations += 1;
            sample.evaluate_ms_total += ms;
            if (ms > sample.evaluate_ms_max) {
                sample.evaluate_ms_max = ms;
            }
        }
        report.samples.push_back(sample);
    }
    return report;
}

/*
{
  "責務": { "batch_evaluate": "1 つの engine で局面の列をまとめて評価する差し込み口を呼ぶ（#204）" },
  "処理": [
    "pool から key の package を取る。読み込めなければ失敗を error に残し、空を返す（hook は呼ばない）",
    "差し込まれた hook に局面の列を一度に渡し、局面と同じ順の評価を受け取る",
    "評価の数が局面の数と違えば、順序を合わせられないため拒否する"
  ],
  "型引数": {
    "Result": "局面1つぶんの評価の型",
    "Package": "pool が保持する package の型（推定される）",
    "Input": "局面の型（推定される）"
  },
  "引数": {
    "pool": "package を取り出す pool",
    "key": "評価する engine の key",
    "inputs": "評価する局面の列",
    "hook": "package と局面の列から評価の列を作る差し込み口。外部 engine はここから繋ぐ",
    "error": "読み込みに失敗した時の理由の受け取り先"
  },
  "戻り値": { "vector<Result>": "局面と同じ順の評価。失敗時は空" },
  "エラー": { "logic_error": "hook が返した評価の数が局面の数と違う時" },
  "副作用": "pool の読み込み・統計を更新する"
}
*/
template <class Result, class Package, class Input>
std::vector<Result> batch_evaluate(
    EngineAdapterPool<Package>& pool,
    const std::string& key,
    const std::vector<Input>& inputs,
    const std::function<std::vector<Result>(Package&, const std::vector<Input>&)>& hook,
    std::string& error) {
    if (!hook) {
        throw std::invalid_argument("batch_evaluate requires a hook");
    }
    Package* package = pool.try_acquire(key, error);
    if (package == nullptr) {
        return {};
    }
    std::vector<Result> results = hook(*package, inputs);
    if (results.size() != inputs.size()) {
        throw std::logic_error("batch_evaluate hook returned a different number of results");
    }
    return results;
}

}  // namespace kadoka::othello
