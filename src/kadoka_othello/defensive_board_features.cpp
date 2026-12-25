#include "kadoka_othello/defensive_board_features.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

namespace {

// 8 近傍の方向（frontier・空き領域の判定に使う）
constexpr std::array<std::pair<int, int>, 8> kNeighbors8{{
    {-1, -1}, {-1, 0}, {-1, 1},
    {0, -1},           {0, 1},
    {1, -1},  {1, 0},  {1, 1},
}};

// 4 近傍の方向（空き領域の連結判定に使う）
constexpr std::array<std::pair<int, int>, 4> kNeighbors4{{
    {-1, 0}, {1, 0}, {0, -1}, {0, 1},
}};

/*
{
  "責務": { "in_bounds_signed": "符号付きの座標が盤内かを確かめる" },
  "引数": { "board": "盤面", "row": "行", "col": "列" },
  "戻り値": { "bool": "盤内なら真" },
  "副作用": "なし"
}
*/
bool in_bounds_signed(const Board& board, int row, int col) noexcept {
    return row >= 0 && col >= 0 && row < static_cast<int>(board.size()) &&
           col < static_cast<int>(board.size());
}

/*
{
  "責務": { "corner_positions": "盤面の4隅の座標を返す" },
  "引数": { "board": "盤面" },
  "戻り値": { "vector<Position>": "左上・右上・左下・右下の順の隅" },
  "副作用": "なし"
}
*/
std::vector<Position> corner_positions(const Board& board) {
    const std::size_t last = board.size() - 1;
    return {Position{0, 0}, Position{0, last}, Position{last, 0}, Position{last, last}};
}

/*
{
  "責務": { "count_xc_owned": "空いている隅に対する X・C の位置のうち、指定の側が石を持つ数を数える" },
  "処理": [
    "各隅について、その隅が空きなら、隅の斜め内側（X）と隅に接する辺の2マス（C）を調べる",
    "持つ石が指定の側の位置の数を返す（隅が埋まっている時は数えない）"
  ],
  "引数": { "board": "盤面", "player": "数える側" },
  "戻り値": { "int": "X/C の危険な位置で、空いた隅を守れない石の数" },
  "副作用": "なし"
}
*/
int count_xc_owned(const Board& board, Player player) {
    const std::size_t last = board.size() - 1;
    const Cell own = to_cell(player);
    int count = 0;
    for (const Position corner : corner_positions(board)) {
        if (board.at(corner) != Cell::Empty) continue;
        // 隅の位置から見た内側の向き（隅が左上なら右下方向）
        const int row_dir = corner.row == 0 ? 1 : -1;
        const int col_dir = corner.col == 0 ? 1 : -1;
        const std::array<Position, 3> squares{{
            Position{corner.row + static_cast<std::size_t>(row_dir), corner.col + static_cast<std::size_t>(col_dir)},
            Position{corner.row, corner.col + static_cast<std::size_t>(col_dir)},
            Position{corner.row + static_cast<std::size_t>(row_dir), corner.col},
        }};
        for (const Position square : squares) {
            if (square.row > last || square.col > last) continue;
            if (board.at(square) == own) ++count;
        }
    }
    return count;
}

/*
{
  "責務": { "count_stable_estimate": "指定の側の stable の推定（隅から辺に連なり、指定の側が続く石の数）を数える" },
  "処理": [
    "各隅のうち指定の側が持つものから、両方の辺に沿って石が続く限り数える",
    "同じ石を2度数えないように印を付ける"
  ],
  "引数": { "board": "盤面", "player": "数える側" },
  "戻り値": { "int": "辺に連なる安定石の推定数（内部の盤面全体の安定判定ではない）" },
  "副作用": "なし"
}
*/
int count_stable_estimate(const Board& board, Player player) {
    const std::size_t n = board.size();
    const Cell own = to_cell(player);
    std::vector<bool> counted(n * n, false);
    int count = 0;
    auto mark = [&](Position position) {
        const std::size_t index = position.row * n + position.col;
        if (counted[index]) return;
        counted[index] = true;
        ++count;
    };
    for (const Position corner : corner_positions(board)) {
        if (board.at(corner) != own) continue;
        mark(corner);
        const int row_dir = corner.row == 0 ? 1 : -1;
        const int col_dir = corner.col == 0 ? 1 : -1;
        // 縦の辺と横の辺を、隅から続く限り数える
        for (int step = 1; step < static_cast<int>(n); ++step) {
            const Position position{corner.row + static_cast<std::size_t>(row_dir * step), corner.col};
            if (board.at(position) != own) break;
            mark(position);
        }
        for (int step = 1; step < static_cast<int>(n); ++step) {
            const Position position{corner.row, corner.col + static_cast<std::size_t>(col_dir * step)};
            if (board.at(position) != own) break;
            mark(position);
        }
    }
    return count;
}

/*
{
  "責務": { "count_frontier": "指定の側の石のうち、空きマスに接するものの数を数える（frontier）" },
  "引数": { "board": "盤面", "player": "数える側" },
  "戻り値": { "int": "frontier の石の数" },
  "副作用": "なし"
}
*/
int count_frontier(const Board& board, Player player) {
    const Cell own = to_cell(player);
    int count = 0;
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            if (board.at({row, col}) != own) continue;
            for (const auto [dr, dc] : kNeighbors8) {
                const int nr = static_cast<int>(row) + dr;
                const int nc = static_cast<int>(col) + dc;
                if (!in_bounds_signed(board, nr, nc)) continue;
                if (board.at({static_cast<std::size_t>(nr), static_cast<std::size_t>(nc)}) == Cell::Empty) {
                    ++count;
                    break;
                }
            }
        }
    }
    return count;
}

