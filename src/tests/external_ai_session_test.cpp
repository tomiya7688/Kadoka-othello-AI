#include "kadoka_othello/external_ai_session.hpp"

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/game.hpp"
#include "kadoka_othello/state.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "make_config": "helper を起動する既定の設定を作る。時間を検査するケースは response_timeout を明示する" },
  "引数": {
    "executable": "helper の実行ファイル",
    "mode": "helper の動作モード（空なら既定）"
  },
  "戻り値": { "ExternalAISessionConfig": "既定の設定。応答の上限は 3 秒" },
  "補足": [
    "既定の上限は 500ms だと、起動の遅い Windows の CI で通常の応答まで時間切れになるため 3 秒にした（#502）",
    "時間切れを狙うケースは、この既定に頼らず response_timeout を明示する"
  ]
}
*/
ExternalAISessionConfig make_config(
    const std::string& executable,
    const std::string& mode = {}) {
    ExternalAISessionConfig config;
    config.executable = executable;
    config.arguments.push_back("--kadoka-session");
    if (!mode.empty()) config.arguments.push_back("--mode=" + mode);
    config.response_timeout = std::chrono::milliseconds(3000);
    return config;
}

std::string diagnostic_value(const AIInspection& inspection, const std::string& key) {
    for (const auto& diagnostic : inspection.diagnostics) {
        if (diagnostic.key == key) return diagnostic.value;
    }
    return {};
}

bool is_legal(const Position move, const std::vector<Position>& legal_moves) {
    for (const Position legal : legal_moves) {
        if (legal == move) return true;
    }
    return false;
}

AIInput input_for(const Game& game) {
    return AIInput{&game.board(), game.current_player(), {}};
}

}  // namespace

