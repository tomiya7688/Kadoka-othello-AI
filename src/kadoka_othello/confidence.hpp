#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

inline constexpr const char* kConfidenceSampleFormat =
    "kadoka.confidence_sample.v1";

namespace confidence_factor {
inline constexpr const char* kSourceRating = "source_rating";
inline constexpr const char* kSourceRatingDeviation =
    "source_rating_deviation";
inline constexpr const char* kSearchDepth = "search_depth";
inline constexpr const char* kSimulations = "simulations";
inline constexpr const char* kNodes = "nodes";
inline constexpr const char* kSearchTimeMs = "search_time_ms";
inline constexpr const char* kTopCandidateGap = "top_candidate_gap";
inline constexpr const char* kPolicyEntropy = "policy_entropy";
inline constexpr const char* kMultiAiMoveDisagreement =
    "multi_ai_move_disagreement";
inline constexpr const char* kMultiAiValueDisagreement =
    "multi_ai_value_disagreement";
inline constexpr const char* kEvalModelDisagreement =
    "eval_model_disagreement";
inline constexpr const char* kMonteCarloVariance =
    "monte_carlo_variance";
inline constexpr const char* kLegalMoveCount = "legal_move_count";
inline constexpr const char* kMobilitySelf = "mobility_self";
inline constexpr const char* kMobilityOpponent =
    "mobility_opponent";
inline constexpr const char* kPotentialMobilitySelf =
    "potential_mobility_self";
inline constexpr const char* kPotentialMobilityOpponent =
    "potential_mobility_opponent";
inline constexpr const char* kFrontierSelf = "frontier_self";
inline constexpr const char* kFrontierOpponent =
    "frontier_opponent";
inline constexpr const char* kCornerRisk = "corner_risk";
inline constexpr const char* kXSquareRisk = "x_square_risk";
inline constexpr const char* kCSquareRisk = "c_square_risk";
inline constexpr const char* kParityDamage = "parity_damage";
inline constexpr const char* kRegionParityUncertainty =
    "region_parity_uncertainty";
inline constexpr const char* kStableDiscsSelf =
    "stable_discs_self";
inline constexpr const char* kStableDiscsOpponent =
    "stable_discs_opponent";
inline constexpr const char* kEmptyCount = "empty_count";
inline constexpr const char* kExactEndgameAvailable =
    "exact_endgame_available";
inline constexpr const char* kExactEndgameAgreement =
    "exact_endgame_agreement";
inline constexpr const char* kResultConsistency =
    "result_consistency";
}  // namespace confidence_factor

class ConfidenceFactors {
public:
    void set(std::string key, double value);
    [[nodiscard]] std::optional<double> get(
        std::string_view key) const noexcept;
    [[nodiscard]] const std::vector<std::pair<std::string, double>>&
    entries() const noexcept;

private:
    std::vector<std::pair<std::string, double>> entries_;
};

struct ConfidenceSample {
    std::string game_id;
    std::size_t ply{};
    std::size_t board_size{8};
    ConfidenceFactors factors;
};

/*
{
  "責務": { "IRawSignalProvider": "サンプルから取得できる生のsignal factorを返す差替え可能なproviderの契約を定義する" },
  "処理": [
    "id()で一意な識別子を返す",
    "provide()でsampleを読み取り、導出できたfactorだけを返す"
  ],
  "補足": [
    "providerはconfidence式を持たず、raw factorの供給だけを担う",
    "値が無いfactorは返さず、欠損として扱う（0で埋めない）",
    "返すfactorの値はConfidenceFactors::set()の検証（有限値・空でないkey）を通す"
  ]
}
*/
class IRawSignalProvider {
public:
    virtual ~IRawSignalProvider() = default;

    // provider識別子（provenance用）を返す
    [[nodiscard]] virtual std::string id() const = 0;
    // sampleから導出できるfactorを返す（導出不能なfactorは含めない）
    [[nodiscard]] virtual ConfidenceFactors provide(
        const ConfidenceSample& sample) const = 0;
};

struct ConfidenceBoardParameters {
    std::size_t board_size{8};
    std::size_t exact_endgame_empty_threshold{12};
    std::size_t midgame_ply_begin{12};
    std::size_t midgame_ply_end{44};
    double high_confidence_threshold{0.85};
    double high_confidence_audit_rate{0.05};

