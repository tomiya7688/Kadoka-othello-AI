#include "kadoka_othello/midgame_evaluator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <stdexcept>

#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::midgame {
namespace {

// 評価 scale の識別子（ScoreValue の scale_id に入れる）
constexpr const char* kScaleId = "midgame.openness.v1";

// 8 近傍の方向
constexpr std::array<std::pair<int, int>, 8> kNeighborDirections{{
    {-1, -1}, {-1, 0}, {-1, 1},
    {0, -1},           {0, 1},
    {1, -1},  {1, 0},  {1, 1},
}};

// X 石・C 石の種類（隅の近くの危険な位置）
enum class DangerKind : std::uint8_t {
    X,
    C,
};

// 危険な位置 1 つと、それに対応する隅
struct DangerSquare {
    Position square;
    Position corner;
    DangerKind kind;
};

// 4 隅の位置
constexpr std::array<Position, 4> kCorners{{{0, 0}, {0, 7}, {7, 0}, {7, 7}}};

// X 石（斜め隣）と C 石（辺の隣）と、対応する隅の表。8x8 専用
constexpr std::array<DangerSquare, 12> kDangerSquares{{
    {{1, 1}, {0, 0}, DangerKind::X},
    {{0, 1}, {0, 0}, DangerKind::C},
    {{1, 0}, {0, 0}, DangerKind::C},
    {{1, 6}, {0, 7}, DangerKind::X},
    {{0, 6}, {0, 7}, DangerKind::C},
    {{1, 7}, {0, 7}, DangerKind::C},
    {{6, 1}, {7, 0}, DangerKind::X},
    {{6, 0}, {7, 0}, DangerKind::C},
    {{7, 1}, {7, 0}, DangerKind::C},
    {{6, 6}, {7, 7}, DangerKind::X},
    {{6, 7}, {7, 7}, DangerKind::C},
    {{7, 6}, {7, 7}, DangerKind::C},
}};

// 位置が隅か
bool is_corner(Position position) noexcept {
    for (const Position corner : kCorners) {
        if (corner == position) {
            return true;
        }
    }
    return false;
}

// 位置が隅・X・C のどれでもない辺のマスか（8x8 専用）
bool is_safe_edge_square(Position position) noexcept {
    const bool on_edge = position.row == 0 || position.row == 7 || position.col == 0 || position.col == 7;
    if (!on_edge || is_corner(position)) {
        return false;
    }
    for (const DangerSquare& danger : kDangerSquares) {
        if (danger.square == position) {
            return false;
        }
    }
    return true;
}

// 8 近傍のうち盤内の位置を順に f へ渡す
template <typename Visitor>
void for_each_neighbor(const Board& board, Position position, Visitor&& visit) {
    for (const auto [dr, dc] : kNeighborDirections) {
        const long long row = static_cast<long long>(position.row) + dr;
        const long long col = static_cast<long long>(position.col) + dc;
        if (row < 0 || col < 0) {
            continue;
        }
        const Position neighbor{static_cast<std::size_t>(row), static_cast<std::size_t>(col)};
        if (board.in_bounds(neighbor)) {
            visit(neighbor);
        }
    }
}

// 盤面上で、指定色の石に 8 近傍で接する空きマスの unique 数を数える（potential mobility）
std::size_t count_empty_adjacent_to_color(const Board& board, Cell color) {
    std::vector<bool> seen(board.size() * board.size(), false);
    std::size_t count = 0;
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            const Position position{row, col};
            if (board.at(position) != color) {
                continue;
            }
            for_each_neighbor(board, position, [&](Position neighbor) {
                const std::size_t index = neighbor.row * board.size() + neighbor.col;
                if (board.at(neighbor) == Cell::Empty && !seen[index]) {
                    seen[index] = true;
                    ++count;
                }
            });
        }
    }
    return count;
}

/*
{
  "責務": { "is_frontier_stone": "位置の石が指定色の frontier 石か（8 近傍に空きを 1 つ以上持つか）を判定する" },
  "処理": [
    "位置の石が指定色でなければ偽を返す",
    "8 近傍に空きが 1 つでもあれば真を返す"
  ],
  "引数": {
    "board": "判定する盤面",
    "position": "判定する位置",
    "color": "石の色"
  },
  "戻り値": { "bool": "指定色の frontier 石なら真" },
  "副作用": "なし"
}
*/
bool is_frontier_stone(const Board& board, Position position, Cell color) {
    if (board.at(position) != color) {
        return false;
    }
    bool has_empty = false;
    for_each_neighbor(board, position, [&](Position neighbor) {
        if (board.at(neighbor) == Cell::Empty) {
            has_empty = true;
        }
    });
    return has_empty;
}

