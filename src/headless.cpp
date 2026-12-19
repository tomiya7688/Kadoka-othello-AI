#include "kadoka_othello/headless.hpp"

#include "kadoka_othello/game_record.hpp"

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <ostream>
#include <stdexcept>

namespace kadoka::othello {

namespace {

AIPackage package_for_player(
    Player player,
    AIPackage black,
    AIPackage white) {
    return player == Player::Black ? black : white;
}

/*
{
  "責務": { "count_discs": "盤面にある石の数（黒と白の合計）を数える（#197）" },
  "引数": { "board": "数える盤面" },
  "戻り値": { "size_t": "黒と白の石の合計" }
}
*/
std::size_t count_discs(const Board& board) {
    return board.count(Cell::Black) + board.count(Cell::White);
}

/*
{
  "責務": { "invoke_with_optional_timing": "AI を1回呼び、集計が有効な時は思考時間と標本・集計を残す（#196, #197）" },
  "処理": [
    "集計が無効なら AI を呼ぶだけで返す",
    "集計が有効なら前後の時刻から思考時間を測り、全体と手番側の集計へ足す",
    "手番側の集計に、呼び出し時点の石数を持つ標本を追加する",
    "報告された nodes・simulations・depth・search_effort を手番側と全体へ足す"
  ],
  "引数": {
    "config": "対局の設定（集計の有効・無効を見る）",
    "summary": "集計の先",
    "player": "呼び出す手番",
    "package": "呼び出す AI",
    "input": "AI へ渡す局面",
    "discs": "呼び出し時点の石数"
  },
  "戻り値": { "AIOutput": "AI の出力。集計の有無によらず同じ" }
}
*/
AIOutput invoke_with_optional_timing(const HeadlessConfig& config, HeadlessSummary& summary, Player player,
                                     AIPackage package, const AIInput& input, std::size_t discs) {
    if (!config.collect_metrics) {
        return invoke_ai(package, input);
    }

    const auto start = std::chrono::steady_clock::now();
    const AIOutput output = invoke_ai(package, input);
    const auto end = std::chrono::steady_clock::now();
    const double elapsed_us = std::chrono::duration<double, std::micro>(end - start).count();

    ++summary.ai_calls;
    summary.total_ai_think_us += elapsed_us;
    if (elapsed_us > summary.max_ai_think_us) {
        summary.max_ai_think_us = elapsed_us;
    }

    HeadlessAIMetrics& player_metrics =
        player == Player::Black
            ? summary.black_ai_metrics
            : summary.white_ai_metrics;
    ++player_metrics.calls;
    player_metrics.total_think_us += elapsed_us;
    player_metrics.max_think_us =
        std::max(player_metrics.max_think_us, elapsed_us);
    // 呼び出しごとの標本を残す。p50・p95 と slice 集計の元になる（#197）
    player_metrics.call_samples.push_back(HeadlessAICallSample{elapsed_us, discs});

    if (output.metrics.nodes) {
        summary.total_nodes += *output.metrics.nodes;
        ++summary.node_reports;
        player_metrics.total_nodes += *output.metrics.nodes;
        ++player_metrics.node_reports;
    }
    if (output.metrics.simulations) {
        summary.total_simulations += *output.metrics.simulations;
        ++summary.simulation_reports;
        player_metrics.total_simulations += *output.metrics.simulations;
        ++player_metrics.simulation_reports;
    }
    if (output.metrics.depth) {
        summary.max_depth = std::max(summary.max_depth, *output.metrics.depth);
        ++summary.depth_reports;
        player_metrics.max_depth =
            std::max(player_metrics.max_depth, *output.metrics.depth);
        ++player_metrics.depth_reports;
    }
    if (output.metrics.search_effort) {
        summary.total_search_effort += *output.metrics.search_effort;
        ++summary.search_effort_reports;
        player_metrics.total_search_effort +=
            *output.metrics.search_effort;
        ++player_metrics.search_effort_reports;
    }
    return output;
}

void record_turn_metrics(
    const HeadlessConfig& config,
    HeadlessSummary& summary,
    std::size_t invalid_attempts) {
    ++summary.turns;
    if (!config.collect_metrics) return;

    if (invalid_attempts > 0) {
        ++summary.turns_with_invalid_attempts;
    }
    if (invalid_attempts > summary.max_invalid_attempts_in_turn) {
        summary.max_invalid_attempts_in_turn = invalid_attempts;
    }
    if (summary.invalid_attempt_histogram.size() <= invalid_attempts) {
        summary.invalid_attempt_histogram.resize(invalid_attempts + 1, 0);
    }
    ++summary.invalid_attempt_histogram[invalid_attempts];
}

}  // namespace

/*
{
  "責務": { "try_apply_decision": "AI の判断結果を対局に適用する。手は指し、パスは指せる時だけ行い、それ以外は失敗とする" },
  "処理": [
    "判断結果が不変条件を満たさなければ適用しない",
    "Move は手を指す。手が不正なら対局が拒否する",
    "Pass は合法手が無く、パスできる時だけ行う",
    "Error・Timeout・Cancelled は適用せず失敗とする"
  ],
  "引数": {
    "game": "適用先の対局",
    "decision": "AI の判断結果"
  },
  "戻り値": { "bool": "適用できた場合は true" }
}
*/
bool try_apply_decision(Game& game, const AIDecision& decision) {
    if (!validate_ai_decision(decision)) return false;
    switch (decision.kind) {
        case AIDecisionKind::Move:
            return game.play(*decision.move);
        case AIDecisionKind::Pass:
            return game.can_pass() && game.pass();
        case AIDecisionKind::Error:
        case AIDecisionKind::Timeout:
        case AIDecisionKind::Cancelled:
            return false;
    }
    return false;
}

/*
{
  "責務": { "apply_timeout_verdict": "時間の判定結果を対局に適用する。auto_move は盤のマス順で最小の合法手を打つ（#454）" },
  "引数": { "game": "適用先の対局", "verdict": "judge_decision_time の結果" },
  "戻り値": "適用結果",
  "副作用": "auto_move の時だけ game を進める",
  "エラー": "std::logic_error（auto_move で手もパスも適用できない時）"
}
*/
TimeoutOutcome apply_timeout_verdict(Game& game, const TimeoutVerdict& verdict) {
    if (!verdict.exceeded) return TimeoutOutcome::NotExceeded;
    if (verdict.policy == TimeoutPolicy::Loss) return TimeoutOutcome::Forfeit;

    const std::vector<Position> moves = game.legal_moves();
    if (moves.empty()) {
        if (game.can_pass() && game.pass()) return TimeoutOutcome::AutoPassed;
        throw std::logic_error("auto_move could not pass");
    }
    // 盤のマス順（行、次に列）で最も小さい手。合法手の列挙順に依存しない
    const Position chosen = *std::min_element(moves.begin(), moves.end(), [](Position a, Position b) {
        return a.row != b.row ? a.row < b.row : a.col < b.col;
    });
    if (!game.play(chosen)) throw std::logic_error("auto_move could not play");
    return TimeoutOutcome::AutoMoved;
}

/*
{
  "責務": { "is_terminal_ai_failure": "判断種別が AI の失敗（時間切れ・異常終了・中断）かを調べる。失敗は再試行せず、その手番の側の投了にする（#194）" },
  "引数": { "kind": "AI の判断種別" },
  "戻り値": { "bool": "Timeout・Error・Cancelled の時は true。Move・Pass は false" }
}
*/
bool is_terminal_ai_failure(AIDecisionKind kind) noexcept {
    return kind == AIDecisionKind::Error ||
           kind == AIDecisionKind::Timeout ||
           kind == AIDecisionKind::Cancelled;
}

/*
{
  "責務": { "aux_reason_for_ai_failure": "AI の失敗の種別を、Game Record の投了理由の名前へ変換する（#194）" },
  "引数": { "kind": "AI の失敗の判断種別（is_terminal_ai_failure が true のもの）" },
  "戻り値": { "const char*": "ai_timeout・ai_error・ai_cancelled のいずれか" },
  "エラー": { "invalid_argument": "AI の失敗でない種別の時" }
}
*/
const char* aux_reason_for_ai_failure(AIDecisionKind kind) {
    switch (kind) {
        case AIDecisionKind::Timeout: return kAuxReasonAiTimeout;
        case AIDecisionKind::Error: return kAuxReasonAiError;
        case AIDecisionKind::Cancelled: return kAuxReasonAiCancelled;
        case AIDecisionKind::Move:
        case AIDecisionKind::Pass:
            break;
    }
    throw std::invalid_argument("decision kind is not an AI failure");
}

void apply_manifest_time_controls(
    HeadlessConfig& config,
    bool cli_specified,
    const std::optional<TimeControl>& black,
    const std::optional<TimeControl>& white) {
    if (cli_specified) {
        // CLI の指定が優先。両対局者に config.time_control を適用する
        config.black_time_control.reset();
        config.white_time_control.reset();
        return;
    }
    config.black_time_control = black;
    config.white_time_control = white;
}

HeadlessSummary run_games(
    const HeadlessConfig& config,
    AIPackage black,
    AIPackage white,
    std::ostream* dataset_output,
    std::ostream* board_state_output,
    std::ostream* game_aux_output) {
    if (config.games == 0) {
        return {};
    }

    if (config.board_size < 4 || config.board_size % 2 != 0) {
        throw std::invalid_argument("board size must be an even number greater than or equal to 4");
    }

    if (config.max_invalid_attempts_per_turn == 0) {
        throw std::invalid_argument("max_invalid_attempts_per_turn must be greater than zero");
    }
    if ((board_state_output == nullptr) != (game_aux_output == nullptr)) {
        throw std::invalid_argument(
            "Headless Game Record requires both BoardState and GameAux outputs");
    }
    if (!config.record_game_id.empty() && config.games != 1) {
        throw std::invalid_argument(
            "explicit Headless record_game_id requires games == 1");
    }

    HeadlessSummary summary;
    summary.games = config.games;

    for (std::size_t game_index = 0; game_index < config.games; ++game_index) {
        Game game(config.board_size);
        static_cast<void>(game.add_event_listener([&summary, &game, &config](const GameEvent& event) {
            if (event.type == GameEventType::InvalidMove) {
                ++summary.invalid_move_attempts;
                // 不正な提案は、提案した手番の側へ帰属させる（#197）。石数は呼び出し時の局面と同じ
                if (config.collect_metrics) {
                    HeadlessAIMetrics& side =
                        game.current_player() == Player::Black ? summary.black_ai_metrics : summary.white_ai_metrics;
                    side.invalid_discs.push_back(count_discs(game.board()));
                }
            }
        }));
        // 集計を取る時は、両方の側が標本と帰属の記録を持つ（#197）
        if (config.collect_metrics) {
            summary.black_ai_metrics.detail_recorded = true;
            summary.white_ai_metrics.detail_recorded = true;
        }

        std::unique_ptr<GameRecordRecorder> recorder;
        if (board_state_output != nullptr) {
            recorder = std::make_unique<GameRecordRecorder>(
                game,
                config.record_game_id);
        }

        // 開始手順を打つ（#317）。AI は呼ばず、記録には通常の手として残る
        for (const Position& opening_move : config.opening_moves) {
            if (game.status() != GameStatus::Playing || !game.play(opening_move)) {
                throw std::invalid_argument("headless opening move is illegal or ends the game");
            }
        }

        // 投了扱いになった手番の側。空なら通常どおり終局している
        std::optional<Player> forfeit_by;
        // 投了の理由の名前（Game Record の投了理由）。再試行の上限なら invalid_attempt_limit
        const char* forfeit_reason = kAuxReasonInvalidAttemptLimit;
        // AI の失敗で終えた時に、その種別を集計へ数えるための判断種別
        std::optional<AIDecisionKind> ai_failure;
        // 持ち時間制の対局者ごとの残り（ミリ秒）。無制限・一手時間制では使わない
        // 対局者ごとの時間制御。対局者別の指定があればそれを、無ければ共通の time_control を使う
        const TimeControl control_black = config.black_time_control.value_or(config.time_control);
        const TimeControl control_white = config.white_time_control.value_or(config.time_control);
        std::uint64_t bank_black = control_black.bank_ms;
        std::uint64_t bank_white = control_white.bank_ms;
        const auto now_fn = [&config]() {
            return config.clock ? config.clock() : SearchDeadline::Clock::now();
        };
        while (game.status() == GameStatus::Playing) {
            if (game.can_pass()) {
                if (!game.pass()) {
                    break;
                }
                continue;
            }

            AIInput input{&game.board(), game.current_player(), {}, game.ruleset()};
            const Player mover = game.current_player();
            std::uint64_t& bank = mover == Player::Black ? bank_black : bank_white;
            // この手番の側の時間制御。無制限の側は時計を読まず、AIInput も空のまま
            const TimeControl& control = mover == Player::Black ? control_black : control_white;
            const bool timed = control.mode != TimeControlMode::Unlimited;
            // 手番の開始時刻。無制限では時計を読まない（従来と同じ動作）
            const std::uint64_t turn_bank = bank;  // 再試行でも手番開始時の残りから判定する
            const auto turn_started = timed ? now_fn() : SearchDeadline::Clock::time_point{};
            if (timed) {
                input.time_control = make_time_snapshot(control, bank, turn_started);
            }
            const AIPackage current = package_for_player(
                game.current_player(),
                black,
                white);

            bool played = false;
            std::size_t invalid_attempts_this_turn = 0;
            for (std::size_t attempt = 0;
                 attempt < config.max_invalid_attempts_per_turn;
                 ++attempt) {
                const AIOutput output = invoke_with_optional_timing(config, summary, game.current_player(), current,
                                                                    input, count_discs(game.board()));
                // 時間制御（#454）。決定にかかった時間が超過なら、判断結果は使わず方針で処理する
                if (timed) {
                    const TimeoutVerdict verdict =
                        judge_decision_time(control, turn_bank, turn_started, now_fn());
                    if (verdict.bank_remaining_ms) bank = *verdict.bank_remaining_ms;
                    const TimeoutOutcome outcome = apply_timeout_verdict(game, verdict);
                    if (outcome == TimeoutOutcome::Forfeit) {
                        // 既存の時間切れの記録（ai_decision の Timeout）を使う
                        const AIDecision timeout_decision = decision_timeout();
                        if (recorder) {
                            recorder->record_ai_decision(game.ply(), mover, timeout_decision);
                        }
                        ai_failure = AIDecisionKind::Timeout;
                        break;
                    }
                    if (outcome != TimeoutOutcome::NotExceeded) {
                        // 自動で打った手には、記録に auto_move の印を付ける（パスは手ではないので付けない）
                        if (outcome == TimeoutOutcome::AutoMoved && recorder) recorder->mark_last_move_auto();
                        played = true;
                        break;
                    }
                }
                // 判断結果で適用する（Move は手、Pass は合法手が無い時のみ）
                if (try_apply_decision(game, output.decision)) {
                    played = true;
                    break;
                }
                // Core が受理しなかった判断は、Runner の出来事として記録する（#448）
                if (recorder) {
                    recorder->record_ai_decision(game.ply(), game.current_player(), output.decision);
                }
                // 時間切れ・異常終了・中断は再試行しない。その手番の側の失敗として対局を終える（#194）
                if (is_terminal_ai_failure(output.decision.kind)) {
                    ai_failure = output.decision.kind;
                    break;
                }
                ++invalid_attempts_this_turn;
            }

            if (ai_failure) {
                forfeit_by = game.current_player();
                forfeit_reason = aux_reason_for_ai_failure(*ai_failure);
                break;
            }

            if (!played) {
                if (!config.forfeit_on_retry_limit) {
                    throw std::runtime_error("AI exceeded invalid move retry limit");
                }
                forfeit_by = game.current_player();
                break;
            }

            record_turn_metrics(config, summary, invalid_attempts_this_turn);

            if (dataset_output != nullptr && config.write_json_lines) {
                *dataset_output << snapshot_to_json(make_snapshot(game)) << '\n';
            }
        }

        // 投了は GameAux に forfeit と終局として残す。記録を書き終えてから集計する
        if (forfeit_by && recorder) {
            recorder->record_forfeit(game.ply(), *forfeit_by, forfeit_reason);
        }
        if (recorder) {
            write_game_record_jsonl(
                recorder->record(),
                *board_state_output,
                *game_aux_output);
        }

        if (forfeit_by) {
            const std::size_t black_discs = game.board().count(Cell::Black);
            const std::size_t white_discs = game.board().count(Cell::White);
            summary.total_black_discs += black_discs;
            summary.total_white_discs += white_discs;
            summary.total_disc_difference +=
                static_cast<std::int64_t>(black_discs) -
                static_cast<std::int64_t>(white_discs);
            if (*forfeit_by == Player::Black) {
                ++summary.white_wins;
            } else {
                ++summary.black_wins;
            }
            ++summary.forfeits;
            if (ai_failure) {
                switch (*ai_failure) {
                    case AIDecisionKind::Timeout: ++summary.timeouts; break;
                    case AIDecisionKind::Error: ++summary.ai_errors; break;
                    case AIDecisionKind::Cancelled: ++summary.ai_cancellations; break;
                    case AIDecisionKind::Move:
                    case AIDecisionKind::Pass:
                        break;
                }
            }
            continue;
        }

        const auto result = game.result();
        if (!result) {
            throw std::runtime_error("finished headless game has no result");
        }

        summary.total_black_discs +=
            result->black_discs;
        summary.total_white_discs +=
            result->white_discs;
        summary.total_disc_difference +=
            static_cast<std::int64_t>(result->black_discs) -
            static_cast<std::int64_t>(result->white_discs);

        if (result->winner == Winner::Black) {
            ++summary.black_wins;
        } else if (result->winner == Winner::White) {
            ++summary.white_wins;
        } else {
            ++summary.draws;
        }
    }

    return summary;
}

HeadlessSummary run_random_games(
    const HeadlessConfig& config,
    std::ostream* dataset_output,
    std::ostream* board_state_output,
    std::ostream* game_aux_output) {
    RandomAI black_ai(config.seed == 0 ? 0 : config.seed);
    RandomAI white_ai(config.seed == 0 ? 0 : config.seed + 1);
    return run_games(
        config,
        AIPackage{&black_ai},
        AIPackage{&white_ai},
        dataset_output,
        board_state_output,
        game_aux_output);
}

}  // namespace kadoka::othello
