#include "kadoka_othello/board.hpp"
#include "kadoka_othello/canonical_family.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::othello;

namespace {

constexpr BoardSymmetry kAll[] = {
    BoardSymmetry::Identity,       BoardSymmetry::Rotate90,     BoardSymmetry::Rotate180, BoardSymmetry::Rotate270,
    BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical, BoardSymmetry::Transpose, BoardSymmetry::AntiTranspose,
};

// 検査する盤面の大きさ（6x6 / 8x8 / 10x10）
constexpr std::size_t kSizes[] = {6, 8, 10};

// 盤面の各マスを対称変換で移した盤面を作る（着手写像とは独立に、マス単位で移す）
Board transform_board(const Board& board, BoardSymmetry symmetry) {
    const std::size_t n = board.size();
    Board out(n);
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            out.set(Position{row, col}, Cell::Empty);
        }
    }
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            const Position from{row, col};
            out.set(map_position_under_symmetry(symmetry, from, n), board.at(from));
        }
    }
    return out;
}

// 正準形の文字列から盤面を作り直す
Board board_from_identity(const PositionIdentity& identity) {
    const std::size_t n = identity.board_size;
    Board board(n);
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            const char ch = identity.board[row * n + col];
            Cell cell = Cell::Empty;
            if (ch == 'B') {
                cell = Cell::Black;
            } else if (ch == 'W') {
                cell = Cell::White;
            }
            board.set(Position{row, col}, cell);
        }
    }
    return board;
}

// 局面の状態（盤面と手番）
struct State {
    Board board;
    Player side;
};

// 決まった手順で対局を進め、途中の局面を集める（パスは手番を飛ばす）
std::vector<State> sample_states(std::size_t n, std::uint32_t seed) {
    std::vector<State> states;
    Board board(n);
    Player side = Player::Black;
    std::uint32_t rng = seed;
    for (std::size_t ply = 0; ply < 14; ++ply) {
        if (ply == 0 || ply == 3 || ply == 6 || ply == 9 || ply == 13) {
            states.push_back(State{board, side});
        }
        std::vector<Position> moves = rules::legal_moves(board, side);
        if (moves.empty()) {
            side = opponent(side);
            moves = rules::legal_moves(board, side);
            if (moves.empty()) {
                break;
            }
        }
        rng = rng * 1103515245U + 12345U;
        const Position chosen = moves[(rng >> 8) % moves.size()];
        KADOKA_REQUIRE(rules::apply_move(board, chosen, side));
        side = opponent(side);
    }
    return states;
}

// 手の結果の局面の family_id を、手ごとの評価値として使う（D4 不変な評価）
double move_score(const State& state, Position move) {
    Board after = state.board;
    KADOKA_REQUIRE(rules::apply_move(after, move, state.side));
    const PositionIdentity identity = make_position_identity(after, opponent(state.side), RulesetIdentity{});
    // double で正確に表せる 32 bit に切り詰める（比較に使うだけ）
    return static_cast<double>(make_canonical_family(identity).family_id & 0xFFFFFFFFULL);
}

std::vector<Position> sorted(std::vector<Position> moves) {
    std::sort(moves.begin(), moves.end(),
              [](Position lhs, Position rhs) { return lhs.row != rhs.row ? lhs.row < rhs.row : lhs.col < rhs.col; });
    return moves;
}

// 逆変換が元に戻し、対合の性質が成り立つことを確認する
void test_inverse_symmetry_round_trip() {
    KADOKA_REQUIRE(inverse_symmetry(BoardSymmetry::Rotate90) == BoardSymmetry::Rotate270);
    KADOKA_REQUIRE(inverse_symmetry(BoardSymmetry::Rotate270) == BoardSymmetry::Rotate90);
    for (const BoardSymmetry symmetry : kAll) {
        KADOKA_REQUIRE(inverse_symmetry(inverse_symmetry(symmetry)) == symmetry);
    }

    for (const std::size_t n : kSizes) {
        for (const BoardSymmetry symmetry : kAll) {
            for (std::size_t row = 0; row < n; ++row) {
                for (std::size_t col = 0; col < n; ++col) {
                    const Position raw{row, col};
                    const Position canonical = map_move_to_canonical(symmetry, raw, n);
                    KADOKA_REQUIRE(map_move_from_canonical(symmetry, canonical, n) == raw);
                }
            }
        }
    }
}

// 同じ局面の8つの像が同じ family_id と同じ正準形になることを確認する（6/8/10）
void test_images_share_one_family() {
    for (const std::size_t n : kSizes) {
        for (const State& state : sample_states(n, static_cast<std::uint32_t>(n * 17))) {
            const PositionIdentity raw_identity = make_position_identity(state.board, state.side, RulesetIdentity{});
            const CanonicalFamily raw_family = make_canonical_family(raw_identity);
            const std::string expected = serialize_position_identity(raw_family.canonical);

            for (const BoardSymmetry symmetry : kAll) {
                const Board image = transform_board(state.board, symmetry);
                const CanonicalFamily family =
                    make_canonical_family(make_position_identity(image, state.side, RulesetIdentity{}));
                KADOKA_REQUIRE(family.family_id == raw_family.family_id);
                KADOKA_REQUIRE(serialize_position_identity(family.canonical) == expected);
                KADOKA_REQUIRE(family.canonicalization_version == 1);
            }
        }
    }
}

