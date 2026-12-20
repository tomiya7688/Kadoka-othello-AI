#include <cstddef>
#include <cstdint>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/board_size.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/headless.hpp"
#include "kadoka_othello/obake_kadoka.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/state.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

class MetricFirstLegalAI final : public IAIEngine {
public:
    explicit MetricFirstLegalAI(std::string engine_id)
        : engine_id_(std::move(engine_id)) {}

    std::string id() const override {
        return engine_id_;
    }

    AIOutput think(const AIInput& input) override {
        KADOKA_REQUIRE(input.board != nullptr);
        const auto legal =
            rules::legal_moves(*input.board, input.side_to_move);
        KADOKA_REQUIRE(!legal.empty());

        // 手から作る（判断結果も Move として設定される）
        AIOutput output{legal.front()};
        output.metrics.nodes = 100;
        output.metrics.simulations = 25;
        output.metrics.depth = 4;
        output.metrics.search_effort = 2.5;
        return output;
    }

private:
    std::string engine_id_;
};

void test_initial_board_sizes() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        Game game(size);
        KADOKA_REQUIRE(game.board().size() == size);
        KADOKA_REQUIRE(game.board().count(Cell::Black) == 2);
        KADOKA_REQUIRE(game.board().count(Cell::White) == 2);
        KADOKA_REQUIRE(game.status() == GameStatus::Playing);
    }
}

void test_initial_legal_moves() {
    Game game(8);
    KADOKA_REQUIRE(game.legal_moves().size() == 4);
}

void test_apply_move_and_flip() {
    Game game(8);
    const Position move{2, 3};
    KADOKA_REQUIRE(game.play(move));
    KADOKA_REQUIRE(game.board().at(move) == Cell::Black);
    KADOKA_REQUIRE(game.board().at({3, 3}) == Cell::Black);
    KADOKA_REQUIRE(game.board().count(Cell::Black) == 4);
    KADOKA_REQUIRE(game.board().count(Cell::White) == 1);
    KADOKA_REQUIRE(game.current_player() == Player::White);
    KADOKA_REQUIRE(game.history().size() == 1);
    KADOKA_REQUIRE(game.ply() == 1);
}

/*
{
  "責務": { "test_observer_exception_does_not_change_core_result": "listener の例外が Core の結果と state を変えないことを確認する（#147）" },
  "処理": [
    "常に例外を投げる listener を付けた対局と、listener の無い対局を同じ手順で進める",
    "着手・pass・終局のすべての戻り値と盤面を比べる",
    "捕捉された observer failure の数が、通知された event の数と一致することを確認する"
  ],
  "副作用": "テスト内で作った Game だけを使う"
}
*/
void test_observer_exception_does_not_change_core_result() {
    Game reference(8);
    Game observed(8);
    std::size_t reference_events = 0;
    static_cast<void>(reference.add_event_listener([&](const GameEvent&) { ++reference_events; }));
    static_cast<void>(observed.add_event_listener([](const GameEvent&) {
        throw std::runtime_error("observer failure");
    }));

    std::size_t steps = 0;
    while (reference.status() == GameStatus::Playing && steps < 200) {
        if (reference.can_pass()) {
            KADOKA_REQUIRE(reference.pass());
            KADOKA_REQUIRE(observed.pass());
        } else {
            const std::vector<Position> moves = reference.legal_moves();
            KADOKA_REQUIRE(!moves.empty());
            KADOKA_REQUIRE(reference.play(moves.front()));
            KADOKA_REQUIRE(observed.play(moves.front()));
        }
        KADOKA_REQUIRE(snapshot_to_json(make_snapshot(reference)) == snapshot_to_json(make_snapshot(observed)));
        ++steps;
    }

    KADOKA_REQUIRE(observed.status() == GameStatus::Finished);
    KADOKA_REQUIRE(observed.result().has_value());
    KADOKA_REQUIRE(observed.observer_failures().size() == reference_events);
    KADOKA_REQUIRE(observed.observer_failures().back().type == GameEventType::Terminal);
    KADOKA_REQUIRE(observed.observer_failures().back().message == "observer failure");
}

