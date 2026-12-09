#include "kadoka_othello/dan_strength_gate.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::othello::dan_gate {
namespace {

/*
{
  "責務": { "validate_stat": "対戦成績の内訳と対局数が一致するかを確かめる（不一致の入力で誤った合否を出さないため）" },
  "引数": { "stat": "検査する対戦成績" },
  "エラー": "wins + draws + losses が games と一致しなければ std::invalid_argument を投げる",
  "副作用": "なし"
}
*/
void validate_stat(const MatchStat& stat) {
    if (stat.wins + stat.draws + stat.losses != stat.games) {
        throw std::invalid_argument("dan_strength_gate: match stat の内訳が対局数と一致しません");
    }
}

/*
{
  "責務": { "slice_passes": "phase slice が min_games_per_slice 以上の対局数で、Wilson 下限が閾値を超えるかを返す" },
  "引数": { "stat": "slice の成績", "profile": "判定規則" },
  "戻り値": { "bool": "上回りを示せたら真" },
  "副作用": "なし"
}
*/
bool slice_passes(const MatchStat& stat, const DanGateProfile& profile) {
    if (stat.games < profile.min_games_per_slice) return false;
    return wilson_lower_bound(stat, profile.z) > profile.score_threshold;
}

/*
{
  "責務": { "slice_insufficient": "phase slice のうち対局数が足りないものがあるかを返す" },
  "引数": { "slices": "phase 別の成績", "profile": "判定規則" },
  "戻り値": { "bool": "対局数が足りない slice があれば真" },
  "副作用": "なし"
}
*/
bool slice_insufficient(const PhaseSlices& slices, const DanGateProfile& profile) {
    return slices.opening.games < profile.min_games_per_slice ||
           slices.midgame.games < profile.min_games_per_slice ||
           slices.endgame.games < profile.min_games_per_slice;
}

}  // namespace

double score_rate_of(const MatchStat& stat) {
    validate_stat(stat);
    if (stat.games == 0) return 0.0;
    return (static_cast<double>(stat.wins) + 0.5 * static_cast<double>(stat.draws)) /
           static_cast<double>(stat.games);
}

double wilson_lower_bound(const MatchStat& stat, double z) {
    validate_stat(stat);
    if (stat.games == 0) return 0.0;

    // 得点率 p と対局数 n から Wilson 区間の下限を求める（引き分けは半分の勝ちとして扱う近似）
    const double n = static_cast<double>(stat.games);
    const double p = score_rate_of(stat);
    const double z2 = z * z;
    const double center = p + z2 / (2.0 * n);
    const double margin = z * std::sqrt(p * (1.0 - p) / n + z2 / (4.0 * n * n));
    return (center - margin) / (1.0 + z2 / n);
}

GateCheck evaluate_superiority(
    const std::string& name,
    const MatchStat& stat,
    std::size_t min_games,
    const DanGateProfile& profile) {
    validate_stat(stat);

    GateCheck check;
    check.name = name;
    check.score_rate = score_rate_of(stat);
    check.lower_bound = wilson_lower_bound(stat, profile.z);

    // 対局数が足りない時は、統計的に判定できないので合格にしない
    if (stat.games < min_games) {
        check.passed = false;
        check.reason = "insufficient_evidence";
        return check;
    }
    // 得点率の下限が閾値を超えた時だけ「明確に上回る」とみなす
    if (check.lower_bound > profile.score_threshold) {
        check.passed = true;
        return check;
    }
    check.passed = false;
    check.reason = "not_superior";
    return check;
}

DanStrengthReport evaluate_dan_strength_gate(
    const DanStrengthInput& input,
    const DanGateProfile& profile) {
    DanStrengthReport report;
    report.profile_version = profile.version;
    report.human_calibration_status = kHumanCalibrationInsufficient;

    // 1. 基準 AI に対する明確な上回り（Random・Obake Maru・Obake Kadoka）
    report.checks.push_back(evaluate_superiority(
        "random_superiority", input.random, profile.min_games, profile));
    report.checks.push_back(evaluate_superiority(
        "obake_maru_superiority", input.obake_maru, profile.min_games, profile));
    report.checks.push_back(evaluate_superiority(
        "obake_kadoka_superiority", input.obake_kadoka, profile.min_games, profile));

    // 2. #80 解放度専門 AI に対する overall の上回り
    report.checks.push_back(evaluate_superiority(
        "openness_overall_superiority", input.openness_overall, profile.min_games, profile));

    // 3. phase slice の上回り。1 slice だけの勝ちで overall を誤魔化さないよう、必要数以上を求める
    GateCheck slices_check;
    slices_check.name = "openness_phase_slices";
    std::size_t passing = 0;
    passing += slice_passes(input.openness_slices.opening, profile) ? 1 : 0;
    passing += slice_passes(input.openness_slices.midgame, profile) ? 1 : 0;
    passing += slice_passes(input.openness_slices.endgame, profile) ? 1 : 0;
    // 対局数の足りない slice が 1 つでもあれば、データが揃っていないので合格にしない（fail closed）
    if (slice_insufficient(input.openness_slices, profile)) {
        slices_check.reason = "insufficient_evidence";
    } else if (passing >= profile.required_passing_slices) {
        slices_check.passed = true;
    } else {
        slices_check.reason = "single_slice_dependency";
    }
    report.checks.push_back(slices_check);

    // 4. 計算量の予算（探索を使わない形で守れているかを含む）
    GateCheck latency_check;
    latency_check.name = "latency_budget";
    if (!input.compute.p95_think_us.has_value()) {
        latency_check.reason = "latency_unmeasured";
    } else if (!profile.p95_think_budget_us.has_value()) {
        latency_check.reason = "latency_budget_unset";
    } else if (*input.compute.p95_think_us > *profile.p95_think_budget_us) {
        latency_check.reason = "latency_over_budget";
    } else {
        latency_check.passed = true;
    }
    report.checks.push_back(latency_check);

    // 5. 非合法手を返さないこと
    GateCheck legal_check;
    legal_check.name = "no_invalid_moves";
    legal_check.passed = input.compute.invalid_moves == 0;
    if (!legal_check.passed) legal_check.reason = "invalid_moves_found";
    report.checks.push_back(legal_check);

    // 6. 探索を使っていないことの検証（deep search 非依存の family identity）
    GateCheck search_check;
    search_check.name = "search_free_identity";
    search_check.passed = input.compute.search_free;
    if (!search_check.passed) search_check.reason = "search_identity_unverified";
    report.checks.push_back(search_check);

    for (const GateCheck& check : report.checks) {
        if (!check.passed) report.failed.push_back(check.name);
    }
    report.passed = report.failed.empty();
    return report;
}

double multiple_comparison_alpha(double alpha, std::size_t comparisons) {
    if (!(alpha > 0.0 && alpha < 1.0)) {
        throw std::invalid_argument("alpha must be between 0 and 1");
    }
    if (comparisons == 0) {
        throw std::invalid_argument("comparisons must be at least 1");
    }
    return alpha / static_cast<double>(comparisons);
}

}  // namespace kadoka::othello::dan_gate
