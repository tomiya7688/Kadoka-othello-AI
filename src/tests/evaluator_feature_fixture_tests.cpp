#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/empty_region.hpp"
#include "kadoka_othello/midgame_evaluator.hpp"
#include "kadoka_othello/phase_profile.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::midgame;

namespace {

/*
{
  "責務": {
    "Fixture": "固定の評価 fixture 1 件。分類・盤面・手番を保持する（評価の意味が変わった時に最初に壊れる局面を集める）"
  },
  "フィールド": {
    "name": "fixture の識別名",
    "category": "fixture の分類（mobility・frontier・corner access・X/C・edge・stable・forced pass・phase boundary など）",
    "rows": "8 行の盤面文字列（. 空き・B 黒・W 白）",
    "side": "手番のプレイヤー"
  }
}
*/
struct Fixture {
    std::string name;
    std::string category;
    std::array<std::string, 8> rows;
    Player side;
};

/*
{
  "責務": {
    "board_from_rows": "8 行の文字列（. 空き・B 黒・W 白）から 8x8 の盤面を作る"
  },
  "引数": { "rows": "8 行の盤面文字列" },
  "戻り値": { "Board": "作った盤面" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "Board の生成と set が失敗した時（通常は起きない）" }
}
*/
Board board_from_rows(const std::array<std::string, 8>& rows) {
    Board board(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            Cell cell = Cell::Empty;
            if (rows[row][col] == 'B') {
                cell = Cell::Black;
            } else if (rows[row][col] == 'W') {
                cell = Cell::White;
            }
            board.set(Position{row, col}, cell);
        }
    }
    return board;
}

/*
{
  "責務": {
    "transformed": "盤面を D4 の対称変換で写す（各マスの石を移動先へ置く）"
  },
  "処理": [
    "全マスについて、移動先を map_position_under_symmetry で求める",
    "石の色をそのまま移動先へ置く"
  ],
  "引数": {
    "board": "写す盤面（8x8）",
    "symmetry": "適用する対称変換"
  },
  "戻り値": { "Board": "変換後の盤面" },
  "副作用": "なし"
}
*/
Board transformed(const Board& board, BoardSymmetry symmetry) {
    Board result(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            const Position from{row, col};
            result.set(map_position_under_symmetry(symmetry, from, 8), board.at(from));
        }
    }
    return result;
}

/*
{
  "責務": {
    "inverted": "盤面の黒と白を入れ替える（色反転の検査用）"
  },
  "引数": { "board": "反転する盤面（8x8）" },
  "戻り値": { "Board": "色を入れ替えた盤面" },
  "副作用": "なし"
}
*/
Board inverted(const Board& board) {
    Board result(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            const Position p{row, col};
            Cell cell = board.at(p);
            if (cell == Cell::Black) {
                cell = Cell::White;
            } else if (cell == Cell::White) {
                cell = Cell::Black;
            }
            result.set(p, cell);
        }
    }
    return result;
}

/*
{
  "責務": {
    "fixtures": "固定の評価 fixture の corpus を返す（分類ごとに 1 局面以上）"
  },
  "処理": [
    "標準の開始局面、X 打ち、C 打ち、相手の pass 圧力、隅取りの局面を並べる",
    "各局面は手で数えられる小さな形にし、期待値の根拠を置きやすくする"
  ],
  "戻り値": { "vector<Fixture>": "固定 fixture の一覧" },
  "副作用": "なし"
}
*/
std::vector<Fixture> fixtures() {
    return {
        {"standard_opening", "mobility / frontier",
         {"........", "........", "........", "...WB...", "...BW...", "........", "........", "........"},
         Player::Black},
        {"x_square_corner_empty", "X/C context / forced pressure",
         {".W......", "........", "..W.....", "...B....", "........", "........", "........", "........"},
         Player::Black},
        {"c_square_corner_empty", "X/C context / edge structure",
         {"........", "..W.....", "...W....", "....B...", "........", "........", "........", "........"},
         Player::Black},
        {"x_square_opponent_passes", "forced pass",
         {"........", "..WB....", "........", "........", "........", "........", "........", "........"},
         Player::Black},
        {"corner_grab", "corner access / stable",
         {".WB.....", "........", "........", "........", "........", "........", "........", "........"},
         Player::Black},
        {"potential_mobility_line", "potential mobility / frontier",
         {"........", "........", "........", "..BWW...", "........", "........", "........", "........"},
         Player::Black},
        {"late_disc_difference_multiflip", "late disc difference / interaction (flip_cost)",
         {"........", "........", "........", "..BWWWW.", "........", "........", "........", "W......."},
         Player::Black},
    };
}

