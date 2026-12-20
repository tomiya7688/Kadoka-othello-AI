#include "kadoka_othello/search_ablation.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/search_core.hpp"
#include "kadoka_othello/transposition_table.hpp"

namespace kadoka::othello::search_ablation {

namespace {

/*
{
  "責務": { "now_monotonic": "計測用に単調時計の現在時刻を返す" },
  "処理": ["steady_clock の現在時刻を返す"],
  "戻り値": { "time_point": "現在時刻" },
  "副作用": "なし",
  "補足": ["計測専用。結果の正しさの検査には使わない"]
}
*/
std::chrono::steady_clock::time_point now_monotonic() {
    return std::chrono::steady_clock::now();
}

/*
{
  "責務": { "json_string": "文字列を JSON の文字列リテラルとして書けるように逃がす" },
  "処理": ["引用符・バックスラッシュ・改行・タブを逃がし、両端を引用符で囲む"],
  "引数": { "text": "書く文字列" },
  "戻り値": { "string": "JSON の文字列リテラル" },
  "副作用": "なし"
}
*/
std::string json_string(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\t': out += "\\t"; break;
            default: out += c; break;
        }
    }
    out += '"';
    return out;
}

/*
{
  "責務": { "json_double": "浮動小数を固定の桁数（6桁）で書く" },
  "処理": ["報告の再現性のため、固定小数点で6桁に揃える"],
  "引数": { "value": "書く値" },
  "戻り値": { "string": "数値の文字列" },
  "副作用": "なし"
}
*/
std::string json_double(double value) {
    std::ostringstream stream;
    stream.setf(std::ios::fixed);
    stream.precision(6);
    stream << value;
    return stream.str();
}

/*
{
  "責務": { "json_optional": "省略可能な値を JSON に書く。無ければ null" },
  "処理": ["値があれば writer で書き、無ければ null を返す"],
  "引数": { "value": "省略可能な値", "writer": "値を文字列にする関数" },
  "戻り値": { "string": "JSON の値の文字列" },
  "副作用": "なし"
}
*/
template <typename T, typename Writer>
std::string json_optional(const std::optional<T>& value, Writer writer) {
    return value ? writer(*value) : std::string("null");
}

/*
{
  "責務": { "ratio_of": "置換表の参照数に対する割合を返す" },
  "処理": ["分母が0なら空を返す", "それ以外は part / whole を返す"],
  "引数": { "part": "分子", "whole": "分母" },
  "戻り値": { "optional<double>": "割合。分母が0なら空" },
  "副作用": "なし"
}
*/
std::optional<double> ratio_of(std::uint64_t part, std::uint64_t whole) {
    if (whole == 0) return std::nullopt;
    return static_cast<double>(part) / static_cast<double>(whole);
}

/*
{
  "責務": { "read_depth": "反復深化の1回分（指定の深さ）を、渡された上限のもとで読む" },
  "処理": ["search_core::search_root_fixed_depth をそのまま呼ぶ"],
  "引数": {
    "board": "根の盤面",
    "side": "手番",
    "depth": "読む深さ",
    "context": "上限と期限",
    "table": "置換表。null なら使わない"
  },
  "戻り値": { "SearchResult": "読んだ結果" },
  "副作用": "置換表を使う場合は格納する"
}
*/
search_core::SearchResult read_depth(
    const Board& board,
    Player side,
    std::size_t depth,
    const search_core::SearchContext& context,
    TranspositionTable* table) {
    return search_core::search_root_fixed_depth(board, side, depth, context, table);
}

}  // namespace

