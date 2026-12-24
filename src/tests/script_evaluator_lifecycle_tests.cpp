#include <atomic>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "kadoka_othello/model_descriptor.hpp"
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
  "責務": { "test_concurrent_evaluations_do_not_share_temp_files": "複数 thread から同時に評価器を呼んでも一時ファイルが衝突せず、各呼び出しが自分の結果を受け取ることを確かめる（#55）" },
  "処理": [
    "評価器は入力の memory_bonus をそのまま score として返すシェルで、呼び出しごとに異なる値を入力する",
    "8 thread がそれぞれ 5 回ずつ評価し、返った score が自分の入力値と一致することを確かめる",
    "全件終了後に一時ディレクトリが空であることを確かめる"
  ],
  "副作用": "TMPDIR をテスト用ディレクトリへ向け、終了時に元へ戻す",
  "補足": ["同じ時刻に生成された名前の衝突を検出するため、待ち合わせなしで同時に実行する"]
}
*/
void test_concurrent_evaluations_do_not_share_temp_files() {
    const fs::path work = kadoka::othello::test::temp_root() / "kadoka_script_eval_concurrent_test";
    fs::remove_all(work);
    fs::create_directories(work / "tmp");
    ::setenv("TMPDIR", (work / "tmp").string().c_str(), 1);

    // 入力の feature memory_bonus を score として返す評価器
    const fs::path echo = work / "echo.sh";
    write_script(
        echo,
        "inp=\"\"\n"
        "out=\"\"\n"
        "while [ $# -gt 0 ]; do\n"
        "  if [ \"$1\" = \"--kadoka-eval-input\" ]; then inp=\"$2\"; fi\n"
        "  if [ \"$1\" = \"--kadoka-eval-output\" ]; then out=\"$2\"; fi\n"
        "  shift\n"
        "done\n"
        "v=$(sed -n 's/^feature memory_bonus //p' \"$inp\")\n"
        "printf 'result 0\\nvalue score %s\\nend\\n' \"$v\" > \"$out\"\n");

    constexpr int thread_count = 8;
    constexpr int rounds = 5;
    std::atomic<int> mismatches{0};
    std::atomic<int> errors{0};

    auto worker = [&](int index) {
        kadoka::othello::ScriptEvaluatorConfig config;
        config.runtime = kadoka::othello::ScriptEvaluatorRuntime::NativeProcess;
        config.entry_path = echo.string();
        config.timeout = std::chrono::seconds(10);
        const kadoka::othello::ScriptEvaluator evaluator(config);
        const std::vector<kadoka::othello::ScriptEvaluatorCase> cases{
            {0, {{"memory_bonus", static_cast<double>(index + 1)}}}};
        for (int round = 0; round < rounds; ++round) {
            try {
                const auto results = evaluator.evaluate_batch(cases);
                if (results.size() != 1 ||
                    results[0].value_or("score") != static_cast<double>(index + 1)) {
                    ++mismatches;
                }
            } catch (const std::exception&) {
                ++errors;
            }
        }
    };

    std::vector<std::thread> threads;
    threads.reserve(thread_count);
    for (int index = 0; index < thread_count; ++index) {
        threads.emplace_back(worker, index);
    }
    for (auto& thread : threads) {
        thread.join();
    }

    KADOKA_REQUIRE(errors.load() == 0);
    KADOKA_REQUIRE(mismatches.load() == 0);
    KADOKA_REQUIRE(count_entries(work / "tmp") == 0);

    ::unsetenv("TMPDIR");
    fs::remove_all(work);
}