    // Baseline calculator scales. Different calculators may ignore them.
    double depth_scale{12.0};
    double nodes_scale{100000.0};
    double simulations_scale{10000.0};
    double candidate_gap_scale{1.0};
    double value_disagreement_scale{1.0};
    double eval_disagreement_scale{1.0};
    double monte_carlo_variance_scale{1.0};
};

struct ConfidenceEstimate {
    double confidence{};
    double uncertainty{1.0};
    double reanalysis_priority{1.0};
    bool exact_endgame_candidate{false};
};

class IConfidenceCalculator {
public:
    virtual ~IConfidenceCalculator() = default;

    [[nodiscard]] virtual std::string id() const = 0;
    [[nodiscard]] virtual ConfidenceEstimate evaluate(
        const ConfidenceSample& sample,
        const ConfidenceBoardParameters& parameters) const = 0;
};

class BaselineConfidenceCalculator final
    : public IConfidenceCalculator {
public:
    [[nodiscard]] std::string id() const override;
    [[nodiscard]] ConfidenceEstimate evaluate(
        const ConfidenceSample& sample,
        const ConfidenceBoardParameters& parameters) const override;
};

struct ReanalysisSelection {
    std::size_t sample_index{};
    ConfidenceEstimate estimate;
    bool random_audit{false};
};

[[nodiscard]] const ConfidenceBoardParameters&
find_confidence_board_parameters(
    const std::vector<ConfidenceBoardParameters>& parameters,
    std::size_t board_size);

[[nodiscard]] std::vector<ConfidenceBoardParameters>
default_confidence_board_parameters();

[[nodiscard]] std::vector<ReanalysisSelection>
select_reanalysis_samples(
    const std::vector<ConfidenceSample>& samples,
    const IConfidenceCalculator& calculator,
    const std::vector<ConfidenceBoardParameters>& parameters,
    std::size_t max_samples,
    std::uint64_t seed);

// 再評価対象に選ばれた理由。1件が複数の理由を持てる（provenance用）
enum class ReanalysisReason {
    kRandomAudit,
    kLowConfidence,
    kDisagreement,
    kCloseCandidate,
    kExactSolvable,
};

// 枠を得た段階。どの規則で選ばれたかを記録する
enum class ReanalysisStage {
    kRandomAudit,
    kSourceFloor,
    kPriority,
};

/*
{
  "責務": { "ReanalysisPolicy": "再評価の理由ごとの加点と閾値を定義する差替え可能な設定" },
  "フィールド": {
    "low_confidence_threshold": "confidenceがこれ未満なら low-confidence（0〜1）",
    "disagreement_threshold": "不一致factorがこれ以上なら disagreement（0〜1）",
    "close_candidate_gap": "top_candidate_gapがこれ未満なら close-candidate",
    "exact_solvable_requires_no_agreement": "exact候補のうち exact_endgame_agreement が未取得の時だけ exact-solvable とするか",
    "*_bonus": "各理由の加点。ranking_score = reanalysis_priority + 理由加点の合計",
    "audit_rate_floor": "random auditの実効監査率の下限（0〜1）。盤面parameterの監査率をこの値以上へ引き上げる",
    "audit_rate_ceiling": "random auditの実効監査率の上限（0〜1）。盤面parameterの監査率をこの値以下へ抑える",
    "audit_max_budget_share": "random auditに使う件数の上限を max_samples に対する割合で決める（0〜1）。残りの枠は low-confidence 等の priority に使う"
  },
  "補足": [
    "既定値は差替え可能な初期値で、正しい定義ではない",
    "加点は並べ替えにだけ使い、confidenceや校正値には影響させない",
    "監査件数の上限は ceil(audit_max_budget_share × max_samples) で、0の時は監査を行わない"
  ]
}
*/
struct ReanalysisPolicy {
    double low_confidence_threshold{0.5};
    double disagreement_threshold{0.5};
    double close_candidate_gap{0.1};
    bool exact_solvable_requires_no_agreement{true};
    double low_confidence_bonus{0.25};
    double disagreement_bonus{0.25};
    double close_candidate_bonus{0.1};
    double exact_solvable_bonus{0.25};
    double audit_rate_floor{0.0};
    double audit_rate_ceiling{1.0};
    double audit_max_budget_share{0.25};
};

/*
{
  "責務": { "ReanalysisQuota": "source単位・slice単位の再評価件数の上限を定める" },
  "フィールド": {
    "max_per_source": "1つのsource_idから選ぶ最大件数（0は無制限）",
    "max_per_slice": "1つのslice（盤面size×段階）から選ぶ最大件数（0は無制限）"
  }
}
*/
struct ReanalysisQuota {
    std::size_t max_per_source{0};
    std::size_t max_per_slice{0};
};