/*
{
  "責務": { "switch_name": "AblationSwitch の名前を報告用の文字列で返す" },
  "処理": ["列挙子ごとに固定の名前（snake_case）を返す"],
  "引数": { "value": "機能" },
  "戻り値": { "string": "報告 JSON で使う名前" },
  "副作用": "なし"
}
*/
std::string switch_name(AblationSwitch value) {
    switch (value) {
        case AblationSwitch::TranspositionTable: return "transposition_table";
        case AblationSwitch::AlphaBetaVsPvs: return "alpha_beta_vs_pvs";
        case AblationSwitch::MoveOrdering: return "move_ordering";
        case AblationSwitch::IterativeDeepening: return "iterative_deepening";
        case AblationSwitch::Aspiration: return "aspiration";
        case AblationSwitch::ExactThreshold: return "exact_threshold";
        case AblationSwitch::ParityOrdering: return "parity_ordering";
    }
    throw std::invalid_argument("未知の AblationSwitch");
}

/*
{
  "責務": { "mode_name": "BenchmarkMode の名前を報告用の文字列で返す" },
  "処理": ["fixed_depth・fixed_node・fixed_time のいずれかを返す"],
  "引数": { "mode": "計測条件" },
  "戻り値": { "string": "報告 JSON で使う名前" },
  "副作用": "なし"
}
*/
std::string mode_name(BenchmarkMode mode) {
    switch (mode) {
        case BenchmarkMode::FixedDepth: return "fixed_depth";
        case BenchmarkMode::FixedNode: return "fixed_node";
        case BenchmarkMode::FixedTime: return "fixed_time";
    }
    throw std::invalid_argument("未知の BenchmarkMode");
}

/*
{
  "責務": { "compute_percentile": "昇順の標本から、最近順位法で分位点を返す" },
  "処理": [
    "標本が空なら 0 を返す",
    "順位は ceil(p × 件数) を 1 始まりで求め、範囲に収める",
    "標本は引数のコピーを昇順に並べてから使う"
  ],
  "引数": { "samples": "標本（順不同でよい）", "percent": "分位点（0〜100）" },
  "戻り値": { "uint64": "分位点の値" },
  "副作用": "なし"
}
*/
std::uint64_t compute_percentile(std::vector<std::uint64_t> samples, double percent) {
    if (samples.empty()) return 0;
    std::sort(samples.begin(), samples.end());
    const double raw_rank = std::ceil(percent / 100.0 * static_cast<double>(samples.size()));
    // 順位を 1 以上、件数以下に収める
    const auto rank = static_cast<std::size_t>(std::clamp(raw_rank, 1.0, static_cast<double>(samples.size())));
    return samples[rank - 1];
}

