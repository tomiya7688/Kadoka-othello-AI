#include "kadoka_othello/evaluator_core.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/sha256.hpp"

namespace kadoka::othello::evalcore {

namespace {

/*
{
  "責務": { "is_valid_id": "識別子が空でなく、小文字英数字と _ . - だけからなるかを確かめる" },
  "引数": { "id": "確かめる識別子" },
  "戻り値": { "bool": "有効なら true" },
  "副作用": "なし"
}
*/
bool is_valid_id(const std::string& id) {
    if (id.empty()) {
        return false;
    }
    return std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
    });
}

/*
{
  "責務": { "format_number": "数値を 17 桁の書式（round-trip できる）で文字列にする" },
  "引数": { "value": "有限の数値" },
  "戻り値": { "string": "文字列" },
  "副作用": "なし"
}
*/
std::string format_number(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

/*
{
  "責務": { "parse_number": "文字列全体を有限の数値として読む" },
  "引数": { "token": "読む文字列" },
  "戻り値": { "double": "数値" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "数値として読めない、または非有限の時" }
}
*/
double parse_number(const std::string& token) {
    char* end = nullptr;
    const double value = std::strtod(token.c_str(), &end);
    if (token.empty() || end == nullptr || *end != '\0' || !std::isfinite(value)) {
        throw std::invalid_argument("evaluator config: invalid number: " + token);
    }
    return value;
}

/*
{
  "責務": { "parse_uint": "文字列全体を符号なし整数として読む" },
  "引数": { "token": "読む文字列" },
  "戻り値": { "uint64_t": "整数" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "整数として読めない時" }
}
*/
std::uint64_t parse_uint(const std::string& token) {
    if (token.empty() || !std::all_of(token.begin(), token.end(), [](char c) { return c >= '0' && c <= '9'; }) ||
        token.size() > 12) {
        throw std::invalid_argument("evaluator config: invalid integer: " + token);
    }
    return std::stoull(token);
}

/*
{
  "責務": { "split_tokens": "文字列を空白で区切ってトークンにする" },
  "引数": { "line": "1 行" },
  "戻り値": { "vector<string>": "トークン" },
  "副作用": "なし"
}
*/
std::vector<std::string> split_tokens(const std::string& line) {
    std::vector<std::string> tokens;
    std::istringstream stream(line);
    std::string token;
    while (stream >> token) {
        tokens.push_back(token);
    }
    return tokens;
}

/*
{
  "責務": { "make_version_string": "評価器の版の文字列を作る" },
  "引数": { "config": "設定" },
  "戻り値": { "string": "evalcore/<schema>:<id>:r<revision>" },
  "副作用": "なし"
}
*/
std::string make_version_string(const EvaluatorConfig& config) {
    return "evalcore/" + std::to_string(config.schema_version) + ":" + config.evaluator_id + ":r" +
           std::to_string(config.evaluator_revision);
}

}  // namespace

std::string EmptiesPhaseDetector::id() const {
    return "empties";
}

double EmptiesPhaseDetector::position(const EvaluationContext& context) const {
    return static_cast<double>(context.empties);
}

FunctionFeature::FunctionFeature(std::string id, std::uint32_t version, Function function)
    : id_(std::move(id)), version_(version), function_(function) {
    // 識別子と関数が不正な feature は作らない
    if (!is_valid_id(id_) || function_ == nullptr) {
        throw std::invalid_argument("FunctionFeature: invalid id or function");
    }
}

std::string FunctionFeature::id() const {
    return id_;
}

std::uint32_t FunctionFeature::version() const {
    return version_;
}

FeatureValue FunctionFeature::evaluate(const EvaluationContext& context) const {
    return function_(context);
}

namespace {

/*
{
  "責務": { "StableFeature": "安定石評価（analyze_stable）を共通 I/F に載せる feature" },
  "フィールド": { "config_": "安定石評価の設定" }
}
*/
class StableFeature final : public IEvalFeature {
public:
    explicit StableFeature(stable::StableConfig config) : config_(std::move(config)) {
        stable::validate_stable_config(config_);
    }
    [[nodiscard]] std::string id() const override { return "stable"; }
    [[nodiscard]] std::uint32_t version() const override { return config_.profile_version; }
    [[nodiscard]] FeatureValue evaluate(const EvaluationContext& context) const override {
        const stable::StableEvaluation evaluation = stable::analyze_stable(*context.board, context.side, config_);
        return FeatureValue{static_cast<double>(evaluation.proven_diff), evaluation.normalized_score};
    }

private:
    stable::StableConfig config_;
};

}  // namespace

