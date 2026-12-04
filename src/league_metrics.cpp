#include "kadoka_othello/league_metrics.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <string_view>
#include <utility>

namespace kadoka::othello {
namespace {

/*
{
  "責務": { "is_failure_reason": "失敗理由が投了扱い（AI の失敗・再試行の上限）かを調べる（#196）" },
  "引数": { "reason": "対局の失敗理由" },
  "戻り値": { "bool": "timeout・ai_error・ai_cancelled・retry_limit_forfeit なら true" }
}
*/
bool is_failure_reason(LeagueFailureReason reason) noexcept {
    return reason == LeagueFailureReason::Timeout || reason == LeagueFailureReason::AiError ||
           reason == LeagueFailureReason::AiCancelled || reason == LeagueFailureReason::RetryLimitForfeit;
}

/*
{
  "責務": { "add_wdl": "1 対局の結果を勝敗の数に足す（#196）" },
  "引数": { "wdl": "足す先", "result": "1 = 勝ち、0 = 負け、2 = 引き分け" }
}
*/
void add_wdl(LeagueWdl& wdl, int result) noexcept {
    if (result == 1) {
        ++wdl.wins;
    } else if (result == 0) {
        ++wdl.losses;
    } else {
        ++wdl.draws;
    }
}

/*
{
  "責務": { "add_side_ai": "手番側の AI 集計を参加者の集計へ足す（#196）" },
  "処理": [
    "呼び出し数・思考時間は合計と最大を持つ",
    "nodes・simulations・search_effort は報告の件数と合計を別々に持つ",
    "深さは報告があった時だけ最大を取る"
  ],
  "引数": { "target": "足す先の参加者の集計", "side": "手番側の AI 集計" }
}
*/
void add_side_ai(LeagueParticipantMetrics& target, const HeadlessAIMetrics& side) {
    ++target.games_with_ai_metrics;
    target.ai_calls += side.calls;
    target.think_total_us += side.total_think_us;
    target.think_max_us = std::max(target.think_max_us, side.max_think_us);

    target.nodes.reports += side.node_reports;
    target.nodes.total += static_cast<double>(side.total_nodes);
    target.simulations.reports += side.simulation_reports;
    target.simulations.total += static_cast<double>(side.total_simulations);
    target.search_effort.reports += side.search_effort_reports;
    target.search_effort.total += side.total_search_effort;

    if (side.depth_reports > 0) {
        if (!target.max_depth.has_value() || *target.max_depth < side.max_depth) {
            target.max_depth = side.max_depth;
        }
    }
}

/*
{
  "責務": { "finish_participant": "数え終えた参加者の値から、割合と平均を作る（#196）" },
  "処理": [
    "score は勝ち 1・引き分け 0.5 の平均",
    "割合と平均は対局数が 0 でなければ作る（参加者は対局があるものだけ作る）",
    "呼び出しが無い時の平均思考時間は未設定にする"
  ],
  "引数": { "metrics": "値を埋める参加者の集計" }
}
*/
void finish_participant(LeagueParticipantMetrics& metrics) {
    const double games = static_cast<double>(metrics.games);
    metrics.score =
        (static_cast<double>(metrics.overall.wins) + 0.5 * static_cast<double>(metrics.overall.draws)) / games;
    metrics.mean_disc_difference = static_cast<double>(metrics.disc_difference) / games;
    metrics.timeout_rate = static_cast<double>(metrics.timeouts) / games;
    metrics.ai_error_rate = static_cast<double>(metrics.ai_errors) / games;
    metrics.forfeit_rate = static_cast<double>(metrics.retry_limit_forfeits) / games;
    if (metrics.ai_calls > 0) {
        metrics.think_mean_us = metrics.think_total_us / static_cast<double>(metrics.ai_calls);
    }
}

/*
{
  "責務": { "json_text": "文字列を JSON の文字列として書けるように囲む（#196）" },
  "補足": ["参加者 ID は ASCII を想定するが、制御文字と引用符・円記号は必ず逃がす"]
}
*/
std::string json_text(std::string_view value) {
    std::string out = "\"";
    for (const char c : value) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"') {
            out += "\\\"";
        } else if (c == '\\') {
            out += "\\\\";
        } else if (byte < 0x20) {
            std::ostringstream escaped;
            escaped << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(byte);
            out += escaped.str();
        } else {
            out += c;
        }
    }
    out += '"';
    return out;
}