/*
{
  "責務": { "run_position": "1局面を指定の条件で読み、計測結果を返す" },
  "処理": [
    "fixed_depth は指定の深さを1回読む",
    "fixed_node・fixed_time は深さ1から反復深化し、上限に達する直前の完了深さを記録する",
    "置換表は局面の最初に1つ作り、繰り返しごとに clear してから使う。tt_enabled が偽なら置換表を渡さない",
    "経過時間は繰り返しごとに測り、latency_ns に積む。ノード数・値・最善手は最後の繰り返しのものを使う"
  ],
  "引数": {
    "entry": "corpus の1局面",
    "config": "比較条件",
    "options": "計測条件"
  },
  "戻り値": { "PositionMetrics": "局面1件分の計測結果" },
  "副作用": "置換表を1つ作って使う",
  "エラー": "std::invalid_argument: repeats が 0 の時"
}
*/
PositionMetrics run_position(
    const benchmark::BenchmarkEntry& entry,
    const AblationConfig& config,
    const RunOptions& options) {
    if (options.repeats == 0) {
        throw std::invalid_argument("repeats は1以上である必要がある");
    }
    PositionMetrics metrics;
    metrics.id = entry.id;
    metrics.category = entry.category;
    metrics.board_size = entry.board.size();

    const std::optional<std::vector<Position>> expected_best =
        entry.exact ? std::optional<std::vector<Position>>(entry.exact->best_moves) : std::nullopt;

    TranspositionTable table(options.tt_entries);
    for (std::size_t repeat = 0; repeat < options.repeats; ++repeat) {
        table.clear();
        TranspositionTable* table_ptr = config.tt_enabled ? &table : nullptr;

        std::uint64_t nodes = 0;
        std::size_t completed = 0;
        std::optional<int> value;
        std::optional<Position> best;

        const auto started = now_monotonic();
        if (options.mode == BenchmarkMode::FixedDepth) {
            // 同じ深さを1回読むだけ。上限は無い
            const auto result = read_depth(entry.board, entry.side, options.depth, {}, table_ptr);
            nodes = result.nodes;
            if (result.is_exact()) {
                completed = options.depth;
                value = result.value;
                best = result.best_move;
            }
        } else {
            // 反復深化。ノード上限は残りを渡し、時間上限は開始時刻を共有して全体で数える
            search_core::SearchContext context;
            if (options.mode == BenchmarkMode::FixedTime) {
                context.budget.max_time_ms = options.max_time_ms;
                context.start = started;
            }
            std::uint64_t remaining = options.max_nodes;
            for (std::size_t depth = 1; depth <= options.depth; ++depth) {
                if (options.mode == BenchmarkMode::FixedNode) {
                    if (remaining == 0) break;
                    context.budget.max_nodes = remaining;
                }
                const auto result = read_depth(entry.board, entry.side, depth, context, table_ptr);
                nodes += result.nodes;
                if (!result.is_exact()) break;
                completed = depth;
                value = result.value;
                best = result.best_move;
                if (options.mode == BenchmarkMode::FixedNode) {
                    remaining -= std::min<std::uint64_t>(remaining, result.nodes);
                }
            }
        }
        const auto elapsed = now_monotonic() - started;
        metrics.latency_ns.push_back(static_cast<std::uint64_t>(
            std::max<std::int64_t>(0, std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count())));

        // 統計は最後の繰り返しのものを残す（同じ条件なら値は繰り返しで変わらない）
        metrics.nodes = nodes;
        metrics.completed_depth = completed;
        metrics.value = value;
        metrics.best_move = best;
        metrics.exact_solved = completed > 0;
        metrics.best_in_expected = std::nullopt;
        if (expected_best && best) {
            metrics.best_in_expected = std::find(expected_best->begin(), expected_best->end(), *best) != expected_best->end();
        }
        const auto& stats = table.stats();
        metrics.tt_probes = config.tt_enabled ? stats.probes : 0;
        metrics.tt_hits = config.tt_enabled ? stats.hits : 0;
        metrics.tt_cutoffs = config.tt_enabled ? stats.cutoffs : 0;
    }
    return metrics;
}

/*
{
  "責務": { "summarize": "局面ごとの計測結果を、条件ごとの集計に変える" },
  "処理": [
    "ノード数の総和・平均、完了深さの平均、exact 解決数を数える",
    "置換表の参照があれば、ヒット率と打ち切り率を割合で出す",
    "latency は全繰り返しの標本を集めて p50・p95・p99 を出す",
    "nodes_per_sec は1回分のノード数の総和に繰り返し数を掛け、総経過時間（秒）で割る。総時間が0なら0"
  ],
  "引数": {
    "config": "比較条件",
    "options": "計測条件",
    "metrics": "局面ごとの計測結果（ID 順）"
  },
  "戻り値": { "ConfigSummary": "集計結果" },
  "副作用": "なし"
}
*/
ConfigSummary summarize(
    const AblationConfig& config,
    const RunOptions& options,
    const std::vector<PositionMetrics>& metrics) {
    ConfigSummary summary;
    summary.config = config.name;
    summary.mode = options.mode;
    summary.positions = metrics.size();

    std::uint64_t completed_total = 0;
    std::uint64_t probes = 0;
    std::uint64_t hits = 0;
    std::uint64_t cutoffs = 0;
    std::uint64_t total_time_ns = 0;
    std::vector<std::uint64_t> samples;
    for (const PositionMetrics& m : metrics) {
        summary.nodes_total += m.nodes;
        completed_total += m.completed_depth;
        if (m.exact_solved) ++summary.exact_solved;
        if (m.best_in_expected) {
            ++summary.best_set_checked;
            if (*m.best_in_expected) ++summary.best_set_matches;
        }
        probes += m.tt_probes;
        hits += m.tt_hits;
        cutoffs += m.tt_cutoffs;
        for (const std::uint64_t ns : m.latency_ns) {
            total_time_ns += ns;
            samples.push_back(ns);
        }
        summary.values.push_back(m.value);
    }
    if (!metrics.empty()) {
        const double count = static_cast<double>(metrics.size());
        summary.nodes_mean = static_cast<double>(summary.nodes_total) / count;
        summary.mean_completed_depth = static_cast<double>(completed_total) / count;
    }
    if (total_time_ns > 0) {
        const double seconds = static_cast<double>(total_time_ns) / 1e9;
        const double nodes_all_repeats = static_cast<double>(summary.nodes_total) * static_cast<double>(options.repeats);
        summary.nodes_per_sec = nodes_all_repeats / seconds;
    }
    summary.latency_p50_ns = compute_percentile(samples, 50.0);
    summary.latency_p95_ns = compute_percentile(samples, 95.0);
    summary.latency_p99_ns = compute_percentile(samples, 99.0);
    summary.tt_hit_rate = ratio_of(hits, probes);
    summary.tt_cutoff_rate = ratio_of(cutoffs, probes);
    return summary;
}

