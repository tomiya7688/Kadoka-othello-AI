#include "kadoka_othello/promotion.hpp"
#include "kadoka_othello/json_escape.hpp"
#include "kadoka_othello/json_reader.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "kadoka_othello/game_record.hpp"

namespace kadoka::othello {
namespace {

bool supported_board_size(std::size_t size) noexcept {
    return size == 6 || size == 8 || size == 10;
}

/*
{
  "責務": { "validate_optional_threshold": "任意の double 閾値が有限かつ許容範囲内かを検証する" },
  "処理": [
    "値が未設定なら何もしない",
    "NaN/Infを含む非有限値を拒否する",
    "許容範囲の外にある値を拒否する"
  ],
  "引数": {
    "value": "検証する任意の閾値（未設定可）",
    "name": "エラーメッセージに出す閾値名",
    "min_value": "許容する最小値（下限なしは -inf）",
    "max_value": "許容する最大値（上限なしは +inf）"
  },
  "戻り値": [],
  "エラー": { "std::invalid_argument": "値が非有限、または許容範囲外" },
  "補足": [
    "NaNは比較がすべてfalseになるため、閾値判定を素通りさせる。ここで必ず拒否する",
    "範囲の境界値そのものは許容する"
  ]
}
*/
void validate_optional_threshold(
    const std::optional<double>& value,
    const char* name,
    double min_value,
    double max_value) {
    // 未設定の閾値は判定に使われないため検証不要
    if (!value) {
        return;
    }
    // NaNは比較がすべてfalseになり、閾値判定を素通りするため非有限値として拒否する
    if (!std::isfinite(*value) ||
        *value < min_value ||
        *value > max_value) {
        throw std::invalid_argument(
            std::string("promotion ") + name +
            " must be finite and within its allowed range");
    }
}

/*
{
  "責務": { "validate_profile": "昇格プロファイルの設定値を評価前に一括検証する" },
  "処理": [
    "profile_id・board_sizes・games_per_colorなど基本項目を検証する",
    "必須の閾値を検証する",
    "任意の閾値をそれぞれの値域で検証する（NaN/Infの迂回を防ぐ）",
    "tuning_targetsの一意性を検証する"
  ],
  "引数": { "profile": "検証対象の昇格プロファイル" },
  "戻り値": [],
  "エラー": { "std::invalid_argument": "いずれかの設定値が不正" },
  "補足": [
    "register_profile・decide_promotion・evaluate_candidate_generation から呼ばれ、評価開始前に不正値を拒否する"
  ]
}
*/
void validate_profile(const PromotionProfile& profile) {
    if (profile.profile_id.empty()) {
        throw std::invalid_argument(
            "promotion profile_id must not be empty");
    }
    if (profile.board_sizes.empty()) {
        throw std::invalid_argument(
            "promotion profile requires board_sizes");
    }
    if (profile.games_per_color == 0) {
        throw std::invalid_argument(
            "promotion games_per_color must be greater than zero");
    }
    if (!std::isfinite(profile.confidence_z) ||
        profile.confidence_z < 0.0) {
        throw std::invalid_argument(
            "promotion confidence_z must be finite and non-negative");
    }

    std::unordered_set<std::size_t> sizes;
    for (const std::size_t size : profile.board_sizes) {
        if (!supported_board_size(size)) {
            throw std::invalid_argument(
                "promotion board size must be 6, 8 or 10");
        }
        if (!sizes.insert(size).second) {
            throw std::invalid_argument(
                "promotion profile contains duplicate board size");
        }
    }

    if (profile.thresholds.min_games_per_board == 0) {
        throw std::invalid_argument(
            "promotion min_games_per_board must be greater than zero");
    }
    if (!std::isfinite(profile.thresholds.min_score_rate) ||
        profile.thresholds.min_score_rate < 0.0 ||
        profile.thresholds.min_score_rate > 1.0) {
        throw std::invalid_argument(
            "promotion min_score_rate must be within 0..1");
    }
    if (!std::isfinite(
            profile.thresholds.min_confidence_lower_bound) ||
        profile.thresholds.min_confidence_lower_bound < 0.0 ||
        profile.thresholds.min_confidence_lower_bound > 1.0) {
        throw std::invalid_argument(
            "promotion confidence lower bound must be within 0..1");
    }

    // 任意の閾値は未設定なら判定に使われないが、設定されていれば値域を検証する
    constexpr double kNegativeInfinity =
        -std::numeric_limits<double>::infinity();
    constexpr double kPositiveInfinity =
        std::numeric_limits<double>::infinity();
    const PromotionThresholds& thresholds = profile.thresholds;

    // 符号や単位に制約のない差分・レーティング系は有限値のみ許可する
    validate_optional_threshold(
        thresholds.min_rating_delta,
        "min_rating_delta",
        kNegativeInfinity, kPositiveInfinity);
    validate_optional_threshold(
        thresholds.min_average_disc_difference,
        "min_average_disc_difference",
        kNegativeInfinity, kPositiveInfinity);

    // 時間・速度は負値だと閾値の意味が壊れるため非負に限定する
    validate_optional_threshold(
        thresholds.max_average_think_us,
        "max_average_think_us",
        0.0, kPositiveInfinity);
    validate_optional_threshold(
        thresholds.min_nodes_per_second,
        "min_nodes_per_second",
        0.0, kPositiveInfinity);
    validate_optional_threshold(
        thresholds.min_simulations_per_second,
        "min_simulations_per_second",
        0.0, kPositiveInfinity);

    // 率・精度・スコアは0..1の範囲に限定する
    validate_optional_threshold(
        thresholds.min_opening_out_score,
        "min_opening_out_score",
        0.0, 1.0);
    validate_optional_threshold(
        thresholds.min_difficult_midgame_score,
        "min_difficult_midgame_score",
        0.0, 1.0);
    validate_optional_threshold(
        thresholds.min_exact_endgame_accuracy,
        "min_exact_endgame_accuracy",
        0.0, 1.0);
    validate_optional_threshold(
        thresholds.max_major_blunder_rate,
        "max_major_blunder_rate",
        0.0, 1.0);

    std::unordered_set<std::string> tuning;
    for (const auto& target : profile.tuning_targets) {
        if (target.empty() ||
            !tuning.insert(target).second) {
            throw std::invalid_argument(
                "promotion tuning targets must be unique non-empty strings");
        }
    }
}

void validate_generation(
    const ModelGeneration& generation,
    const PromotionProfile& profile,
    const LeagueRegistry& league_registry) {
    if (generation.generation_id.empty()) {
        throw std::invalid_argument(
            "model generation_id must not be empty");
    }
    if (generation.profile_id != profile.profile_id) {
        throw std::invalid_argument(
            "model generation profile_id mismatch");
    }
    if (generation.participant_ids.size() !=
        profile.board_sizes.size()) {
        throw std::invalid_argument(
            "model generation must have one participant per profile board size");
    }

    std::unordered_set<std::string> participant_ids;
    std::unordered_set<std::size_t> board_sizes;
    for (const auto& participant_id :
         generation.participant_ids) {
        if (!participant_ids.insert(participant_id).second) {
            throw std::invalid_argument(
                "model generation contains duplicate participant_id");
        }
        const LeagueRegistryEntry* entry =
            league_registry.find(participant_id);
        if (entry == nullptr) {
            throw std::invalid_argument(
                "model generation participant is missing from League Registry: " +
                participant_id);
        }
        board_sizes.insert(
            entry->participant.config.board_size);
    }

    for (const std::size_t size : profile.board_sizes) {
        if (board_sizes.find(size) == board_sizes.end()) {
            throw std::invalid_argument(
                "model generation is missing profile board size " +
                std::to_string(size));
        }
    }
}

std::size_t registry_index_for_participant(
    const LeagueRegistry& registry,
    const std::string& participant_id) {
    const auto& entries = registry.entries();
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].participant.participant_id ==
            participant_id) {
            return i;
        }
    }
    throw std::invalid_argument(
        "participant is missing from League Registry: " +
        participant_id);
}