// 規則・手番は family を分けることを確認する（色の入れ替えは別の family）
void test_side_and_rules_split_families() {
    Board board(8);
    const CanonicalFamily black =
        make_canonical_family(make_position_identity(board, Player::Black, RulesetIdentity{}));
    const CanonicalFamily white =
        make_canonical_family(make_position_identity(board, Player::White, RulesetIdentity{}));
    KADOKA_REQUIRE(black.family_id != white.family_id);

    const CanonicalFamily misere =
        make_canonical_family(make_position_identity(board, Player::Black, RulesetIdentity{GameVariant::Misere, 1}));
    KADOKA_REQUIRE(black.family_id != misere.family_id);
}

// 合法手の集合が正準形の上で対応することを確認する（全ての像について）
void test_legal_moves_correspond_in_canonical_frame() {
    for (const std::size_t n : kSizes) {
        for (const State& state : sample_states(n, static_cast<std::uint32_t>(n * 31 + 5))) {
            const std::vector<Position> raw_moves = rules::legal_moves(state.board, state.side);
            if (raw_moves.empty()) {
                continue;
            }
            for (const BoardSymmetry symmetry : kAll) {
                const Board image = transform_board(state.board, symmetry);
                const CanonicalFamily family =
                    make_canonical_family(make_position_identity(image, state.side, RulesetIdentity{}));
                const Board canonical_board = board_from_identity(family.canonical);

                // 像の合法手を正準形へ移した集合は、正準形の合法手と一致する
                std::vector<Position> mapped;
                for (const Position move : rules::legal_moves(image, state.side)) {
                    mapped.push_back(map_move_to_canonical(family.transform_from_raw, move, n));
                }
                KADOKA_REQUIRE(sorted(mapped) == sorted(rules::legal_moves(canonical_board, state.side)));
            }
        }
    }
}

// 手ごとの評価が、正準形へ写した後も正準形の同じ手の評価と一致することを確認する
void test_values_correspond_in_canonical_frame() {
    for (const std::size_t n : kSizes) {
        for (const State& state : sample_states(n, static_cast<std::uint32_t>(n * 13 + 1))) {
            const std::vector<Position> raw_moves = rules::legal_moves(state.board, state.side);
            if (raw_moves.empty()) {
                continue;
            }
            for (const BoardSymmetry symmetry : kAll) {
                const Board image = transform_board(state.board, symmetry);
                const State image_state{image, state.side};
                const CanonicalFamily family =
                    make_canonical_family(make_position_identity(image, state.side, RulesetIdentity{}));
                const Board canonical_board = board_from_identity(family.canonical);
                const State canonical_state{canonical_board, state.side};

                // 像の手ごとの値を正準形へ写す
                std::vector<MoveValue> values;
                for (const Position move : rules::legal_moves(image, state.side)) {
                    values.push_back(MoveValue{move, move_score(image_state, move)});
                }
                const std::vector<MoveValue> mapped =
                    map_move_values_to_canonical(family.transform_from_raw, values, n);
                KADOKA_REQUIRE(mapped.size() == values.size());

                // 写した位置の値は、正準形でその手を指した時の値と一致する
                for (std::size_t i = 0; i < mapped.size(); ++i) {
                    KADOKA_REQUIRE(mapped[i].value == values[i].value);
                    KADOKA_REQUIRE(mapped[i].value == move_score(canonical_state, mapped[i].move));
                }
            }
        }
    }
}

// 写像が並び順と値を保ち、盤面の外の手を拒否することを確認する
void test_value_mapping_keeps_order_and_rejects_outside() {
    const std::vector<MoveValue> values{
        MoveValue{Position{0, 1}, 0.5},
        MoveValue{Position{2, 3}, -1.0},
    };
    const std::vector<MoveValue> mapped = map_move_values_to_canonical(BoardSymmetry::Rotate90, values, 6);
    KADOKA_REQUIRE(mapped.size() == 2);
    KADOKA_REQUIRE(mapped[0].move == (Position{1, 5}));
    KADOKA_REQUIRE(mapped[0].value == 0.5);
    // 90 度回転は (row, col) を (col, last - row) へ移す（6x6 なので last = 5）
    KADOKA_REQUIRE(mapped[1].move == (Position{3, 3}));
    KADOKA_REQUIRE(mapped[1].value == -1.0);

    bool threw = false;
    try {
        static_cast<void>(map_move_to_canonical(BoardSymmetry::Identity, Position{6, 0}, 6));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

} // namespace

int main() {
    try {
        test_inverse_symmetry_round_trip();
        test_images_share_one_family();
        test_side_and_rules_split_families();
        test_legal_moves_correspond_in_canonical_frame();
        test_values_correspond_in_canonical_frame();
        test_value_mapping_keeps_order_and_rejects_outside();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "canonical family tests: OK\n";
    return 0;
}