/*
{
  "責務": { "count_frontier": "指定色の frontier 石の数を数える" },
  "処理": ["盤面の全マスを調べ、is_frontier_stone が真の石を数える"],
  "引数": {
    "board": "数える盤面",
    "color": "数える石の色"
  },
  "戻り値": { "size_t": "frontier 石の数" },
  "副作用": "なし"
}
*/
std::size_t count_frontier(const Board& board, Cell color) {
    std::size_t count = 0;
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            if (is_frontier_stone(board, Position{row, col}, color)) {
                ++count;
            }
        }
    }
    return count;
}

// 指定色が隅に打てる合法手の数を数える
std::size_t count_corner_moves(const Board& board, Player player) {
    std::size_t count = 0;
    for (const Position corner : kCorners) {
        if (rules::is_legal_move(board, corner, player)) {
            ++count;
        }
    }
    return count;
}

// 盤面の全合法手について、相手が 1 手応じた後の解放度の最小値を返す（応答は 1 手分だけ）
std::optional<std::size_t> min_reply_openness(const Board& after, Player opponent_player) {
    std::optional<std::size_t> best;
    for (const Position reply : rules::legal_moves(after, opponent_player)) {
        const std::vector<Position> reply_flips = rules::flips_for_move(after, reply, opponent_player);
        Board after_reply = after;
        if (!rules::apply_move(after_reply, reply, opponent_player)) {
            // 合法手として列挙した手が適用できないのは不整合（盤面が壊れている）
            throw std::logic_error("midgame: legal reply could not be applied");
        }
        const std::size_t openness = count_openness_unique_post(after_reply, reply_flips);
        if (!best || openness < *best) {
            best = openness;
        }
    }
    return best;
}