/*
{
  "責務": { "ReanalysisBudget": "1回の再評価計画の件数・計算量・quotaの上限を定める" },
  "フィールド": {
    "max_samples": "選ぶ最大件数",
    "max_compute_cost": "選んだ件数のcompute_costの合計上限（既定は無制限）",
    "quota": "source単位・slice単位の上限"
  },
  "補足": [
    "予算に収まらない高優先の候補は飛ばし、残りの予算で収まる候補を選ぶ"
  ]
}
*/
struct ReanalysisBudget {
    std::size_t max_samples{0};
    double max_compute_cost{std::numeric_limits<double>::infinity()};
    ReanalysisQuota quota;
};

/*
{
  "責務": { "ReanalysisInput": "再評価計画の1候補。sourceと計算コストを持つ" },
  "フィールド": {
    "source_id": "quotaと飢餓防止の単位となるデータ源の識別子（空不可）",
    "sample": "評価対象のconfidence sample",
    "compute_cost": "この候補を再評価する計算量（有限かつ0より大きい値）"
  }
}
*/
struct ReanalysisInput {
    std::string source_id;
    ConfidenceSample sample;
    double compute_cost{1.0};
};

/*
{
  "責務": { "ReanalysisPlanItem": "選ばれた1候補と、その選択の根拠（provenance）を表す" },
  "フィールド": {
    "input_index": "入力配列での位置",
    "game_id": "候補sampleのgame_id",
    "ply": "候補sampleの手数",
    "source_id": "候補のsource",
    "slice_id": "候補のslice（盤面size と段階。例: 8x8/midgame）",
    "stage": "枠を得た段階",
    "reasons": "該当した理由の一覧（入力に該当理由が無ければ空）",
    "ranking_score": "reanalysis_priority に理由加点を足した並べ替え値",
    "estimate": "calculatorが返した推定値",
    "compute_cost": "この候補の計算量",
    "calculator_id": "推定に使ったcalculatorの識別子"
  }
}
*/
struct ReanalysisPlanItem {
    std::size_t input_index{};
    std::string game_id;
    std::size_t ply{};
    std::string source_id;
    std::string slice_id;
    ReanalysisStage stage{ReanalysisStage::kPriority};
    std::vector<ReanalysisReason> reasons;
    double ranking_score{};
    ConfidenceEstimate estimate;
    double compute_cost{};
    std::string calculator_id;
};

/*
{
  "責務": { "ReanalysisPlan": "予算内で選ばれた再評価候補の順序付き一覧を表す" },
  "フィールド": {
    "items": "選択順（監査→source飢餓防止→priority順の順で並ぶ。各項目の stage で区別する）",
    "used_compute_cost": "選んだ候補のcompute_costの合計"
  }
}
*/
struct ReanalysisPlan {
    std::vector<ReanalysisPlanItem> items;
    double used_compute_cost{0.0};
};

/*
{
  "責務": { "plan_reanalysis_queue": "候補を理由付きで順位付けし、件数・計算量・quotaの予算内で再評価対象を選ぶ" },
  "処理": [
    "各候補をcalculatorで推定し、理由（low-confidence等）を判定する",
    "ranking_score（priority＋理由加点）の降順に並べ、同点は source_id・game_id・ply の順で決める",
    "high-confidenceのrandom auditを、候補の(source・game・ply)とseedから決まる値で選ぶ（入力の並びに依らない）。実効監査率は policy の上下限で挟み、件数は audit_max_budget_share までに抑える",
    "各sourceの最上位候補を1件ずつ選ぶ（飢餓防止）",
    "残りの枠を ranking 順に、件数・計算量・quotaに収まる候補で埋める"
  ],
  "引数": {
    "inputs": "候補の一覧（順序に依らず同じ選択の集合になる）",
    "calculator": "推定に使うcalculator",
    "parameters": "盤面size別parameter",
    "policy": "理由の閾値と加点",
    "budget": "件数・計算量・quotaの上限",
    "seed": "random auditの抽選seed（0は1として扱う）"
  },
  "戻り値": { "plan": "選ばれた候補の順序付き計画" },
  "副作用": { "なし": "入力と設定を読むだけで、外部状態を変えない" },
  "エラー": { "std::invalid_argument": "source_idが空、compute_costが有限かつ正でない、policyの閾値・加点が有限でない場合" },
  "補足": [
    "同じ入力と設定と seed からは同じ計画を返す",
    "ReanalysisStreamPlanner と同じ計画を返す（この関数は計画器へ全件を渡すラッパ）",
    "source飢餓防止は、sourceごとに最低1件を予算内で保証する方式である"
  ]
}
*/
[[nodiscard]] ReanalysisPlan plan_reanalysis_queue(
    const std::vector<ReanalysisInput>& inputs,
    const IConfidenceCalculator& calculator,
    const std::vector<ConfidenceBoardParameters>& parameters,
    const ReanalysisPolicy& policy,
    const ReanalysisBudget& budget,
    std::uint64_t seed);