std::shared_ptr<IEvalFeature> make_stable_feature(const stable::StableConfig& config) {
    return std::make_shared<StableFeature>(config);
}

void validate_evaluator_config(const EvaluatorConfig& config) {
    if (config.schema_version != kEvalCoreSchemaVersion) {
        throw std::invalid_argument("evaluator config: unsupported schema_version");
    }
    if (!is_valid_id(config.evaluator_id)) {
        throw std::invalid_argument("evaluator config: invalid evaluator_id");
    }
    if (config.evaluator_revision < 1) {
        throw std::invalid_argument("evaluator config: evaluator_revision must be >= 1");
    }
    if (!is_valid_id(config.phase_detector)) {
        throw std::invalid_argument("evaluator config: invalid phase_detector");
    }
    if (config.features.empty()) {
        throw std::invalid_argument("evaluator config: features must not be empty");
    }
    // feature は識別子の昇順・重複なし
    std::set<std::string> feature_ids;
    for (std::size_t i = 0; i < config.features.size(); ++i) {
        const FeatureSetting& feature = config.features[i];
        if (!is_valid_id(feature.id)) {
            throw std::invalid_argument("evaluator config: invalid feature id: " + feature.id);
        }
        if (feature.version < 1) {
            throw std::invalid_argument("evaluator config: feature version must be >= 1: " + feature.id);
        }
        if (i > 0 && !(config.features[i - 1].id < feature.id)) {
            throw std::invalid_argument("evaluator config: features must be sorted and unique: " + feature.id);
        }
        feature_ids.insert(feature.id);
    }
    if (config.profiles.empty()) {
        throw std::invalid_argument("evaluator config: profiles must not be empty");
    }
    for (std::size_t p = 0; p < config.profiles.size(); ++p) {
        const BoardProfile& profile = config.profiles[p];
        if (profile.board_size < 4 || profile.board_size > 32 || profile.board_size % 2 != 0) {
            throw std::invalid_argument("evaluator config: invalid board_size");
        }
        if (p > 0 && !(config.profiles[p - 1].board_size < profile.board_size)) {
            throw std::invalid_argument("evaluator config: profiles must be sorted and unique by board_size");
        }
        if (profile.knots.empty()) {
            throw std::invalid_argument("evaluator config: knots must not be empty");
        }
        for (std::size_t k = 0; k < profile.knots.size(); ++k) {
            const PhaseKnot& knot = profile.knots[k];
            if (!std::isfinite(knot.position)) {
                throw std::invalid_argument("evaluator config: knot position must be finite");
            }
            if (k > 0 && !(profile.knots[k - 1].position < knot.position)) {
                throw std::invalid_argument("evaluator config: knots must be sorted by position and unique");
            }
            // 全 feature の weight が揃い、未知の feature を含まないこと
            if (knot.weights.size() != feature_ids.size()) {
                throw std::invalid_argument("evaluator config: knot weights must cover exactly the declared features");
            }
            for (const auto& [id, weight] : knot.weights) {
                if (feature_ids.count(id) == 0) {
                    throw std::invalid_argument("evaluator config: unknown feature in knot: " + id);
                }
                if (!std::isfinite(weight)) {
                    throw std::invalid_argument("evaluator config: weight must be finite: " + id);
                }
            }
        }
        std::set<std::string> interaction_ids;
        for (const InteractionSpec& interaction : profile.interactions) {
            if (!is_valid_id(interaction.id) || !interaction_ids.insert(interaction.id).second) {
                throw std::invalid_argument("evaluator config: invalid or duplicate interaction id");
            }
            if (feature_ids.count(interaction.feature_a) == 0 || feature_ids.count(interaction.feature_b) == 0) {
                throw std::invalid_argument("evaluator config: interaction references unknown feature");
            }
            if (!std::isfinite(interaction.weight)) {
                throw std::invalid_argument("evaluator config: interaction weight must be finite");
            }
        }
    }
}