// 候補手 1 手を、検査済みの盤面と設定で評価する（検査は呼び出し側で済ませておく）
CandidateEvaluation evaluate_unchecked(const Board& board, Player side, Position move, const MidgameConfig& config) {
    const std::vector<Position> flips = rules::flips_for_move(board, move, side);
    if (flips.empty()) {
        throw std::invalid_argument("midgame: candidate move is not legal");
    }

    // 着手後の盤面（board は変更しない）
    Board after = board;
    if (!rules::apply_move(after, move, side)) {
        throw std::invalid_argument("midgame: candidate move could not be applied");
    }
    const Player opponent_player = opponent(side);
    const Cell own = to_cell(side);
    const Cell enemy = to_cell(opponent_player);

    CandidateEvaluation evaluation;
    CandidateFeatures& f = evaluation.features;
    f.move = move;
    f.flipped_count = flips.size();

    // 解放度: 標準は unique 数。互換の sum は設定で有効な時だけ計算する
    f.openness_unique_post = count_openness_unique_post(after, flips);
    if (config.enable_sum_pre_metric) {
        f.openness_sum_pre = count_openness_sum_pre(board, flips);
    }
    f.is_zero_openness = f.openness_unique_post == 0;
    // 正規化した解放度は板面積で割った値（盤の大きさに依らない観測値。判断の weight は既定で raw 側に掛ける）
    f.openness_normalized = normalize_by_board_area(static_cast<double>(f.openness_unique_post), board.size());

    // 相手の合法手数（0 は pass 圧力、1 は強制圧力）
    f.opp_mobility = rules::legal_moves(after, opponent_player).size();
    f.forced_pressure = f.opp_mobility == 1;

    // 潜在 mobility: 相手の石に接する空き（自分が打てる可能性）と、自分の石に接する空き（相手が打てる可能性）
    f.own_potential_mobility = count_empty_adjacent_to_color(after, enemy);
    f.opp_potential_mobility = count_empty_adjacent_to_color(after, own);
    f.potential_delta = static_cast<int>(f.own_potential_mobility) - static_cast<int>(f.opp_potential_mobility);

    // frontier: 増えると不利になる自分の frontier の増加数（前後の値と、板面積で正規化した値も持つ）
    f.board_area = board.size() * board.size();
    f.own_frontier = count_frontier(after, own);
    f.opp_frontier = count_frontier(after, enemy);
    f.own_frontier_before = count_frontier(board, own);
    f.opp_frontier_before = count_frontier(board, enemy);
    f.frontier_delta = static_cast<int>(f.own_frontier) - static_cast<int>(f.own_frontier_before);
    f.opp_frontier_delta = static_cast<int>(f.opp_frontier) - static_cast<int>(f.opp_frontier_before);
    const std::size_t own_discs = after.count(own);
    f.frontier_ratio = own_discs == 0 ? 0.0 : static_cast<double>(f.own_frontier) / static_cast<double>(own_discs);
    const std::size_t frontier_total = f.own_frontier + f.opp_frontier;
    f.frontier_normalized_difference =
        frontier_total == 0 ? 0.0
                            : (static_cast<double>(f.own_frontier) - static_cast<double>(f.opp_frontier)) /
                                  static_cast<double>(frontier_total);
    f.frontier_delta_normalized = normalize_by_board_area(static_cast<double>(f.frontier_delta), board.size());

    // 新規露出: 着手後に自分の frontier で、着手前は自分の frontier でなかった石（返した石と置いた石を含む）
    for (std::size_t row = 0; row < after.size(); ++row) {
        for (std::size_t col = 0; col < after.size(); ++col) {
            const Position position{row, col};
            if (is_frontier_stone(after, position, own) && !is_frontier_stone(board, position, own)) {
                ++f.exposed_new;
            }
        }
    }
    f.exposure_normalized = normalize_by_board_area(static_cast<double>(f.exposed_new), board.size());

    // 大量返し × 露出の交互作用（返した石数と新規露出の積を板面積で正規化する。石数の加点ではない）
    f.flip_cost = normalize_by_board_area(
        static_cast<double>(f.flipped_count) * static_cast<double>(f.exposed_new), board.size());

    // 1 応答分析（相手の各合法手の後の解放度の最小値）。無効または相手が打てない時は空
    if (config.enable_reply_openness && f.opp_mobility > 0) {
        f.opp_best_openness = min_reply_openness(after, opponent_player);
    }

    // 隅: 今回の手で取った隅と、新たに相手へ渡した隅
    f.corner_gain = is_corner(move) ? 1 : 0;
    f.opponent_corner_count = count_corner_moves(after, opponent_player);
    const std::size_t opponent_corners_before = count_corner_moves(board, opponent_player);
    // 着手後に相手の隅の合法手が増えた分だけを「渡した隅」とする
    f.corner_concession = f.opponent_corner_count > opponent_corners_before
                              ? f.opponent_corner_count - opponent_corners_before
                              : 0;

    // X / C: 対応する隅が空の時だけ危険（隅が既に自分の石なら危険としない）
    for (const DangerSquare& danger : kDangerSquares) {
        if (after.at(danger.square) != own || after.at(danger.corner) != Cell::Empty) {
            continue;
        }
        if (danger.kind == DangerKind::X) {
            ++f.unsafe_x;
        } else {
            ++f.unsafe_c;
        }
    }

    // 安全な辺の石（隅と X/C を除く）
    for (std::size_t row = 0; row < after.size(); ++row) {
        for (std::size_t col = 0; col < after.size(); ++col) {
            const Position position{row, col};
            if (after.at(position) == own && is_safe_edge_square(position)) {
                ++f.safe_edge;
            }
        }
    }

    // 安定石: 隅の石だけを数える（隅は反転しないため確実に安定）
    int own_corners_before = 0;
    int own_corners_after = 0;
    for (const Position corner : kCorners) {
        if (board.at(corner) == own) {
            ++own_corners_before;
        }
        if (after.at(corner) == own) {
            ++own_corners_after;
        }
    }
    f.stable_delta = own_corners_after - own_corners_before;

    // 石数（weight は既定で 0。中盤で石数を追わないための診断）
    f.disc_gain = static_cast<int>(flips.size());
    f.disc_difference = static_cast<int>(after.count(own)) - static_cast<int>(after.count(enemy));

    // raw feature に weight を掛けて寄与にする（符号は手番側から見て大きいほど良い向き）
    const MidgameWeights& w = config.weights;
    CandidateContributions& c = evaluation.contributions;
    c.openness = -w.openness * static_cast<double>(f.openness_unique_post);
    c.opp_mobility = -w.opp_mobility * static_cast<double>(f.opp_mobility);
    c.pass_pressure = f.opp_mobility == 0 ? w.pass_pressure : 0.0;
    c.reply_openness = f.opp_best_openness ? w.reply_openness * static_cast<double>(*f.opp_best_openness) : 0.0;
    c.potential = w.potential * static_cast<double>(f.potential_delta);
    c.frontier = -w.frontier * static_cast<double>(f.frontier_delta);
    c.corner = w.corner * static_cast<double>(f.corner_gain);
    c.corner_concession = -w.corner_concession * static_cast<double>(f.corner_concession);
    c.x_risk = -w.x_risk * static_cast<double>(f.unsafe_x);
    c.c_risk = -w.c_risk * static_cast<double>(f.unsafe_c);
    c.edge = w.edge * static_cast<double>(f.safe_edge);
    c.stable = w.stable * static_cast<double>(f.stable_delta);
    c.forced_pressure = f.forced_pressure ? w.forced_pressure : 0.0;
    c.quiet = f.is_zero_openness ? w.quiet : 0.0;
    c.disc_gain = w.disc_gain * static_cast<double>(f.disc_gain);
    c.disc_difference = w.disc_difference * static_cast<double>(f.disc_difference);
    c.frontier_normalized = -w.frontier_normalized * f.frontier_normalized_difference;
    c.exposure = -w.exposure * f.exposure_normalized;
    c.flip_cost = -w.flip_cost * f.flip_cost;

    evaluation.mid_score = c.total();
    if (!std::isfinite(evaluation.mid_score)) {
        throw std::domain_error("midgame: mid_score is not finite");
    }

    evaluation.score.value = evaluation.mid_score;
    evaluation.score.semantic = ScoreSemantic::Heuristic;
    evaluation.score.perspective = ScorePerspective::SideToMove;
    evaluation.score.certainty = ScoreCertainty::Estimated;
    evaluation.score.scale_id = kScaleId;
    return evaluation;
}

}  // namespace

