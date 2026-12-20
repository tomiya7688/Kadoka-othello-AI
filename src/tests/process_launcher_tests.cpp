#include <chrono>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "kadoka_othello/process_launcher.hpp"
#include "test_support.hpp"

namespace {

#ifndef _WIN32

// 引数配列が shell を経由せず、1要素ずつ子プロセスへ届くことを確かめる
/*
{
  "責務": { "test_arguments_are_not_shell_parsed": "空白・引用符・バックスラッシュ・$()・&・; を含む引数が1つずつ届き、展開されないことを確かめる" },
  "処理": [
    "マーカーファイルのパスを作る",
    "特殊文字を含む値を2回渡し、sh 側で引数の数と一致を確かめる",
    "終了後にマーカーファイルが作られていないことを確かめる"
  ],
  "補足": ["$() が展開されていれば、マーカーファイルが作られて失敗する"]
}
*/
void test_arguments_are_not_shell_parsed() {
    namespace fs = std::filesystem;
    const fs::path marker = kadoka::othello::test::temp_root() / "kadoka process launcher marker.txt";
    fs::remove(marker);

    const std::string value =
        "sp ace \"quoted\" back\\slash $(touch \"" + marker.string() + "\") & ; `tick`";
    const int exit_code = kadoka::othello::run_process_and_wait(
        "/bin/sh",
        {"-c", "test \"$#\" -eq 2 && test \"$1\" = \"$2\"", "sh", value, value});

    KADOKA_REQUIRE(exit_code == 0);
    KADOKA_REQUIRE(!fs::exists(marker));
}

/*
{
  "責務": { "test_empty_argument_is_kept": "空の引数が省略されず、1つの引数として届くことを確かめる" }
}
*/
void test_empty_argument_is_kept() {
    const int exit_code = kadoka::othello::run_process_and_wait(
        "/bin/sh",
        {"-c", "test \"$#\" -eq 1 && test -z \"$1\"", "sh", ""});
    KADOKA_REQUIRE(exit_code == 0);
}

/*
{
  "責務": { "test_exit_code_is_returned": "子プロセスの終了コードと、シグナル終了時の 128 + 番号を返すことを確かめる" }
}
*/
void test_exit_code_is_returned() {
    KADOKA_REQUIRE(kadoka::othello::run_process_and_wait("/bin/sh", {"-c", "exit 3"}) == 3);
    KADOKA_REQUIRE(kadoka::othello::run_process_and_wait("/bin/sh", {"-c", "kill -TERM $$"}) == 128 + 15);
}

/*
{
  "責務": { "test_missing_executable_returns_127": "存在しない実行ファイルは起動不能として 127 を返すことを確かめる" }
}
*/
void test_missing_executable_returns_127() {
    KADOKA_REQUIRE(
        kadoka::othello::run_process_and_wait("/nonexistent/kadoka-process-launcher-test", {}) == 127);
}

/*
{
  "責務": { "test_timeout_terminates_child": "制限時間を超えた子プロセスが ProcessTimeoutError で打ち切られ、待ちが有限時間で戻ることを確かめる（#55）" },
  "処理": [
    "exec で子プロセス自身を長い待機へ置き換え、直接の子を強制終了できる形にする",
    "200ms の制限で起動し、ProcessTimeoutError が投げられることを確かめる",
    "経過時間が10秒未満であることで、子を待たず終了したことを確かめる"
  ]
}
*/
void test_timeout_terminates_child() {
    const auto started = std::chrono::steady_clock::now();
    bool timed_out = false;
    try {
        kadoka::othello::run_process_and_wait_with_timeout(
            "/bin/sh",
            {"-c", "exec sleep 30"},
            std::chrono::milliseconds(200));
    } catch (const kadoka::othello::ProcessTimeoutError&) {
        timed_out = true;
    }
    const auto elapsed = std::chrono::steady_clock::now() - started;

    KADOKA_REQUIRE(timed_out);
    KADOKA_REQUIRE(elapsed < std::chrono::seconds(10));
}

/*
{
  "責務": { "test_timeout_keeps_normal_exit_code": "制限時間内に終了した子プロセスは、通常どおり終了コードを返すことを確かめる（#55）" }
}
*/
void test_timeout_keeps_normal_exit_code() {
    KADOKA_REQUIRE(
        kadoka::othello::run_process_and_wait_with_timeout(
            "/bin/sh", {"-c", "exit 4"}, std::chrono::seconds(10)) == 4);
}

/*
{
  "責務": { "test_zero_timeout_is_unlimited": "制限時間 0 は無制限として扱い、通常の終了コードを返すことを確かめる（#55）" }
}
*/
void test_zero_timeout_is_unlimited() {
    KADOKA_REQUIRE(
        kadoka::othello::run_process_and_wait_with_timeout(
            "/bin/sh", {"-c", "exit 0"}, std::chrono::milliseconds(0)) == 0);
}

#endif

}  // namespace

/*
{
  "責務": { "main": "プロセス起動ヘルパーのテストを実行する（#27, #55）" },
  "戻り値": { "int": "全件成功なら 0" }
}
*/
int main() {
#ifdef _WIN32
    // Windows の引用規則は POSIX 用のテストと同じ shell を使えないため、ここでは対象外にする
    std::cout << "process launcher tests: skipped on Windows\n";
    return 0;
#else
    try {
        test_arguments_are_not_shell_parsed();
        test_empty_argument_is_kept();
        test_exit_code_is_returned();
        test_missing_executable_returns_127();
        test_timeout_terminates_child();
        test_timeout_keeps_normal_exit_code();
        test_zero_timeout_is_unlimited();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "process launcher tests: OK\n";
    return 0;
#endif
}