std::string evaluator_config_to_text(const EvaluatorConfig& config) {
    validate_evaluator_config(config);
    std::ostringstream out;
    out << "kadoka-evaluator-config " << config.schema_version << '\n';
    out << "evaluator_id " << config.evaluator_id << '\n';
    out << "evaluator_revision " << config.evaluator_revision << '\n';
    out << "phase_detector " << config.phase_detector << '\n';
    for (const FeatureSetting& feature : config.features) {
        out << "feature " << feature.id << ' ' << feature.version << ' ' << (feature.enabled ? 1 : 0) << '\n';
    }
    for (const BoardProfile& profile : config.profiles) {
        out << "profile " << profile.board_size << '\n';
        for (const PhaseKnot& knot : profile.knots) {
            out << "knot " << format_number(knot.position);
            for (const auto& [id, weight] : knot.weights) {
                out << ' ' << id << '=' << format_number(weight);
            }
            out << '\n';
        }
        for (const InteractionSpec& interaction : profile.interactions) {
            out << "interaction " << interaction.id << ' ' << interaction.feature_a << ' ' << interaction.feature_b
                << ' ' << format_number(interaction.weight) << '\n';
        }
    }
    return out.str();
}

EvaluatorConfig evaluator_config_from_text(const std::string& text) {
    EvaluatorConfig config;
    config.phase_detector.clear();
    std::istringstream stream(text);
    std::string line;
    bool header_seen = false;
    while (std::getline(stream, line)) {
        const std::vector<std::string> tokens = split_tokens(line);
        if (tokens.empty()) {
            continue;
        }
        const std::string& key = tokens[0];
        if (!header_seen) {
            if (key != "kadoka-evaluator-config" || tokens.size() != 2) {
                throw std::invalid_argument("evaluator config: missing header");
            }
            config.schema_version = static_cast<std::uint32_t>(parse_uint(tokens[1]));
            header_seen = true;
        } else if (key == "evaluator_id" && tokens.size() == 2) {
            config.evaluator_id = tokens[1];
        } else if (key == "evaluator_revision" && tokens.size() == 2) {
            config.evaluator_revision = static_cast<std::uint32_t>(parse_uint(tokens[1]));
        } else if (key == "phase_detector" && tokens.size() == 2) {
            config.phase_detector = tokens[1];
        } else if (key == "feature" && tokens.size() == 4) {
            const std::uint64_t enabled = parse_uint(tokens[3]);
            if (enabled > 1) {
                throw std::invalid_argument("evaluator config: enabled must be 0 or 1");
            }
            config.features.push_back(
                FeatureSetting{tokens[1], static_cast<std::uint32_t>(parse_uint(tokens[2])), enabled == 1});
        } else if (key == "profile" && tokens.size() == 2) {
            BoardProfile profile;
            profile.board_size = static_cast<std::size_t>(parse_uint(tokens[1]));
            config.profiles.push_back(std::move(profile));
        } else if (key == "knot" && tokens.size() >= 2 && !config.profiles.empty()) {
            PhaseKnot knot;
            knot.position = parse_number(tokens[1]);
            for (std::size_t i = 2; i < tokens.size(); ++i) {
                const std::size_t eq = tokens[i].find('=');
                if (eq == std::string::npos) {
                    throw std::invalid_argument("evaluator config: invalid knot weight: " + tokens[i]);
                }
                const std::string id = tokens[i].substr(0, eq);
                if (!knot.weights.emplace(id, parse_number(tokens[i].substr(eq + 1))).second) {
                    throw std::invalid_argument("evaluator config: duplicate knot weight: " + id);
                }
            }
            config.profiles.back().knots.push_back(std::move(knot));
        } else if (key == "interaction" && tokens.size() == 5 && !config.profiles.empty()) {
            config.profiles.back().interactions.push_back(
                InteractionSpec{tokens[1], tokens[2], tokens[3], parse_number(tokens[4])});
        } else {
            throw std::invalid_argument("evaluator config: unknown or malformed line: " + line);
        }
    }
    if (!header_seen) {
        throw std::invalid_argument("evaluator config: missing header");
    }
    validate_evaluator_config(config);
    return config;
}

