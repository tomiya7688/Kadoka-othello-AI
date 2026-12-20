#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "kadoka_othello/process_launcher.hpp"
#include "kadoka_othello/script_evaluator.hpp"
#include "test_support.hpp"

namespace {

#ifndef _WIN32

namespace fs = std::filesystem;

/*
{
  "責務": { "write_script": "テスト用の実行可能なシェルスクリプトを作る（#55）" },
  "処理": ["shebang 付きで本文を書き、実行権限を付ける"],
  "引数": {
    "path": "作成するスクリプトのパス",
    "body": "スクリプトの本文"
  },
  "副作用": "path にファイルを作り、実行権限を付ける"
}
*/
void write_script(const fs::path& path, const std::string& body) {
    {
        std::ofstream output(path);
        output << "#!/bin/sh\n" << body;
    }
    fs::permissions(
        path,
        fs::perms::owner_all | fs::perms::group_read | fs::perms::others_read);
}

/*
{
  "責務": { "count_entries": "ディレクトリ直下のエントリ数を数える（一時ファイルの残留確認用）（#55）" },
  "引数": { "directory": "数えるディレクトリ" },
  "戻り値": { "count": "直下のエントリ数" }
}
*/
std::size_t count_entries(const fs::path& directory) {
    std::size_t count = 0;
    for (const auto& entry : fs::directory_iterator(directory)) {
        (void)entry;
        ++count;
    }
    return count;
}

/*
{
  "責務": { "test_temp_files_are_removed_on_success_error_and_timeout": "成功・終了コード不正・timeout のどの経路でも入出力の一時ファイルが残らないことを確かめる（#55）" },
  "処理": [
    "TMPDIR を専用の空ディレクトリへ向け、成功する評価器・非0で終わる評価器・制限を超える評価器を順に実行する",
    "成功時は結果を読めること、失敗・timeout 時は想定の例外になることを確かめる",
    "各経路の後で一時ディレクトリが空であることを確かめる"
  ],
  "補足": ["TMPDIR はテストプロセス内だけの設定で、他のテストプロセスへ影響しない"]
}
*/
void test_temp_files_are_removed_on_success_error_and_timeout() {
    const fs::path work = kadoka::othello::test::temp_root() / "kadoka_script_eval_lifecycle_test";
    fs::remove_all(work);
    fs::create_directories(work / "tmp");
    ::setenv("TMPDIR", (work / "tmp").string().c_str(), 1);

    // 出力ファイルへ結果を書く評価器（成功経路）
    const fs::path ok = work / "ok.sh";
    write_script(
        ok,
        "out=\"\"\n"
        "while [ $# -gt 0 ]; do\n"
        "  if [ \"$1\" = \"--kadoka-eval-output\" ]; then out=\"$2\"; fi\n"
        "  shift\n"
        "done\n"
        "printf 'result 0\\nvalue score 1.5\\nend\\n' > \"$out\"\n");
    // 非0で終わる評価器（エラー経路）
    const fs::path failing = work / "fail.sh";
    write_script(failing, "exit 3\n");
    // 制限時間を超えて終わらない評価器（timeout 経路）
    const fs::path hanging = work / "hang.sh";
    write_script(hanging, "exec sleep 30\n");

    const std::vector<kadoka::othello::ScriptEvaluatorCase> cases{
        {0, {{"memory_bonus", 2.0}}}};

    auto make = [&](const fs::path& entry, std::chrono::milliseconds timeout) {
        kadoka::othello::ScriptEvaluatorConfig config;
        config.runtime = kadoka::othello::ScriptEvaluatorRuntime::NativeProcess;
        config.entry_path = entry.string();
        config.timeout = timeout;
        return kadoka::othello::ScriptEvaluator(config);
    };

    const auto results = make(ok, std::chrono::seconds(10)).evaluate_batch(cases);
    KADOKA_REQUIRE(results.size() == 1);
    KADOKA_REQUIRE(results[0].value_or("score") == 1.5);
    KADOKA_REQUIRE(count_entries(work / "tmp") == 0);

    bool failed = false;
    try {
        (void)make(failing, std::chrono::seconds(10)).evaluate_batch(cases);
    } catch (const std::runtime_error&) {
        failed = true;
    }
    KADOKA_REQUIRE(failed);
    KADOKA_REQUIRE(count_entries(work / "tmp") == 0);

    bool timed_out = false;
    try {
        (void)make(hanging, std::chrono::milliseconds(200)).evaluate_batch(cases);
    } catch (const kadoka::othello::ProcessTimeoutError&) {
        timed_out = true;
    }
    KADOKA_REQUIRE(timed_out);
    KADOKA_REQUIRE(count_entries(work / "tmp") == 0);

    // 後続のテストが削除済みの TMPDIR を使わないよう、既定の設定へ戻す
    ::unsetenv("TMPDIR");
    fs::remove_all(work);
}

/*
{
  "責務": { "test_timeout_is_loaded_from_config": "設定 JSON の timeout_ms を読み、0 以下の値を拒否することを確かめる（#55）" },
  "処理": [
    "正の timeout_ms を含む設定を読み、制限時間に反映されることを確かめる",
    "timeout_ms が 0 の設定は例外で拒否されることを確かめる"
  ]
}
*/
void test_timeout_is_loaded_from_config() {
    const fs::path work = kadoka::othello::test::temp_root() / "kadoka_script_eval_timeout_config_test";
    fs::remove_all(work);
    fs::create_directories(work);
    const fs::path good = work / "good.json";
    const fs::path bad = work / "bad.json";
    {
        std::ofstream(good)
            << "{\"format\":\"kadoka.script_evaluator.v1\",\"runtime\":\"native_process\","
               "\"program\":\"x\",\"timeout_ms\": 250}";
        std::ofstream(bad) << "{\"runtime\":\"native_process\",\"program\":\"x\",\"timeout_ms\":0}";
    }

    const auto config = kadoka::othello::load_script_evaluator_config(good.string());
    KADOKA_REQUIRE(config.timeout == std::chrono::milliseconds(250));

    bool rejected = false;
    try {
        (void)kadoka::othello::load_script_evaluator_config(bad.string());
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
    fs::remove_all(work);
}

#endif

}  // namespace

/*
{
  "責務": { "main": "Script Evaluator の制限時間と一時ファイルの後始末のテストを実行する（#55）" },
  "戻り値": { "int": "全件成功なら 0" }
}
*/
int main() {
#ifdef _WIN32
    std::cout << "script evaluator lifecycle tests: skipped on Windows\n";
    return 0;
#else
    try {
        test_temp_files_are_removed_on_success_error_and_timeout();
        test_timeout_is_loaded_from_config();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "script evaluator lifecycle tests: OK\n";
    return 0;
#endif
}
