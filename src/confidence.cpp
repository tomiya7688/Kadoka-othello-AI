#include "kadoka_othello/confidence.hpp"
#include "kadoka_othello/json_escape.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <limits>
#include <random>
#include <sstream>
#include <string_view>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace kadoka::othello {
namespace {

double clamp01(double value) noexcept {
    if (value < 0.0) return 0.0;
    if (value > 1.0) return 1.0;
    return value;
}

double scaled_confidence(
    const ConfidenceFactors& factors,
    std::string_view key,
    double scale,
    bool inverse = false) {
    const auto value = factors.get(key);
    if (!value) return std::numeric_limits<double>::quiet_NaN();
    if (scale <= 0.0) return std::numeric_limits<double>::quiet_NaN();
    const double normalized = clamp01(*value / scale);
    return inverse ? 1.0 - normalized : normalized;
}

void add_if_present(
    double value,
    double& total,
    std::size_t& count) {
    if (!std::isfinite(value)) return;
    total += clamp01(value);
    ++count;
}

std::size_t find_value_start(
    std::string_view json,
    std::string_view key) {
    const std::string token = "\"" + std::string(key) + "\"";
    std::size_t search_from = 0;
    while (true) {
        const std::size_t key_pos = json.find(token, search_from);
        if (key_pos == std::string_view::npos) {
            throw std::invalid_argument(
                "confidence JSON missing field: " +
                std::string(key));
        }
        std::size_t colon = key_pos + token.size();
        while (colon < json.size() &&
               std::isspace(static_cast<unsigned char>(json[colon]))) {
            ++colon;
        }
        if (colon < json.size() && json[colon] == ':') {
            std::size_t pos = colon + 1;
            while (pos < json.size() &&
                   std::isspace(static_cast<unsigned char>(json[pos]))) {
                ++pos;
            }
            return pos;
        }
        search_from = key_pos + token.size();
    }
}

std::string parse_string_at(
    std::string_view json,
    std::size_t pos) {
    if (pos >= json.size() || json[pos] != '"') {
        throw std::invalid_argument(
            "confidence JSON expected string");
    }
    std::string result;
    for (++pos; pos < json.size(); ++pos) {
        const char ch = json[pos];
        if (ch == '"') return result;
        if (ch != '\\') {
            result += ch;
            continue;
        }
        if (++pos >= json.size()) {
            throw std::invalid_argument(
                "confidence JSON unterminated escape");
        }
        switch (json[pos]) {
            case '\\': result += '\\'; break;
            case '"': result += '"'; break;
            case 'n': result += '\n'; break;
            case 'r': result += '\r'; break;
            case 't': result += '\t'; break;
            default:
                throw std::invalid_argument(
                    "confidence JSON unsupported escape");
        }
    }
    throw std::invalid_argument(
        "confidence JSON unterminated string");
}

std::string read_string(
    std::string_view json,
    std::string_view key) {
    return parse_string_at(json, find_value_start(json, key));
}

std::uint64_t read_uint(
    std::string_view json,
    std::string_view key) {
    std::size_t pos = find_value_start(json, key);
    const std::size_t begin = pos;
    while (pos < json.size() &&
           std::isdigit(static_cast<unsigned char>(json[pos]))) {
        ++pos;
    }
    if (pos == begin) {
        throw std::invalid_argument(
            "confidence JSON expected unsigned integer: " +
            std::string(key));
    }
    return std::stoull(std::string(json.substr(begin, pos - begin)));
}

std::string_view read_object(
    std::string_view json,
    std::string_view key) {
    const std::size_t start = find_value_start(json, key);
    if (start >= json.size() || json[start] != '{') {
        throw std::invalid_argument(
            "confidence JSON expected object: " +
            std::string(key));
    }

    std::size_t depth = 0;
    bool in_string = false;
    bool escaped = false;
    for (std::size_t pos = start; pos < json.size(); ++pos) {
        const char ch = json[pos];
        if (in_string) {
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') in_string = false;
            continue;
        }
        if (ch == '"') {
            in_string = true;
            continue;
        }
        if (ch == '{') ++depth;
        else if (ch == '}') {
            if (--depth == 0) {
                return json.substr(start, pos - start + 1);
            }
        }
    }
    throw std::invalid_argument(
        "confidence JSON object is not closed");
}

ConfidenceFactors parse_factor_object(std::string_view object) {
    ConfidenceFactors factors;
    std::size_t pos = 1;
    while (pos + 1 < object.size()) {
        while (pos + 1 < object.size() &&
               (std::isspace(static_cast<unsigned char>(object[pos])) ||
                object[pos] == ',')) {
            ++pos;
        }
        if (pos + 1 >= object.size() || object[pos] == '}') break;

        const std::string key = parse_string_at(object, pos);
        pos = object.find(':', pos);
        if (pos == std::string_view::npos) {
            throw std::invalid_argument(
                "confidence factors missing colon");
        }
        ++pos;
        while (pos < object.size() &&
               std::isspace(static_cast<unsigned char>(object[pos]))) {
            ++pos;
        }
        const std::size_t begin = pos;
        while (pos < object.size()) {
            const char ch = object[pos];
            if (!(std::isdigit(static_cast<unsigned char>(ch)) ||
                  ch == '-' || ch == '+' || ch == '.' ||
                  ch == 'e' || ch == 'E')) {
                break;
            }
            ++pos;
        }
        if (begin == pos) {
            throw std::invalid_argument(
                "confidence factor must be numeric: " + key);
        }
        factors.set(
            key,
            std::stod(std::string(object.substr(begin, pos - begin))));
    }
    return factors;
}

double factor_or(
    const ConfidenceFactors& factors,
    std::string_view key,
    double fallback) {
    const auto value = factors.get(key);
    return value ? *value : fallback;
}

// 有限かつ0より大きい値だけを受け付ける（盤面size別parameterのscale用）
void require_scale_positive_finite(double value, const char* name) {
    if (!std::isfinite(value) || value <= 0.0) {
        throw std::invalid_argument(
            std::string(name) + " must be positive and finite");
    }
}

// 有限かつ0〜1の値だけを受け付ける（盤面size別parameterの閾値・監査率用）
void require_parameter_unit_interval(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(
            std::string(name) + " must be finite and within [0, 1]");
    }
}

// 盤面size別parameterの値域と順序を検証する
/*
{
  "責務": { "validate_confidence_board_parameters": "盤面size別confidence parameterが評価に使える値域と順序を満たすかを検証する" },
  "処理": [
    "normalize scale と disagreement/variance/gap の scale が有限かつ0より大きいか検証する",
    "閾値と監査率が有限かつ0〜1か検証する",
    "midgame の開始plyが終了ply以下か検証する"
  ],
  "引数": { "parameters": "検証する盤面size別confidence parameter" },
  "副作用": "なし",
  "エラー": "std::invalid_argument: scale が0以下・非有限、閾値や監査率が0〜1外、midgame範囲が逆転している時"
}
*/
void validate_confidence_board_parameters(
    const ConfidenceBoardParameters& parameters) {
    require_scale_positive_finite(parameters.depth_scale, "depth_scale");
    require_scale_positive_finite(parameters.nodes_scale, "nodes_scale");
    require_scale_positive_finite(
        parameters.simulations_scale, "simulations_scale");
    require_scale_positive_finite(
        parameters.candidate_gap_scale, "candidate_gap_scale");
    require_scale_positive_finite(
        parameters.value_disagreement_scale, "value_disagreement_scale");
    require_scale_positive_finite(
        parameters.eval_disagreement_scale, "eval_disagreement_scale");
    require_scale_positive_finite(
        parameters.monte_carlo_variance_scale,
        "monte_carlo_variance_scale");
    require_parameter_unit_interval(
        parameters.high_confidence_threshold,
        "high_confidence_threshold");
    require_parameter_unit_interval(
        parameters.high_confidence_audit_rate,
        "high_confidence_audit_rate");
    if (parameters.midgame_ply_begin > parameters.midgame_ply_end) {
        throw std::invalid_argument(
            "midgame_ply_begin must not exceed midgame_ply_end");
    }
}

}  // namespace