std::string evaluator_config_hash(const EvaluatorConfig& config) {
    return "sha256:" + sha256_hex(evaluator_config_to_text(config));
}

double interpolate_weights(const std::vector<PhaseKnot>& knots, double position, const std::string& feature_id) {
    if (knots.empty() || !std::isfinite(position)) {
        throw std::invalid_argument("interpolate_weights: empty knots or non-finite position");
    }
    // knot から feature の weight を取り出す
    const auto weight_of = [&feature_id](const PhaseKnot& knot) {
        const auto found = knot.weights.find(feature_id);
        if (found == knot.weights.end()) {
            throw std::invalid_argument("interpolate_weights: feature missing in knot: " + feature_id);
        }
        return found->second;
    };
    if (position <= knots.front().position) {
        return weight_of(knots.front());
    }
    if (position >= knots.back().position) {
        return weight_of(knots.back());
    }
    // position を挟む隣接 2 knot を探す
    for (std::size_t i = 1; i < knots.size(); ++i) {
        if (position <= knots[i].position) {
            const PhaseKnot& low = knots[i - 1];
            const PhaseKnot& high = knots[i];
            const double t = (position - low.position) / (high.position - low.position);
            return weight_of(low) + (weight_of(high) - weight_of(low)) * t;
        }
    }
    return weight_of(knots.back());
}

Evaluator::Evaluator(
    EvaluatorConfig config,
    std::vector<std::shared_ptr<IEvalFeature>> features,
    std::shared_ptr<IPhaseDetector> detector)
    : config_(std::move(config)), detector_(std::move(detector)) {
    validate_evaluator_config(config_);
    if (!detector_) {
        detector_ = std::make_shared<EmptiesPhaseDetector>();
    }
    if (detector_->id() != config_.phase_detector) {
        throw std::invalid_argument("Evaluator: phase detector does not match config");
    }
    // config の順に feature の実装を対応づける。有効な feature は実装と版が必須
    features_.reserve(config_.features.size());
    for (const FeatureSetting& setting : config_.features) {
        std::shared_ptr<IEvalFeature> found;
        for (const auto& feature : features) {
            if (feature && feature->id() == setting.id) {
                found = feature;
                break;
            }
        }
        if (setting.enabled) {
            if (!found) {
                throw std::invalid_argument("Evaluator: missing feature implementation: " + setting.id);
            }
            if (found->version() != setting.version) {
                throw std::invalid_argument("Evaluator: unknown feature version: " + setting.id);
            }
        }
        features_.push_back(found);
    }
    config_hash_ = evaluator_config_hash(config_);
    version_ = make_version_string(config_);
}

const EvaluatorConfig& Evaluator::config() const noexcept {
    return config_;
}

const std::string& Evaluator::config_hash() const noexcept {
    return config_hash_;
}

const std::string& Evaluator::version() const noexcept {
    return version_;
}