/*
{
  "責務": { "run_external_ai_session_tests": "外部 AI session の検査を順に実行し、失敗があれば例外で伝える" },
  "引数": {
    "argc": "引数の数（helper の実行ファイルの指定が必要）",
    "argv": "argv[1] に helper の実行ファイルのパス"
  },
  "戻り値": { "int": "全件が通ったら 0" },
  "エラー": { "std::runtime_error": "検査が一つでも失敗した時（KADOKA_REQUIRE）" },
  "補足": ["main から呼ばれ、例外は main で what() を標準エラーに出してから終了コード 1 にする（Windows で原因を残すため）"]
}
*/
int run_external_ai_session_tests(int argc, char** argv) {
    KADOKA_REQUIRE(argc >= 2);
    const std::string helper = argv[1];

    // 残り時間の決め方と frame の deadline_ms（fake clock）。壁時計は載らない（#454）
    {
        using Clock = SearchDeadline::Clock;
        const Clock::time_point t0{};
        const auto at = [&](int ms) { return t0 + std::chrono::milliseconds(ms); };
        const std::chrono::milliseconds timeout(500);
        SearchDeadline unbounded;
        KADOKA_REQUIRE(external_decision_deadline_ms(timeout, unbounded, at(0)) == timeout);
        SearchDeadline limited;
        limited.deadline = at(300);
        KADOKA_REQUIRE(external_decision_deadline_ms(timeout, limited, at(100)) == std::chrono::milliseconds(200));
        KADOKA_REQUIRE(external_decision_deadline_ms(timeout, limited, at(299)) == std::chrono::milliseconds(1));
        KADOKA_REQUIRE(!external_decision_deadline_ms(timeout, limited, at(300)).has_value());
        KADOKA_REQUIRE(!external_decision_deadline_ms(timeout, limited, at(400)).has_value());
        // response_timeout より長い残り時間は response_timeout に丸める
        limited.deadline = at(10000);
        KADOKA_REQUIRE(external_decision_deadline_ms(timeout, limited, at(0)) == timeout);
        SearchDeadline cancelled;
        cancelled.cancelled = true;
        KADOKA_REQUIRE(!external_decision_deadline_ms(timeout, cancelled, at(0)).has_value());

        Game game(8);
        const std::string frame = build_decision_frame(
            "think", 3, "match-x", std::chrono::milliseconds(200), input_for(game));
        KADOKA_REQUIRE(frame.find("think 3 match-x\ndeadline_ms 200\nstate ") == 0);
    }

    // 期限切れの think は外部 AI へ送らず、Timeout / Cancelled を返す（子プロセスの要求数が増えない）
    {
        Game game(8);
        ExternalAISessionConfig config = make_config(helper);
        config.protocol = ExternalAIProtocolVersion::V2;
        ExternalAISession session(std::move(config));
        session.start_game("match-deadline");
        SearchDeadline expired;
        expired.deadline = SearchDeadline::Clock::time_point{} + std::chrono::milliseconds(10);
        const AIOutput timed_out = session.think_with_deadline(
            input_for(game), expired, SearchDeadline::Clock::time_point{} + std::chrono::milliseconds(10));
        KADOKA_REQUIRE(timed_out.decision.kind == AIDecisionKind::Timeout);
        SearchDeadline cancelled;
        cancelled.cancelled = true;
        KADOKA_REQUIRE(session.think_with_deadline(input_for(game), cancelled).decision.kind == AIDecisionKind::Cancelled);
        // 期限が残っていれば送る。送られていなければ request_count は 1 のはず
        SearchDeadline alive;
        alive.deadline = SearchDeadline::Clock::now() + std::chrono::seconds(10);
        KADOKA_REQUIRE(ai_output_selected_move(session.think_with_deadline(input_for(game), alive)).has_value());
        const AIInspection after = session.inspect(input_for(game));
        KADOKA_REQUIRE(diagnostic_value(after, "request_count") == "2");
    }

    // 応答待ちの上限（#454）: fake の timeout は判断ごとに 2 秒後に応答する。
    // 上限で打ち切られれば 2 秒より十分に早く ExternalAITimeoutError になる
    {
        using Clock = std::chrono::steady_clock;
        const auto wait_limit = std::chrono::milliseconds(1500);
        const auto think_and_time = [&](SearchDeadline deadline, std::chrono::milliseconds response_timeout) {
            Game game(8);
            ExternalAISessionConfig config = make_config(helper, "timeout");
            config.protocol = ExternalAIProtocolVersion::V2;
            config.response_timeout = response_timeout;
            ExternalAISession session(std::move(config));
            session.start_game("match-wait-limit");
            const auto started = Clock::now();
            bool typed_timeout = false;
            try {
                (void)session.think_with_deadline(input_for(game), deadline);
            } catch (const ExternalAITimeoutError&) {
                typed_timeout = true;
            }
            KADOKA_REQUIRE(typed_timeout);
            return Clock::now() - started;
        };

        // 期限の残り（100ms）が response_timeout（5 秒）より短い時は、残り時間で打ち切る
        SearchDeadline short_deadline;
        short_deadline.deadline = SearchDeadline::Clock::now() + std::chrono::milliseconds(100);
        KADOKA_REQUIRE(think_and_time(short_deadline, std::chrono::milliseconds(5000)) < wait_limit);

        // 期限が無い時は response_timeout（100ms）で打ち切る（従来どおり）
        SearchDeadline unbounded;
        KADOKA_REQUIRE(think_and_time(unbounded, std::chrono::milliseconds(100)) < wait_limit);

        // 期限の残り（10 秒）が response_timeout（100ms）より長い時は、response_timeout で打ち切る
        SearchDeadline long_deadline;
        long_deadline.deadline = SearchDeadline::Clock::now() + std::chrono::seconds(10);
        KADOKA_REQUIRE(think_and_time(long_deadline, std::chrono::milliseconds(100)) < wait_limit);
    }

    // 応答全体の合計時間の上限（#454）: fake の drip は1行ごとに 80ms 空けて 30 行を送る（合計 2.4 秒）。
    // 1行の間隔は上限（400ms）より短いので、行ごとに数え直す方式では届いてしまう。
    // 応答全体の締切で打ち切られ、経過時間は上限の 1.5 倍未満に収まる
    {
        using Clock = std::chrono::steady_clock;
        const auto response_limit = std::chrono::milliseconds(400);
        const auto max_elapsed = response_limit + response_limit / 2;
        Game game(8);

        // think（判断の応答）
        {
            ExternalAISessionConfig config = make_config(helper, "drip");
            config.protocol = ExternalAIProtocolVersion::V2;
            config.response_timeout = response_limit;
            ExternalAISession session(std::move(config));
            session.start_game("match-drip-think");
            const auto started = Clock::now();
            bool typed_timeout = false;
            try {
                (void)session.think(input_for(game));
            } catch (const ExternalAITimeoutError&) {
                typed_timeout = true;
            }
            const auto elapsed = Clock::now() - started;
            KADOKA_REQUIRE(typed_timeout);
            KADOKA_REQUIRE(elapsed < max_elapsed);
        }

        // inspect（response_timeout を渡す経路も同じ上限）
        {
            ExternalAISessionConfig config = make_config(helper, "drip");
            config.protocol = ExternalAIProtocolVersion::V2;
            config.response_timeout = response_limit;
            ExternalAISession session(std::move(config));
            session.start_game("match-drip-inspect");
            const auto started = Clock::now();
            bool typed_timeout = false;
            try {
                (void)session.inspect(input_for(game));
            } catch (const ExternalAITimeoutError&) {
                typed_timeout = true;
            }
            const auto elapsed = Clock::now() - started;
            KADOKA_REQUIRE(typed_timeout);
            KADOKA_REQUIRE(elapsed < max_elapsed);
        }
    }

    {
        Game game(8);
        const auto legal_moves = game.legal_moves();
        ExternalAISession session(make_config(helper));

        const AIInspection first = session.inspect(input_for(game));
        const AIInspection second = session.inspect(input_for(game));
        KADOKA_REQUIRE(ai_output_selected_move(first.output).has_value());
        KADOKA_REQUIRE(ai_output_selected_move(second.output).has_value());
        KADOKA_REQUIRE(is_legal(*ai_output_selected_move(first.output), legal_moves));
        KADOKA_REQUIRE(is_legal(*ai_output_selected_move(second.output), legal_moves));
        KADOKA_REQUIRE(diagnostic_value(first, "request_count") == "1");
        KADOKA_REQUIRE(diagnostic_value(second, "request_count") == "2");
        KADOKA_REQUIRE(first.output.metrics.nodes == 1234);
        KADOKA_REQUIRE(first.output.metrics.simulations == 56);
        KADOKA_REQUIRE(first.output.metrics.depth == 7);
        KADOKA_REQUIRE(first.output.metrics.search_effort.has_value());
        KADOKA_REQUIRE(
            *first.output.metrics.search_effort > 1.49 &&
            *first.output.metrics.search_effort < 1.51);
        KADOKA_REQUIRE(first.candidates.size() == 1);
        KADOKA_REQUIRE(first.candidates[0].q.has_value());
        KADOKA_REQUIRE(
            *first.candidates[0].q > 0.54 &&
            *first.candidates[0].q < 0.56);
    }

    {
        Game game(8);
        std::size_t invalid_events = 0;
        static_cast<void>(game.add_event_listener([&invalid_events](const GameEvent& event) {
            if (event.type == GameEventType::InvalidMove) ++invalid_events;
        }));
        ExternalAISession session(make_config(helper, "illegal"));

        const std::string before = snapshot_to_json(make_snapshot(game));
        const std::size_t ply_before = game.ply();
        const AIInspection result = session.inspect(input_for(game));
        KADOKA_REQUIRE(ai_output_selected_move(result.output).has_value());
        KADOKA_REQUIRE(!game.play(*ai_output_selected_move(result.output)));
        const std::string after = snapshot_to_json(make_snapshot(game));
        KADOKA_REQUIRE(before == after);
        KADOKA_REQUIRE(game.ply() == ply_before);
        KADOKA_REQUIRE(invalid_events == 1);
    }

    for (const std::string mode : {"malformed", "exit", "timeout", "badpolicy", "badmetric"}) {
        Game game(8);
        ExternalAISessionConfig config = make_config(helper, mode);
        if (mode == "timeout") {
            config.response_timeout = std::chrono::milliseconds(50);
        }
        ExternalAISession session(std::move(config));
        bool failed = false;
        bool typed_timeout = false;
        bool typed_protocol = false;
        try {
            (void)session.inspect(input_for(game));
        } catch (const ExternalAITimeoutError&) {
            failed = true;
            typed_timeout = true;
        } catch (const ExternalAIProtocolError&) {
            failed = true;
            typed_protocol = true;
        } catch (const std::runtime_error&) {
            failed = true;
        }
        KADOKA_REQUIRE(failed);
        // 時間切れと応答の不正は、それぞれ専用の型で伝わることを確認する（判断結果への変換の入力）
        KADOKA_REQUIRE(typed_timeout == (mode == "timeout"));
        KADOKA_REQUIRE(typed_protocol == (mode == "malformed" || mode == "badpolicy" || mode == "badmetric"));
    }

    // #148: think は候補と診断を集めないが、構文と値の検証は inspect と同じく行う。
    // V1（1回ごとの要求）と V2（persistent）の両方で、不正な応答は think でも専用の型で拒否される
    for (const ExternalAIProtocolVersion protocol : {ExternalAIProtocolVersion::V1, ExternalAIProtocolVersion::V2}) {
        for (const std::string mode : {"malformed", "badpolicy", "badmetric"}) {
            Game game(8);
            ExternalAISessionConfig config = make_config(helper, mode);
            config.protocol = protocol;
            ExternalAISession session(std::move(config));
            if (protocol == ExternalAIProtocolVersion::V2) {
                session.start_game("think-reject-" + mode);
            }
            bool typed_protocol = false;
            try {
                (void)session.think(input_for(game));
            } catch (const ExternalAIProtocolError&) {
                typed_protocol = true;
            }
            KADOKA_REQUIRE(typed_protocol);
        }
    }

    // #148: V2 の think は正常な応答で合法手を返し、同じ局面の inspect と同じ手を選ぶ（候補は inspect だけが持つ）
    {
        Game game(8);
        ExternalAISessionConfig config = make_config(helper);
        config.protocol = ExternalAIProtocolVersion::V2;
        ExternalAISession session(std::move(config));
        session.start_game("think-vs-inspect");
        const AIOutput thought = session.think(input_for(game));
        const AIInspection inspected = session.inspect(input_for(game));
        KADOKA_REQUIRE(ai_output_selected_move(thought) == ai_output_selected_move(inspected.output));
        KADOKA_REQUIRE(inspected.candidates.size() == 1);
        session.end_game();
    }

    // 応答の上限（Issue #34）: 総バイト数・行数・1行の長さは、ちょうどの上限なら成功し、1つ超えると
    // ExternalAIProtocolError にして子プロセスを止める。止めた後の要求は ExternalAIProcessExitError になる
    {
        const std::vector<std::pair<std::string, bool>> cases = {
            {"bytes-exact", true},
            {"bytes-over", false},
            {"lines-exact", true},
            {"lines-over", false},
            {"line-exact", true},
            {"line-over", false},
        };
        for (const auto& [mode, expect_ok] : cases) {
            Game game(8);
            ExternalAISession session(make_config(helper, mode));
            bool protocol_error = false;
            bool limit_message = false;
            try {
                (void)session.inspect(input_for(game));
            } catch (const ExternalAIProtocolError& error) {
                protocol_error = true;
                limit_message = std::string(error.what()).find("limit") != std::string::npos;
            }
            KADOKA_REQUIRE(protocol_error == !expect_ok);
            if (expect_ok) continue;

            KADOKA_REQUIRE(limit_message);
            // 上限超過の後は子プロセスが止まっているので、次の要求は送られずに終了の例外になる
            bool stopped = false;
            try {
                (void)session.inspect(input_for(game));
            } catch (const ExternalAIProcessExitError&) {
                stopped = true;
            }
            KADOKA_REQUIRE(stopped);
        }
    }

    // 応答の形が不正（重複・余剰の項目・不正な数値・範囲外・空の診断）なら、どれも ExternalAIProtocolError にする
    {
        const std::vector<std::string> bad_bodies = {
            "move 2 3|move 2 4",
            "move 2 3 9",
            "move 2 3|pass",
            "move +2 3",
            "move 2 8",
            "move 2.0 3",
            "pass extra",
            "error model_unavailable extra",
            "move 2 3|candidate 2 3 0.5 0.5 0.1 0.2",
            "move 2 3|candidate 2 3 0.5 0.5 nan",
            "move 2 3|candidate 2 3 nan 0.5",
            "move 2 3|candidate 2 3 0.5 inf",
            "move 2 3|candidate 2 3 0.5 0.5 0.1junk",
            "move 2 3|candidate 2 3 0.5",
            "move 2 3|candidate 2 3 0.5 1.5",
            "move 2 3|candidate 2 9 0.5 0.5",
            "move 2 3|diag =1",
            "move 2 3|diag nodes=",
            "move 2 3|diag",
            "move 2 3|diag a=b c",
        };
        for (const std::string& body : bad_bodies) {
            Game game(8);
            ExternalAISessionConfig config = make_config(helper);
            config.arguments.push_back("--kadoka-raw=" + body);
            ExternalAISession session(std::move(config));
            bool protocol_error = false;
            try {
                (void)session.inspect(input_for(game));
            } catch (const ExternalAIProtocolError&) {
                protocol_error = true;
            }
            if (!protocol_error) {
                std::cerr << "accepted malformed response: " << body << '\n';
            }
            KADOKA_REQUIRE(protocol_error);
        }

        // 正しい応答は受理する（q の省略と指定、diag の既知と未知の key）
        Game game(8);
        ExternalAISessionConfig config = make_config(helper);
        config.arguments.push_back("--kadoka-raw=move 2 3|candidate 2 3 0.5 0.5|candidate 2 4 0.1 0.2 0.3|diag nodes=5|diag custom=x");
        ExternalAISession session(std::move(config));
        const AIInspection accepted = session.inspect(input_for(game));
        KADOKA_REQUIRE(accepted.candidates.size() == 2);
        KADOKA_REQUIRE(!accepted.candidates[0].q.has_value());
        KADOKA_REQUIRE(accepted.candidates[1].q.has_value());
        KADOKA_REQUIRE(accepted.output.metrics.nodes == 5);
        KADOKA_REQUIRE(accepted.diagnostics.size() == 2);
    }

    // v2 の応答: pass は判断結果の Pass、error は安定したコードの Error になる
    {
        Game game(8);
        ExternalAISession pass_session(make_config(helper, "pass"));
        const AIInspection passed = pass_session.inspect(input_for(game));
        KADOKA_REQUIRE(passed.output.decision.kind == AIDecisionKind::Pass);
        KADOKA_REQUIRE(!ai_output_selected_move(passed.output).has_value());

        ExternalAISession error_session(make_config(helper, "error"));
        const AIInspection failed = error_session.inspect(input_for(game));
        KADOKA_REQUIRE(failed.output.decision.kind == AIDecisionKind::Error);
        KADOKA_REQUIRE(failed.output.decision.error.has_value());
        KADOKA_REQUIRE(failed.output.decision.error->code == "model_unavailable");
    }

    // V2: start_game の ACK の後に think（判断と標準の計測値）と inspect（候補と診断）を使い分ける
    {
        Game game(8);
        const auto legal_moves = game.legal_moves();
        ExternalAISessionConfig config = make_config(helper);
        config.protocol = ExternalAIProtocolVersion::V2;
        ExternalAISession session(std::move(config));

        bool rejected_before_start = false;
        try {
            (void)session.think(input_for(game));
        } catch (const std::logic_error&) {
            rejected_before_start = true;
        }
        KADOKA_REQUIRE(rejected_before_start);

        session.start_game("match-test-1");
        const AIOutput thought = session.think(input_for(game));
        KADOKA_REQUIRE(ai_output_selected_move(thought).has_value());
        KADOKA_REQUIRE(is_legal(*ai_output_selected_move(thought), legal_moves));
        KADOKA_REQUIRE(thought.metrics.nodes == 1234);

        const AIInspection inspected = session.inspect(input_for(game));
        KADOKA_REQUIRE(inspected.candidates.size() == 1);
        KADOKA_REQUIRE(diagnostic_value(inspected, "request_count") == "2");
    }

    // V2: 不正な対局の識別子は、子プロセスへ送る前に拒否する
    {
        ExternalAISessionConfig config = make_config(helper);
        config.protocol = ExternalAIProtocolVersion::V2;
        ExternalAISession session(std::move(config));
        bool rejected = false;
        try {
            session.start_game("bad id");
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        KADOKA_REQUIRE(rejected);
    }

    // reusable_with_reset は V2 でだけ使え、end_game の後も ACK によるリセットを経て再開できる
    {
        Game game(8);
        ExternalAISessionConfig config = make_config(helper);
        config.session_mode = ExternalAISessionMode::ReusableWithReset;
        bool rejected_v1 = false;
        try {
            ExternalAISession rejected(config);
        } catch (const std::invalid_argument&) {
            rejected_v1 = true;
        }
        KADOKA_REQUIRE(rejected_v1);

        config.protocol = ExternalAIProtocolVersion::V2;
        ExternalAISession session(std::move(config));
        session.start_game("match-reuse-1");
        KADOKA_REQUIRE(ai_output_selected_move(session.think(input_for(game))).has_value());
        session.end_game();
        session.start_game("match-reuse-2");
        KADOKA_REQUIRE(ai_output_selected_move(session.think(input_for(game))).has_value());
    }

    // process_per_match は end_game の後に別の対局を始められない
    {
        ExternalAISessionConfig config = make_config(helper);
        config.protocol = ExternalAIProtocolVersion::V2;
        ExternalAISession session(std::move(config));
        session.start_game("match-once");
        session.end_game();
        bool rejected = false;
        try {
            session.start_game("match-twice");
        } catch (const std::logic_error&) {
            rejected = true;
        }
        KADOKA_REQUIRE(rejected);
    }

    // V2 の start_game は ACK が無ければ成功しない（時間切れ）
    {
        ExternalAISessionConfig config = make_config(helper, "noack");
        config.protocol = ExternalAIProtocolVersion::V2;
        config.response_timeout = std::chrono::milliseconds(50);
        ExternalAISession session(std::move(config));
        bool timed_out = false;
        try {
            session.start_game("match-noack");
        } catch (const ExternalAITimeoutError&) {
            timed_out = true;
        }
        KADOKA_REQUIRE(timed_out);
    }

    // 応答の途中で子プロセスが終わったら、ProcessExit として区別して伝える
    {
        Game game(8);
        ExternalAISessionConfig config = make_config(helper, "exit");
        config.protocol = ExternalAIProtocolVersion::V2;
        ExternalAISession session(std::move(config));
        session.start_game("match-exit");
        bool process_exit = false;
        try {
            (void)session.think(input_for(game));
        } catch (const ExternalAIProcessExitError&) {
            process_exit = true;
        }
        KADOKA_REQUIRE(process_exit);
    }

    // 対局の範囲を抜けると end_game が送られ、process_per_match は次の対局を始められない（#452）
    {
        Game game(8);
        ExternalAISessionConfig config = make_config(helper);
        config.protocol = ExternalAIProtocolVersion::V2;
        ExternalAISession session(std::move(config));
        {
            ExternalMatchScope scope(session, "match-scope-1");
            KADOKA_REQUIRE(ai_output_selected_move(session.think(input_for(game))).has_value());
        }
        bool rejected = false;
        try {
            session.start_game("match-scope-2");
        } catch (const std::logic_error&) {
            rejected = true;
        }
        KADOKA_REQUIRE(rejected);
    }

    // 時間切れで捨てた要求の遅れた応答は読み捨て、再利用する session は次の応答を正しく受け取る（#452）
    {
        Game game(8);
        ExternalAISessionConfig config = make_config(helper, "late");
        config.protocol = ExternalAIProtocolVersion::V2;
        config.session_mode = ExternalAISessionMode::ReusableWithReset;
        config.response_timeout = std::chrono::milliseconds(300);
        ExternalAISession session(std::move(config));
        session.start_game("match-late-1");
        bool timed_out = false;
        try {
            (void)session.think(input_for(game));
        } catch (const ExternalAITimeoutError&) {
            timed_out = true;
        }
        KADOKA_REQUIRE(timed_out);
        // 遅れた result 1 は捨てられ、次の要求（result 2）の応答が返る
        KADOKA_REQUIRE(ai_output_selected_move(session.think(input_for(game))).has_value());
        // 読み捨てた後も、同じ session で続けて応答を受け取れる
        KADOKA_REQUIRE(ai_output_selected_move(session.think(input_for(game))).has_value());
    }

    // 明示の close の後で範囲を抜けても、end_game は2回送られない（例外も出ない）
    {
        ExternalAISessionConfig config = make_config(helper);
        config.protocol = ExternalAIProtocolVersion::V2;
        ExternalAISession session(std::move(config));
        {
            ExternalMatchScope scope(session, "match-scope-3");
            scope.close();
        }
    }

    // 停止の上限（Issue #29）: SIGTERM を無視し EOF でも終わらない子は、有限時間で SIGKILL されて回収される
    {
        using Clock = std::chrono::steady_clock;
        const auto started = Clock::now();
        {
            ExternalAISession session(make_config(helper, "stubborn"));
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started);
        // 通常終了の待ち（100ms）と SIGTERM 後の待ち（1000ms）を経てから回収する。上限の 5 秒より前に戻る
        KADOKA_REQUIRE(elapsed >= std::chrono::milliseconds(1000));
        KADOKA_REQUIRE(elapsed < std::chrono::milliseconds(5000));
    }

    // 正常終了の子は SIGTERM を待たず、通常終了の待ち（100ms）の内に回収される
    {
        using Clock = std::chrono::steady_clock;
        const auto started = Clock::now();
        {
            ExternalAISession session(make_config(helper));
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started);
        KADOKA_REQUIRE(elapsed < std::chrono::milliseconds(1000));
    }

    return 0;
}

/*
{
  "責務": { "main": "検査を実行し、未捕捉の例外を what() 付きで標準エラーに出す" },
  "引数": {
    "argc": "引数の数",
    "argv": "コマンドライン引数（argv[1] が helper の実行ファイル）"
  },
  "戻り値": { "int": "成功は 0、例外が出た時は 1" },
  "副作用": "失敗時は標準エラーに例外の内容を書く",
  "補足": ["Windows で terminate になる（終了コード 0xc0000409）時に、原因を CI ログに残すため"]
}
*/
int main(int argc, char** argv) {
    try {
        return run_external_ai_session_tests(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "external AI session test failed: " << error.what() << "\n";
        return 1;
    } catch (...) {
        std::cerr << "external AI session test failed: unknown exception\n";
        return 1;
    }
}
