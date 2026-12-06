#include "kadoka_othello/candidate_coverage.hpp"

#include "kadoka_othello/seed_context.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::othello {
namespace {

// 見つからなかった時の index。合法手の数より大きい値として使う
constexpr std::size_t kNotFound = static_cast<std::size_t>(-1);

// 乱数 stream の component 名。候補 coverage の負例だけが使う
constexpr std::string_view kCoverageComponentId = "candidate_coverage";

/*
{
  "責務": { "position_less": "手の位置を行優先の昇順で比べる（候補の並び順 move_position_ascending:v1）" },
  "引数": { "lhs": "左の手", "rhs": "右の手" },
  "戻り値": { "bool": "lhs が rhs より前なら true" }
}
*/
bool position_less(Position lhs, Position rhs) {
    if (lhs.row != rhs.row)
        return lhs.row < rhs.row;
    return lhs.col < rhs.col;
}

/*
{
  "責務": { "find_legal_index": "合法手（昇順）の中から手の index を探す" },
  "引数": { "legal": "昇順に並んだ合法手", "move": "探す手" },
  "戻り値": { "size_t": "見つかった index。無ければ kNotFound" }
}
*/
std::size_t find_legal_index(const std::vector<Position>& legal, Position move) {
    auto it = std::lower_bound(legal.begin(), legal.end(), move, position_less);
    if (it == legal.end() || !(*it == move))
        return kNotFound;
    return static_cast<std::size_t>(it - legal.begin());
}

/*
{
  "責務": { "index_scores": "点数の一覧を合法手の index に写す。合法手でない手の点数は無視して数える" },
  "引数": {
    "legal": "昇順に並んだ合法手",
    "scores": "写す点数の一覧（有限であることは呼び出し前に確認済み）",
    "ignored": "無視した件数を加算する先"
  },
  "戻り値": { "vector<optional<double>>": "合法手と同じ長さの点数。点数が無い手は空" },
  "エラー": "同じ手の点数が2回現れたら std::invalid_argument"
}
*/
std::vector<std::optional<double>> index_scores(const std::vector<Position>& legal,
                                                const std::vector<MoveScore>& scores, std::size_t& ignored) {
    std::vector<std::optional<double>> table(legal.size());
    for (const MoveScore& entry : scores) {
        const std::size_t idx = find_legal_index(legal, entry.move);
        if (idx == kNotFound) {
            ++ignored;
            continue;
        }
        if (table[idx].has_value()) {
            throw std::invalid_argument("同じ手の点数が重複しています");
        }
        table[idx] = entry.score;
    }
    return table;
}

/*
{
  "責務": { "validate_input": "候補 coverage の入力が規則を満たすか確認する" },
  "引数": { "input": "確認する入力" },
  "戻り値": { "void": "なし" },
  "エラー": [
    "legal_moves に重複がある、max_candidates が 0、negative_ratio_percent が 100 を超える場合は std::invalid_argument",
    "点数が有限でない、または方策が負の場合は std::invalid_argument"
  ]
}
*/
void validate_input(const CandidateCoverageInput& input) {
    if (input.budget.max_candidates == 0) {
        throw std::invalid_argument("max_candidates は 1 以上である必要があります");
    }
    if (input.budget.negative_ratio_percent > 100) {
        throw std::invalid_argument("negative_ratio_percent は 100 以下である必要があります");
    }
    if (input.budget.hard_negative_ratio_percent > 100) {
        throw std::invalid_argument("hard_negative_ratio_percent は 100 以下である必要があります");
    }
    for (const MoveScore& entry : input.ordering) {
        if (!std::isfinite(entry.score)) {
            throw std::invalid_argument("並び順の点数は有限である必要があります");
        }
    }
    for (const MoveScore& entry : input.policy) {
        if (!std::isfinite(entry.score) || entry.score < 0.0) {
            throw std::invalid_argument("方策の点数は 0 以上の有限値である必要があります");
        }
    }
}

/*
{
  "責務": { "sorted_unique_legal_moves": "合法手を位置の昇順に並べ、重複があれば拒否する" },
  "引数": { "moves": "入力された合法手" },
  "戻り値": { "vector<Position>": "昇順に並んだ合法手" },
  "エラー": "重複があれば std::invalid_argument"
}
*/
std::vector<Position> sorted_unique_legal_moves(std::vector<Position> moves) {
    std::sort(moves.begin(), moves.end(), position_less);
    if (std::adjacent_find(moves.begin(), moves.end()) != moves.end()) {
        throw std::invalid_argument("合法手に重複があります");
    }
    return moves;
}

/*
{
  "責務": { "coverage_mode_name": "決定の種類を JSON 用の固定文字列へ変換する" },
  "引数": { "mode": "変換する決定" },
  "戻り値": { "string_view": "none・full・partial のいずれか" }
}
*/
std::string_view coverage_mode_name(CoverageMode mode) noexcept {
    switch (mode) {
    case CoverageMode::None:
        return "none";
    case CoverageMode::Full:
        return "full";
    case CoverageMode::Partial:
        return "partial";
    }
    return "none";
}

/*
{
  "責務": { "write_json_string": "文字列を JSON の文字列リテラルとして書く" },
  "引数": { "out": "書き出し先", "value": "書く文字列" },
  "戻り値": { "void": "なし" },
  "副作用": "out へ書き込む"
}
*/
void write_json_string(std::ostringstream& out, std::string_view value) {
    out << '"';
    for (char ch : value) {
        switch (ch) {
        case '"':
            out << "\\\"";
            break;
        case '\\':
            out << "\\\\";
            break;
        case '\n':
            out << "\\n";
            break;
        case '\r':
            out << "\\r";
            break;
        case '\t':
            out << "\\t";
            break;
        default:
            out << ch;
            break;
        }
    }
    out << '"';
}

} // namespace

