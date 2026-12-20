#include "kadoka_othello/tempo_disc_evaluator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>

#include "kadoka_othello/empty_region.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::tempo_disc {
namespace {

// 評価 scale の識別子（ScoreValue の scale_id に入れる）
constexpr const char* kScaleId = "tempo_disc.v1";

// 正規化に使う盤面のマス数（石差と空きマス数を 64 で割る）
constexpr double kSquareCount = 64.0;

// 4 近傍の方向（隣接する領域を見るため。斜めは別領域なので含めない）
constexpr std::array<std::pair<int, int>, 4> kOrthogonalDirections{{
    {-1, 0},
    {1, 0},
    {0, -1},
    {0, 1},
}};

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
        throw std::invalid_argument(std::string("tempo_disc: ") + name + " must be finite");
    }
}

/*
{
  "責務": { "opponent_of": "手番のプレイヤーの相手を返す" },
  "引数": { "side": "手番のプレイヤー" },
  "戻り値": { "Player": "相手のプレイヤー" },
  "副作用": "なし"
}
*/
Player opponent_of(Player side) noexcept {
    return side == Player::Black ? Player::White : Player::Black;
}

/*
{
  "責務": { "require_8x8": "盤面が 8x8 であることを確認する（違えば invalid_argument）" },
  "引数": { "board": "確認する盤面" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面が 8x8 でない時" }
}
*/
void require_8x8(const Board& board) {
    if (board.size() != 8) {
        throw std::invalid_argument("tempo_disc: board must be 8x8");
    }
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
  "責務": { "count_adjacent_regions": "候補のマスに 4 近傍で接する空き領域を、奇数と偶数に分けて数える" },
  "処理": [
    "4 近傍のうち空きのマスを探し、その領域 id を集める",
    "同じ領域は 1 回だけ数える",
    "領域の偶奇ごとに件数を返す"
  ],
  "引数": {
    "map": "着手後の空き領域の分解",
    "move": "候補のマス（着手後は石が置かれている）"
  },
  "戻り値": { "pair<size_t, size_t>": "（奇数領域の数, 偶数領域の数）" },
  "副作用": "なし"
}
*/
std::pair<std::size_t, std::size_t> count_adjacent_regions(
    const region::EmptyRegionMap& map,
    Position move) {
    std::vector<std::size_t> seen;
    std::size_t odd = 0;
    std::size_t even = 0;
    for (const auto& [dr, dc] : kOrthogonalDirections) {
        const long nr = static_cast<long>(move.row) + dr;
        const long nc = static_cast<long>(move.col) + dc;
        if (nr < 0 || nc < 0 || nr >= 8 || nc >= 8) {
            continue;
        }
        const int id = region::region_id_at(map, Position{static_cast<std::size_t>(nr), static_cast<std::size_t>(nc)});
        if (id < 0) {
            continue;
        }
        const auto uid = static_cast<std::size_t>(id);
        if (std::find(seen.begin(), seen.end(), uid) != seen.end()) {
            continue;
        }
        seen.push_back(uid);
        if (map.regions[uid].parity == region::RegionParity::Odd) {
            ++odd;
        } else {
            ++even;
        }
    }
    return {odd, even};
}

}  // namespace

void validate_tempo_disc_config(const TempoDiscConfig& config) {
    if (config.profile_id.empty()) {
        throw std::invalid_argument("tempo_disc: profile_id must not be empty");
    }
    for (const char c : config.profile_id) {
        if (!is_identifier_char(c)) {
            throw std::invalid_argument("tempo_disc: profile_id has an invalid character");
        }
    }
    if (config.profile_version < 1) {
        throw std::invalid_argument("tempo_disc: profile_version must be 1 or more");
    }
    const TempoDiscWeights& w = config.weights;
    require_finite(w.last_owner, "last_owner");
    require_finite(w.tempo, "tempo");
    require_finite(w.disc, "disc");
    require_finite(w.empty_count, "empty_count");
}

