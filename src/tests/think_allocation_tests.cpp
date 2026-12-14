// think() 経路の確保回数の計測（#387）。
// このファイルだけがグローバルの operator new / delete を差し替える。ライブラリと他のテストは変えない。
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <new>
#include <stdexcept>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/obake_maru.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 計数の有効フラグと確保回数。計測区間の外では数えない
std::atomic<bool> g_counting{false};
std::atomic<std::uint64_t> g_allocations{0};

}  // namespace

/*
{
  "責務": { "operator new": "計測区間の中だけ確保回数を数えて malloc で確保する（このテスト実行ファイル専用）" },
  "引数": { "size": "確保するバイト数" },
  "戻り値": { "void*": "確保した領域" },
  "副作用": { "g_allocations": "計測区間では 1 増える" },
  "エラー": { "std::bad_alloc": "確保に失敗した時" }
}
*/
void* operator new(std::size_t size) {
    if (g_counting.load(std::memory_order_relaxed)) g_allocations.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
    throw std::bad_alloc();
}

/*
{
  "責務": { "operator delete": "operator new で確保した領域を free で解放する" },
  "引数": { "p": "解放する領域" }
}
*/
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {

constexpr std::size_t kWarmupCalls = 8;
constexpr std::size_t kMeasuredCalls = 1000;

/*
{
  "責務": { "measure_allocations": "固定の局面で think() を kMeasuredCalls 回呼び、確保回数を数える" },
  "処理": ["計数を有効にする", "同じ入力で think() を繰り返す", "計数を止めて回数を返す"],
  "引数": { "engine": "計測する AI", "input": "固定の入力" },
  "戻り値": { "uint64_t": "計測区間の確保回数" },
  "副作用": { "engine": "think の内部状態が進む" }
}
*/
std::uint64_t measure_allocations(ObakeMaruAI& engine, const AIInput& input) {
    g_allocations.store(0);
    g_counting.store(true);
    for (std::size_t i = 0; i < kMeasuredCalls; ++i) {
        const AIOutput output = engine.think(input);
        if (!ai_output_selected_move(output).has_value()) {
            g_counting.store(false);
            throw std::runtime_error("think did not return a move");
        }
    }
    g_counting.store(false);
    return g_allocations.load();
}

/*
{
  "責務": { "test_think_allocation_is_reproducible": "think() の確保回数が有限で、同じ計測の2回で一致することを確かめ、値を表示する" },
  "処理": ["ウォームアップで一度きりの確保を済ませる", "2回計測して一致を確かめる", "値を標準出力へ出す"],
  "補足": ["具体的な回数は環境で変わりうるため固定値は検査しない"]
}
*/
void test_think_allocation_is_reproducible() {
    const Board board(8);
    ObakeMaruAI engine(77);
    const AIInput input{&board, Player::Black, {}};
    for (std::size_t i = 0; i < kWarmupCalls; ++i) static_cast<void>(engine.think(input));

    const std::uint64_t first = measure_allocations(engine, input);
    const std::uint64_t second = measure_allocations(engine, input);
    std::cout << "think_allocation ai=kadoka.obake_maru position=initial_8x8_black warmup=" << kWarmupCalls
              << " calls=" << kMeasuredCalls << " total_first=" << first << " total_second=" << second
              << " per_call=" << static_cast<double>(first) / static_cast<double>(kMeasuredCalls) << "\n";
    KADOKA_REQUIRE(first == second);
    KADOKA_REQUIRE(first < kMeasuredCalls * 1000);
}

/*
{
  "責務": { "test_counter_counts_known_allocation": "計数器が確保を数えられることを確かめる（0 回が計数漏れでないことの裏付け）" },
  "処理": ["計測区間で vector に 1 要素を入れ、確保回数が 1 以上になることを確かめる"]
}
*/
void test_counter_counts_known_allocation() {
    g_allocations.store(0);
    g_counting.store(true);
    auto* p = new int(1);
    g_counting.store(false);
    const std::uint64_t counted = g_allocations.load();
    delete p;
    KADOKA_REQUIRE(counted >= 1);
}

}  // namespace

int main() {
    try {
        test_counter_counts_known_allocation();
        test_think_allocation_is_reproducible();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
    std::cout << "think_allocation_tests passed\n";
    return 0;
}
