#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>

namespace kadoka::othello::test {

inline void require(
    bool condition,
    const char* expression,
    const char* file,
    int line) {
    if (condition) return;
    throw std::runtime_error(
        std::string(file) + ":" + std::to_string(line) +
        " test requirement failed: " + expression);
}

/*
{
  "責務": { "temp_root": "テストプロセスごとに一意な一時ディレクトリを返す。並列の ctest 同士で同じ固定名を消し合わないためにある" },
  "処理": "初回に乱数と時刻から名前を作ってディレクトリを作り、以後の呼び出しで同じ場所を返す",
  "戻り値": "作成済みの一時ディレクトリのパス",
  "副作用": "初回呼び出しでディレクトリを作る（以後は作らない）"
}
*/
inline std::filesystem::path temp_root() {
    static const std::filesystem::path root = [] {
        std::random_device rd;
        const std::uint64_t token =
            (static_cast<std::uint64_t>(rd()) << 32) ^ static_cast<std::uint64_t>(rd()) ^
            static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
        const std::filesystem::path path =
            std::filesystem::temp_directory_path() / ("kadoka_test_" + std::to_string(token));
        std::filesystem::create_directories(path);
        return path;
    }();
    return root;
}

}  // namespace kadoka::othello::test

#define KADOKA_REQUIRE(expression) \
    ::kadoka::othello::test::require( \
        static_cast<bool>(expression), #expression, __FILE__, __LINE__)
