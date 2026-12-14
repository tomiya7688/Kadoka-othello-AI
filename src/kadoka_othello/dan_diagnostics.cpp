#include "kadoka_othello/dan_diagnostics.hpp"

#include <cmath>
#include <cstddef>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/score_value.hpp"

namespace kadoka::othello::dan {

namespace {

// 盤面の一辺。標準の 8x8 だけを扱う
constexpr std::size_t kBoardSide = 8;

/*
{
  "責務": { "format_number": "数値を小数点以下 6 桁の固定書式の文字列にする" },
  "引数": { "value": "数値" },
  "戻り値": { "string": "固定書式の文字列" },
  "副作用": "なし"
}
*/
std::string format_number(double value) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(6) << value;
    return out.str();
}

/*
{
  "責務": { "same_position": "2 つの手の位置が同じかを比べる" },
  "引数": { "lhs": "左の位置", "rhs": "右の位置" },
  "戻り値": { "bool": "行と列が両方同じなら true" },
  "副作用": "なし"
}
*/
bool same_position(Position lhs, Position rhs) {
    return lhs.row == rhs.row && lhs.col == rhs.col;
}

/*
{
  "責務": { "starts_with": "文字列が接頭辞で始まるかを調べる" },
  "引数": { "text": "調べる文字列", "prefix": "接頭辞" },
  "戻り値": { "bool": "始まっていれば true" },
  "副作用": "なし"
}
*/
bool starts_with(const std::string& text, const std::string& prefix) {
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

/*
{
  "責務": { "find_eval_by_move": "評価結果の一覧から、指定の手の評価を探す" },
  "処理": ["先頭から見て、手の位置が一致する最初の要素を返す"],
  "引数": { "items": "評価結果の一覧", "move_of": "要素から手の位置を取り出す関数", "move": "探す手" },
  "戻り値": { "T*": "見つかった要素。無い時は nullptr" },
  "副作用": "なし"
}
*/
template <typename T, typename MoveOf>
const T* find_eval_by_move(const std::vector<T>& items, MoveOf move_of, Position move) {
    for (const auto& item : items) {
        if (same_position(move_of(item), move)) {
            return &item;
        }
    }
    return nullptr;
}

/*
{
  "責務": { "composition_score": "候補の評価値を blend の重みで足し、暫定の尺度の ScoreValue にする" },
  "引数": { "total": "合成した値" },
  "戻り値": { "ScoreValue": "Heuristic・SideToMove・Estimated・暫定の scale_id を持つ値" },
  "副作用": "なし",
  "エラー": { "std::domain_error": "値が有限でない時" }
}
*/
ScoreValue composition_score(double total) {
    if (!std::isfinite(total)) {
        throw std::domain_error("dan composition score must be finite");
    }
    ScoreValue score{};
    score.value = total;
    score.semantic = ScoreSemantic::Heuristic;
    score.perspective = ScorePerspective::SideToMove;
    score.certainty = ScoreCertainty::Estimated;
    score.scale_id = kDanCompositionScaleId;
    return score;
}

/*
{
  "責務": { "reject_reason_of": "対象外になった候補の理由を、gap と件数制限の閾値から決める" },
  "処理": [
    "max_absolute_gap を超えていれば absolute_gap",
    "max_relative_gap を超えていれば relative_gap",
    "どちらでもなければ件数制限（candidate_limit）とする"
  ],
  "引数": { "entry": "randomizer の候補ごとの診断", "profile": "選択 profile" },
  "戻り値": { "string": "対象外の理由。対象外でない時は空" },
  "副作用": "なし"
}
*/
std::string reject_reason_of(const randomizer::CandidateSelectionEntry& entry,
                             const randomizer::RandomizerProfile& profile) {
    if (entry.eligible) {
        return "";
    }
    if (profile.max_absolute_gap && entry.gap > *profile.max_absolute_gap) {
        return "absolute_gap";
    }
    if (profile.max_relative_gap && entry.relative_gap > *profile.max_relative_gap) {
        return "relative_gap";
    }
    return "candidate_limit";
}

}  // namespace

DanTrace inspect_dan(const Board& board,
                     Player side,
                     const phase::PhaseDecision& decision,
                     const DanTraceConfig& config,
                     const std::optional<SeedContext>& seed) {
    if (board.size() != kBoardSide) {
        throw std::invalid_argument("dan inspect supports only the 8x8 board");
    }

    DanTrace trace;
    trace.phase = decision;
    trace.selection_profile_id = config.selection.profile_id;
    trace.selection_profile_fingerprint = randomizer::profile_fingerprint(config.selection);

    const std::vector<Position> legal = rules::legal_moves(board, side);
    if (legal.empty()) {
        return trace;
    }

    // 中盤は raw feature を取るため、重みが 0 でも全合法手を評価する
    const std::vector<midgame::CandidateEvaluation> mid_evals = midgame::evaluate_midgame(board, side, config.midgame);

    // 偶数理論と終盤は重みが有効な時だけ呼ぶ。無効な成分は合成にも診断にも入れない
    const bool parity_active =
        decision.blend.parity_weight > 0.0 && parity::parity_evaluation_enabled(decision.blend.parity_weight, config.parity);
    const bool late_active =
        decision.blend.late_weight > 0.0 && late::late_evaluation_enabled(decision.blend.late_weight, config.late);
    std::vector<parity::CandidateParity> parity_evals;
    if (parity_active) {
        parity_evals = parity::evaluate_parity(board, side, config.parity);
    }
    std::vector<late::CandidateLate> late_evals;
    if (late_active) {
        late_evals = late::evaluate_late(board, side, decision.blend.late_weight, config.late, config.parity);
    }

    std::vector<randomizer::RandomizerCandidate> choices;
    choices.reserve(legal.size());
    for (const Position& move : legal) {
        const auto* mid = find_eval_by_move(
            mid_evals, [](const midgame::CandidateEvaluation& e) { return e.features.move; }, move);
        if (mid == nullptr) {
            throw std::invalid_argument("midgame evaluation is missing a legal move");
        }

        DanCandidateTrace candidate;
        candidate.move = move;
        candidate.blend = decision.blend;

        // 中盤の診断。raw feature と寄与（重み付き）を分けて取り出す
        for (const auto& [name, value] : midgame::midgame_diagnostic_fields(*mid)) {
            candidate.component_diagnostics.push_back(AIDiagnostic{name, format_number(value)});
            if (starts_with(name, "midgame.raw.")) {
                candidate.raw_features.emplace_back(name.substr(std::string("midgame.raw.").size()), value);
            } else if (starts_with(name, "midgame.contribution.")) {
                candidate.weighted_contributions.emplace_back(
                    name.substr(std::string("midgame.contribution.").size()), value * decision.blend.midgame_weight);
            }
        }

        double total = decision.blend.midgame_weight * mid->mid_score;

        if (parity_active) {
            const auto* par = find_eval_by_move(
                parity_evals, [](const parity::CandidateParity& e) { return e.move; }, move);
            if (par == nullptr) {
                throw std::invalid_argument("parity evaluation is missing a legal move");
            }
            for (auto& diagnostic : parity_diagnostics(*par)) {
                candidate.component_diagnostics.push_back(std::move(diagnostic));
            }
            total += decision.blend.parity_weight * par->parity_score;
        }

        if (late_active) {
            const auto* lt = find_eval_by_move(
                late_evals, [](const late::CandidateLate& e) { return e.move; }, move);
            if (lt == nullptr) {
                throw std::invalid_argument("late evaluation is missing a legal move");
            }
            for (auto& diagnostic : late_diagnostics(*lt)) {
                candidate.component_diagnostics.push_back(std::move(diagnostic));
            }
            total += decision.blend.late_weight * lt->late_score;
        }

        candidate.total_score = total;
        choices.push_back(randomizer::RandomizerCandidate{move, composition_score(total)});
        trace.candidates.push_back(std::move(candidate));
    }

    // 選択は randomizer に任せ、確率と対象判定を候補へ写す
    const randomizer::RandomizerResult result = randomizer::select_candidate(choices, config.selection, seed);
    trace.selected = result.selected;
    trace.rng_draws = result.rng_draws;
    trace.selection_profile_fingerprint = result.profile_fingerprint;
    trace.selection_profile_id = result.profile_id;

    for (std::size_t i = 0; i < trace.candidates.size(); ++i) {
        DanCandidateTrace& candidate = trace.candidates[i];
        const auto* entry = find_eval_by_move(
            result.entries,
            [](const randomizer::CandidateSelectionEntry& e) { return e.move; },
            candidate.move);
        if (entry == nullptr) {
            throw std::runtime_error("randomizer entries are missing a candidate");
        }
        candidate.eligible = entry->eligible;
        candidate.probability = entry->probability;
        candidate.reject_reason = reject_reason_of(*entry, config.selection);
        candidate.selected = same_position(candidate.move, result.selected);
        if (candidate.selected) {
            trace.selected_index = i;
        }
    }
    return trace;
}

std::vector<AIDiagnostic> dan_trace_diagnostics(const DanTrace& trace) {
    std::vector<AIDiagnostic> out;
    out.push_back({"dan.trace.schema_id", trace.schema_id});
    out.push_back({"dan.trace.schema_version", std::to_string(trace.schema_version)});
    out.push_back({"dan.section.phase", kDanSectionPhase});
    out.push_back({"dan.section.midgame", kDanSectionMidgame});
    out.push_back({"dan.section.parity", kDanSectionParity});
    out.push_back({"dan.section.late", kDanSectionLate});
    out.push_back({"dan.section.selection", kDanSectionSelection});

    for (auto& diagnostic : phase_diagnostics(trace.phase)) {
        out.push_back(std::move(diagnostic));
    }

    out.push_back({"dan.selection.profile_id", trace.selection_profile_id});
    out.push_back({"dan.selection.profile_fingerprint", trace.selection_profile_fingerprint});
    out.push_back({"dan.selection.rng_draws", std::to_string(trace.rng_draws)});
    out.push_back({"dan.selection.selected", trace.selected ? move_notation(*trace.selected) : "none"});
    out.push_back({"dan.selection.selected_index", std::to_string(trace.selected_index)});

    for (const DanCandidateTrace& candidate : trace.candidates) {
        const std::string prefix = "dan.candidate." + move_notation(candidate.move) + ".";
        out.push_back({prefix + "total", format_number(candidate.total_score)});
        out.push_back({prefix + "eligible", candidate.eligible ? "1" : "0"});
        out.push_back({prefix + "probability", format_number(candidate.probability)});
        out.push_back({prefix + "selected", candidate.selected ? "1" : "0"});
        out.push_back({prefix + "reject_reason", candidate.reject_reason});
        for (const AIDiagnostic& diagnostic : candidate.component_diagnostics) {
            out.push_back({prefix + diagnostic.key, diagnostic.value});
        }
    }
    return out;
}

std::string move_notation(Position move) {
    if (move.row >= kBoardSide || move.col >= kBoardSide) {
        throw std::invalid_argument("move is outside the 8x8 board");
    }
    std::string text;
    text.push_back(static_cast<char>('a' + static_cast<int>(move.col)));
    text.push_back(static_cast<char>('1' + static_cast<int>(move.row)));
    return text;
}

Position parse_move_notation(const std::string& text) {
    if (text.size() != 2 || text[0] < 'a' || text[0] >= static_cast<char>('a' + kBoardSide) || text[1] < '1' ||
        text[1] >= static_cast<char>('1' + kBoardSide)) {
        throw std::invalid_argument("move notation must be a letter a-h followed by a digit 1-8: " + text);
    }
    return Position{static_cast<std::size_t>(text[1] - '1'), static_cast<std::size_t>(text[0] - 'a')};
}

}  // namespace kadoka::othello::dan
