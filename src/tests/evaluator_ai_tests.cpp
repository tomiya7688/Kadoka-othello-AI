#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>

#include "kadoka_othello/evaluator_ai.hpp"
#include "kadoka_othello/game.hpp"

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

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) throw std::runtime_error("test requires the script evaluator module path");
        test_think_and_inspect_agree(argv[1]);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "evaluator ai tests: OK\n";
    return 0;
}
