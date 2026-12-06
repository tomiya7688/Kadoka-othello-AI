#include <cmath>
#include <functional>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/engine_pool.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 読み込み回数を数える単純な package。実体の代わりに key を持つ
struct FakePackage {
    std::string key;
};

// 指定の key の読み込みを数え、"broken" の key だけ失敗させる pool を作る
EngineAdapterPool<FakePackage> make_pool(std::vector<std::string>& calls) {
    return EngineAdapterPool<FakePackage>(
        [&calls](const std::string& key) {
            calls.push_back(key);
            if (key == "broken") {
                throw std::runtime_error("manifest checksum mismatch");
            }
            return FakePackage{key};
        });
}

// 同じ key の再取得は package を読み直さず、再利用として数える
void test_same_key_loads_once_and_is_reused() {
    std::vector<std::string> calls;
    auto pool = make_pool(calls);
    std::string error;
    for (int i = 0; i < 5; ++i) {
        FakePackage* package = pool.try_acquire("engine_a@1", error);
        KADOKA_REQUIRE(package != nullptr);
        KADOKA_REQUIRE(package->key == "engine_a@1");
    }
    KADOKA_REQUIRE(calls.size() == 1);
    const EnginePoolStats stats = pool.stats();
    KADOKA_REQUIRE(stats.loads == 1);
    KADOKA_REQUIRE(stats.reuses == 4);
    KADOKA_REQUIRE(stats.failures == 0);
}

// 複数の engine は key ごとに1回ずつ読み、互いに混ざらない
void test_multiple_engines_are_loaded_separately() {
    std::vector<std::string> calls;
    auto pool = make_pool(calls);
    std::string error;
    KADOKA_REQUIRE(pool.try_acquire("engine_a@1", error)->key == "engine_a@1");
    KADOKA_REQUIRE(pool.try_acquire("engine_b@2", error)->key == "engine_b@2");
    KADOKA_REQUIRE(pool.try_acquire("engine_a@1", error)->key == "engine_a@1");
    KADOKA_REQUIRE(calls.size() == 2);
    KADOKA_REQUIRE(pool.stats().loads == 2);
    KADOKA_REQUIRE(pool.stats().reuses == 1);
}

// 読み込みに失敗した engine は理由を返し、他の engine は使える（失敗の隔離）
void test_failed_engine_is_isolated_and_not_retried() {
    std::vector<std::string> calls;
    auto pool = make_pool(calls);
    std::string error;
    KADOKA_REQUIRE(pool.try_acquire("broken", error) == nullptr);
    KADOKA_REQUIRE(error == "manifest checksum mismatch");
    KADOKA_REQUIRE(pool.try_acquire("engine_a@1", error) != nullptr);

    // 失敗した key は再試行せず、同じ理由を返す
    std::string second_error;
    KADOKA_REQUIRE(pool.try_acquire("broken", second_error) == nullptr);
    KADOKA_REQUIRE(second_error == error);
    KADOKA_REQUIRE(calls.size() == 2);
    KADOKA_REQUIRE(pool.stats().failures == 1);
    KADOKA_REQUIRE(pool.stats().loads == 1);
}

// 有限でない・非正の RD や rating、空の manifest_path は拒否する
void test_engine_metadata_must_be_finite() {
    RelabelEngineSpec valid;
    valid.manifest_path = "manifest.json";
    validate_relabel_engine_spec(valid);

    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    auto rejected = [](RelabelEngineSpec spec) {
        try {
            validate_relabel_engine_spec(spec);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };

    RelabelEngineSpec bad = valid;
    bad.manifest_path.clear();
    KADOKA_REQUIRE(rejected(bad));
    bad = valid;
    bad.rating = nan;
    KADOKA_REQUIRE(rejected(bad));
    bad = valid;
    bad.rating_deviation = 0.0;
    KADOKA_REQUIRE(rejected(bad));
    bad = valid;
    bad.rating_deviation = -1.0;
    KADOKA_REQUIRE(rejected(bad));
    bad = valid;
    bad.rating_deviation = inf;
    KADOKA_REQUIRE(rejected(bad));
}

}  // namespace

