#include "misere/features.hpp"

#include <cstddef>

#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::misere {
namespace {

// 片側の盤面上の指標（差分の材料）
struct SideCounts {
    double discs{};
    double mobility{};
    double frontier{};
    double corners{};
    double xc{};
    double edges{};
    double forced_pass{};
};

/*
{
  "責務": { "is_corner": "盤面の (row, col) が 4 隅のいずれかかを判定する" },
  "引数": { "n": "盤面の一辺", "r": "行", "c": "列" },
  "戻り値": { "bool": "隅なら真" }
}
*/
bool is_corner(std::size_t n, std::size_t r, std::size_t c) noexcept {
    return (r == 0 || r == n - 1) && (c == 0 || c == n - 1);
}

/*
{
  "責務": { "is_x_or_c": "隅に隣接する X（斜め）・C（辺上）マスかを判定する" },
  "処理": [
    "X: 両座標とも隅から1マス内側（斜め隣）",
    "C: 辺上で、隅から1マス隣（隅の一つ手前）",
    "隅そのものは含めない"
  ],
  "引数": { "n": "盤面の一辺", "r": "行", "c": "列" },
  "戻り値": { "bool": "X または C なら真" }
}
*/
bool is_x_or_c(std::size_t n, std::size_t r, std::size_t c) noexcept {
    if (is_corner(n, r, c)) return false;
    const bool r_inner = r == 1 || r + 2 == n;   // 隅の一つ内側の行
    const bool c_inner = c == 1 || c + 2 == n;   // 隅の一つ内側の列
    const bool r_edge = r == 0 || r == n - 1;
    const bool c_edge = c == 0 || c == n - 1;
    const bool x_square = r_inner && c_inner;
    const bool c_square = (r_edge && c_inner) || (c_edge && r_inner);
    return x_square || c_square;
}

/*
{
  "責務": { "count_side": "指定側の石・着手可能数・フロンティア・角・X/C・辺・強制パス数を数える" },
  "処理": [
    "石を種類ごと（角・X/C・辺・その他）に数え、空きに接する石をフロンティアとする",
    "合法手を数え、適用後に相手の合法手が無くなる手を強制パスとして数える"
  ],
  "引数": {
    "board": "数える盤面（変更しない）",
    "side": "数える側"
  },
  "戻り値": { "SideCounts": "側ごとの指標" }
}
*/
SideCounts count_side(const Board& board, Player side) {
    SideCounts counts;
    const std::size_t n = board.size();
    const Cell own = to_cell(side);
    const Player other = opponent(side);

    for (std::size_t r = 0; r < n; ++r) {
        for (std::size_t c = 0; c < n; ++c) {
            const Position p{r, c};
            if (board.at(p) != own) continue;
            counts.discs += 1.0;
            if (is_corner(n, r, c)) {
                counts.corners += 1.0;
            } else if (is_x_or_c(n, r, c)) {
                counts.xc += 1.0;
            } else if (r == 0 || r == n - 1 || c == 0 || c == n - 1) {
                counts.edges += 1.0;
            }
            // 隣に空きマスがあれば、フロンティア（相手に手を与える石）
            const int dirs[8][2] = {{-1, -1}, {-1, 0}, {-1, 1}, {0, -1}, {0, 1}, {1, -1}, {1, 0}, {1, 1}};
            for (const auto& d : dirs) {
                const long nr = static_cast<long>(r) + d[0];
                const long nc = static_cast<long>(c) + d[1];
                if (nr < 0 || nc < 0 || nr >= static_cast<long>(n) || nc >= static_cast<long>(n)) continue;
                if (board.at(Position{static_cast<std::size_t>(nr), static_cast<std::size_t>(nc)}) == Cell::Empty) {
                    counts.frontier += 1.0;
                    break;
                }
            }
        }
    }

    const auto moves = rules::legal_moves(board, side);
    counts.mobility = static_cast<double>(moves.size());
    for (const Position move : moves) {
        Board after = board;
        rules::apply_move(after, move, side);
        // 相手に合法手が無くなる（強制パス）手を数える
        if (!rules::has_legal_move(after, other)) {
            counts.forced_pass += 1.0;
        }
    }
    return counts;
}

}  // namespace