const LeagueRegistryEntry& generation_entry_for_board(
    const ModelGeneration& generation,
    const LeagueRegistry& registry,
    std::size_t board_size) {
    const LeagueRegistryEntry* found = nullptr;
    for (const auto& participant_id :
         generation.participant_ids) {
        const LeagueRegistryEntry* entry =
            registry.find(participant_id);
        if (entry == nullptr) {
            throw std::invalid_argument(
                "generation participant disappeared from League Registry");
        }
        if (entry->participant.config.board_size != board_size) {
            continue;
        }
        if (found != nullptr) {
            throw std::invalid_argument(
                "generation has multiple participants for one board size");
        }
        found = entry;
    }
    if (found == nullptr) {
        throw std::invalid_argument(
            "generation has no participant for board size " +
            std::to_string(board_size));
    }
    return *found;
}

double candidate_score(
    const LeagueGameRecord& game,
    const std::string& candidate_id) {
    const bool candidate_black =
        game.black_participant_id == candidate_id;
    const bool candidate_white =
        game.white_participant_id == candidate_id;
    if (!candidate_black && !candidate_white) {
        throw std::invalid_argument(
            "promotion game does not contain candidate");
    }

    if (game.outcome == LeagueGameOutcome::Draw) {
        return 0.5;
    }
    const bool candidate_won =
        (candidate_black &&
         game.outcome == LeagueGameOutcome::BlackWin) ||
        (candidate_white &&
         game.outcome == LeagueGameOutcome::WhiteWin);
    return candidate_won ? 1.0 : 0.0;
}

int candidate_disc_difference(
    const LeagueGameRecord& game,
    const std::string& candidate_id) {
    if (game.black_participant_id == candidate_id) {
        return static_cast<int>(game.black_discs) -
            static_cast<int>(game.white_discs);
    }
    if (game.white_participant_id == candidate_id) {
        return static_cast<int>(game.white_discs) -
            static_cast<int>(game.black_discs);
    }
    throw std::invalid_argument(
        "promotion game does not contain candidate");
}

const HeadlessAIMetrics& candidate_metrics(
    const LeagueGameRecord& game,
    const std::string& candidate_id) {
    if (game.black_participant_id == candidate_id) {
        return game.metrics.black_ai_metrics;
    }
    if (game.white_participant_id == candidate_id) {
        return game.metrics.white_ai_metrics;
    }
    throw std::invalid_argument(
        "promotion game does not contain candidate");
}

PromotionBoardMetrics aggregate_board_metrics(
    std::size_t board_size,
    const std::string& candidate_id,
    const LeagueRegistryEntry& candidate_after,
    const LeagueRegistryEntry& champion_after,
    const std::vector<LeagueGameRecord>& games,
    double confidence_z) {
    if (games.empty()) {
        throw std::invalid_argument(
            "promotion evaluation produced no games");
    }

    PromotionBoardMetrics metrics;
    metrics.board_size = board_size;
    metrics.games = games.size();
    metrics.min_disc_difference =
        std::numeric_limits<int>::max();
    metrics.max_disc_difference =
        std::numeric_limits<int>::min();

    std::vector<double> scores;
    double black_score = 0.0;
    double white_score = 0.0;
    double disc_total = 0.0;
    double think_total = 0.0;
    std::size_t think_calls = 0;
    std::uint64_t nodes = 0;
    std::uint64_t simulations = 0;
    std::size_t node_reports = 0;
    std::size_t simulation_reports = 0;

    for (const auto& game : games) {
        const double score =
            candidate_score(game, candidate_id);
        scores.push_back(score);

        if (game.black_participant_id == candidate_id) {
            ++metrics.candidate_black_games;
            black_score += score;
        } else {
            ++metrics.candidate_white_games;
            white_score += score;
        }

        const int disc_difference =
            candidate_disc_difference(
                game,
                candidate_id);
        disc_total +=
            static_cast<double>(disc_difference);
        metrics.min_disc_difference =
            std::min(
                metrics.min_disc_difference,
                disc_difference);
        metrics.max_disc_difference =
            std::max(
                metrics.max_disc_difference,
                disc_difference);

        const auto& ai =
            candidate_metrics(game, candidate_id);
        think_total += ai.total_think_us;
        think_calls += ai.calls;
        nodes += ai.total_nodes;
        simulations += ai.total_simulations;
        node_reports += ai.node_reports;
        simulation_reports +=
            ai.simulation_reports;
    }

    double score_total = 0.0;
    for (const double score : scores) {
        score_total += score;
    }
    metrics.score_rate =
        score_total /
        static_cast<double>(scores.size());

    const auto interval =
        score_confidence_interval(
            scores,
            confidence_z);
    metrics.confidence_lower_bound =
        interval.first;
    metrics.confidence_upper_bound =
        interval.second;

    metrics.candidate_black_score_rate =
        metrics.candidate_black_games == 0
            ? 0.0
            : black_score /
                static_cast<double>(
                    metrics.candidate_black_games);
    metrics.candidate_white_score_rate =
        metrics.candidate_white_games == 0
            ? 0.0
            : white_score /
                static_cast<double>(
                    metrics.candidate_white_games);

    metrics.average_disc_difference =
        disc_total /
        static_cast<double>(games.size());
    metrics.average_think_us =
        think_calls == 0
            ? 0.0
            : think_total /
                static_cast<double>(think_calls);

    if (node_reports > 0 && think_total > 0.0) {
        metrics.nodes_per_second =
            static_cast<double>(nodes) *
            1000000.0 / think_total;
    }
    if (simulation_reports > 0 &&
        think_total > 0.0) {
        metrics.simulations_per_second =
            static_cast<double>(simulations) *
            1000000.0 / think_total;
    }

    metrics.candidate_rating =
        candidate_after.rating.rating;
    metrics.champion_rating =
        champion_after.rating.rating;
    metrics.rating_delta =
        metrics.candidate_rating -
        metrics.champion_rating;
    return metrics;
}

