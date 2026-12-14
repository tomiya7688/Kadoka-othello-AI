#include "kadoka_othello/defensive_selection.hpp"

#include <cmath>
#include <cstddef>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace kadoka::othello {
namespace {

// 盤上の位置を診断用の "r3c4" 形式の識別子にする
std::string move_identifier(Position move) {
    return "r" + std::to_string(move.row) + "c" + std::to_string(move.col);
}

// JSON の文字列値として書けるように、引用符と円記号を書き換える
std::string json_string(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
        }
        out += c;
    }
    out += '"';
    return out;
}

// 判定の理由を、閾値判定の結果から1つに決める
std::string reason_of(const RiskMoveVerdict& verdict) {
    if (verdict.hard_rejected) {
        return "hard_reject";
    }
    if (verdict.soft_penalized) {
        return "soft_penalty";
    }
    if (verdict.safe) {
        return "safe";
    }
    return "neutral";
}

}  // namespace

DefensiveSelectionResult select_defensive_move(const std::vector<DefensiveCandidate>& candidates,
                                               const RiskThresholdProfile& profile,
                                               const DefensiveSelectionOptions& options) {
    validate_risk_threshold_profile(profile);

    DefensiveSelectionResult result;
    result.diagnostics.profile_id = profile.profile_id;
    result.diagnostics.hard_reject_threshold = profile.hard_reject_threshold;
    result.diagnostics.soft_penalty_threshold = profile.soft_penalty_threshold;
    result.diagnostics.minimum_confidence = profile.minimum_confidence;
    result.diagnostics.safe_probability_threshold = profile.safe_probability_threshold;
    result.diagnostics.minimum_safe_moves = profile.minimum_safe_moves;
    result.diagnostics.candidate_count = candidates.size();

    // 合法手が無い時は、パスだけが取りうる行動である
    if (candidates.empty()) {
        result.decision = decision_pass();
        return result;
    }

    // 位置の重複と、通常評価値の非有限を拒否する
    std::vector<RiskCandidateMove> moves;
    moves.reserve(candidates.size());
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const DefensiveCandidate& candidate = candidates[i];
        if (candidate.normal_value.has_value() && !std::isfinite(*candidate.normal_value)) {
            throw std::invalid_argument("defensive candidate normal_value must be finite");
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (candidates[j].move == candidate.move) {
                throw std::invalid_argument("defensive candidates must not contain duplicate moves");
            }
        }
        RiskCandidateMove move;
        move.move_id = move_identifier(candidate.move);
        move.risk = candidate.risk;
        move.routing = candidate.routing;
        moves.push_back(std::move(move));
    }

    // 危険な手の判定と least_bad は decide_risk_filter に任せ、ここでは同点の扱いと集合の作成だけを行う
    const RiskMoveDecision risk = decide_risk_filter(moves, profile);
    std::size_t chosen = risk.chosen_index;

    // least_bad は全候補から選ぶ。通常の選択は hard reject された候補を同点の群に入れない
    const auto rank_key = [&](std::size_t i) {
        if (risk.least_bad_used) {
            return std::make_tuple(0, 0, 0.0, moves[i].risk.p_catastrophic);
        }
        const RiskMoveVerdict& verdict = risk.verdicts[i];
        return std::make_tuple(verdict.safe ? 0 : 1, verdict.soft_penalized ? 1 : 0,
                               -moves[i].risk.p_safe_within_regret, moves[i].risk.p_catastrophic);
    };

    // 任意の tie-break。risk の順序で同点の候補の中から、通常評価値が最大の手を選ぶ（同値なら添字の小さい方）
    if (options.use_normal_value_tie_break) {
        std::vector<std::size_t> group;
        bool all_have_value = true;
        const auto chosen_key = rank_key(chosen);
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            if (!risk.least_bad_used && risk.verdicts[i].hard_rejected) {
                continue;
            }
            if (rank_key(i) != chosen_key) {
                continue;
            }
            group.push_back(i);
            all_have_value = all_have_value && candidates[i].normal_value.has_value();
        }
        if (group.size() > 1 && all_have_value) {
            std::size_t best = group.front();
            for (const std::size_t i : group) {
                if (*candidates[i].normal_value > *candidates[best].normal_value) {
                    best = i;
                }
            }
            chosen = best;
            result.tie_break_by_normal_value_used = true;
        }
    }

    // 除外後の候補集合。least_bad の時は全候補を残し、集合が空にならないようにする
    std::vector<bool> kept(candidates.size(), true);
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        kept[i] = risk.least_bad_used || !risk.verdicts[i].hard_rejected;
        if (kept[i]) {
            result.remaining_indices.push_back(i);
        }
    }
    if (result.remaining_indices.empty()) {
        // decide_risk_filter の規則上ここへは来ないが、空の集合を返さないための防御
        throw std::logic_error("defensive candidate set must not become empty");
    }

    result.candidates.reserve(candidates.size());
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const RiskMoveVerdict& verdict = risk.verdicts[i];
        DefensiveCandidateDiagnostic diagnostic;
        diagnostic.move = candidates[i].move;
        diagnostic.reason = reason_of(verdict);
        diagnostic.removed = !kept[i];
        diagnostic.trusted = verdict.trusted;
        diagnostic.hard_rejected = verdict.hard_rejected;
        diagnostic.soft_penalized = verdict.soft_penalized;
        diagnostic.safe = verdict.safe;
        result.candidates.push_back(std::move(diagnostic));
    }

    DefensiveThresholdDiagnostics& diagnostics = result.diagnostics;
    diagnostics.trusted_count = 0;
    diagnostics.soft_penalized_count = 0;
    for (const RiskMoveVerdict& verdict : risk.verdicts) {
        diagnostics.trusted_count += verdict.trusted ? 1 : 0;
        diagnostics.soft_penalized_count += verdict.soft_penalized ? 1 : 0;
    }
    diagnostics.hard_rejected_count = risk.hard_rejected_count;
    diagnostics.safe_count = risk.safe_count;
    diagnostics.remaining_count = result.remaining_indices.size();
    diagnostics.all_risky = risk.hard_rejected_count == candidates.size();
    diagnostics.least_bad_used = risk.least_bad_used;

    result.chosen_index = chosen;
    result.decision = decision_from_move(candidates[chosen].move);
    return result;
}

