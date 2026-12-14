#include "kadoka_othello/parity_evaluator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>

#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::parity {
namespace {

// 評価 scale の識別子（ScoreValue の scale_id に入れる）
constexpr const char* kScaleId = "parity.v1";

// 4 近傍の方向（隣接の領域を見るため。斜めは別領域なので含めない）
constexpr std::array<std::pair<int, int>, 4> kOrthogonalDirections{{
    {-1, 0},
    {1, 0},
    {0, -1},
    {0, 1},
}};

// 小領域とみなす大きさ（2 マス pair と 1 マスの領域）
constexpr std::size_t kSmallRegionMaxSize = 2;

/*
{
  "責務": { "is_identifier_char": "profile_id に使える文字（英数字と _ . -）かを判定する" },
  "引数": { "c": "判定する文字" },
  "戻り値": { "bool": "使えるなら true" },
  "副作用": "なし"
}
*/
bool is_identifier_char(char c) noexcept {
    const bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    return alnum || c == '_' || c == '.' || c == '-';
}

/*
{
  "責務": { "require_finite": "値が有限であることを確認する（違えば invalid_argument）" },
  "引数": { "value": "確認する値", "name": "診断に出す項目名" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "値が有限でない時" }
}
*/
void require_finite(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string("parity: ") + name + " must be finite");
    }
}