void set_league_roles(
    LeagueRegistry& league_registry,
    const std::vector<std::string>& participant_ids,
    LeagueParticipantRole role) {
    for (const auto& participant_id : participant_ids) {
        // 役割の変更は Registry の検査付き関数を通す（#58）
        league_registry.set_role(participant_id, role);
    }
}

/*
{
  "責務": { "validate_no_shared_active_participants": "登録する世代の参加者が、現在有効な世代（Champion・Candidate）の参加者と重ならないことを確かめる（#42）" },
  "処理": [
    "generations のうち status が Champion か Candidate の世代の参加者を集める（プロファイルは問わない）",
    "登録する世代の participant_id が集めた中にあれば例外にする"
  ],
  "引数": {
    "generation": "登録しようとする世代",
    "generations": "ChampionRegistry が持つ全世代"
  },
  "副作用": "なし。検査だけを行い、League Registry の役割も世代の状態も変えない",
  "エラー": { "std::invalid_argument": "有効な世代の参加者と重なる時" },
  "補足": [
    "同じ participant は League Registry の役割を1つしか持てないため、重なると役割と世代の状態が食い違う",
    "同一 participant_id は同一の競技個体なので、別の世代として評価する意味もない"
  ]
}
*/
void validate_no_shared_active_participants(
    const ModelGeneration& generation,
    const std::vector<ModelGeneration>& generations) {
    std::unordered_set<std::string> active_participants;
    for (const auto& existing : generations) {
        if (existing.status == ModelGenerationStatus::Champion ||
            existing.status == ModelGenerationStatus::Candidate) {
            active_participants.insert(
                existing.participant_ids.begin(),
                existing.participant_ids.end());
        }
    }
    for (const auto& participant_id : generation.participant_ids) {
        if (active_participants.find(participant_id) !=
            active_participants.end()) {
            throw std::invalid_argument(
                "model generation shares participant with an active Champion or Candidate: " +
                participant_id);
        }
    }
}

template <typename T>
void write_optional_number(
    std::ostringstream& out,
    const std::optional<T>& value) {
    if (value) out << *value;
    else out << "null";
}

void write_string_array(
    std::ostringstream& out,
    const std::vector<std::string>& values) {
    out << '[';
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i) out << ',';
        out << '\"' << json_escape_string(values[i]) << '\"';
    }
    out << ']';
}

void write_string_pairs(
    std::ostringstream& out,
    const std::vector<std::pair<std::string, std::string>>& values) {
    out << '[';
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i) out << ',';
        out << "{\"key\":\""
            << json_escape_string(values[i].first)
            << "\",\"value\":\""
            << json_escape_string(values[i].second)
            << "\"}";
    }
    out << ']';
}

void append_failure(
    PromotionDecision& decision,
    std::string reason) {
    decision.reasons.push_back(std::move(reason));
}

}  // namespace

/*
{
  "責務": { "score_confidence_interval": "候補の局ごとの score（勝ち 1.0・引き分け 0.5・負け 0.0）から、Wilson score interval による信頼区間を求める" },
  "処理": [
    "score の平均を求める",
    "z が 0 なら平均だけの幅 0 の区間を返す（呼び出し側が幅 0 を明示した場合）",
    "n を標本数、z² / n を補正項として Wilson の中心と半幅を求める",
    "下限と上限を 0 以上 1 以下に収めて返す"
  ],
  "引数": {
    "scores": "局ごとの候補の score。引き分けは 0.5 として扱う",
    "z": "区間の z 値。既定の 1.96 は両側 95%。0 以上を想定する"
  },
  "戻り値": { "pair": "{下限, 上限}。標本が空なら {0.0, 1.0}" },
  "エラー": {},
  "補足": [
    "標本数 n が有限なら、全勝でも下限は 1.0 未満、全敗でも上限は 0.0 より大きくなり、幅 0 の区間にならない",
    "n = 1 でも幅 0 の区間にならない（z = 1.96 のとき、全勝の区間は約 [0.21, 1.0]）",
    "試合数 n が増えるほど区間の幅は狭くなる",
    "引き分けを 0.5 として扱うと、勝ち・負けの 2 値の二項分布ではなく、0.5 の疑似的な成功として扱う近似になる。分散は p(1 - p) / n で計算する",
    "z が 0 の場合は幅 0 の区間を返す。これは呼び出し側が z = 0 を指定した場合に限る"
  ]
}
*/
std::pair<double, double> score_confidence_interval(
    const std::vector<double>& scores,
    double z) {
    if (scores.empty()) return {0.0, 1.0};

    // 標本数と平均（score の合計 / n）
    const double n = static_cast<double>(scores.size());
    double total = 0.0;
    for (const double score : scores) total += score;
    const double mean = total / n;

    if (z == 0.0) {
        return {mean, mean};
    }

    // Wilson の中心と半幅の共通項。z² / n は有限標本でも 0 にならない補正
    const double z_squared = z * z;
    const double denominator = 1.0 + z_squared / n;
    const double center =
        (mean + z_squared / (2.0 * n)) / denominator;
    // 全勝・全敗でも z² / (4 n²) が残るため、半幅は 0 にならない
    const double half_width =
        z *
        std::sqrt(
            mean * (1.0 - mean) / n +
            z_squared / (4.0 * n * n)) /
        denominator;
    return {
        std::clamp(center - half_width, 0.0, 1.0),
        std::clamp(center + half_width, 0.0, 1.0),
    };
}

const char* model_generation_status_name(
    ModelGenerationStatus status) noexcept {
    switch (status) {
        case ModelGenerationStatus::Champion:
            return "champion";
        case ModelGenerationStatus::Candidate:
            return "candidate";
        case ModelGenerationStatus::Rejected:
            return "rejected";
        case ModelGenerationStatus::Retired:
            return "retired";
    }
    return "unknown";
}