void ConfidenceFactors::set(
    std::string key,
    double value) {
    if (key.empty()) {
        throw std::invalid_argument(
            "confidence factor key must not be empty");
    }
    if (!std::isfinite(value)) {
        throw std::invalid_argument(
            "confidence factor must be finite: " + key);
    }

    for (auto& entry : entries_) {
        if (entry.first == key) {
            entry.second = value;
            return;
        }
    }
    entries_.push_back({std::move(key), value});
}

std::optional<double> ConfidenceFactors::get(
    std::string_view key) const noexcept {
    for (const auto& entry : entries_) {
        if (entry.first == key) return entry.second;
    }
    return std::nullopt;
}

void merge_raw_signals(
    ConfidenceSample& sample,
    const IRawSignalProvider& provider) {
    // providerが導出したfactorを取得する
    const ConfidenceFactors provided = provider.provide(sample);
    for (const auto& entry : provided.entries()) {
        // 既存のsource値は優先し、欠損keyだけを補完する
        if (sample.factors.get(entry.first)) continue;
        // set()で有限値・空でないkeyを再検証してから追加する
        sample.factors.set(entry.first, entry.second);
    }
}

const std::vector<std::pair<std::string, double>>&
ConfidenceFactors::entries() const noexcept {
    return entries_;
}

std::string BaselineConfidenceCalculator::id() const {
    return "kadoka.confidence.baseline.v1";
}

ConfidenceEstimate BaselineConfidenceCalculator::evaluate(
    const ConfidenceSample& sample,
    const ConfidenceBoardParameters& parameters) const {
    if (sample.board_size != parameters.board_size) {
        throw std::invalid_argument(
            "confidence sample/parameter board size mismatch");
    }
    validate_confidence_board_parameters(parameters);

    double evidence_total = 0.0;
    std::size_t evidence_count = 0;

    add_if_present(
        scaled_confidence(
            sample.factors,
            confidence_factor::kSourceRatingDeviation,
            350.0,
            true),
        evidence_total,
        evidence_count);
    add_if_present(
        scaled_confidence(
            sample.factors,
            confidence_factor::kSearchDepth,
            parameters.depth_scale),
        evidence_total,
        evidence_count);
    add_if_present(
        scaled_confidence(
            sample.factors,
            confidence_factor::kNodes,
            parameters.nodes_scale),
        evidence_total,
        evidence_count);
    add_if_present(
        scaled_confidence(
            sample.factors,
            confidence_factor::kSimulations,
            parameters.simulations_scale),
        evidence_total,
        evidence_count);
    add_if_present(
        scaled_confidence(
            sample.factors,
            confidence_factor::kTopCandidateGap,
            parameters.candidate_gap_scale),
        evidence_total,
        evidence_count);
    add_if_present(
        scaled_confidence(
            sample.factors,
            confidence_factor::kPolicyEntropy,
            1.0,
            true),
        evidence_total,
        evidence_count);
    add_if_present(
        scaled_confidence(
            sample.factors,
            confidence_factor::kMultiAiMoveDisagreement,
            1.0,
            true),
        evidence_total,
        evidence_count);
    add_if_present(
        scaled_confidence(
            sample.factors,
            confidence_factor::kMultiAiValueDisagreement,
            parameters.value_disagreement_scale,
            true),
        evidence_total,
        evidence_count);
    add_if_present(
        scaled_confidence(
            sample.factors,
            confidence_factor::kEvalModelDisagreement,
            parameters.eval_disagreement_scale,
            true),
        evidence_total,
        evidence_count);
    add_if_present(
        scaled_confidence(
            sample.factors,
            confidence_factor::kMonteCarloVariance,
            parameters.monte_carlo_variance_scale,
            true),
        evidence_total,
        evidence_count);

    if (const auto exact = sample.factors.get(
            confidence_factor::kExactEndgameAgreement)) {
        add_if_present(
            *exact,
            evidence_total,
            evidence_count);
    }
    if (const auto result = sample.factors.get(
            confidence_factor::kResultConsistency)) {
        add_if_present(
            *result,
            evidence_total,
            evidence_count);
    }

    ConfidenceEstimate estimate;
    estimate.confidence = evidence_count == 0
        ? 0.0
        : clamp01(
            evidence_total /
            static_cast<double>(evidence_count));
    estimate.uncertainty = 1.0 - estimate.confidence;
    estimate.reanalysis_priority = estimate.uncertainty;

    if (const auto disagreement = sample.factors.get(
            confidence_factor::kMultiAiMoveDisagreement)) {
        estimate.reanalysis_priority += 0.75 * clamp01(*disagreement);
    }
    if (const auto disagreement = sample.factors.get(
            confidence_factor::kMultiAiValueDisagreement)) {
        estimate.reanalysis_priority +=
            0.5 * clamp01(
                *disagreement /
                parameters.value_disagreement_scale);
    }
    if (const auto variance = sample.factors.get(
            confidence_factor::kMonteCarloVariance)) {
        estimate.reanalysis_priority +=
            0.5 * clamp01(
                *variance /
                parameters.monte_carlo_variance_scale);
    }
    if (const auto entropy = sample.factors.get(
            confidence_factor::kPolicyEntropy)) {
        estimate.reanalysis_priority +=
            0.5 * clamp01(*entropy);
    }
    if (const auto gap = sample.factors.get(
            confidence_factor::kTopCandidateGap)) {
        estimate.reanalysis_priority +=
            0.5 * (
                1.0 -
                clamp01(
                    *gap /
                    parameters.candidate_gap_scale));
    }

    if (sample.ply >= parameters.midgame_ply_begin &&
        sample.ply <= parameters.midgame_ply_end) {
        estimate.reanalysis_priority += 0.25;
    }

    const double empty_count = factor_or(
        sample.factors,
        confidence_factor::kEmptyCount,
        std::numeric_limits<double>::infinity());
    const bool exact_by_size =
        std::isfinite(empty_count) &&
        empty_count <= static_cast<double>(
            parameters.exact_endgame_empty_threshold);
    const bool exact_reported =
        factor_or(
            sample.factors,
            confidence_factor::kExactEndgameAvailable,
            0.0) >= 0.5;
    estimate.exact_endgame_candidate =
        exact_by_size || exact_reported;

    if (estimate.exact_endgame_candidate) {
        estimate.reanalysis_priority += 0.75;
        if (!sample.factors.get(
                confidence_factor::kExactEndgameAgreement)) {
            estimate.reanalysis_priority += 0.5;
        }
    }

    if (const auto exact = sample.factors.get(
            confidence_factor::kExactEndgameAgreement)) {
        estimate.reanalysis_priority +=
            1.0 - clamp01(*exact);
    }

    return estimate;
}

const ConfidenceBoardParameters&
find_confidence_board_parameters(
    const std::vector<ConfidenceBoardParameters>& parameters,
    std::size_t board_size) {
    for (const auto& item : parameters) {
        if (item.board_size == board_size) return item;
    }
    throw std::invalid_argument(
        "missing confidence parameters for board size " +
        std::to_string(board_size));
}

std::vector<ConfidenceBoardParameters>
default_confidence_board_parameters() {
    ConfidenceBoardParameters six;
    six.board_size = 6;
    six.exact_endgame_empty_threshold = 12;
    six.midgame_ply_begin = 8;
    six.midgame_ply_end = 24;
    six.depth_scale = 10.0;
    six.nodes_scale = 50000.0;
    six.simulations_scale = 5000.0;

    ConfidenceBoardParameters eight;
    eight.board_size = 8;
    eight.exact_endgame_empty_threshold = 14;
    eight.midgame_ply_begin = 14;
    eight.midgame_ply_end = 46;
    eight.depth_scale = 14.0;
    eight.nodes_scale = 150000.0;
    eight.simulations_scale = 15000.0;

    ConfidenceBoardParameters ten;
    ten.board_size = 10;
    ten.exact_endgame_empty_threshold = 10;
    ten.midgame_ply_begin = 20;
    ten.midgame_ply_end = 74;
    ten.depth_scale = 16.0;
    ten.nodes_scale = 250000.0;
    ten.simulations_scale = 25000.0;

    return {six, eight, ten};
}