/*
{
  "責務": {
    "same_features": "2 つの候補の raw feature が全て一致することを確かめる"
  },
  "引数": {
    "lhs": "比較する候補",
    "rhs": "比較する候補"
  },
  "戻り値": { "bool": "全 feature が一致する時 true" },
  "副作用": "なし"
}
*/
bool same_features(const CandidateFeatures& lhs, const CandidateFeatures& rhs) {
    if (lhs.flipped_count != rhs.flipped_count ||
        lhs.openness_unique_post != rhs.openness_unique_post ||
        lhs.is_zero_openness != rhs.is_zero_openness ||
        lhs.opp_mobility != rhs.opp_mobility ||
        lhs.own_potential_mobility != rhs.own_potential_mobility ||
        lhs.opp_potential_mobility != rhs.opp_potential_mobility ||
        lhs.potential_delta != rhs.potential_delta ||
        lhs.own_frontier != rhs.own_frontier ||
        lhs.opp_frontier != rhs.opp_frontier ||
        lhs.frontier_delta != rhs.frontier_delta ||
        lhs.corner_gain != rhs.corner_gain ||
        lhs.opponent_corner_count != rhs.opponent_corner_count ||
        lhs.corner_concession != rhs.corner_concession ||
        lhs.unsafe_x != rhs.unsafe_x ||
        lhs.unsafe_c != rhs.unsafe_c ||
        lhs.safe_edge != rhs.safe_edge ||
        lhs.stable_delta != rhs.stable_delta ||
        lhs.forced_pressure != rhs.forced_pressure ||
        lhs.disc_gain != rhs.disc_gain ||
        lhs.disc_difference != rhs.disc_difference) {
        return false;
    }
    return lhs.opp_best_openness == rhs.opp_best_openness;
}

/*
{
  "責務": {
    "near": "2 つの浮動小数の差が許容誤差以内かを返す（寄与と mid_score の比較用）"
  },
  "引数": {
    "lhs": "比較する値",
    "rhs": "比較する値"
  },
  "戻り値": { "bool": "差の絶対値が 1e-9 以下なら true" },
  "副作用": "なし"
}
*/
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) <= 1e-9;
}