ModelGenerationStatus parse_model_generation_status(
    std::string_view value) {
    if (value == "champion") {
        return ModelGenerationStatus::Champion;
    }
    if (value == "candidate") {
        return ModelGenerationStatus::Candidate;
    }
    if (value == "rejected") {
        return ModelGenerationStatus::Rejected;
    }
    if (value == "retired") {
        return ModelGenerationStatus::Retired;
    }
    throw std::invalid_argument(
        "unknown model generation status: " +
        std::string(value));
}

/*
{
  "責務": { "is_valid_model_generation_transition": "世代の状態の遷移が許されるかを判定する（#216）" },
  "処理": [
    "from が無い（新規）→ Champion と Candidate を許す",
    "Candidate → Champion と Candidate → Rejected を許す",
    "Champion → Retired を許す",
    "それ以外（終端からの遷移を含む）は拒否する"
  ],
  "引数": {
    "from": "遷移元。新規は empty",
    "to": "遷移先"
  },
  "戻り値": { "bool": "許される遷移なら true" },
  "副作用": "なし"
}
*/
bool is_valid_model_generation_transition(
    std::optional<ModelGenerationStatus> from,
    ModelGenerationStatus to) noexcept {
    if (!from) {
        return to == ModelGenerationStatus::Champion ||
               to == ModelGenerationStatus::Candidate;
    }
    switch (*from) {
        case ModelGenerationStatus::Candidate:
            return to == ModelGenerationStatus::Champion ||
                   to == ModelGenerationStatus::Rejected;
        case ModelGenerationStatus::Champion:
            return to == ModelGenerationStatus::Retired;
        case ModelGenerationStatus::Rejected:
        case ModelGenerationStatus::Retired:
            return false;
    }
    return false;
}

std::string generate_generation_id() {
    return "generation-" + generate_game_ulid();
}

std::string generate_promotion_decision_id() {
    return "promotion-" + generate_game_ulid();
}

/*
{
  "責務": { "read_model_generation_bool": "JSON の値を真偽値として読む。真偽値でなければ拒否する（#216）" },
  "引数": {
    "value": "読む JSON の値",
    "what": "エラーに出す項目名"
  },
  "戻り値": { "bool": "読んだ真偽値" },
  "エラー": { "std::invalid_argument": "真偽値でない時" }
}
*/
bool read_model_generation_bool(const JsonValue& value, const char* what) {
    if (value.kind != JsonValue::Kind::Bool) {
        throw std::invalid_argument(
            std::string("model generation field must be bool: ") + what);
    }
    return value.boolean;
}

/*
{
  "責務": { "read_model_generation_pairs": "JSON の {key, value} の配列を文字列の組の一覧として読む（#216）" },
  "引数": {
    "value": "読む JSON の配列",
    "what": "エラーに出す項目名"
  },
  "戻り値": { "vector<pair<string,string>>": "読んだ組の一覧" },
  "エラー": { "std::invalid_argument": "形が違う時" }
}
*/
std::vector<std::pair<std::string, std::string>> read_model_generation_pairs(
    const JsonValue& value,
    const char* what) {
    std::vector<std::pair<std::string, std::string>> pairs;
    for (const JsonValue& item : json_array_of(value, what)) {
        pairs.emplace_back(
            json_string_of(json_member(item, "key"), what),
            json_string_of(json_member(item, "value"), what));
    }
    return pairs;
}

ModelGeneration parse_model_generation_json(
    std::string_view json) {
    const JsonValue root = parse_json_strict(json);
    if (json_string_of(json_member(root, "format"), "format") !=
        kModelGenerationFormat) {
        throw std::invalid_argument("model generation format mismatch");
    }
    ModelGeneration generation;
    generation.generation_id =
        json_string_of(json_member(root, "generation_id"), "generation_id");
    generation.profile_id =
        json_string_of(json_member(root, "profile_id"), "profile_id");
    generation.status = parse_model_generation_status(
        json_string_of(json_member(root, "status"), "status"));
    for (const JsonValue& id :
         json_array_of(json_member(root, "participant_ids"), "participant_ids")) {
        generation.participant_ids.push_back(
            json_string_of(id, "participant_ids"));
    }

    const JsonValue& rep = json_member(root, "reproducibility");
    CandidateReproducibility& r = generation.reproducibility;
    r.parent_model_id =
        json_string_of(json_member(rep, "parent_model_id"), "parent_model_id");
    r.parent_model_version = json_string_of(
        json_member(rep, "parent_model_version"), "parent_model_version");
    r.training_recipe_id = json_string_of(
        json_member(rep, "training_recipe_id"), "training_recipe_id");
    r.dataset_versions = read_model_generation_pairs(
        json_member(rep, "dataset_versions"), "dataset_versions");
    r.config_hash =
        json_string_of(json_member(rep, "config_hash"), "config_hash");
    r.seed = json_uint64(json_member(rep, "seed"), "seed");
    r.code_version =
        json_string_of(json_member(rep, "code_version"), "code_version");
    r.benchmark_result = json_string_of(
        json_member(rep, "benchmark_result"), "benchmark_result");
    r.tuning_parameters = read_model_generation_pairs(
        json_member(rep, "tuning_parameters"), "tuning_parameters");
    r.model_size_bytes =
        json_uint64(json_member(rep, "model_size_bytes"), "model_size_bytes");
    r.peak_memory_bytes = json_uint64(
        json_member(rep, "peak_memory_bytes"), "peak_memory_bytes");
    r.reproducible =
        read_model_generation_bool(json_member(rep, "reproducible"), "reproducible");

    generation.generation_index =
        json_uint64(json_member(root, "generation_index"), "generation_index");
    generation.parent_generation_id = json_string_of(
        json_member(root, "parent_generation_id"), "parent_generation_id");
    return generation;
}