void test_illegal_move_event_does_not_advance_state() {
    Game game(8);
    std::size_t invalid_events = 0;
    std::size_t event_ply = 999;
    Player event_actor = Player::White;
    Position event_move{99, 99};

    static_cast<void>(game.add_event_listener([&](const GameEvent& event) {
        if (event.type != GameEventType::InvalidMove) return;
        ++invalid_events;
        event_ply = event.ply;
        event_actor = event.actor;
        KADOKA_REQUIRE(event.action.has_value());
        event_move = *event.action;
    }));

    const std::string before = snapshot_to_json(make_snapshot(game));
    KADOKA_REQUIRE(!game.play({0, 0}));
    const std::string after = snapshot_to_json(make_snapshot(game));

    KADOKA_REQUIRE(before == after);
    KADOKA_REQUIRE(game.current_player() == Player::Black);
    KADOKA_REQUIRE(game.history().empty());
    KADOKA_REQUIRE(game.ply() == 0);
    KADOKA_REQUIRE(invalid_events == 1);
    KADOKA_REQUIRE(event_ply == 0);
    KADOKA_REQUIRE(event_actor == Player::Black);
    KADOKA_REQUIRE((event_move == Position{0, 0}));
}

void test_core_state_json_round_trip() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        Game game(size);
        CoreTimeState time;
        time.black_remaining_ms = 300000;
        time.white_remaining_ms = 299500;
        time.move_limit_ms = 5000;

        const CoreStateView view{&game.board(), game.current_player(), time};
        const std::string json = core_state_to_json(view);

        KADOKA_REQUIRE(json.find("\"format\":\"kadoka.core_state.v1\"") != std::string::npos);
        KADOKA_REQUIRE(json.find("\"side_to_move\":\"black\"") != std::string::npos);
        KADOKA_REQUIRE(json.find("\"legal_moves\"") == std::string::npos);
        KADOKA_REQUIRE(json.find("\"history\"") == std::string::npos);
        KADOKA_REQUIRE(json.find("\"status\"") == std::string::npos);
        KADOKA_REQUIRE(json.find("\"result\"") == std::string::npos);

        const CoreState parsed = parse_core_state_json(json);
        KADOKA_REQUIRE(parsed.board_size == size);
        KADOKA_REQUIRE(parsed.side_to_move == Player::Black);
        KADOKA_REQUIRE(parsed.cells.size() == size * size);
        KADOKA_REQUIRE(parsed.time.black_remaining_ms == 300000);
        KADOKA_REQUIRE(parsed.time.white_remaining_ms == 299500);
        KADOKA_REQUIRE(parsed.time.move_limit_ms == 5000);

        const Board restored = board_from_core_state(parsed);
        for (std::size_t row = 0; row < size; ++row) {
            for (std::size_t col = 0; col < size; ++col) {
                KADOKA_REQUIRE(restored.at({row, col}) == game.board().at({row, col}));
            }
        }
    }
}

