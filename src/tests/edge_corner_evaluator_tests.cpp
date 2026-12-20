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
#include "kadoka_othello/edge_corner_evaluator.hpp"
#include "kadoka_othello/rules.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::edge_corner;

namespace {

/*
{
  "責務": { "board_from_rows": "8 行の文字列（. 空き・B 黒・W 白）から盤面を作る（合成の局面だけを使う）" },
  "引数": { "rows": "8 行の盤面の文字列" },
  "戻り値": { "Board": "作った盤面" }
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
  "責務": { "find_candidate": "候補手の評価を手で探す（無ければ例外）" },
  "引数": { "list": "評価の一覧", "move": "探す手" },
  "戻り値": { "CandidateEdgeCorner": "見つかった評価への参照" }
}
*/
const CandidateEdgeCorner& find_candidate(const std::vector<CandidateEdgeCorner>& list, Position move) {
    for (const CandidateEdgeCorner& candidate : list) {
        if (candidate.move == move) {
            return candidate;
        }
    }
    throw std::runtime_error("candidate not found");
}

/*
{
  "責務": { "require_throws": "動作が例外を投げることを確認する" },
  "引数": { "action": "確認する動作" }
}
*/
void require_throws(const std::function<void()>& action) {
    bool thrown = false;
    try {
        action();
    } catch (const std::exception&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

/*
{
  "責務": { "near": "2 つの実数がほぼ等しいかを判定する" },
  "引数": { "lhs": "左", "rhs": "右" },
  "戻り値": { "bool": "差が 1e-9 以下なら true" }
}
*/
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) <= 1e-9;
}

/*
{
  "責務": { "transform_position": "8x8 の 8 通りの対称変換（回転 k 回、必要なら左右反転）で位置を写す" },
  "引数": {
    "p": "写す位置",
    "rotations": "90 度回転の回数（0 ～ 3）",
    "mirror": "左右反転するか"
  },
  "戻り値": { "Position": "写した位置" }
}
*/
Position transform_position(Position p, int rotations, bool mirror) {
    for (int i = 0; i < rotations; ++i) {
        p = Position{p.col, 7 - p.row};
    }
    if (mirror) {
        p = Position{p.row, 7 - p.col};
    }
    return p;
}

/*
{
  "責務": { "transform_board": "盤面を transform_position と同じ対称変換で写す" },
  "引数": { "board": "写す盤面", "rotations": "回転の回数", "mirror": "左右反転するか" },
  "戻り値": { "Board": "写した盤面" }
}
*/
Board transform_board(const Board& board, int rotations, bool mirror) {
    Board result(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            const Position from{row, col};
            result.set(transform_position(from, rotations, mirror), board.at(from));
        }
    }
    return result;
}

/*
{
  "責務": { "test_classify_squares": "マスの区分（隅・X・C・辺・内側）が仕様どおりか確かめる" }
}
*/
void test_classify_squares() {
    KADOKA_REQUIRE(classify_edge_square(Position{0, 0}) == EdgeCategory::Corner);
    KADOKA_REQUIRE(classify_edge_square(Position{1, 1}) == EdgeCategory::XSquare);
    KADOKA_REQUIRE(classify_edge_square(Position{6, 6}) == EdgeCategory::XSquare);
    KADOKA_REQUIRE(classify_edge_square(Position{0, 1}) == EdgeCategory::CSquare);
    KADOKA_REQUIRE(classify_edge_square(Position{6, 7}) == EdgeCategory::CSquare);
    KADOKA_REQUIRE(classify_edge_square(Position{0, 3}) == EdgeCategory::EdgeOther);
    KADOKA_REQUIRE(classify_edge_square(Position{3, 7}) == EdgeCategory::EdgeOther);
    KADOKA_REQUIRE(classify_edge_square(Position{3, 3}) == EdgeCategory::None);
}

/*
{
  "責務": { "test_corner_gain": "隅を取る手で corner_gain が 1 になり、隅の寄与が weight どおりになる" },
  "処理": ["黒が (0,0) に打つと (0,1) の白を返す局面を作り、(0,0) の評価を確かめる"]
}
*/
void test_corner_gain() {
    const Board board = board_from_rows({
        ".WB.....",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
    });
    const EdgeCornerConfig config{};
    const auto list = evaluate_edge_corner(board, Player::Black, config);
    const CandidateEdgeCorner& corner = find_candidate(list, Position{0, 0});
    KADOKA_REQUIRE(corner.category == EdgeCategory::Corner);
    KADOKA_REQUIRE(corner.corner_gain == 1);
    KADOKA_REQUIRE(corner.own_corners_after == 1);
    KADOKA_REQUIRE(near(corner.contributions.corner_gain, config.weights.corner_gain));
}

