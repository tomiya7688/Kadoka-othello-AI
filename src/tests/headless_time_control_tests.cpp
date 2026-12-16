#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/game_record.hpp"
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
    // loss の記録にも auto_move の項目は増えない
    KADOKA_REQUIRE(aux.str().find("auto_move") == std::string::npos);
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

    // 記録: 自動の手には auto_move が付き、読み込みでも保たれる。通常の手には付かない
    {
        FakeClock clock;
        // 黒だけが遅く、白は制限内。黒の手は自動、白の手は通常
        SlowAI black(clock, 100), white(clock, 1);
        auto config = make_config(clock, make_time_control(50, std::nullopt, TimeoutPolicy::AutoMove));
        std::ostringstream board, aux;
        run_games(config, {&black}, {&white}, nullptr, &board, &aux);
        std::istringstream board_in(board.str()), aux_in(aux.str());
        const GameRecord record = read_game_record_jsonl(board_in, aux_in);
        KADOKA_REQUIRE(validate_game_record(record));
        std::size_t autos = 0, normals = 0;
        for (const auto& event : record.aux_events) {
            if (!is_move_event_type(event.event_type)) {
                KADOKA_REQUIRE(!event.auto_move);
                continue;
            }
            KADOKA_REQUIRE(event.auto_move == (event.actor == Player::Black));
            (event.auto_move ? autos : normals)++;
        }
        KADOKA_REQUIRE(autos > 0 && normals > 0);
        // 書き出しは自動の手の行にだけ項目を持つ
        std::size_t lines_with_flag = 0;
        std::istringstream lines(aux.str());
        for (std::string line; std::getline(lines, line);) {
            if (line.find("\"auto_move\"") != std::string::npos) ++lines_with_flag;
        }
        KADOKA_REQUIRE(lines_with_flag == autos);
    }
}

// 読み込み: 項目なしの既存の記録も、auto_move 付きの記録も読める。不正な値は拒否する
void test_auto_move_parse() {
    const std::string base =
        "{\"schema\":\"kadoka.game_aux\",\"version\":1,\"game_id\":\"g\",\"ply\":1,\"event_index\":0,"
        "\"event_type\":\"accepted_move\",\"actor\":\"black\",\"action\":{\"type\":\"move\",\"row\":2,\"col\":3},"
        "\"result\":{\"status\":\"accepted\",\"reason\":null},\"terminal\":null";
    const auto old_record = parse_game_aux_record_json(base + "}");
    KADOKA_REQUIRE(!old_record.auto_move);
    KADOKA_REQUIRE(game_aux_record_to_json(old_record).find("auto_move") == std::string::npos);
    const auto auto_record = parse_game_aux_record_json(base + ",\"auto_move\":true}");
    KADOKA_REQUIRE(auto_record.auto_move);
    const std::string written = game_aux_record_to_json(auto_record);
    const std::string tail = ",\"auto_move\":true}";
    KADOKA_REQUIRE(written.size() > tail.size() && written.compare(written.size() - tail.size(), tail.size(), tail) == 0);
    KADOKA_REQUIRE(parse_game_aux_record_json(written).auto_move);
    KADOKA_REQUIRE(!parse_game_aux_record_json(base + ",\"auto_move\":false}").auto_move);
    bool rejected = false;
    try {
        parse_game_aux_record_json(base + ",\"auto_move\":1}");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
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
        // 無制限の記録には auto_move の項目が1つも増えない
        KADOKA_REQUIRE(aux.str().find("auto_move") == std::string::npos);
        return board.str() + aux.str();
    };
    KADOKA_REQUIRE(run(false) == run(true));
}

// 対局者ごとの時間制御: 黒だけにマニフェスト由来の一手時間制を付けると、黒だけが超過の扱いを受ける
void test_per_player_black_only() {
    FakeClock clock;
    SlowAI black(clock, 100), white(clock, 100);
    HeadlessConfig config;
    config.clock = [&clock]() { return clock.read(); };
    config.record_game_id = "test-game";
    config.black_time_control = make_time_control(50, std::nullopt, TimeoutPolicy::Loss);
    std::ostringstream board, aux;
    const auto summary = run_games(config, {&black}, {&white}, nullptr, &board, &aux);
    // 黒の最初の手で超過し、白は一度も呼ばれない
    KADOKA_REQUIRE(summary.timeouts == 1 && summary.white_wins == 1);
    KADOKA_REQUIRE(black.calls == 1 && white.calls == 0);

    // 白だけに付けると、黒は制限なしで指し、白が超過する
    FakeClock clock2;
    SlowAI black2(clock2, 100), white2(clock2, 100);
    HeadlessConfig config2;
    config2.clock = [&clock2]() { return clock2.read(); };
    config2.white_time_control = make_time_control(50, std::nullopt, TimeoutPolicy::Loss);
    const auto summary2 = run_games(config2, {&black2}, {&white2}, nullptr, nullptr, nullptr);
    KADOKA_REQUIRE(summary2.timeouts == 1 && summary2.black_wins == 1);
    KADOKA_REQUIRE(black2.calls == 1 && white2.calls == 1);
    // 無制限の黒には時間制御の入力を渡さない
    KADOKA_REQUIRE(!black2.last_remaining.has_value());
}

