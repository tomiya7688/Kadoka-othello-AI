#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/evaluator_core.hpp"
#include "kadoka_othello/handwritten_evaluator.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/types.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::evalcore;
using namespace kadoka::othello::evalcore::handwritten;
using kadoka::othello::rules::apply_move;
using kadoka::othello::rules::legal_moves;

namespace {

/*
{
  "責務": { "Lcg": "テスト用の決定的な乱数（線形合同法）。合成の局面を作るために使い、学習データは使わない" },
  "フィールド": { "state": "内部状態（64 bit）" }
}
*/
struct Lcg {
    std::uint64_t state;

    /*
    {
      "責務": { "Lcg::next": "次の乱数を返す" },
      "戻り値": { "std::uint64_t": "擬似乱数" },
      "副作用": "内部状態を進める"
    }
    */
    std::uint64_t next() {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return state >> 33;
    }
};

/*
{
  "責務": { "play_synthetic_position": "初期局面から決定的な乱数で合法手を指し、合成の局面を作る（学習データは使わない）" },
  "処理": [
    "Board(size) から始め、手番側の合法手を乱数で選んで打つ",
    "合法手が無ければ相手番にする。両者とも打てなければ終える"
  ],
  "引数": { "size": "盤面の一辺", "plies": "打つ手数の上限", "seed": "乱数の種" },
  "戻り値": { "pair<Board, Player>": "局面と、次に打つ手番" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面サイズが不正な時" }
}
*/
std::pair<Board, Player> play_synthetic_position(std::size_t size, std::size_t plies, std::uint64_t seed) {
    Board board(size);
    Player side = Player::Black;
    Lcg rng{seed};
    std::size_t played = 0;
    bool last_passed = false;
    while (played < plies) {
        const std::vector<Position> moves = legal_moves(board, side);
        if (moves.empty()) {
            if (last_passed) {
                break;
            }
            last_passed = true;
            side = opponent(side);
            continue;
        }
        last_passed = false;
        const Position move = moves[rng.next() % moves.size()];
        apply_move(board, move, side);
        side = opponent(side);
        ++played;
    }
    return {board, side};
}

/*
{
  "責務": { "transposed": "盤面を転置した新しい盤面を返す（対称性の検査用）" },
  "引数": { "board": "元の盤面" },
  "戻り値": { "Board": "行と列を入れ替えた盤面" },
  "副作用": "なし"
}
*/
Board transposed(const Board& board) {
    const std::size_t size = board.size();
    Board out(size);
    for (std::size_t r = 0; r < size; ++r) {
        for (std::size_t c = 0; c < size; ++c) {
            out.set(Position{c, r}, board.at(Position{r, c}));
        }
    }
    return out;
}

/*
{
  "責務": { "color_inverted": "黒と白を入れ替えた盤面を返す（色反転の検査用）" },
  "引数": { "board": "元の盤面" },
  "戻り値": { "Board": "石の色を入れ替えた盤面" },
  "副作用": "なし"
}
*/
Board color_inverted(const Board& board) {
    const std::size_t size = board.size();
    Board out(size);
    for (std::size_t r = 0; r < size; ++r) {
        for (std::size_t c = 0; c < size; ++c) {
            Cell cell = board.at(Position{r, c});
            if (cell == Cell::Black) {
                cell = Cell::White;
            } else if (cell == Cell::White) {
                cell = Cell::Black;
            }
            out.set(Position{r, c}, cell);
        }
    }
    return out;
}

/*
{
  "責務": { "near": "2 つの実数が許容誤差の内で等しいかを返す" },
  "引数": { "lhs": "左辺", "rhs": "右辺" },
  "戻り値": { "bool": "差の絶対値が 1e-12 以下なら true" },
  "副作用": "なし"
}
*/
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) <= 1e-12;
}