/*
{
  "責務": { "test_unsafe_x_concedes_corner": "隅が空の X を打ち、着手後に相手が隅へ打てる時、危険な X として減点する" },
  "処理": [
    "黒が (1,1) に打つと (1,2) の白を返し、白は (2,2) を使って (0,0) へ打てるようになる",
    "corner_concession と unsafe X を確かめる"
  ]
}
*/
void test_unsafe_x_concedes_corner() {
    const Board board = board_from_rows({
        "........",
        "..WB....",
        "..W.....",
        "........",
        "........",
        "........",
        "........",
        "........",
    });
    const EdgeCornerConfig config{};
    const auto list = evaluate_edge_corner(board, Player::Black, config);
    const CandidateEdgeCorner& x = find_candidate(list, Position{1, 1});
    KADOKA_REQUIRE(x.category == EdgeCategory::XSquare);
    KADOKA_REQUIRE(x.is_xc);
    KADOKA_REQUIRE(x.associated_corner.has_value());
    KADOKA_REQUIRE((*x.associated_corner == Position{0, 0}));
    KADOKA_REQUIRE(x.corner_concession == 1);
    KADOKA_REQUIRE(x.xc_unsafe);
    KADOKA_REQUIRE(!x.xc_safe);
    KADOKA_REQUIRE(x.interaction.xc_safety == -1);
    KADOKA_REQUIRE(near(x.contributions.unsafe_xc, -config.weights.unsafe_xc));
    KADOKA_REQUIRE(near(x.contributions.corner_concession, -config.weights.corner_concession));
}

/*
{
  "責務": { "test_safe_x_not_penalized": "同じ形でも相手が隅へ打てない X は安全として扱い、固定の悪手にしない" },
  "処理": ["(2,2) が空の局面で黒が (1,1) に打つと、白は (0,0) へ打てないので安全な X になる"]
}
*/
void test_safe_x_not_penalized() {
    const Board board = board_from_rows({
        "........",
        "..WB....",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
    });
    const EdgeCornerConfig config{};
    const auto list = evaluate_edge_corner(board, Player::Black, config);
    const CandidateEdgeCorner& x = find_candidate(list, Position{1, 1});
    KADOKA_REQUIRE(x.is_xc);
    KADOKA_REQUIRE(x.xc_safe);
    KADOKA_REQUIRE(!x.xc_unsafe);
    KADOKA_REQUIRE(x.corner_concession == 0);
    KADOKA_REQUIRE(x.interaction.xc_safety == 1);
    KADOKA_REQUIRE(near(x.contributions.safe_xc, config.weights.safe_xc));
    KADOKA_REQUIRE(near(x.contributions.unsafe_xc, 0.0));
}

/*
{
  "責務": { "test_unsafe_c_concedes_corner": "隅が空の C を打ち、相手が隅へ打てるようになる時、危険な C として減点する" },
  "処理": [
    "黒が (0,1) に打つと (1,1) の白を返し、白は (0,2) を使って (0,0) へ打てるようになる",
    "C の対応する隅が (0,0) であることも確かめる"
  ]
}
*/
void test_unsafe_c_concedes_corner() {
    const Board board = board_from_rows({
        "..W.....",
        ".W......",
        ".B......",
        "........",
        "........",
        "........",
        "........",
        "........",
    });
    const EdgeCornerConfig config{};
    const auto list = evaluate_edge_corner(board, Player::Black, config);
    const CandidateEdgeCorner& c = find_candidate(list, Position{0, 1});
    KADOKA_REQUIRE(c.category == EdgeCategory::CSquare);
    KADOKA_REQUIRE(c.is_xc);
    KADOKA_REQUIRE((*c.associated_corner == Position{0, 0}));
    KADOKA_REQUIRE(c.xc_unsafe);
    KADOKA_REQUIRE(c.corner_concession == 1);
    KADOKA_REQUIRE(c.associated_corner_owner_after == CornerOwner::Empty);
}