/*
{
  "責務": { "test_timeout_is_loaded_from_config":"設定 JSON の timeout_ms を読み、0 以下の値を拒否することを確かめる（#55）" },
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

/*
{
  "責務": { "test_config_reader_is_structural": "設定 JSON を構文木で読み、文字列内・入れ子の同名キーを取り違えず、型の誤りを拒否することを確かめる（#23）" },
  "処理": [
    "文字列値の中の \"program\" と入れ子オブジェクトの同名キーを無視し、ルートの項目だけを読むことを確かめる",
    "timeout_ms が文字列・小数・末尾の余分な文字を含む時は拒否することを確かめる",
    "ルートのキーが重複している時は拒否することを確かめる"
  ]
}
*/
void test_config_reader_is_structural() {
    const fs::path work = kadoka::othello::test::temp_root() / "kadoka_script_eval_structural_config_test";
    fs::remove_all(work);
    fs::create_directories(work);

    // 文字列の中の引用符と波括弧、入れ子の同名キーは値として読まない
    const fs::path nested = work / "nested.json";
    std::ofstream(nested)
        << "{\"meta\":{\"program\":\"wrong\"},\"note\":\"\\\"program\\\": {x}\","
           "\"runtime\":\"native_process\",\"program\":\"right\",\"timeout_ms\":300}";
    const auto config = kadoka::othello::load_script_evaluator_config(nested.string());
    KADOKA_REQUIRE(config.entry_path.size() >= 5);
    KADOKA_REQUIRE(config.entry_path.compare(config.entry_path.size() - 5, 5, "right") == 0);
    KADOKA_REQUIRE(config.timeout == std::chrono::milliseconds(300));

    const std::vector<std::string> invalid = {
        "{\"runtime\":\"native_process\",\"program\":\"x\",\"timeout_ms\":\"250\"}",
        "{\"runtime\":\"native_process\",\"program\":\"x\",\"timeout_ms\":1.5}",
        "{\"runtime\":\"native_process\",\"program\":\"x\",\"timeout_ms\":250} junk",
        "{\"runtime\":\"native_process\",\"program\":\"x\",\"program\":\"y\"}",
    };
    for (std::size_t i = 0; i < invalid.size(); ++i) {
        const fs::path file = work / ("invalid_" + std::to_string(i) + ".json");
        std::ofstream(file) << invalid[i];
        bool rejected = false;
        try {
            (void)kadoka::othello::load_script_evaluator_config(file.string());
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        KADOKA_REQUIRE(rejected);
    }
    fs::remove_all(work);
}

/*
{
  "責務": { "test_model_descriptor_reader_is_structural": "model descriptor を構文木で読み、入れ子の asset の同名キーをルートの項目と取り違えず、必須項目と型を検証することを確かめる（#23）" },
  "処理": [
    "ルートの model_id が asset 内の同名キーより優先されることを確かめる",
    "文字列内の引用符を含む path を正しく読むことを確かめる",
    "asset の id が無い、または型が違う時は拒否することを確かめる"
  ]
}
*/
void test_model_descriptor_reader_is_structural() {
    const fs::path work = kadoka::othello::test::temp_root() / "kadoka_model_descriptor_structural_test";
    fs::remove_all(work);
    fs::create_directories(work);
    const fs::path good = work / "model.json";
    std::ofstream(good)
        << "{\"format\":\"kadoka.model.v1\",\"assets\":[{\"id\":\"cfg\",\"type\":\"t\","
           "\"path\":\"a\\\"b\\\"}.json\",\"model_id\":\"inner\"}],"
           "\"model_id\":\"outer\",\"model_kind\":\"k\",\"engine\":\"e\"}";
    const auto descriptor = kadoka::othello::load_model_root_descriptor(good.string());
    KADOKA_REQUIRE(descriptor.model_id == "outer");
    KADOKA_REQUIRE(descriptor.assets.size() == 1);
    KADOKA_REQUIRE(descriptor.assets[0].path == "a\"b\"}.json");

    const std::vector<std::string> invalid = {
        "{\"model_id\":\"m\",\"model_kind\":\"k\",\"engine\":\"e\",\"assets\":[{\"type\":\"t\",\"path\":\"p\"}]}",
        "{\"model_id\":1,\"model_kind\":\"k\",\"engine\":\"e\"}",
        "{\"model_id\":\"m\",\"model_kind\":\"k\",\"engine\":\"e\"} tail",
    };
    for (std::size_t i = 0; i < invalid.size(); ++i) {
        const fs::path file = work / ("invalid_" + std::to_string(i) + ".json");
        std::ofstream(file) << invalid[i];
        bool rejected = false;
        try {
            (void)kadoka::othello::load_model_root_descriptor(file.string());
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        KADOKA_REQUIRE(rejected);
    }
    fs::remove_all(work);
}

/*
{
  "責務": { "test_process_output_contract_is_strict": "process 出力の形式・ID・数値の検証が python_process と native_process で同じく働くことを確かめる（#26）" },
  "処理": [
    "出力本文を環境変数で渡し、出力ファイルへそのまま書くシェルの評価器を両 runtime で動かす",
    "契約どおりの出力は受理し、value の数値と diag を読めることを確かめる",
    "不正な id・数値・欠落・余分な token・未知 record・終端欠落・重複 id などは例外で拒否されることを確かめる"
  ],
  "補足": ["python_process は /bin/sh をインタプリタにして同じ評価器スクリプトを動かす"]
}
*/
void test_process_output_contract_is_strict() {
    const fs::path work = kadoka::othello::test::temp_root() / "kadoka_script_eval_output_contract_test";
    fs::remove_all(work);
    fs::create_directories(work);
    const fs::path emitter = work / "emit.sh";
    write_script(
        emitter,
        "out=\"\"\n"
        "while [ $# -gt 0 ]; do\n"
        "  if [ \"$1\" = \"--kadoka-eval-output\" ]; then out=\"$2\"; fi\n"
        "  shift\n"
        "done\n"
        "printf '%b' \"$KADOKA_TEST_BODY\" > \"$out\"\n");

    const std::vector<kadoka::othello::ScriptEvaluatorCase> cases{{0, {}}, {1, {}}};

    struct Sample {
        std::string name;
        std::string body;
        bool accepted;
    };
    const std::vector<Sample> samples{
        {"valid", "result 0\nvalue score 1.5\nend\nresult 1\nvalue score -2\nend\n", true},
        {"valid crlf and blank lines",
         "result 0\r\n\nvalue score 1.5\r\ndiag runtime=x\r\nend\r\n"
         "result 1\r\nvalue score 2\r\nend\r\n", true},
        {"negative id", "result -1\nvalue score 1\nend\nresult 1\nvalue score 1\nend\n", false},
        {"non-integer id", "result 0.5\nvalue score 1\nend\nresult 1\nvalue score 1\nend\n", false},
        {"id out of range",
         "result 99999999999999999999999999\nvalue score 1\nend\nresult 1\nvalue score 1\nend\n", false},
        {"duplicate result id",
         "result 0\nvalue score 1\nend\nresult 0\nvalue score 2\nend\n", false},
        {"unknown result id", "result 0\nvalue score 1\nend\nresult 5\nvalue score 1\nend\n", false},
        {"nan value", "result 0\nvalue score nan\nend\nresult 1\nvalue score 1\nend\n", false},
        {"inf value", "result 0\nvalue score inf\nend\nresult 1\nvalue score 1\nend\n", false},
        {"overflowing value", "result 0\nvalue score 1e400\nend\nresult 1\nvalue score 1\nend\n", false},
        {"value with trailing garbage",
         "result 0\nvalue score 1.5x\nend\nresult 1\nvalue score 1\nend\n", false},
        {"value without number", "result 0\nvalue score\nend\nresult 1\nvalue score 1\nend\n", false},
        {"value without key", "result 0\nvalue\nend\nresult 1\nvalue score 1\nend\n", false},
        {"duplicate value key",
         "result 0\nvalue score 1\nvalue score 2\nend\nresult 1\nvalue score 1\nend\n", false},
        {"diag without equals",
         "result 0\nvalue score 1\ndiag nokey\nend\nresult 1\nvalue score 1\nend\n", false},
        {"missing end",
         "result 0\nvalue score 1\nresult 1\nvalue score 1\nend\n", false},
        {"truncated output", "result 0\nvalue score 1\nend\nresult 1\nvalue sc", false},
        {"unknown record", "result 0\nvalue score 1\nfoo bar\nend\nresult 1\nvalue score 1\nend\n", false},
        {"value outside result", "value score 1\nresult 0\nvalue score 1\nend\nresult 1\nvalue score 1\nend\n", false},
        {"end outside result", "end\nresult 0\nvalue score 1\nend\nresult 1\nvalue score 1\nend\n", false},
        {"extra token on result", "result 0 7\nvalue score 1\nend\nresult 1\nvalue score 1\nend\n", false},
        {"missing result", "result 0\nvalue score 1\nend\n", false},
    };

    kadoka::othello::ScriptEvaluatorConfig base;
    base.timeout = std::chrono::seconds(10);
    base.executable = "/bin/sh";
    base.entry_path = emitter.string();
    const std::vector<kadoka::othello::ScriptEvaluatorRuntime> runtimes{
        kadoka::othello::ScriptEvaluatorRuntime::PythonProcess,
        kadoka::othello::ScriptEvaluatorRuntime::NativeProcess};

    for (const auto runtime : runtimes) {
        for (const auto& sample : samples) {
            ::setenv("KADOKA_TEST_BODY", sample.body.c_str(), 1);
            auto config = base;
            config.runtime = runtime;
            const kadoka::othello::ScriptEvaluator evaluator(config);

            bool accepted = true;
            std::vector<kadoka::othello::ScriptEvaluatorResult> results;
            try {
                results = evaluator.evaluate_batch(cases);
            } catch (const std::runtime_error& error) {
                accepted = false;
                if (sample.accepted) std::cerr << sample.name << ": " << error.what() << '\n';
            }
            if (accepted != sample.accepted) {
                std::cerr << "unexpected outcome for " << sample.name << '\n';
            }
            KADOKA_REQUIRE(accepted == sample.accepted);
            if (sample.accepted) {
                KADOKA_REQUIRE(results.size() == 2);
                KADOKA_REQUIRE(results[0].value_or("score") == 1.5);
                KADOKA_REQUIRE(results[1].value_or("score") == -2.0 || results[1].value_or("score") == 2.0);
            }
        }
    }
    ::unsetenv("KADOKA_TEST_BODY");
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
        test_concurrent_evaluations_do_not_share_temp_files();
        test_timeout_is_loaded_from_config();
        test_config_reader_is_structural();
        test_model_descriptor_reader_is_structural();
        test_process_output_contract_is_strict();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "script evaluator lifecycle tests: OK\n";
    return 0;
#endif
}