/*
{
  "責務": { "run_benchmark": "corpus 全体を1つの条件・1つの計測条件で計測し、局面ごとの結果と集計を返す（BenchmarkRun）" },
  "処理": [
    "entries の順に run_position を呼ぶ",
    "全局面の結果を summarize に渡して集計する"
  ],
  "引数": {
    "entries": "固定 benchmark corpus の局面",
    "config": "比較条件",
    "options": "計測条件"
  },
  "戻り値": { "BenchmarkRun": "局面ごとの結果と、その集計" },
  "副作用": "置換表を局面ごとに作る"
}
*/
BenchmarkRun run_benchmark(
    const std::vector<benchmark::BenchmarkEntry>& entries,
    const AblationConfig& config,
    const RunOptions& options) {
    BenchmarkRun run;
    run.metrics.reserve(entries.size());
    for (const benchmark::BenchmarkEntry& entry : entries) {
        run.metrics.push_back(run_position(entry, config, options));
    }
    run.summary = summarize(config, options, run.metrics);
    return run;
}

/*
{
  "責務": { "check_tt_correctness": "同じ深さで、置換表あり・なしの値と最善手が一致するかを確かめる（fixed_depth 専用）" },
  "処理": [
    "局面の並びと ID が両方で同じかを確かめる",
    "完了深さ・値・最善手が全局面で一致すれば空を返す",
    "一致しない局面の ID と理由を並べて返す"
  ],
  "引数": { "with_tt": "置換表ありの結果", "without_tt": "置換表なしの結果" },
  "戻り値": { "vector<string>": "不一致の説明。空なら一致" },
  "副作用": "なし"
}
*/
std::vector<std::string> check_tt_correctness(
    const std::vector<PositionMetrics>& with_tt,
    const std::vector<PositionMetrics>& without_tt) {
    std::vector<std::string> problems;
    if (with_tt.size() != without_tt.size()) {
        problems.push_back("局面数が違う: " + std::to_string(with_tt.size()) + " と " + std::to_string(without_tt.size()));
        return problems;
    }
    for (std::size_t i = 0; i < with_tt.size(); ++i) {
        const PositionMetrics& a = with_tt[i];
        const PositionMetrics& b = without_tt[i];
        if (a.id != b.id) {
            problems.push_back("局面の並びが違う: " + a.id + " と " + b.id);
            continue;
        }
        if (a.completed_depth != b.completed_depth) {
            problems.push_back(a.id + ": 完了深さが違う");
        }
        if (a.value != b.value) {
            problems.push_back(a.id + ": 値が違う");
        }
        if (a.best_move != b.best_move) {
            problems.push_back(a.id + ": 最善手が違う");
        }
    }
    return problems;
}