std::vector<std::string> ChampionRegistry::invariant_violations(
    const LeagueRegistry& league_registry) const {
    std::vector<std::string> violations;

    // generation_id の一意性と、世代を ID で引く表
    std::unordered_map<std::string, const ModelGeneration*> by_id;
    for (const auto& generation : generations_) {
        if (generation.generation_id.empty()) {
            violations.push_back("generation_id is empty");
            continue;
        }
        if (!by_id.emplace(generation.generation_id, &generation).second) {
            violations.push_back(
                "duplicate generation_id: " + generation.generation_id);
        }
    }

    // Profile ごとに Champion は高々一人
    std::unordered_map<std::string, std::size_t> champions_per_profile;
    for (const auto& generation : generations_) {
        if (generation.status == ModelGenerationStatus::Champion &&
            ++champions_per_profile[generation.profile_id] > 1) {
            violations.push_back(
                "profile has more than one Champion: " + generation.profile_id);
        }
    }

    // 有効な世代（Champion・Candidate）の participant は互いに重ならない
    std::unordered_map<std::string, std::string> active_owner;
    for (const auto& generation : generations_) {
        if (generation.status != ModelGenerationStatus::Champion &&
            generation.status != ModelGenerationStatus::Candidate) {
            continue;
        }
        for (const auto& participant_id : generation.participant_ids) {
            const auto inserted =
                active_owner.emplace(participant_id, generation.generation_id);
            if (!inserted.second) {
                violations.push_back(
                    "participant shared by active generations: " + participant_id);
            }
        }
    }

    // 系譜: 親が無い世代は番号 0、親がある世代は親が同じ Profile で存在し、番号は親の次
    for (const auto& generation : generations_) {
        if (generation.parent_generation_id.empty()) {
            if (generation.generation_index != 0) {
                violations.push_back(
                    "lineage root must have generation_index 0: " +
                    generation.generation_id);
            }
            continue;
        }
        const auto parent = by_id.find(generation.parent_generation_id);
        if (parent == by_id.end()) {
            violations.push_back(
                "lineage parent not found: " + generation.generation_id);
            continue;
        }
        if (parent->second->profile_id != generation.profile_id) {
            violations.push_back(
                "lineage parent has another profile: " + generation.generation_id);
        }
        if (generation.generation_index != parent->second->generation_index + 1) {
            violations.push_back(
                "lineage generation_index does not follow parent: " +
                generation.generation_id);
        }
    }

    // 有効な世代の participant の League 役割は、世代の状態と一致する
    for (const auto& generation : generations_) {
        LeagueParticipantRole expected;
        if (generation.status == ModelGenerationStatus::Champion) {
            expected = LeagueParticipantRole::Champion;
        } else if (generation.status == ModelGenerationStatus::Candidate) {
            expected = LeagueParticipantRole::Candidate;
        } else {
            continue;
        }
        for (const auto& participant_id : generation.participant_ids) {
            const LeagueRegistryEntry* entry = league_registry.find(participant_id);
            if (entry == nullptr || entry->role != expected) {
                violations.push_back(
                    "League role does not match generation status: " +
                    participant_id);
            }
        }
    }
    return violations;
}

void ChampionRegistry::register_profile(
    PromotionProfile profile) {
    validate_profile(profile);
    if (find_profile(profile.profile_id) != nullptr) {
        throw std::invalid_argument(
            "duplicate promotion profile_id: " +
            profile.profile_id);
    }
    profiles_.push_back(std::move(profile));
}

void ChampionRegistry::bootstrap_champion(
    ModelGeneration generation,
    LeagueRegistry& league_registry) {
    PromotionProfile* profile =
        find_profile(generation.profile_id);
    if (profile == nullptr) {
        throw std::invalid_argument(
            "cannot bootstrap Champion without promotion profile");
    }
    if (current_champion(generation.profile_id) != nullptr) {
        throw std::invalid_argument(
            "promotion profile already has a Champion");
    }
    if (find_generation(generation.generation_id) != nullptr) {
        throw std::invalid_argument(
            "duplicate generation_id");
    }
    // 初代の Champion は系譜の根であり、親を持たない（#216）
    if (!generation.parent_generation_id.empty() ||
        generation.generation_index != 0) {
        throw std::invalid_argument(
            "initial Champion must be a lineage root");
    }
    validate_generation(
        generation,
        *profile,
        league_registry);
    // 役割を変える前に、有効な世代と参加者が重ならないことを確かめる（#42）
    validate_no_shared_active_participants(
        generation,
        generations_);
    if (!is_valid_model_generation_transition(
            std::nullopt, ModelGenerationStatus::Champion)) {
        throw std::invalid_argument(
            "invalid model generation transition");
    }
    generation.status =
        ModelGenerationStatus::Champion;
    set_league_roles(
        league_registry,
        generation.participant_ids,
        LeagueParticipantRole::Champion);
    generations_.push_back(std::move(generation));
}

void ChampionRegistry::register_candidate(
    ModelGeneration generation,
    LeagueRegistry& league_registry) {
    PromotionProfile* profile =
        find_profile(generation.profile_id);
    if (profile == nullptr) {
        throw std::invalid_argument(
            "cannot register Candidate without promotion profile");
    }
    const ModelGeneration* parent =
        current_champion(generation.profile_id);
    if (parent == nullptr) {
        throw std::invalid_argument(
            "cannot register Candidate before initial Champion");
    }
    if (find_generation(generation.generation_id) != nullptr) {
        throw std::invalid_argument(
            "duplicate generation_id");
    }
    // Candidate の親は現行 Champion だけにする。番号は親の次（#216）
    if (generation.parent_generation_id != parent->generation_id) {
        throw std::invalid_argument(
            "Candidate parent must be the current Champion");
    }
    if (generation.generation_index != parent->generation_index + 1) {
        throw std::invalid_argument(
            "Candidate generation_index must follow its parent");
    }
    validate_generation(
        generation,
        *profile,
        league_registry);
    // 役割を変える前に、有効な世代と参加者が重ならないことを確かめる（#42）
    validate_no_shared_active_participants(
        generation,
        generations_);
    if (!is_valid_model_generation_transition(
            std::nullopt, ModelGenerationStatus::Candidate)) {
        throw std::invalid_argument(
            "invalid model generation transition");
    }
    generation.status =
        ModelGenerationStatus::Candidate;
    set_league_roles(
        league_registry,
        generation.participant_ids,
        LeagueParticipantRole::Candidate);
    generations_.push_back(std::move(generation));
}

const PromotionProfile* ChampionRegistry::find_profile(
    const std::string& profile_id) const noexcept {
    for (const auto& profile : profiles_) {
        if (profile.profile_id == profile_id) {
            return &profile;
        }
    }
    return nullptr;
}

PromotionProfile* ChampionRegistry::find_profile(
    const std::string& profile_id) noexcept {
    for (auto& profile : profiles_) {
        if (profile.profile_id == profile_id) {
            return &profile;
        }
    }
    return nullptr;
}

const ModelGeneration* ChampionRegistry::find_generation(
    const std::string& generation_id) const noexcept {
    for (const auto& generation : generations_) {
        if (generation.generation_id == generation_id) {
            return &generation;
        }
    }
    return nullptr;
}

ModelGeneration* ChampionRegistry::find_generation(
    const std::string& generation_id) noexcept {
    for (auto& generation : generations_) {
        if (generation.generation_id == generation_id) {
            return &generation;
        }
    }
    return nullptr;
}

const ModelGeneration* ChampionRegistry::current_champion(
    const std::string& profile_id) const noexcept {
    for (const auto& generation : generations_) {
        if (generation.profile_id == profile_id &&
            generation.status ==
                ModelGenerationStatus::Champion) {
            return &generation;
        }
    }
    return nullptr;
}