/*
{
  "責務": { "ReanalysisStreamPlanner": "再評価候補を1件ずつ受け取り、順位の上位だけを上限付きで残して、旧方式と同じ再評価計画を作る（#209 bounded memory・#50 parity）" },
  "処理": [
    "add で候補の推定・理由・並べ替え値・監査の対象かを求め、順位の上位 prefix_limit 件だけを残す",
    "finish で残した候補を順位順に並べ、旧方式の監査（順位順に乱数を引く）→source飢餓防止→priority の順に予算内で選ぶ",
    "残した接頭辞の外まで選択が及んだ時は walk_complete を false にし、呼び出し側に接頭辞を広げて読み直させる"
  ],
  "引数": {
    "calculator": "推定に使う calculator（計画器より長く生きること。計画器は参照を持つ）",
    "parameters": "盤面size別parameter（計画器がコピーを持つ）",
    "policy": "理由の閾値と加点",
    "budget": "件数・計算量・quotaの上限",
    "seed": "監査の抽選の seed（0は1として扱う）",
    "prefix_limit": "残す順位の上位の件数。0 の時は 2 × max_samples + 監査上限。全件で選ぶには入力件数以上を渡す"
  },
  "戻り値": { "finish": "選ばれた候補の順序付き計画（plan_reanalysis_queue と同じ形式）" },
  "副作用": { "なし": "入力と設定を読むだけで、外部状態を変えない" },
  "エラー": {
    "std::invalid_argument": "コンストラクタで policy の値・max_compute_cost が不正な時。add で source_id が空、または compute_cost が有限かつ正でない時"
  },
  "補足": [
    "保持量は prefix_limit で決まり、入力の件数に比例しない",
    "旧方式の監査は順位の全体に依って乱数の並びが決まるため、接頭辞が足りないと選択が全件の結果と食い違う。その時 walk_complete は false を返す",
    "接頭辞が全件を覆う時、または選択が接頭辞の中で完結した時は、全件で選んだ結果と一致する",
    "同じ入力・設定・seed からは入力の並び順に依らず同じ計画になる"
  ]
}
*/
class ReanalysisStreamPlanner {
public:
    /*
    {
      "責務": { "ReanalysisStreamPlanner": "計画器を作る" },
      "処理": [
        "policy と budget の値を検査し、監査の上限と保持する順位の上位の件数を決める",
        "盤面size別parameterをコピーし、calculator の識別子を控える"
      ],
      "引数": {
        "calculator": "推定に使う calculator",
        "parameters": "盤面size別parameter",
        "policy": "理由の閾値と加点",
        "budget": "件数・計算量・quotaの上限",
        "seed": "監査の抽選の seed",
        "prefix_limit": "残す順位の上位の件数。0 は既定値（2 × max_samples + 監査上限）"
      },
      "副作用": "なし",
      "エラー": "policy の値・max_compute_cost が不正な時は std::invalid_argument"
    }
    */
    ReanalysisStreamPlanner(
        const IConfidenceCalculator& calculator,
        const std::vector<ConfidenceBoardParameters>& parameters,
        const ReanalysisPolicy& policy,
        const ReanalysisBudget& budget,
        std::uint64_t seed,
        std::size_t prefix_limit = 0);

    /*
    {
      "責務": { "add": "再評価候補を1件受け取り、順位の上位の上限の中で残すかを決める" },
      "処理": [
        "source_id と compute_cost を検査する",
        "候補の推定・理由・並べ替え値を求め、高confidenceかと実効監査率を控える（入力の番号は受け取った順）",
        "順位の上位 prefix_limit 件の heap に入れる"
      ],
      "引数": { "input": "再評価候補" },
      "副作用": "内部の保持集合を更新する",
      "エラー": "source_id が空、または compute_cost が有限かつ正でない時は std::invalid_argument"
    }
    */
    void add(const ReanalysisInput& input);

