#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kadoka_othello/league_registry.hpp"
#include "kadoka_othello/league_scheduler.hpp"

namespace kadoka::othello {

inline constexpr const char* kPromotionProfileFormat =
    "kadoka.promotion_profile.v1";
inline constexpr const char* kModelGenerationFormat =
    "kadoka.model_generation.v1";
inline constexpr const char* kPromotionDecisionFormat =
    "kadoka.promotion_decision.v1";

struct PromotionThresholds {
    std::size_t min_games_per_board{20};
    double min_score_rate{0.55};
    double min_confidence_lower_bound{0.50};

    std::optional<double> min_rating_delta;
    std::optional<double> min_average_disc_difference;
    std::optional<double> max_average_think_us;
    std::optional<double> min_nodes_per_second;
    std::optional<double> min_simulations_per_second;

    std::optional<double> min_opening_out_score;
    std::optional<double> min_difficult_midgame_score;
    std::optional<double> min_exact_endgame_accuracy;
    std::optional<double> max_major_blunder_rate;

    std::optional<std::uint64_t> max_model_size_bytes;
    std::optional<std::uint64_t> max_peak_memory_bytes;

    bool require_reproducible{true};
};

struct PromotionProfile {
    std::string profile_id;
    std::vector<std::size_t> board_sizes;
    std::size_t games_per_color{10};
    double confidence_z{1.96};
    PromotionThresholds thresholds;

    // Names only. Training/Auto-Tuning implementations remain pluggable.
    std::vector<std::string> tuning_targets;
};

struct CandidateReproducibility {
    std::string parent_model_id;
    std::string parent_model_version;
    std::string training_recipe_id;
    std::vector<std::pair<std::string, std::string>> dataset_versions;
    std::string config_hash;
    std::uint64_t seed{};
    std::string code_version;
    std::string benchmark_result;
    std::vector<std::pair<std::string, std::string>> tuning_parameters;
    std::uint64_t model_size_bytes{};
    std::uint64_t peak_memory_bytes{};
    bool reproducible{false};
};

enum class ModelGenerationStatus {
    Champion,
    Candidate,
    Rejected,
    Retired,
};

/*
{
  "責務": { "ModelGeneration": "Champion・Candidate・棄却・退位の世代を表す。生成後の participant と系譜（親と世代番号）は変えない（#216）" },
  "フィールド": {
    "generation_id": "世代の識別子。Registry の中で一意",
    "profile_id": "判定に使う Profile の識別子",
    "participant_ids": "世代が持つ参加者。盤面サイズごとに一人ずつ",
    "status": "世代の状態。遷移は is_valid_model_generation_transition に従う",
    "reproducibility": "再現性と学習の記録",
    "generation_index": "系譜上の世代番号。初代の Champion は 0、次の世代は親の番号 + 1",
    "parent_generation_id": "親の世代 ID。初代は空文字列"
  },
  "補足": [
    "親は登録時点の現行 Champion だけを指定できる（register_candidate で検査する）",
    "系譜は JSON に書き出し、parse_model_generation_json で読み戻せる"
  ]
}
*/
struct ModelGeneration {
    std::string generation_id;
    std::string profile_id;
    std::vector<std::string> participant_ids;
    ModelGenerationStatus status{ModelGenerationStatus::Candidate};
    CandidateReproducibility reproducibility;
    std::uint64_t generation_index{0};
    std::string parent_generation_id;
};

struct PromotionSupplementalMetrics {
    std::optional<double> opening_out_score;
    std::optional<double> difficult_midgame_score;
    std::optional<double> exact_endgame_accuracy;
    std::optional<double> major_blunder_rate;
};

struct PromotionBoardMetrics {
    std::size_t board_size{};
    std::size_t games{};
    double score_rate{};
    double confidence_lower_bound{};
    double confidence_upper_bound{};
    std::size_t candidate_black_games{};
    double candidate_black_score_rate{};
    std::size_t candidate_white_games{};
    double candidate_white_score_rate{};
    double average_disc_difference{};
    int min_disc_difference{};
    int max_disc_difference{};
    double average_think_us{};
    std::optional<double> nodes_per_second;
    std::optional<double> simulations_per_second;
    double candidate_rating{};
    double champion_rating{};
    double rating_delta{};
};

struct PromotionEvaluation {
    std::string profile_id;
    std::string candidate_generation_id;
    std::string champion_generation_id;
    std::vector<PromotionBoardMetrics> board_metrics;
    PromotionSupplementalMetrics supplemental;
    std::vector<std::string> game_ids;
};

struct PromotionDecision {
    std::string decision_id;
    bool promoted{false};
    std::vector<std::string> reasons;
    PromotionEvaluation evaluation;
};

class ChampionRegistry {
public:
    void register_profile(PromotionProfile profile);
    void bootstrap_champion(
        ModelGeneration generation,
        LeagueRegistry& league_registry);
    void register_candidate(
        ModelGeneration generation,
        LeagueRegistry& league_registry);