namespace {
// 監査の抽選値を求める（後方で定義する。planner と同じ FNV-1a + splitmix64 の値）
double audit_draw_value_for_sample(
    std::uint64_t seed,
    std::string_view source_id,
    const ConfidenceSample& sample);
}  // namespace

/*
{
  "責務": { "select_reanalysis_samples": "件数だけの予算で再評価対象を選ぶ互換API。高confidenceの監査は件数の上限で抑え、残りを priority で埋める" },
  "処理": [
    "各候補の推定を求め、盤面parameterの監査率で監査の抽選値を決める（入力の並びに依らない）",
    "監査は抽選値の小さい順に ceil(既定の audit_max_budget_share × max_samples) 件までに絞る",
    "残りの枠を priority の順に埋める（同じ priority なら入力の番号が小さい方）"
  ],
  "引数": {
    "samples": "再評価候補",
    "calculator": "信頼度を求める計算器",
    "parameters": "盤面sizeごとの信頼度parameter",
    "max_samples": "選ぶ件数の上限",
    "seed": "監査の抽選seed（0は1として扱う）"
  },
  "戻り値": { "vector<ReanalysisSelection>": "選ばれた候補（監査分を先に、続けて priority 分）" },
  "副作用": "なし",
  "エラー": "parameters の検証に失敗した時は std::invalid_argument",
  "補足": ["監査の件数は既定の ReanalysisPolicy と同じ式で上限を決めるため、高confidenceが大量でも priority の枠を残す"]
}
*/
std::vector<ReanalysisSelection>
select_reanalysis_samples(
    const std::vector<ConfidenceSample>& samples,
    const IConfidenceCalculator& calculator,
    const std::vector<ConfidenceBoardParameters>& parameters,
    std::size_t max_samples,
    std::uint64_t seed) {
    for (const auto& item : parameters) {
        validate_confidence_board_parameters(item);
    }
    if (max_samples == 0 || samples.empty()) return {};

    struct Candidate {
        std::size_t index{};
        ConfidenceEstimate estimate;
        const ConfidenceBoardParameters* parameters{};
    };

    std::vector<Candidate> candidates;
    candidates.reserve(samples.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto& board_parameters =
            find_confidence_board_parameters(
                parameters,
                samples[i].board_size);
        candidates.push_back(Candidate{
            i,
            calculator.evaluate(samples[i], board_parameters),
            &board_parameters,
        });
    }

    const std::uint64_t draw_seed = seed == 0 ? 1 : seed;
    std::vector<ReanalysisSelection> selected;
    selected.reserve(std::min(max_samples, samples.size()));
    std::vector<bool> used(samples.size(), false);

    // 監査件数の上限は既定の方針の audit_max_budget_share から求める（planner と同じ式）
    const ReanalysisPolicy default_policy;
    const std::size_t audit_cap = std::min(
        max_samples,
        static_cast<std::size_t>(std::ceil(
            default_policy.audit_max_budget_share *
            static_cast<double>(max_samples))));

    // 高confidenceの候補を、監査率を超えない抽選値で選ぶ。入力の並びに依らない
    std::vector<std::pair<double, std::size_t>> drawn;
    for (const Candidate& candidate : candidates) {
        if (candidate.estimate.confidence <
            candidate.parameters->high_confidence_threshold) {
            continue;
        }
        const double rate = clamp01(
            candidate.parameters->high_confidence_audit_rate);
        const double value = audit_draw_value_for_sample(
            draw_seed,
            "",
            samples[candidate.index]);
        if (value >= rate) continue;
        drawn.emplace_back(value, candidate.index);
    }
    // 抽選値の小さい順（同値は番号順）に上限まで監査する
    std::sort(drawn.begin(), drawn.end());
    if (drawn.size() > audit_cap) drawn.resize(audit_cap);

    for (const auto& [value, index] : drawn) {
        (void)value;
        used[index] = true;
        selected.push_back(ReanalysisSelection{
            index,
            candidates[index].estimate,
            true,
        });
    }

    std::stable_sort(
        candidates.begin(),
        candidates.end(),
        [](const Candidate& lhs, const Candidate& rhs) {
            if (lhs.estimate.reanalysis_priority !=
                rhs.estimate.reanalysis_priority) {
                return lhs.estimate.reanalysis_priority >
                    rhs.estimate.reanalysis_priority;
            }
            return lhs.index < rhs.index;
        });

    for (const Candidate& candidate : candidates) {
        if (selected.size() >= max_samples) break;
        if (used[candidate.index]) continue;
        used[candidate.index] = true;
        selected.push_back(ReanalysisSelection{
            candidate.index,
            candidate.estimate,
            false,
        });
    }

    return selected;
}

double normalized_policy_entropy(
    const std::vector<double>& policy) {
    if (policy.size() <= 1) return 0.0;

    double sum = 0.0;
    for (const double value : policy) {
        if (!std::isfinite(value) || value < 0.0) {
            throw std::invalid_argument(
                "policy values must be finite and non-negative");
        }
        sum += value;
    }
    if (sum <= 0.0) {
        throw std::invalid_argument(
            "policy sum must be greater than zero");
    }

    double entropy = 0.0;
    for (const double value : policy) {
        if (value <= 0.0) continue;
        const double probability = value / sum;
        entropy -= probability * std::log(probability);
    }
    return clamp01(
        entropy /
        std::log(static_cast<double>(policy.size())));
}

double move_disagreement(
    const std::vector<Position>& moves) {
    if (moves.size() <= 1) return 0.0;

    std::vector<std::size_t> counts;
    std::vector<Position> unique;
    for (const Position move : moves) {
        bool found = false;
        for (std::size_t i = 0; i < unique.size(); ++i) {
            if (unique[i] == move) {
                ++counts[i];
                found = true;
                break;
            }
        }
        if (!found) {
            unique.push_back(move);
            counts.push_back(1);
        }
    }

    const std::size_t maximum =
        *std::max_element(counts.begin(), counts.end());
    return 1.0 -
        static_cast<double>(maximum) /
        static_cast<double>(moves.size());
}

double value_disagreement_stddev(
    const std::vector<double>& values) {
    if (values.size() <= 1) return 0.0;
    double mean = 0.0;
    for (const double value : values) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument(
                "engine values must be finite");
        }
        mean += value;
    }
    mean /= static_cast<double>(values.size());

    double squared = 0.0;
    for (const double value : values) {
        const double delta = value - mean;
        squared += delta * delta;
    }
    return std::sqrt(
        squared / static_cast<double>(values.size()));
}

double sample_variance(
    const std::vector<double>& values) {
    if (values.size() <= 1) return 0.0;
    double mean = 0.0;
    for (const double value : values) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument(
                "sample values must be finite");
        }
        mean += value;
    }
    mean /= static_cast<double>(values.size());

    double squared = 0.0;
    for (const double value : values) {
        const double delta = value - mean;
        squared += delta * delta;
    }
    return squared /
        static_cast<double>(values.size() - 1);
}

std::string confidence_sample_to_json(
    const ConfidenceSample& sample) {
    if (sample.game_id.empty()) {
        throw std::invalid_argument(
            "confidence sample requires game_id");
    }
    if (sample.board_size != 6 &&
        sample.board_size != 8 &&
        sample.board_size != 10) {
        throw std::invalid_argument(
            "confidence sample board_size must be 6, 8 or 10");
    }

    std::ostringstream out;
    out.precision(17);
    out << "{\"format\":\"" << kConfidenceSampleFormat << "\""
        << ",\"game_id\":\"" << json_escape_string(sample.game_id) << "\""
        << ",\"ply\":" << sample.ply
        << ",\"board_size\":" << sample.board_size
        << ",\"factors\":{";

    const auto& entries = sample.factors.entries();
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (i) out << ',';
        out << "\"" << json_escape_string(entries[i].first)
            << "\":" << entries[i].second;
    }
    out << "}}";
    return out.str();
}