/*
{
  "責務": { "test_config_covers_three_sizes": "手書き設定が 6・8・10 の profile を持ち、全 feature を宣言し、検査を通ることを確かめる" },
  "処理": ["build_handwritten_config を検査し、profile の盤面サイズと feature の識別子を確かめる"],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "確かめた条件に反した時" }
}
*/
void test_config_covers_three_sizes() {
    const EvaluatorConfig config = build_handwritten_config();
    validate_evaluator_config(config);
    KADOKA_REQUIRE(config.evaluator_id == kHandwrittenEvaluatorId);
    KADOKA_REQUIRE(config.profiles.size() == 3);
    KADOKA_REQUIRE(config.profiles[0].board_size == 6);
    KADOKA_REQUIRE(config.profiles[1].board_size == 8);
    KADOKA_REQUIRE(config.profiles[2].board_size == 10);
    const std::vector<std::string> ids = handwritten_feature_ids();
    KADOKA_REQUIRE(config.features.size() == ids.size());
    KADOKA_REQUIRE(ids.size() == 14);
    for (std::size_t i = 0; i < ids.size(); ++i) {
        KADOKA_REQUIRE(config.features[i].id == ids[i]);
        KADOKA_REQUIRE(config.features[i].enabled);
    }
    // 各 profile は 3 行の knot と 1 つの interaction を持つ
    for (const BoardProfile& profile : config.profiles) {
        KADOKA_REQUIRE(profile.knots.size() == 3);
        KADOKA_REQUIRE(profile.interactions.size() == 1);
    }
}

/*
{
  "責務": { "test_config_text_round_trip": "手書き設定を正規形の文字列にして読み戻すと、hash が一致することを確かめる" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "確かめた条件に反した時" }
}
*/
void test_config_text_round_trip() {
    const EvaluatorConfig config = build_handwritten_config();
    const std::string text = evaluator_config_to_text(config);
    const EvaluatorConfig reread = evaluator_config_from_text(text);
    KADOKA_REQUIRE(evaluator_config_hash(reread) == evaluator_config_hash(config));
    KADOKA_REQUIRE(evaluator_config_to_text(reread) == text);
    // 手書きの weight を変えると hash も変わる（版の識別が効いていること）
    EvaluatorConfig changed = config;
    changed.profiles[0].knots[0].weights["corner"] += 0.5;
    KADOKA_REQUIRE(evaluator_config_hash(changed) != evaluator_config_hash(config));
}

/*
{
  "責務": { "test_component_sum_and_determinism": "3 つの盤面サイズの合成局面で、内訳の総和が total と一致し、同じ入力で同じ内訳になることを確かめる" },
  "処理": [
    "6・8・10 の各サイズで、異なる種の合成局面を評価する",
    "breakdown_total_matches と、寄与の手作業の総和を比べる",
    "同じ入力を 2 回評価し、内訳の total が一致することを確かめる"
  ],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "確かめた条件に反した時" }
}
*/
void test_component_sum_and_determinism() {
    const std::shared_ptr<Evaluator> evaluator = make_handwritten_evaluator();
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        for (std::uint64_t seed = 1; seed <= 4; ++seed) {
            const auto [board, side] = play_synthetic_position(size, size * size / 2 + seed, seed * 7 + size);
            const ScoreBreakdown first = evaluator->evaluate(board, side);
            const ScoreBreakdown second = evaluator->evaluate(board, side);
            KADOKA_REQUIRE(breakdown_total_matches(first));
            KADOKA_REQUIRE(first.features.size() == 14);
            KADOKA_REQUIRE(first.interactions.size() == 1);
            KADOKA_REQUIRE(first.board_size == size);
            KADOKA_REQUIRE(first.evaluator_version == second.evaluator_version);
            KADOKA_REQUIRE(first.config_hash == evaluator->config_hash());

            // 手作業の総和（features → interactions の順）と total を比べる
            double sum = 0.0;
            for (const FeatureResult& feature : first.features) {
                sum += feature.contribution;
            }
            for (const InteractionResult& interaction : first.interactions) {
                sum += interaction.contribution;
            }
            KADOKA_REQUIRE(near(sum, first.total));
            KADOKA_REQUIRE(near(first.total, second.total));
        }
    }
}