    /*
    {
      "責務": { "prefix_limit": "残す順位の上位の件数（既定値を解決した後の値）を返す" },
      "戻り値": { "std::size_t": "順位の上位の保持件数" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] std::size_t prefix_limit() const;

    /*
    {
      "責務": { "finish": "保持した順位の上位から、旧方式と同じ予算内の再評価計画を作る" },
      "処理": [
        "保持した候補を並べ替え順に並べる",
        "旧方式の監査（順位順に高confidenceの候補ごとに乱数を1回引く）→source飢餓防止→priority の順に、件数・計算量・quotaに収まる候補を選ぶ",
        "選択が保持の末尾まで及んだかを walk_complete に書く"
      ],
      "引数": {
        "walk_complete": "選択が保持の外へ及ばず、全件で選んだ結果と一致する時 true を書く（nullptr 可）"
      },
      "戻り値": { "ReanalysisPlan": "選ばれた候補の順序付き計画" },
      "副作用": "なし（何度呼んでも同じ結果）",
      "補足": ["入力を1件も add していない時、または max_samples が 0 の時は空の計画を返し、walk_complete は true"]
    }
    */
    [[nodiscard]] ReanalysisPlan finish(bool* walk_complete = nullptr) const;

private:
    // 保持する候補。入力の情報と推定・理由・並べ替え値、監査の対象かを持つ
    struct Entry {
        std::size_t index{};
        ReanalysisInput input;
        ConfidenceEstimate estimate;
        std::vector<ReanalysisReason> reasons;
        double ranking_score{};
        std::string slice_id;
        bool high_confidence{false};
        double audit_rate{0.0};
    };

    const IConfidenceCalculator& calculator_;
    std::vector<ConfidenceBoardParameters> parameters_;
    ReanalysisPolicy policy_;
    ReanalysisBudget budget_;
    std::uint64_t seed_;
    std::string calculator_id_;
    std::size_t audit_cap_{0};
    std::size_t prefix_limit_{0};
    std::size_t next_index_{0};
    std::vector<Entry> top_;
    // 全件の内訳（接頭辞の外に候補が残るかの判定に使う。件数は source 数と高confidenceの有無で決まる）
    std::map<std::string, std::size_t> source_total_;
    std::size_t high_confidence_total_{0};
};

/*
{
  "責務": { "reanalysis_plan_to_json": "再評価計画を provenance 付きのJSON文字列へ変換する" },
  "処理": [
    "各選択項目の source・slice・段階・理由・推定値・計算量・calculator識別子を書き出す"
  ],
  "引数": { "plan": "変換する再評価計画" },
  "戻り値": { "json": "provenance付きJSON文字列（キーの順序は固定）" },
  "副作用": { "なし": "文字列を返すだけで、ファイルへ書かない" }
}
*/
[[nodiscard]] std::string reanalysis_plan_to_json(
    const ReanalysisPlan& plan);

[[nodiscard]] double normalized_policy_entropy(
    const std::vector<double>& policy);

[[nodiscard]] double move_disagreement(
    const std::vector<Position>& moves);

[[nodiscard]] double value_disagreement_stddev(
    const std::vector<double>& values);

[[nodiscard]] double sample_variance(
    const std::vector<double>& values);

/*
{
  "責務": { "merge_raw_signals": "providerが導出したraw factorをsampleへ補完する" },
  "処理": [
    "providerからfactorを取得する",
    "sampleに既に存在するkeyは残し、無いkeyだけを追加する"
  ],
  "引数": {
    "sample": "補完先のconfidence sample",
    "provider": "factorを供給するprovider"
  },
  "副作用": { "sample.factors": "欠損factorを追加する（既存値は変更しない）" },
  "エラー": { "std::invalid_argument": "providerが返した値が有限値でない、またはkeyが空" },
  "補足": [
    "既存のsource値を優先し、provider由来の値で上書きしない",
    "provider由来の値も欠損を0で埋めない"
  ]
}
*/
void merge_raw_signals(
    ConfidenceSample& sample,
    const IRawSignalProvider& provider);

[[nodiscard]] std::string confidence_sample_to_json(
    const ConfidenceSample& sample);

[[nodiscard]] ConfidenceSample parse_confidence_sample_json(
    std::string_view json);

