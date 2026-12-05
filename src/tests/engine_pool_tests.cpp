#include <cmath>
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

int main() {
    test_same_key_loads_once_and_is_reused();
    test_multiple_engines_are_loaded_separately();
    test_failed_engine_is_isolated_and_not_retried();
    test_engine_metadata_must_be_finite();
    return 0;
}
