#include "kadoka_othello/kadoka_best_promotion_gate.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::othello::best_gate {
namespace {

/*
{
  "責務": { "add_check": "判定条件の結果を報告に追加し、不合格なら失敗の一覧にも名前を残す（判定の抜けを防ぐため）" },
  "引数": {
    "report": "結果を積む報告",
    "name": "判定条件の名前",
    "passed": "合格なら真",
    "reason": "不合格の理由"
  },
  "副作用": "report の checks と failed を変更する"
}
*/
void add_check(KadokaBestPromotionReport& report, const std::string& name, bool passed, const std::string& reason) {
    report.checks.push_back({name, passed, passed ? std::string{} : reason});
    if (!passed) {
        report.failed.push_back(name);
    }
}

/*
{
  "責務": { "check_slice": "phase や slice の成績が、対局数不足や重大な弱点になっていないかを判定する" },
  "処理": [
    "対局数が min_games_per_slice 未満なら insufficient_evidence で不合格にする",
    "Wilson 上限が major_regression_upper 未満なら major_weakness で不合格にする",
    "それ以外は合格にする"
  ],
  "引数": {
    "report": "結果を積む報告",
    "name": "判定条件の名前",
    "stat": "phase または slice の成績",
    "profile": "判定規則"
  },
  "副作用": "report の checks と failed を変更する"
}
*/
void check_slice(KadokaBestPromotionReport& report,
                 const std::string& name,
                 const dan_gate::MatchStat& stat,
                 const BestGateProfile& profile) {
    if (stat.games < profile.min_games_per_slice) {
        add_check(report, name, false, "insufficient_evidence");
        return;
    }
    const bool weak = wilson_upper_bound(stat, profile.z) < profile.major_regression_upper;
    add_check(report, name, !weak, "major_weakness");
}

}  // namespace

double wilson_upper_bound(const dan_gate::MatchStat& stat, double z) {
    // 下限と同じ式の上側。対局数の整合は score_rate_of が検査する
    const double p = dan_gate::score_rate_of(stat);
    if (stat.games == 0) return 1.0;
    const double n = static_cast<double>(stat.games);
    const double z2 = z * z;
    const double center = p + z2 / (2.0 * n);
    const double width = z * std::sqrt(p * (1.0 - p) / n + z2 / (4.0 * n * n));
    const double upper = (center + width) / (1.0 + z2 / n);
    return std::clamp(upper, 0.0, 1.0);
}

KadokaBestPromotionReport evaluate_kadoka_best_promotion_gate(
    const KadokaBestPromotionInput& input,
    const BestGateProfile& profile) {
    KadokaBestPromotionReport report;
    report.profile_version = profile.version;

    // 相手が1つも無い、または Champion か Hall of Fame が欠けると、総合判定の材料が足りない（fail closed）
    std::size_t champions = 0;
    std::size_t halls = 0;
    for (const auto& opponent : input.opponents) {
        if (opponent.role == SuiteRole::Champion) {
            ++champions;
        } else {
            ++halls;
        }
    }
    add_check(report, "suite:champion_present", champions > 0, "missing_champion");
    add_check(report, "suite:hall_of_fame_present", halls > 0, "missing_hall_of_fame");

    for (const auto& opponent : input.opponents) {
        const std::string& name = opponent.name;

        // 同じ時間 profile で比べたことを確かめる（time profile が違う比較は上回りの証拠にしない）
        add_check(report,
                  "time_profile:" + name,
                  opponent.time_profile == input.expected_time_profile,
                  "time_profile_mismatch");

        // 全体の成績。Champion は上回り、Hall of Fame は退行しないことを要求する
        const dan_gate::MatchStat& overall = opponent.overall;
        if (opponent.role == SuiteRole::Champion) {
            if (overall.games < profile.min_games) {
                add_check(report, "champion:" + name, false, "insufficient_evidence");
            } else {
                const bool superior =
                    dan_gate::wilson_lower_bound(overall, profile.z) > profile.champion_score_threshold;
                add_check(report, "champion:" + name, superior, "not_superior");
            }
        } else {
            if (overall.games < profile.min_games) {
                add_check(report, "hall_of_fame:" + name, false, "insufficient_evidence");
            } else {
                const bool holds = dan_gate::score_rate_of(overall) >= profile.hall_of_fame_floor;
                add_check(report, "hall_of_fame:" + name, holds, "regression");
            }
        }

        // 全体の Glicko 優位は正であることを要求する
        add_check(report, "glicko:" + name, opponent.glicko_advantage > 0.0, "non_positive_glicko");

        // 序盤・中盤・終盤の重大な弱点を見る
        check_slice(report, "phase:" + name + ":opening", opponent.phases.opening, profile);
        check_slice(report, "phase:" + name + ":midgame", opponent.phases.midgame, profile);
        check_slice(report, "phase:" + name + ":endgame", opponent.phases.endgame, profile);

        // 色・盤面サイズなど別の切り口の重大な退行を見る
        for (const auto& slice : opponent.slices) {
            check_slice(report, "slice:" + name + ":" + slice.label, slice.stat, profile);
        }
    }

    // 既存 gate の合否を束ねる。空なら判定の材料が無いので不合格にする
    add_check(report, "components:present", !input.components.empty(), "no_components");
    for (const auto& component : input.components) {
        add_check(report, "component:" + component.name, component.passed,
                  component.reason.empty() ? std::string("failed") : component.reason);
    }

    report.passed = report.failed.empty();
    return report;
}

}  // namespace kadoka::othello::best_gate