/*
{
  "責務": { "ScoreDiagnostic": "1つのscore出力がどのfactorからどれだけ寄与したかを記録する" },
  "フィールド": {
    "output": "寄与先のscore名（value_confidence等）",
    "factor": "寄与元のfactor key（欠損時の既定値なら既定値の由来）",
    "normalized": "0〜1へ正規化した値（trust側またはrisk側は出力の定義に従う）",
    "contribution": "出力値への寄与量",
    "defaulted": "出力に寄与factorが1つも無く、出力の既定値を使った時にtrue"
  },
  "補足": [
    "低confidenceの理由を説明するための診断情報で、routingの入力には使わない",
    "contributionは平均の各要素の寄与（正規化値÷要素数）を表す"
  ]
}
*/
struct ScoreDiagnostic {
    std::string output;
    std::string factor;
    double normalized{};
    double contribution{};
    bool defaulted{false};
};

/*
{
  "責務": { "ScorePolicyOutput": "score policyが返す未校正の出力一式を保持する" },
  "フィールド": {
    "value_confidence": "価値評価をどの程度信用できるか（0〜1、高いほど信頼）",
    "best_move_confidence": "最善手の選択をどの程度信用できるか（0〜1、高いほど信頼）",
    "policy_uncertainty": "policy分布の不確実性（0〜1、高いほど不確実）",
    "search_instability": "探索結果のぶれ（0〜1、高いほど不安定）",
    "disagreement": "AI・評価器間の不一致（0〜1、高いほど不一致）",
    "epistemic_uncertainty": "モデル知識の不足による不確実性（0〜1、高いほど不確実）",
    "ood_score": "生成元や局面が学習分布から外れている度合い（0〜1、高いほど外れ）",
    "uncalibrated_routing_score": "校正前の総合信頼度。診断専用でrouting入力にしない",
    "diagnostics": "各出力への寄与の内訳"
  },
  "補足": [
    "全フィールドは有限値かつ0〜1の範囲でなければならない（calculate時に検証する）",
    "欠損factorしか無い出力は、信頼側は0、不確実側は1（不明は不確実側へ倒す）"
  ]
}
*/
struct ScorePolicyOutput {
    double value_confidence{};
    double best_move_confidence{};
    double policy_uncertainty{1.0};
    double search_instability{1.0};
    double disagreement{1.0};
    double epistemic_uncertainty{1.0};
    double ood_score{1.0};
    double uncalibrated_routing_score{};
    std::vector<ScoreDiagnostic> diagnostics;
};

/*
{
  "責務": { "CalibrationMetadata": "校正済みscoreの再現に必要な版・データ・設定の情報を保持する" },
  "フィールド": {
    "policy_id": "使用したscore policyの識別子",
    "policy_version": "score policyの版",
    "calibrator_id": "使用したcalibratorの識別子",
    "calibrator_version": "calibratorの版",
    "calibration_dataset_id": "校正に使ったdatasetの識別子",
    "board_size": "局面の盤面サイズ（6・8・10）",
    "phase": "opening・midgame・endgameのいずれか",
    "teacher_quality_min": "教師の品質下限（0〜1）",
    "config_hash": "policy・calibrator・盤面parameterから作る設定hash（16桁の16進数）"
  },
  "補足": [
    "同じ入力と設定なら同じ値になる（決定的）",
    "calibration_dataset_idが空の場合は校正結果を作らない"
  ]
}
*/
struct CalibrationMetadata {
    std::string policy_id;
    std::string policy_version;
    std::string calibrator_id;
    std::string calibrator_version;
    std::string calibration_dataset_id;
    std::size_t board_size{8};
    std::string phase;
    double teacher_quality_min{0.0};
    std::string config_hash;
};

/*
{
  "責務": { "CalibratedRoutingScore": "校正済みの総合信頼度だけを保持し、routingへ渡せる唯一の型とする" },
  "フィールド": {
    "final_routing_confidence": "calibrator通過後の総合信頼度（0〜1）",
    "calibrator_id": "校正に使ったcalibratorの識別子"
  },
  "補足": [
    "aggregateのため暗黙変換を持たないaggregateにしている。double等の未校正値から作れない",
    "作成はcalculate_confidence_scores()だけが行う"
  ]
}
*/
struct CalibratedRoutingScore {
    double final_routing_confidence{};
    std::string calibrator_id;
};

