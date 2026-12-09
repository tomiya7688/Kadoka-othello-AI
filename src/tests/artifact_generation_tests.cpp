#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

#include "kadoka_othello/artifact_generation.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
namespace fs = std::filesystem;

namespace {

template <typename Callable>
void expect_runtime_error(Callable&& callable) {
    bool rejected = false;
    try {
        callable();
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 書き込みが成功した時だけ確定し、途中で失敗した時は確定した場所を作らない（#410）
void test_generation_is_published_only_when_complete() {
    const fs::path root = fs::temp_directory_path() / "kadoka_generation_test";
    fs::remove_all(root);
    fs::create_directories(root);
    const fs::path final_dir = root / "gen-1";

    write_generation_atomically(final_dir, [](const fs::path& staging) {
        std::ofstream(staging / "manifest.json") << "{}";
    });
    KADOKA_REQUIRE(fs::exists(final_dir / "manifest.json"));
    KADOKA_REQUIRE(!fs::exists(final_dir.string() + ".staging"));

    // 既に確定した世代は上書きしない
    expect_runtime_error([&] {
        write_generation_atomically(final_dir, [](const fs::path&) {});
    });

    // 書き込みの途中で失敗すると、確定した場所も一時の場所も残らない
    const fs::path broken = root / "gen-2";
    expect_runtime_error([&] {
        write_generation_atomically(broken, [](const fs::path& staging) {
            std::ofstream(staging / "partial.bin") << "half";
            throw std::runtime_error("disk failed");
        });
    });
    KADOKA_REQUIRE(!fs::exists(broken));
    KADOKA_REQUIRE(!fs::exists(broken.string() + ".staging"));

    fs::remove_all(root);
}

}  // namespace

int main() {
    try {
        test_generation_is_published_only_when_complete();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "artifact generation tests: OK\n";
    return 0;
}