/*
{
  "責務": { "CandidateContributions::total": "全寄与の合計を返す" },
  "戻り値": { "double": "全 feature の寄与の和（mid_score と同じ値）" },
  "副作用": "なし"
}
*/
double CandidateContributions::total() const noexcept {
    return openness + opp_mobility + pass_pressure + reply_openness + potential + frontier + corner +
           corner_concession + x_risk + c_risk + edge + stable + forced_pressure + quiet + disc_gain +
           disc_difference + frontier_normalized + exposure + flip_cost;
}

/*
{
  "責務": { "validate_midgame_config": "中盤評価の設定を検査し、不正なら例外にする（fail closed）" },
  "処理": [
    "profile_id が空でなく、英数字と _ . - だけからなることを確認する",
    "profile_version が 1 以上であることを確認する",
    "全 weight が有限であることを確認する"
  ],
  "引数": { "config": "検査する設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件のどれかに反する時" }
}
*/
void validate_midgame_config(const MidgameConfig& config) {
    if (config.profile_id.empty()) {
        throw std::invalid_argument("midgame: profile_id is empty");
    }
    for (const char ch : config.profile_id) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                        ch == '_' || ch == '.' || ch == '-';
        if (!ok) {
            throw std::invalid_argument("midgame: profile_id has an invalid character");
        }
    }
    if (config.profile_version < 1) {
        throw std::invalid_argument("midgame: profile_version must be 1 or more");
    }

    const MidgameWeights& w = config.weights;
    const std::array<double, 19> weights{
        w.openness,   w.opp_mobility, w.pass_pressure, w.reply_openness, w.potential,  w.frontier,
        w.corner,     w.corner_concession, w.x_risk,    w.c_risk,         w.edge,       w.stable,
        w.forced_pressure, w.quiet,   w.disc_gain,     w.disc_difference, w.frontier_normalized,
        w.exposure,   w.flip_cost,
    };
    for (const double value : weights) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("midgame: weight is not finite");
        }
    }
}

