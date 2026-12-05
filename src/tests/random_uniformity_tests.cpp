#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <iostream>
#include <memory>
#include <random>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/game.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 1 seed あたりの抽出回数。seed は固定なので結果は毎回同じになり、flaky にならない
constexpr std::size_t kDrawsPerSeed = 6000;

// 片側 p=0.001 に相当する標準正規分布の上側分位点（Wilson-Hilferty 近似で使う）
constexpr double kZCritical = 3.09;

/*
{
  "責務": { "Draw": "局面と seed から 1 手ずつ抽出する関数。RandomAI と偏ったサンプラーを同じ検査にかけるために使う（#292）" },
  "引数": { "game": "抽出する局面（合法手は局面から取る）" },
  "戻り値": "抽出した手。合法手であることは検査側が確かめる"
}
*/
using Draw = std::function<Position()>;

/*
{
  "責務": { "DrawFactory": "seed を受けて、その seed 専用の Draw を作る（#292）" },
  "引数": {
    "game": "抽出する局面",
    "seed": "抽出器の seed"
  },
  "戻り値": "その seed の Draw"
}
*/
using DrawFactory = std::function<Draw(const Game& game, std::uint64_t seed)>;

/*
{
  "責務": { "chi_square_statistic": "観測回数から、一様分布に対するカイ二乗統計量を計算する（#292）" },
  "処理": [
    "期待回数は総数を手の数で割った値とする（一様の帰無仮説）",
    "各手について (観測 - 期待)^2 / 期待 を足す"
  ],
  "引数": { "counts": "手ごとの観測回数" },
  "戻り値": { "double": "カイ二乗統計量。自由度は手の数 - 1" },
  "補足": ["counts が空、または総数が 0 なら 0 を返す"]
}
*/
double chi_square_statistic(const std::vector<std::size_t>& counts) {
    std::size_t total = 0;
    for (const std::size_t count : counts) total += count;
    if (counts.empty() || total == 0) return 0.0;

    const double expected = static_cast<double>(total) / static_cast<double>(counts.size());
    double statistic = 0.0;
    for (const std::size_t count : counts) {
        const double diff = static_cast<double>(count) - expected;
        statistic += diff * diff / expected;
    }
    return statistic;
}

/*
{
  "責務": { "chi_square_critical": "自由度から、カイ二乗の棄却限界を Wilson-Hilferty の近似で求める（#292）" },
  "処理": [
    "k = df としてWilson-Hilferty の式で、上側 kZCritical の分位点を求める"
  ],
  "引数": { "df": "自由度（手の数 - 1）" },
  "戻り値": { "double": "棄却限界の近似値。df が 0 なら 0" }
}
*/
double chi_square_critical(std::size_t df) {
    if (df == 0) return 0.0;
    const double k = static_cast<double>(df);
    const double term = 1.0 - 2.0 / (9.0 * k) + kZCritical * std::sqrt(2.0 / (9.0 * k));
    return k * term * term * term;
}

/*
{
  "責務": { "is_uniform_enough": "抽出器が局面の合法手を一様に選んでいるかを、カイ二乗検定で判定する（#292）" },
  "処理": [
    "局面の合法手を数え、各 seed で kDrawsPerSeed 回抽出する",
    "抽出した手が合法手に無ければ例外にする",
    "全 seed の回数を合計し、統計量と棄却限界を比べる"
  ],
  "引数": {
    "game": "検査する局面（合法手は 2 手以上）",
    "factory": "seed ごとの抽出器を作る関数",
    "seeds": "使う seed の一覧"
  },
  "戻り値": { "bool": "棄却限界を超えなければ true（一様とみなす）" },
  "エラー": "抽出した手が合法手に無い時は test requirement の例外"
}
*/
bool is_uniform_enough(
    const Game& game,
    const DrawFactory& factory,
    const std::vector<std::uint64_t>& seeds) {
    const std::vector<Position> legal = game.legal_moves();
    std::vector<std::size_t> counts(legal.size(), 0);

    for (const std::uint64_t seed : seeds) {
        const Draw draw = factory(game, seed);
        for (std::size_t n = 0; n < kDrawsPerSeed; ++n) {
            const Position chosen = draw();
            bool found = false;
            for (std::size_t i = 0; i < legal.size(); ++i) {
                if (legal[i] == chosen) {
                    ++counts[i];
                    found = true;
                    break;
                }
            }
            KADOKA_REQUIRE(found);
        }
    }

    const double statistic = chi_square_statistic(counts);
    const double critical = chi_square_critical(legal.size() - 1);
    std::cout << "  chi2=" << statistic << " critical=" << critical
              << " moves=" << legal.size() << '\n';
    return statistic <= critical;
}

