#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/glicko2.hpp"
#include "kadoka_othello/strength_calibration.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::strength;
using namespace kadoka::othello::randomizer;

namespace {

/*
{
  "責務": { "throws_invalid_argument": "関数を呼び、std::invalid_argument が投げられたかを返す" },
  "引数": { "fn": "呼び出す関数" },
  "戻り値": "invalid_argument が投げられたら true。投げなければ false、別の例外も false"
}
*/
template <typename Fn>
bool throws_invalid_argument(Fn fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

/*
{
  "責務": { "synthetic_games": "基準との合成の対局結果を作る。乱数を使わず、整数の列から勝敗を決める（再現可能）" },
  "処理": [
    "k 番目の局の u を (k * 2654435761) mod 1000 / 1000 で作る",
    "u が win_rate より小さければ勝ち、そうでなければ負けにする"
  ],
  "引数": {
    "profile_id": "対局させる profile の名前",
    "win_rate": "合成の勝率（0 以上 1 以下）",
    "count": "局数"
  },
  "戻り値": "AnchorGame の一覧（得点は 1.0 か 0.0）",
  "副作用": "なし",
  "補足": ["実対局の勝率ではなく、校正の仕組みを検査するための入力である"]
}
*/
std::vector<AnchorGame> synthetic_games(const std::string& profile_id, double win_rate, std::size_t count) {
    std::vector<AnchorGame> games;
    for (std::size_t k = 0; k < count; ++k) {
        const std::uint64_t mixed = (static_cast<std::uint64_t>(k) * 2654435761ULL) % 1000ULL;
        const double u = static_cast<double>(mixed) / 1000.0;
        games.push_back(AnchorGame{profile_id, u < win_rate ? 1.0 : 0.0});
    }
    return games;
}

/*
{
  "責務": { "anchor_rating": "校正の基準として使う固定の Glicko-2 を作る" },
  "戻り値": "rating 1500・RD 50・σ 0.06 の Glicko2Rating"
}
*/
Glicko2Rating anchor_rating() {
    Glicko2Rating anchor;
    anchor.rating = 1500.0;
    anchor.deviation = 50.0;
    anchor.volatility = 0.06;
    return anchor;
}

/*
{
  "責務": { "calibrate_synthetic": "強さの順に合成の勝率を決め、校正を 1 回行う" },
  "戻り値": "校正結果（強い順）"
}
*/
std::vector<ProfileRatingEstimate> calibrate_synthetic() {
    // 合成の勝率。強い profile ほど基準に勝つ。この値は仮定であり、実測ではない
    std::vector<AnchorGame> games;
    for (const auto& [name, rate] : std::vector<std::pair<std::string, double>>{
             {"deterministic", 0.85}, {"low", 0.70}, {"medium", 0.55}, {"high", 0.40}}) {
        const std::vector<AnchorGame> part = synthetic_games(name, rate, 400);
        games.insert(games.end(), part.begin(), part.end());
    }
    return calibrate_profile_ratings(games, anchor_rating());
}

void test_profile_set_is_monotonic_in_strength() {
    const std::vector<RandomizerProfile> profiles = make_strength_profile_set();
    KADOKA_REQUIRE(profiles.size() == 4);
    KADOKA_REQUIRE(profiles[0].profile_id == "deterministic");
    KADOKA_REQUIRE(profiles[0].kind == SelectionKind::Deterministic);
    KADOKA_REQUIRE(profiles[1].profile_id == "low");
    KADOKA_REQUIRE(profiles[2].profile_id == "medium");
    KADOKA_REQUIRE(profiles[3].profile_id == "high");

    // 揺らぎ（温度・gap の上限・候補件数）は強い順に単調に増える
    for (std::size_t i = 1; i + 1 < profiles.size(); ++i) {
        KADOKA_REQUIRE(profiles[i].temperature < profiles[i + 1].temperature);
        KADOKA_REQUIRE(profiles[i].max_absolute_gap.value() < profiles[i + 1].max_absolute_gap.value());
        KADOKA_REQUIRE(profiles[i].max_relative_gap.value() < profiles[i + 1].max_relative_gap.value());
        KADOKA_REQUIRE(profiles[i].max_candidates.value() <= profiles[i + 1].max_candidates.value());
    }
    for (const RandomizerProfile& profile : profiles) {
        validate_profile(profile);
    }
}

void test_calibration_ordering_on_synthetic_results() {
    const std::vector<ProfileRatingEstimate> estimates = calibrate_synthetic();
    KADOKA_REQUIRE(estimates.size() == 4);
    // 強い順（deterministic > low > medium > high）に rating が厳密に下がる
    for (std::size_t i = 0; i + 1 < estimates.size(); ++i) {
        KADOKA_REQUIRE(estimates[i].profile_id == strength_profile_names()[i]);
        KADOKA_REQUIRE(estimates[i].rating.rating > estimates[i + 1].rating.rating);
    }
    // 勝率が基準を上回る profile は 1500 より上、下回る profile は 1500 より下
    KADOKA_REQUIRE(estimates[0].rating.rating > 1500.0);
    KADOKA_REQUIRE(estimates[3].rating.rating < 1500.0);
    // 対局があった profile は RD が初期値より小さくなる
    for (const ProfileRatingEstimate& estimate : estimates) {
        KADOKA_REQUIRE(estimate.games == 400);
        KADOKA_REQUIRE(estimate.games == estimate.wins + estimate.losses + estimate.draws);
        KADOKA_REQUIRE(estimate.rating.deviation < 350.0);
        KADOKA_REQUIRE(std::isfinite(estimate.rating.rating));
    }
}

void test_calibration_is_reproducible() {
    const std::vector<ProfileRatingEstimate> first = calibrate_synthetic();
    const std::vector<ProfileRatingEstimate> second = calibrate_synthetic();
    KADOKA_REQUIRE(first.size() == second.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        // 同じ入力なら完全に同じ値（浮動小数も一致）になる
        KADOKA_REQUIRE(first[i].rating.rating == second[i].rating.rating);
        KADOKA_REQUIRE(first[i].rating.deviation == second[i].rating.deviation);
        KADOKA_REQUIRE(first[i].rating.volatility == second[i].rating.volatility);
        KADOKA_REQUIRE(first[i].profile_version == second[i].profile_version);
    }
}

void test_calibration_without_games_keeps_initial_rating() {
    // 対局がない profile は初期値のまま。全部空でも例外にしない
    const std::vector<ProfileRatingEstimate> estimates = calibrate_profile_ratings({}, anchor_rating());
    KADOKA_REQUIRE(estimates.size() == 4);
    for (const ProfileRatingEstimate& estimate : estimates) {
        KADOKA_REQUIRE(estimate.games == 0);
        KADOKA_REQUIRE(estimate.rating.rating == 1500.0);
    }
}

void test_calibration_rejects_invalid_input() {
    KADOKA_REQUIRE(throws_invalid_argument([] {
        calibrate_profile_ratings({AnchorGame{"unknown", 1.0}}, anchor_rating());
    }));
    KADOKA_REQUIRE(throws_invalid_argument([] {
        calibrate_profile_ratings({AnchorGame{"low", 0.3}}, anchor_rating());
    }));
    KADOKA_REQUIRE(throws_invalid_argument([] {
        calibrate_profile_ratings({AnchorGame{"low", std::nan("")}}, anchor_rating());
    }));
    Glicko2Rating bad_anchor = anchor_rating();
    bad_anchor.deviation = 0.0;
    KADOKA_REQUIRE(throws_invalid_argument([&] { calibrate_profile_ratings({}, bad_anchor); }));
}

void test_profile_set_fingerprint_reproducible() {
    const std::vector<RandomizerProfile> profiles = make_strength_profile_set();
    const std::string fingerprint = strength_profile_set_fingerprint(profiles);
    KADOKA_REQUIRE(fingerprint == strength_profile_set_fingerprint(make_strength_profile_set()));
    KADOKA_REQUIRE(fingerprint.rfind("fnv1a64:", 0) == 0);

    // 1 つの値、または順序を変えると fingerprint も変わる
    std::vector<RandomizerProfile> changed = profiles;
    changed[2].temperature += 0.01;
    KADOKA_REQUIRE(fingerprint != strength_profile_set_fingerprint(changed));

    std::vector<RandomizerProfile> swapped = profiles;
    std::swap(swapped[1], swapped[2]);
    KADOKA_REQUIRE(fingerprint != strength_profile_set_fingerprint(swapped));
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"profile_set_is_monotonic_in_strength", test_profile_set_is_monotonic_in_strength},
        {"calibration_ordering_on_synthetic_results", test_calibration_ordering_on_synthetic_results},
        {"calibration_is_reproducible", test_calibration_is_reproducible},
        {"calibration_without_games_keeps_initial_rating", test_calibration_without_games_keeps_initial_rating},
        {"calibration_rejects_invalid_input", test_calibration_rejects_invalid_input},
        {"profile_set_fingerprint_reproducible", test_profile_set_fingerprint_reproducible},
    };

    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[ OK ] " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "[FAIL] " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