/*
{
  "責務": { "validate_midgame_board": "評価に使う盤面が 8x8 で、全マスが有効な Cell であることを検査する" },
  "引数": { "board": "検査する盤面" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面のサイズが 8 でない時、または不正な Cell の値がある時" }
}
*/
void validate_midgame_board(const Board& board) {
    if (board.size() != 8) {
        throw std::invalid_argument("midgame: board size must be 8");
    }
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            const auto raw = static_cast<std::uint8_t>(board.at(Position{row, col}));
            if (raw > static_cast<std::uint8_t>(Cell::White)) {
                throw std::invalid_argument("midgame: board has an invalid cell");
            }
        }
    }
}

/*
{
  "責務": { "normalize_by_board_area": "値を板面積（一辺の 2 乗）で割り、盤面の大きさに依らない比にする" },
  "処理": [
    "板面積 board_size * board_size を求める",
    "value を板面積で割って返す"
  ],
  "引数": {
    "value": "正規化する値（負の値も可）",
    "board_size": "一辺のマス数（1 以上）"
  },
  "戻り値": { "double": "value / (board_size * board_size)" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "board_size が 0 の時" },
  "補足": ["評価本体は 8x8 専用だが、正規化の式は 6・8・10 など任意の一辺で同じに働く"]
}
*/
double normalize_by_board_area(double value, std::size_t board_size) {
    if (board_size == 0) {
        throw std::invalid_argument("midgame: board size must be 1 or more");
    }
    const auto area = static_cast<double>(board_size * board_size);
    return value / area;
}

/*
{
  "責務": { "count_openness_unique_post": "着手後の盤面と返した石から、標準の解放度（unique 数）を数える" },
  "処理": [
    "返した石ごとに 8 近傍を調べ、着手後に空きのマスを重複なく集める",
    "集めたマスの数を返す"
  ],
  "引数": {
    "after": "着手後の盤面（返した石と置いた石は既に反映されている）",
    "flips": "返した石の位置の列"
  },
  "戻り値": { "size_t": "重複を除いた空きマスの数。小さいほど解放度が低い" },
  "副作用": "なし",
  "補足": ["着手したマスは着手後は埋まっているため数えない"]
}
*/
std::size_t count_openness_unique_post(const Board& after, const std::vector<Position>& flips) {
    // 同じ空きマスが複数の返却石に接しても 1 回だけ数えるための印
    std::vector<bool> seen(after.size() * after.size(), false);
    std::size_t count = 0;
    for (const Position flipped : flips) {
        for_each_neighbor(after, flipped, [&](Position neighbor) {
            const std::size_t index = neighbor.row * after.size() + neighbor.col;
            if (after.at(neighbor) == Cell::Empty && !seen[index]) {
                seen[index] = true;
                ++count;
            }
        });
    }
    return count;
}

/*
{
  "責務": { "count_openness_sum_pre": "着手前の盤面で、返す石ごとの周囲の空きを個別に数えた和（互換 metric）を求める" },
  "処理": [
    "返した石ごとに 8 近傍の空きを着手前の盤面で数える",
    "重複する空きも数えるため、unique 数より大きくなり得る"
  ],
  "引数": {
    "before": "着手前の盤面",
    "flips": "返した石の位置の列"
  },
  "戻り値": { "size_t": "各返却石の周囲の空きの和" },
  "副作用": "なし",
  "補足": ["着手するマスは着手前は空きなので、返した石の周囲にあれば数える（互換の定義どおり）"]
}
*/
std::size_t count_openness_sum_pre(const Board& before, const std::vector<Position>& flips) {
    std::size_t sum = 0;
    for (const Position flipped : flips) {
        for_each_neighbor(before, flipped, [&](Position neighbor) {
            if (before.at(neighbor) == Cell::Empty) {
                ++sum;
            }
        });
    }
    return sum;
}

/*
{
  "責務": { "evaluate_midgame_candidate": "指定した合法手 1 手を、中盤評価の raw feature と寄与に分けて評価する" },
  "処理": [
    "盤面・設定を検査する",
    "手が合法かを rules::flips_for_move で確かめる",
    "board の copy に手を適用し、適用後の盤面から feature を作る",
    "enable_reply_openness が true なら、相手の各合法手の後の解放度の最小値を 1 応答分だけ求める",
    "weight を掛けて寄与を作り、合計を mid_score とする"
  ],
  "引数": {
    "board": "評価する局面の盤面（8x8）",
    "side": "手番のプレイヤー",
    "move": "評価する候補手",
    "config": "評価の設定"
  },
  "戻り値": { "CandidateEvaluation": "raw feature・寄与・mid_score・ScoreValue" },
  "副作用": "なし（board は変更しない）",
  "エラー": {
    "std::invalid_argument": "盤面・設定が不正な時、または move が合法手でない時",
    "std::domain_error": "mid_score が有限でない時"
  },
  "補足": ["探索はしない。相手の応手は 1 手分だけ見る"]
}
*/
CandidateEvaluation evaluate_midgame_candidate(
    const Board& board,
    Player side,
    Position move,
    const MidgameConfig& config) {
    validate_midgame_board(board);
    validate_midgame_config(config);
    return evaluate_unchecked(board, side, move, config);
}

