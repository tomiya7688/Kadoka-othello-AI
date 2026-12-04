#include "kadoka_othello/confidence.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <limits>
#include <random>
#include <sstream>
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

std::string escape_json(std::string_view value) {
    std::string escaped;
    escaped.reserve(value.size() + 8);
    for (const char ch : value) {
        switch (ch) {
            case '\\': escaped += "\\\\"; break;
            case '"': escaped += "\\\""; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default: escaped += ch; break;
        }
    }
    return escaped;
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

std::vector<ReanalysisSelection>
select_reanalysis_samples(
    const std::vector<ConfidenceSample>& samples,
    const IConfidenceCalculator& calculator,
    const std::vector<ConfidenceBoardParameters>& parameters,
    std::size_t max_samples,
    std::uint64_t seed) {
    if (max_samples == 0 || samples.empty()) return {};

    struct Candidate {
        std::size_t index{};
        ConfidenceEstimate estimate;
        const ConfidenceBoardParameters* parameters{};
        bool audited{false};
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
            false,
        });
    }

    std::mt19937_64 rng(seed == 0 ? 1 : seed);
    std::vector<ReanalysisSelection> selected;
    selected.reserve(std::min(max_samples, samples.size()));
    std::vector<bool> used(samples.size(), false);

    // Audit high-confidence samples independently before priority filling.
    for (Candidate& candidate : candidates) {
        if (selected.size() >= max_samples) break;
        if (candidate.estimate.confidence <
            candidate.parameters->high_confidence_threshold) {
            continue;
        }
        const double rate = clamp01(
            candidate.parameters->high_confidence_audit_rate);
        std::bernoulli_distribution audit(rate);
        if (!audit(rng)) continue;

        candidate.audited = true;
        used[candidate.index] = true;
        selected.push_back(ReanalysisSelection{
            candidate.index,
            candidate.estimate,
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
        << ",\"game_id\":\"" << escape_json(sample.game_id) << "\""
        << ",\"ply\":" << sample.ply
        << ",\"board_size\":" << sample.board_size
        << ",\"factors\":{";

    const auto& entries = sample.factors.entries();
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (i) out << ',';
        out << "\"" << escape_json(entries[i].first)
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

}  // namespace kadoka::othello