/*
{
  "責務": { "check_regression": "候補の集計が、基準から閾値を超えて悪化していないかを確かめる" },
  "処理": [
    "局面数が違う時は比較せず、違反として報告する",
    "fixed_depth なら、候補のノード数の総和が基準の max_nodes_ratio 倍を超えたら違反とする（基準が0なら候補が0より大きい時に違反）",
    "fixed_node・fixed_time なら、平均完了深さが基準より max_depth_drop を超えて下がったら違反とする"
  ],
  "引数": {
    "baseline": "基準条件の集計",
    "candidate": "候補条件の集計",
    "threshold": "悪化の上限"
  },
  "戻り値": { "vector<string>": "違反の説明。空なら閾値内" },
  "副作用": "なし"
}
*/
std::vector<std::string> check_regression(
    const ConfigSummary& baseline,
    const ConfigSummary& candidate,
    const RegressionThreshold& threshold) {
    std::vector<std::string> violations;
    if (baseline.positions != candidate.positions) {
        violations.push_back("局面数が違うため比較できない: " + std::to_string(baseline.positions) + " と " +
                             std::to_string(candidate.positions));
        return violations;
    }
    if (candidate.mode == BenchmarkMode::FixedDepth) {
        const auto base = static_cast<double>(baseline.nodes_total);
        const auto cand = static_cast<double>(candidate.nodes_total);
        if (base == 0.0 ? cand > 0.0 : cand / base > threshold.max_nodes_ratio) {
            violations.push_back(candidate.config + ": ノード数が基準 " + baseline.config + " の上限を超えた");
        }
    } else {
        const double drop = baseline.mean_completed_depth - candidate.mean_completed_depth;
        if (drop > threshold.max_depth_drop) {
            violations.push_back(candidate.config + ": 平均完了深さが基準 " + baseline.config + " より下がった");
        }
    }
    return violations;
}

/*
{
  "責務": { "unsupported_switches": "まだ search_core に無い機能の一覧を返す" },
  "処理": ["TranspositionTable 以外の AblationSwitch を返す"],
  "戻り値": { "vector<AblationSwitch>": "未実装の機能" },
  "副作用": "なし"
}
*/
std::vector<AblationSwitch> unsupported_switches() {
    return {
        AblationSwitch::AlphaBetaVsPvs,
        AblationSwitch::MoveOrdering,
        AblationSwitch::IterativeDeepening,
        AblationSwitch::Aspiration,
        AblationSwitch::ExactThreshold,
        AblationSwitch::ParityOrdering,
    };
}