// 対局者ごとの持ち時間は別々に持つ: 黒だけの持ち時間が減り、白の持ち時間は別に数える
void test_per_player_bank_is_separate() {
    FakeClock clock;
    SlowAI black(clock, 30), white(clock, 10);
    HeadlessConfig config;
    config.clock = [&clock]() { return clock.read(); };
    config.black_time_control = make_time_control(std::nullopt, 100, TimeoutPolicy::Loss);
    config.white_time_control = make_time_control(std::nullopt, 100, TimeoutPolicy::Loss);
    const auto summary = run_games(config, {&black}, {&white}, nullptr, nullptr, nullptr);
    // 黒は 30ms ずつ使い 4 手目で使い切る。白は 10ms ずつなので超過しない
    KADOKA_REQUIRE(summary.timeouts == 1 && summary.white_wins == 1);
    KADOKA_REQUIRE(black.calls == 4 && white.calls == 3);
}

// 共通の time_control だけを指定した時（CLI 指定の形）は、両対局者に同じ値が適用される
void test_shared_control_applies_to_both() {
    FakeClock clock;
    SlowAI black(clock, 1), white(clock, 100);
    auto config = make_config(clock, make_time_control(50, std::nullopt, TimeoutPolicy::Loss));
    const auto summary = run_games(config, {&black}, {&white}, nullptr, nullptr, nullptr);
    KADOKA_REQUIRE(summary.timeouts == 1 && summary.black_wins == 1);
    KADOKA_REQUIRE(white.calls == 1);
}

// 対局者別の指定が無く無制限なら、時計を読まず従来と同じ結果になる（両方未指定）
void test_per_player_absent_is_unlimited() {
    FakeClock clock;
    SlowAI black(clock, 100000), white(clock, 100000);
    HeadlessConfig config;
    config.clock = [&clock]() { return clock.read(); };
    const auto summary = run_games(config, {&black}, {&white}, nullptr, nullptr, nullptr);
    KADOKA_REQUIRE(summary.timeouts == 0 && summary.forfeits == 0);
}

// 優先順位: CLI 指定があれば対局者別の指定は使わず両者に共通の値が適用され、無ければマニフェストの値が各自に付く
void test_cli_overrides_manifest() {
    const TimeControl strict = make_time_control(50, std::nullopt, TimeoutPolicy::Loss);
    const TimeControl other = make_time_control(std::nullopt, 9999, TimeoutPolicy::AutoMove);
    HeadlessConfig cli;
    cli.time_control = strict;
    apply_manifest_time_controls(cli, true, other, std::nullopt);
    KADOKA_REQUIRE(!cli.black_time_control && !cli.white_time_control);
    KADOKA_REQUIRE(cli.time_control.mode == TimeControlMode::PerMove);

    HeadlessConfig manifest;
    apply_manifest_time_controls(manifest, false, other, std::nullopt);
    KADOKA_REQUIRE(manifest.black_time_control && manifest.black_time_control->mode == TimeControlMode::Bank);
    KADOKA_REQUIRE(!manifest.white_time_control);

    // CLI 指定が勝つ対局: 黒のマニフェストが無制限同然でも、CLI の一手 50ms が黒に適用される
    FakeClock clock;
    SlowAI black(clock, 100), white(clock, 1);
    HeadlessConfig config;
    config.clock = [&clock]() { return clock.read(); };
    config.time_control = strict;
    apply_manifest_time_controls(config, true, make_time_control(std::nullopt, 1000000), std::nullopt);
    const auto summary = run_games(config, {&black}, {&white}, nullptr, nullptr, nullptr);
    KADOKA_REQUIRE(summary.timeouts == 1 && summary.white_wins == 1 && black.calls == 1);
}

}  // namespace

int main() {
    try {
        test_loss();
        test_auto_move();
        test_auto_move_parse();
        test_pass_and_loss_apply();
        test_bank();
        test_unlimited();
        test_per_player_black_only();
        test_per_player_bank_is_separate();
        test_shared_control_applies_to_both();
        test_per_player_absent_is_unlimited();
        test_cli_overrides_manifest();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