/*
{
  "責務": { "ConfidenceScoreReport": "1件のsampleに対するscore policy・calibrator・metadata・routing入力の結果をまとめる" },
  "フィールド": {
    "scores": "score policyの未校正出力（診断用の値を含む）",
    "routing": "routingへ渡せる校正済みの総合信頼度",
    "metadata": "再現に必要な版・データ・設定の情報"
  },
  "補足": [
    "routingはscoresではなくroutingだけを見る（未校正値のhard routingを防ぐ）"
  ]
}
*/
struct ConfidenceScoreReport {
    ScorePolicyOutput scores;
    CalibratedRoutingScore routing;
    CalibrationMetadata metadata;
};

/*
{
  "責務": { "IScorePolicy": "raw factorから未校正のscore一式を計算する差替え可能なpolicyの契約を定義する" },
  "処理": [
    "id()とversion()で再現に必要な識別子と版を返す",
    "evaluate()でsampleと盤面parameterからScorePolicyOutputを返す"
  ],
  "補足": [
    "policyは校正を行わない。返す値は未校正である",
    "policyが不正な値（NaN・Inf・範囲外）を返した場合、calculate_confidence_scores()が拒否する"
  ]
}
*/
class IScorePolicy {
public:
    virtual ~IScorePolicy() = default;

    // policy識別子を返す（provenance用）
    [[nodiscard]] virtual std::string id() const = 0;
    // policyの版を返す（設定変更時は更新する）
    [[nodiscard]] virtual std::string version() const = 0;
    // sampleから未校正のscore一式を計算する
    [[nodiscard]] virtual ScorePolicyOutput evaluate(
        const ConfidenceSample& sample,
        const ConfidenceBoardParameters& parameters) const = 0;
};

/*
{
  "責務": { "IScoreCalibrator": "未校正の総合信頼度を校正済みの値へ写す差替え可能なcalibratorの契約を定義する" },
  "処理": [
    "id()とversion()で再現に必要な識別子と版を返す",
    "calibrate()で入力を0〜1の校正済み値へ写す"
  ],
  "補足": [
    "calibratorは入力を非有限値・範囲外として扱わず、呼び出し側が事前に検証する",
    "出力が不正な場合はcalculate_confidence_scores()が拒否する"
  ]
}
*/
class IScoreCalibrator {
public:
    virtual ~IScoreCalibrator() = default;

    // calibrator識別子を返す（provenance用）
    [[nodiscard]] virtual std::string id() const = 0;
    // calibratorの版を返す（parameter変更時は更新する）
    [[nodiscard]] virtual std::string version() const = 0;
    // 未校正値（0〜1）を校正済み値へ写す
    [[nodiscard]] virtual double calibrate(double uncalibrated) const = 0;
};

/*
{
  "責務": { "LogisticCalibrator": "未校正値をlogit空間で線形変換する（Platt scaling）" },
  "フィールド": {
    "slope": "logit変換後に掛ける傾き（有限値）",
    "intercept": "logit変換後に加える切片（有限値）"
  },
  "処理": [
    "入力を端を避けた範囲へ丸めてlogitを取る",
    "slope倍してinterceptを加える",
    "シグモイドで0〜1へ戻す"
  ],
  "補足": [
    "slope=1, intercept=0 なら入力をほぼそのまま返す"
  ]
}
*/
class LogisticCalibrator final : public IScoreCalibrator {
public:
    // slopeとinterceptは有限値でなければならない
    LogisticCalibrator(double slope, double intercept);

    [[nodiscard]] std::string id() const override;
    [[nodiscard]] std::string version() const override;
    [[nodiscard]] double calibrate(double uncalibrated) const override;

private:
    double slope_;
    double intercept_;
};

/*
{
  "責務": { "TemperatureCalibrator": "未校正値をlogit空間で温度スケーリングする（temperature scaling）" },
  "フィールド": {
    "temperature": "logitを割る温度（正の有限値）。1より大きいと確信度を弱める"
  },
  "処理": [
    "入力を端を避けた範囲へ丸めてlogitを取る",
    "temperatureで割る",
    "シグモイドで0〜1へ戻す"
  ],
  "補足": [
    "temperature=1 なら入力をほぼそのまま返す"
  ]
}
*/
class TemperatureCalibrator final : public IScoreCalibrator {
public:
    // temperatureは正の有限値でなければならない
    explicit TemperatureCalibrator(double temperature);

    [[nodiscard]] std::string id() const override;
    [[nodiscard]] std::string version() const override;
    [[nodiscard]] double calibrate(double uncalibrated) const override;

private:
    double temperature_;
};