/*
{
  "責務": { "phase_index": "空きマス数から局面の段階（0=序盤, 1=中盤, 2=終盤）を決める" },
  "処理": [
    "空きマスの割合が半分以上なら序盤",
    "空きマスの割合が四分の一以上なら中盤",
    "それ未満なら終盤"
  ],
  "引数": { "board": "判定する盤面" },
  "戻り値": { "size_t": "段階の番号（0 以上 kPhaseCount 未満）" }
}
*/
std::size_t phase_index(const Board& board) noexcept {
    const std::size_t total = board.size() * board.size();
    const std::size_t empties = total - board.count(Cell::Black) - board.count(Cell::White);
    // 整数比較で割合を判定する（浮動小数点の丸めを避ける）
    if (empties * 2 >= total) return 0;
    if (empties * 4 >= total) return 1;
    return 2;
}

/*
{
  "責務": { "extract_features": "盤面から、指定した側視点の負けオセロ特徴量を抽出する" },
  "処理": [
    "両側の指標を数え、自分 − 相手の差分にする",
    "強制パス差は、各側の着手のうち相手に合法手が無くなる手の数の差とする"
  ],
  "引数": {
    "board": "評価する盤面",
    "side": "評価する側（この側に有利な値を正とする）"
  },
  "戻り値": { "FeatureVector": "抽出した特徴量" }
}
*/
FeatureVector extract_features(const Board& board, Player side) {
    const SideCounts own = count_side(board, side);
    const SideCounts other = count_side(board, opponent(side));

    FeatureVector fv;
    fv.values[0] = own.discs - other.discs;
    fv.values[1] = own.mobility - other.mobility;
    fv.values[2] = own.frontier - other.frontier;
    fv.values[3] = own.corners - other.corners;
    fv.values[4] = own.xc - other.xc;
    fv.values[5] = own.edges - other.edges;
    fv.values[6] = own.forced_pass - other.forced_pass;
    return fv;
}

/*
{
  "責務": { "baseline_weights": "人手で決めた、学習していない固定の負けオセロ重み表を返す（#319）" },
  "処理": [
    "石数差は負（少ない方が良い）、着手可能数差・角差・強制パス差は正とする",
    "X/C 差は負、段階が進むほど石数差の重みを大きくする"
  ],
  "戻り値": { "PhaseWeights": "固定の重み表" }
}
*/
PhaseWeights baseline_weights() noexcept {
    // 並びは特徴量の順（石数・着手可能数・フロンティア・角・X/C・辺・強制パス）
    return PhaseWeights{{
        {-0.5, 2.0, -1.0, 4.0, -2.0, 0.5, 1.0},   // 序盤
        {-1.0, 1.5, -1.0, 4.0, -2.5, 0.5, 1.5},   // 中盤
        {-3.0, 0.5, -0.5, 3.0, -2.0, 0.3, 2.0},   // 終盤
    }};
}

/*
{
  "責務": { "evaluate_linear": "特徴量と段階の重みから、指定した側視点の局面値を求める（高いほど有利）" },
  "処理": [
    "局面の段階を求め、その段階の重みと特徴量の内積を返す"
  ],
  "引数": {
    "weights": "段階ごとの重み表",
    "board": "評価する盤面",
    "side": "評価する側"
  },
  "戻り値": { "double": "局面値（高いほど side に有利）" }
}
*/
double evaluate_linear(
    const PhaseWeights& weights,
    const Board& board,
    Player side) {
    const auto contributions = feature_contributions(weights, board, side);
    double total = 0.0;
    for (const double value : contributions) total += value;
    return total;
}

/*
{
  "責務": { "feature_contributions": "重み表と特徴量から、各特徴量の寄与を説明用に返す（診断用）" },
  "引数": {
    "weights": "段階ごとの重み表",
    "board": "評価する盤面",
    "side": "評価する側"
  },
  "戻り値": { "array": "特徴量ごとの寄与（重み × 特徴量）" }
}
*/
std::array<double, kFeatureCount> feature_contributions(
    const PhaseWeights& weights,
    const Board& board,
    Player side) {
    const FeatureVector fv = extract_features(board, side);
    const auto& row = weights[phase_index(board)];
    std::array<double, kFeatureCount> out{};
    for (std::size_t i = 0; i < kFeatureCount; ++i) {
        out[i] = row[i] * fv.values[i];
    }
    return out;
}

}  // namespace kadoka::othello::misere
