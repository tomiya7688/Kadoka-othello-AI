#include "kadoka_othello/league_metrics.hpp"
#include "kadoka_othello/board_size.hpp"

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
  "責務": { "slice_for": "段階の値に対応する集計の場所を返す（#197）" },
  "引数": { "slices": "3 段階の集計", "slice": "段階" },
  "戻り値": { "LeagueSliceMetrics&": "段階に対応する集計への参照" }
}
*/
LeagueSliceMetrics& slice_for(LeaguePhaseSlices& slices, LeagueSlice slice) noexcept {
    switch (slice) {
    case LeagueSlice::Opening:
        return slices.opening;
    case LeagueSlice::Middle:
        return slices.middle;
    case LeagueSlice::Ending:
        return slices.ending;
    }
    return slices.ending;
}

/*
{
  "責務": { "add_side_ai": "手番側の AI 集計を参加者の集計へ足す（#196。標本と帰属は #197）" },
  "引数": {
    "target": "足す先の参加者の集計",
    "side": "手番側の AI 集計",
    "board_size": "対局の盤面の一辺。段階の判定に使う",
    "latencies": "参加者の思考時間の標本の列。標本の記録がある時だけ足す"
  },
  "処理": [
    "呼び出し数・思考時間は合計と最大を持つ",
    "nodes・simulations・search_effort は報告の件数と合計を別々に持つ",
    "深さは報告があった時だけ最大を取る",
    "標本と帰属の記録がある時だけ、p50・p95 の元と段階別の集計を足す"
  ]
}
*/
void add_side_ai(LeagueParticipantMetrics& target, const HeadlessAIMetrics& side, std::size_t board_size,
                 std::vector<double>& latencies) {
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

    // 標本と不正な提案の記録が無い旧形式は、ここで数えない（p50・p95 と slice を未設定のままにする）
    if (!side.detail_recorded) {
        return;
    }
    ++target.detail_games;
    if (!target.slices.has_value()) {
        target.slices.emplace();
    }
    // 呼び出しごとの標本を、思考時間の列と段階ごとの集計へ足す
    for (const HeadlessAICallSample& sample : side.call_samples) {
        latencies.push_back(sample.think_us);
        ++target.latency_samples;
        LeagueSliceMetrics& slice = slice_for(*target.slices, league_slice_for_discs(sample.discs, board_size));
        ++slice.calls;
        slice.think_total_us += sample.think_us;
    }
    // 不正な提案は、提案した側の参加者と、その時点の段階へ帰属させる
    for (const std::size_t discs : side.invalid_discs) {
        ++target.invalid_attempts;
        LeagueSliceMetrics& slice = slice_for(*target.slices, league_slice_for_discs(discs, board_size));
        ++slice.invalid_attempts;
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
    // 不正の割合は、標本のある呼び出し数で割る（標本が無い時は未設定）（#197）
    if (metrics.latency_samples > 0) {
        metrics.invalid_attempts_per_ai_call =
            static_cast<double>(metrics.invalid_attempts) / static_cast<double>(metrics.latency_samples);
    }
    if (metrics.slices.has_value()) {
        for (LeagueSliceMetrics* slice : {&metrics.slices->opening, &metrics.slices->middle, &metrics.slices->ending}) {
            if (slice->calls > 0) {
                slice->think_mean_us = slice->think_total_us / static_cast<double>(slice->calls);
            }
        }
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
/*
{
  "責務": { "json_slice": "段階 1 つ分の集計を JSON のオブジェクトにする（#197）" },
  "引数": { "slice": "段階の集計" },
  "戻り値": { "string": "{calls・invalid_attempts・think_us} の JSON 文字列" }
}
*/
std::string json_slice(const LeagueSliceMetrics& slice) {
    std::ostringstream out;
    out << "{\"calls\":" << slice.calls << ",\"invalid_attempts\":" << slice.invalid_attempts
        << ",\"think_us\":{\"total\":" << json_number(slice.think_total_us)
        << ",\"mean\":" << json_optional(slice.think_mean_us) << "}}";
    return out.str();
}

/*
{
  "責務": { "json_slices": "参加者の段階別の集計を JSON にする。記録が無い時は null（#197）" },
  "引数": { "slices": "段階別の集計。未設定なら記録が無い" },
  "戻り値": { "string": "{opening・middle・ending} の JSON 文字列、または null" }
}
*/
std::string json_slices(const std::optional<LeaguePhaseSlices>& slices) {
    if (!slices.has_value()) {
        return "null";
    }
    return "{\"opening\":" + json_slice(slices->opening) + ",\"middle\":" + json_slice(slices->middle) +
           ",\"ending\":" + json_slice(slices->ending) + "}";
}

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

/*
{
  "責務": { "league_slice_for_discs": "石数から局面の段階を決める（#197）" },
  "処理": [
    "盤面のマス数に対する石数の割合を、3 倍して比べる（整数の比較で割り切れない誤差を避ける）",
    "1/3 未満は Opening、2/3 未満は Middle、それ以外は Ending"
  ],
  "引数": { "discs": "呼び出し時点の石数（黒と白の合計）", "board_size": "盤面の一辺" },
  "戻り値": { "LeagueSlice": "局面の段階" }
}
*/
LeagueSlice league_slice_for_discs(std::size_t discs, std::size_t board_size) noexcept {
    const std::size_t cells = saturating_square_cell_count(board_size);
    // 石数の 3 倍と、マス数の 1 倍・2 倍を比べる
    if (discs * 3 < cells) {
        return LeagueSlice::Opening;
    }
    if (discs * 3 < cells * 2) {
        return LeagueSlice::Middle;
    }
    return LeagueSlice::Ending;
}

/*
{
  "責務": { "nearest_rank_percentile": "標本の最近傍順位のパーセンタイルを返す（#197）" },
  "処理": [
    "標本を昇順に並べ、順位 ceil(percent * n / 100) の値を返す（1 始まり）",
    "補間はしないため、同じ標本からは常に同じ値になる"
  ],
  "引数": { "samples": "標本の列（並びは問わない）", "percent": "0 より大きく 100 以下の百分率" },
  "戻り値": { "optional<double>": "標本が 1 つ以上ある時の値。空なら未設定" }
}
*/
std::optional<double> nearest_rank_percentile(std::vector<double> samples, std::size_t percent) {
    if (samples.empty()) {
        return std::nullopt;
    }
    std::sort(samples.begin(), samples.end());
    // 整数の切り上げで順位を求める。浮動小数の誤差を避けるため
    const std::size_t n = samples.size();
    std::size_t rank = (percent * n + 99) / 100;
    rank = std::clamp<std::size_t>(rank, 1, n);
    return samples[rank - 1];
}

LeagueMetricsSummary summarize_league_games(const std::vector<LeagueGameRecord>& games,
                                            const LeagueMetricsOptions& options) {
    LeagueMetricsSummary summary;
    summary.filter = options.filter;
    summary.input_games = games.size();

    std::map<std::string, LeagueParticipantMetrics> participants;
    std::map<std::pair<std::string, std::string>, LeaguePairMetrics> pairs;
    // 参加者ごとの思考時間の標本（p50・p95 の元。#197）
    std::map<std::string, std::vector<double>> latencies;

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
            add_side_ai(black, *game.black_ai_metrics, game.board_size, latencies[black.participant_id]);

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
            add_side_ai(white, *game.white_ai_metrics, game.board_size, latencies[white.participant_id]);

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
        // 標本が無ければ p50・p95 は未設定のまま（#197）
        const auto found = latencies.find(id);
        if (found != latencies.end()) {
            metrics.latency_p50_us = nearest_rank_percentile(found->second, 50);
            metrics.latency_p95_us = nearest_rank_percentile(found->second, 95);
        }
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
            << ",\"search_effort\":" << json_total(p.search_effort) << ",\"max_depth\":"
            << (p.max_depth.has_value() ? std::to_string(*p.max_depth) : std::string("null"))
            // 標本と帰属の記録に基づく項目（#197）。記録が無い時は件数 0 と未設定で示す
            << ",\"detail_games\":" << p.detail_games << ",\"latency_samples\":" << p.latency_samples
            << ",\"invalid_attempts\":" << p.invalid_attempts
            << ",\"invalid_attempts_per_ai_call\":" << json_optional(p.invalid_attempts_per_ai_call)
            << ",\"slices\":" << json_slices(p.slices) << "}"
            << ",\"resources\":{\"model_bytes\":" << json_optional_uint(p.resources.model_bytes)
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