TempoDiscCandidate evaluate_tempo_disc_candidate(
    const Board& board,
    Player side,
    Position move,
    double late_weight,
    const TempoDiscConfig& config) {
    validate_tempo_disc_config(config);
    require_8x8(board);
    require_finite(late_weight, "late_weight");
    if (late_weight < 0.0 || late_weight > 1.0) {
        throw std::invalid_argument("tempo_disc: late_weight must be in [0, 1]");
    }
    if (!rules::is_legal_move(board, move, side)) {
        throw std::invalid_argument("tempo_disc: move is not legal");
    }

    // 着手後の盤面で、空き・石差・相手の合法手を見る
    Board after = board;
    rules::apply_move(after, move, side);
    const Player opponent = opponent_of(side);

    TempoDiscCandidate result;
    result.move = move;
    result.late_weight = late_weight;
    result.empty_count_after = after.count(Cell::Empty);
    result.disc_difference_after = static_cast<int>(after.count(to_cell(side)))
        - static_cast<int>(after.count(to_cell(opponent)));
    result.opponent_has_move = rules::has_legal_move(after, opponent);

    // 空き領域の偶奇と、候補のマスに接する領域の最後の手の推定
    const region::EmptyRegionMap map = region::decompose_empty_regions(after);
    result.odd_region_count_after = region::count_regions_by_parity(map, region::RegionParity::Odd);
    result.even_region_count_after = region::count_regions_by_parity(map, region::RegionParity::Even);
    const auto [adjacent_odd, adjacent_even] = count_adjacent_regions(map, move);
    result.adjacent_odd_region_count = adjacent_odd;
    result.adjacent_even_region_count = adjacent_even;
    result.last_move_ownership = static_cast<int>(adjacent_odd) - static_cast<int>(adjacent_even);

    // 相手が打てず、手番側がもう一度打てる時だけ tempo を立てる
    const bool side_has_move = rules::has_legal_move(after, side);
    result.tempo_effect = (!result.opponent_has_move && side_has_move) ? 1.0 : 0.0;

    // 寄与と score（手番側から見た値）
    const TempoDiscWeights& w = config.weights;
    result.last_owner_contribution = w.last_owner * static_cast<double>(result.last_move_ownership);
    result.tempo_contribution = w.tempo * result.tempo_effect;
    result.disc_contribution = w.disc * late_weight
        * (static_cast<double>(result.disc_difference_after) / kSquareCount);
    result.empty_count_contribution = w.empty_count
        * (static_cast<double>(result.empty_count_after) / kSquareCount);
    result.tempo_disc_score = result.last_owner_contribution + result.tempo_contribution
        + result.disc_contribution + result.empty_count_contribution;
    if (!std::isfinite(result.tempo_disc_score)) {
        throw std::domain_error("tempo_disc: tempo_disc_score is not finite");
    }

    result.score.value = result.tempo_disc_score;
    result.score.semantic = ScoreSemantic::Heuristic;
    result.score.perspective = ScorePerspective::SideToMove;
    result.score.certainty = ScoreCertainty::Estimated;
    result.score.scale_id = kScaleId;
    return result;
}

std::vector<TempoDiscCandidate> evaluate_tempo_disc(
    const Board& board,
    Player side,
    double late_weight,
    const TempoDiscConfig& config) {
    validate_tempo_disc_config(config);
    require_8x8(board);
    require_finite(late_weight, "late_weight");

    std::vector<TempoDiscCandidate> out;
    for (const Position move : rules::legal_moves(board, side)) {
        out.push_back(evaluate_tempo_disc_candidate(board, side, move, late_weight, config));
    }
    return out;
}

std::optional<std::size_t> select_best_tempo_disc_candidate(
    const std::vector<TempoDiscCandidate>& candidates) {
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (!best || candidates[i].tempo_disc_score > candidates[*best].tempo_disc_score) {
            best = i;
        }
    }
    return best;
}

std::vector<AIDiagnostic> tempo_disc_diagnostics(const TempoDiscCandidate& evaluation) {
    std::vector<AIDiagnostic> out;
    const auto add = [&out](const char* key, std::string value) {
        out.push_back(AIDiagnostic{key, std::move(value)});
    };

    add("tempo.empty_count_after", std::to_string(evaluation.empty_count_after));
    add("tempo.odd_region_count_after", std::to_string(evaluation.odd_region_count_after));
    add("tempo.even_region_count_after", std::to_string(evaluation.even_region_count_after));
    add("tempo.adjacent_odd_region_count", std::to_string(evaluation.adjacent_odd_region_count));
    add("tempo.adjacent_even_region_count", std::to_string(evaluation.adjacent_even_region_count));
    add("tempo.last_move_ownership", std::to_string(evaluation.last_move_ownership));
    add("tempo.disc_difference_after", std::to_string(evaluation.disc_difference_after));
    add("tempo.opponent_has_move", evaluation.opponent_has_move ? "1" : "0");
    add("tempo.tempo_effect", fixed6(evaluation.tempo_effect));
    add("tempo.late_weight", fixed6(evaluation.late_weight));
    add("tempo.contribution.last_owner", fixed6(evaluation.last_owner_contribution));
    add("tempo.contribution.tempo", fixed6(evaluation.tempo_contribution));
    add("tempo.contribution.disc", fixed6(evaluation.disc_contribution));
    add("tempo.contribution.empty_count", fixed6(evaluation.empty_count_contribution));
    add("tempo.score", fixed6(evaluation.tempo_disc_score));
    return out;
}

}  // namespace kadoka::othello::tempo_disc