/*
{
  "責務": { "evaluate_midgame": "手番側の全合法手を中盤評価し、候補ごとの結果を返す" },
  "処理": [
    "盤面・設定を検査する",
    "rules::legal_moves で board と side から合法手を派生する（呼び出し側から候補を受け取らない）",
    "候補ごとに evaluate_midgame_candidate と同じ計算をする（合法手の順序を保つ）"
  ],
  "引数": {
    "board": "評価する局面の盤面（8x8）",
    "side": "手番のプレイヤー",
    "config": "評価の設定"
  },
  "戻り値": { "vector<CandidateEvaluation>": "合法手ごとの評価。合法手が無い時は空" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面・設定が不正な時", "std::domain_error": "mid_score が有限でない時" }
}
*/
std::vector<CandidateEvaluation> evaluate_midgame(
    const Board& board,
    Player side,
    const MidgameConfig& config) {
    validate_midgame_board(board);
    validate_midgame_config(config);

    std::vector<CandidateEvaluation> results;
    for (const Position move : rules::legal_moves(board, side)) {
        results.push_back(evaluate_unchecked(board, side, move, config));
    }
    return results;
}

/*
{
  "責務": { "select_best_midgame_candidate": "評価結果のうち mid_score が最大の候補の添字を返す" },
  "処理": ["先頭から見て、mid_score が最大で最初に現れた候補を選ぶ（同点は先頭を優先する）"],
  "引数": { "candidates": "evaluate_midgame の結果" },
  "戻り値": { "optional<size_t>": "候補の添字。候補が無い時は空" },
  "副作用": "なし"
}
*/
std::optional<std::size_t> select_best_midgame_candidate(
    const std::vector<CandidateEvaluation>& candidates) {
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (!best || candidates[i].mid_score > candidates[*best].mid_score) {
            best = i;
        }
    }
    return best;
}

/*
{
  "責務": { "contribution_difference": "2 つの寄与の feature ごとの差（lhs - rhs）を作る" },
  "処理": ["各 feature について lhs の値から rhs の値を引く"],
  "引数": {
    "lhs": "引かれる側の寄与",
    "rhs": "引く側の寄与"
  },
  "戻り値": { "CandidateContributions": "feature ごとの差。total() は lhs.total() - rhs.total() と一致する" },
  "副作用": "なし"
}
*/
CandidateContributions contribution_difference(
    const CandidateContributions& lhs,
    const CandidateContributions& rhs) {
    CandidateContributions d{};
    d.openness = lhs.openness - rhs.openness;
    d.opp_mobility = lhs.opp_mobility - rhs.opp_mobility;
    d.pass_pressure = lhs.pass_pressure - rhs.pass_pressure;
    d.reply_openness = lhs.reply_openness - rhs.reply_openness;
    d.potential = lhs.potential - rhs.potential;
    d.frontier = lhs.frontier - rhs.frontier;
    d.corner = lhs.corner - rhs.corner;
    d.corner_concession = lhs.corner_concession - rhs.corner_concession;
    d.x_risk = lhs.x_risk - rhs.x_risk;
    d.c_risk = lhs.c_risk - rhs.c_risk;
    d.edge = lhs.edge - rhs.edge;
    d.stable = lhs.stable - rhs.stable;
    d.forced_pressure = lhs.forced_pressure - rhs.forced_pressure;
    d.quiet = lhs.quiet - rhs.quiet;
    d.disc_gain = lhs.disc_gain - rhs.disc_gain;
    d.disc_difference = lhs.disc_difference - rhs.disc_difference;
    d.frontier_normalized = lhs.frontier_normalized - rhs.frontier_normalized;
    d.exposure = lhs.exposure - rhs.exposure;
    d.flip_cost = lhs.flip_cost - rhs.flip_cost;
    return d;
}

