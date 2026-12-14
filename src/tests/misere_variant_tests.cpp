#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/rules.hpp"
#include "misere/learner.hpp"
#include "misere/runtime.hpp"
#include "misere/selfplay.hpp"
#include "misere/strength.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::misere;

namespace {

const RulesetIdentity kMisere{GameVariant::Misere, 1};
const RulesetIdentity kStandard{GameVariant::Standard, 1};

// 盤面の石数（自分）を数える
std::size_t own_discs(const Board& board, Player side) {
    return board.count(to_cell(side));
}

// #318: 規則の識別子はリセットしても保持され、標準規則の対局には影響しない
void test_variant_identity_and_standard_isolation() {
    Game standard(8, kStandard);
    Game misere(8, kMisere);
    KADOKA_REQUIRE(standard.ruleset().variant == GameVariant::Standard);
    KADOKA_REQUIRE(misere.ruleset().variant == GameVariant::Misere);

    // 同じ初手で、盤面・合法手は規則に依らず同じ（合法手と反転は共有する）
    KADOKA_REQUIRE(standard.legal_moves() == misere.legal_moves());
    const Position first = standard.legal_moves().front();
    KADOKA_REQUIRE(standard.play(first));
    KADOKA_REQUIRE(misere.play(first));
    for (std::size_t r = 0; r < 8; ++r) {
        for (std::size_t c = 0; c < 8; ++c) {
            KADOKA_REQUIRE(standard.board().at(Position{r, c}) == misere.board().at(Position{r, c}));
        }
    }

    misere.reset();
    KADOKA_REQUIRE(misere.ruleset().variant == GameVariant::Misere);
    KADOKA_REQUIRE(standard.ruleset().variant == GameVariant::Standard);
}

// #318: 終局の勝者は規則の種類で変わり、標準規則の結果は従来どおり石数の多い側
void test_standard_winner_unchanged() {
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        const MisereGameRecord record = play_misere_game(8, seed, SelfPlayPolicy::Random, SelfPlayPolicy::Random);
        // 同じ盤面を標準規則で採点すると、石数の多い側が勝つ
        const Winner standard_winner = decide_winner(record.result.black_discs, record.result.white_discs, GameVariant::Standard);
        if (record.result.black_discs == record.result.white_discs) {
            KADOKA_REQUIRE(standard_winner == Winner::Draw);
        } else {
            KADOKA_REQUIRE(standard_winner == (record.result.black_discs > record.result.white_discs ? Winner::Black : Winner::White));
        }
    }
}

// #318 / #324: パスと連続パスの扱い。パスは手番を進め、両者に手が無ければ終局する
void test_pass_and_double_pass_events() {
    std::size_t total_passes = 0;
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
        Game game(8, kMisere);
        std::size_t passes = 0;
        std::size_t terminal_events = 0;
        const GameEventListenerId listener_id = game.add_event_listener([&](const GameEvent& event) {
            if (event.type == GameEventType::Pass) ++passes;
            if (event.type == GameEventType::Terminal) {
                ++terminal_events;
                KADOKA_REQUIRE(event.terminal_result.has_value());
            }
        });
        KADOKA_REQUIRE(listener_id != 0);

        // 決定的な手選び（seed で先頭からずらす）で終局まで進める
        std::size_t guard = 0;
        while (game.status() == GameStatus::Playing) {
            KADOKA_REQUIRE(++guard < 1000);
            const auto moves = game.legal_moves();
            if (moves.empty()) {
                KADOKA_REQUIRE(game.pass());
            } else {
                KADOKA_REQUIRE(game.play(moves[(seed + guard) % moves.size()]));
            }
        }
        KADOKA_REQUIRE(terminal_events == 1);
        KADOKA_REQUIRE(!game.can_pass());
        total_passes += passes;
    }
    KADOKA_REQUIRE(total_passes > 0);
}