std::string_view candidate_reason_name(CandidateReason reason) noexcept {
    switch (reason) {
    case CandidateReason::Full:
        return "full";
    case CandidateReason::TopK:
        return "top_k";
    case CandidateReason::Played:
        return "played";
    case CandidateReason::PolicyTop:
        return "policy_top";
    case CandidateReason::Negative:
        return "negative";
    case CandidateReason::HardNegative:
        return "hard_negative";
    }
    return "full";
}

CandidateCoverage select_candidate_coverage(const CandidateCoverageInput& input) {
    validate_input(input);

    // 合法手は位置の昇順に並べ、以後の index はこの並びで扱う
    const std::vector<Position> legal = sorted_unique_legal_moves(input.legal_moves);
    const std::size_t branching = legal.size();
    const CandidateCoverageBudget& budget = input.budget;

    std::size_t ignored = 0;
    const std::vector<std::optional<double>> ordering = index_scores(legal, input.ordering, ignored);
    const std::vector<std::optional<double>> policy = index_scores(legal, input.policy, ignored);

    // 危険そうな手の印。合法手でない手は無視し、同じ手の重複は拒否する
    std::vector<bool> dangerous(branching, false);
    for (const Position move : input.dangerous_moves) {
        const std::size_t idx = find_legal_index(legal, move);
        if (idx == kNotFound)
            continue;
        if (dangerous[idx]) {
            throw std::invalid_argument("危険そうな手が重複しています");
        }
        dangerous[idx] = true;
    }

    // 負例の目標数。指定された固定数があればそれを使い、無ければ合法手数に対する割合を切り上げる（#205）
    const std::size_t negative_target = budget.negative_count.has_value()
                                            ? *budget.negative_count
                                            : (branching * budget.negative_ratio_percent + 99) / 100;
    // hard negative の目標数。負例の枠の内側に充てる
    const std::size_t hard_negative_target = (branching * budget.hard_negative_ratio_percent + 99) / 100;

    std::vector<bool> chosen(branching, false);
    std::vector<std::vector<CandidateReason>> reasons(branching);
    const auto choose = [&](std::size_t idx, CandidateReason reason) {
        chosen[idx] = true;
        reasons[idx].push_back(reason);
    };

    CandidateCoverageDecision decision;
    decision.branching = branching;
    decision.max_candidates = budget.max_candidates;
    decision.top_k = budget.top_k;
    decision.policy_top_k = budget.policy_top_k;
    decision.negative_ratio_percent = budget.negative_ratio_percent;
    decision.hard_negative_ratio_percent = budget.hard_negative_ratio_percent;
    decision.dangerous_count = static_cast<std::size_t>(std::count(dangerous.begin(), dangerous.end(), true));
    decision.ignored_score_count = ignored;
    decision.candidate_order = std::string(candidate_order_name(CandidateOrderPolicy::MovePositionAscendingV1));
    decision.negative_count_fixed = budget.negative_count.has_value();

    SeedContext seed;
    seed.root_seed = input.root_seed;
    seed.game_id = input.game_id;
    seed.ply = input.ply;
    seed.component_id = std::string(kCoverageComponentId);
    seed.purpose = std::string(kSeedPurposeSampling);
    decision.seed_context = serialize_seed_context(seed);

    const std::size_t played_idx =
        input.played_move.has_value() ? find_legal_index(legal, *input.played_move) : kNotFound;
    decision.played_included = played_idx != kNotFound;

    if (branching == 0) {
        decision.mode = CoverageMode::None;
        decision.decision_reason = "no_legal_move";
    } else if (branching <= budget.max_candidates) {
        // 合法手が上限以下なら全部を評価する。棋譜の着手には理由を追加する
        decision.mode = CoverageMode::Full;
        decision.decision_reason = "within_budget";
        for (std::size_t i = 0; i < branching; ++i) {
            choose(i, CandidateReason::Full);
        }
        if (decision.played_included) {
            reasons[played_idx].push_back(CandidateReason::Played);
        }
    } else {
        decision.mode = CoverageMode::Partial;
        decision.decision_reason = "budget_limited";
        decision.negative_target = negative_target;

        // 1. 棋譜の着手は必ず入れる（合法な時だけ）
        if (decision.played_included) {
            choose(played_idx, CandidateReason::Played);
        }
        std::size_t chosen_count = static_cast<std::size_t>(std::count(chosen.begin(), chosen.end(), true));

        // 2. 負例の枠を、上位の選択より先に確保する。上位だけで枠が埋まらないようにするため
        const std::size_t reserve =
            std::min({negative_target, budget.max_candidates - chosen_count, branching - chosen_count});
        decision.negative_quota = reserve;
        // 上位の選択に使える残りの上限
        std::size_t cap = budget.max_candidates - chosen_count - reserve;

        // 3. 方策の上位（方策の点数がある手だけ。点数の高い順、同点は位置の昇順）
        std::vector<std::size_t> policy_pool;
        for (std::size_t i = 0; i < branching; ++i) {
            if (!chosen[i] && policy[i].has_value())
                policy_pool.push_back(i);
        }
        std::stable_sort(policy_pool.begin(), policy_pool.end(),
                         [&](std::size_t a, std::size_t b) { return *policy[a] > *policy[b]; });
        const std::size_t policy_take = std::min({budget.policy_top_k, cap, policy_pool.size()});
        for (std::size_t n = 0; n < policy_take; ++n) {
            choose(policy_pool[n], CandidateReason::PolicyTop);
        }
        cap -= policy_take;

        // 4. 並び順の上位（点数の無い手は後ろ。点数の高い順、同点は位置の昇順）
        std::vector<std::size_t> top_pool;
        for (std::size_t i = 0; i < branching; ++i) {
            if (!chosen[i])
                top_pool.push_back(i);
        }
        std::stable_sort(top_pool.begin(), top_pool.end(), [&](std::size_t a, std::size_t b) {
            const bool has_a = ordering[a].has_value();
            const bool has_b = ordering[b].has_value();
            if (has_a != has_b)
                return has_a;
            if (has_a && *ordering[a] != *ordering[b]) {
                return *ordering[a] > *ordering[b];
            }
            return false;
        });
        const std::size_t top_take = std::min({budget.top_k, cap, top_pool.size()});
        for (std::size_t n = 0; n < top_take; ++n) {
            choose(top_pool[n], CandidateReason::TopK);
        }

        std::mt19937_64 rng = make_seed_rng(seed);

        // 5. 負例の枠のうち hard negative 用の分を、上位以外の危険そうな手から seed 固定の乱数で選ぶ
        std::vector<std::size_t> hard_pool;
        for (std::size_t i = 0; i < branching; ++i) {
            if (!chosen[i] && dangerous[i])
                hard_pool.push_back(i);
        }
        const std::size_t hard_quota = std::min(hard_negative_target, reserve);
        decision.hard_negative_quota = hard_quota;
        const std::size_t hard_take = std::min(hard_quota, hard_pool.size());
        // 部分 Fisher-Yates。剰余で引くため、標準ライブラリの分布実装に依存しない
        for (std::size_t i = 0; i < hard_take; ++i) {
            const std::size_t remaining = hard_pool.size() - i;
            const std::size_t j = i + static_cast<std::size_t>(rng() % remaining);
            std::swap(hard_pool[i], hard_pool[j]);
            choose(hard_pool[i], CandidateReason::HardNegative);
        }

        // 6. 残りの負例の枠は、hard negative を除いた上位以外の手から seed 固定の乱数で選ぶ
        std::vector<std::size_t> negative_pool;
        for (std::size_t i = 0; i < branching; ++i) {
            if (!chosen[i])
                negative_pool.push_back(i);
        }
        const std::size_t negative_take = std::min(reserve - hard_take, negative_pool.size());
        for (std::size_t i = 0; i < negative_take; ++i) {
            const std::size_t remaining = negative_pool.size() - i;
            const std::size_t j = i + static_cast<std::size_t>(rng() % remaining);
            std::swap(negative_pool[i], negative_pool[j]);
            choose(negative_pool[i], CandidateReason::Negative);
        }

        // 選んだ負例の数と、目標に届かなかった数を記録する（#205）
        std::size_t negative_selected = 0;
        for (std::size_t i = 0; i < branching; ++i) {
            const bool is_negative = std::any_of(reasons[i].begin(), reasons[i].end(), [](CandidateReason reason) {
                return reason == CandidateReason::Negative || reason == CandidateReason::HardNegative;
            });
            if (chosen[i] && is_negative)
                ++negative_selected;
        }
        decision.negative_selected = negative_selected;
        decision.negative_shortfall = negative_target > negative_selected ? negative_target - negative_selected : 0;
    }

    CandidateCoverage result;
    result.decision = std::move(decision);
    for (std::size_t i = 0; i < branching; ++i) {
        if (!chosen[i])
            continue;
        CoverageCandidate candidate;
        candidate.move = legal[i];
        candidate.reasons = reasons[i];
        std::sort(candidate.reasons.begin(), candidate.reasons.end());
        candidate.reasons.erase(std::unique(candidate.reasons.begin(), candidate.reasons.end()),
                                candidate.reasons.end());
        result.candidates.push_back(std::move(candidate));
    }
    return result;
}