/*
{
  "責務": { "rank_midgame_candidates": "評価結果を mid_score の大きい順に並べ、最善手との差分を付ける" },
  "処理": [
    "mid_score が有限であることを検査する",
    "mid_score が最大の候補を最善とする（同点は元の添字が小さい方を先にする）",
    "各候補について最善との差（mid_score と feature ごとの寄与）を求める",
    "mid_score の大きい順に並べて返す"
  ],
  "引数": { "candidates": "evaluate_midgame の結果（mid_score は有限であること）" },
  "戻り値": { "vector<CandidateDelta>": "順位順の差分の列。候補が無い時は空" },
  "副作用": "なし",
  "エラー": { "std::domain_error": "候補の mid_score が有限でない時（念のための検査）" },
  "補足": ["先頭の要素の index は select_best_midgame_candidate と一致する"]
}
*/
std::vector<CandidateDelta> rank_midgame_candidates(
    const std::vector<CandidateEvaluation>& candidates) {
    std::vector<CandidateDelta> ranked;
    if (candidates.empty()) {
        return ranked;
    }
    for (const auto& candidate : candidates) {
        if (!std::isfinite(candidate.mid_score)) {
            throw std::domain_error("midgame: candidate mid_score is not finite");
        }
    }

    // 添字の列を mid_score の降順・添字の昇順で並べ、先頭を最善とする
    std::vector<std::size_t> order(candidates.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&candidates](std::size_t lhs, std::size_t rhs) {
        return candidates[lhs].mid_score > candidates[rhs].mid_score;
    });

    const CandidateEvaluation& best = candidates[order.front()];
    ranked.reserve(order.size());
    for (std::size_t index : order) {
        const CandidateEvaluation& candidate = candidates[index];
        CandidateDelta delta;
        delta.index = index;
        delta.mid_score = candidate.mid_score;
        delta.delta_from_best = candidate.mid_score - best.mid_score;
        delta.contribution_delta_from_best =
            contribution_difference(candidate.contributions, best.contributions);
        ranked.push_back(delta);
    }
    return ranked;
}

/*
{
  "責務": { "phase_weighted_midgame_score": "mid_score に phase の中盤 weight を掛け、phase の重み付きの中盤スコアにする" },
  "処理": [
    "blend の各 weight が 0 以上 1 以下で有限であることを検査する",
    "mid_score に blend.midgame_weight を掛けて返す"
  ],
  "引数": {
    "mid_score": "中盤評価の合計（有限であること）",
    "blend": "局面の phase の weight（PhaseBlend）"
  },
  "戻り値": { "double": "midgame_weight * mid_score" },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "blend の weight が範囲外・非有限の時",
    "std::domain_error": "mid_score または結果が有限でない時"
  },
  "補足": ["同じ局面の候補はすべて同じ係数で掛かるため、候補の順位は変わらない（phase は比較の尺度を決めるだけ）"]
}
*/
double phase_weighted_midgame_score(double mid_score, const phase::PhaseBlend& blend) {
    const std::array<double, 4> weights{
        blend.opening_weight, blend.midgame_weight, blend.parity_weight, blend.late_weight};
    for (double weight : weights) {
        if (!std::isfinite(weight) || weight < 0.0 || weight > 1.0) {
            throw std::invalid_argument("midgame: phase weight must be finite and in [0, 1]");
        }
    }
    if (!std::isfinite(mid_score)) {
        throw std::domain_error("midgame: mid_score is not finite");
    }
    const double weighted = blend.midgame_weight * mid_score;
    if (!std::isfinite(weighted)) {
        throw std::domain_error("midgame: weighted score is not finite");
    }
    return weighted;
}