/*
{
  "責務": {
    "require_throws": "関数が指定の例外を投げることを確かめる"
  },
  "引数": { "action": "例外を投げることを期待する処理" },
  "副作用": "例外を捕捉する",
  "エラー": { "テスト失敗": "指定の例外が投げられなかった時" }
}
*/
template <typename Exception>
void require_throws(const std::function<void()>& action) {
    bool threw = false;
    try {
        action();
    } catch (const Exception&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

/*
{
  "責務": {
    "find_candidate": "評価結果から指定の位置の候補を探す"
  },
  "引数": {
    "list": "探す評価結果の列",
    "move": "探す候補手の位置"
  },
  "戻り値": { "CandidateEvaluation": "見つかった候補への参照" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "候補が見つからない時" }
}
*/
const CandidateEvaluation& find_candidate(const std::vector<CandidateEvaluation>& list, Position move) {
    for (const auto& candidate : list) {
        if (candidate.features.move == move) {
            return candidate;
        }
    }
    throw std::runtime_error("candidate not found");
}

/*
{
  "責務": {
    "test_fixture_golden_values": "固定 fixture の手で確かめた raw feature と mid_score が既定の設定で変わらないことを確かめる"
  },
  "処理": [
    "標準の開始局面では、各手の解放度が 4・相手の合法手が 3 であることを確かめる",
    "X 打ちの fixture では、隣接隅が空の X 石が 1 つで、相手の合法手が 1 手（強制圧力）であることを確かめる",
    "C 打ちの fixture では、隣接隅が空の C 石が 1 つであることを確かめる",
    "相手の合法手が 0 の fixture では、pass 圧力の寄与が既定の 6.0 になることを確かめる",
    "隅取りの fixture では、隅の取得と安定石が 1 つずつ増えることを確かめる",
    "mid_score は固定の期待値（既定の weight の結果）と一致すること"
  ],
  "副作用": "なし",
  "エラー": { "テスト失敗": "期待値と一致しない時" }
}
*/
void test_fixture_golden_values() {
    const auto all = fixtures();

    // 標準の開始局面（黒が先手）
    {
        const auto& f = all[0];
        const auto list = evaluate_midgame(board_from_rows(f.rows), f.side, MidgameConfig{});
        KADOKA_REQUIRE(list.size() == 4);
        for (const auto& candidate : list) {
            KADOKA_REQUIRE(candidate.features.openness_unique_post == 4);
            KADOKA_REQUIRE(candidate.features.opp_mobility == 3);
            KADOKA_REQUIRE(!candidate.features.forced_pressure);
        }
        const auto& move = find_candidate(list, Position{2, 3});
        KADOKA_REQUIRE(move.features.flipped_count == 1);
        KADOKA_REQUIRE(move.features.potential_delta == -8);
        KADOKA_REQUIRE(move.features.frontier_delta == 2);
        KADOKA_REQUIRE(near(move.mid_score, -10.9));
    }

    // X 打ち: 隅が空のままで、相手の合法手が 1 手（強制圧力）
    {
        const auto& f = all[1];
        const auto list = evaluate_midgame(board_from_rows(f.rows), f.side, MidgameConfig{});
        KADOKA_REQUIRE(list.size() == 1);
        const auto& move = list.front();
        KADOKA_REQUIRE(move.features.move == (Position{1, 1}));
        KADOKA_REQUIRE(move.features.unsafe_x == 1);
        KADOKA_REQUIRE(move.features.opp_mobility == 1);
        KADOKA_REQUIRE(move.features.forced_pressure);
        KADOKA_REQUIRE(near(move.contributions.x_risk, -6.0));
        KADOKA_REQUIRE(near(move.contributions.forced_pressure, 1.0));
        KADOKA_REQUIRE(near(move.contributions.pass_pressure, 0.0));
        KADOKA_REQUIRE(near(move.mid_score, -16.4));
    }

    // C 打ち: 隣接隅が空の C 石が 1 つ。相手の合法手 0 で pass 圧力
    {
        const auto& f = all[2];
        const auto list = evaluate_midgame(board_from_rows(f.rows), f.side, MidgameConfig{});
        KADOKA_REQUIRE(list.size() == 1);
        const auto& move = list.front();
        KADOKA_REQUIRE(move.features.move == (Position{0, 1}));
        KADOKA_REQUIRE(move.features.unsafe_c == 1);
        KADOKA_REQUIRE(move.features.opp_mobility == 0);
        KADOKA_REQUIRE(near(move.contributions.c_risk, -3.0));
        KADOKA_REQUIRE(near(move.contributions.pass_pressure, 6.0));
        KADOKA_REQUIRE(near(move.mid_score, -17.6));
    }

    // 相手の合法手 0（X 打ちの pass 圧力）
    {
        const auto& f = all[3];
        const auto list = evaluate_midgame(board_from_rows(f.rows), f.side, MidgameConfig{});
        KADOKA_REQUIRE(list.size() == 1);
        const auto& move = list.front();
        KADOKA_REQUIRE(move.features.opp_mobility == 0);
        KADOKA_REQUIRE(!move.features.forced_pressure);
        KADOKA_REQUIRE(near(move.contributions.pass_pressure, 6.0));
        KADOKA_REQUIRE(near(move.mid_score, -13.4));
    }

    // 隅取り: 隅の取得と安定石が 1 つずつ増える
    {
        const auto& f = all[4];
        const auto list = evaluate_midgame(board_from_rows(f.rows), f.side, MidgameConfig{});
        KADOKA_REQUIRE(list.size() == 1);
        const auto& move = list.front();
        KADOKA_REQUIRE(move.features.move == (Position{0, 0}));
        KADOKA_REQUIRE(move.features.corner_gain == 1);
        KADOKA_REQUIRE(move.features.stable_delta == 1);
        KADOKA_REQUIRE(near(move.contributions.corner, 8.0));
        KADOKA_REQUIRE(near(move.contributions.stable, 0.5));
    }
}

/*
{
  "責務": {
    "test_symmetry_equivalence": "D4 の 8 通りの対称変換で、盤面と候補手を同時に写すと raw feature と mid_score が一致することを確かめる（rotation / reflection の等価性）"
  },
  "処理": [
    "各 fixture について、8 通りの対称変換を適用した盤面と手番を作る",
    "元の候補手の位置を同じ変換で写した手と、同じ feature・同じ mid_score になることを確かめる"
  ],
  "副作用": "なし",
  "エラー": { "テスト失敗": "対称変換で feature または mid_score が変わった時" }
}
*/
void test_symmetry_equivalence() {
    const std::vector<BoardSymmetry> symmetries{
        BoardSymmetry::Identity,       BoardSymmetry::Rotate90,       BoardSymmetry::Rotate180,
        BoardSymmetry::Rotate270,      BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical,
        BoardSymmetry::Transpose,      BoardSymmetry::AntiTranspose,
    };
    for (const auto& f : fixtures()) {
        const Board base = board_from_rows(f.rows);
        const auto base_list = evaluate_midgame(base, f.side, MidgameConfig{});
        for (const auto symmetry : symmetries) {
            const Board moved = transformed(base, symmetry);
            const auto list = evaluate_midgame(moved, f.side, MidgameConfig{});
            KADOKA_REQUIRE(list.size() == base_list.size());
            for (const auto& original : base_list) {
                const Position target = map_position_under_symmetry(symmetry, original.features.move, 8);
                const auto& candidate = find_candidate(list, target);
                KADOKA_REQUIRE(same_features(original.features, candidate.features));
                KADOKA_REQUIRE(near(original.mid_score, candidate.mid_score));
            }
        }
    }
}

/*
{
  "責務": {
    "test_color_inversion_keeps_score": "盤面の色と手番を同時に入れ替えると、同じ位置の候補の mid_score と raw feature が一致することを確かめる"
  },
  "処理": [
    "各 fixture の盤面の黒と白を入れ替え、手番も相手に変える",
    "同じ位置の候補が、同じ feature と同じ mid_score を持つことを確かめる",
    "評価は手番側から見た値なので、符号は変わらない（符号反転ではなく同値）"
  ],
  "副作用": "なし",
  "エラー": { "テスト失敗": "色と手番の反転で値が変わった時" }
}
*/
void test_color_inversion_keeps_score() {
    for (const auto& f : fixtures()) {
        const Board base = board_from_rows(f.rows);
        const auto base_list = evaluate_midgame(base, f.side, MidgameConfig{});
        const auto list = evaluate_midgame(inverted(base), opponent(f.side), MidgameConfig{});
        KADOKA_REQUIRE(list.size() == base_list.size());
        for (const auto& original : base_list) {
            const auto& candidate = find_candidate(list, original.features.move);
            KADOKA_REQUIRE(same_features(original.features, candidate.features));
            KADOKA_REQUIRE(near(original.mid_score, candidate.mid_score));
        }
    }
}

/*
{
  "責務": {
    "test_component_isolation": "1 つの weight を 0 にした時、対象の寄与だけが消え、他の寄与と raw feature は変わらないことを確かめる"
  },
  "処理": [
    "16 個の weight を順に 0 にした設定を作る",
    "対象の寄与だけが 0 になり、他の寄与は元と一致することを確かめる",
    "mid_score は元の値から対象の寄与を引いた値と一致することを確かめる"
  ],
  "副作用": "なし",
  "エラー": { "テスト失敗": "weight の変更が他の寄与や raw feature に波及した時" }
}
*/
void test_component_isolation() {
    // weight と寄与の対応（同じ名前の feature 同士）
    const std::vector<std::pair<double MidgameWeights::*, double CandidateContributions::*>> components{
        {&MidgameWeights::openness, &CandidateContributions::openness},
        {&MidgameWeights::opp_mobility, &CandidateContributions::opp_mobility},
        {&MidgameWeights::pass_pressure, &CandidateContributions::pass_pressure},
        {&MidgameWeights::reply_openness, &CandidateContributions::reply_openness},
        {&MidgameWeights::potential, &CandidateContributions::potential},
        {&MidgameWeights::frontier, &CandidateContributions::frontier},
        {&MidgameWeights::corner, &CandidateContributions::corner},
        {&MidgameWeights::corner_concession, &CandidateContributions::corner_concession},
        {&MidgameWeights::x_risk, &CandidateContributions::x_risk},
        {&MidgameWeights::c_risk, &CandidateContributions::c_risk},
        {&MidgameWeights::edge, &CandidateContributions::edge},
        {&MidgameWeights::stable, &CandidateContributions::stable},
        {&MidgameWeights::forced_pressure, &CandidateContributions::forced_pressure},
        {&MidgameWeights::quiet, &CandidateContributions::quiet},
        {&MidgameWeights::disc_gain, &CandidateContributions::disc_gain},
        {&MidgameWeights::disc_difference, &CandidateContributions::disc_difference},
    };

    const auto all = fixtures();
    for (const auto& f : all) {
        const Board board = board_from_rows(f.rows);
        const auto base_list = evaluate_midgame(board, f.side, MidgameConfig{});
        for (const auto& [weight, contribution] : components) {
            MidgameConfig config{};
            config.weights.*weight = 0.0;
            const auto list = evaluate_midgame(board, f.side, config);
            KADOKA_REQUIRE(list.size() == base_list.size());
            for (const auto& original : base_list) {
                const auto& changed = find_candidate(list, original.features.move);
                KADOKA_REQUIRE(same_features(original.features, changed.features));
                KADOKA_REQUIRE(near(changed.contributions.*contribution, 0.0));
                KADOKA_REQUIRE(near(changed.mid_score, original.mid_score - original.contributions.*contribution));
                // 対象以外の寄与は変わらない
                for (const auto& entry : components) {
                    const auto other = entry.second;
                    if (other == contribution) {
                        continue;
                    }
                    KADOKA_REQUIRE(near(changed.contributions.*other, original.contributions.*other));
                }
            }
        }
    }
}

/*
{
  "責務": {
    "test_sum_and_determinism": "寄与の合計が mid_score と一致し、同じ入力を繰り返しても結果が同一であることを確かめる"
  },
  "処理": [
    "各 fixture の全候補について、寄与の合計と mid_score を比べる",
    "同じ入力を 3 回評価し、mid_score と raw feature が完全に一致することを確かめる",
    "mid_score が有限であることを確かめる"
  ],
  "副作用": "なし",
  "エラー": { "テスト失敗": "合計が一致しない時、結果が変わる時、有限でない時" }
}
*/
void test_sum_and_determinism() {
    for (const auto& f : fixtures()) {
        const Board board = board_from_rows(f.rows);
        const auto first = evaluate_midgame(board, f.side, MidgameConfig{});
        for (const auto& candidate : first) {
            KADOKA_REQUIRE(near(candidate.contributions.total(), candidate.mid_score));
            KADOKA_REQUIRE(std::isfinite(candidate.mid_score));
        }
        for (int repeat = 0; repeat < 2; ++repeat) {
            const auto again = evaluate_midgame(board, f.side, MidgameConfig{});
            KADOKA_REQUIRE(again.size() == first.size());
            for (std::size_t i = 0; i < first.size(); ++i) {
                KADOKA_REQUIRE(again[i].mid_score == first[i].mid_score);
                KADOKA_REQUIRE(same_features(again[i].features, first[i].features));
            }
        }
    }
}

/*
{
  "責務": {
    "test_mobility_boundaries": "相手の合法手数の境界（0・1・2 以上）で、pass 圧力と強制圧力のフラグが切り替わることを確かめる"
  },
  "処理": [
    "相手の合法手が 0 の局面では pass 圧力だけが立つ",
    "相手の合法手が 1 の局面では強制圧力だけが立つ",
    "相手の合法手が 2 以上の局面（標準の開始局面）では、どちらも立たない"
  ],
  "副作用": "なし",
  "エラー": { "テスト失敗": "境界でフラグが切り替わらない時" }
}
*/
void test_mobility_boundaries() {
    const auto all = fixtures();
    const auto start = evaluate_midgame(board_from_rows(all[0].rows), all[0].side, MidgameConfig{});
    for (const auto& candidate : start) {
        KADOKA_REQUIRE(candidate.features.opp_mobility >= 2);
        KADOKA_REQUIRE(!candidate.features.forced_pressure);
        KADOKA_REQUIRE(candidate.contributions.pass_pressure == 0.0);
    }
    const auto one = evaluate_midgame(board_from_rows(all[1].rows), all[1].side, MidgameConfig{});
    KADOKA_REQUIRE(one.size() == 1);
    KADOKA_REQUIRE(one.front().features.opp_mobility == 1);
    KADOKA_REQUIRE(one.front().contributions.forced_pressure == 1.0);
    KADOKA_REQUIRE(one.front().contributions.pass_pressure == 0.0);
    const auto zero = evaluate_midgame(board_from_rows(all[2].rows), all[2].side, MidgameConfig{});
    KADOKA_REQUIRE(zero.size() == 1);
    KADOKA_REQUIRE(zero.front().features.opp_mobility == 0);
    KADOKA_REQUIRE(zero.front().contributions.forced_pressure == 0.0);
    KADOKA_REQUIRE(zero.front().contributions.pass_pressure == 6.0);
}

/*
{
  "責務": {
    "test_no_legal_move_boundary": "手番側に合法手が無い局面（盤が埋まった終盤の境界）では、空の結果を返すことを確かめる"
  },
  "処理": [
    "全マスが黒の盤面を作る",
    "評価結果が空であることを確かめる"
  ],
  "副作用": "なし",
  "エラー": { "テスト失敗": "合法手が無いのに候補が返る時" }
}
*/
void test_no_legal_move_boundary() {
    Board full(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            full.set(Position{row, col}, Cell::Black);
        }
    }
    KADOKA_REQUIRE(evaluate_midgame(full, Player::Black, MidgameConfig{}).empty());
}

/*
{
  "責務": {
    "test_board_size_scope": "中盤評価は 8x8 だけを扱い、6x6 と 10x10 の盤面は例外で拒否されることを確かめる（fail closed）"
  },
  "処理": [
    "6x6 と 10x10 の盤面で候補を評価し、std::invalid_argument になることを確かめる"
  ],
  "副作用": "なし",
  "エラー": { "テスト失敗": "8x8 以外の盤面が評価されてしまった時" }
}
*/
void test_board_size_scope() {
    for (const std::size_t size : {std::size_t{6}, std::size_t{10}}) {
        Board board(size);
        require_throws<std::invalid_argument>([&] {
            static_cast<void>(evaluate_midgame_candidate(board, Player::Black, Position{0, 0}, MidgameConfig{}));
        });
    }
}

/*
{
  "責務": {
    "test_played_game_corpus": "固定の手順（各手で最初の合法手）で標準の開始局面から進めた対局の各局面で、寄与の合計・対称性・色の反転・成分の分離が成り立つことを確かめる"
  },
  "処理": [
    "標準の開始局面から、各手番で最初の合法手を打つ（合法手が無い側は pass）",
    "最大 40 手まで進め、各局面で全候補の寄与合計・有限性を確かめる",
    "最初の候補について、対称変換 Rotate90 と色の反転、成分の分離を確かめる"
  ],
  "副作用": "なし",
  "エラー": { "テスト失敗": "対局の途中の局面で不変条件が破れた時" }
}
*/
void test_played_game_corpus() {
    Board board = board_from_rows(fixtures().front().rows);
    Player side = Player::Black;
    for (int ply = 0; ply < 40; ++ply) {
        const auto moves = rules::legal_moves(board, side);
        if (moves.empty()) {
            const Player other = opponent(side);
            if (rules::legal_moves(board, other).empty()) {
                break;
            }
            side = other;
            continue;
        }
        const auto list = evaluate_midgame(board, side, MidgameConfig{});
        KADOKA_REQUIRE(list.size() == moves.size());
        for (const auto& candidate : list) {
            KADOKA_REQUIRE(std::isfinite(candidate.mid_score));
            KADOKA_REQUIRE(near(candidate.contributions.total(), candidate.mid_score));
        }
        const auto& first = list.front();
        const auto rotated = evaluate_midgame(transformed(board, BoardSymmetry::Rotate90), side, MidgameConfig{});
        KADOKA_REQUIRE(near(
            find_candidate(rotated, map_position_under_symmetry(BoardSymmetry::Rotate90, first.features.move, 8))
                .mid_score,
            first.mid_score));
        const auto inverted_list = evaluate_midgame(inverted(board), opponent(side), MidgameConfig{});
        KADOKA_REQUIRE(near(find_candidate(inverted_list, first.features.move).mid_score, first.mid_score));

        // 進める手は最初の合法手（決定的）
        const auto flips = rules::flips_for_move(board, moves.front(), side);
        board.set(moves.front(), to_cell(side));
        for (const auto& flip : flips) {
            board.set(flip, to_cell(side));
        }
        side = opponent(side);
    }
}

/*
{
  "責務": {
    "test_potential_and_interaction_golden": "潜在 mobility・frontier・後半の石差と、交互作用（flip_cost・露出）の raw feature が手で求めた値と一致することを確かめる"
  },
  "処理": [
    "潜在 mobility の fixture（黒 1 手・白 2 石を 1 直線で返す）では、潜在 mobility の値・frontier の増加・寄与を確かめる",
    "多返しの fixture（白 4 石を返す）では、石差・露出・flip_cost と正規化した frontier の差を確かめる"
  ],
  "副作用": "なし",
  "エラー": { "テスト失敗": "手で求めた値と一致しない時" }
}
*/
void test_potential_and_interaction_golden() {
    const auto all = fixtures();
    // 潜在 mobility: 黒の合法手は (3,5) の 1 手だけ。白 2 石を返し、白が 0 石になる
    {
        const auto& f = all[5];
        const auto list = evaluate_midgame(board_from_rows(f.rows), f.side, MidgameConfig{});
        KADOKA_REQUIRE(list.size() == 1);
        const auto& candidate = list.front();
        KADOKA_REQUIRE(candidate.features.move == (Position{3, 5}));
        KADOKA_REQUIRE(candidate.features.flipped_count == 2);
        KADOKA_REQUIRE(candidate.features.opp_mobility == 0);
        // 白の石が無いので自分の潜在は 0。黒 4 石に接する空きは、行 2・4 の列 1〜6 の 12 マスと (3,1)(3,6) の 2 マス
        KADOKA_REQUIRE(candidate.features.own_potential_mobility == 0);
        KADOKA_REQUIRE(candidate.features.opp_potential_mobility == 14);
        KADOKA_REQUIRE(candidate.features.potential_delta == -14);
        KADOKA_REQUIRE(candidate.features.own_frontier == 4);
        KADOKA_REQUIRE(candidate.features.own_frontier_before == 1);
        KADOKA_REQUIRE(candidate.features.frontier_delta == 3);
        KADOKA_REQUIRE(candidate.features.exposed_new == 3);
        KADOKA_REQUIRE(near(candidate.contributions.potential, MidgameConfig{}.weights.potential * -14.0));
        KADOKA_REQUIRE(near(candidate.contributions.total(), candidate.mid_score));
    }
    // 多返し: 黒の合法手は (3,7) の 1 手。白 4 石を返し、白は (7,0) の 1 石だけになる（後半の石差 6 - 1 = 5）
    {
        const auto& f = all[6];
        const auto list = evaluate_midgame(board_from_rows(f.rows), f.side, MidgameConfig{});
        KADOKA_REQUIRE(list.size() == 1);
        const auto& candidate = list.front();
        const auto& features = candidate.features;
        KADOKA_REQUIRE(features.move == (Position{3, 7}));
        KADOKA_REQUIRE(features.flipped_count == 4);
        KADOKA_REQUIRE(features.disc_gain == 4);
        KADOKA_REQUIRE(features.disc_difference == 5);
        KADOKA_REQUIRE(features.opp_mobility == 0);
        // 白 (7,0) に接する空きは 3 マス、黒 6 石に接する空きは行 2・4 の列 1〜7 の 14 マスと (3,1) の 1 マス
        KADOKA_REQUIRE(features.own_potential_mobility == 3);
        KADOKA_REQUIRE(features.opp_potential_mobility == 15);
        KADOKA_REQUIRE(features.potential_delta == -12);
        KADOKA_REQUIRE(features.own_frontier == 6);
        KADOKA_REQUIRE(features.opp_frontier == 1);
        KADOKA_REQUIRE(features.frontier_delta == 5);
        // frontier の差は (6 - 1) / (6 + 1)
        KADOKA_REQUIRE(near(features.frontier_normalized_difference, 5.0 / 7.0));
        // 新規露出は返した 4 石と置いた 1 石の 5 個。板面積は 8x8 = 64
        KADOKA_REQUIRE(features.board_area == 64);
        KADOKA_REQUIRE(features.exposed_new == 5);
        KADOKA_REQUIRE(near(features.exposure_normalized, 5.0 / 64.0));
        // 交互作用: 返し数 × 露出 / 板面積 = 4 × 5 / 64
        KADOKA_REQUIRE(near(features.flip_cost, 20.0 / 64.0));
        KADOKA_REQUIRE(near(candidate.contributions.total(), candidate.mid_score));
    }
}

/*
{
  "責務": {
    "test_region_parity_fixture": "空き領域の偶奇の fixture（奇数の 3 マス領域と偶数の 2 マス領域）で、領域の数・大きさ・所属を手で数えた値と一致することを確かめる"
  },
  "処理": [
    "盤面の上端に 3 マスの空き領域、右下に 2 マスの空き領域を作る（互いに隣接しない）",
    "奇数領域と偶数領域がそれぞれ 1 つ、大きさの列が {2, 3} になることを確かめる",
    "空きマスの所属が領域ごとに一致し、石の上は所属なし（負の id）になることを確かめる"
  ],
  "副作用": "なし",
  "エラー": { "テスト失敗": "領域の数・偶奇・大きさ・所属が手で数えた値と一致しない時" }
}
*/
void test_region_parity_fixture() {
    const std::array<std::string, 8> rows{
        "...WWWWW", "WWWWWWWW", "BBBBBBBB", "BBBBBBBB", "BBBBBBBB", "BBBBBBBB", "BBBBBB..", "BBBBBBBB",
    };
    const Board board = board_from_rows(rows);
    const auto map = region::decompose_empty_regions(board);
    KADOKA_REQUIRE(region::count_regions_by_parity(map, region::RegionParity::Odd) == 1);
    KADOKA_REQUIRE(region::count_regions_by_parity(map, region::RegionParity::Even) == 1);
    KADOKA_REQUIRE((region::sorted_region_sizes(map) == std::vector<std::size_t>{2, 3}));
    const int odd_id = region::region_id_at(map, Position{0, 0});
    KADOKA_REQUIRE(odd_id >= 0);
    KADOKA_REQUIRE(region::region_id_at(map, Position{0, 2}) == odd_id);
    const int even_id = region::region_id_at(map, Position{6, 6});
    KADOKA_REQUIRE(even_id >= 0);
    KADOKA_REQUIRE(even_id != odd_id);
    KADOKA_REQUIRE(region::region_id_at(map, Position{6, 7}) == even_id);
    // 石の上は空き領域に属さない
    KADOKA_REQUIRE(region::region_id_at(map, Position{2, 2}) < 0);
}

/*
{
  "責務": {
    "test_phase_boundary_blend": "中盤から終盤への境界（空きマス 18・14・10・6）で、評価 weight が連続に変わり、境界の両側で正しい値と代表 phase になることを確かめる"
  },
  "処理": [
    "既定の phase profile で、空きマス 4 ～ 60 の全てについて weight の合計が 1 で各 weight が 0 以上 1 以下であることを確かめる",
    "隣り合う空きマスの間で、各 weight の変化が smoothstep の最大傾き（1.5 / 区間幅 4）以下であることを確かめる（連続性）",
    "境界の両側（18/17、15/14、10/9、7/6 など）の weight を、手で求めた値と比べる",
    "境界の両側の代表 phase（MIDGAME・PARITY・LATE）を確かめる"
  ],
  "副作用": "なし",
  "エラー": { "テスト失敗": "合計が 1 にならない時、変化が急な時、境界の値や代表 phase が違う時" }
}
*/
void test_phase_boundary_blend() {
    const phase::PhaseProfileConfig profile{};
    const auto decision_at = [&profile](int empties) {
        phase::PhaseInput input{};
        input.empty_count = static_cast<std::size_t>(empties);
        input.ply = static_cast<std::size_t>(phase::kMaxPly - static_cast<std::size_t>(empties));
        input.book_enabled = false;
        return phase::detect_phase(input, profile);
    };
    // smoothstep の最大傾きは 1.5（区間幅は parity・late とも 4 空き）。1 空きあたりの変化はこれ以下
    const double max_step = 1.5 / 4.0 + 1e-9;
    for (int empties = 4; empties <= 60; ++empties) {
        const auto blend = decision_at(empties).blend;
        KADOKA_REQUIRE(near(blend.opening_weight + blend.midgame_weight + blend.parity_weight + blend.late_weight, 1.0));
        for (const double weight : {blend.midgame_weight, blend.parity_weight, blend.late_weight}) {
            KADOKA_REQUIRE(weight >= 0.0 && weight <= 1.0);
        }
        KADOKA_REQUIRE(near(blend.opening_weight, 0.0));
    }
    for (int empties = 4; empties < 60; ++empties) {
        const auto lower = decision_at(empties).blend;
        const auto upper = decision_at(empties + 1).blend;
        KADOKA_REQUIRE(std::fabs(lower.midgame_weight - upper.midgame_weight) <= max_step);
        KADOKA_REQUIRE(std::fabs(lower.parity_weight - upper.parity_weight) <= max_step);
        KADOKA_REQUIRE(std::fabs(lower.late_weight - upper.late_weight) <= max_step);
    }
    // 境界の両側の値（手で求めた値）
    struct Expected {
        int empties;
        double midgame;
        double parity;
        double late;
    };
    const std::vector<Expected> expected{
        {19, 1.0, 0.0, 0.0},
        {18, 1.0, 0.0, 0.0},
        {17, 0.84375, 0.15625, 0.0},
        {15, 0.15625, 0.84375, 0.0},
        {14, 0.0, 1.0, 0.0},
        {10, 0.0, 1.0, 0.0},
        {9, 0.0, 0.84375, 0.15625},
        {7, 0.0, 0.15625, 0.84375},
        {6, 0.0, 0.0, 1.0},
        {5, 0.0, 0.0, 1.0},
    };
    for (const auto& row : expected) {
        const auto blend = decision_at(row.empties).blend;
        KADOKA_REQUIRE(near(blend.midgame_weight, row.midgame));
        KADOKA_REQUIRE(near(blend.parity_weight, row.parity));
        KADOKA_REQUIRE(near(blend.late_weight, row.late));
    }
    // 代表 phase: 中盤の側は MIDGAME、parity が勝つ区間は PARITY、late が勝つ区間は LATE
    KADOKA_REQUIRE(decision_at(19).primary == phase::LogicalPhase::Midgame);
    KADOKA_REQUIRE(decision_at(18).primary == phase::LogicalPhase::Midgame);
    KADOKA_REQUIRE(decision_at(13).primary == phase::LogicalPhase::Parity);
    KADOKA_REQUIRE(decision_at(9).primary == phase::LogicalPhase::Parity);
    KADOKA_REQUIRE(decision_at(7).primary == phase::LogicalPhase::Late);
    KADOKA_REQUIRE(decision_at(5).primary == phase::LogicalPhase::Late);
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"fixture_golden_values", test_fixture_golden_values},
        {"symmetry_equivalence", test_symmetry_equivalence},
        {"color_inversion_keeps_score", test_color_inversion_keeps_score},
        {"component_isolation", test_component_isolation},
        {"sum_and_determinism", test_sum_and_determinism},
        {"mobility_boundaries", test_mobility_boundaries},
        {"no_legal_move_boundary", test_no_legal_move_boundary},
        {"board_size_scope", test_board_size_scope},
        {"played_game_corpus", test_played_game_corpus},
        {"potential_and_interaction_golden", test_potential_and_interaction_golden},
        {"region_parity_fixture", test_region_parity_fixture},
        {"phase_boundary_blend", test_phase_boundary_blend},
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
