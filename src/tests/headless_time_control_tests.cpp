#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <sstream>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/headless.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

using Clock = SearchDeadline::Clock;

// 共有の fake clock。AI が思考するたびに指定の時間だけ進める
struct FakeClock {
    std::int64_t now_ms{0};
    Clock::time_point read() const { return Clock::time_point(std::chrono::milliseconds(now_ms)); }
};

// 思考時間の分だけ fake clock を進め、固定シードの RandomAI へ手を委譲する AI
class SlowAI final : public IAIEngine {
public:
    SlowAI(FakeClock& clock, std::int64_t think_ms) : clock_(clock), think_ms_(think_ms) {}
    std::string id() const override { return "slow"; }
    AIOutput think(const AIInput& input) override {
        clock_.now_ms += think_ms_;
        ++calls;
        if (input.time_control) last_remaining = input.time_control->remaining_ms;
        // 手の選択は RandomAI（固定シード）へ委譲する
        return inner_.think(input);
    }
    int calls{0};
    std::optional<std::uint64_t> last_remaining;
private:
    FakeClock& clock_;
    std::int64_t think_ms_;
    RandomAI inner_{7};
};

HeadlessConfig make_config(FakeClock& clock, TimeControl control) {
    HeadlessConfig config;
    config.time_control = control;
    config.clock = [&clock]() { return clock.read(); };
    config.record_game_id = "test-game";
    return config;
}

// loss: 超過で時間切れの負けになり、記録に ai_timeout が出る
void test_loss() {
    FakeClock clock;
    SlowAI black(clock, 100), white(clock, 1);
    auto config = make_config(clock, make_time_control(50, std::nullopt, TimeoutPolicy::Loss));
    std::ostringstream board, aux;
    const auto summary = run_games(config, {&black}, {&white}, nullptr, &board, &aux);
    KADOKA_REQUIRE(summary.timeouts == 1 && summary.forfeits == 1);
    KADOKA_REQUIRE(summary.white_wins == 1 && summary.black_wins == 0);
    KADOKA_REQUIRE(aux.str().find("ai_timeout") != std::string::npos);
    KADOKA_REQUIRE(black.calls == 1 && white.calls == 0);
}

// auto_move: 超過した手が盤のマス順で最小の合法手になり、対局が最後まで続く。同じ入力で結果が同じ
void test_auto_move() {
    const Game fresh(8);
    auto moves = fresh.legal_moves();
    Position smallest = moves.front();
    for (auto p : moves) {
        if (p.row < smallest.row || (p.row == smallest.row && p.col < smallest.col)) smallest = p;
    }
    Game game(8);
    TimeoutVerdict verdict;
    verdict.exceeded = true;
    verdict.policy = TimeoutPolicy::AutoMove;
    KADOKA_REQUIRE(apply_timeout_verdict(game, verdict) == TimeoutOutcome::AutoMoved);
    KADOKA_REQUIRE(game.board().at(smallest) != Cell::Empty);

    auto run = [] {
        FakeClock clock;
        SlowAI black(clock, 100), white(clock, 100);
        auto config = make_config(clock, make_time_control(50, std::nullopt, TimeoutPolicy::AutoMove));
        std::ostringstream board, aux;
        const auto summary = run_games(config, {&black}, {&white}, nullptr, &board, &aux);
        KADOKA_REQUIRE(summary.games == 1 && summary.forfeits == 0 && summary.timeouts == 0);
        KADOKA_REQUIRE(summary.black_wins + summary.white_wins + summary.draws == 1);
        return board.str();
    };
    KADOKA_REQUIRE(run() == run());
}

// パスの局面: 合法手が無い時の auto_move はパスになり、loss は何も打たない
void test_pass_and_loss_apply() {
    Game game(4);
    TimeoutVerdict verdict;
    verdict.exceeded = true;
    verdict.policy = TimeoutPolicy::Loss;
    const auto ply = game.ply();
    KADOKA_REQUIRE(apply_timeout_verdict(game, verdict) == TimeoutOutcome::Forfeit);
    KADOKA_REQUIRE(game.ply() == ply);
    verdict.exceeded = false;
    KADOKA_REQUIRE(apply_timeout_verdict(game, verdict) == TimeoutOutcome::NotExceeded);

    // 合法手を全て消費して合法手が無い局面を探す（ランダム対局で最初のパス局面まで進める）
    Game g(8);
    RandomAI ai(3);
    while (g.status() == GameStatus::Playing && !g.can_pass()) {
        const AIInput in{&g.board(), g.current_player(), {}, g.ruleset()};
        KADOKA_REQUIRE(try_apply_decision(g, ai.think(in).decision));
    }
    if (g.status() == GameStatus::Playing) {
        verdict.exceeded = true;
        verdict.policy = TimeoutPolicy::AutoMove;
        KADOKA_REQUIRE(apply_timeout_verdict(g, verdict) == TimeoutOutcome::AutoPassed);
    }
}

// 持ち時間制: 使った分だけ引かれ、使い切った後の次の手が超過になる。相手の手番は消費しない
void test_bank() {
    FakeClock clock;
    SlowAI black(clock, 40), white(clock, 10);
    auto config = make_config(clock, make_time_control(std::nullopt, 100, TimeoutPolicy::Loss));
    std::ostringstream board, aux;
    const auto summary = run_games(config, {&black}, {&white}, nullptr, &board, &aux);
    // 黒は 40ms ずつ。3手目（累計 120ms）で超過。白は 10ms ずつで余裕がある
    KADOKA_REQUIRE(summary.timeouts == 1 && summary.white_wins == 1);
    KADOKA_REQUIRE(black.calls == 3);
    KADOKA_REQUIRE(white.calls == 2);
    // 黒の3手目に渡った残りは 100-80=20。白の残りは相手の時間で減らない
    KADOKA_REQUIRE(black.last_remaining && *black.last_remaining == 20);
    KADOKA_REQUIRE(white.last_remaining && *white.last_remaining == 100 - 10);

    // ちょうど使い切ると、次の手番は経過 0 でも超過
    FakeClock c2;
    SlowAI b2(c2, 50), w2(c2, 0);
    auto cfg2 = make_config(c2, make_time_control(std::nullopt, 100, TimeoutPolicy::Loss));
    const auto s2 = run_games(cfg2, {&b2}, {&w2}, nullptr, nullptr, nullptr);
    KADOKA_REQUIRE(s2.timeouts == 1 && b2.calls == 2);
}

// 無制限: 時計が遅くても超過せず、既定の設定と結果が同じ
void test_unlimited() {
    auto run = [](bool with_clock) {
        FakeClock clock;
        SlowAI black(clock, 1000000), white(clock, 1000000);
        HeadlessConfig config;
        config.record_game_id = "test-game";
        if (with_clock) config.clock = [&clock]() { return clock.read(); };
        std::ostringstream board, aux;
        const auto summary = run_games(config, {&black}, {&white}, nullptr, &board, &aux);
        KADOKA_REQUIRE(summary.forfeits == 0 && summary.timeouts == 0);
        KADOKA_REQUIRE(!black.last_remaining);
        return board.str() + aux.str();
    };
    KADOKA_REQUIRE(run(false) == run(true));
}

}  // namespace

int main() {
    try {
        test_loss();
        test_auto_move();
        test_pass_and_loss_apply();
        test_bank();
        test_unlimited();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
