#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/promotion.hpp"

using namespace kadoka::othello;

namespace {

constexpr double kDefaultZ = 1.96;

// 検査条件が偽なら例外を投げる（テスト名と条件を含める）
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// score の列を作る（win は 1.0、draw は 0.5、loss は 0.0）
std::vector<double> repeated(double score, std::size_t count) {
    return std::vector<double>(count, score);
}

// 勝ちと負けを交互に並べ、平均 0.5 の列を作る
std::vector<double> alternating(std::size_t count) {
    std::vector<double> scores;
    scores.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        scores.push_back(i % 2 == 0 ? 1.0 : 0.0);
    }
    return scores;
}

double width(const std::pair<double, double>& interval) {
    return interval.second - interval.first;
}

// 全勝（n 局）の下限が 1.0 未満になることを確かめる
void test_all_wins_lower_bound_is_below_one() {
    for (const std::size_t n : {2u, 5u, 20u, 100u}) {
        const auto interval =
            score_confidence_interval(repeated(1.0, n), kDefaultZ);
        require(interval.first < 1.0,
                "all wins: lower bound must be below 1.0");
        require(interval.first >= 0.0 && interval.first <= 1.0,
                "all wins: lower bound must be inside [0, 1]");
    }
}

// 全敗（n 局）の上限が 0.0 より大きくなることを確かめる
void test_all_losses_upper_bound_is_above_zero() {
    for (const std::size_t n : {2u, 5u, 20u, 100u}) {
        const auto interval =
            score_confidence_interval(repeated(0.0, n), kDefaultZ);
        require(interval.second > 0.0,
                "all losses: upper bound must be above 0.0");
        require(interval.second >= 0.0 && interval.second <= 1.0,
                "all losses: upper bound must be inside [0, 1]");
    }
}

// n = 1 の勝ち・負け・引き分けで幅 0 の区間を返さないことを確かめる
void test_single_game_is_not_zero_width() {
    require(width(score_confidence_interval({1.0}, kDefaultZ)) > 0.0,
            "single win: interval must not be zero width");
    require(width(score_confidence_interval({0.0}, kDefaultZ)) > 0.0,
            "single loss: interval must not be zero width");
    require(width(score_confidence_interval({0.5}, kDefaultZ)) > 0.0,
            "single draw: interval must not be zero width");
}

// n = 1 の全勝区間が Wilson の値（約 [0.21, 1.0]）になることを確かめる
void test_single_win_matches_wilson_value() {
    const auto interval = score_confidence_interval({1.0}, kDefaultZ);
    require(std::abs(interval.first - 0.2065) < 1e-3,
            "single win: Wilson lower bound must be about 0.2065");
    require(std::abs(interval.second - 1.0) < 1e-12,
            "single win: Wilson upper bound must be 1.0");
}

// 全勝・全敗・同点の列で、試合数が増えると不確実性が縮むことを確かめる
void test_uncertainty_shrinks_with_more_games() {
    const std::vector<std::size_t> sizes = {4, 16, 64, 256, 1024};
    for (std::size_t i = 1; i < sizes.size(); ++i) {
        const auto small_wins =
            score_confidence_interval(repeated(1.0, sizes[i - 1]), kDefaultZ);
        const auto large_wins =
            score_confidence_interval(repeated(1.0, sizes[i]), kDefaultZ);
        require(width(large_wins) < width(small_wins),
                "all wins: width must shrink as games increase");

        const auto small_mixed =
            score_confidence_interval(alternating(sizes[i - 1]), kDefaultZ);
        const auto large_mixed =
            score_confidence_interval(alternating(sizes[i]), kDefaultZ);
        require(width(large_mixed) < width(small_mixed),
                "mixed scores: width must shrink as games increase");
    }
}

// 引き分け（0.5）を含む列でも区間が幅を持ち、平均を含むことを確かめる
void test_draws_give_a_nondegenerate_interval() {
    const auto interval = score_confidence_interval(repeated(0.5, 4), kDefaultZ);
    require(width(interval) > 0.0,
            "all draws: interval must not be zero width");
    require(interval.first < 0.5 && interval.second > 0.5,
            "all draws: interval must contain the mean 0.5");
}

// 空の列は全範囲の区間を返し、z = 0 は平均だけの幅 0 の区間を返すことを確かめる
void test_empty_and_zero_z_contract() {
    const auto empty = score_confidence_interval({}, kDefaultZ);
    require(empty.first == 0.0 && empty.second == 1.0,
            "empty scores: interval must be [0, 1]");

    const auto zero_z = score_confidence_interval({1.0, 0.0, 1.0}, 0.0);
    require(zero_z.first == zero_z.second,
            "z = 0: interval must be the mean only");
}

}  // namespace

int main() {
    try {
        test_all_wins_lower_bound_is_below_one();
        test_all_losses_upper_bound_is_above_zero();
        test_single_game_is_not_zero_width();
        test_single_win_matches_wilson_value();
        test_uncertainty_shrinks_with_more_games();
        test_draws_give_a_nondegenerate_interval();
        test_empty_and_zero_z_contract();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "promotion confidence tests: OK\n";
    return 0;
}