/*
{
  "責務": { "BaselineScorePolicy": "利用可能なraw factorから既定のscore一式を計算する参照実装" },
  "処理": [
    "生成元・探索量・一致度・分散などを0〜1のtrust/riskへ正規化する",
    "各出力は関係するfactorの平均で作り、欠損だけの出力は安全側の既定値にする",
    "final_routing_confidenceの候補として、信頼側の出力の最小値を校正前の総合値にする"
  ],
  "補足": [
    "weightや既定値は正しい定義ではなく差替え可能な初期値である",
    "policyのversionは計算式を変えたら更新する"
  ]
}
*/
class BaselineScorePolicy final : public IScorePolicy {
public:
    [[nodiscard]] std::string id() const override;
    [[nodiscard]] std::string version() const override;
    [[nodiscard]] ScorePolicyOutput evaluate(
        const ConfidenceSample& sample,
        const ConfidenceBoardParameters& parameters) const override;
};

/*
{
  "責務": { "calculate_confidence_scores": "policy・calibrator・metadataを組み合わせて1件のsampleのscoreを決定的に計算する" },
  "処理": [
    "parametersの盤面サイズがsampleと一致するか検証する",
    "校正用contextのdataset idと教師品質下限を検証する",
    "policyで未校正のscore一式を計算し、各値が有限値かつ0〜1か検証する",
    "総合値だけをcalibratorへ通し、結果が0〜1か検証する",
    "config_hashを含むmetadataを作り、routing入力を校正済みの型で包んで返す"
  ],
  "引数": {
    "sample": "対象のconfidence sample",
    "parameters": "sampleと同じ盤面サイズのparameter",
    "policy": "未校正scoreを計算するpolicy",
    "calibrator": "総合値を校正するcalibrator",
    "context": "校正に使ったdataset idと教師品質下限"
  },
  "戻り値": { "report": "scoreとrouting入力とmetadataを含むreport" },
  "副作用": { "なし": "入力を変更せず、同じ入力から同じ結果を返す" },
  "エラー": {
    "std::invalid_argument": "盤面サイズの不一致、dataset idの空、品質下限の範囲外、NaN・Inf・0〜1外のscore"
  },
  "補足": [
    "uncalibrated_routing_scoreは診断用で、routingへは校正済みのroutingだけを渡す"
  ]
}
*/
[[nodiscard]] ConfidenceScoreReport calculate_confidence_scores(
    const ConfidenceSample& sample,
    const ConfidenceBoardParameters& parameters,
    const IScorePolicy& policy,
    const IScoreCalibrator& calibrator,
    const std::string& calibration_dataset_id,
    double teacher_quality_min);

/*
{
  "責務": { "route_to_trusted_lane": "校正済みの総合信頼度を閾値と比べ、信頼レーンへ入れるかを決める" },
  "処理": [
    "thresholdが0〜1の有限値か検証する",
    "校正済みの総合信頼度が閾値以上か判定する"
  ],
  "引数": {
    "score": "calculate_confidence_scores()が作った校正済みの総合信頼度",
    "threshold": "信頼レーンへ入る下限（0〜1）"
  },
  "戻り値": { "trusted": "信頼レーンへ入る時true（人手の再評価対象にしない側）" },
  "エラー": { "std::invalid_argument": "thresholdが0〜1外、またはNaN・Inf" },
  "補足": [
    "引数はCalibratedRoutingScoreに限定し、未校正のdoubleや診断値を渡せないようにしている"
  ]
}
*/
[[nodiscard]] bool route_to_trusted_lane(
    const CalibratedRoutingScore& score,
    double threshold);

/*
{
  "責務": { "confidence_config_hash": "policy・calibrator・盤面parameterから再現用の設定hashを作る" },
  "処理": [
    "識別子・版・盤面parameterを固定順の文字列へ直列化する",
    "文字列からFNV-1a 64bitで16桁の16進数を作る"
  ],
  "引数": {
    "policy": "使用するpolicy",
    "calibrator": "使用するcalibrator",
    "parameters": "使用する盤面parameter"
  },
  "戻り値": { "hash": "16桁の16進数の文字列" },
  "補足": [
    "暗号用途ではなく、設定が変わったかを追跡するための識別子である"
  ]
}
*/
[[nodiscard]] std::string confidence_config_hash(
    const IScorePolicy& policy,
    const IScoreCalibrator& calibrator,
    const ConfidenceBoardParameters& parameters);

}  // namespace kadoka::othello