const std::vector<PromotionProfile>&
ChampionRegistry::profiles() const noexcept {
    return profiles_;
}

const std::vector<ModelGeneration>&
ChampionRegistry::generations() const noexcept {
    return generations_;
}

PromotionDecision ChampionRegistry::apply_decision(
    const PromotionDecision& decision,
    LeagueRegistry& league_registry) {
    // 渡された promoted は信頼せず、登録中の Profile で評価し直す
    const PromotionProfile* profile =
        find_profile(decision.evaluation.profile_id);
    if (profile == nullptr) {
        throw std::invalid_argument(
            "promotion decision references unknown profile");
    }

    ModelGeneration* candidate =
        find_generation(
            decision.evaluation.candidate_generation_id);
    ModelGeneration* champion =
        find_generation(
            decision.evaluation.champion_generation_id);
    if (candidate == nullptr || champion == nullptr) {
        throw std::invalid_argument(
            "promotion decision references unknown generation");
    }
    if (candidate->status !=
        ModelGenerationStatus::Candidate) {
        throw std::invalid_argument(
            "promotion decision target is not Candidate");
    }
    if (champion->status !=
        ModelGenerationStatus::Champion) {
        throw std::invalid_argument(
            "promotion decision reference is not current Champion");
    }
    if (candidate->profile_id !=
            decision.evaluation.profile_id ||
        champion->profile_id !=
            decision.evaluation.profile_id) {
        throw std::invalid_argument(
            "promotion decision profile mismatch");
    }

    // 判定を現在の Profile の閾値で評価し直し、状態を変える前に検査を終える
    PromotionDecision judged =
        decide_promotion(*profile, *candidate, decision.evaluation);
    if (judged.promoted != decision.promoted) {
        throw std::invalid_argument(
            "promotion decision does not match current profile thresholds");
    }

    // 状態の遷移は遷移表で確かめてから変える（#216）
    const ModelGenerationStatus candidate_target =
        judged.promoted ? ModelGenerationStatus::Champion
                        : ModelGenerationStatus::Rejected;
    if (!is_valid_model_generation_transition(
            candidate->status, candidate_target) ||
        (judged.promoted &&
         !is_valid_model_generation_transition(
             champion->status, ModelGenerationStatus::Retired))) {
        throw std::invalid_argument(
            "invalid model generation transition");
    }

    if (judged.promoted) {
        champion->status =
            ModelGenerationStatus::Retired;
        candidate->status =
            ModelGenerationStatus::Champion;
        set_league_roles(
            league_registry,
            champion->participant_ids,
            LeagueParticipantRole::HallOfFame);
        set_league_roles(
            league_registry,
            candidate->participant_ids,
            LeagueParticipantRole::Champion);
    } else {
        candidate->status =
            ModelGenerationStatus::Rejected;
        set_league_roles(
            league_registry,
            candidate->participant_ids,
            LeagueParticipantRole::Standard);
    }
    // 再判定の理由を返し、棄却・昇格の理由を呼び出し側に残す
    return judged;
}

PromotionEvaluation evaluate_candidate_generation(
    LeagueRegistry& league_registry,
    const PromotionProfile& profile,
    const ModelGeneration& champion,
    const ModelGeneration& candidate,
    const PromotionSupplementalMetrics& supplemental,
    std::uint64_t evaluation_seed,
    const LeagueRunOutputs& outputs) {
    validate_profile(profile);
    validate_generation(
        champion,
        profile,
        league_registry);
    validate_generation(
        candidate,
        profile,
        league_registry);

    if (champion.status !=
        ModelGenerationStatus::Champion) {
        throw std::invalid_argument(
            "promotion evaluation requires Champion generation");
    }
    if (candidate.status !=
        ModelGenerationStatus::Candidate) {
        throw std::invalid_argument(
            "promotion evaluation requires Candidate generation");
    }
    // 同じ participant を Champion と Candidate で比べると自己対局になるため拒否する（#42）
    for (const auto& champion_participant :
         champion.participant_ids) {
        for (const auto& candidate_participant :
             candidate.participant_ids) {
            if (champion_participant == candidate_participant) {
                throw std::invalid_argument(
                    "promotion evaluation requires disjoint Champion and Candidate participants: " +
                    champion_participant);
            }
        }
    }

    PromotionEvaluation evaluation;
    evaluation.profile_id = profile.profile_id;
    evaluation.candidate_generation_id =
        candidate.generation_id;
    evaluation.champion_generation_id =
        champion.generation_id;
    evaluation.supplemental = supplemental;

    for (const std::size_t board_size :
         profile.board_sizes) {
        const auto& candidate_before =
            generation_entry_for_board(
                candidate,
                league_registry,
                board_size);
        const auto& champion_before =
            generation_entry_for_board(
                champion,
                league_registry,
                board_size);

        const std::string candidate_id =
            candidate_before.participant.participant_id;
        const std::string champion_id =
            champion_before.participant.participant_id;
        const std::size_t candidate_index =
            registry_index_for_participant(
                league_registry,
                candidate_id);
        const std::size_t champion_index =
            registry_index_for_participant(
                league_registry,
                champion_id);

        LeagueRunConfig config;
        config.games_per_color =
            profile.games_per_color;
        config.seed =
            evaluation_seed ^
            (static_cast<std::uint64_t>(board_size) << 32U);
        config.collect_metrics = true;

        const LeagueRunResult run =
            run_registry_schedule(
                league_registry,
                board_size,
                {LeagueRegistryPairing{
                    candidate_index,
                    champion_index,
                }},
                config,
                outputs);

        for (const auto& game : run.games) {
            evaluation.game_ids.push_back(
                game.game_id);
        }

        const LeagueRegistryEntry& candidate_after =
            *league_registry.find(candidate_id);
        const LeagueRegistryEntry& champion_after =
            *league_registry.find(champion_id);

        evaluation.board_metrics.push_back(
            aggregate_board_metrics(
                board_size,
                candidate_id,
                candidate_after,
                champion_after,
                run.games,
                profile.confidence_z));
    }

    return evaluation;
}

