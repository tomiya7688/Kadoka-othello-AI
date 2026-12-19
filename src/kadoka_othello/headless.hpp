#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <iosfwd>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/ai_decision.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/state.hpp"
#include "kadoka_othello/time_control.hpp"

namespace kadoka::othello {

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
bool try_apply_decision(Game& game, const AIDecision& decision);

/*
{
  "責務": { "TimeoutOutcome": "超過の適用結果を表す" },
  "処理": [
    "NotExceeded は超過していないので何もしない",
    "Forfeit は loss の扱いで、超過した側を時間切れ負けにする（対局には何も適用しない）",
    "AutoMoved は auto_move で、盤のマス順で最も小さい合法手を打った",
    "AutoPassed は auto_move だが合法手が無く、従来どおりパスした"
  ]
}
*/
enum class TimeoutOutcome : std::uint8_t { NotExceeded, Forfeit, AutoMoved, AutoPassed };

/*
{
  "責務": { "apply_timeout_verdict": "時間の判定結果を対局に適用する。時計は使わない純粋な処理（#454）" },
  "処理": [
    "超過していなければ何もしない",
    "loss は対局に触れず Forfeit を返す",
    "auto_move は合法手のうち盤のマス順（行、次に列）で最も小さい手を打つ。乱数は使わない",
    "合法手が無ければパスできる時にパスする"
  ],
  "引数": { "game": "適用先の対局", "verdict": "judge_decision_time の結果" },
  "戻り値": "適用結果",
  "副作用": "auto_move の時だけ game を進める",
  "エラー": "std::logic_error（auto_move で手もパスも適用できない時）"
}
*/
TimeoutOutcome apply_timeout_verdict(Game& game, const TimeoutVerdict& verdict);

struct HeadlessConfig {
    std::size_t board_size{8};
    std::size_t games{1};
    std::uint64_t seed{0};
    std::size_t max_invalid_attempts_per_turn{1024};
    bool write_json_lines{true};
    bool collect_metrics{false};

    // 再試行の上限を超えた時の扱い。false なら例外で止める。true なら、
    // その手番の側が負けた（投了扱い）として対局を終え、次の対局へ進む。
    bool forfeit_on_retry_limit{false};

    // 対局の時間制御（#454）。既定は無制限で、従来と同じ結果・記録になる
    TimeControl time_control{};

    // 対局者ごとの時間制御（マニフェストの time_control から作る）。値があれば、その対局者だけに
    // time_control の代わりとして適用する。CLI 指定がある時は呼び出し側が空にして time_control を使う
    std::optional<TimeControl> black_time_control;
    std::optional<TimeControl> white_time_control;

    // 時間制御の時計。空なら monotonic clock（steady_clock）を使う。テストで fake clock を注入する
    std::function<SearchDeadline::Clock::time_point()> clock;

    // Optional explicit ID for a single-game Game Record. Empty means the
    // recorder generates a ULID.
    std::string record_game_id;
    // 対局の開始手順（#317）。空なら初期局面から始める。黒から交互に打つ合法手の列で、各対局の
    // 先頭で打ってから AI を呼ぶ。合法でない手や、手順の途中で終局する手順は std::invalid_argument
    std::vector<Position> opening_moves;
};

/*
{
  "責務": { "apply_manifest_time_controls": "マニフェストの time_control を、CLI の指定との優先順位に従って HeadlessConfig へ反映する" },
  "処理": [
    "CLI が時間制御を指定していれば、対局者別の指定を空にする（config.time_control が両対局者に適用される。CLI が優先）",
    "CLI が指定していなければ、各対局者のマニフェストの値をその対局者だけの指定にする（空の側は無制限）"
  ],
  "引数": {
    "config": "反映先",
    "cli_specified": "CLI の第10引数が '-' 以外で指定されたか",
    "black": "黒のマニフェストの time_control",
    "white": "白のマニフェストの time_control"
  },
  "副作用": "config の black_time_control と white_time_control を書き換える"
}
*/
void apply_manifest_time_controls(
    HeadlessConfig& config,
    bool cli_specified,
    const std::optional<TimeControl>& black,
    const std::optional<TimeControl>& white);

/*
{
  "責務": { "HeadlessAICallSample": "AI の1呼び出しの標本。思考時間と、呼び出し時点の石数を持つ（#196 の後続）" },
  "フィールド": {
    "think_us": "この呼び出しの思考時間（マイクロ秒）",
    "discs": "呼び出し時点で盤面にある石の数（黒と白の合計）。局面の段階（slice）を決める"
  },
  "補足": ["標本は1手の試行ごとに作る。不正な提案も呼び出しに含める"]
}
*/
struct HeadlessAICallSample {
    double think_us{};
    std::size_t discs{};
};

/*
{
  "責務": { "HeadlessAIMetrics": "手番側ごとの AI 呼び出しの集計と、標本・不正な提案の記録を表す（#196, #197）" },
  "フィールド": {
    "calls": "AI を呼び出した回数（不正な提案も含む）",
    "total_think_us・max_think_us": "思考時間の合計と最大",
    "call_samples": "呼び出しごとの標本。p50・p95 と slice 集計の元になる",
    "invalid_discs": "Core が受理しなかった提案ごとに、その時点の石数を並べたもの。件数は不正な提案の数",
    "detail_recorded": "標本と不正な提案の記録を取った集計なら true。旧形式の記録は false"
  },
  "補足": ["detail_recorded が false の集計では、標本から作る指標（p50・p95・slice・帰属）を未設定にする"]
}
*/
struct HeadlessAIMetrics {
    std::size_t calls{};
    double total_think_us{};
    double max_think_us{};
    std::uint64_t total_nodes{};
    std::uint64_t total_simulations{};
    std::size_t max_depth{};
    double total_search_effort{};
    std::size_t node_reports{};
    std::size_t simulation_reports{};
    std::size_t depth_reports{};
    std::size_t search_effort_reports{};