/*
{
  "責務": { "test_safe_c_not_penalized": "C でも、着手後に相手が隅へ打てなければ安全として扱う" },
  "処理": ["(0,2) が空の局面で黒が (0,1) に打つと、白は (0,0) へ打てない"]
}
*/
void test_safe_c_not_penalized() {
    const Board board = board_from_rows({
        "........",
        ".W......",
        ".B......",
        "........",
        "........",
        "........",
        "........",
        "........",
    });
    const EdgeCornerConfig config{};
    const auto list = evaluate_edge_corner(board, Player::Black, config);
    const CandidateEdgeCorner& c = find_candidate(list, Position{0, 1});
    KADOKA_REQUIRE(c.is_xc);
    KADOKA_REQUIRE(c.xc_safe);
    KADOKA_REQUIRE(c.corner_concession == 0);
}

/*
{
  "責務": { "test_corner_connected_edge_and_dangerous_stone": "隅から連続する辺の石を数え、連続しない辺の石を危険として数える" },
  "処理": [
    "黒が (0,0) を取り、(0,1)(0,2) が黒で連続する局面で、(2,4) に打つ手の評価を見る",
    "(0,4) の黒は隅から連続せず、隣に空きがあるので危険な辺の石として数える"
  ]
}
*/
void test_corner_connected_edge_and_dangerous_stone() {
    const Board board = board_from_rows({
        "BBB.B...",
        "....W...",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
    });
    const EdgeCornerConfig config{};
    const auto list = evaluate_edge_corner(board, Player::Black, config);
    const CandidateEdgeCorner& move = find_candidate(list, Position{2, 4});
    KADOKA_REQUIRE(move.corner_connected_own == 2);
    KADOKA_REQUIRE(move.corner_connected_opp == 0);
    KADOKA_REQUIRE(move.dangerous_edge_count == 1);
    KADOKA_REQUIRE(move.interaction.edge_stability == 1);
}

/*
{
  "責務": { "test_edge_gap": "辺の上で両隣が埋まった空きマスを gap として数える" },
  "処理": ["row 0 の (0,1) と (0,3) は両隣が黒で埋まった空きなので、2 つの gap になる"]
}
*/
void test_edge_gap() {
    const Board board = board_from_rows({
        "B.B.B...",
        "....W...",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
    });
    const EdgeCornerConfig config{};
    const auto list = evaluate_edge_corner(board, Player::Black, config);
    const CandidateEdgeCorner& move = find_candidate(list, Position{2, 4});
    KADOKA_REQUIRE(move.edge_gap_count == 2);
    KADOKA_REQUIRE(near(move.contributions.edge_gap, -2.0 * config.weights.edge_gap));
}

/*
{
  "責務": { "test_symmetry_and_color_inversion": "8 通りの対称変換と色の反転で、候補の raw_score と診断の主要な値が変わらない" },
  "処理": [
    "非対称な局面の全合法手について、対称変換後の局面と手で同じ raw_score になることを確かめる",
    "色を反転し手番も入れ替えても同じ raw_score になることを確かめる"
  ]
}
*/
void test_symmetry_and_color_inversion() {
    const Board board = board_from_rows({
        ".WB.....",
        "..W.B...",
        "...B....",
        "........",
        "....W...",
        "........",
        "........",
        "....B...",
    });
    const EdgeCornerConfig config{};
    const auto base = evaluate_edge_corner(board, Player::Black, config);
    KADOKA_REQUIRE(!base.empty());

    for (int rotations = 0; rotations < 4; ++rotations) {
        for (const bool mirror : {false, true}) {
            const Board moved_board = transform_board(board, rotations, mirror);
            for (const CandidateEdgeCorner& candidate : base) {
                const Position moved = transform_position(candidate.move, rotations, mirror);
                const CandidateEdgeCorner other =
                    evaluate_edge_corner_candidate(moved_board, Player::Black, moved, config);
                KADOKA_REQUIRE(near(other.raw_score, candidate.raw_score));
                KADOKA_REQUIRE(other.corner_gain == candidate.corner_gain);
                KADOKA_REQUIRE(other.corner_concession == candidate.corner_concession);
                KADOKA_REQUIRE(other.xc_unsafe == candidate.xc_unsafe);
                KADOKA_REQUIRE(other.edge_gap_count == candidate.edge_gap_count);
                KADOKA_REQUIRE(other.corner_connected_own == candidate.corner_connected_own);
            }
        }
    }

    // 色の反転：黒と白を入れ替え、手番も入れ替える
    Board inverted(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            const Position p{row, col};
            Cell cell = board.at(p);
            if (cell == Cell::Black) {
                cell = Cell::White;
            } else if (cell == Cell::White) {
                cell = Cell::Black;
            }
            inverted.set(p, cell);
        }
    }
    const auto swapped = evaluate_edge_corner(inverted, Player::White, config);
    KADOKA_REQUIRE(swapped.size() == base.size());
    for (const CandidateEdgeCorner& candidate : base) {
        const CandidateEdgeCorner& other = find_candidate(swapped, candidate.move);
        KADOKA_REQUIRE(near(other.raw_score, candidate.raw_score));
    }
}

