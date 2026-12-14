#include <cstdint>
#include <vector>
#include <exception>
#include <iostream>
#include <stdexcept>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/position_identity.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

constexpr BoardSymmetry kAll[] = {
    BoardSymmetry::Identity,       BoardSymmetry::Rotate90,
    BoardSymmetry::Rotate180,      BoardSymmetry::Rotate270,
    BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical,
    BoardSymmetry::Transpose,      BoardSymmetry::AntiTranspose,
};

// 標準の開始局面（4x4）。固定の基準として使う
PositionIdentity start_position(Player side = Player::Black, RulesetIdentity rules = {}) {
    Board board(4);
    board.reset();
    return make_position_identity(board, side, rules);
}

// 標準の開始局面の書式とハッシュが固定であることを確認する（golden vector）
void test_golden_serialization_and_hash() {
    const PositionIdentity start = start_position();
    KADOKA_REQUIRE(serialize_position_identity(start) ==
                   "kadoka.position.v1|rules=standard:1|size=4|side=black|board=.....WB..BW.....");
    KADOKA_REQUIRE(position_identity_hash(start) == 14788176288388136688ULL);
}

// 対称変換が盤面を正しく移すことを確認する（黒の (2,1) は 90 度回転で (1,1) へ移る）
void test_rotation_moves_cells_correctly() {
    const PositionIdentity rotated = apply_symmetry(start_position(), BoardSymmetry::Rotate90);
    KADOKA_REQUIRE(rotated.board == ".....BW..WB.....");

    // 同じ変換を2回適用すると 180 度回転と一致する（群の性質）
    const PositionIdentity twice = apply_symmetry(rotated, BoardSymmetry::Rotate90);
    KADOKA_REQUIRE(twice.board == apply_symmetry(start_position(), BoardSymmetry::Rotate180).board);

    // 転置を2回適用すると元に戻る
    const PositionIdentity transposed = apply_symmetry(start_position(), BoardSymmetry::Transpose);
    KADOKA_REQUIRE(apply_symmetry(transposed, BoardSymmetry::Transpose).board == start_position().board);
}

// どの対称な像から正準化しても同じ正準形になり、変換の記録が正しいことを確認する
void test_canonical_is_invariant_under_symmetry() {
    const PositionIdentity raw = start_position();
    const CanonicalPositionIdentity expected = canonicalize_position_identity(raw);
    KADOKA_REQUIRE(expected.canonicalization_version == 1);
    KADOKA_REQUIRE(expected.canonical.board == ".....BW..WB.....");
    KADOKA_REQUIRE(apply_symmetry(raw, expected.transform_from_raw).board == expected.canonical.board);

    for (const BoardSymmetry symmetry : kAll) {
        const PositionIdentity moved = apply_symmetry(raw, symmetry);
        const CanonicalPositionIdentity canonical = canonicalize_position_identity(moved);
        KADOKA_REQUIRE(serialize_position_identity(canonical.canonical) ==
                       serialize_position_identity(expected.canonical));
        KADOKA_REQUIRE(apply_symmetry(moved, canonical.transform_from_raw).board ==
                       canonical.canonical.board);
    }
}

// 規則・手番は対称変換で変わらず、違う規則や手番は別の局面として区別されることを確認する
void test_rules_and_side_are_part_of_identity() {
    const PositionIdentity black = start_position(Player::Black);
    const PositionIdentity white = start_position(Player::White);
    KADOKA_REQUIRE(serialize_position_identity(black) != serialize_position_identity(white));
    KADOKA_REQUIRE(position_identity_hash(black) != position_identity_hash(white));

    const RulesetIdentity misere{GameVariant::Misere, 1};
    const PositionIdentity misere_start = start_position(Player::Black, misere);
    KADOKA_REQUIRE(serialize_position_identity(misere_start) ==
                   "kadoka.position.v1|rules=misere:1|size=4|side=black|board=.....WB..BW.....");
    KADOKA_REQUIRE(position_identity_hash(misere_start) != position_identity_hash(black));

    const PositionIdentity rotated = apply_symmetry(misere_start, BoardSymmetry::Rotate90);
    KADOKA_REQUIRE(rotated.rules.variant == GameVariant::Misere);
    KADOKA_REQUIRE(rotated.side_to_move == Player::Black);
}

// 盤面の大きさが合わない局面は対称変換を拒否する
void test_mismatched_board_is_rejected() {
    PositionIdentity broken = start_position();
    broken.board_size = 5;
    bool threw = false;
    try {
        static_cast<void>(apply_symmetry(broken, BoardSymmetry::Rotate90));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

}  // namespace

// 対称変換で同じになる局面は、最初の位置を代表にして重複として見つける（#458）
void test_dedup_finds_symmetric_duplicates() {
    Board board(4);
    board.set(Position{0, 1}, Cell::Black);
    board.set(Position{2, 3}, Cell::White);
    board.set(Position{1, 1}, Cell::Black);
    const PositionIdentity raw = make_position_identity(board, Player::Black, RulesetIdentity{});
    const PositionIdentity rotated = apply_symmetry(raw, BoardSymmetry::Rotate90);
    const PositionIdentity other_side = make_position_identity(board, Player::White, RulesetIdentity{});

    const std::vector<std::size_t> representative = canonical_first_occurrence({raw, rotated, other_side});
    KADOKA_REQUIRE(representative.size() == 3);
    KADOKA_REQUIRE(representative[0] == 0);
    KADOKA_REQUIRE(representative[1] == 0);  // 回転した局面は、最初の局面と同じ代表
    KADOKA_REQUIRE(representative[2] == 2);  // 手番が違えば別の局面

    KADOKA_REQUIRE(canonical_first_occurrence({}).empty());
}

// 正準形をもう一度正準化しても変わらない（正準化は冪等）（#458）
void test_canonicalization_is_idempotent() {
    Board board(4);
    board.set(Position{0, 1}, Cell::Black);
    board.set(Position{2, 3}, Cell::White);
    const PositionIdentity raw = make_position_identity(board, Player::White, RulesetIdentity{});
    for (const BoardSymmetry symmetry : {BoardSymmetry::Identity, BoardSymmetry::Rotate90, BoardSymmetry::Transpose}) {
        const PositionIdentity moved = apply_symmetry(raw, symmetry);
        const CanonicalPositionIdentity once = canonicalize_position_identity(moved);
        const CanonicalPositionIdentity twice = canonicalize_position_identity(once.canonical);
        KADOKA_REQUIRE(serialize_position_identity(twice.canonical) == serialize_position_identity(once.canonical));
        KADOKA_REQUIRE(twice.transform_from_raw == BoardSymmetry::Identity);
    }
}

int main() {
    try {
        test_golden_serialization_and_hash();
        test_rotation_moves_cells_correctly();
        test_canonical_is_invariant_under_symmetry();
        test_rules_and_side_are_part_of_identity();
        test_mismatched_board_is_rejected();
        test_dedup_finds_symmetric_duplicates();
        test_canonicalization_is_idempotent();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "position identity tests: OK\n";
    return 0;
}