ConfidenceSample parse_confidence_sample_json(
    std::string_view json) {
    if (read_string(json, "format") !=
        kConfidenceSampleFormat) {
        throw std::invalid_argument(
            "unsupported confidence sample format");
    }

    ConfidenceSample sample;
    sample.game_id = read_string(json, "game_id");
    sample.ply = static_cast<std::size_t>(
        read_uint(json, "ply"));
    sample.board_size = static_cast<std::size_t>(
        read_uint(json, "board_size"));
    sample.factors =
        parse_factor_object(read_object(json, "factors"));

    if (sample.game_id.empty()) {
        throw std::invalid_argument(
            "confidence sample requires game_id");
    }
    if (sample.board_size != 6 &&
        sample.board_size != 8 &&
        sample.board_size != 10) {
        throw std::invalid_argument(
            "confidence sample board_size must be 6, 8 or 10");
    }
    return sample;
}

namespace {

// 0〜1の有限値であることを検証し、外れていれば拒否する
void require_unit_interval(double value, std::string_view name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(
            std::string(name) + " must be finite and within [0, 1]");
    }
}

// double を再現可能な文字列へ変換する（hashと版文字列用）
std::string format_double(double value) {
    std::ostringstream out;
    out.precision(17);
    out << value;
    return out.str();
}

// factorを scale で割って0〜1へ正規化する。inverseなら 1 - 値 を返す
// 欠損factorは nullopt を返し、0で埋めない
std::optional<double> unit_factor(
    const ConfidenceFactors& factors,
    std::string_view key,
    double scale,
    bool inverse) {
    // 割る値が正でない場合は設定の誤りとして拒否する
    if (!std::isfinite(scale) || scale <= 0.0) {
        throw std::invalid_argument(
            "score policy scale must be positive and finite");
    }
    const auto value = factors.get(key);
    if (!value) return std::nullopt;
    const double normalized = clamp01(*value / scale);
    return inverse ? 1.0 - normalized : normalized;
}

// 1出力に寄与するfactorを集め、平均と診断情報を作る
class ScoreAccumulator {
public:
    explicit ScoreAccumulator(std::string output)
        : output_(std::move(output)) {}

    // factorの0〜1値を寄与として追加する
    void add(std::string factor, double normalized) {
        ScoreDiagnostic part;
        part.output = output_;
        part.factor = std::move(factor);
        part.normalized = clamp01(normalized);
        parts_.push_back(std::move(part));
    }

    // 寄与を平均して出力値を返し、内訳を診断へ追加する
    // 寄与が1つも無い時は fallback を使い、診断に defaulted を立てる
    double finish(
        double fallback,
        std::vector<ScoreDiagnostic>& diagnostics) const {
        if (parts_.empty()) {
            ScoreDiagnostic none;
            none.output = output_;
            none.factor = "(none)";
            none.normalized = fallback;
            none.contribution = fallback;
            none.defaulted = true;
            diagnostics.push_back(std::move(none));
            return fallback;
        }

        // 平均の各要素の寄与は正規化値を要素数で割った値
        const double count = static_cast<double>(parts_.size());
        double total = 0.0;
        for (const ScoreDiagnostic& part : parts_) {
            total += part.normalized;
            ScoreDiagnostic copy = part;
            copy.contribution = part.normalized / count;
            diagnostics.push_back(std::move(copy));
        }
        return clamp01(total / count);
    }

private:
    std::string output_;
    std::vector<ScoreDiagnostic> parts_;
};

// 探索量（depth・nodes・simulations）のtrustを寄与として集める
void add_search_effort(
    const ConfidenceFactors& factors,
    const ConfidenceBoardParameters& parameters,
    ScoreAccumulator& accumulator,
    bool inverse) {
    const struct {
        const char* key;
        double scale;
    } efforts[] = {
        {confidence_factor::kSearchDepth, parameters.depth_scale},
        {confidence_factor::kNodes, parameters.nodes_scale},
        {confidence_factor::kSimulations, parameters.simulations_scale},
    };
    for (const auto& effort : efforts) {
        // 欠損factorは寄与に含めない
        if (const auto value = unit_factor(
                factors, effort.key, effort.scale, inverse)) {
            accumulator.add(effort.key, *value);
        }
    }
}

// 盤面サイズ別parameterから局面の段階（opening・midgame・endgame）を決める
std::string phase_for_ply(
    std::size_t ply,
    const ConfidenceBoardParameters& parameters) {
    if (ply < parameters.midgame_ply_begin) return "opening";
    if (ply <= parameters.midgame_ply_end) return "midgame";
    return "endgame";
}

}  // namespace

std::string confidence_config_hash(
    const IScorePolicy& policy,
    const IScoreCalibrator& calibrator,
    const ConfidenceBoardParameters& parameters) {
    // 設定を固定順の文字列へ直列化し、変更の有無を追跡できるようにする
    std::ostringstream canonical;
    canonical << policy.id() << '|' << policy.version() << '|'
              << calibrator.id() << '|' << calibrator.version() << '|'
              << parameters.board_size << '|'
              << parameters.exact_endgame_empty_threshold << '|'
              << parameters.midgame_ply_begin << '|'
              << parameters.midgame_ply_end << '|'
              << format_double(parameters.high_confidence_threshold) << '|'
              << format_double(parameters.high_confidence_audit_rate) << '|'
              << format_double(parameters.depth_scale) << '|'
              << format_double(parameters.nodes_scale) << '|'
              << format_double(parameters.simulations_scale) << '|'
              << format_double(parameters.candidate_gap_scale) << '|'
              << format_double(parameters.value_disagreement_scale) << '|'
              << format_double(parameters.eval_disagreement_scale) << '|'
              << format_double(parameters.monte_carlo_variance_scale);

    // FNV-1a 64bit で直列化文字列をhash化する
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char ch : canonical.str()) {
        hash ^= static_cast<unsigned char>(ch);
        hash *= 1099511628211ULL;
    }
    std::ostringstream out;
    out << std::hex << std::setw(16) << std::setfill('0') << hash;
    return out.str();
}

LogisticCalibrator::LogisticCalibrator(double slope, double intercept)
    : slope_(slope), intercept_(intercept) {
    // 傾きと切片は有限値でなければ校正結果が壊れるため拒否する
    if (!std::isfinite(slope_) || !std::isfinite(intercept_)) {
        throw std::invalid_argument(
            "logistic calibrator slope and intercept must be finite");
    }
}

std::string LogisticCalibrator::id() const {
    return "kadoka.calibrator.logistic.v1";
}

std::string LogisticCalibrator::version() const {
    // parameterを版文字列へ含め、設定変更がhashへ反映されるようにする
    return "1.0.0;slope=" + format_double(slope_) +
        ";intercept=" + format_double(intercept_);
}

double LogisticCalibrator::calibrate(double uncalibrated) const {
    // 端の値でlogitが発散しないよう丸める
    constexpr double kEpsilon = 1e-6;
    const double p = std::min(
        std::max(uncalibrated, kEpsilon),
        1.0 - kEpsilon);
    const double logit = std::log(p / (1.0 - p));
    const double z = slope_ * logit + intercept_;
    return 1.0 / (1.0 + std::exp(-z));
}

TemperatureCalibrator::TemperatureCalibrator(double temperature)
    : temperature_(temperature) {
    // 温度は正の有限値のみ受け付ける（0や負は符号反転・ゼロ除算を招く）
    if (!std::isfinite(temperature_) || temperature_ <= 0.0) {
        throw std::invalid_argument(
            "temperature must be positive and finite");
    }
}

std::string TemperatureCalibrator::id() const {
    return "kadoka.calibrator.temperature.v1";
}

std::string TemperatureCalibrator::version() const {
    return "1.0.0;temperature=" + format_double(temperature_);
}