std::string defensive_selection_to_json(const DefensiveSelectionResult& result) {
    std::ostringstream out;
    out.precision(17);
    out << "{\"format\":" << json_string(kDefensiveSelectionFormat);
    out << ",\"decision\":" << json_string(std::string(to_string(result.decision.kind)));
    if (result.chosen_index.has_value() && result.decision.move.has_value()) {
        out << ",\"chosen\":{\"row\":" << result.decision.move->row << ",\"col\":" << result.decision.move->col << "}";
    } else {
        out << ",\"chosen\":null";
    }
    out << ",\"least_bad_used\":" << (result.diagnostics.least_bad_used ? "true" : "false");
    out << ",\"tie_break_by_normal_value_used\":" << (result.tie_break_by_normal_value_used ? "true" : "false");

    const DefensiveThresholdDiagnostics& d = result.diagnostics;
    out << ",\"diagnostics\":{\"profile_id\":" << json_string(d.profile_id)
        << ",\"hard_reject_threshold\":" << d.hard_reject_threshold
        << ",\"soft_penalty_threshold\":" << d.soft_penalty_threshold
        << ",\"minimum_confidence\":" << d.minimum_confidence
        << ",\"safe_probability_threshold\":" << d.safe_probability_threshold
        << ",\"minimum_safe_moves\":" << d.minimum_safe_moves
        << ",\"candidate_count\":" << d.candidate_count
        << ",\"trusted_count\":" << d.trusted_count
        << ",\"hard_rejected_count\":" << d.hard_rejected_count
        << ",\"soft_penalized_count\":" << d.soft_penalized_count
        << ",\"safe_count\":" << d.safe_count
        << ",\"remaining_count\":" << d.remaining_count
        << ",\"all_risky\":" << (d.all_risky ? "true" : "false") << "}";

    out << ",\"candidates\":[";
    for (std::size_t i = 0; i < result.candidates.size(); ++i) {
        const DefensiveCandidateDiagnostic& c = result.candidates[i];
        if (i > 0) {
            out << ',';
        }
        out << "{\"row\":" << c.move.row << ",\"col\":" << c.move.col << ",\"reason\":" << json_string(c.reason)
            << ",\"removed\":" << (c.removed ? "true" : "false")
            << ",\"trusted\":" << (c.trusted ? "true" : "false")
            << ",\"hard_rejected\":" << (c.hard_rejected ? "true" : "false")
            << ",\"soft_penalized\":" << (c.soft_penalized ? "true" : "false")
            << ",\"safe\":" << (c.safe ? "true" : "false") << '}';
    }
    out << "]}";
    return out.str();
}

}  // namespace kadoka::othello
