#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/evaluator_ai.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/script_evaluator.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// think() と inspect() が同じ手を選び、inspect() だけが候補を持つことを確認する（#450）
void test_think_and_inspect_agree(const char* module_path) {
    ScriptEvaluatorConfig config;
    config.runtime = ScriptEvaluatorRuntime::NativeInProcess;
    config.entry_path = module_path;
    EvaluatorAI ai("test.evaluator", ScriptEvaluator(config));

    Game game(8);
    const AIInput input{&game.board(), game.current_player(), {}, game.ruleset()};
    const std::vector<Position> legal = game.legal_moves();
    KADOKA_REQUIRE(!legal.empty());

    // 評価が最大の候補（id が 0）が選ばれる
    const AIOutput thought = ai.think(input);
    KADOKA_REQUIRE(thought.decision.kind == AIDecisionKind::Move);
    KADOKA_REQUIRE(ai_output_selected_move(thought) == std::optional<Position>(legal.front()));

    const AIInspection inspection = ai.inspect(input);
    KADOKA_REQUIRE(ai_output_selected_move(inspection.output) == std::optional<Position>(legal.front()));
    KADOKA_REQUIRE(inspection.candidates.size() == legal.size());
}

/*
{
  "責務": { "expect_rejected": "関数が std::runtime_error で拒否されることを確かめる（#52）" },
  "処理": ["関数を呼ぶ", "runtime_error が投げられなければテストを失敗させる"],
  "引数": { "fn": "拒否されるはずの処理", "label": "失敗時に表示する説明" },
  "エラー": "拒否されなかった場合は std::runtime_error を投げる",
  "副作用": "なし"
}
*/
template <typename Fn>
void expect_rejected(Fn&& fn, const std::string& label) {
    try {
        fn();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("expected rejection: " + label);
}

/*
{
  "責務": { "write_process_fault_script": "結果の種類を決めた sh 評価器を一時ディレクトリに書く（#52）" },
  "処理": ["入力の case 行ごとに、mode に応じた value 行を出力へ書く", "実行可能な権限を付ける"],
  "引数": { "mode": "nan・inf・duplicate・missing・ok のどれか" },
  "戻り値": { "std::filesystem::path": "書いたスクリプトのパス" },
  "エラー": "書き込みに失敗すると std::runtime_error を投げる",
  "副作用": "一時ディレクトリにファイルを作り、実行権限を付ける"
}
*/
std::filesystem::path write_process_fault_script(const std::string& mode) {
    namespace fs = std::filesystem;
    std::string body;
    if (mode == "nan") body = "print \"value score nan\";";
    else if (mode == "inf") body = "print \"value score inf\";";
    else if (mode == "duplicate") body = "print \"value score 1\"; print \"value score 2\";";
    else if (mode == "missing") body = "print \"value policy 0.5\";";
    else if (mode == "ok") body = "print \"value score 1\";";
    else throw std::runtime_error("unknown fault mode: " + mode);

    const fs::path path = kadoka::othello::test::temp_root() / ("kadoka_eval_fault_" + mode + ".sh");
    {
        std::ofstream out(path);
        if (!out) throw std::runtime_error("failed to create fault script");
        out << "#!/bin/sh\n"
            << "input=\"\"; output=\"\"\n"
            << "while [ $# -gt 0 ]; do\n"
            << "  case \"$1\" in\n"
            << "    --kadoka-eval-input) input=\"$2\"; shift ;;\n"
            << "    --kadoka-eval-output) output=\"$2\"; shift ;;\n"
            << "  esac\n"
            << "  shift\n"
            << "done\n"
            << "awk '/^case /{print \"result \" $2; " << body << " print \"end\"}' \"$input\" > \"$output\"\n";
    }
    fs::permissions(
        path,
        fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
            fs::perms::others_read | fs::perms::others_exec,
        fs::perm_options::replace);
    return path;
}

// native in-process の sink と結果検証が、不正な数値と重複 key を拒否することを確認する（#52）
void test_native_in_process_rejects_invalid_results(const char* module_path) {
    ScriptEvaluatorConfig config;
    config.runtime = ScriptEvaluatorRuntime::NativeInProcess;
    config.entry_path = module_path;
    const ScriptEvaluator evaluator(config);

    for (const std::string mode : {"nan", "inf", "duplicate"}) {
        const std::vector<ScriptEvaluatorCase> cases{{0, {{"fault:" + mode, 0.0}}}};
        expect_rejected([&] { evaluator.evaluate_batch(cases); }, "native " + mode);
    }

    const std::vector<ScriptEvaluatorCase> normal{{0, {{"feature", 1.0}}}};
    KADOKA_REQUIRE(evaluator.evaluate_batch(normal).size() == 1);
}

// process 経路も同じ契約で不正な数値と重複 key を拒否することを確認する（#52）
void test_process_rejects_invalid_results() {
    for (const std::string mode : {"nan", "inf", "duplicate"}) {
        ScriptEvaluatorConfig config;
        config.runtime = ScriptEvaluatorRuntime::NativeProcess;
        config.entry_path = write_process_fault_script(mode).string();
        const ScriptEvaluator evaluator(config);
        const std::vector<ScriptEvaluatorCase> cases{{0, {{"feature", 1.0}}}};
        expect_rejected([&] { evaluator.evaluate_batch(cases); }, "process " + mode);
    }

    ScriptEvaluatorConfig ok_config;
    ok_config.runtime = ScriptEvaluatorRuntime::NativeProcess;
    ok_config.entry_path = write_process_fault_script("ok").string();
    const ScriptEvaluator ok_evaluator(ok_config);
    const std::vector<ScriptEvaluatorCase> cases{{0, {{"feature", 1.0}}}};
    KADOKA_REQUIRE(ok_evaluator.evaluate_batch(cases).size() == 1);
}

// EvaluatorAI は候補ごとに score を必ず1つ要求し、欠落を拒否することを確認する（#52）
void test_evaluator_ai_requires_exactly_one_score() {
    ScriptEvaluatorConfig config;
    config.runtime = ScriptEvaluatorRuntime::NativeProcess;
    config.entry_path = write_process_fault_script("missing").string();
    EvaluatorAI missing_ai("test.evaluator", ScriptEvaluator(config));

    Game game(8);
    const AIInput input{&game.board(), game.current_player(), {}, game.ruleset()};
    expect_rejected([&] { missing_ai.inspect(input); }, "evaluator AI missing score");

    ScriptEvaluatorConfig ok_config;
    ok_config.runtime = ScriptEvaluatorRuntime::NativeProcess;
    ok_config.entry_path = write_process_fault_script("ok").string();
    EvaluatorAI ok_ai("test.evaluator", ScriptEvaluator(ok_config));
    KADOKA_REQUIRE(ok_ai.think(input).decision.kind == AIDecisionKind::Move);
}

// think() は inspect() と同じ手を選び、同じ局面で何度呼んでも同じ手を返すことを確認する（#44）。
// 途中の局面を複数用意し、think の省略（候補・診断を作らない経路）が手の選択を変えないことを確かめる
void test_think_matches_inspect_over_positions(const char* module_path) {
    ScriptEvaluatorConfig config;
    config.runtime = ScriptEvaluatorRuntime::NativeInProcess;
    config.entry_path = module_path;
    EvaluatorAI ai("test.evaluator", ScriptEvaluator(config));

    Game game(8);
    for (int step = 0; step < 12 && !game.legal_moves().empty(); ++step) {
        const AIInput input{&game.board(), game.current_player(), {}, game.ruleset()};
        const AIOutput first = ai.think(input);
        const AIOutput second = ai.think(input);
        const AIInspection inspection = ai.inspect(input);
        KADOKA_REQUIRE(ai_output_selected_move(first) == ai_output_selected_move(inspection.output));
        KADOKA_REQUIRE(ai_output_selected_move(second) == ai_output_selected_move(inspection.output));
        KADOKA_REQUIRE(inspection.candidates.size() == game.legal_moves().size());
        KADOKA_REQUIRE(!inspection.diagnostics.empty());

        const std::optional<Position> chosen = ai_output_selected_move(first);
        KADOKA_REQUIRE(chosen.has_value());
        KADOKA_REQUIRE(game.play(*chosen));
    }
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) throw std::runtime_error("test requires the script evaluator module path");
        test_think_and_inspect_agree(argv[1]);
        test_think_matches_inspect_over_positions(argv[1]);
        test_native_in_process_rejects_invalid_results(argv[1]);
        test_process_rejects_invalid_results();
        test_evaluator_ai_requires_exactly_one_score();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "evaluator ai tests: OK\n";
    return 0;
}
