#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "kadoka_othello/ai_creator.hpp"
#include "kadoka_othello/package_loader.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "CountingEngine": "推論のたびに内部の呼び出し回数を進める、状態を持つテスト用の AI（#49）" },
  "処理": ["inspect の診断 calls に、この実体が今までに受けた呼び出し回数を入れる。実体ごとに 0 から始まる"],
  "補足": ["前の局面の状態が次の局面へ持ち越されると、calls が 0 以外になる。持ち越しの有無をこの値で見る"]
}
*/
class CountingEngine final : public IAIEngine {
public:
    [[nodiscard]] std::string id() const override { return "test.counting"; }

    /*
    {
      "責務": { "think": "テスト用の AI は inspect だけを使うので、判断結果は空のまま返す" },
      "戻り値": { "AIOutput": "既定の判断結果" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] AIOutput think(const AIInput& input) override {
        static_cast<void>(input);
        return AIOutput{};
    }

    /*
    {
      "責務": { "inspect": "この実体が何回目の推論かを診断 calls に入れて返す。呼ぶたびに内部の回数を 1 進める" },
      "引数": { "input": "推論する局面（内容は使わない）" },
      "戻り値": { "AIInspection": "診断 calls を 1 つ持つ結果" },
      "副作用": "内部の呼び出し回数を 1 進める"
    }
    */
    [[nodiscard]] AIInspection inspect(const AIInput& input) override {
        static_cast<void>(input);
        AIInspection result;
        result.diagnostics.push_back(AIDiagnostic{"calls", std::to_string(calls_)});
        ++calls_;
        return result;
    }

private:
    std::size_t calls_{0};
};

/*
{
  "責務": { "FactoryLog": "工場が作った実体の数と seed の記録。テストが作成回数を確かめるために使う（#49）" },
  "フィールド": {
    "created": "create_match_instance を呼んだ回数",
    "seeds": "呼ばれた時に渡された seed の順"
  }
}
*/
struct FactoryLog {
    std::size_t created{0};
    std::vector<std::uint64_t> seeds;
};

/*
{
  "責務": { "CountingFactory": "CountingEngine を作る工場。作った回数と seed を FactoryLog へ記録する（#49）" },
  "処理": ["create_match_instance のたびに FactoryLog を 1 つ進め、新しい CountingEngine を返す"],
  "補足": ["実体の内部状態は共有せず、実体ごとに calls を 0 から数える"]
}
*/
class CountingFactory final : public IAIEngineFactory {
public:
    explicit CountingFactory(std::shared_ptr<FactoryLog> log) : log_(std::move(log)) {}

    /*
    {
      "責務": { "create_match_instance": "新しい CountingEngine を作り、作成を記録する" },
      "引数": { "context": "対局の文脈。seed を記録する" },
      "戻り値": { "unique_ptr<IAIEngine>": "新しい実体" },
      "副作用": "FactoryLog の created と seeds を進める"
    }
    */
    [[nodiscard]] std::unique_ptr<IAIEngine> create_match_instance(
        const MatchAIContext& context) const override {
        ++log_->created;
        log_->seeds.push_back(context.seed);
        return std::make_unique<CountingEngine>();
    }

private:
    std::shared_ptr<FactoryLog> log_;
};

/*
{
  "責務": { "make_counting_package": "CountingFactory を持つテスト用の package を作る（#49）" },
  "引数": { "log": "作成の記録先" },
  "戻り値": { "LoadedAIPackage": "テスト用の package" },
  "副作用": "なし"
}
*/
LoadedAIPackage make_counting_package(const std::shared_ptr<FactoryLog>& log) {
    LoadedAIPackage package;
    package.manifest.id = "test.counting";
    package.manifest.name = "Counting";
    package.factory = std::make_shared<CountingFactory>(log);
    return package;
}

/*
{
  "責務": { "make_position": "手番だけが違う 8x8 の初期局面を作る（テスト用）" },
  "引数": { "player": "手番" },
  "戻り値": { "CreatorPosition": "テスト用の局面" },
  "副作用": "なし"
}
*/
CreatorPosition make_position(Player player) {
    CreatorPosition position(8);
    position.player = player;
    position.ply = 0;
    return position;
}

/*
{
  "責務": { "calls_of": "解析結果の診断 calls の値を返す（テスト用）" },
  "引数": { "result": "解析結果" },
  "戻り値": { "string": "診断 calls の値。無ければテストを失敗させる" },
  "例外": "診断 calls が無い時は test requirement failed"
}
*/
std::string calls_of(const AICreatorRunResult& result) {
    KADOKA_REQUIRE(result.inspection.diagnostics.size() == 1);
    KADOKA_REQUIRE(result.inspection.diagnostics[0].key == "calls");
    return result.inspection.diagnostics[0].value;
}