/*
{
  "責務": { "json_number": "有限な数を固定の書式（小数 6 桁）で書く（#196）",
  "処理": ["有限でない値は null にする"] },
  "引数": { "value": "書く値" },
  "戻り値": { "string": "JSON の数または null" }
}
*/
std::string json_number(double value) {
    if (!std::isfinite(value))
        return "null";
    std::ostringstream out;
    out << std::fixed << std::setprecision(6) << value;
    return out.str();
}

/*
{
  "責務": { "json_optional": "未設定の値は null、設定された値は書式つきの数にする（#196）" },
  "引数": { "value": "書く値（未設定なら null）" },
  "戻り値": { "string": "JSON の値" }
}
*/
std::string json_optional(const std::optional<double>& value) {
    return value.has_value() ? json_number(*value) : std::string("null");
}

/*
{
  "責務": { "json_optional_uint": "未設定の整数は null、設定された値は整数にする（#196）" },
  "引数": { "value": "書く値（未設定なら null）" },
  "戻り値": { "string": "JSON の値" }
}
*/
std::string json_optional_uint(const std::optional<std::uint64_t>& value) {
    return value.has_value() ? std::to_string(*value) : std::string("null");
}

/*
{
  "責務": { "json_wdl": "勝ち・負け・引き分けを JSON のオブジェクトにする（#196）" },
  "引数": { "wdl": "書く勝敗" },
  "戻り値": { "string": "{\"wins\":..,\"losses\":..,\"draws\":..}" }
}
*/
std::string json_wdl(const LeagueWdl& wdl) {
    return "{\"wins\":" + std::to_string(wdl.wins) + ",\"losses\":" + std::to_string(wdl.losses) +
           ",\"draws\":" + std::to_string(wdl.draws) + "}";
}

/*
{
  "責務": { "json_total": "報告の件数と合計を JSON のオブジェクトにする。報告が無い時は合計を null にする（#196）" },
  "引数": { "total": "書く件数と合計" },
  "戻り値": { "string": "{\"reports\":..,\"total\":..}" }
}
*/
std::string json_total(const LeagueMetricTotal& total) {
    return "{\"reports\":" + std::to_string(total.reports) +
           ",\"total\":" + (total.reports > 0 ? json_number(total.total) : std::string("null")) + "}";
}

} // namespace

bool league_record_matches(const LeagueGameRecord& game, const LeagueMetricsFilter& filter) noexcept {
    if (filter.board_size.has_value() && game.board_size != *filter.board_size) {
        return false;
    }
    if (filter.time_profile_fingerprint.has_value() &&
        game.time_profile_fingerprint != *filter.time_profile_fingerprint) {
        return false;
    }
    return true;
}