PromotionDecision decide_promotion(
    const PromotionProfile& profile,
    const ModelGeneration& candidate,
    const PromotionEvaluation& evaluation) {
    validate_profile(profile);
    if (candidate.generation_id !=
            evaluation.candidate_generation_id ||
        candidate.profile_id !=
            evaluation.profile_id) {
        throw std::invalid_argument(
            "promotion evaluation does not match Candidate");
    }

    PromotionDecision decision;
    decision.decision_id =
        generate_promotion_decision_id();
    decision.evaluation = evaluation;

    if (evaluation.board_metrics.size() !=
        profile.board_sizes.size()) {
        append_failure(
            decision,
            "not all profile board sizes were evaluated");
    }

    for (const std::size_t required_size :
         profile.board_sizes) {
        const auto found = std::find_if(
            evaluation.board_metrics.begin(),
            evaluation.board_metrics.end(),
            [required_size](
                const PromotionBoardMetrics& metrics) {
                return metrics.board_size ==
                    required_size;
            });
        if (found ==
            evaluation.board_metrics.end()) {
            append_failure(
                decision,
                "missing board-size evaluation: " +
                std::to_string(required_size));
            continue;
        }

        const auto& metrics = *found;
        const std::string prefix =
            "b" + std::to_string(required_size) + ": ";

        if (metrics.games <
            profile.thresholds.min_games_per_board) {
            append_failure(
                decision,
                prefix + "insufficient games");
        }
        if (metrics.score_rate <
            profile.thresholds.min_score_rate) {
            append_failure(
                decision,
                prefix + "score rate below threshold");
        }
        if (metrics.confidence_lower_bound <
            profile.thresholds
                .min_confidence_lower_bound) {
            append_failure(
                decision,
                prefix +
                "confidence lower bound below threshold");
        }
        if (profile.thresholds.min_rating_delta &&
            metrics.rating_delta <
                *profile.thresholds.min_rating_delta) {
            append_failure(
                decision,
                prefix + "rating delta below threshold");
        }
        if (profile.thresholds
                .min_average_disc_difference &&
            metrics.average_disc_difference <
                *profile.thresholds
                     .min_average_disc_difference) {
            append_failure(
                decision,
                prefix +
                "average disc difference below threshold");
        }
        if (profile.thresholds.max_average_think_us &&
            metrics.average_think_us >
                *profile.thresholds
                     .max_average_think_us) {
            append_failure(
                decision,
                prefix + "average inference time too high");
        }
        if (profile.thresholds.min_nodes_per_second) {
            if (!metrics.nodes_per_second) {
                append_failure(
                    decision,
                    prefix + "nodes/sec was not reported");
            } else if (
                *metrics.nodes_per_second <
                *profile.thresholds.min_nodes_per_second) {
                append_failure(
                    decision,
                    prefix + "nodes/sec below threshold");
            }
        }
        if (profile.thresholds.min_simulations_per_second) {
            if (!metrics.simulations_per_second) {
                append_failure(
                    decision,
                    prefix +
                    "simulations/sec was not reported");
            } else if (
                *metrics.simulations_per_second <
                *profile.thresholds
                     .min_simulations_per_second) {
                append_failure(
                    decision,
                    prefix +
                    "simulations/sec below threshold");
            }
        }
    }

    const auto& supplemental =
        evaluation.supplemental;
    if (profile.thresholds.min_opening_out_score) {
        if (!supplemental.opening_out_score ||
            *supplemental.opening_out_score <
                *profile.thresholds.min_opening_out_score) {
            append_failure(
                decision,
                "opening-out score below threshold or missing");
        }
    }
    if (profile.thresholds
            .min_difficult_midgame_score) {
        if (!supplemental.difficult_midgame_score ||
            *supplemental.difficult_midgame_score <
                *profile.thresholds
                     .min_difficult_midgame_score) {
            append_failure(
                decision,
                "difficult-midgame score below threshold or missing");
        }
    }
    if (profile.thresholds
            .min_exact_endgame_accuracy) {
        if (!supplemental.exact_endgame_accuracy ||
            *supplemental.exact_endgame_accuracy <
                *profile.thresholds
                     .min_exact_endgame_accuracy) {
            append_failure(
                decision,
                "exact-endgame accuracy below threshold or missing");
        }
    }
    if (profile.thresholds.max_major_blunder_rate) {
        if (!supplemental.major_blunder_rate ||
            *supplemental.major_blunder_rate >
                *profile.thresholds
                     .max_major_blunder_rate) {
            append_failure(
                decision,
                "major blunder rate above threshold or missing");
        }
    }

    if (profile.thresholds.max_model_size_bytes &&
        candidate.reproducibility.model_size_bytes >
            *profile.thresholds.max_model_size_bytes) {
        append_failure(
            decision,
            "model size exceeds profile threshold");
    }
    if (profile.thresholds.max_peak_memory_bytes &&
        candidate.reproducibility.peak_memory_bytes >
            *profile.thresholds.max_peak_memory_bytes) {
        append_failure(
            decision,
            "peak memory exceeds profile threshold");
    }
    if (profile.thresholds.require_reproducible &&
        !candidate.reproducibility.reproducible) {
        append_failure(
            decision,
            "candidate is not marked reproducible");
    }

    decision.promoted =
        decision.reasons.empty();
    if (decision.promoted) {
        decision.reasons.push_back(
            "all promotion conditions satisfied");
    }
    return decision;
}

std::string promotion_profile_to_json(
    const PromotionProfile& profile) {
    validate_profile(profile);
    std::ostringstream out;
    out << std::setprecision(17);
    out << "{\"format\":\""
        << kPromotionProfileFormat
        << "\",\"profile_id\":\""
        << json_escape_string(profile.profile_id)
        << "\",\"board_sizes\":[";
    for (std::size_t i = 0;
         i < profile.board_sizes.size();
         ++i) {
        if (i) out << ',';
        out << profile.board_sizes[i];
    }
    out << "],\"games_per_color\":"
        << profile.games_per_color
        << ",\"confidence_z\":"
        << profile.confidence_z
        << ",\"thresholds\":{"
        << "\"min_games_per_board\":"
        << profile.thresholds.min_games_per_board
        << ",\"min_score_rate\":"
        << profile.thresholds.min_score_rate
        << ",\"min_confidence_lower_bound\":"
        << profile.thresholds
               .min_confidence_lower_bound
        << ",\"min_rating_delta\":";
    write_optional_number(
        out,
        profile.thresholds.min_rating_delta);
    out << ",\"min_average_disc_difference\":";
    write_optional_number(
        out,
        profile.thresholds
            .min_average_disc_difference);
    out << ",\"max_average_think_us\":";
    write_optional_number(
        out,
        profile.thresholds.max_average_think_us);
    out << ",\"min_nodes_per_second\":";
    write_optional_number(
        out,
        profile.thresholds.min_nodes_per_second);
    out << ",\"min_simulations_per_second\":";
    write_optional_number(
        out,
        profile.thresholds
            .min_simulations_per_second);
    out << ",\"min_opening_out_score\":";
    write_optional_number(
        out,
        profile.thresholds.min_opening_out_score);
    out << ",\"min_difficult_midgame_score\":";
    write_optional_number(
        out,
        profile.thresholds
            .min_difficult_midgame_score);
    out << ",\"min_exact_endgame_accuracy\":";
    write_optional_number(
        out,
        profile.thresholds
            .min_exact_endgame_accuracy);
    out << ",\"max_major_blunder_rate\":";
    write_optional_number(
        out,
        profile.thresholds.max_major_blunder_rate);
    out << ",\"max_model_size_bytes\":";
    write_optional_number(
        out,
        profile.thresholds.max_model_size_bytes);
    out << ",\"max_peak_memory_bytes\":";
    write_optional_number(
        out,
        profile.thresholds.max_peak_memory_bytes);
    out << ",\"require_reproducible\":"
        << (profile.thresholds.require_reproducible
                ? "true"
                : "false")
        << "},\"tuning_targets\":";
    write_string_array(
        out,
        profile.tuning_targets);
    out << '}';
    return out.str();
}