/*
{
  "責務": { "test_board_sizes": "この評価器は 8x8 だけを受け付け、6 と 10 は参照実装へ振り分けるため拒否する" }
}
*/
void test_board_sizes() {
    const EdgeCornerConfig config{};
    KADOKA_REQUIRE(!evaluate_edge_corner(Board(8), Player::Black, config).empty());
    require_throws([&] { evaluate_edge_corner(Board(6), Player::Black, config); });
    require_throws([&] { evaluate_edge_corner(Board(10), Player::Black, config); });
    require_throws([&] { evaluate_edge_corner_candidate(Board(10), Player::Black, Position{0, 0}, config); });
}

/*
{
  "責務": { "test_invalid_inputs_are_errors": "不正な設定・非合法手・範囲外のマスは例外にする（fail closed）" }
}
*/
void test_invalid_inputs_are_errors() {
    const Board board = board_from_rows({
        ".WB.....",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
    });
    EdgeCornerConfig empty_id{};
    empty_id.profile_id = "";
    require_throws([&] { validate_edge_corner_config(empty_id); });

    EdgeCornerConfig bad_char{};
    bad_char.profile_id = "a b";
    require_throws([&] { validate_edge_corner_config(bad_char); });

    EdgeCornerConfig zero_version{};
    zero_version.profile_version = 0;
    require_throws([&] { validate_edge_corner_config(zero_version); });

    EdgeCornerConfig nan_weight{};
    nan_weight.weights.corner_gain = std::nan("");
    require_throws([&] { validate_edge_corner_config(nan_weight); });

    const EdgeCornerConfig config{};
    require_throws([&] { evaluate_edge_corner_candidate(board, Player::Black, Position{4, 4}, config); });
    require_throws([&] { classify_edge_square(Position{8, 0}); });
}

/*
{
  "責務": { "test_select_best_and_diagnostics": "最大の raw_score の候補を選び、診断に主要なキーを出す" }
}
*/
void test_select_best_and_diagnostics() {
    const Board board = board_from_rows({
        ".WB.....",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
        "........",
    });
    const EdgeCornerConfig config{};
    const auto list = evaluate_edge_corner(board, Player::Black, config);
    const auto best = select_best_edge_corner_candidate(list);
    KADOKA_REQUIRE(best.has_value());
    for (const CandidateEdgeCorner& candidate : list) {
        KADOKA_REQUIRE(candidate.raw_score <= list[*best].raw_score);
    }
    KADOKA_REQUIRE(!select_best_edge_corner_candidate({}).has_value());

    const std::vector<AIDiagnostic> diagnostics = edge_corner_diagnostics(find_candidate(list, Position{0, 0}));
    bool has_score = false;
    bool has_corner_gain = false;
    for (const AIDiagnostic& item : diagnostics) {
        has_score = has_score || item.key == "edge_corner.score";
        has_corner_gain = has_corner_gain || item.key == "edge_corner.corner_gain";
    }
    KADOKA_REQUIRE(has_score);
    KADOKA_REQUIRE(has_corner_gain);
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"classify_squares", test_classify_squares},
        {"corner_gain", test_corner_gain},
        {"unsafe_x_concedes_corner", test_unsafe_x_concedes_corner},
        {"safe_x_not_penalized", test_safe_x_not_penalized},
        {"unsafe_c_concedes_corner", test_unsafe_c_concedes_corner},
        {"safe_c_not_penalized", test_safe_c_not_penalized},
        {"corner_connected_edge_and_dangerous_stone", test_corner_connected_edge_and_dangerous_stone},
        {"edge_gap", test_edge_gap},
        {"symmetry_and_color_inversion", test_symmetry_and_color_inversion},
        {"board_sizes", test_board_sizes},
        {"invalid_inputs_are_errors", test_invalid_inputs_are_errors},
        {"select_best_and_diagnostics", test_select_best_and_diagnostics},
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