LeagueMetricsSummary summarize_league_games(const std::vector<LeagueGameRecord>& games,
                                            const LeagueMetricsOptions& options) {
    LeagueMetricsSummary summary;
    summary.filter = options.filter;
    summary.input_games = games.size();

    std::map<std::string, LeagueParticipantMetrics> participants;
    std::map<std::pair<std::string, std::string>, LeaguePairMetrics> pairs;

    for (const LeagueGameRecord& game : games) {
        if (!league_record_matches(game, options.filter))
            continue;
        ++summary.used_games;

        const bool black_won = game.outcome == LeagueGameOutcome::BlackWin;
        const bool white_won = game.outcome == LeagueGameOutcome::WhiteWin;
        const bool draw = !black_won && !white_won;

        LeaguePoolMetrics& pool = summary.pool;
        ++pool.games;
        if (black_won)
            ++pool.black_wins;
        if (white_won)
            ++pool.white_wins;
        if (draw)
            ++pool.draws;
        pool.total_black_discs += game.black_discs;
        pool.total_white_discs += game.white_discs;
        pool.turns += game.metrics.turns;
        pool.ai_calls += game.metrics.ai_calls;
        pool.invalid_attempts += game.metrics.invalid_move_attempts;

        const LeagueFailureReason reason = game.failure_reason;
        switch (reason) {
        case LeagueFailureReason::Timeout:
            ++pool.timeouts;
            break;
        case LeagueFailureReason::AiError:
            ++pool.ai_errors;
            break;
        case LeagueFailureReason::AiCancelled:
            ++pool.ai_cancellations;
            break;
        case LeagueFailureReason::RetryLimitForfeit:
            ++pool.retry_limit_forfeits;
            break;
        case LeagueFailureReason::Unknown:
            ++pool.unknown_failure_games;
            break;
        case LeagueFailureReason::None:
            break;
        }

        // 失敗で決まった対局は、失敗した側が負けたものとして数える。引き分けの失敗は帰属できない
        const bool failed = is_failure_reason(reason);
        const bool black_loses = failed && white_won;
        const bool white_loses = failed && black_won;
        const bool unattributed = failed && draw;

        LeagueParticipantMetrics& black = participants[game.black_participant_id];
        LeagueParticipantMetrics& white = participants[game.white_participant_id];
        black.participant_id = game.black_participant_id;
        white.participant_id = game.white_participant_id;

        const auto count_failure = [reason](LeagueParticipantMetrics& side) {
            switch (reason) {
            case LeagueFailureReason::Timeout:
                ++side.timeouts;
                break;
            case LeagueFailureReason::AiError:
                ++side.ai_errors;
                break;
            case LeagueFailureReason::AiCancelled:
                ++side.ai_cancellations;
                break;
            case LeagueFailureReason::RetryLimitForfeit:
                ++side.retry_limit_forfeits;
                break;
            case LeagueFailureReason::None:
            case LeagueFailureReason::Unknown:
                break;
            }
        };

        // 黒の側
        ++black.games;
        const int black_result = black_won ? 1 : (white_won ? 0 : 2);
        add_wdl(black.overall, black_result);
        add_wdl(black.as_black, black_result);
        black.disc_difference +=
            static_cast<std::int64_t>(game.black_discs) - static_cast<std::int64_t>(game.white_discs);
        if (black_loses)
            count_failure(black);
        if (unattributed)
            ++black.unattributed_failures;
        if (game.black_ai_metrics.has_value())
            add_side_ai(black, *game.black_ai_metrics);

        // 白の側
        ++white.games;
        const int white_result = white_won ? 1 : (black_won ? 0 : 2);
        add_wdl(white.overall, white_result);
        add_wdl(white.as_white, white_result);
        white.disc_difference +=
            static_cast<std::int64_t>(game.white_discs) - static_cast<std::int64_t>(game.black_discs);
        if (white_loses)
            count_failure(white);
        if (unattributed)
            ++white.unattributed_failures;
        if (game.white_ai_metrics.has_value())
            add_side_ai(white, *game.white_ai_metrics);

        // 組の直接対決。id の小さい方を first とし、結果と石差を first の側から数える
        const bool black_is_first = game.black_participant_id < game.white_participant_id;
        const std::string& first_id = black_is_first ? game.black_participant_id : game.white_participant_id;
        const std::string& second_id = black_is_first ? game.white_participant_id : game.black_participant_id;
        LeaguePairMetrics& pair = pairs[{first_id, second_id}];
        pair.first_participant_id = first_id;
        pair.second_participant_id = second_id;
        ++pair.games;
        const int first_result = black_is_first ? black_result : white_result;
        add_wdl(pair.first, first_result);
        const std::int64_t first_diff =
            static_cast<std::int64_t>(game.black_discs) - static_cast<std::int64_t>(game.white_discs);
        pair.first_disc_difference += black_is_first ? first_diff : -first_diff;
    }

    if (summary.pool.ai_calls > 0) {
        summary.pool.invalid_attempts_per_ai_call =
            static_cast<double>(summary.pool.invalid_attempts) / static_cast<double>(summary.pool.ai_calls);
    }

    for (auto& [id, metrics] : participants) {
        finish_participant(metrics);
        const auto resource = options.resources.find(id);
        if (resource != options.resources.end()) {
            metrics.resources = resource->second;
        }
        summary.participants.push_back(std::move(metrics));
    }
    for (auto& [key, pair] : pairs) {
        summary.pairs.push_back(std::move(pair));
    }
    return summary;
}