ScoreBreakdown Evaluator::evaluate(const Board& board, Player side) const {
    // 盤面サイズが一致する profile だけを使う（他サイズへ流用しない）
    const BoardProfile* profile = nullptr;
    for (const BoardProfile& candidate : config_.profiles) {
        if (candidate.board_size == board.size()) {
            profile = &candidate;
            break;
        }
    }
    if (profile == nullptr) {
        throw std::invalid_argument("Evaluator: no profile for board size " + std::to_string(board.size()));
    }

    EvaluationContext context;
    context.board = &board;
    context.side = side;
    context.board_size = board.size();
    context.empties = board.count(Cell::Empty);

    ScoreBreakdown result;
    result.evaluator_id = config_.evaluator_id;
    result.evaluator_version = version_;
    result.config_hash = config_hash_;
    result.board_size = board.size();
    result.side = side;
    result.empties = context.empties;
    result.phase_position = detector_->position(context);
    if (!std::isfinite(result.phase_position)) {
        throw std::runtime_error("Evaluator: phase detector returned a non-finite position");
    }

    result.features.reserve(config_.features.size());
    for (std::size_t i = 0; i < config_.features.size(); ++i) {
        const FeatureSetting& setting = config_.features[i];
        FeatureResult feature;
        feature.id = setting.id;
        feature.version = setting.version;
        feature.enabled = setting.enabled;
        // 無効な feature は評価も weight も使わず、寄与を 0 にする
        if (setting.enabled) {
            const FeatureValue value = features_[i]->evaluate(context);
            if (!std::isfinite(value.raw) || !std::isfinite(value.normalized) || value.normalized < -1.0 ||
                value.normalized > 1.0) {
                throw std::runtime_error("Evaluator: feature returned an invalid value: " + setting.id);
            }
            feature.raw = value.raw;
            feature.normalized = value.normalized;
            feature.weight = interpolate_weights(profile->knots, result.phase_position, setting.id);
            feature.contribution = feature.weight * feature.normalized;
        }
        result.features.push_back(std::move(feature));
    }

    result.interactions.reserve(profile->interactions.size());
    for (const InteractionSpec& spec : profile->interactions) {
        InteractionResult interaction;
        interaction.id = spec.id;
        interaction.weight = spec.weight;
        const auto find_feature = [&result](const std::string& id) -> const FeatureResult* {
            for (const FeatureResult& feature : result.features) {
                if (feature.id == id) {
                    return &feature;
                }
            }
            return nullptr;
        };
        const FeatureResult* a = find_feature(spec.feature_a);
        const FeatureResult* b = find_feature(spec.feature_b);
        // どちらかが無効なら寄与は 0
        if (a != nullptr && b != nullptr && a->enabled && b->enabled) {
            interaction.value = a->normalized * b->normalized;
            interaction.contribution = spec.weight * interaction.value;
        }
        result.interactions.push_back(std::move(interaction));
    }

    double total = 0.0;
    for (const FeatureResult& feature : result.features) {
        total += feature.contribution;
    }
    for (const InteractionResult& interaction : result.interactions) {
        total += interaction.contribution;
    }
    if (!std::isfinite(total)) {
        throw std::runtime_error("Evaluator: total score is not finite");
    }
    result.total = total;
    return result;
}

std::vector<CandidateBreakdown> Evaluator::evaluate_candidates(const Board& board, Player side) const {
    std::vector<CandidateBreakdown> candidates;
    for (const Position& move : rules::legal_moves(board, side)) {
        Board after = board;
        rules::apply_move(after, move, side);
        // 着手後の局面を、着手した側の視点で評価する
        candidates.push_back(CandidateBreakdown{move, evaluate(after, side)});
    }
    return candidates;
}

bool breakdown_total_matches(const ScoreBreakdown& breakdown) {
    double total = 0.0;
    for (const FeatureResult& feature : breakdown.features) {
        // 無効な feature の寄与は 0 でなければならない
        if (!feature.enabled && feature.contribution != 0.0) {
            return false;
        }
        total += feature.contribution;
    }
    for (const InteractionResult& interaction : breakdown.interactions) {
        total += interaction.contribution;
    }
    return total == breakdown.total;
}

double to_fixed_color_score(double score, Player side, Player color) noexcept {
    return side == color ? score : -score;
}

std::vector<AIDiagnostic> breakdown_diagnostics(const ScoreBreakdown& breakdown) {
    std::vector<AIDiagnostic> out;
    out.push_back({"evalcore.version", breakdown.evaluator_version});
    out.push_back({"evalcore.config_hash", breakdown.config_hash});
    out.push_back({"evalcore.board_size", std::to_string(breakdown.board_size)});
    out.push_back({"evalcore.empties", std::to_string(breakdown.empties)});
    out.push_back({"evalcore.phase_position", format_number(breakdown.phase_position)});
    for (const FeatureResult& feature : breakdown.features) {
        out.push_back({"evalcore.feature." + feature.id,
                       std::string(feature.enabled ? "on" : "off") + " raw=" + format_number(feature.raw) +
                           " norm=" + format_number(feature.normalized) + " w=" + format_number(feature.weight) +
                           " c=" + format_number(feature.contribution)});
    }
    for (const InteractionResult& interaction : breakdown.interactions) {
        out.push_back({"evalcore.interaction." + interaction.id,
                       "value=" + format_number(interaction.value) + " w=" + format_number(interaction.weight) +
                           " c=" + format_number(interaction.contribution)});
    }
    out.push_back({"evalcore.total", format_number(breakdown.total)});
    return out;
}

}  // namespace kadoka::othello::evalcore