std::string model_generation_to_json(
    const ModelGeneration& generation) {
    std::ostringstream out;
    out << "{\"format\":\""
        << kModelGenerationFormat
        << "\",\"generation_id\":\""
        << json_escape_string(generation.generation_id)
        << "\",\"profile_id\":\""
        << json_escape_string(generation.profile_id)
        << "\",\"status\":\""
        << model_generation_status_name(
               generation.status)
        << "\",\"participant_ids\":";
    write_string_array(
        out,
        generation.participant_ids);
    out << ",\"reproducibility\":{"
        << "\"parent_model_id\":\""
        << json_escape_string(
            generation.reproducibility
                .parent_model_id)
        << "\",\"parent_model_version\":\""
        << json_escape_string(
            generation.reproducibility
                .parent_model_version)
        << "\",\"training_recipe_id\":\""
        << json_escape_string(
            generation.reproducibility
                .training_recipe_id)
        << "\",\"dataset_versions\":";
    write_string_pairs(
        out,
        generation.reproducibility
            .dataset_versions);
    out << ",\"config_hash\":\""
        << json_escape_string(
            generation.reproducibility
                .config_hash)
        << "\",\"seed\":"
        << generation.reproducibility.seed
        << ",\"code_version\":\""
        << json_escape_string(
            generation.reproducibility
                .code_version)
        << "\",\"benchmark_result\":\""
        << json_escape_string(
            generation.reproducibility
                .benchmark_result)
        << "\",\"tuning_parameters\":";
    write_string_pairs(
        out,
        generation.reproducibility
            .tuning_parameters);
    out << ",\"model_size_bytes\":"
        << generation.reproducibility
               .model_size_bytes
        << ",\"peak_memory_bytes\":"
        << generation.reproducibility
               .peak_memory_bytes
        << ",\"reproducible\":"
        << (generation.reproducibility
                    .reproducible
                ? "true"
                : "false")
        << "}"
        << ",\"generation_index\":"
        << generation.generation_index
        << ",\"parent_generation_id\":\""
        << json_escape_string(generation.parent_generation_id)
        << "\"}";
    return out.str();
}

std::string promotion_decision_to_json(
    const PromotionDecision& decision) {
    std::ostringstream out;
    out << std::setprecision(17);
    out << "{\"format\":\""
        << kPromotionDecisionFormat
        << "\",\"decision_id\":\""
        << json_escape_string(decision.decision_id)
        << "\",\"promoted\":"
        << (decision.promoted ? "true" : "false")
        << ",\"profile_id\":\""
        << json_escape_string(
            decision.evaluation.profile_id)
        << "\",\"candidate_generation_id\":\""
        << json_escape_string(
            decision.evaluation
                .candidate_generation_id)
        << "\",\"champion_generation_id\":\""
        << json_escape_string(
            decision.evaluation
                .champion_generation_id)
        << "\",\"reasons\":";
    write_string_array(out, decision.reasons);

    out << ",\"board_metrics\":[";
    for (std::size_t i = 0;
         i < decision.evaluation
                 .board_metrics.size();
         ++i) {
        if (i) out << ',';
        const auto& m =
            decision.evaluation.board_metrics[i];
        out << "{\"board_size\":"
            << m.board_size
            << ",\"games\":" << m.games
            << ",\"score_rate\":"
            << m.score_rate
            << ",\"confidence_lower_bound\":"
            << m.confidence_lower_bound
            << ",\"confidence_upper_bound\":"
            << m.confidence_upper_bound
            << ",\"candidate_black_games\":"
            << m.candidate_black_games
            << ",\"candidate_black_score_rate\":"
            << m.candidate_black_score_rate
            << ",\"candidate_white_games\":"
            << m.candidate_white_games
            << ",\"candidate_white_score_rate\":"
            << m.candidate_white_score_rate
            << ",\"average_disc_difference\":"
            << m.average_disc_difference
            << ",\"min_disc_difference\":"
            << m.min_disc_difference
            << ",\"max_disc_difference\":"
            << m.max_disc_difference
            << ",\"average_think_us\":"
            << m.average_think_us
            << ",\"nodes_per_second\":";
        write_optional_number(
            out,
            m.nodes_per_second);
        out << ",\"simulations_per_second\":";
        write_optional_number(
            out,
            m.simulations_per_second);
        out << ",\"candidate_rating\":"
            << m.candidate_rating
            << ",\"champion_rating\":"
            << m.champion_rating
            << ",\"rating_delta\":"
            << m.rating_delta
            << '}';
    }
    out << ']';

    const auto& s =
        decision.evaluation.supplemental;
    out << ",\"supplemental\":{"
        << "\"opening_out_score\":";
    write_optional_number(out, s.opening_out_score);
    out << ",\"difficult_midgame_score\":";
    write_optional_number(
        out,
        s.difficult_midgame_score);
    out << ",\"exact_endgame_accuracy\":";
    write_optional_number(
        out,
        s.exact_endgame_accuracy);
    out << ",\"major_blunder_rate\":";
    write_optional_number(
        out,
        s.major_blunder_rate);
    out << "},\"game_ids\":";
    write_string_array(
        out,
        decision.evaluation.game_ids);
    out << '}';
    return out.str();
}

void write_champion_registry_jsonl(
    const ChampionRegistry& registry,
    std::ostream& output) {
    for (const auto& profile :
         registry.profiles()) {
        output <<
            promotion_profile_to_json(profile)
            << '\n';
    }
    for (const auto& generation :
         registry.generations()) {
        output <<
            model_generation_to_json(generation)
            << '\n';
    }
}

void write_promotion_decision_jsonl(
    const PromotionDecision& decision,
    std::ostream& output) {
    output << promotion_decision_to_json(decision)
           << '\n';
}

}  // namespace kadoka::othello