    [[nodiscard]] const PromotionProfile* find_profile(
        const std::string& profile_id) const noexcept;
    [[nodiscard]] PromotionProfile* find_profile(
        const std::string& profile_id) noexcept;

    [[nodiscard]] const ModelGeneration* find_generation(
        const std::string& generation_id) const noexcept;
    [[nodiscard]] ModelGeneration* find_generation(
        const std::string& generation_id) noexcept;

    [[nodiscard]] const ModelGeneration* current_champion(
        const std::string& profile_id) const noexcept;

    [[nodiscard]] const std::vector<PromotionProfile>& profiles()
        const noexcept;
    [[nodiscard]] const std::vector<ModelGeneration>& generations()
        const noexcept;

    /*
    {
      "責務": { "invariant_violations": "Registry の不変条件を検査し、破れている箇所を説明文の一覧で返す（#216）" },
      "処理": [
        "generation_id が空でなく、Registry 内で一意かを確かめる",
        "Profile ごとに Champion が高々一人かを確かめる",
        "有効な世代（Champion・Candidate）の participant が互いに重ならないかを確かめる",
        "系譜を確かめる。親が無い世代は generation_index が 0、親がある世代は親が存在し同じ Profile で、番号が親の番号 + 1 であること",
        "有効な世代の participant の League 役割が、世代の状態（Champion・Candidate）と一致するかを確かめる"
      ],
      "引数": { "league_registry": "役割を照合する League Registry（読むだけ）" },
      "戻り値": { "vector<string>": "違反の説明の一覧。空なら全ての不変条件を満たす" },
      "副作用": "なし",
      "補足": [
        "検査は状態を変えない。登録・適用の後の確認や、テストで使う",
        "Candidate の親が後から退位した場合は違反にしない（未確定・docs の節を参照）"
      ]
    }
    */
    [[nodiscard]] std::vector<std::string> invariant_violations(
        const LeagueRegistry& league_registry) const;

