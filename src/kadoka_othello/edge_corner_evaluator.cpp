#include "kadoka_othello/edge_corner_evaluator.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>

#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::edge_corner {
namespace {

// 評価 scale の識別子（ScoreValue の scale_id に入れる）
constexpr const char* kScaleId = "edge_corner.v1";

// 8x8 盤面の一辺（この評価器は 8x8 専用）
constexpr std::size_t kBoardSize = 8;

// 隅の添字の順（0 = (0,0)、1 = (0,7)、2 = (7,0)、3 = (7,7)）
constexpr std::array<Position, 4> kCorners{{
    Position{0, 0},
    Position{0, 7},
    Position{7, 0},
    Position{7, 7},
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
        throw std::invalid_argument(std::string("edge_corner: ") + name + " must be finite");
    }
}

/*
{
  "責務": { "require_8x8": "盤面が 8x8 であることを確認する。他の大きさは参照実装へ振り分けるため、ここでは拒否する" },
  "引数": { "board": "確認する盤面" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面の一辺が 8 でない時" }
}
*/
void require_8x8(const Board& board) {
    if (board.size() != kBoardSize) {
        throw std::invalid_argument("edge_corner: only 8x8 boards are supported");
    }
}

/*
{
  "責務": { "corner_index_of": "マスが隅なら、その添字（kCorners の順）を返す" },
  "引数": { "position": "調べるマス" },
  "戻り値": { "optional<size_t>": "隅なら添字、隅でなければ空" },
  "副作用": "なし"
}
*/
std::optional<std::size_t> corner_index_of(Position position) {
    for (std::size_t i = 0; i < kCorners.size(); ++i) {
        if (kCorners[i] == position) {
            return i;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "corner_legal_flags": "指定した手番の側が、空きの隅へ打てるかを 4 隅ぶん求める" },
  "処理": [
    "各隅が空きで、rules::is_legal_move で合法かを見る"
  ],
  "引数": {
    "board": "判定する盤面",
    "player": "打つ側"
  },
  "戻り値": { "array<bool,4>": "隅ごとに打てるなら true（kCorners の順）" },
  "副作用": "なし"
}
*/
std::array<bool, 4> corner_legal_flags(const Board& board, Player player) {
    std::array<bool, 4> flags{};
    for (std::size_t i = 0; i < kCorners.size(); ++i) {
        flags[i] = board.at(kCorners[i]) == Cell::Empty && rules::is_legal_move(board, kCorners[i], player);
    }
    return flags;
}

/*
{
  "責務": { "count_true": "真の値の数を数える" },
  "引数": { "flags": "判定する配列" },
  "戻り値": { "size_t": "true の数" },
  "副作用": "なし"
}
*/
std::size_t count_true(const std::array<bool, 4>& flags) {
    std::size_t count = 0;
    for (const bool flag : flags) {
        if (flag) {
            ++count;
        }
    }
    return count;
}

/*
{
  "責務": { "associated_corner_of": "X/C のマスに対応する隅を求める（X と C 以外は空）" },
  "処理": [
    "X（斜め隣）は行と列がそれぞれ 1 なら 0、6 なら 7 の隅にする",
    "C（辺の隣）は、辺の行（0 か 7）なら同じ行で列を 1 なら 0、6 なら 7 の隅にする。辺の列の時は逆にする"
  ],
  "引数": { "position": "X/C のマス" },
  "戻り値": { "optional<Position>": "対応する隅。X/C でなければ空" },
  "副作用": "なし"
}
*/
std::optional<Position> associated_corner_of(Position position) {
    const EdgeCategory category = classify_edge_square(position);
    if (category == EdgeCategory::XSquare) {
        return Position{position.row == 1 ? 0u : 7u, position.col == 1 ? 0u : 7u};
    }
    if (category == EdgeCategory::CSquare) {
        if (position.row == 0 || position.row == 7) {
            return Position{position.row, position.col == 1 ? 0u : 7u};
        }
        return Position{position.row == 1 ? 0u : 7u, position.col};
    }
    return std::nullopt;
}

/*
{
  "責務": { "corner_owner_of": "隅の石の所有者を、手番側から見た区分にする" },
  "引数": {
    "board": "盤面",
    "corner": "調べる隅",
    "side": "手番のプレイヤー"
  },
  "戻り値": { "CornerOwner": "空き・手番側・相手のどれか" },
  "副作用": "なし"
}
*/
CornerOwner corner_owner_of(const Board& board, Position corner, Player side) {
    const Cell cell = board.at(corner);
    if (cell == Cell::Empty) {
        return CornerOwner::Empty;
    }
    return cell == to_cell(side) ? CornerOwner::Own : CornerOwner::Opponent;
}

/*
{
  "責務": { "ConnectedEdge": "隅から連続する辺の石を数えた結果を保持する（手番側と相手の別）" },
  "フィールド": {
    "own": "手番側の石で、手番側の隅から連続するもの（隅は含まない）",
    "opp": "相手の石で、相手の隅から連続するもの（隅は含まない）",
    "own_squares": "own に数えたマスの印（重複を避けるため。row * 8 + col）",
    "opp_squares": "opp に数えたマスの印"
  }
}
*/
struct ConnectedEdge {
    std::size_t own{0};
    std::size_t opp{0};
    std::array<bool, 64> own_squares{};
    std::array<bool, 64> opp_squares{};
};

/*
{
  "責務": { "count_connected_edges": "各隅から辺に沿って、同じ色の石が途切れるまでの数を数える" },
  "処理": [
    "隅の石の色が手番側か相手かを見る。空きの隅は数えない",
    "隅から辺の 2 方向へ 1 マスずつ進み、隅と同じ色の石が続く間だけ数える（隅の反対側の隅に届く前に止める）",
    "既に数えたマスは再び数えない（両端の隅が同じ色で辺が埋まる時の二重計数を防ぐ）"
  ],
  "引数": {
    "board": "盤面",
    "side": "手番のプレイヤー"
  },
  "戻り値": { "ConnectedEdge": "手番側と相手の、隅から連続する辺の石数" },
  "副作用": "なし"
}
*/
ConnectedEdge count_connected_edges(const Board& board, Player side) {
    ConnectedEdge result;
    for (const Position corner : kCorners) {
        const Cell corner_cell = board.at(corner);
        if (corner_cell == Cell::Empty) {
            continue;
        }
        const bool own = corner_cell == to_cell(side);
        auto& squares = own ? result.own_squares : result.opp_squares;
        std::size_t& count = own ? result.own : result.opp;

        // 辺の 2 方向（行方向と列方向）へ進む
        const int dr = corner.row == 0 ? 1 : -1;
        const int dc = corner.col == 0 ? 1 : -1;
        const std::array<std::pair<int, int>, 2> steps{{{0, dc}, {dr, 0}}};
        for (const auto [sr, sc] : steps) {
            for (std::size_t k = 1; k < kBoardSize - 1; ++k) {
                const auto row = static_cast<long long>(corner.row) + static_cast<long long>(sr) * static_cast<long long>(k);
                const auto col = static_cast<long long>(corner.col) + static_cast<long long>(sc) * static_cast<long long>(k);
                const Position p{static_cast<std::size_t>(row), static_cast<std::size_t>(col)};
                if (board.at(p) != corner_cell) {
                    break;
                }
                const std::size_t key = p.row * kBoardSize + p.col;
                if (!squares[key]) {
                    squares[key] = true;
                    ++count;
                }
            }
        }
    }
    return result;
}

/*
{
  "責務": { "count_edge_gaps": "辺の上で、両隣が埋まった空きマスの数を数える（隅を両端に含む辺の上で数える）" },
  "処理": [
    "上下左右の 4 本の辺について、隅の隣から反対側の隅の隣までを 1 マスずつ見る",
    "空きマスで、辺に沿った両隣が空きでないものを 1 つ数える"
  ],
  "引数": { "board": "盤面" },
  "戻り値": { "size_t": "辺の空きの数" },
  "副作用": "なし"
}
*/
std::size_t count_edge_gaps(const Board& board) {
    std::size_t gaps = 0;
    for (std::size_t i = 1; i + 1 < kBoardSize; ++i) {
        const std::array<std::array<Position, 3>, 4> lines{{
            {Position{0, i - 1}, Position{0, i}, Position{0, i + 1}},
            {Position{7, i - 1}, Position{7, i}, Position{7, i + 1}},
            {Position{i - 1, 0}, Position{i, 0}, Position{i + 1, 0}},
            {Position{i - 1, 7}, Position{i, 7}, Position{i + 1, 7}},
        }};
        for (const auto& line : lines) {
            if (board.at(line[1]) == Cell::Empty && board.at(line[0]) != Cell::Empty &&
                board.at(line[2]) != Cell::Empty) {
                ++gaps;
            }
        }
    }
    return gaps;
}

/*
{
  "責務": { "count_dangerous_edge": "手番側の辺の石のうち、隅から連続せず、辺の上で隣に空きがあるものを数える（EdgeOther のみ）" },
  "処理": [
    "手番側の石で、EdgeOther のマスにあり、連続した辺の印が無いものを選ぶ",
    "辺に沿った両隣（隅の方向と反対方向）のどちらかが空きなら危険とする"
  ],
  "引数": {
    "board": "盤面",
    "side": "手番のプレイヤー",
    "connected": "隅から連続する辺の石の印"
  },
  "戻り値": { "size_t": "危険な辺の石の数" },
  "副作用": "なし"
}
*/
std::size_t count_dangerous_edge(const Board& board, Player side, const ConnectedEdge& connected) {
    std::size_t dangerous = 0;
    for (std::size_t row = 0; row < kBoardSize; ++row) {
        for (std::size_t col = 0; col < kBoardSize; ++col) {
            const Position p{row, col};
            if (classify_edge_square(p) != EdgeCategory::EdgeOther || board.at(p) != to_cell(side)) {
                continue;
            }
            if (connected.own_squares[row * kBoardSize + col]) {
                continue;
            }
            // 辺に沿った隣：上下の辺なら左右、左右の辺なら上下
            std::array<Position, 2> neighbors{};
            if (row == 0 || row == 7) {
                neighbors = {Position{row, col - 1}, Position{row, col + 1}};
            } else {
                neighbors = {Position{row - 1, col}, Position{row + 1, col}};
            }
            for (const Position neighbor : neighbors) {
                if (board.in_bounds(neighbor) && board.at(neighbor) == Cell::Empty) {
                    ++dangerous;
                    break;
                }
            }
        }
    }
    return dangerous;
}

/*
{
  "責務": { "count_edge_takeover_moves": "相手が打てる手のうち、隅を除く辺の上のものを数える" },
  "引数": { "moves": "相手の合法手" },
  "戻り値": { "size_t": "辺（隅を除く）の上の手の数" },
  "副作用": "なし"
}
*/
std::size_t count_edge_takeover_moves(const std::vector<Position>& moves) {
    std::size_t count = 0;
    for (const Position move : moves) {
        const EdgeCategory category = classify_edge_square(move);
        if (category == EdgeCategory::EdgeOther || category == EdgeCategory::CSquare) {
            ++count;
        }
    }
    return count;
}

/*
{
  "責務": { "category_text": "区分を診断用の英単語にする" },
  "引数": { "category": "区分" },
  "戻り値": { "string": "none・corner・x_square・c_square・edge_other のどれか" },
  "副作用": "なし"
}
*/
std::string category_text(EdgeCategory category) {
    switch (category) {
        case EdgeCategory::Corner:
            return "corner";
        case EdgeCategory::XSquare:
            return "x_square";
        case EdgeCategory::CSquare:
            return "c_square";
        case EdgeCategory::EdgeOther:
            return "edge_other";
        case EdgeCategory::None:
            break;
    }
    return "none";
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
  "責務": { "evaluate_with_board": "盤面を検査済みとして、候補 1 手の隅・X/C・辺の評価を行う（evaluate_edge_corner と evaluate_edge_corner_candidate の共通部分）" },
  "処理": [
    "手の合法性を確かめ、着手前の隅の打てる状態を求める",
    "着手後の盤面で、隅の所有と相手・手番側が打てる隅を数え、譲渡・拒否・脅しを求める",
    "X/C なら対応する隅の状態から危険・安全を判定する",
    "着手後の盤面で、隅から連続する辺の石・辺の空き・危険な辺の石・相手の辺への手を数える",
    "寄与を weight で作り、raw_score と ScoreValue にする"
  ],
  "引数": {
    "board": "評価する局面の盤面（8x8・検査済み）",
    "side": "手番のプレイヤー",
    "move": "評価する候補手",
    "config": "評価の設定（呼び出し前に検査済み）"
  },
  "戻り値": { "CandidateEdgeCorner": "候補の評価結果" },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "move が合法手でない時",
    "std::domain_error": "raw_score が有限でない時"
  }
}
*/
CandidateEdgeCorner evaluate_with_board(
    const Board& board,
    Player side,
    Position move,
    const EdgeCornerConfig& config) {
    if (!rules::is_legal_move(board, move, side)) {
        throw std::invalid_argument("edge_corner: move is not legal");
    }

    CandidateEdgeCorner result;
    result.move = move;
    result.category = classify_edge_square(move);

    // 着手前の隅の状態（相手が打てる隅の基準）
    const Player next = opponent(side);
    const std::array<bool, 4> opp_before = corner_legal_flags(board, next);

    // 着手後の盤面
    Board after = board;
    if (!rules::apply_move(after, move, side)) {
        throw std::invalid_argument("edge_corner: failed to apply move");
    }
    const std::array<bool, 4> opp_after = corner_legal_flags(after, next);
    const std::array<bool, 4> own_after = corner_legal_flags(after, side);

    result.corner_gain = corner_index_of(move).has_value() ? 1 : 0;
    result.opp_corner_access_before = count_true(opp_before);
    result.opp_corner_access_after = count_true(opp_after);
    result.own_corner_access_after = count_true(own_after);

    std::size_t concession = 0;
    std::size_t denial = 0;
    std::size_t forcing = 0;
    for (std::size_t i = 0; i < kCorners.size(); ++i) {
        if (opp_after[i] && !opp_before[i]) {
            ++concession;
        }
        if (opp_before[i] && !opp_after[i]) {
            ++denial;
        }
        if (own_after[i] && !opp_after[i]) {
            ++forcing;
        }
        const CornerOwner owner = corner_owner_of(after, kCorners[i], side);
        if (owner == CornerOwner::Own) {
            ++result.own_corners_after;
        } else if (owner == CornerOwner::Opponent) {
            ++result.opp_corners_after;
        }
    }
    result.corner_concession = concession;
    result.corner_denial = denial;
    result.corner_forcing = forcing;

    // X/C の安全性：隅が空で、着手後に相手が隅へ打てるなら危険
    const std::optional<Position> corner = associated_corner_of(move);
    result.is_xc = corner.has_value();
    if (corner.has_value()) {
        result.associated_corner = corner;
        result.associated_corner_owner_after = corner_owner_of(after, *corner, side);
        const std::size_t index = *corner_index_of(*corner);
        const bool corner_empty_before = board.at(*corner) == Cell::Empty;
        result.xc_unsafe = corner_empty_before && opp_after[index];
        result.xc_safe = !result.xc_unsafe;
    }

    // 辺の構造（着手後の盤面）
    const ConnectedEdge connected = count_connected_edges(after, side);
    result.corner_connected_own = connected.own;
    result.corner_connected_opp = connected.opp;
    result.edge_gap_count = count_edge_gaps(after);
    result.dangerous_edge_count = count_dangerous_edge(after, side, connected);
    result.edge_takeover_opp_moves = count_edge_takeover_moves(rules::legal_moves(after, next));

    // 他の評価と組み合わせるための入力
    result.interaction.corner_race =
        static_cast<int>(result.own_corner_access_after) - static_cast<int>(result.opp_corner_access_after);
    if (result.xc_unsafe) {
        result.interaction.xc_safety = -1;
    } else if (result.is_xc) {
        result.interaction.xc_safety = 1;
    }
    result.interaction.edge_stability =
        static_cast<int>(result.corner_connected_own) - static_cast<int>(result.dangerous_edge_count);

    // 寄与（weight を掛ける。符号は手番側から見た有利・不利）
    const EdgeCornerWeights& w = config.weights;
    EdgeCornerContributions& c = result.contributions;
    c.corner_gain = w.corner_gain * static_cast<double>(result.corner_gain);
    c.corner_concession = -w.corner_concession * static_cast<double>(result.corner_concession);
    c.corner_denial = w.corner_denial * static_cast<double>(result.corner_denial);
    c.corner_forcing = w.corner_forcing * static_cast<double>(result.corner_forcing);
    c.unsafe_xc = result.xc_unsafe ? -w.unsafe_xc : 0.0;
    c.safe_xc = (result.is_xc && result.xc_safe) ? w.safe_xc : 0.0;
    c.corner_connected_edge = w.corner_connected_edge *
                              (static_cast<double>(result.corner_connected_own) -
                               static_cast<double>(result.corner_connected_opp));
    c.edge_gap = -w.edge_gap * static_cast<double>(result.edge_gap_count);
    c.dangerous_edge = -w.dangerous_edge * static_cast<double>(result.dangerous_edge_count);
    c.edge_takeover = -w.edge_takeover * static_cast<double>(result.edge_takeover_opp_moves);

    result.raw_score = c.corner_gain + c.corner_concession + c.corner_denial + c.corner_forcing + c.unsafe_xc +
                       c.safe_xc + c.corner_connected_edge + c.edge_gap + c.dangerous_edge + c.edge_takeover;
    if (!std::isfinite(result.raw_score)) {
        throw std::domain_error("edge_corner: raw_score is not finite");
    }

    result.score.value = result.raw_score;
    result.score.semantic = ScoreSemantic::Heuristic;
    result.score.perspective = ScorePerspective::SideToMove;
    result.score.certainty = ScoreCertainty::Estimated;
    result.score.scale_id = kScaleId;
    return result;
}

}  // namespace