/*
{
  "責務": { "count_odd_empty_regions": "空きマスの4連結の領域のうち、マス数が奇数のものの数を数える（parity の目安）" },
  "処理": [
    "空きマスを起点に、4近傍で連結する領域を幅優先で集める",
    "領域の空きマス数が奇数なら数える"
  ],
  "引数": { "board": "盤面" },
  "戻り値": { "int": "奇数サイズの空き領域の数" },
  "副作用": "なし"
}
*/
int count_odd_empty_regions(const Board& board) {
    const std::size_t n = board.size();
    std::vector<bool> visited(n * n, false);
    int regions = 0;
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            if (visited[row * n + col] || board.at({row, col}) != Cell::Empty) continue;
            // 幅優先探索で、この空き領域の全マスを数える
            std::vector<Position> queue{Position{row, col}};
            visited[row * n + col] = true;
            std::size_t head = 0;
            while (head < queue.size()) {
                const Position current = queue[head++];
                for (const auto [dr, dc] : kNeighbors4) {
                    const int nr = static_cast<int>(current.row) + dr;
                    const int nc = static_cast<int>(current.col) + dc;
                    if (!in_bounds_signed(board, nr, nc)) continue;
                    const Position next{static_cast<std::size_t>(nr), static_cast<std::size_t>(nc)};
                    if (visited[next.row * n + next.col] || board.at(next) != Cell::Empty) continue;
                    visited[next.row * n + next.col] = true;
                    queue.push_back(next);
                }
            }
            if (queue.size() % 2 == 1) ++regions;
        }
    }
    return regions;
}

/*
{
  "責務": { "count_legal_corners": "指定の側が今の盤面で打てる隅の数を数える" },
  "引数": { "board": "盤面", "player": "打つ側" },
  "戻り値": { "int": "合法な隅の数（0〜4）" },
  "副作用": "なし"
}
*/
int count_legal_corners(const Board& board, Player player) {
    int count = 0;
    for (const Position corner : corner_positions(board)) {
        if (rules::is_legal_move(board, corner, player)) ++count;
    }
    return count;
}

/*
{
  "責務": { "board_badness_from_features": "盤面由来の差を、盤面面積で正規化して重み付きで足し、0〜1 の badness にする" },
  "処理": [
    "各差は正の部分だけを使う（負の差は悪さを減らさない）",
    "隅・X/C は固定の基準で割り、mobility・frontier・stable・parity は面積 / 除数 で割る",
    "重みを掛けて足し、1 で頭打ちにする"
  ],
  "引数": { "features": "差を入れた特徴量（board_size を使う）" },
  "戻り値": { "double": "0〜1 の badness" },
  "副作用": "なし"
}
*/
double board_badness_from_features(const DefensiveBoardFeatures& features) {
    const double area = static_cast<double>(features.board_size * features.board_size);
    const double scale = area / kDefensiveBoardScaleDivisor;
    auto positive = [](double value) { return std::max(0.0, value); };
    const double corner = positive(features.corner_concession) / kDefensiveCornerCount;
    const double xc = positive(features.xc_risk) / kDefensiveXcSquareCount;
    const double own_mobility = positive(features.own_mobility_drop) / scale;
    const double opponent_mobility = positive(features.opponent_mobility_gain) / scale;
    const double frontier = positive(features.frontier_increase) / scale;
    const double stable = positive(features.stable_gain_opponent) / scale;
    const double parity = positive(features.parity_damage) / scale;
    const double total = kDefensiveWeightCorner * corner + kDefensiveWeightXc * xc +
                         kDefensiveWeightOwnMobility * own_mobility +
                         kDefensiveWeightOpponentMobility * opponent_mobility +
                         kDefensiveWeightFrontier * frontier + kDefensiveWeightStable * stable +
                         kDefensiveWeightParity * parity;
    return std::clamp(total, 0.0, 1.0);
}