double TemperatureCalibrator::calibrate(double uncalibrated) const {
    // 端の値でlogitが発散しないよう丸める
    constexpr double kEpsilon = 1e-6;
    const double p = std::min(
        std::max(uncalibrated, kEpsilon),
        1.0 - kEpsilon);
    const double logit = std::log(p / (1.0 - p));
    return 1.0 / (1.0 + std::exp(-logit / temperature_));
}

std::string BaselineScorePolicy::id() const {
    return "kadoka.score_policy.baseline.v1";
}

std::string BaselineScorePolicy::version() const {
    return "1.0.0";
}

ScorePolicyOutput BaselineScorePolicy::evaluate(
    const ConfidenceSample& sample,
    const ConfidenceBoardParameters& parameters) const {
    const ConfidenceFactors& f = sample.factors;
    ScorePolicyOutput out;

    // 信頼側の出力: 関係するfactorのtrustの平均（欠損のみなら0）
    ScoreAccumulator value("value_confidence");
    add_search_effort(f, parameters, value, false);
    if (auto x = unit_factor(
            f, confidence_factor::kSourceRatingDeviation, 350.0, true)) {
        value.add(confidence_factor::kSourceRatingDeviation, *x);
    }
    if (auto x = unit_factor(
            f,
            confidence_factor::kMultiAiValueDisagreement,
            parameters.value_disagreement_scale,
            true)) {
        value.add(confidence_factor::kMultiAiValueDisagreement, *x);
    }
    if (auto x = unit_factor(
            f,
            confidence_factor::kMonteCarloVariance,
            parameters.monte_carlo_variance_scale,
            true)) {
        value.add(confidence_factor::kMonteCarloVariance, *x);
    }
    if (auto x = unit_factor(
            f, confidence_factor::kExactEndgameAgreement, 1.0, false)) {
        value.add(confidence_factor::kExactEndgameAgreement, *x);
    }
    if (auto x = unit_factor(
            f, confidence_factor::kResultConsistency, 1.0, false)) {
        value.add(confidence_factor::kResultConsistency, *x);
    }
    out.value_confidence =
        value.finish(0.0, out.diagnostics);

    ScoreAccumulator best("best_move_confidence");
    if (auto x = unit_factor(
            f,
            confidence_factor::kTopCandidateGap,
            parameters.candidate_gap_scale,
            false)) {
        best.add(confidence_factor::kTopCandidateGap, *x);
    }
    if (auto x = unit_factor(
            f,
            confidence_factor::kMultiAiMoveDisagreement,
            1.0,
            true)) {
        best.add(confidence_factor::kMultiAiMoveDisagreement, *x);
    }
    if (auto x = unit_factor(
            f, confidence_factor::kPolicyEntropy, 1.0, true)) {
        best.add(confidence_factor::kPolicyEntropy, *x);
    }
    if (auto x = unit_factor(
            f,
            confidence_factor::kEvalModelDisagreement,
            parameters.eval_disagreement_scale,
            true)) {
        best.add(confidence_factor::kEvalModelDisagreement, *x);
    }
    out.best_move_confidence =
        best.finish(0.0, out.diagnostics);

    // 不確実側の出力: 関係するfactorのriskの平均（欠損のみなら1）
    ScoreAccumulator policy_unc("policy_uncertainty");
    if (auto x = unit_factor(
            f, confidence_factor::kPolicyEntropy, 1.0, false)) {
        policy_unc.add(confidence_factor::kPolicyEntropy, *x);
    }
    if (auto x = unit_factor(
            f,
            confidence_factor::kTopCandidateGap,
            parameters.candidate_gap_scale,
            true)) {
        policy_unc.add(confidence_factor::kTopCandidateGap, *x);
    }
    out.policy_uncertainty =
        policy_unc.finish(1.0, out.diagnostics);

    ScoreAccumulator instability("search_instability");
    if (auto x = unit_factor(
            f,
            confidence_factor::kMonteCarloVariance,
            parameters.monte_carlo_variance_scale,
            false)) {
        instability.add(confidence_factor::kMonteCarloVariance, *x);
    }
    if (auto x = unit_factor(
            f,
            confidence_factor::kMultiAiValueDisagreement,
            parameters.value_disagreement_scale,
            false)) {
        instability.add(confidence_factor::kMultiAiValueDisagreement, *x);
    }
    add_search_effort(f, parameters, instability, true);
    out.search_instability =
        instability.finish(1.0, out.diagnostics);

    ScoreAccumulator disagreement("disagreement");
    if (auto x = unit_factor(
            f,
            confidence_factor::kMultiAiMoveDisagreement,
            1.0,
            false)) {
        disagreement.add(confidence_factor::kMultiAiMoveDisagreement, *x);
    }
    if (auto x = unit_factor(
            f,
            confidence_factor::kMultiAiValueDisagreement,
            parameters.value_disagreement_scale,
            false)) {
        disagreement.add(confidence_factor::kMultiAiValueDisagreement, *x);
    }
    if (auto x = unit_factor(
            f,
            confidence_factor::kEvalModelDisagreement,
            parameters.eval_disagreement_scale,
            false)) {
        disagreement.add(confidence_factor::kEvalModelDisagreement, *x);
    }
    out.disagreement =
        disagreement.finish(1.0, out.diagnostics);

    ScoreAccumulator epistemic("epistemic_uncertainty");
    if (auto x = unit_factor(
            f,
            confidence_factor::kEvalModelDisagreement,
            parameters.eval_disagreement_scale,
            false)) {
        epistemic.add(confidence_factor::kEvalModelDisagreement, *x);
    }
    out.epistemic_uncertainty =
        epistemic.finish(1.0, out.diagnostics);

    // 生成元の信頼が低い（rating偏差が大きい）sampleを分布外側へ倒す
    ScoreAccumulator ood("ood_score");
    if (auto x = unit_factor(
            f, confidence_factor::kSourceRatingDeviation, 350.0, false)) {
        ood.add(confidence_factor::kSourceRatingDeviation, *x);
    }
    out.ood_score = ood.finish(1.0, out.diagnostics);

    // 総合値は信頼側の出力の最小値（最も弱い観点に合わせる）
    struct Binding {
        const char* name;
        double trust;
    };
    const Binding bindings[] = {
        {"value_confidence", out.value_confidence},
        {"best_move_confidence", out.best_move_confidence},
        {"policy_uncertainty", 1.0 - out.policy_uncertainty},
        {"search_instability", 1.0 - out.search_instability},
        {"disagreement", 1.0 - out.disagreement},
        {"epistemic_uncertainty", 1.0 - out.epistemic_uncertainty},
        {"ood_score", 1.0 - out.ood_score},
    };
    const Binding* weakest = &bindings[0];
    for (const Binding& binding : bindings) {
        if (binding.trust < weakest->trust) weakest = &binding;
    }
    out.uncalibrated_routing_score = clamp01(weakest->trust);

    // どの出力が総合値を決めたかを診断へ残す
    ScoreDiagnostic binding_diag;
    binding_diag.output = "uncalibrated_routing_score";
    binding_diag.factor = std::string("min(") + weakest->name + ")";
    binding_diag.normalized = out.uncalibrated_routing_score;
    binding_diag.contribution = out.uncalibrated_routing_score;
    out.diagnostics.push_back(std::move(binding_diag));

    return out;
}