/*
{
  "責務": { "midgame_diagnostic_fields": "候補 1 手の診断値を、名前付きの数値の列として並べる（ログや inspect 用）" },
  "処理": [
    "raw feature を midgame.raw.* の名前で並べる（無効な任意項目は含めない）",
    "寄与を midgame.contribution.* の名前で並べる",
    "midgame.mid_score を最後に付ける"
  ],
  "引数": { "evaluation": "診断する候補の評価結果" },
  "戻り値": { "vector<pair<string,double>>": "名前と数値の組" },
  "副作用": "なし"
}
*/
std::vector<std::pair<std::string, double>> midgame_diagnostic_fields(
    const CandidateEvaluation& evaluation) {
    const CandidateFeatures& f = evaluation.features;
    const CandidateContributions& c = evaluation.contributions;

    std::vector<std::pair<std::string, double>> fields{
        {"midgame.raw.flipped_count", static_cast<double>(f.flipped_count)},
        {"midgame.raw.openness_unique_post", static_cast<double>(f.openness_unique_post)},
        {"midgame.raw.openness_normalized", f.openness_normalized},
        {"midgame.raw.is_zero_openness", f.is_zero_openness ? 1.0 : 0.0},
        {"midgame.raw.opp_mobility", static_cast<double>(f.opp_mobility)},
        {"midgame.raw.potential_delta", static_cast<double>(f.potential_delta)},
        {"midgame.raw.frontier_delta", static_cast<double>(f.frontier_delta)},
        {"midgame.raw.corner_gain", static_cast<double>(f.corner_gain)},
        {"midgame.raw.opponent_corner_count", static_cast<double>(f.opponent_corner_count)},
        {"midgame.raw.corner_concession", static_cast<double>(f.corner_concession)},
        {"midgame.raw.unsafe_x", static_cast<double>(f.unsafe_x)},
        {"midgame.raw.unsafe_c", static_cast<double>(f.unsafe_c)},
        {"midgame.raw.safe_edge", static_cast<double>(f.safe_edge)},
        {"midgame.raw.stable_delta", static_cast<double>(f.stable_delta)},
        {"midgame.raw.forced_pressure", f.forced_pressure ? 1.0 : 0.0},
        {"midgame.raw.disc_difference", static_cast<double>(f.disc_difference)},
        {"midgame.raw.own_frontier", static_cast<double>(f.own_frontier)},
        {"midgame.raw.opp_frontier", static_cast<double>(f.opp_frontier)},
        {"midgame.raw.own_frontier_before", static_cast<double>(f.own_frontier_before)},
        {"midgame.raw.opp_frontier_before", static_cast<double>(f.opp_frontier_before)},
        {"midgame.raw.opp_frontier_delta", static_cast<double>(f.opp_frontier_delta)},
        {"midgame.raw.frontier_ratio", f.frontier_ratio},
        {"midgame.raw.frontier_normalized_difference", f.frontier_normalized_difference},
        {"midgame.raw.frontier_delta_normalized", f.frontier_delta_normalized},
        {"midgame.raw.exposed_new", static_cast<double>(f.exposed_new)},
        {"midgame.raw.exposure_normalized", f.exposure_normalized},
        {"midgame.raw.flip_cost", f.flip_cost},
        {"midgame.raw.board_area", static_cast<double>(f.board_area)},
    };
    if (f.openness_sum_pre) {
        fields.emplace_back("midgame.raw.openness_sum_pre", static_cast<double>(*f.openness_sum_pre));
    }
    if (f.opp_best_openness) {
        fields.emplace_back("midgame.raw.opp_best_openness", static_cast<double>(*f.opp_best_openness));
    }

    fields.insert(fields.end(), {
        {"midgame.contribution.openness", c.openness},
        {"midgame.contribution.opp_mobility", c.opp_mobility},
        {"midgame.contribution.pass_pressure", c.pass_pressure},
        {"midgame.contribution.reply_openness", c.reply_openness},
        {"midgame.contribution.potential", c.potential},
        {"midgame.contribution.frontier", c.frontier},
        {"midgame.contribution.corner", c.corner},
        {"midgame.contribution.corner_concession", c.corner_concession},
        {"midgame.contribution.x_risk", c.x_risk},
        {"midgame.contribution.c_risk", c.c_risk},
        {"midgame.contribution.edge", c.edge},
        {"midgame.contribution.stable", c.stable},
        {"midgame.contribution.forced_pressure", c.forced_pressure},
        {"midgame.contribution.quiet", c.quiet},
        {"midgame.contribution.disc_gain", c.disc_gain},
        {"midgame.contribution.disc_difference", c.disc_difference},
        {"midgame.contribution.frontier_normalized", c.frontier_normalized},
        {"midgame.contribution.exposure", c.exposure},
        {"midgame.contribution.flip_cost", c.flip_cost},
        {"midgame.mid_score", evaluation.mid_score},
    });
    return fields;
}

}  // namespace kadoka::othello::midgame