    /*
    {
      "責務": { "apply_decision": "渡された判定を、現在登録されている Profile で判定し直し、その結果だけで世代の状態を変える（#41）" },
      "処理": [
        "decision.evaluation の Profile・Candidate・Champion を登録から探す",
        "Candidate が Candidate、Champion が現行 Champion、Profile が一致することを確かめる",
        "decide_promotion で Profile の閾値を評価し直す",
        "渡された promoted と評価し直した結果が一致しなければ拒否する（状態は変えない）",
        "一致した時だけ昇格（Candidate を Champion にし、旧 Champion を Retired にする）または棄却（Rejected）する"
      ],
      "引数": {
        "decision": "昇格の入力となる判定。promoted の値は信頼せず、評価の再判定と一致する時だけ使う",
        "league_registry": "役割を変える League Registry"
      },
      "戻り値": { "PromotionDecision": "現在の Profile で評価し直した判定（理由を含む）" },
      "副作用": {
        "世代の状態": "判定が一致した時だけ Candidate・Champion の status を変える",
        "League の役割": "判定が一致した時だけ Champion・Standard・HallOfFame の役割を変える"
      },
      "エラー": {
        "std::invalid_argument": "世代・Profile が見つからない、状態が想定と違う、Profile が一致しない、または渡された promoted が再判定と違う時"
      },
      "補足": [
        "昇格は、現在の Profile の閾値を通過した判定だけで行う。手で組み立てた promoted=true は拒否する",
        "拒否の検査は状態を変える前に終える"
      ]
    }
    */
    PromotionDecision apply_decision(
        const PromotionDecision& decision,
        LeagueRegistry& league_registry);

private:
    std::vector<PromotionProfile> profiles_;
    std::vector<ModelGeneration> generations_;
};

[[nodiscard]] const char* model_generation_status_name(
    ModelGenerationStatus status) noexcept;
[[nodiscard]] ModelGenerationStatus parse_model_generation_status(
    std::string_view value);

/*
{
  "責務": { "is_valid_model_generation_transition": "世代の状態の遷移が許されるかを判定する（#216）" },
  "処理": [
    "from が無い（新規）→ Champion（初代の bootstrap）と Candidate（登録）だけを許す",
    "Candidate → Champion（昇格）と Candidate → Rejected（棄却）を許す",
    "Champion → Retired（退位）を許す",
    "Rejected・Retired からの遷移は無い（終端）",
    "それ以外の組は拒否する"
  ],
  "引数": {
    "from": "遷移元の状態。新規に作る時は empty",
    "to": "遷移先の状態"
  },
  "戻り値": { "bool": "許される遷移なら true" },
  "副作用": "なし"
}
*/
[[nodiscard]] bool is_valid_model_generation_transition(
    std::optional<ModelGenerationStatus> from,
    ModelGenerationStatus to) noexcept;

/*
{
  "責務": { "parse_model_generation_json": "model_generation_to_json が書いた JSON を ModelGeneration に読み戻す（系譜を含む・#216）" },
  "処理": [
    "厳密な JSON として読み、format が kadoka.model_generation.v1 か確かめる",
    "各フィールドを読み、欠けた・型の違う値は拒否する"
  ],
  "引数": { "json": "読む JSON 文字列" },
  "戻り値": { "ModelGeneration": "読み戻した世代" },
  "エラー": { "std::invalid_argument": "JSON として不正・format が違う・フィールドが欠けている・型が違う時" }
}
*/
[[nodiscard]] ModelGeneration parse_model_generation_json(
    std::string_view json);

/*
{
  "責務": { "score_confidence_interval": "候補の局ごとの score から Wilson score interval による信頼区間を求める（有限標本で幅 0 に退化しない・#40）" },
  "処理": ["score の平均を求める", "Wilson の中心と半幅を求める", "下限と上限を 0 以上 1 以下に収める"],
  "引数": {
    "scores": "局ごとの候補の score（勝ち 1.0・引き分け 0.5・負け 0.0）",
    "z": "区間の z 値（既定 1.96 は両側 95%）。0 の時は幅 0 の区間"
  },
  "戻り値": { "pair": "{下限, 上限}。標本が空なら {0.0, 1.0}" },
  "補足": [
    "有限 n の全勝・全敗・n = 1 でも幅 0 の区間にならない",
    "引き分けは 0.5 の疑似的な成功として扱う近似（詳細は docs の昇格判定の節）"
  ]
}
*/
[[nodiscard]] std::pair<double, double> score_confidence_interval(
    const std::vector<double>& scores,
    double z);

[[nodiscard]] std::string generate_generation_id();
[[nodiscard]] std::string generate_promotion_decision_id();

[[nodiscard]] PromotionEvaluation evaluate_candidate_generation(
    LeagueRegistry& league_registry,
    const PromotionProfile& profile,
    const ModelGeneration& champion,
    const ModelGeneration& candidate,
    const PromotionSupplementalMetrics& supplemental,
    std::uint64_t evaluation_seed,
    const LeagueRunOutputs& outputs = {});

[[nodiscard]] PromotionDecision decide_promotion(
    const PromotionProfile& profile,
    const ModelGeneration& candidate,
    const PromotionEvaluation& evaluation);

[[nodiscard]] std::string promotion_profile_to_json(
    const PromotionProfile& profile);
[[nodiscard]] std::string model_generation_to_json(
    const ModelGeneration& generation);
[[nodiscard]] std::string promotion_decision_to_json(
    const PromotionDecision& decision);

void write_champion_registry_jsonl(
    const ChampionRegistry& registry,
    std::ostream& output);

void write_promotion_decision_jsonl(
    const PromotionDecision& decision,
    std::ostream& output);

}  // namespace kadoka::othello