/*
{
  "責務": { "representative_games": "一様性を検査する代表局面を決まった手順で作る（#292）" },
  "処理": [
    "6・8・10 の初期局面を含める",
    "各盤面で、先頭の合法手を選ぶ決まった手順で 6 手進めた局面を含める",
    "合法手が 2 手未満の局面は除く"
  ],
  "戻り値": { "vector<Game>": "検査する局面の一覧" },
  "補足": ["乱数を使わずに局面を作るため、検査は決定的になる"]
}
*/
std::vector<Game> representative_games() {
    std::vector<Game> games;
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        for (const std::size_t plies : {std::size_t{0}, std::size_t{6}}) {
            Game game(size);
            for (std::size_t step = 0; step < plies; ++step) {
                const std::vector<Position> legal = game.legal_moves();
                if (legal.empty()) break;
                game.play(legal.front());
            }
            if (game.legal_moves().size() >= 2) games.push_back(game);
        }
    }
    return games;
}

/*
{
  "責務": { "random_ai_factory": "RandomAI を seed ごとの抽出器として包む（#292）" },
  "処理": [
    "seed から RandomAI を作る",
    "抽出の時は局面の盤面と手番で think を呼び、選ばれた手を返す"
  ],
  "引数": {
    "game": "抽出する局面",
    "seed": "RandomAI の explicit seed"
  },
  "戻り値": "RandomAI の抽出器",
  "エラー": "think が手を返さない時は test requirement の例外"
}
*/
Draw random_ai_factory(const Game& game, std::uint64_t seed) {
    // 抽出器の寿命を局面と engine に結びつけるため、どちらも共有する
    auto engine = std::make_shared<RandomAI>(seed);
    const Board* board = &game.board();
    const Player side = game.current_player();
    return [engine, board, side]() {
        const AIOutput output = engine->think(AIInput{board, side, {}});
        const auto selected = ai_output_selected_move(output);
        KADOKA_REQUIRE(selected.has_value());
        return *selected;
    };
}

/*
{
  "責務": { "biased_factory": "先頭の手を半分の確率で選ぶ偏ったサンプラーを作る。検定の検出力を確かめるために使う（#292）" },
  "処理": [
    "確率 0.5 で合法手の先頭を選ぶ",
    "残りの確率で合法手から一様に選ぶ"
  ],
  "引数": {
    "game": "抽出する局面",
    "seed": "乱数の seed"
  },
  "戻り値": "偏ったサンプラーの抽出器"
}
*/
Draw biased_factory(const Game& game, std::uint64_t seed) {
    auto rng = std::make_shared<std::mt19937_64>(seed);
    const std::vector<Position> legal = game.legal_moves();
    return [rng, legal]() {
        std::bernoulli_distribution first_half(0.5);
        if (first_half(*rng)) return legal.front();
        std::uniform_int_distribution<std::size_t> pick(0, legal.size() - 1);
        return legal[pick(*rng)];
    };
}

// RandomAI が代表局面で一様とみなされることを確かめる
void test_random_ai_is_uniform_on_representative_positions() {
    const std::vector<std::uint64_t> seeds{11, 22, 33};
    for (const Game& game : representative_games()) {
        KADOKA_REQUIRE(is_uniform_enough(game, random_ai_factory, seeds));
    }
}

// 偏ったサンプラーは同じ検査で棄却されることを確かめる（検定の検出力）
void test_biased_sampler_is_detected() {
    const std::vector<std::uint64_t> seeds{11, 22, 33};
    for (const Game& game : representative_games()) {
        KADOKA_REQUIRE(!is_uniform_enough(game, biased_factory, seeds));
    }
}

// 別の seed の組でも RandomAI が棄却されず、結果が seed の選び方に左右されないことを確かめる
void test_other_seed_sets_do_not_flake() {
    const std::vector<std::uint64_t> seeds{101, 202, 303, 404, 505};
    for (const Game& game : representative_games()) {
        KADOKA_REQUIRE(is_uniform_enough(game, random_ai_factory, seeds));
    }
}

}  // namespace

int main() {
    try {
        test_random_ai_is_uniform_on_representative_positions();
        test_biased_sampler_is_detected();
        test_other_seed_sets_do_not_flake();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "random uniformity tests passed\n";
    return 0;
}