// Session の batch は前の局面の状態を持ち越す。これが結果を変えることを示す（#49 の再現）
void test_session_batch_carries_state_between_positions() {
    auto log = std::make_shared<FactoryLog>();
    const LoadedAIPackage package = make_counting_package(log);
    const CreatorPosition first = make_position(Player::Black);
    const CreatorPosition second = make_position(Player::White);

    const auto results = run_batch_analysis_positions(package, {first, second}, 7, CreatorStateMode::Session);
    KADOKA_REQUIRE(results.size() == 2);
    KADOKA_REQUIRE(calls_of(results[0]) == "0");
    // 2 局面目は 1 局面目の推論を覚えたまま。単体解析の 0 と違う
    KADOKA_REQUIRE(calls_of(results[1]) == "1");
    KADOKA_REQUIRE(log->created == 1);
}

// Isolated の batch は局面ごとに新しい実体を使い、単体解析と同じ結果になる（#49 の完了条件）
void test_isolated_batch_matches_single_analysis() {
    auto log = std::make_shared<FactoryLog>();
    const LoadedAIPackage package = make_counting_package(log);
    const CreatorPosition first = make_position(Player::Black);
    const CreatorPosition second = make_position(Player::White);

    const auto single_first = run_creator_inference(package, first, 7);
    const auto single_second = run_creator_inference(package, second, 7);
    const auto batch = run_batch_analysis_positions(package, {first, second}, 7);
    KADOKA_REQUIRE(batch.size() == 2);
    KADOKA_REQUIRE(calls_of(batch[0]) == calls_of(single_first));
    KADOKA_REQUIRE(calls_of(batch[1]) == calls_of(single_second));
    KADOKA_REQUIRE(calls_of(batch[1]) == "0");
}

// Isolated の batch は局面の並び順を変えても、各局面の結果が変わらない（#49 の完了条件）
void test_isolated_batch_is_order_independent() {
    auto log = std::make_shared<FactoryLog>();
    const LoadedAIPackage package = make_counting_package(log);
    const CreatorPosition first = make_position(Player::Black);
    const CreatorPosition second = make_position(Player::White);

    const auto forward = run_batch_analysis_positions(package, {first, second}, 7);
    const auto backward = run_batch_analysis_positions(package, {second, first}, 7);
    KADOKA_REQUIRE(calls_of(forward[0]) == calls_of(backward[1]));
    KADOKA_REQUIRE(calls_of(forward[1]) == calls_of(backward[0]));
    KADOKA_REQUIRE(calls_of(backward[0]) == "0");
    KADOKA_REQUIRE(calls_of(backward[1]) == "0");
}

// Isolated の batch は局面ごとに実体を作り、どの実体にも同じ seed を渡す（再現性）（#49 の完了条件）
void test_isolated_batch_uses_one_fixed_seed_per_position() {
    auto log = std::make_shared<FactoryLog>();
    const LoadedAIPackage package = make_counting_package(log);
    const std::vector<CreatorPosition> positions{
        make_position(Player::Black), make_position(Player::White), make_position(Player::Black)};

    static_cast<void>(run_batch_analysis_positions(package, positions, 7));
    KADOKA_REQUIRE(log->created == positions.size());
    KADOKA_REQUIRE(log->seeds.size() == positions.size());
    for (const std::uint64_t seed : log->seeds) {
        KADOKA_REQUIRE(seed == 7);
    }
}

// Benchmark の既定（ColdPerIteration）は反復ごとに新しい実体を作る（#49 の完了条件）
void test_cold_benchmark_creates_an_instance_per_iteration() {
    auto log = std::make_shared<FactoryLog>();
    const LoadedAIPackage package = make_counting_package(log);
    const CreatorPosition position = make_position(Player::Black);

    const AIBenchmarkResult result = benchmark_creator_ai(package, position, 3, 7);
    KADOKA_REQUIRE(result.iterations == 3);
    KADOKA_REQUIRE(log->created == 3);
}

// Benchmark の WarmSession は 1 つの実体を全反復で使い回す（記憶の進行を含む計測）
void test_warm_benchmark_reuses_one_instance() {
    auto log = std::make_shared<FactoryLog>();
    const LoadedAIPackage package = make_counting_package(log);
    const CreatorPosition position = make_position(Player::Black);

    const AIBenchmarkResult result = benchmark_creator_ai(package, position, 3, 7, BenchmarkStateMode::WarmSession);
    KADOKA_REQUIRE(result.iterations == 3);
    KADOKA_REQUIRE(log->created == 1);
}

}  // namespace

int main() {
    test_session_batch_carries_state_between_positions();
    test_isolated_batch_matches_single_analysis();
    test_isolated_batch_is_order_independent();
    test_isolated_batch_uses_one_fixed_seed_per_position();
    test_cold_benchmark_creates_an_instance_per_iteration();
    test_warm_benchmark_reuses_one_instance();
    return 0;
}