    // 呼び出しごとの標本（#197）。collect_metrics が有効な時だけ作る
    std::vector<HeadlessAICallSample> call_samples;
    // 不正な提案ごとの石数（#197）。手番側への帰属に使う
    std::vector<std::size_t> invalid_discs;
    // 標本と不正な提案の記録を取った集計か（#197）
    bool detail_recorded{};
};

/*
{
  "責務": { "HeadlessSummary": "Headless の対局の集計。投了扱いの理由ごとの数を、勝敗とは別に持つ（#194）" },
  "処理": [
    "forfeits は投了扱いの全数を表す。その内訳は timeouts・ai_errors・ai_cancellations（AI の失敗）と、残りの再試行の上限による投了",
    "投了扱いの対局は勝敗にも含める。理由は内訳の項目で区別する"
  ],
  "フィールド": {
    "forfeits": "投了扱いの対局数（再試行の上限・時間切れ・AI の失敗を含む）",
    "timeouts": "時間切れで投了扱いになった対局数",
    "ai_errors": "AI の異常終了などで投了扱いになった対局数",
    "ai_cancellations": "中断で投了扱いになった対局数",
    "invalid_move_attempts": "Core が受理しなかった提案の数（再試行で解消したものも含む）"
  }
}
*/
struct HeadlessSummary {
    std::size_t games{};
    std::size_t black_wins{};
    std::size_t white_wins{};
    std::size_t draws{};
    // 投了扱いになった対局数。勝敗には含まれる。内訳は下の3つと再試行の上限。
    std::size_t forfeits{};
    std::size_t timeouts{};
    std::size_t ai_errors{};
    std::size_t ai_cancellations{};
    std::size_t total_black_discs{};
    std::size_t total_white_discs{};
    std::int64_t total_disc_difference{};
    std::size_t turns{};
    std::size_t ai_calls{};
    std::size_t invalid_move_attempts{};
    std::size_t turns_with_invalid_attempts{};
    std::size_t max_invalid_attempts_in_turn{};
    double total_ai_think_us{};
    double max_ai_think_us{};

    std::uint64_t total_nodes{};
    std::uint64_t total_simulations{};
    std::size_t max_depth{};
    double total_search_effort{};
    std::size_t node_reports{};
    std::size_t simulation_reports{};
    std::size_t depth_reports{};
    std::size_t search_effort_reports{};

    HeadlessAIMetrics black_ai_metrics;
    HeadlessAIMetrics white_ai_metrics;

    std::vector<std::size_t> invalid_attempt_histogram;
};

[[nodiscard]] HeadlessSummary run_games(
    const HeadlessConfig& config,
    AIPackage black,
    AIPackage white,
    std::ostream* dataset_output = nullptr,
    std::ostream* board_state_output = nullptr,
    std::ostream* game_aux_output = nullptr);

[[nodiscard]] HeadlessSummary run_random_games(
    const HeadlessConfig& config,
    std::ostream* dataset_output = nullptr,
    std::ostream* board_state_output = nullptr,
    std::ostream* game_aux_output = nullptr);

}  // namespace kadoka::othello