// #318 / #324: 引き分けは同数のときだけ（規則によらず Draw）
void test_draw_is_equal_discs_only() {
    bool found_draw = false;
    for (std::uint64_t seed = 1; seed <= 600 && !found_draw; ++seed) {
        const MisereGameRecord record = play_misere_game(6, seed, SelfPlayPolicy::Random, SelfPlayPolicy::Random);
        if (record.result.black_discs == record.result.white_discs) {
            KADOKA_REQUIRE(record.result.winner == Winner::Draw);
            found_draw = true;
        } else {
            KADOKA_REQUIRE(record.result.winner != Winner::Draw);
        }
    }
    KADOKA_REQUIRE(found_draw);
    KADOKA_REQUIRE(decide_winner(5, 5, GameVariant::Misere) == Winner::Draw);
}

// #324: 標準と負けオセロで、同じ局面に対する最善手が違う（石数の多い手と少ない手）
void test_standard_and_misere_moves_differ() {
    bool differs = false;
    for (std::uint64_t seed = 1; seed <= 100 && !differs; ++seed) {
        const MisereGameRecord record = play_misere_game(8, seed, SelfPlayPolicy::Random, SelfPlayPolicy::Random);
        for (const auto& position : record.positions) {
            if (position.pass_forced) continue;
            Board board(8);
            for (std::size_t r = 0; r < 8; ++r) {
                for (std::size_t c = 0; c < 8; ++c) board.set(Position{r, c}, position.cells[r * 8 + c]);
            }
            const auto moves = rules::legal_moves(board, position.side_to_move);
            if (moves.size() < 2) continue;

            // 標準は自分の石が最も多くなる手、負けオセロは最も少なくなる手
            Position standard_best = moves.front();
            Position misere_best = moves.front();
            std::size_t most = 0;
            std::size_t least = std::numeric_limits<std::size_t>::max();
            for (const Position move : moves) {
                Board child = board;
                rules::apply_move(child, move, position.side_to_move);
                const std::size_t count = own_discs(child, position.side_to_move);
                if (count > most) { most = count; standard_best = move; }
                if (count < least) { least = count; misere_best = move; }
            }
            if (!(standard_best == misere_best)) {
                differs = true;
                break;
            }
        }
    }
    KADOKA_REQUIRE(differs);
}

// #324: 同じ seed・同じモデルで対局を再生すると、手順も結果も同じ（モデル読込と seed の再現）
void test_model_load_and_seed_replay() {
    const auto games = generate_misere_games(SelfPlayConfig{6, 6, 71, SelfPlayPolicy::Random, SelfPlayPolicy::Random});
    const LearnedEvaluator trained = solve_ridge(accumulate_training_games(TrainingCheckpoint{}, games));
    const LearnedEvaluator loaded = evaluator_from_json(evaluator_to_json(trained));

    const auto replay = [&loaded]() {
        const MisereRuntime runtime(RuntimeConfig{SearchOptions{1, 0, std::chrono::milliseconds(0)}, 0.5, 13}, loaded);
        Game game(6, kMisere);
        std::size_t guard = 0;
        while (game.status() == GameStatus::Playing) {
            KADOKA_REQUIRE(++guard < 1000);
            if (game.legal_moves().empty()) {
                KADOKA_REQUIRE(game.pass());
                continue;
            }
            const RuntimeDecision decision = runtime.choose_move(game.board(), game.current_player());
            KADOKA_REQUIRE(decision.move.has_value());
            KADOKA_REQUIRE(game.play(*decision.move));
        }
        return game.history();
    };

    const auto first = replay();
    const auto second = replay();
    KADOKA_REQUIRE(first.size() == second.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        KADOKA_REQUIRE(first[i].player == second[i].player);
        KADOKA_REQUIRE(first[i].position == second[i].position);
    }
}

}  // namespace

int main() {
    try {
        test_variant_identity_and_standard_isolation();
        test_standard_winner_unchanged();
        test_pass_and_double_pass_events();
        test_draw_is_equal_discs_only();
        test_standard_and_misere_moves_differ();
        test_model_load_and_seed_replay();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "misere variant tests: OK\n";
    return 0;
}
