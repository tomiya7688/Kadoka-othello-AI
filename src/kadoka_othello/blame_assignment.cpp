#include "kadoka_othello/blame_assignment.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::othello {

namespace {

/*
{
  "責務": { "require_finite": "値が有限であることを確かめ、そうでなければ invalid_argument を投げる" },
  "引数": { "value": "確かめる値", "what": "エラー文に入れる項目名" },
  "エラー": { "invalid_argument": "値が NaN または無限大の時" }
}
*/
void require_finite(double value, std::string_view what) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(what) + " は有限値であること");
    }
}

/*
{
  "責務": { "quality_confidence": "教師の品質から信頼度の基準値を決める（防御型ラベルと同じ値）" },
  "引数": { "quality": "教師の品質" },
  "戻り値": { "double": "T0 は 1.0、T1 は 0.9、T2 は 0.75、T3 は 0.5" },
  "エラー": { "invalid_argument": "T4（候補が無く、責任を割り当てられない）の時" }
}
*/
double quality_confidence(TeacherQuality quality) {
    switch (quality) {
        case TeacherQuality::T0Exact:
            return kDefensiveConfidenceT0;
        case TeacherQuality::T1StrongDeterministic:
            return kDefensiveConfidenceT1;
        case TeacherQuality::T2StrongEnsemble:
            return kDefensiveConfidenceT2;
        case TeacherQuality::T3SingleEngine:
            return kDefensiveConfidenceT3;
        case TeacherQuality::T4OutcomeOnly:
            break;
    }
    throw std::invalid_argument("T4 は責任ラベルを作れない");
}

/*
{
  "責務": { "regret_of_ply": "手の regret（最善の代替手との差。無ければ前後の評価の悪化分）を求める。負は 0 とする" },
  "処理": [
    "代替手の評価があれば、代替手の評価 - 着手後の評価 を使う（反実仮想）",
    "無ければ、前の手の後の評価（ルートなら root_eval）- 着手後の評価 を使う（差分の近似）",
    "結果が負なら 0 とする"
  ],
  "引数": { "trajectory": "検査済みの軌跡", "index": "軌跡の中の手の位置（0 始まり）" },
  "戻り値": { "double": "regret（0 以上）" }
}
*/
double regret_of_ply(const BlameTrajectory& trajectory, std::size_t index) {
    const BlameTrajectoryPly& current = trajectory.plies[index];
    double regret = 0.0;
    if (current.best_alternative_eval.has_value()) {
        regret = *current.best_alternative_eval - current.eval_after;
    } else {
        const double before = index == 0 ? trajectory.root_eval : trajectory.plies[index - 1].eval_after;
        regret = before - current.eval_after;
    }
    return std::max(0.0, regret);
}

/*
{
  "責務": { "basis_for_ply": "手の責任の根拠を決める。代替手が無ければ差分の近似、あれば完全読みか探索の反実仮想" },
  "引数": { "trajectory": "検査済みの軌跡", "index": "軌跡の中の手の位置（0 始まり）" },
  "戻り値": { "BlameBasis": "根拠" }
}
*/
BlameBasis basis_for_ply(const BlameTrajectory& trajectory, std::size_t index) {
    if (!trajectory.plies[index].best_alternative_eval.has_value()) {
        return BlameBasis::DeltaProxy;
    }
    return trajectory.exact ? BlameBasis::Exact : BlameBasis::Counterfactual;
}

}  // namespace

void validate_blame_trajectory(const BlameTrajectory& trajectory) {
    if (trajectory.board_size != 6 && trajectory.board_size != 8 && trajectory.board_size != 10) {
        throw std::invalid_argument("盤面サイズは 6・8・10 のいずれかであること");
    }
    if (trajectory.quality == TeacherQuality::T4OutcomeOnly) {
        throw std::invalid_argument("T4 の軌跡からは責任ラベルを作らない");
    }
    if (trajectory.exact && trajectory.quality != TeacherQuality::T0Exact) {
        throw std::invalid_argument("exact は T0 の時だけ真であること");
    }
    require_finite(trajectory.root_eval, "root_eval");
    for (std::size_t i = 0; i < trajectory.plies.size(); ++i) {
        const BlameTrajectoryPly& ply = trajectory.plies[i];
        if (ply.ply != i) {
            throw std::invalid_argument("手数は 0 から連続していること");
        }
        if (ply.move.row >= trajectory.board_size || ply.move.col >= trajectory.board_size) {
            throw std::invalid_argument("座標は盤内であること");
        }
        require_finite(ply.eval_after, "eval_after");
        if (ply.best_alternative_eval.has_value()) {
            require_finite(*ply.best_alternative_eval, "best_alternative_eval");
        }
    }
}

std::optional<std::size_t> find_collapse_ply(const BlameTrajectory& trajectory) {
    validate_blame_trajectory(trajectory);
    const double collapse = defensive_label_thresholds(trajectory.board_size).collapse;
    for (std::size_t i = 0; i < trajectory.plies.size(); ++i) {
        if (trajectory.root_eval - trajectory.plies[i].eval_after >= collapse) {
            return i;
        }
    }
    return std::nullopt;
}

BlameBuild build_blame_labels(const BlameTrajectory& trajectory) {
    BlameBuild build;
    const std::optional<std::size_t> collapse = find_collapse_ply(trajectory);
    if (!collapse.has_value()) {
        return build;
    }
    build.collapse_ply = collapse;

    const double collapse_threshold = defensive_label_thresholds(trajectory.board_size).collapse;
    const double confidence_base = quality_confidence(trajectory.quality);

    // 崩壊の手（手数 c）まで。崩壊の手は punishment_depth 1、手数 j の手は c - j + 1
    for (std::size_t j = 0; j <= *collapse; ++j) {
        const std::size_t depth = *collapse - j + 1;
        if (depth > kBlameHorizonMax) {
            continue;
        }

        const double regret = regret_of_ply(trajectory, j);
        const double severity = std::min(1.0, regret / collapse_threshold);
        const BlameBasis basis = basis_for_ply(trajectory, j);
        const bool proxy = basis == BlameBasis::DeltaProxy;
        const double confidence = confidence_base * (proxy ? kBlameProxyConfidenceFactor : 1.0);

        const BlameTrajectoryPly& ply = trajectory.plies[j];
        for (std::size_t horizon = depth; horizon <= kBlameHorizonMax; ++horizon) {
            BlameLabelRow row;
            row.trajectory_id = trajectory.trajectory_id;
            row.ply = ply.ply;
            row.move = ply.move;
            row.blame_horizon = horizon;
            row.punishment_depth = depth;
            row.regret = regret;
            row.severity = severity;
            row.blame = severity / static_cast<double>(depth);
            row.basis = basis;
            row.label_source = defensive_label_source_for_quality(trajectory.quality);
            row.exact = trajectory.exact && basis == BlameBasis::Exact;
            row.confidence = std::clamp(confidence, 0.0, 1.0);
            build.rows.push_back(row);
        }
    }
    return build;
}

std::string_view blame_basis_name(BlameBasis basis) noexcept {
    switch (basis) {
        case BlameBasis::Exact:
            return "exact";
        case BlameBasis::Counterfactual:
            return "counterfactual";
        case BlameBasis::DeltaProxy:
            return "delta_proxy";
    }
    return "delta_proxy";
}

}  // namespace kadoka::othello