namespace {

// 1局面の計測結果を JSON のオブジェクトにする
/*
{
  "責務": { "position_json": "1局面の計測結果を JSON のオブジェクトにする" },
  "処理": ["各欄を決まった順に書く。空の値は null、latency は配列で書く"],
  "引数": { "m": "1局面の計測結果" },
  "戻り値": { "string": "JSON のオブジェクト" },
  "副作用": "なし"
}
*/
std::string position_json(const PositionMetrics& m) {
    std::ostringstream out;
    out << "{\"id\": " << json_string(m.id)
        << ", \"category\": " << json_string(m.category)
        << ", \"board_size\": " << m.board_size
        << ", \"completed_depth\": " << m.completed_depth
        << ", \"value\": " << json_optional(m.value, [](int v) { return std::to_string(v); })
        << ", \"best_move\": "
        << json_optional(m.best_move, [](const Position& p) {
               return "[" + std::to_string(p.row) + ", " + std::to_string(p.col) + "]";
           })
        << ", \"best_in_expected\": "
        << json_optional(m.best_in_expected, [](bool b) { return std::string(b ? "true" : "false"); })
        << ", \"exact_solved\": " << (m.exact_solved ? "true" : "false")
        << ", \"nodes\": " << m.nodes
        << ", \"tt_probes\": " << m.tt_probes
        << ", \"tt_hits\": " << m.tt_hits
        << ", \"tt_cutoffs\": " << m.tt_cutoffs
        << ", \"latency_ns\": [";
    for (std::size_t i = 0; i < m.latency_ns.size(); ++i) {
        if (i > 0) out << ", ";
        out << m.latency_ns[i];
    }
    out << "]}";
    return out.str();
}

// 1条件の集計を JSON のオブジェクトにする
/*
{
  "責務": { "summary_json": "1条件の集計を JSON のオブジェクトにする" },
  "処理": ["各欄を決まった順に書く。置換表の割合が空なら null"],
  "引数": { "s": "条件の集計" },
  "戻り値": { "string": "JSON のオブジェクト" },
  "副作用": "なし"
}
*/
std::string summary_json(const ConfigSummary& s) {
    std::ostringstream out;
    out << "{\"config\": " << json_string(s.config)
        << ", \"mode\": " << json_string(mode_name(s.mode))
        << ", \"positions\": " << s.positions
        << ", \"nodes_total\": " << s.nodes_total
        << ", \"nodes_mean\": " << json_double(s.nodes_mean)
        << ", \"nodes_per_sec\": " << json_double(s.nodes_per_sec)
        << ", \"latency_p50_ns\": " << s.latency_p50_ns
        << ", \"latency_p95_ns\": " << s.latency_p95_ns
        << ", \"latency_p99_ns\": " << s.latency_p99_ns
        << ", \"tt_hit_rate\": " << json_optional(s.tt_hit_rate, json_double)
        << ", \"tt_cutoff_rate\": " << json_optional(s.tt_cutoff_rate, json_double)
        << ", \"mean_completed_depth\": " << json_double(s.mean_completed_depth)
        << ", \"exact_solved\": " << s.exact_solved
        << ", \"best_set_matches\": " << s.best_set_matches
        << ", \"best_set_checked\": " << s.best_set_checked
        << "}";
    return out.str();
}

}  // namespace

/*
{
  "責務": { "serialize_report": "計測結果を機械可読な JSON 文字列にする" },
  "処理": [
    "format・version・盤サイズごとの局面数・未実装の機能の一覧を先頭に書く",
    "各条件の集計を runs の summary に、局面ごとの結果を positions に、ID 順（入力の順）で書く",
    "数値の浮動小数は固定の桁数で書く"
  ],
  "引数": {
    "runs": "条件ごとの計測結果",
    "unsupported": "未実装の機能（報告に残すが結果は作らない）"
  },
  "戻り値": { "string": "JSON 文字列" },
  "副作用": "なし"
}
*/
std::string serialize_report(
    const std::vector<BenchmarkRun>& runs,
    const std::vector<AblationSwitch>& unsupported) {
    std::map<std::size_t, std::size_t> per_size;
    if (!runs.empty()) {
        for (const PositionMetrics& m : runs.front().metrics) ++per_size[m.board_size];
    }
    std::ostringstream out;
    out << "{\n";
    out << "  \"format\": " << json_string(kSearchAblationReportFormat) << ",\n";
    out << "  \"version\": " << kSearchAblationReportVersion << ",\n";
    out << "  \"positions_by_board_size\": {";
    bool first = true;
    for (const auto& [size, count] : per_size) {
        out << (first ? "" : ", ") << json_string(std::to_string(size)) << ": " << count;
        first = false;
    }
    out << "},\n";
    out << "  \"unsupported_switches\": [";
    for (std::size_t i = 0; i < unsupported.size(); ++i) {
        out << (i > 0 ? ", " : "") << json_string(switch_name(unsupported[i]));
    }
    out << "],\n";
    out << "  \"runs\": [\n";
    for (std::size_t r = 0; r < runs.size(); ++r) {
        out << "    {\"summary\": " << summary_json(runs[r].summary) << ",\n";
        out << "     \"positions\": [\n";
        for (std::size_t i = 0; i < runs[r].metrics.size(); ++i) {
            out << "       " << position_json(runs[r].metrics[i])
                << (i + 1 < runs[r].metrics.size() ? ",\n" : "\n");
        }
        out << "     ]}" << (r + 1 < runs.size() ? ",\n" : "\n");
    }
    out << "  ]\n}\n";
    return out.str();
}

}  // namespace kadoka::othello::search_ablation