ConfidenceScoreReport calculate_confidence_scores(
    const ConfidenceSample& sample,
    const ConfidenceBoardParameters& parameters,
    const IScorePolicy& policy,
    const IScoreCalibrator& calibrator,
    const std::string& calibration_dataset_id,
    double teacher_quality_min) {
    if (sample.board_size != parameters.board_size) {
        throw std::invalid_argument(
            "confidence sample/parameter board size mismatch");
    }
    // 校正に使ったdatasetが分からない結果は再現できないため作らない
    if (calibration_dataset_id.empty()) {
        throw std::invalid_argument(
            "calibration_dataset_id must not be empty");
    }
    require_unit_interval(teacher_quality_min, "teacher_quality_min");
    if (calibrator.id().empty()) {
        throw std::invalid_argument("calibrator id must not be empty");
    }

    // 未校正のscoreは各値を検証してから次へ渡す
    ConfidenceScoreReport report;
    report.scores = policy.evaluate(sample, parameters);
    require_unit_interval(
        report.scores.value_confidence, "value_confidence");
    require_unit_interval(
        report.scores.best_move_confidence, "best_move_confidence");
    require_unit_interval(
        report.scores.policy_uncertainty, "policy_uncertainty");
    require_unit_interval(
        report.scores.search_instability, "search_instability");
    require_unit_interval(report.scores.disagreement, "disagreement");
    require_unit_interval(
        report.scores.epistemic_uncertainty, "epistemic_uncertainty");
    require_unit_interval(report.scores.ood_score, "ood_score");
    require_unit_interval(
        report.scores.uncalibrated_routing_score,
        "uncalibrated_routing_score");
    for (const ScoreDiagnostic& diagnostic : report.scores.diagnostics) {
        require_unit_interval(
            diagnostic.normalized, "diagnostic normalized");
        require_unit_interval(
            diagnostic.contribution, "diagnostic contribution");
    }

    // 総合値だけを校正へ通す（routingへ渡せるのは校正後の値のみ）
    const double calibrated = calibrator.calibrate(
        report.scores.uncalibrated_routing_score);
    require_unit_interval(calibrated, "calibrated routing score");
    report.routing.final_routing_confidence = calibrated;
    report.routing.calibrator_id = calibrator.id();

    report.metadata.policy_id = policy.id();
    report.metadata.policy_version = policy.version();
    report.metadata.calibrator_id = calibrator.id();
    report.metadata.calibrator_version = calibrator.version();
    report.metadata.calibration_dataset_id = calibration_dataset_id;
    report.metadata.board_size = sample.board_size;
    report.metadata.phase = phase_for_ply(sample.ply, parameters);
    report.metadata.teacher_quality_min = teacher_quality_min;
    report.metadata.config_hash =
        confidence_config_hash(policy, calibrator, parameters);
    return report;
}

bool route_to_trusted_lane(
    const CalibratedRoutingScore& score,
    double threshold) {
    require_unit_interval(threshold, "routing threshold");
    require_unit_interval(
        score.final_routing_confidence, "final_routing_confidence");
    return score.final_routing_confidence >= threshold;
}

namespace {

// 理由の識別子（JSON・provenance用）
const char* reanalysis_reason_name(ReanalysisReason reason) {
    switch (reason) {
        case ReanalysisReason::kRandomAudit: return "random_audit";
        case ReanalysisReason::kLowConfidence: return "low_confidence";
        case ReanalysisReason::kDisagreement: return "disagreement";
        case ReanalysisReason::kCloseCandidate: return "close_candidate";
        case ReanalysisReason::kExactSolvable: return "exact_solvable";
    }
    return "unknown";
}

// 段階の識別子（JSON・provenance用）
const char* reanalysis_stage_name(ReanalysisStage stage) {
    switch (stage) {
        case ReanalysisStage::kRandomAudit: return "random_audit";
        case ReanalysisStage::kSourceFloor: return "source_floor";
        case ReanalysisStage::kPriority: return "priority";
    }
    return "unknown";
}

// 有限かつ0より大きい値だけを受け付ける
void require_positive_finite(double value, std::string_view name) {
    if (!std::isfinite(value) || value <= 0.0) {
        throw std::invalid_argument(
            std::string(name) + " must be positive and finite");
    }
}

// 有限値だけを受け付ける
void require_finite_value(double value, std::string_view name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(
            std::string(name) + " must be finite");
    }
}

// 理由の判定と加点の設定を検証する
/*
{
  "責務": { "validate_reanalysis_policy": "再評価policyの閾値・加点・監査の上下限が有効な範囲かを検証する" },
  "処理": [
    "閾値・加点が有限値か検証する",
    "監査率の下限・上限・件数の割合が0〜1か検証し、下限が上限を超えないか検証する"
  ],
  "引数": { "policy": "検証する再評価policy" },
  "副作用": { "なし": "検証だけを行う" },
  "エラー": { "std::invalid_argument": "非有限値、0〜1外の割合、監査率の下限が上限を超える場合" }
}
*/
void validate_reanalysis_policy(const ReanalysisPolicy& policy) {
    require_finite_value(
        policy.low_confidence_threshold, "low_confidence_threshold");
    require_finite_value(
        policy.disagreement_threshold, "disagreement_threshold");
    require_finite_value(
        policy.close_candidate_gap, "close_candidate_gap");
    require_finite_value(
        policy.low_confidence_bonus, "low_confidence_bonus");
    require_finite_value(
        policy.disagreement_bonus, "disagreement_bonus");
    require_finite_value(
        policy.close_candidate_bonus, "close_candidate_bonus");
    require_finite_value(
        policy.exact_solvable_bonus, "exact_solvable_bonus");
    require_unit_interval(policy.audit_rate_floor, "audit_rate_floor");
    require_unit_interval(
        policy.audit_rate_ceiling, "audit_rate_ceiling");
    require_unit_interval(
        policy.audit_max_budget_share, "audit_max_budget_share");
    if (policy.audit_rate_floor > policy.audit_rate_ceiling) {
        throw std::invalid_argument(
            "audit_rate_floor must not exceed audit_rate_ceiling");
    }
}

// sampleの推定結果から、再評価の理由を決定的に判定する
std::vector<ReanalysisReason> collect_reanalysis_reasons(
    const ConfidenceSample& sample,
    const ConfidenceEstimate& estimate,
    const ReanalysisPolicy& policy) {
    std::vector<ReanalysisReason> reasons;

    if (estimate.confidence < policy.low_confidence_threshold) {
        reasons.push_back(ReanalysisReason::kLowConfidence);
    }

    // 不一致factorのどれか1つが閾値以上なら disagreement とする
    const std::optional<double> disagreement_factors[] = {
        sample.factors.get(
            confidence_factor::kMultiAiMoveDisagreement),
        sample.factors.get(
            confidence_factor::kMultiAiValueDisagreement),
        sample.factors.get(
            confidence_factor::kEvalModelDisagreement),
    };
    for (const auto& value : disagreement_factors) {
        if (value && clamp01(*value) >= policy.disagreement_threshold) {
            reasons.push_back(ReanalysisReason::kDisagreement);
            break;
        }
    }

    const auto gap = sample.factors.get(
        confidence_factor::kTopCandidateGap);
    if (gap && *gap < policy.close_candidate_gap) {
        reasons.push_back(ReanalysisReason::kCloseCandidate);
    }

    const bool agreement_known = sample.factors.get(
        confidence_factor::kExactEndgameAgreement).has_value();
    if (estimate.exact_endgame_candidate &&
        (!policy.exact_solvable_requires_no_agreement ||
         !agreement_known)) {
        reasons.push_back(ReanalysisReason::kExactSolvable);
    }

    return reasons;
}

// 理由の加点を並べ替え値へ足す（priorityの定義は変えない）
double ranking_score_for(
    const ConfidenceEstimate& estimate,
    const std::vector<ReanalysisReason>& reasons,
    const ReanalysisPolicy& policy) {
    double score = estimate.reanalysis_priority;
    for (const ReanalysisReason reason : reasons) {
        switch (reason) {
            case ReanalysisReason::kLowConfidence:
                score += policy.low_confidence_bonus;
                break;
            case ReanalysisReason::kDisagreement:
                score += policy.disagreement_bonus;
                break;
            case ReanalysisReason::kCloseCandidate:
                score += policy.close_candidate_bonus;
                break;
            case ReanalysisReason::kExactSolvable:
                score += policy.exact_solvable_bonus;
                break;
            case ReanalysisReason::kRandomAudit:
                break;
        }
    }
    return score;
}

// 盤面sizeと段階からsliceの識別子を作る（例: 8x8/midgame）
std::string slice_id_for(
    const ConfidenceSample& sample,
    const ConfidenceBoardParameters& parameters) {
    return std::to_string(sample.board_size) + "x" +
        std::to_string(sample.board_size) + "/" +
        phase_for_ply(sample.ply, parameters);
}