std::string candidate_coverage_to_json(const CandidateCoverage& coverage) {
    const CandidateCoverageDecision& d = coverage.decision;
    std::ostringstream out;
    out << "{\"format\":\"" << kCandidateCoverageFormat << "\"";
    out << ",\"mode\":\"" << coverage_mode_name(d.mode) << "\"";
    out << ",\"decision_reason\":";
    write_json_string(out, d.decision_reason);
    out << ",\"branching\":" << d.branching;
    out << ",\"budget\":{\"max_candidates\":" << d.max_candidates << ",\"top_k\":" << d.top_k
        << ",\"policy_top_k\":" << d.policy_top_k << ",\"negative_ratio_percent\":" << d.negative_ratio_percent
        << ",\"hard_negative_ratio_percent\":" << d.hard_negative_ratio_percent << "}";
    out << ",\"negative_quota\":" << d.negative_quota;
    out << ",\"hard_negative_quota\":" << d.hard_negative_quota;
    out << ",\"negative_target\":" << d.negative_target;
    out << ",\"negative_selected\":" << d.negative_selected;
    out << ",\"negative_shortfall\":" << d.negative_shortfall;
    out << ",\"negative_count_fixed\":" << (d.negative_count_fixed ? "true" : "false");
    out << ",\"dangerous_count\":" << d.dangerous_count;
    out << ",\"played_included\":" << (d.played_included ? "true" : "false");
    out << ",\"ignored_score_count\":" << d.ignored_score_count;
    out << ",\"seed_context\":";
    write_json_string(out, d.seed_context);
    out << ",\"candidate_order\":";
    write_json_string(out, d.candidate_order);
    out << ",\"candidates\":[";
    for (std::size_t i = 0; i < coverage.candidates.size(); ++i) {
        const CoverageCandidate& candidate = coverage.candidates[i];
        if (i > 0)
            out << ',';
        out << "{\"move\":{\"row\":" << candidate.move.row << ",\"col\":" << candidate.move.col << "},\"reasons\":[";
        for (std::size_t r = 0; r < candidate.reasons.size(); ++r) {
            if (r > 0)
                out << ',';
            out << '"' << candidate_reason_name(candidate.reasons[r]) << '"';
        }
        out << "]}";
    }
    out << "]}";
    return out.str();
}

} // namespace kadoka::othello