// 計測の枠は key の順に計測し、失敗した key は評価せず失敗として残す（#204）
void test_benchmark_records_load_and_evaluation_per_engine() {
    std::vector<std::string> calls;
    auto pool = make_pool(calls);
    int evaluations = 0;
    const auto report = benchmark_engine_pool<FakePackage>(
        pool,
        {"engine_a@1", "broken", "engine_b@2"},
        3,
        [&evaluations](FakePackage& package) {
            KADOKA_REQUIRE(!package.key.empty());
            ++evaluations;
        });
    KADOKA_REQUIRE(report.samples.size() == 3);
    KADOKA_REQUIRE(!report.samples[0].failed);
    KADOKA_REQUIRE(report.samples[0].evaluations == 3);
    KADOKA_REQUIRE(report.samples[0].evaluate_ms_total >= report.samples[0].evaluate_ms_max);
    KADOKA_REQUIRE(report.samples[1].failed);
    KADOKA_REQUIRE(report.samples[1].evaluations == 0);
    KADOKA_REQUIRE(report.samples[1].load_ms == 0.0);
    KADOKA_REQUIRE(!report.samples[2].failed);
    // 評価は成功した2つの engine で、それぞれ3回ずつ
    KADOKA_REQUIRE(evaluations == 6);
    KADOKA_REQUIRE(pool.stats().loads == 2);
    KADOKA_REQUIRE(pool.stats().failures == 1);
}

// 同じ key を並べて計測しても、package は1回だけ読み込み、2回目以降は再利用になる
void test_benchmark_reuses_loaded_engines() {
    std::vector<std::string> calls;
    auto pool = make_pool(calls);
    const auto report = benchmark_engine_pool<FakePackage>(
        pool, {"engine_a@1", "engine_a@1"}, 2, [](FakePackage&) {});
    KADOKA_REQUIRE(report.samples.size() == 2);
    KADOKA_REQUIRE(calls.size() == 1);
    KADOKA_REQUIRE(pool.stats().loads == 1);
    KADOKA_REQUIRE(pool.stats().reuses == 1);
    KADOKA_REQUIRE(report.samples[1].evaluations == 2);
}

// 一括評価の差し込み口は局面と同じ順の評価を返し、評価の数が違えば拒否する（#204）
void test_batch_evaluate_hook_keeps_order_and_checks_count() {
    std::vector<std::string> calls;
    auto pool = make_pool(calls);
    std::string error;
    const std::vector<int> inputs = {1, 2, 3};
    const std::function<std::vector<int>(FakePackage&, const std::vector<int>&)> doubled =
        [](FakePackage&, const std::vector<int>& positions) {
            std::vector<int> out;
            for (const int position : positions) {
                out.push_back(position * 2);
            }
            return out;
        };
    const std::vector<int> results = batch_evaluate<int>(pool, "engine_a@1", inputs, doubled, error);
    KADOKA_REQUIRE(results == (std::vector<int>{2, 4, 6}));
    KADOKA_REQUIRE(error.empty());

    // 評価の数が局面の数と違えば、順序を合わせられないため拒否する
    const std::function<std::vector<int>(FakePackage&, const std::vector<int>&)> short_hook =
        [](FakePackage&, const std::vector<int>&) { return std::vector<int>{1}; };
    bool rejected = false;
    try {
        (void)batch_evaluate<int>(pool, "engine_a@1", inputs, short_hook, error);
    } catch (const std::logic_error&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 読み込みに失敗した engine は一括評価を行わず、理由を残す。他の engine には影響しない
void test_batch_evaluate_isolates_failed_engine() {
    std::vector<std::string> calls;
    auto pool = make_pool(calls);
    std::string error;
    bool called = false;
    const std::function<std::vector<int>(FakePackage&, const std::vector<int>&)> hook =
        [&called](FakePackage&, const std::vector<int>& positions) {
            called = true;
            return std::vector<int>(positions.size(), 0);
        };
    const std::vector<int> results = batch_evaluate<int>(pool, "broken", {1, 2}, hook, error);
    KADOKA_REQUIRE(results.empty());
    KADOKA_REQUIRE(!called);
    KADOKA_REQUIRE(error.find("manifest checksum mismatch") != std::string::npos);
    KADOKA_REQUIRE(batch_evaluate<int>(pool, "engine_a@1", {1, 2}, hook, error).size() == 2);
    KADOKA_REQUIRE(called);
}

int main() {
    test_benchmark_records_load_and_evaluation_per_engine();
    test_benchmark_reuses_loaded_engines();
    test_batch_evaluate_hook_keeps_order_and_checks_count();
    test_batch_evaluate_isolates_failed_engine();
    test_same_key_loads_once_and_is_reused();
    test_multiple_engines_are_loaded_separately();
    test_failed_engine_is_isolated_and_not_retried();
    test_engine_metadata_must_be_finite();
    return 0;
}