/*
{
  "責務": { "features_for_move": "1つの合法手について、指す前後の盤面の差から特徴量を作る" },
  "処理": [
    "指す前の盤面と、手番側が指した後の盤面を比べる",
    "相手の隅・X/C・mobility・frontier・stable・parity の差を求め、badness と risk を決める"
  ],
  "引数": { "before": "指す前の盤面", "side_to_move": "手番側", "move": "指す手" },
  "戻り値": { "DefensiveBoardFeatures": "その手の盤面由来の特徴量（eval_drop は空）" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "手が手番側の合法手でない時" }
}
*/
DefensiveBoardFeatures features_for_move(const Board& before, Player side_to_move, Position move) {
    if (!rules::is_legal_move(before, move, side_to_move)) {
        throw std::invalid_argument("defensive board features: 候補の手が合法手ではありません");
    }
    Board after = before;
    if (!rules::apply_move(after, move, side_to_move)) {
        throw std::invalid_argument("defensive board features: 候補の手を指せません");
    }
    const Player other = opponent(side_to_move);

    DefensiveBoardFeatures features;
    features.board_size = before.size();
    features.move = move;
    features.corner_concession = count_legal_corners(after, other) - count_legal_corners(before, other);
    features.xc_risk = count_xc_owned(after, side_to_move) - count_xc_owned(before, side_to_move);
    features.own_mobility_drop = static_cast<int>(rules::legal_moves(before, side_to_move).size()) -
                                 static_cast<int>(rules::legal_moves(after, side_to_move).size());
    features.opponent_mobility_gain = static_cast<int>(rules::legal_moves(after, other).size()) -
                                      static_cast<int>(rules::legal_moves(before, other).size());
    features.frontier_increase = count_frontier(after, side_to_move) - count_frontier(before, side_to_move);
    features.stable_gain_opponent = count_stable_estimate(after, other) - count_stable_estimate(before, other);
    features.parity_damage = count_odd_empty_regions(after) - count_odd_empty_regions(before);
    features.board_badness = board_badness_from_features(features);
    features.board_risk = features.board_badness >= kDefensiveBoardRiskThreshold;
    return features;
}

}  // namespace

/*
{
  "責務": { "build_defensive_board_features": "教師ラベルの候補ごとに、その手を指した後の盤面由来の防御型特徴量を作る" },
  "処理": [
    "盤面の一辺がラベルの盤面サイズと一致することを確かめる",
    "候補の手ごとに、指す前の盤面と指した後の盤面の差を取り、特徴量と badness を求める",
    "候補の順番のまま返す。regret（eval_drop）は候補の値を写す"
  ],
  "引数": {
    "label": "元の教師ラベル（候補の手と regret を使う）",
    "board": "指す前の盤面（ラベルと同じ盤面サイズ）",
    "side_to_move": "手番側"
  },
  "戻り値": { "vector<DefensiveBoardFeatures>": "候補ごとの特徴量（ラベルの候補の順）" },
  "副作用": "なし（盤面は引数の複製に対して動かす）",
  "エラー": { "invalid_argument": "盤面サイズが一致しない時、または候補の手が手番側の合法手でない時" }
}
*/
std::vector<DefensiveBoardFeatures> build_defensive_board_features(
    const TeacherLabel& label,
    const Board& board,
    Player side_to_move) {
    if (board.size() != label.board_size) {
        throw std::invalid_argument("defensive board features: 盤面サイズがラベルと一致しません");
    }
    std::vector<DefensiveBoardFeatures> result;
    result.reserve(label.candidates.size());
    for (const TeacherLabelCandidate& candidate : label.candidates) {
        DefensiveBoardFeatures features = features_for_move(board, side_to_move, candidate.move);
        features.eval_drop = candidate.regret;
        result.push_back(features);
    }
    return result;
}

/*
{
  "責務": { "defensive_board_features_to_json": "盤面由来の特徴量を診断用の JSON の1行にする" },
  "引数": { "features": "書く特徴量" },
  "戻り値": { "string": "1行の JSON 文字列（改行を含まない）" },
  "副作用": "なし"
}
*/
std::string defensive_board_features_to_json(const DefensiveBoardFeatures& features) {
    std::ostringstream out;
    out << std::setprecision(17);
    out << "{\"schema_version\":" << features.schema_version
        << ",\"board_size\":" << features.board_size
        << ",\"move\":{\"row\":" << features.move.row << ",\"col\":" << features.move.col << "}";
    out << ",\"eval_drop\":";
    if (features.eval_drop.has_value()) {
        out << *features.eval_drop;
    } else {
        out << "null";
    }
    out << ",\"corner_concession\":" << features.corner_concession
        << ",\"xc_risk\":" << features.xc_risk
        << ",\"own_mobility_drop\":" << features.own_mobility_drop
        << ",\"opponent_mobility_gain\":" << features.opponent_mobility_gain
        << ",\"frontier_increase\":" << features.frontier_increase
        << ",\"stable_gain_opponent\":" << features.stable_gain_opponent
        << ",\"parity_damage\":" << features.parity_damage
        << ",\"board_badness\":" << features.board_badness
        << ",\"board_risk\":" << (features.board_risk ? "true" : "false") << "}";
    return out.str();
}

}  // namespace kadoka::othello
