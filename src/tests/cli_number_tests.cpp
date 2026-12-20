#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

#include "kadoka_othello/cli_number.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "throws_with_name": "関数が std::invalid_argument を投げ、そのメッセージに引数名が含まれるかを判定する（#53）" },
  "処理": [
    "関数を呼び、std::invalid_argument が投げられるかを確かめる",
    "投げられたメッセージに引数名が含まれるかを返す"
  ],
  "引数": {
    "fn": "検査する関数（引数なしで呼び出す）",
    "name": "メッセージに含まれるべき引数名"
  },
  "戻り値": { "matched": "invalid_argument が投げられ、引数名を含んだ時 true" },
  "エラー": { "その他の例外": "invalid_argument 以外は外へ伝える" }
}
*/
template <typename Fn>
bool throws_with_name(Fn fn, const std::string& name) {
    try {
        fn();
    } catch (const std::invalid_argument& error) {
        return std::string(error.what()).find(name) != std::string::npos;
    }
    return false;
}

/*
{
  "責務": { "test_unsigned_accepts": "正しい符号なし整数だけを受理し、範囲の境界値を通すことを確かめる（#53）" },
  "処理": [
    "通常の値と 0 を受理する",
    "最小値・最大値ちょうどを受理する",
    "uint64 の最大値を受理する"
  ]
}
*/
void test_unsigned_accepts() {
    KADOKA_REQUIRE(cli::parse_unsigned_strict("n", "0", 0, 10) == 0);
    KADOKA_REQUIRE(cli::parse_unsigned_strict("n", "42", 1, 100) == 42);
    KADOKA_REQUIRE(cli::parse_unsigned_strict("n", "1", 1, 1) == 1);
    KADOKA_REQUIRE(cli::parse_unsigned_strict("n", "18446744073709551615", 0, cli::kUnsignedMax) ==
                   std::numeric_limits<std::uint64_t>::max());
}

/*
{
  "責務": { "test_unsigned_rejects": "abc・12junk・負数・空・範囲外・オーバーフローを拒否し、引数名を含めることを確かめる（#53）" },
  "処理": [
    "文字混じり・空白・符号・空文字を拒否する",
    "負数を符号なし型へ化けさせず拒否する",
    "最小値未満・最大値超過・uint64 のオーバーフローを拒否する",
    "エラー文に引数名が含まれることを確かめる"
  ]
}
*/
void test_unsigned_rejects() {
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_unsigned_strict("games", "abc", 0, 10); }, "games"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_unsigned_strict("games", "12junk", 0, 100); }, "games"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_unsigned_strict("games", "-1", 0, 100); }, "games"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_unsigned_strict("games", "+1", 0, 100); }, "games"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_unsigned_strict("games", " 1", 0, 100); }, "games"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_unsigned_strict("games", "", 0, 100); }, "games"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_unsigned_strict("games", "0", 1, 100); }, "games"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_unsigned_strict("games", "101", 1, 100); }, "games"));
    KADOKA_REQUIRE(throws_with_name(
        [] { cli::parse_unsigned_strict("seed", "18446744073709551616", 0, cli::kUnsignedMax); }, "seed"));
    KADOKA_REQUIRE(throws_with_name(
        [] { cli::parse_unsigned_strict("seed", "99999999999999999999999", 0, cli::kUnsignedMax); }, "seed"));
}

/*
{
  "責務": { "test_size_bounds": "size_t 引数の上限を超える値を拒否することを確かめる（#53）" },
  "処理": [
    "size_t の最大値は受理する",
    "上限を max_value で狭めた時、その上限を超える値を拒否する"
  ]
}
*/
void test_size_bounds() {
    const std::string max_text = std::to_string(std::numeric_limits<std::size_t>::max());
    KADOKA_REQUIRE(cli::parse_size_strict("n", max_text.c_str(), 1, cli::kSizeMax) ==
                   std::numeric_limits<std::size_t>::max());
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_size_strict("top-k", "9", 1, 8); }, "top-k"));
}

/*
{
  "責務": { "test_finite_double": "実数引数で NaN・無限大・数値以外・範囲外を拒否し、有限値は受理することを確かめる（#53）" },
  "処理": [
    "通常の有限値を受理する",
    "nan・inf・-inf を拒否する",
    "12junk・空・先頭空白・数値でない文字列を拒否する",
    "範囲外と strtod の ERANGE（巨大な指数）を拒否する"
  ]
}
*/
void test_finite_double() {
    KADOKA_REQUIRE(cli::parse_finite_double_strict("r", "1500.5", -1e6, 1e6) == 1500.5);
    KADOKA_REQUIRE(cli::parse_finite_double_strict("r", "-3", -1e6, 1e6) == -3.0);
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_finite_double_strict("rating", "nan", -1e6, 1e6); }, "rating"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_finite_double_strict("rating", "inf", -1e6, 1e6); }, "rating"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_finite_double_strict("rating", "-inf", -1e6, 1e6); }, "rating"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_finite_double_strict("rating", "12junk", -1e6, 1e6); }, "rating"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_finite_double_strict("rating", "", -1e6, 1e6); }, "rating"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_finite_double_strict("rating", " 5", -1e6, 1e6); }, "rating"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_finite_double_strict("rating", "abc", -1e6, 1e6); }, "rating"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_finite_double_strict("rating", "1e999", -1e6, 1e6); }, "rating"));
    KADOKA_REQUIRE(throws_with_name([] { cli::parse_finite_double_strict("rating", "2000000", -1e6, 1e6); }, "rating"));
}

}  // namespace

int main() {
    try {
        test_unsigned_accepts();
        test_unsigned_rejects();
        test_size_bounds();
        test_finite_double();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "cli number tests: OK\n";
    return 0;
}