/*
{
  "責務": { "plan_ranks_before": "計画の候補の並び順を決める（並べ替え値の降順、同点は source・game・ply・入力順）（#209）" },
  "引数": {
    "lhs": "比べる一方の候補",
    "rhs": "比べるもう一方の候補"
  },
  "戻り値": { "bool": "lhs が rhs より先に並ぶ時 true" },
  "副作用": "なし",
  "補足": ["全候補で同じ全順序になるため、入力の並びや保持の順に依らず同じ選択になる"]
}
*/
template <typename Entry>
bool plan_ranks_before(const Entry& lhs, const Entry& rhs) {
    if (lhs.ranking_score != rhs.ranking_score) {
        return lhs.ranking_score > rhs.ranking_score;
    }
    if (lhs.input.source_id != rhs.input.source_id) {
        return lhs.input.source_id < rhs.input.source_id;
    }
    if (lhs.input.sample.game_id != rhs.input.sample.game_id) {
        return lhs.input.sample.game_id < rhs.input.sample.game_id;
    }
    if (lhs.input.sample.ply != rhs.input.sample.ply) {
        return lhs.input.sample.ply < rhs.input.sample.ply;
    }
    return lhs.index < rhs.index;
}

/*
{
  "責務": { "keep_top_candidates": "上限付きの保持集合へ候補を入れ、上限を超えた時は最も後ろに並ぶ候補を捨てる（#209）" },
  "処理": [
    "上限に達していなければ heap へ入れる",
    "上限に達していて、新しい候補が先頭（最も後ろの候補）より前に並ぶ時だけ、先頭と入れ替える"
  ],
  "引数": {
    "heap": "保持集合（先頭が最も後ろに並ぶ候補の heap）",
    "entry": "入れる候補（右辺値）",
    "limit": "保持する上限。0 の時は何も入れない"
  },
  "戻り値": "なし",
  "副作用": "heap を書き換える",
  "補足": ["保持量は limit で決まり、入力の件数に比例しない"]
}
*/
template <typename Entry>
void keep_top_candidates(
    std::vector<Entry>& heap,
    Entry&& entry,
    std::size_t limit) {
    if (limit == 0) return;
    const auto worst_first = [](const Entry& lhs, const Entry& rhs) {
        return plan_ranks_before(lhs, rhs);
    };
    if (heap.size() < limit) {
        heap.push_back(std::move(entry));
        std::push_heap(heap.begin(), heap.end(), worst_first);
        return;
    }
    if (!plan_ranks_before(entry, heap.front())) return;
    std::pop_heap(heap.begin(), heap.end(), worst_first);
    heap.back() = std::move(entry);
    std::push_heap(heap.begin(), heap.end(), worst_first);
}

/*
{
  "責務": { "audit_draw_value": "監査の抽選に使う一様な値（0以上1未満）を、候補の識別子と seed から決める（#209）" },
  "処理": [
    "source_id・game_id・ply と seed を FNV-1a で混ぜ、splitmix64 の仕上げで散らす",
    "上位53bitを 2^53 で割って [0,1) の値にする"
  ],
  "引数": {
    "seed": "監査の抽選の seed（0 は 1 として扱うこと）",
    "input": "抽選する候補"
  },
  "戻り値": { "double": "0以上1未満の値" },
  "副作用": "なし",
  "補足": ["入力の並び順に依らず、同じ候補と seed なら同じ値になる"]
}
*/
double audit_draw_value_for_sample(
    std::uint64_t seed,
    std::string_view source_id,
    const ConfidenceSample& sample) {
    std::uint64_t hash = 1469598103934665603ULL ^ seed;
    const auto mix_text = [&hash](std::string_view text) {
        for (const unsigned char c : text) {
            hash ^= c;
            hash *= 1099511628211ULL;
        }
        // 項目の区切りを入れ、連結で同じ値にならないようにする
        hash ^= 0xffULL;
        hash *= 1099511628211ULL;
    };
    mix_text(source_id);
    mix_text(sample.game_id);
    mix_text(std::to_string(sample.ply));
    hash += 0x9e3779b97f4a7c15ULL;
    hash = (hash ^ (hash >> 30)) * 0xbf58476d1ce4e5b9ULL;
    hash = (hash ^ (hash >> 27)) * 0x94d049bb133111ebULL;
    hash ^= hash >> 31;
    return static_cast<double>(hash >> 11) *
        (1.0 / 9007199254740992.0);
}

double audit_draw_value(
    std::uint64_t seed,
    const ReanalysisInput& input) {
    return audit_draw_value_for_sample(
        seed,
        input.source_id,
        input.sample);
}

}  // namespace

/*
{
  "責務": { "ReanalysisStreamPlanner": "計画器を作る" },
  "処理": [
    "policy と budget の値を検査し、監査の上限と保持の上限を決める",
    "盤面size別parameterをコピーし、calculator の識別子を控える"
  ],
  "引数": {
    "calculator": "推定に使う calculator",
    "parameters": "盤面size別parameter",
    "policy": "理由の閾値と加点",
    "budget": "件数・計算量・quotaの上限",
    "seed": "監査の抽選の seed"
  },
  "副作用": "なし",
  "エラー": "policy の値・max_compute_cost が不正な時は std::invalid_argument"
}
*/
ReanalysisStreamPlanner::ReanalysisStreamPlanner(
    const IConfidenceCalculator& calculator,
    const std::vector<ConfidenceBoardParameters>& parameters,
    const ReanalysisPolicy& policy,
    const ReanalysisBudget& budget,
    std::uint64_t seed)
    : calculator_(calculator),
      parameters_(parameters),
      policy_(policy),
      budget_(budget),
      seed_(seed == 0 ? 1 : seed),
      calculator_id_(calculator.id()) {
    validate_reanalysis_policy(policy_);
    for (const auto& item : parameters_) {
        validate_confidence_board_parameters(item);
    }
    if (std::isnan(budget_.max_compute_cost) ||
        budget_.max_compute_cost <= 0.0) {
        throw std::invalid_argument(
            "max_compute_cost must be positive");
    }
    // 監査件数の上限と、並べ替えの上位を保持する件数（選択に必要な範囲を覆う）
    audit_cap_ = static_cast<std::size_t>(std::ceil(
        policy_.audit_max_budget_share *
        static_cast<double>(budget_.max_samples)));
    top_limit_ = 2 * budget_.max_samples + audit_cap_;
}

/*
{
  "責務": { "add": "再評価候補を1件受け取り、保持の上限の中で残すかを決める" },
  "処理": [
    "source_id と compute_cost を検査する",
    "候補の推定・理由・並べ替え値を求める（入力の番号は受け取った順）",
    "高confidenceなら監査の抽選を決め、順位の上位・監査・source ごとの上位の heap に入れる"
  ],
  "引数": { "input": "再評価候補" },
  "副作用": "内部の保持集合を更新する",
  "エラー": "source_id が空、または compute_cost が有限かつ正でない時は std::invalid_argument"
}
*/
void ReanalysisStreamPlanner::add(const ReanalysisInput& input) {
    if (input.source_id.empty()) {
        throw std::invalid_argument(
            "reanalysis input requires source_id");
    }
    require_positive_finite(input.compute_cost, "compute_cost");
    const std::size_t index = next_index_++;
    if (budget_.max_samples == 0) return;

    const ConfidenceSample& sample = input.sample;
    const ConfidenceBoardParameters& board_parameters =
        find_confidence_board_parameters(
            parameters_,
            sample.board_size);
    Entry entry;
    entry.index = index;
    entry.input = input;
    entry.estimate = calculator_.evaluate(sample, board_parameters);
    entry.reasons = collect_reanalysis_reasons(
        sample,
        entry.estimate,
        policy_);
    entry.ranking_score = ranking_score_for(
        entry.estimate,
        entry.reasons,
        policy_);
    entry.slice_id = slice_id_for(sample, board_parameters);
    // 監査は高confidenceの候補だけが対象。実効監査率は盤面parameterを上下限で挟んで使う
    if (entry.estimate.confidence >=
        board_parameters.high_confidence_threshold) {
        const double rate = std::clamp(
            clamp01(board_parameters.high_confidence_audit_rate),
            policy_.audit_rate_floor,
            policy_.audit_rate_ceiling);
        entry.drawn = audit_draw_value(seed_, input) < rate;
    }

    const bool drawn = entry.drawn;
    const std::string source_id = input.source_id;
    keep_top_candidates(top_, Entry(entry), top_limit_);
    if (drawn) {
        keep_top_candidates(audit_, Entry(entry), audit_cap_);
    }
    // source 飢餓防止の候補は、監査で使われても次の1件が残るよう監査上限+1 件持つ
    keep_top_candidates(
        per_source_[source_id],
        std::move(entry),
        audit_cap_ + 1);
}