/*
{
  "責務": { "test_symmetry_and_color_inversion": "転置しても score が変わらず、色と視点を同時に入れ替えても score が変わらないことを確かめる" },
  "処理": [
    "6・8・10 の合成局面で、転置した盤面の score を比べる",
    "色を入れ替え、視点も入れ替えた盤面の score を比べる"
  ],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "確かめた条件に反した時" }
}
*/
void test_symmetry_and_color_inversion() {
    const std::shared_ptr<Evaluator> evaluator = make_handwritten_evaluator();
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        for (std::uint64_t seed = 11; seed <= 14; ++seed) {
            const auto [board, side] = play_synthetic_position(size, size * size / 3 + seed, seed * 13 + size);
            const double base = evaluator->evaluate(board, side).total;
            KADOKA_REQUIRE(near(base, evaluator->evaluate(transposed(board), side).total));
            KADOKA_REQUIRE(near(base, evaluator->evaluate(color_inverted(board), opponent(side)).total));
        }
    }
}

/*
{
  "責務": { "test_candidate_breakdowns": "合法手ごとの内訳が合法手の数と一致し、各内訳の総和が成り立つことを確かめる" },
  "処理": ["6・8・10 の合成局面で evaluate_candidates の件数を legal_moves と比べ、各内訳を検査する"],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "確かめた条件に反した時" }
}
*/
void test_candidate_breakdowns() {
    const std::shared_ptr<Evaluator> evaluator = make_handwritten_evaluator();
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        const auto [board, side] = play_synthetic_position(size, size * size / 4, 101 + size);
        const std::vector<Position> moves = legal_moves(board, side);
        const std::vector<CandidateBreakdown> candidates = evaluator->evaluate_candidates(board, side);
        KADOKA_REQUIRE(candidates.size() == moves.size());
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            KADOKA_REQUIRE(candidates[i].move.row == moves[i].row && candidates[i].move.col == moves[i].col);
            KADOKA_REQUIRE(breakdown_total_matches(candidates[i].breakdown));
            KADOKA_REQUIRE(candidates[i].breakdown.board_size == size);
        }
    }
}

/*
{
  "責務": { "test_unsupported_size_rejected": "手書き設定にない盤面サイズ（4 など）は評価せず例外にすることを確かめる" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "例外にならなかった時" }
}
*/
void test_unsupported_size_rejected() {
    const std::shared_ptr<Evaluator> evaluator = make_handwritten_evaluator();
    bool threw = false;
    try {
        (void)evaluator->evaluate(Board(4), Player::Black);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

/*
{
  "責務": { "test_no_learned_source": "手書き評価の実装が学習済み parameter・checkpoint・Dataset のヘッダを取り込んでいないことを確かめる" },
  "処理": ["handwritten_evaluator.{hpp,cpp} の include 行を読み、学習関連の名前が無いことを確かめる"],
  "副作用": "ファイルを読む",
  "エラー": { "std::runtime_error": "確かめた条件に反した時" }
}
*/
void test_no_learned_source() {
    // Windows の __FILE__ は区切りが \ なので、/ に揃えてから tests/ の位置を探す
    std::string here = __FILE__;
    std::replace(here.begin(), here.end(), '\\', '/');
    const std::string dir = here.substr(0, here.rfind("/tests/")) + "/kadoka_othello/";
    for (const std::string file : {"handwritten_evaluator.hpp", "handwritten_evaluator.cpp"}) {
        std::ifstream stream(dir + file);
        KADOKA_REQUIRE(stream.good());
        std::string line;
        while (std::getline(stream, line)) {
            if (line.rfind("#include", 0) != 0) {
                continue;
            }
            KADOKA_REQUIRE(line.find("learn") == std::string::npos);
            KADOKA_REQUIRE(line.find("dataset") == std::string::npos);
            KADOKA_REQUIRE(line.find("checkpoint") == std::string::npos);
            KADOKA_REQUIRE(line.find("simple_learning") == std::string::npos);
        }
    }
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"config_covers_three_sizes", test_config_covers_three_sizes},
        {"config_text_round_trip", test_config_text_round_trip},
        {"component_sum_and_determinism", test_component_sum_and_determinism},
        {"symmetry_and_color_inversion", test_symmetry_and_color_inversion},
        {"candidate_breakdowns", test_candidate_breakdowns},
        {"unsupported_size_rejected", test_unsupported_size_rejected},
        {"no_learned_source", test_no_learned_source},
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