void validate_edge_corner_config(const EdgeCornerConfig& config) {
    if (config.profile_id.empty()) {
        throw std::invalid_argument("edge_corner: profile_id must not be empty");
    }
    for (const char c : config.profile_id) {
        if (!is_identifier_char(c)) {
            throw std::invalid_argument("edge_corner: profile_id has an invalid character");
        }
    }
    if (config.profile_version < 1) {
        throw std::invalid_argument("edge_corner: profile_version must be 1 or more");
    }
    const EdgeCornerWeights& w = config.weights;
    require_finite(w.corner_gain, "corner_gain");
    require_finite(w.corner_concession, "corner_concession");
    require_finite(w.corner_denial, "corner_denial");
    require_finite(w.corner_forcing, "corner_forcing");
    require_finite(w.unsafe_xc, "unsafe_xc");
    require_finite(w.safe_xc, "safe_xc");
    require_finite(w.corner_connected_edge, "corner_connected_edge");
    require_finite(w.edge_gap, "edge_gap");
    require_finite(w.dangerous_edge, "dangerous_edge");
    require_finite(w.edge_takeover, "edge_takeover");
}

EdgeCategory classify_edge_square(Position position) {
    if (position.row >= kBoardSize || position.col >= kBoardSize) {
        throw std::invalid_argument("edge_corner: position is outside the 8x8 board");
    }
    const bool row_edge = position.row == 0 || position.row == 7;
    const bool col_edge = position.col == 0 || position.col == 7;
    const bool row_near = position.row == 1 || position.row == 6;
    const bool col_near = position.col == 1 || position.col == 6;

    if (row_edge && col_edge) {
        return EdgeCategory::Corner;
    }
    if (row_near && col_near) {
        return EdgeCategory::XSquare;
    }
    if ((row_edge && col_near) || (col_edge && row_near)) {
        return EdgeCategory::CSquare;
    }
    if (row_edge || col_edge) {
        return EdgeCategory::EdgeOther;
    }
    return EdgeCategory::None;
}