void write_league_summary_json(std::ostream& output, const LeagueMetricsSummary& summary,
                               const std::string& input_fingerprint) {
    std::ostringstream out;
    out << "{\"format\":\"kadoka.league_summary.v1\",\"schema_version\":1";
    out << ",\"input\":{\"games\":" << summary.input_games << ",\"used_games\":" << summary.used_games
        << ",\"fingerprint\":" << (input_fingerprint.empty() ? std::string("null") : json_text(input_fingerprint))
        << "}";
    out << ",\"filter\":{\"board_size\":"
        << (summary.filter.board_size.has_value() ? std::to_string(*summary.filter.board_size) : std::string("null"))
        << ",\"time_profile_fingerprint\":"
        << (summary.filter.time_profile_fingerprint.has_value() ? json_text(*summary.filter.time_profile_fingerprint)
                                                                : std::string("null"))
        << "}";

    const LeaguePoolMetrics& pool = summary.pool;
    out << ",\"pool\":{\"games\":" << pool.games << ",\"black_wins\":" << pool.black_wins
        << ",\"white_wins\":" << pool.white_wins << ",\"draws\":" << pool.draws << ",\"turns\":" << pool.turns
        << ",\"ai_calls\":" << pool.ai_calls << ",\"invalid_attempts\":" << pool.invalid_attempts
        << ",\"invalid_attempts_per_ai_call\":" << json_optional(pool.invalid_attempts_per_ai_call)
        << ",\"total_black_discs\":" << pool.total_black_discs << ",\"total_white_discs\":" << pool.total_white_discs
        << ",\"failures\":{\"timeouts\":" << pool.timeouts << ",\"ai_errors\":" << pool.ai_errors
        << ",\"ai_cancellations\":" << pool.ai_cancellations
        << ",\"retry_limit_forfeits\":" << pool.retry_limit_forfeits
        << ",\"unknown_reason\":" << pool.unknown_failure_games << "}}";

    out << ",\"participants\":[";
    bool first_item = true;
    for (const LeagueParticipantMetrics& p : summary.participants) {
        if (!first_item)
            out << ',';
        first_item = false;
        out << "{\"participant_id\":" << json_text(p.participant_id) << ",\"games\":" << p.games
            << ",\"overall\":" << json_wdl(p.overall) << ",\"as_black\":" << json_wdl(p.as_black)
            << ",\"as_white\":" << json_wdl(p.as_white) << ",\"score\":" << json_number(p.score)
            << ",\"disc_difference\":" << p.disc_difference
            << ",\"mean_disc_difference\":" << json_number(p.mean_disc_difference)
            << ",\"failures\":{\"timeouts\":" << p.timeouts << ",\"ai_errors\":" << p.ai_errors
            << ",\"ai_cancellations\":" << p.ai_cancellations << ",\"retry_limit_forfeits\":" << p.retry_limit_forfeits
            << ",\"unattributed\":" << p.unattributed_failures << "}"
            << ",\"rates\":{\"timeout\":" << json_number(p.timeout_rate)
            << ",\"ai_error\":" << json_number(p.ai_error_rate) << ",\"forfeit\":" << json_number(p.forfeit_rate) << "}"
            << ",\"ai\":{\"games_with_metrics\":" << p.games_with_ai_metrics << ",\"calls\":" << p.ai_calls
            << ",\"think_us\":{\"total\":" << json_number(p.think_total_us)
            << ",\"max\":" << json_number(p.think_max_us) << ",\"mean\":" << json_optional(p.think_mean_us)
            << ",\"p50\":" << json_optional(p.latency_p50_us) << ",\"p95\":" << json_optional(p.latency_p95_us) << "}"
            << ",\"nodes\":" << json_total(p.nodes) << ",\"simulations\":" << json_total(p.simulations)
            << ",\"search_effort\":" << json_total(p.search_effort)
            << ",\"max_depth\":" << (p.max_depth.has_value() ? std::to_string(*p.max_depth) : std::string("null"))
            << "}" << ",\"resources\":{\"model_bytes\":" << json_optional_uint(p.resources.model_bytes)
            << ",\"peak_memory_bytes\":" << json_optional_uint(p.resources.peak_memory_bytes) << "}}";
    }
    out << "]";

    out << ",\"pairs\":[";
    first_item = true;
    for (const LeaguePairMetrics& pair : summary.pairs) {
        if (!first_item)
            out << ',';
        first_item = false;
        out << "{\"first\":" << json_text(pair.first_participant_id)
            << ",\"second\":" << json_text(pair.second_participant_id) << ",\"games\":" << pair.games
            << ",\"first_wins\":" << pair.first.wins << ",\"second_wins\":" << pair.first.losses
            << ",\"draws\":" << pair.first.draws << ",\"first_disc_difference\":" << pair.first_disc_difference << "}";
    }
    out << "]}\n";
    output << out.str();
}

} // namespace kadoka::othello
