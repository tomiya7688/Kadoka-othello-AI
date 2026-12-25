#include "simple_learning/path_variant_gate.hpp"

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>

namespace kadoka::othello::simple_learning {

namespace {

// 有限な実数だけを受け付ける（NaN・Inf で判定が崩れるのを防ぐ）
void require_finite_value(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " は有限な値である必要があります");
    }
}

// 閾値が 0 以上の有限な値かを確かめる
void require_non_negative(double value, const char* name) {
    require_finite_value(value, name);
    if (value < 0.0) {
        throw std::invalid_argument(std::string(name) + " は 0 以上である必要があります");
    }
}

// 閾値の組が規則に合うかを確かめる（不正な閾値で採否が緩まないように、先に拒否する）
void validate_profile(const PathVariantGateProfile& profile) {
    require_finite_value(profile.min_target_gain_lower, "min_target_gain_lower");
    require_non_negative(profile.max_variance_increase, "max_variance_increase");
    require_non_negative(profile.max_unseen_regression, "max_unseen_regression");
    require_non_negative(profile.max_global_regression, "max_global_regression");
    require_non_negative(profile.max_league_regression, "max_league_regression");
    require_finite_value(profile.min_ablation_drop, "min_ablation_drop");
}

// 1 つの判定条件を作る（合否と理由を組にする）
PathVariantCheck make_check(std::string name, bool pass, std::string reason) {
    PathVariantCheck check;
    check.name = std::move(name);
    check.pass = pass;
    check.reason = std::move(reason);
    return check;
}

// JSON の文字列として安全な形（引用符・円記号・制御文字の退避）にする
std::string json_string(const std::string& text) {
    std::string out = "\"";
    for (char ch : text) {
        // 引用符と円記号は直前に円記号を付ける
        if (ch == '"' || ch == '\\') {
            out += '\\';
            out += ch;
        } else if (static_cast<unsigned char>(ch) < 0x20) {
            // 制御文字は \u00XX の形に退避する
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(static_cast<unsigned char>(ch)));
            out += buffer;
        } else {
            out += ch;
        }
    }
    out += '"';
    return out;
}

// 判定の結論を JSON 用の名前にする
const char* decision_name(PathVariantDecision decision) {
    return decision == PathVariantDecision::AdoptPathVariant ? "adopt_path_variant" : "keep_position_only";
}

}  // namespace

PathVariantGateReport evaluate_path_variant_gate(
    const PathVariantEvidence& evidence,
    const PathVariantGateProfile& profile) {
    validate_profile(profile);
    require_finite_value(evidence.target_gain, "target_gain");
    require_finite_value(evidence.target_gain_lower, "target_gain_lower");
    require_finite_value(evidence.variance_delta, "variance_delta");
    require_finite_value(evidence.unseen_gain, "unseen_gain");
    require_finite_value(evidence.global_delta, "global_delta");
    require_finite_value(evidence.league_delta, "league_delta");
    require_finite_value(evidence.shuffle_drop, "shuffle_drop");

    PathVariantGateReport report;
    report.version = kPathVariantGateVersion;
    report.variant_name = evidence.variant_name;

    // 1. 計算量・容量の一致。違えば改善が計算量の差から来ているかもしれず、比較として無効
    report.checks.push_back(make_check(
        "same_compute",
        evidence.same_compute,
        evidence.same_compute ? "control と同じ計算量・容量" : "計算量・容量が control と違う（比較は無効）"));

    // 2. 対象スライスでの統計的な改善。下限が閾値を超えることを求める
    const bool target_ok = evidence.target_gain_lower > profile.min_target_gain_lower;
    report.checks.push_back(make_check(
        "target_slice_gain",
        target_ok,
        target_ok ? "対象スライスの改善の下限が閾値を超えた" : "対象スライスの改善を統計的に示せなかった"));

    // 3. 転置局面の value の一致。ばらつきの増加が上限以内であることを求める
    const bool intrinsic_ok = evidence.variance_delta <= profile.max_variance_increase;
    report.checks.push_back(make_check(
        "intrinsic_consistency",
        intrinsic_ok,
        intrinsic_ok ? "転置局面の value のばらつきが悪化しない" : "転置局面の value のばらつきが悪化した"));

    // 4. unseen-history での退行が上限以内であること
    const bool unseen_ok = evidence.unseen_gain >= -profile.max_unseen_regression;
    report.checks.push_back(make_check(
        "unseen_history",
        unseen_ok,
        unseen_ok ? "unseen-history で重大な退行がない" : "unseen-history で退行した"));

    // 5. global holdout での退行が上限以内であること
    const bool global_ok = evidence.global_delta >= -profile.max_global_regression;
    report.checks.push_back(make_check(
        "global_holdout",
        global_ok,
        global_ok ? "global holdout で重大な退行がない" : "global holdout で退行した"));

    // 6. position-only Champion との League。未実施なら合格にしない（fail closed）
    const bool league_ok =
        evidence.league_evaluated && evidence.league_delta >= -profile.max_league_regression;
    report.checks.push_back(make_check(
        "league_vs_champion",
        league_ok,
        !evidence.league_evaluated ? "League を実施していない（合格にしない）"
                                   : (league_ok ? "League で重大な退行がない" : "League で退行した")));

    // 7. 経路 shuffle の対照で寄与が確認できること。未実施なら合格にしない
    const bool ablation_ok =
        evidence.ablation_evaluated && evidence.shuffle_drop > profile.min_ablation_drop;
    report.checks.push_back(make_check(
        "history_ablation",
        ablation_ok,
        !evidence.ablation_evaluated ? "経路の shuffle・remove の対照を実施していない（合格にしない）"
                                     : (ablation_ok ? "経路を崩すと性能が落ち、寄与が確認できた"
                                                    : "経路を崩しても性能が落ちず、寄与が確認できない")));

    // 不合格の理由を集める。1 つでも不合格なら position-only を維持する
    for (const PathVariantCheck& check : report.checks) {
        if (!check.pass) {
            report.rejection_reasons.push_back(check.name + ": " + check.reason);
        }
    }
    report.decision = report.rejection_reasons.empty() ? PathVariantDecision::AdoptPathVariant
                                                       : PathVariantDecision::KeepPositionOnly;
    return report;
}

std::string path_variant_gate_report_json(const PathVariantGateReport& report) {
    std::string out = "{";
    out += "\"version\":" + json_string(report.version);
    out += ",\"variant\":" + json_string(report.variant_name);
    out += ",\"decision\":" + json_string(decision_name(report.decision));
    out += ",\"checks\":[";
    // 判定条件は入力の順（固定）に書く
    for (std::size_t i = 0; i < report.checks.size(); ++i) {
        const PathVariantCheck& check = report.checks[i];
        if (i > 0) out += ",";
        out += "{\"name\":" + json_string(check.name);
        out += ",\"pass\":" + std::string(check.pass ? "true" : "false");
        out += ",\"reason\":" + json_string(check.reason) + "}";
    }
    out += "],\"rejection_reasons\":[";
    for (std::size_t i = 0; i < report.rejection_reasons.size(); ++i) {
        if (i > 0) out += ",";
        out += json_string(report.rejection_reasons[i]);
    }
    out += "]}";
    return out;
}

}  // namespace kadoka::othello::simple_learning