CandidateEdgeCorner evaluate_edge_corner_candidate(
    const Board& board,
    Player side,
    Position move,
    const EdgeCornerConfig& config) {
    validate_edge_corner_config(config);
    require_8x8(board);
    return evaluate_with_board(board, side, move, config);
}

std::vector<CandidateEdgeCorner> evaluate_edge_corner(
    const Board& board,
    Player side,
    const EdgeCornerConfig& config) {
    validate_edge_corner_config(config);
    require_8x8(board);
    const std::vector<Position> legal = rules::legal_moves(board, side);

    std::vector<CandidateEdgeCorner> results;
    results.reserve(legal.size());
    for (const Position move : legal) {
        results.push_back(evaluate_with_board(board, side, move, config));
    }
    return results;
}

std::optional<std::size_t> select_best_edge_corner_candidate(const std::vector<CandidateEdgeCorner>& candidates) {
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (!best || candidates[i].raw_score > candidates[*best].raw_score) {
            best = i;
        }
    }
    return best;
}

std::vector<AIDiagnostic> edge_corner_diagnostics(const CandidateEdgeCorner& evaluation) {
    std::vector<AIDiagnostic> out;
    const auto add = [&out](const char* key, std::string value) {
        out.push_back(AIDiagnostic{key, std::move(value)});
    };
    const auto position_text = [](const std::optional<Position>& position) {
        if (!position.has_value()) {
            return std::string("-");
        }
        return std::to_string(position->row) + "," + std::to_string(position->col);
    };
    const auto owner_text = [](CornerOwner owner) {
        switch (owner) {
            case CornerOwner::Own:
                return std::string("own");
            case CornerOwner::Opponent:
                return std::string("opponent");
            case CornerOwner::Empty:
                break;
        }
        return std::string("empty");
    };

    add("edge_corner.category", category_text(evaluation.category));
    add("edge_corner.corner_gain", std::to_string(evaluation.corner_gain));
    add("edge_corner.own_corners_after", std::to_string(evaluation.own_corners_after));
    add("edge_corner.opp_corners_after", std::to_string(evaluation.opp_corners_after));
    add("edge_corner.opp_corner_access_before", std::to_string(evaluation.opp_corner_access_before));
    add("edge_corner.opp_corner_access_after", std::to_string(evaluation.opp_corner_access_after));
    add("edge_corner.own_corner_access_after", std::to_string(evaluation.own_corner_access_after));
    add("edge_corner.corner_concession", std::to_string(evaluation.corner_concession));
    add("edge_corner.corner_denial", std::to_string(evaluation.corner_denial));
    add("edge_corner.corner_forcing", std::to_string(evaluation.corner_forcing));
    add("edge_corner.is_xc", evaluation.is_xc ? "1" : "0");
    add("edge_corner.associated_corner", position_text(evaluation.associated_corner));
    add("edge_corner.associated_corner_owner", owner_text(evaluation.associated_corner_owner_after));
    add("edge_corner.xc_unsafe", evaluation.xc_unsafe ? "1" : "0");
    add("edge_corner.xc_safe", evaluation.xc_safe ? "1" : "0");
    add("edge_corner.corner_connected_own", std::to_string(evaluation.corner_connected_own));
    add("edge_corner.corner_connected_opp", std::to_string(evaluation.corner_connected_opp));
    add("edge_corner.edge_gap_count", std::to_string(evaluation.edge_gap_count));
    add("edge_corner.dangerous_edge_count", std::to_string(evaluation.dangerous_edge_count));
    add("edge_corner.edge_takeover_opp_moves", std::to_string(evaluation.edge_takeover_opp_moves));
    add("edge_corner.interaction.corner_race", std::to_string(evaluation.interaction.corner_race));
    add("edge_corner.interaction.xc_safety", std::to_string(evaluation.interaction.xc_safety));
    add("edge_corner.interaction.edge_stability", std::to_string(evaluation.interaction.edge_stability));
    add("edge_corner.contribution.corner_gain", fixed6(evaluation.contributions.corner_gain));
    add("edge_corner.contribution.corner_concession", fixed6(evaluation.contributions.corner_concession));
    add("edge_corner.contribution.corner_denial", fixed6(evaluation.contributions.corner_denial));
    add("edge_corner.contribution.corner_forcing", fixed6(evaluation.contributions.corner_forcing));
    add("edge_corner.contribution.unsafe_xc", fixed6(evaluation.contributions.unsafe_xc));
    add("edge_corner.contribution.safe_xc", fixed6(evaluation.contributions.safe_xc));
    add("edge_corner.contribution.corner_connected_edge", fixed6(evaluation.contributions.corner_connected_edge));
    add("edge_corner.contribution.edge_gap", fixed6(evaluation.contributions.edge_gap));
    add("edge_corner.contribution.dangerous_edge", fixed6(evaluation.contributions.dangerous_edge));
    add("edge_corner.contribution.edge_takeover", fixed6(evaluation.contributions.edge_takeover));
    add("edge_corner.score", fixed6(evaluation.raw_score));
    return out;
}

}  // namespace kadoka::othello::edge_corner