/*
{
  "責務": { "accessible_region_ids": "合法手の列を、それぞれの着手後の領域 id の昇順・重複なしの列にする" },
  "処理": [
    "各合法手のマスの領域 id を引く（合法手は空きマスなので必ず領域に属する）",
    "昇順に並べて重複を除く"
  ],
  "引数": {
    "map": "着手後の領域分解",
    "moves": "到達可能性を見る合法手の列"
  },
  "戻り値": { "vector<size_t>": "到達可能な領域 id の昇順の列" },
  "副作用": "なし"
}
*/
std::vector<std::size_t> accessible_region_ids(const region::EmptyRegionMap& map, const std::vector<Position>& moves) {
    std::vector<std::size_t> ids;
    ids.reserve(moves.size());
    for (const Position move : moves) {
        const int id = region::region_id_at(map, move);
        if (id >= 0) {
            ids.push_back(static_cast<std::size_t>(id));
        }
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

/*
{
  "責務": { "touched_region_ids": "着手後の盤面で、候補のマスと 4 近傍でつながる空きの領域 id を集める" },
  "処理": [
    "候補のマスの 4 近傍のうち、着手後に空きのマスを調べる",
    "そのマスの領域 id を昇順・重複なしで返す"
  ],
  "引数": {
    "after": "着手後の盤面",
    "map": "着手後の領域分解",
    "move": "候補のマス"
  },
  "戻り値": { "vector<size_t>": "候補で触れた領域 id の昇順の列" },
  "副作用": "なし"
}
*/
std::vector<std::size_t> touched_region_ids(const Board& after, const region::EmptyRegionMap& map, Position move) {
    std::vector<std::size_t> ids;
    for (const auto [dr, dc] : kOrthogonalDirections) {
        const long long row = static_cast<long long>(move.row) + dr;
        const long long col = static_cast<long long>(move.col) + dc;
        if (row < 0 || col < 0 || row >= 8 || col >= 8) {
            continue;
        }
        const Position neighbor{static_cast<std::size_t>(row), static_cast<std::size_t>(col)};
        const int id = region::region_id_at(map, neighbor);
        if (after.at(neighbor) == Cell::Empty && id >= 0) {
            ids.push_back(static_cast<std::size_t>(id));
        }
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

/*
{
  "責務": { "fixed6": "実数を小数点以下 6 桁の固定書式の文字列にする（診断用）" },
  "引数": { "value": "変換する値" },
  "戻り値": { "string": "%.6f の書式の文字列" },
  "副作用": "なし"
}
*/
std::string fixed6(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.6f", value);
    return buffer;
}

/*
{
  "責務": { "join_ids": "領域 id の列をカンマ区切りの文字列にする（空なら空文字）" },
  "引数": { "ids": "変換する id の列" },
  "戻り値": { "string": "例: 0,2,5" },
  "副作用": "なし"
}
*/
std::string join_ids(const std::vector<std::size_t>& ids) {
    std::string text;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (i > 0) {
            text += ',';
        }
        text += std::to_string(ids[i]);
    }
    return text;
}

/*
{
  "責務": { "evaluate_with_map": "着手前の領域分解を使って候補 1 手を評価する（evaluate_parity と evaluate_parity_candidate の共通部分）" },
  "処理": [
    "手の合法性を確かめ、entry 領域を着手前の分解から取る",
    "着手後の盤面と領域分解を作り、相手と手番側の合法手を派生する",
    "即時 pass なら classic 項を止め、pass_effect を立てる",
    "相手の合法手の到達可能性・返しやすさ・逆 parity のリスクを数える",
    "寄与を weight で作り、parity_score と ScoreValue を決める"
  ],
  "引数": {
    "board": "評価する局面の盤面",
    "side": "手番のプレイヤー",
    "move": "評価する候補手",
    "config": "評価の設定（呼び出し前に検査済み）",
    "before": "着手前の領域分解"
  },
  "戻り値": { "CandidateParity": "候補の評価結果" },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "move が合法手でない時",
    "std::logic_error": "合法手のマスが着手前の領域に属さない時（内部の不整合）",
    "std::domain_error": "parity_score が有限でない時"
  }
}
*/
CandidateParity evaluate_with_map(
    const Board& board,
    Player side,
    Position move,
    const ParityConfig& config,
    const region::EmptyRegionMap& before) {
    if (!rules::is_legal_move(board, move, side)) {
        throw std::invalid_argument("parity: move is not legal");
    }

    CandidateParity result;
    result.move = move;

    // 着手前の entry 領域
    const int entry_id = region::region_id_at(before, move);
    if (entry_id < 0) {
        throw std::logic_error("parity: legal move is not inside an empty region");
    }
    const region::EmptyRegion& entry = before.regions[static_cast<std::size_t>(entry_id)];
    result.entry_region_id = entry.id;
    result.entry_region_size = entry.size;
    result.entry_region_parity = entry.parity;
    result.entry_region_contains_corner = entry.contains_corner;

    // 着手後の盤面と領域分解（元の size - 1 では判断せず、分解し直す）
    Board after = board;
    if (!rules::apply_move(after, move, side)) {
        throw std::invalid_argument("parity: failed to apply move");
    }
    const region::EmptyRegionMap post = region::decompose_empty_regions(after);
    result.region_count_after = post.regions.size();
    result.odd_region_count_after = region::count_regions_by_parity(post, region::RegionParity::Odd);
    result.even_region_count_after = region::count_regions_by_parity(post, region::RegionParity::Even);
    result.region_sizes_after = region::sorted_region_sizes(post);
    result.odd_mask_after = post.odd_mask;
    result.even_mask_after = post.even_mask;

    std::size_t even_squares = 0;
    std::size_t empty_squares = 0;
    for (const region::EmptyRegion& region : post.regions) {
        empty_squares += region.size;
        if (region.parity == region::RegionParity::Even) {
            even_squares += region.size;
        }
    }
    result.even_control = empty_squares == 0 ? 0.0
                                              : static_cast<double>(even_squares) / static_cast<double>(empty_squares);

    // 相手と手番側の合法手（着手後の盤面で派生する。手番側は相手の応手を挟まない近似）
    const Player next = opponent(side);
    const std::vector<Position> opp_moves = rules::legal_moves(after, next);
    const std::vector<Position> own_moves = rules::legal_moves(after, side);

    // 即時 pass：相手に合法手が無いなら、手番側がもう一度打つ（交互着手の前提が崩れる）
    result.immediate_pass = opp_moves.empty();
    result.pass_effect = (result.immediate_pass && !own_moves.empty()) ? 1.0 : 0.0;

    result.opponent_accessible_region_ids = accessible_region_ids(post, opp_moves);
    result.current_accessible_region_ids = accessible_region_ids(post, own_moves);
    result.accessibility_asymmetry = static_cast<int>(result.current_accessible_region_ids.size()) -
                                     static_cast<int>(result.opponent_accessible_region_ids.size());

    // reply pairability：相手の手が、候補で触れた領域へ返せるか、小領域へ入れるか
    const std::vector<std::size_t> touched = touched_region_ids(after, post, move);
    for (const Position reply : opp_moves) {
        const int id = region::region_id_at(post, reply);
        if (id < 0) {
            throw std::logic_error("parity: opponent move is not inside an empty region");
        }
        const auto index = static_cast<std::size_t>(id);
        if (std::binary_search(touched.begin(), touched.end(), index)) {
            ++result.reply_pairability;
        }
        if (post.regions[index].size <= kSmallRegionMaxSize) {
            ++result.small_region_reply_count;
        }
    }
    result.two_square_region_count = static_cast<std::size_t>(std::count_if(
        post.regions.begin(), post.regions.end(),
        [](const region::EmptyRegion& region) { return region.size == 2; }));

    // 逆 parity リスク：着手後の奇数領域のうち、相手が入れないものの割合
    std::size_t odd_total = 0;
    std::size_t odd_unreachable = 0;
    for (const region::EmptyRegion& region : post.regions) {
        if (region.parity != region::RegionParity::Odd) {
            continue;
        }
        ++odd_total;
        if (!std::binary_search(result.opponent_accessible_region_ids.begin(),
                                result.opponent_accessible_region_ids.end(), region.id)) {
            ++odd_unreachable;
        }
    }
    result.reverse_parity_risk = odd_total == 0
                                     ? 0.0
                                     : static_cast<double>(odd_unreachable) / static_cast<double>(odd_total);
    result.parity_confidence = std::clamp(
        1.0 - config.weights.reverse_confidence_penalty * result.reverse_parity_risk, 0.0, 1.0);

    // 寄与。即時 pass の時は classic 項を 0 にし、pass_effect だけを別に加える
    const bool pass = result.immediate_pass;
    const ParityWeights& w = config.weights;
    ParityContributions& c = result.contributions;
    if (!pass && entry.parity == region::RegionParity::Odd) {
        c.enter_odd = w.enter_odd;
    }
    if (!pass && entry.parity == region::RegionParity::Even) {
        c.enter_even = -w.enter_even;
    }
    if (!pass) {
        c.odd_after = -w.odd_after * static_cast<double>(result.odd_region_count_after);
        c.even_control = w.even_control * result.even_control;
        c.same_region = w.same_region * static_cast<double>(result.reply_pairability);
    }
    c.pass_flip = w.pass_flip * result.pass_effect;

    result.classic_parity_score = c.enter_odd + c.enter_even + c.odd_after + c.even_control + c.same_region;
    result.parity_score = result.parity_confidence * result.classic_parity_score + c.pass_flip;
    if (!std::isfinite(result.parity_score)) {
        throw std::domain_error("parity: parity_score is not finite");
    }

    result.score.value = result.parity_score;
    result.score.semantic = ScoreSemantic::Heuristic;
    result.score.perspective = ScorePerspective::SideToMove;
    result.score.certainty = ScoreCertainty::Estimated;
    result.score.scale_id = kScaleId;
    return result;
}

}  // namespace

void validate_parity_config(const ParityConfig& config) {
    if (config.profile_id.empty()) {
        throw std::invalid_argument("parity: profile_id must not be empty");
    }
    for (const char c : config.profile_id) {
        if (!is_identifier_char(c)) {
            throw std::invalid_argument("parity: profile_id has an invalid character");
        }
    }
    if (config.profile_version < 1) {
        throw std::invalid_argument("parity: profile_version must be 1 or more");
    }
    require_finite(config.min_parity_weight, "min_parity_weight");
    if (config.min_parity_weight < 0.0 || config.min_parity_weight > 1.0) {
        throw std::invalid_argument("parity: min_parity_weight must be in [0, 1]");
    }
    const ParityWeights& w = config.weights;
    require_finite(w.enter_odd, "enter_odd");
    require_finite(w.enter_even, "enter_even");
    require_finite(w.odd_after, "odd_after");
    require_finite(w.even_control, "even_control");
    require_finite(w.same_region, "same_region");
    require_finite(w.pass_flip, "pass_flip");
    require_finite(w.reverse_confidence_penalty, "reverse_confidence_penalty");
    if (w.reverse_confidence_penalty < 0.0 || w.reverse_confidence_penalty > 1.0) {
        throw std::invalid_argument("parity: reverse_confidence_penalty must be in [0, 1]");
    }
}

bool parity_evaluation_enabled(double parity_weight, const ParityConfig& config) {
    validate_parity_config(config);
    require_finite(parity_weight, "parity_weight");
    if (parity_weight < 0.0 || parity_weight > 1.0) {
        throw std::invalid_argument("parity: parity_weight must be in [0, 1]");
    }
    return parity_weight > config.min_parity_weight;
}

CandidateParity evaluate_parity_candidate(
    const Board& board,
    Player side,
    Position move,
    const ParityConfig& config) {
    validate_parity_config(config);
    const region::EmptyRegionMap before = region::decompose_empty_regions(board);
    return evaluate_with_map(board, side, move, config, before);
}

std::vector<CandidateParity> evaluate_parity(
    const Board& board,
    Player side,
    const ParityConfig& config) {
    validate_parity_config(config);
    const region::EmptyRegionMap before = region::decompose_empty_regions(board);
    const std::vector<Position> legal = rules::legal_moves(board, side);

    std::vector<CandidateParity> results;
    results.reserve(legal.size());
    for (const Position move : legal) {
        results.push_back(evaluate_with_map(board, side, move, config, before));
    }
    return results;
}

std::optional<std::size_t> select_best_parity_candidate(const std::vector<CandidateParity>& candidates) {
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (!best || candidates[i].parity_score > candidates[*best].parity_score) {
            best = i;
        }
    }
    return best;
}

std::vector<AIDiagnostic> parity_diagnostics(const CandidateParity& evaluation) {
    std::vector<AIDiagnostic> out;
    const auto add = [&out](const char* key, std::string value) {
        out.push_back(AIDiagnostic{key, std::move(value)});
    };
    const auto mask_text = [](std::uint64_t mask) {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "0x%016llx", static_cast<unsigned long long>(mask));
        return std::string(buffer);
    };

    add("parity.entry.region_id", std::to_string(evaluation.entry_region_id));
    add("parity.entry.region_size", std::to_string(evaluation.entry_region_size));
    add("parity.entry.region_parity", region::to_string(evaluation.entry_region_parity));
    add("parity.entry.contains_corner", evaluation.entry_region_contains_corner ? "1" : "0");
    add("parity.region_count_after", std::to_string(evaluation.region_count_after));
    add("parity.odd_region_count_after", std::to_string(evaluation.odd_region_count_after));
    add("parity.even_region_count_after", std::to_string(evaluation.even_region_count_after));
    {
        std::string sizes;
        for (std::size_t i = 0; i < evaluation.region_sizes_after.size(); ++i) {
            if (i > 0) {
                sizes += ',';
            }
            sizes += std::to_string(evaluation.region_sizes_after[i]);
        }
        add("parity.region_sizes_after", sizes);
    }
    add("parity.odd_mask_after", mask_text(evaluation.odd_mask_after));
    add("parity.even_mask_after", mask_text(evaluation.even_mask_after));
    add("parity.even_control", fixed6(evaluation.even_control));
    add("parity.opponent_accessible_region_ids", join_ids(evaluation.opponent_accessible_region_ids));
    add("parity.current_accessible_region_ids", join_ids(evaluation.current_accessible_region_ids));
    add("parity.accessibility_asymmetry", std::to_string(evaluation.accessibility_asymmetry));
    add("parity.reply_pairability", std::to_string(evaluation.reply_pairability));
    add("parity.small_region_reply_count", std::to_string(evaluation.small_region_reply_count));
    add("parity.two_square_region_count", std::to_string(evaluation.two_square_region_count));
    add("parity.immediate_pass", evaluation.immediate_pass ? "1" : "0");
    add("parity.pass_effect", fixed6(evaluation.pass_effect));
    add("parity.reverse_parity_risk", fixed6(evaluation.reverse_parity_risk));
    add("parity.parity_confidence", fixed6(evaluation.parity_confidence));
    add("parity.contribution.enter_odd", fixed6(evaluation.contributions.enter_odd));
    add("parity.contribution.enter_even", fixed6(evaluation.contributions.enter_even));
    add("parity.contribution.odd_after", fixed6(evaluation.contributions.odd_after));
    add("parity.contribution.even_control", fixed6(evaluation.contributions.even_control));
    add("parity.contribution.same_region", fixed6(evaluation.contributions.same_region));
    add("parity.contribution.pass_flip", fixed6(evaluation.contributions.pass_flip));
    add("parity.classic_parity_score", fixed6(evaluation.classic_parity_score));
    add("parity.score", fixed6(evaluation.parity_score));
    return out;
}

}  // namespace kadoka::othello::parity