/*
{
  "責務": { "finish": "保持した候補から、予算内の再評価計画を作る" },
  "処理": [
    "保持した候補を重複なく集め、並べ替え順に並べる",
    "監査（抽選された候補のうち上位）→source飢餓防止→priority の順に、件数・計算量・quotaに収まる候補を選ぶ"
  ],
  "戻り値": { "ReanalysisPlan": "選ばれた候補の順序付き計画" },
  "副作用": "なし（何度呼んでも同じ結果）",
  "補足": ["入力を1件も add していない時、または max_samples が 0 の時は空の計画を返す"]
}
*/
ReanalysisPlan ReanalysisStreamPlanner::finish() const {
    ReanalysisPlan plan;
    if (budget_.max_samples == 0 || next_index_ == 0) return plan;

    // 保持した候補を入力の番号で重複なく集め、並べ替え順にする
    std::map<std::size_t, Entry> pool_by_index;
    for (const Entry& entry : top_) {
        pool_by_index.emplace(entry.index, entry);
    }
    for (const Entry& entry : audit_) {
        pool_by_index.emplace(entry.index, entry);
    }
    for (const auto& source : per_source_) {
        for (const Entry& entry : source.second) {
            pool_by_index.emplace(entry.index, entry);
        }
    }
    std::vector<Entry> pool;
    pool.reserve(pool_by_index.size());
    for (auto& item : pool_by_index) {
        pool.push_back(std::move(item.second));
    }
    std::stable_sort(
        pool.begin(),
        pool.end(),
        [](const Entry& lhs, const Entry& rhs) {
            return plan_ranks_before(lhs, rhs);
        });

    std::vector<bool> used(pool.size(), false);
    std::unordered_map<std::string, std::size_t> per_source;
    std::unordered_map<std::string, std::size_t> per_slice;

    // 件数・計算量・quotaに収まるか判定する
    const auto fits = [&](const Entry& entry) {
        if (plan.items.size() >= budget_.max_samples) return false;
        if (plan.used_compute_cost + entry.input.compute_cost >
            budget_.max_compute_cost) {
            return false;
        }
        if (budget_.quota.max_per_source != 0 &&
            per_source[entry.input.source_id] >=
                budget_.quota.max_per_source) {
            return false;
        }
        if (budget_.quota.max_per_slice != 0 &&
            per_slice[entry.slice_id] >=
                budget_.quota.max_per_slice) {
            return false;
        }
        return true;
    };

    // 選択結果を計画へ記録し、予算とquotaの使用量を更新する
    const auto take = [&](std::size_t position,
                          ReanalysisStage stage) {
        const Entry& entry = pool[position];
        used[position] = true;
        plan.used_compute_cost += entry.input.compute_cost;
        ++per_source[entry.input.source_id];
        ++per_slice[entry.slice_id];

        ReanalysisPlanItem item;
        item.input_index = entry.index;
        item.game_id = entry.input.sample.game_id;
        item.ply = entry.input.sample.ply;
        item.source_id = entry.input.source_id;
        item.slice_id = entry.slice_id;
        item.stage = stage;
        item.reasons = entry.reasons;
        item.ranking_score = entry.ranking_score;
        item.estimate = entry.estimate;
        item.compute_cost = entry.input.compute_cost;
        item.calculator_id = calculator_id_;
        plan.items.push_back(std::move(item));
    };

    // 1. 高confidenceのrandom audit。監査件数は audit_cap_ までに抑え、low-confidence 等の枠を食い潰さない
    std::size_t audit_count = 0;
    for (std::size_t position = 0;
         position < pool.size() &&
             audit_count < audit_cap_ &&
             plan.items.size() < budget_.max_samples;
         ++position) {
        Entry& entry = pool[position];
        if (!entry.drawn) continue;
        if (!fits(entry)) continue;
        entry.reasons.insert(
            entry.reasons.begin(),
            ReanalysisReason::kRandomAudit);
        take(position, ReanalysisStage::kRandomAudit);
        ++audit_count;
    }

    // 2. source飢餓防止: 予算内で各sourceに最低1件を割り当てる
    std::unordered_map<std::string, bool> source_served;
    for (std::size_t position = 0;
         position < pool.size() &&
             plan.items.size() < budget_.max_samples;
         ++position) {
        if (used[position]) continue;
        const std::string source = pool[position].input.source_id;
        if (source_served[source]) continue;
        if (!fits(pool[position])) continue;
        take(position, ReanalysisStage::kSourceFloor);
        source_served[source] = true;
    }

    // 3. 残りの枠を ranking 順に、予算に収まる候補で埋める
    for (std::size_t position = 0;
         position < pool.size() &&
             plan.items.size() < budget_.max_samples;
         ++position) {
        if (used[position]) continue;
        if (!fits(pool[position])) continue;
        take(position, ReanalysisStage::kPriority);
    }

    return plan;
}

ReanalysisPlan plan_reanalysis_queue(
    const std::vector<ReanalysisInput>& inputs,
    const IConfidenceCalculator& calculator,
    const std::vector<ConfidenceBoardParameters>& parameters,
    const ReanalysisPolicy& policy,
    const ReanalysisBudget& budget,
    std::uint64_t seed) {
    ReanalysisStreamPlanner planner(
        calculator,
        parameters,
        policy,
        budget,
        seed);
    for (const ReanalysisInput& input : inputs) {
        planner.add(input);
    }
    return planner.finish();
}

std::string reanalysis_plan_to_json(const ReanalysisPlan& plan) {
    std::ostringstream out;
    out << "{\"items\":[";
    for (std::size_t i = 0; i < plan.items.size(); ++i) {
        const ReanalysisPlanItem& item = plan.items[i];
        if (i) out << ',';
        out << "{\"input_index\":" << item.input_index
            << ",\"game_id\":\"" << json_escape_string(item.game_id) << "\""
            << ",\"ply\":" << item.ply
            << ",\"source_id\":\"" << json_escape_string(item.source_id) << "\""
            << ",\"slice_id\":\"" << json_escape_string(item.slice_id) << "\""
            << ",\"stage\":\"" << reanalysis_stage_name(item.stage) << "\""
            << ",\"reasons\":[";
        for (std::size_t r = 0; r < item.reasons.size(); ++r) {
            if (r) out << ',';
            out << "\"" << reanalysis_reason_name(item.reasons[r]) << "\"";
        }
        out << "]"
            << ",\"ranking_score\":" << format_double(item.ranking_score)
            << ",\"confidence\":" << format_double(item.estimate.confidence)
            << ",\"uncertainty\":" << format_double(item.estimate.uncertainty)
            << ",\"reanalysis_priority\":"
            << format_double(item.estimate.reanalysis_priority)
            << ",\"exact_endgame_candidate\":"
            << (item.estimate.exact_endgame_candidate ? "true" : "false")
            << ",\"compute_cost\":" << format_double(item.compute_cost)
            << ",\"calculator_id\":\"" << json_escape_string(item.calculator_id)
            << "\"}";
    }
    out << "],\"used_compute_cost\":"
        << format_double(plan.used_compute_cost) << "}";
    return out.str();
}

}  // namespace kadoka::othello
