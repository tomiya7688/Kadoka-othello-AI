#include <cstdint>
#include <exception>
#include <iostream>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/obake_kadoka.hpp"
#include "kadoka_othello/package.hpp"
#include "kadoka_othello/package_loader.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 盤面の一覧と手番から、判断の入力を作る
AIInput make_input(const Game& game) {
    return AIInput{&game.board(), game.current_player(), {}};
}

// 組み込み Random の宣言（v1 の形）
AIPackageManifest make_random_manifest() {
    const std::string json = R"({
        "id": "kadoka.random",
        "name": "Random",
        "version": "0.1.0",
        "protocol_version": 1,
        "board_sizes": [8],
        "interface": "native",
        "entry": "builtin:kadoka.random"
    })";
    return parse_ai_manifest(json, ".");
}

// 同じ package から作った別の対局は、互いの乱数を共有しない
void test_random_match_instances_do_not_share_rng() {
    const LoadedAIPackage package = load_ai_package(make_random_manifest());
    const Game game(8);
    const AIInput input = make_input(game);

    const auto first = package.create_match_instance(MatchAIContext{"game-1", "p", 777});
    const AIOutput expected = first->think(input);

    // 別の対局で同じ実体を何度も使っても、後から作る実体の結果は変わらない
    const auto other = package.create_match_instance(MatchAIContext{"game-2", "p", 999});
    for (int i = 0; i < 5; ++i) static_cast<void>(other->think(input));

    const auto second = package.create_match_instance(MatchAIContext{"game-3", "p", 777});
    const AIOutput actual = second->think(input);
    KADOKA_REQUIRE(ai_output_selected_move(expected) == ai_output_selected_move(actual));
    KADOKA_REQUIRE(expected.decision.kind == actual.decision.kind);
}

// Obake の実体は、前の対局の記憶（直前の手）を持ち越さない
void test_obake_match_instance_does_not_carry_memory() {
    const ObakeKadokaConfig config{};
    const Game game(8);
    const AIInput input = make_input(game);

    // 同じ seed の新しい実体を基準にする
    ObakeKadokaAI reference(42, config);
    const AIOutput expected = reference.think(input);

    // 別の実体で何手か打ち、記憶を溜めておく
    ObakeKadokaAI used(42, config);
    for (int i = 0; i < 4; ++i) static_cast<void>(used.think(input));

    // 記憶の溜まった実体とは別に、新しい実体を作れば基準と同じ手になる
    ObakeKadokaAI fresh(42, config);
    const AIOutput actual = fresh.think(input);
    KADOKA_REQUIRE(ai_output_selected_move(expected) == ai_output_selected_move(actual));
}

// 外部プロセスの実体は、対局ごとに別のプロセスとして動き、終了も互いに影響しない
void test_external_match_instances_are_separate_processes(const std::string& helper) {
    const std::string json = R"({
        "id": "kadoka.test_external",
        "name": "Test External",
        "version": "0.1.0",
        "protocol_version": 2,
        "board_sizes": [8],
        "interface": "external_process",
        "entry": ")" + helper + R"(",
        "transport": "persistent",
        "timeout_ms": 5000
    })";
    const LoadedAIPackage package = load_ai_package(parse_ai_manifest(json, "."));
    const Game game(8);
    const AIInput input = make_input(game);

    // 作っただけではプロセスは起動せず、start_game か think で起動する
    const auto first = package.create_match_instance(MatchAIContext{"match-a", "p", 1});
    const auto second = package.create_match_instance(MatchAIContext{"match-b", "p", 2});
    first->start_game(MatchAIContext{"match-a", "p", 1});
    second->start_game(MatchAIContext{"match-b", "p", 2});

    const AIOutput a = first->think(input);
    const AIOutput b = second->think(input);
    KADOKA_REQUIRE(a.decision.kind == AIDecisionKind::Move);
    KADOKA_REQUIRE(b.decision.kind == AIDecisionKind::Move);

    // 片方の対局を終えても、もう片方は続けて打てる
    first->end_game();
    const AIOutput b_again = second->think(input);
    KADOKA_REQUIRE(b_again.decision.kind == AIDecisionKind::Move);
    second->end_game();
}

// 再利用する V2 の外部実体は、end_game の後も同じプロセスで次の対局を打て、結果は対局ごとの実体と同じ（#45）
void test_reusable_external_instance_serves_many_games(const std::string& helper) {
    const std::string json = R"({
        "id": "kadoka.test_external_reuse",
        "name": "Test External Reuse",
        "version": "0.1.0",
        "protocol_version": 2,
        "board_sizes": [8],
        "interface": "external_process",
        "entry": ")" + helper + R"(",
        "transport": "persistent",
        "timeout_ms": 5000
    })";
    const LoadedAIPackage package = load_ai_package(parse_ai_manifest(json, "."));
    const Game game(8);
    const AIInput input = make_input(game);

    // 基準は対局ごとに作り直す実体の結果
    const auto fresh = package.create_match_instance(MatchAIContext{"fresh-1", "p", 1});
    fresh->start_game(MatchAIContext{"fresh-1", "p", 1});
    const AIOutput expected = fresh->think(input);
    fresh->end_game();
    KADOKA_REQUIRE(expected.decision.kind == AIDecisionKind::Move);

    // 同じ実体を3対局使い回す。各対局の終わりに end_game を送り、次の対局で game_id を変える
    const auto reused = package.create_match_instance(MatchAIContext{"reuse-0", "p", 1, true});
    for (int i = 1; i <= 3; ++i) {
        const MatchAIContext context{"reuse-" + std::to_string(i), "p", 1, true};
        reused->start_game(context);
        const AIOutput actual = reused->think(input);
        KADOKA_REQUIRE(actual.decision.kind == AIDecisionKind::Move);
        KADOKA_REQUIRE(ai_output_selected_move(actual) == ai_output_selected_move(expected));
        reused->end_game();
    }
}

}  // namespace

int main(int argc, char** argv) {
    try {
        KADOKA_REQUIRE(argc >= 2);
        test_random_match_instances_do_not_share_rng();
        test_obake_match_instance_does_not_carry_memory();
        test_external_match_instances_are_separate_processes(argv[1]);
        test_reusable_external_instance_serves_many_games(argv[1]);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "package factory tests: OK\n";
    return 0;
}
