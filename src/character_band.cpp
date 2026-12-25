#include "kadoka_othello/character_band.hpp"

#include <cmath>

namespace kadoka::othello {

namespace {

// gate が扱う盤面の大きさかを返す（6・8・10 のみ）
bool is_supported_board_size(std::size_t board_size) noexcept {
    return board_size == 6 || board_size == 8 || board_size == 10;
}

}  // namespace

CharacterBandReport check_maru_kadoka_evaluate_band(
    double target,
    const CharacterRatings& ratings,
    const CharacterBandOptions& options) {
    CharacterBandReport report;
    report.distance_from_random = std::fabs(target - ratings.random);
    // 帯の端は判定の前に記録する（不合格でも metadata を残す）
    report.band_lower = ratings.maru;
    report.band_upper = ratings.evaluate;

    if (!is_supported_board_size(options.board_size)) {
        report.reasons.emplace_back("unsupported_board_size");
    }
    // Maru より上、Evaluate より下の帯にあることが条件
    if (!(target > ratings.maru)) {
        report.reasons.emplace_back("too_weak_for_band");
    }
    if (!(target < ratings.evaluate)) {
        report.reasons.emplace_back("over_strength");
    }
    // 参照の順序（Maru < Kadoka < Evaluate）が崩れていれば、帯の意味が無いので不合格にする
    if (!(ratings.maru < ratings.kadoka && ratings.kadoka < ratings.evaluate)) {
        report.reasons.emplace_back("reference_order_broken");
    }

    report.passed = report.reasons.empty();
    return report;
}

CharacterBandReport check_random_neighborhood_below_kadoka(
    double target,
    const CharacterRatings& ratings,
    const CharacterBandOptions& options) {
    CharacterBandReport report;
    report.distance_from_random = std::fabs(target - ratings.random);
    // Random 近傍の帯の端は判定の前に記録する（不合格でも metadata を残す）
    report.band_lower = ratings.random - options.random_radius;
    report.band_upper = ratings.random + options.random_radius;

    if (!is_supported_board_size(options.board_size)) {
        report.reasons.emplace_back("unsupported_board_size");
    }
    // Kadoka 未満であることが上限
    if (!(target < ratings.kadoka)) {
        report.reasons.emplace_back("over_strength");
    }
    // Random 近傍の下限と上限。下限の外は弱すぎ、上限の外は近傍から外れる
    if (target < ratings.random - options.random_radius) {
        report.reasons.emplace_back("too_weak");
    }
    if (target > ratings.random + options.random_radius) {
        report.reasons.emplace_back("outside_random_neighborhood");
    }

    report.passed = report.reasons.empty();
    return report;
}

}  // namespace kadoka::othello