/*
{
  "責務": { "test_core_state_json_reader_is_structural": "core state の読み取りが文字列の中身やネストした同名キーに惑わされず、不正な JSON を拒否することを確かめる" },
  "処理": [
    "文字列内の escape された引用符と波括弧が構造として扱われないことを確かめる",
    "ネストした同名キーがルートのフィールドとして読まれないことを確かめる",
    "不正な区切り・末尾の余分な文字・重複キー・型の誤りを拒否することを確かめる"
  ],
  "副作用": { "テスト出力": "失敗時は KADOKA_REQUIRE が例外を投げる" }
}
*/
void test_core_state_json_reader_is_structural() {
    const std::string cells = "0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0";
    const std::string tail =
        "\"side_to_move\":\"black\",\"time\":{\"black_remaining_ms\":null,"
        "\"white_remaining_ms\":null,\"move_limit_ms\":null}}";

    // 文字列の中の escape された引用符と波括弧は、構造として数えない
    const std::string escaped =
        "{\"note\":\"a \\\"format\\\":\\\"x\\\" } {\",\"format\":\"kadoka.core_state.v1\","
        "\"board_size\":4,\"cells\":[" + cells + "]," + tail;
    const CoreState escaped_state = parse_core_state_json(escaped);
    KADOKA_REQUIRE(escaped_state.board_size == 4);
    KADOKA_REQUIRE(escaped_state.side_to_move == Player::Black);

    // 入れ子の同名キーは、ルートのフィールドとして読まれない
    const std::string nested =
        "{\"meta\":{\"board_size\":6,\"side_to_move\":\"white\",\"cells\":[1]},"
        "\"format\":\"kadoka.core_state.v1\",\"board_size\":4,\"cells\":[" + cells + "],"
        + tail;
    const CoreState nested_state = parse_core_state_json(nested);
    KADOKA_REQUIRE(nested_state.board_size == 4);
    KADOKA_REQUIRE(nested_state.cells.size() == 16);
    KADOKA_REQUIRE(nested_state.side_to_move == Player::Black);

    // 無関係な項目の非 ASCII の \u escape は、UTF-8 として読まれ、盤面の読み取りを妨げない（#23・#445）
    const std::string unicode_note =
        "{\"note\":\"\\u3042\\u00e9\\ud83d\\ude00\",\"format\":\"kadoka.core_state.v1\","
        "\"board_size\":4,\"cells\":[" + cells + "]," + tail;
    const CoreState unicode_state = parse_core_state_json(unicode_note);
    KADOKA_REQUIRE(unicode_state.board_size == 4);
    KADOKA_REQUIRE(unicode_state.cells.size() == 16);

    const std::string valid =
        "{\"format\":\"kadoka.core_state.v1\",\"board_size\":4,\"cells\":[" + cells + "]," + tail;
    const std::string rejected[] = {
        // 配列の区切りが無い（0 0 は不正）
        "{\"format\":\"kadoka.core_state.v1\",\"board_size\":4,\"cells\":[0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0]," + tail,
        // 末尾のカンマ
        "{\"format\":\"kadoka.core_state.v1\",\"board_size\":4,\"cells\":[" + cells + ",]," + tail,
        // 余分な文字（ルートの後ろ）
        valid + "x",
        // 同じキーの重複
        valid.substr(0, valid.size() - 1) + ",\"format\":\"kadoka.core_state.v1\"}",
        // 石の値の範囲外
        "{\"format\":\"kadoka.core_state.v1\",\"board_size\":4,\"cells\":[3,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0]," + tail,
        // 整数でない board_size
        "{\"format\":\"kadoka.core_state.v1\",\"board_size\":4.5,\"cells\":[" + cells + "]," + tail,
        // 文字列でない format
        "{\"format\":1,\"board_size\":4,\"cells\":[" + cells + "]," + tail,
        // 配列でない cells
        "{\"format\":\"kadoka.core_state.v1\",\"board_size\":4,\"cells\":\"0000\"," + tail,
        // ルートがオブジェクトでない
        "[1,2,3]",
        // 未閉じの文字列
        "{\"format\":\"kadoka.core_state.v1},\"board_size\":4",
        // 要素数が board_size と合わない
        "{\"format\":\"kadoka.core_state.v1\",\"board_size\":6,\"cells\":[" + cells + "]," + tail,
    };
    for (const std::string& json : rejected) {
        bool threw = false;
        try {
            static_cast<void>(parse_core_state_json(json));
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        KADOKA_REQUIRE(threw);
    }
}

void test_random_ai_protocol() {
    Game game(8);
    const auto legal_moves = game.legal_moves();
    RandomAI random_ai(12345);

    const AIOutput output = invoke_ai(
        AIPackage{&random_ai},
        AIInput{&game.board(), game.current_player(), {}});

    const auto selected = ai_output_selected_move(output);
    KADOKA_REQUIRE(selected.has_value());
    bool found = false;
    for (const Position move : legal_moves) {
        if (move == *selected) {
            found = true;
            break;
        }
    }
    KADOKA_REQUIRE(found);
}

void test_obake_kadoka_protocol() {
    Game game(8);
    ObakeKadokaAI kadoka(12345);

    const AIInspection inspection = inspect_ai(
        AIPackage{&kadoka},
        AIInput{&game.board(), game.current_player(), {}});

    const auto selected = ai_output_selected_move(inspection.output);
    KADOKA_REQUIRE(selected.has_value());
    KADOKA_REQUIRE(game.board().at(*selected) == Cell::Empty);
    // Obake Kadoka の候補は、色対称の局所評価として符号の基準を持たない（#450）
    for (const auto& candidate : inspection.candidates) {
        KADOKA_REQUIRE(candidate.value_semantic == ScoreSemantic::Heuristic);
        KADOKA_REQUIRE(candidate.value_perspective == ScorePerspective::None);
    }
    KADOKA_REQUIRE(inspection.candidates.size() == 60);
}

void test_headless_runner() {
    HeadlessConfig config;
    config.board_size = 6;
    config.games = 4;
    config.seed = 12345;
    std::ostringstream output;
    const auto summary = run_random_games(config, &output);
    KADOKA_REQUIRE(summary.games == 4);
    KADOKA_REQUIRE(summary.black_wins + summary.white_wins + summary.draws == 4);
    KADOKA_REQUIRE(summary.invalid_move_attempts == 0);
    KADOKA_REQUIRE(output.str().find("kadoka.core_state.v1") != std::string::npos);
    KADOKA_REQUIRE(output.str().find("\"legal_moves\"") == std::string::npos);
}

// 常に不正な手を返すAI
class AlwaysIllegalAI final : public IAIEngine {
public:
    std::string id() const override { return "always_illegal"; }
    AIOutput think(const AIInput&) override { return AIOutput{Position{0, 0}}; }
};

// 再試行の上限を超えた時、投了扱いで対局を終えて次へ進み、例外で止めないことを確認する（#443）
/*
{
  "責務": { "test_standard_metric_parsing_is_strict": "標準AI metricの値域（符号なし整数・有限な非負の努力量）を検査し、不正値を拒否することを確認する（#450, #54）" },
  "処理": [
    "正しい値を受理して反映する",
    "不正な符号なし整数・有限でない努力量・負の努力量を拒否し、値を変更しないことを確認する",
    "エラーに key と value が含まれることを確認する",
    "上限ちょうどの符号なし整数を受理することを確認する"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": {},
  "エラー": {},
  "補足": [
    "再試行の上限を超えた時、投了扱いで対局を終えて次へ進み、例外で止めないことは別のテストで確認する（#443）"
  ]
}
*/
// 標準の計測値は、数として完全に読めた時だけ受理することを確認する（#450）
void test_standard_metric_parsing_is_strict() {
    AIOutput output;
    apply_standard_ai_metric(output, "nodes", "42");
    KADOKA_REQUIRE(output.metrics.nodes == std::optional<std::uint64_t>(42));
    apply_standard_ai_metric(output, "search_effort", "1.5");
    KADOKA_REQUIRE(output.metrics.search_effort.has_value());

    // 符号なし整数の不正値（負数・接頭辞・空白・overflow）はすべて拒否し、値を変更しない
    const char* bad_u64[] = {"-1", "+1", " 1", "12abc", "", "99999999999999999999999", "18446744073709551616"};
    for (const char* value : bad_u64) {
        AIOutput rejected;
        bool threw = false;
        try {
            apply_standard_ai_metric(rejected, "nodes", value);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        KADOKA_REQUIRE(threw);
        KADOKA_REQUIRE(!rejected.metrics.nodes.has_value());
    }

    // 有限でない値（nan・±inf）と負の努力量はすべて拒否する
    const char* bad_double[] = {"nan", "inf", "-inf", "1.5x", "", "-1", " 1.5", "1e400"};
    for (const char* value : bad_double) {
        AIOutput rejected;
        bool threw = false;
        try {
            apply_standard_ai_metric(rejected, "search_effort", value);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        KADOKA_REQUIRE(threw);
        KADOKA_REQUIRE(!rejected.metrics.search_effort.has_value());
    }

    // エラーには key と value を含め、どの値が悪いかを追えるようにする
    try {
        AIOutput rejected;
        apply_standard_ai_metric(rejected, "nodes", "-1");
        KADOKA_REQUIRE(false);
    } catch (const std::invalid_argument& error) {
        const std::string message = error.what();
        KADOKA_REQUIRE(message.find("nodes=-1") != std::string::npos);
    }

    // 上限ちょうどの符号なし整数は受理する（既存の値は互換のまま）
    AIOutput max_output;
    apply_standard_ai_metric(max_output, "nodes", "18446744073709551615");
    KADOKA_REQUIRE(max_output.metrics.nodes == std::optional<std::uint64_t>(18446744073709551615ULL));
}

void test_headless_forfeit_policy() {
    RandomAI random_ai(7);
    AlwaysIllegalAI illegal_ai;

    HeadlessConfig config;
    config.games = 1;
    config.max_invalid_attempts_per_turn = 3;
    config.write_json_lines = false;
    config.forfeit_on_retry_limit = true;

    // 黒が不正な手を返し続けるので、黒の投了で白が勝つ
    const HeadlessSummary forfeited = run_games(
        config,
        AIPackage{&illegal_ai},
        AIPackage{&random_ai});
    KADOKA_REQUIRE(forfeited.forfeits == 1);
    KADOKA_REQUIRE(forfeited.white_wins == 1);
    KADOKA_REQUIRE(forfeited.black_wins == 0);

    // 投了の対局も Game Record として残り、不変条件を満たす（#448）
    {
        HeadlessConfig recorded = config;
        recorded.write_json_lines = false;
        recorded.forfeit_on_retry_limit = true;
        std::ostringstream boards;
        std::ostringstream aux;
        static_cast<void>(run_games(
            recorded,
            AIPackage{&illegal_ai},
            AIPackage{&random_ai},
            nullptr,
            &boards,
            &aux));
        std::istringstream board_in(boards.str());
        std::istringstream aux_in(aux.str());
        const auto records = read_game_records_jsonl(board_in, aux_in);
        KADOKA_REQUIRE(records.size() == 1);
        KADOKA_REQUIRE(validate_game_record(records.front()));
        const auto& events = records.front().aux_events;
        KADOKA_REQUIRE(events.size() >= 2);
        KADOKA_REQUIRE(events[events.size() - 2].event_type == "forfeit");
        KADOKA_REQUIRE(events.back().event_type == "terminal");
        KADOKA_REQUIRE(events.back().terminal && events.back().terminal->winner == Winner::White);
    }

    // 方針を切っている時は、従来どおり例外で止める
    config.forfeit_on_retry_limit = false;
    bool threw = false;
    try {
        static_cast<void>(run_games(
            config,
            AIPackage{&illegal_ai},
            AIPackage{&random_ai}));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// 常に同じ判断結果（時間切れ・異常終了・中断など）を返すAI
class FixedDecisionAI final : public IAIEngine {
public:
    explicit FixedDecisionAI(AIDecision decision) : decision_(std::move(decision)) {}
    std::string id() const override { return "fixed_decision"; }
    AIOutput think(const AIInput&) override {
        AIOutput output;
        output.decision = decision_;
        return output;
    }

private:
    AIDecision decision_;
};

// 最初の1手だけ不正な手を返し、以後は乱数で指すAI
class IllegalOnceAI final : public IAIEngine {
public:
    std::string id() const override { return "illegal_once"; }
    AIOutput think(const AIInput& input) override {
        if (!used_) {
            used_ = true;
            return AIOutput{Position{0, 0}};
        }
        return random_.think(input);
    }

private:
    bool used_{false};
    RandomAI random_{7};
};

// 時間切れ・異常終了・中断は再試行せず、その手番の側の投了として終え、理由を残す（#194）
void test_headless_ai_failures_are_not_retried() {
    RandomAI random_ai(7);

    HeadlessConfig config;
    config.games = 1;
    config.write_json_lines = false;
    config.max_invalid_attempts_per_turn = 1024;

    struct FailureCase {
        AIDecisionKind kind;
        const char* reason;
    };
    const FailureCase cases[] = {
        {AIDecisionKind::Timeout, "ai_timeout"},
        {AIDecisionKind::Error, "ai_error"},
        {AIDecisionKind::Cancelled, "ai_cancelled"},
    };
    for (const FailureCase& failure : cases) {
        AIDecision decision{failure.kind, std::nullopt, std::nullopt};
        if (failure.kind == AIDecisionKind::Error) {
            decision.error = AIError{"process_exit", "child process exited"};
        }
        FixedDecisionAI failing_ai(decision);

        // 黒だけが失敗するので、白が勝ち、失敗の理由は Game Record の投了理由に残る
        std::ostringstream boards;
        std::ostringstream aux;
        const HeadlessSummary summary = run_games(
            config,
            AIPackage{&failing_ai},
            AIPackage{&random_ai},
            nullptr,
            &boards,
            &aux);
        KADOKA_REQUIRE(summary.forfeits == 1);
        KADOKA_REQUIRE(summary.white_wins == 1);
        KADOKA_REQUIRE(summary.black_wins == 0);
        // 再試行していないので、不正な提案の数は 0 のまま
        KADOKA_REQUIRE(summary.invalid_move_attempts == 0);
        KADOKA_REQUIRE(aux.str().find(failure.reason) != std::string::npos);
        if (failure.kind == AIDecisionKind::Timeout) {
            KADOKA_REQUIRE(summary.timeouts == 1);
            KADOKA_REQUIRE(summary.ai_errors == 0);
            KADOKA_REQUIRE(summary.ai_cancellations == 0);
        } else if (failure.kind == AIDecisionKind::Error) {
            KADOKA_REQUIRE(summary.ai_errors == 1);
            KADOKA_REQUIRE(summary.timeouts == 0);
        } else {
            KADOKA_REQUIRE(summary.ai_cancellations == 1);
            KADOKA_REQUIRE(summary.timeouts == 0);
        }
    }

    // 不正な手は再試行の対象のまま。上限の内で指せれば投了にならず、試行回数に残る（#194）
    // 試行回数の histogram は collect_metrics の時だけ集計する
    HeadlessConfig retry_config = config;
    retry_config.collect_metrics = true;
    IllegalOnceAI illegal_once;
    const HeadlessSummary retried = run_games(
        retry_config,
        AIPackage{&illegal_once},
        AIPackage{&random_ai});
    KADOKA_REQUIRE(retried.forfeits == 0);
    KADOKA_REQUIRE(retried.invalid_move_attempts == 1);
    KADOKA_REQUIRE(retried.timeouts == 0);
    KADOKA_REQUIRE(retried.invalid_attempt_histogram.size() >= 2);
    KADOKA_REQUIRE(retried.invalid_attempt_histogram[1] == 1);
}

// fn を呼んだ時に std::invalid_argument が投げられるかを返す
template <typename Fn>
bool throws_invalid_argument(Fn fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": { "test_board_size_contract": "盤面の一辺の受理範囲と、Board・core state・BoardState の寸法の契約を確かめる" },
  "処理": [
    "受理範囲の境界（4・32 は受理、3・34・巨大な偶数は拒否）を確かめる",
    "マス数の求め方が正常サイズで正しく、overflow する値は例外か最大値になることを確かめる",
    "Board の生成が範囲外の寸法を確保前に拒否することを確かめる",
    "core state と BoardState の JSON で、範囲外の board_size を読み込み・書き出しの両方で拒否することを確かめる"
  ],
  "補足": [
    "巨大な偶数（2^32+6、2^64-2）は size_t の乗算で overflow しうる値として使う"
  ]
}
*/
void test_board_size_contract() {
    // 受理範囲の境界
    for (const std::uint64_t size : {4U, 6U, 8U, 10U, 32U}) {
        KADOKA_REQUIRE(is_valid_board_size(size));
    }
    for (const std::uint64_t size : {0U, 2U, 3U, 5U, 33U, 34U}) {
        KADOKA_REQUIRE(!is_valid_board_size(size));
    }
    // 巨大な偶数は乗算の前に拒否する
    KADOKA_REQUIRE(!is_valid_board_size(4294967302ULL));
    KADOKA_REQUIRE(!is_valid_board_size(18446744073709551614ULL));

    // マス数
    KADOKA_REQUIRE(square_cell_count(8) == 64);
    KADOKA_REQUIRE(square_cell_count(32) == 1024);
    KADOKA_REQUIRE(throws_invalid_argument([] { static_cast<void>(square_cell_count(34)); }));
    KADOKA_REQUIRE(throws_invalid_argument([] {
        static_cast<void>(square_cell_count(static_cast<std::size_t>(4294967302ULL)));
    }));
    KADOKA_REQUIRE(saturating_square_cell_count(0) == 0);
    KADOKA_REQUIRE(saturating_square_cell_count(10) == 100);
    KADOKA_REQUIRE(saturating_square_cell_count(std::numeric_limits<std::size_t>::max()) ==
                   std::numeric_limits<std::size_t>::max());

    // Board は範囲外の寸法を確保前に拒否する
    KADOKA_REQUIRE(Board(4).size() == 4);
    KADOKA_REQUIRE(Board(32).size() == 32);
    KADOKA_REQUIRE(throws_invalid_argument([] { const Board board(33); static_cast<void>(board); }));
    KADOKA_REQUIRE(throws_invalid_argument([] {
        const Board board(static_cast<std::size_t>(4294967302ULL));
        static_cast<void>(board);
    }));

    // core state の読み込み・書き出し
    Game game(6);
    CoreTimeState time;
    const std::string core_json = core_state_to_json(CoreStateView{&game.board(), game.current_player(), time});
    const std::string core_needle = "\"board_size\":6";
    KADOKA_REQUIRE(core_json.find(core_needle) != std::string::npos);
    std::string core_huge = core_json;
    core_huge.replace(core_huge.find(core_needle), core_needle.size(), "\"board_size\":4294967302");
    KADOKA_REQUIRE(throws_invalid_argument([&] { static_cast<void>(parse_core_state_json(core_huge)); }));
    std::string core_max = core_json;
    core_max.replace(core_max.find(core_needle), core_needle.size(), "\"board_size\":18446744073709551614");
    KADOKA_REQUIRE(throws_invalid_argument([&] { static_cast<void>(parse_core_state_json(core_max)); }));

    // BoardState の読み込み・書き出し
    GameRecordRecorder recorder(game);
    const BoardStateRecord record = recorder.record().board_states.front();
    const std::string record_json = board_state_record_to_json(record);
    const std::string record_needle = "\"board_size\":6";
    KADOKA_REQUIRE(record_json.find(record_needle) != std::string::npos);
    std::string record_huge = record_json;
    record_huge.replace(record_huge.find(record_needle), record_needle.size(), "\"board_size\":4294967302");
    KADOKA_REQUIRE(throws_invalid_argument([&] { static_cast<void>(parse_board_state_record_json(record_huge)); }));
    BoardStateRecord odd_record = record;
    odd_record.state.board_size = 7;
    KADOKA_REQUIRE(throws_invalid_argument([&] { static_cast<void>(board_state_record_to_json(odd_record)); }));
}

void test_headless_search_metrics() {
    HeadlessConfig config;
    config.board_size = 6;
    config.games = 1;
    config.seed = 77;
    config.write_json_lines = false;
    config.collect_metrics = true;

    MetricFirstLegalAI black("metric.black");
    MetricFirstLegalAI white("metric.white");
    const HeadlessSummary summary = run_games(
        config,
        AIPackage{&black},
        AIPackage{&white});

    KADOKA_REQUIRE(summary.ai_calls > 0);
    KADOKA_REQUIRE(summary.node_reports == summary.ai_calls);
    KADOKA_REQUIRE(summary.simulation_reports == summary.ai_calls);
    KADOKA_REQUIRE(summary.depth_reports == summary.ai_calls);
    KADOKA_REQUIRE(summary.search_effort_reports == summary.ai_calls);
    KADOKA_REQUIRE(summary.total_nodes == summary.ai_calls * 100);
    KADOKA_REQUIRE(summary.total_simulations == summary.ai_calls * 25);
    KADOKA_REQUIRE(summary.max_depth == 4);
    KADOKA_REQUIRE(
        summary.total_search_effort ==
        static_cast<double>(summary.ai_calls) * 2.5);
}


/*
{
  "責務": {
    "test_listener_can_unsubscribe_itself_during_dispatch": "通知中に自分自身を解除しても安全で、解除後は呼ばれないことを確認する"
  },
  "処理": [
    "listener が1回目の通知中に自分を解除する",
    "別 listener は両方の通知で呼ばれる",
    "解除後の通知では解除した listener が呼ばれない"
  ],
  "副作用": {
    "テスト内で作った Game だけを使う": "なし"
  }
}
*/
void test_listener_can_unsubscribe_itself_during_dispatch() {
    Game game(8);
    std::size_t self_calls = 0;
    std::size_t other_calls = 0;
    GameEventListenerId self_id = 0;

    self_id = game.add_event_listener([&](const GameEvent&) {
        ++self_calls;
        game.remove_event_listener(self_id);
    });
    static_cast<void>(game.add_event_listener([&](const GameEvent&) { ++other_calls; }));

    KADOKA_REQUIRE(game.play(game.legal_moves().front()));
    KADOKA_REQUIRE(self_calls == 1);
    KADOKA_REQUIRE(other_calls == 1);

    KADOKA_REQUIRE(!game.play({0, 0}));
    KADOKA_REQUIRE(self_calls == 1);
    KADOKA_REQUIRE(other_calls == 2);
}

/*
{
  "責務": {
    "test_listener_can_unsubscribe_another_during_dispatch": "通知中に他の listener を解除すると、同じ通知と次回以降で呼ばれないことを確認する"
  },
  "処理": [
    "先の listener が後の listener を解除する",
    "解除された listener は同じ通知で呼ばれない",
    "次回の通知でも呼ばれない"
  ],
  "副作用": {
    "テスト内で作った Game だけを使う": "なし"
  }
}
*/
void test_listener_can_unsubscribe_another_during_dispatch() {
    Game game(8);
    std::size_t first_calls = 0;
    std::size_t removed_calls = 0;
    GameEventListenerId removed_id = 0;

    static_cast<void>(game.add_event_listener([&](const GameEvent&) {
        ++first_calls;
        game.remove_event_listener(removed_id);
    }));
    removed_id = game.add_event_listener([&](const GameEvent&) { ++removed_calls; });

    // 通知中に解除されたlistenerは、同じ通知では呼ばれない
    KADOKA_REQUIRE(game.play(game.legal_moves().front()));
    KADOKA_REQUIRE(first_calls == 1);
    KADOKA_REQUIRE(removed_calls == 0);

    // 次回以降の通知でも呼ばれない
    KADOKA_REQUIRE(!game.play({0, 0}));
    KADOKA_REQUIRE(first_calls == 2);
    KADOKA_REQUIRE(removed_calls == 0);
}

/*
{
  "責務": {
    "test_listener_added_during_dispatch_receives_next_event_only": "通知中の追加で再確保が起きても、追加 listener は次回通知からのみ呼ばれることを確認する"
  },
  "処理": [
    "通知中に多数の listener を追加し、vector の再確保を起こす",
    "1回目の通知では追加分が呼ばれない",
    "2回目の通知で追加分が全て1回ずつ呼ばれる"
  ],
  "副作用": {
    "テスト内で作った Game だけを使う": "なし"
  }
}
*/
void test_listener_added_during_dispatch_receives_next_event_only() {
    Game game(8);
    std::size_t adder_calls = 0;
    std::size_t added_calls = 0;
    constexpr std::size_t kAddedCount = 100;

    // 登録時の容量を超える件数を通知中に追加し、vectorの再確保を強制する
    static_cast<void>(game.add_event_listener([&](const GameEvent&) {
        ++adder_calls;
        if (adder_calls != 1) return;
        for (std::size_t i = 0; i < kAddedCount; ++i) {
            static_cast<void>(game.add_event_listener([&](const GameEvent&) { ++added_calls; }));
        }
    }));

    KADOKA_REQUIRE(game.play(game.legal_moves().front()));
    KADOKA_REQUIRE(adder_calls == 1);
    KADOKA_REQUIRE(added_calls == 0);

    KADOKA_REQUIRE(!game.play({0, 0}));
    KADOKA_REQUIRE(adder_calls == 2);
    KADOKA_REQUIRE(added_calls == kAddedCount);
}

/*
{
  "責務": {
    "test_listener_order_and_exception_isolation": "listener の呼び出し順と例外の隔離（#147）を確認する"
  },
  "処理": [
    "登録順に呼ばれることを確認する",
    "例外を投げた listener の後続も同じ通知で呼ばれる",
    "例外は ObserverFailure として記録され、対局状態は変わらない"
  ],
  "副作用": {
    "テスト内で作った Game だけを使う": "なし"
  }
}
*/
void test_listener_order_and_exception_isolation() {
    Game game(8);
    std::vector<int> order;

    static_cast<void>(game.add_event_listener([&](const GameEvent&) { order.push_back(1); }));
    static_cast<void>(game.add_event_listener([&](const GameEvent&) {
        order.push_back(2);
        throw std::runtime_error("listener failure");
    }));
    static_cast<void>(game.add_event_listener([&](const GameEvent&) { order.push_back(3); }));

    // 例外は捕捉して記録し、後続のlistenerも同じ通知で呼ばれる（#147）
    KADOKA_REQUIRE(game.play(game.legal_moves().front()));
    KADOKA_REQUIRE((order == std::vector<int>{1, 2, 3}));
    KADOKA_REQUIRE(game.observer_failures().size() == 1);
    KADOKA_REQUIRE(game.observer_failures().front().message == "listener failure");
    KADOKA_REQUIRE(game.ply() == 1);
    KADOKA_REQUIRE(game.current_player() == Player::White);
    KADOKA_REQUIRE(game.history().size() == 1);
}

}  // namespace

int main() {
    test_initial_board_sizes();
    test_initial_legal_moves();
    test_apply_move_and_flip();
    test_illegal_move_event_does_not_advance_state();
    test_observer_exception_does_not_change_core_result();
    test_listener_can_unsubscribe_itself_during_dispatch();
    test_listener_can_unsubscribe_another_during_dispatch();
    test_listener_added_during_dispatch_receives_next_event_only();
    test_listener_order_and_exception_isolation();
    test_core_state_json_round_trip();
    test_core_state_json_reader_is_structural();
    test_random_ai_protocol();
    test_obake_kadoka_protocol();
    test_headless_runner();
    test_standard_metric_parsing_is_strict();
    test_headless_forfeit_policy();
    test_headless_ai_failures_are_not_retried();
    test_headless_search_metrics();
    test_board_size_contract();
    return 0;
}
