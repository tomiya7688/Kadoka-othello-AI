#include "kadoka_othello/canonical_family.hpp"
#include "kadoka_othello/family_split.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/symmetry_augmentation.hpp"
#include "test_support.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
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

// 合成データの局面を作る。盤面は salt から決まる決定的な並びで、対称性を持たないように作る
PositionIdentity make_identity(std::size_t n, std::uint32_t salt) {
    PositionIdentity identity;
    identity.rules = RulesetIdentity{};
    identity.board_size = n;
    identity.side_to_move = Player::Black;
    identity.board.assign(n * n, '.');
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            const std::size_t value = (row * 7 + col * 5 + salt * 3 + row * col) % 5;
            identity.board[row * n + col] = value == 0 ? 'B' : (value == 1 ? 'W' : '.');
        }
    }
    return identity;
}

// 盤面の指定マスの文字を返す
char cell_at(const PositionIdentity& identity, Position position) {
    return identity.board[position.row * identity.board_size + position.col];
}

// 合成標本を作る。候補手は空きマスの先頭3つ、経路は「着手・パス・着手」の3手
SymmetricSample make_sample(std::size_t n, std::uint32_t salt, std::uint64_t route_id) {
    SymmetricSample sample;
    sample.identity = make_identity(n, salt);
    for (std::size_t row = 0; row < n && sample.candidates.size() < 3; ++row) {
        for (std::size_t col = 0; col < n && sample.candidates.size() < 3; ++col) {
            if (cell_at(sample.identity, Position{row, col}) == '.') {
                sample.candidates.push_back(MoveValue{Position{row, col}, 0.1 * static_cast<double>(sample.candidates.size() + 1)});
            }
        }
    }
    sample.value_target = 0.25 + 0.01 * static_cast<double>(salt);
    sample.path = {
        PathStep{false, Position{0, 1 + salt % (n - 1)}},
        PathStep{true, Position{}},
        PathStep{false, Position{n - 1, 0}},
    };
    sample.route_id = route_id;
    return sample;
}

// 例外が invalid_argument として投げられたかを返す
template <typename Action>
bool throws_invalid_argument(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// 盤面の各マスを、対称変換で写した先に同じ文字があることを確かめる（盤面と着手写像が一致する）
void test_board_round_trip_for_all_symmetries() {
    for (const std::size_t n : kSizes) {
        const PositionIdentity base = make_identity(n, 1);
        for (const BoardSymmetry symmetry : kAll) {
            const PositionIdentity image = apply_symmetry(base, symmetry);
            for (std::size_t row = 0; row < n; ++row) {
                for (std::size_t col = 0; col < n; ++col) {
                    const Position from{row, col};
                    const Position to = map_position_under_symmetry(symmetry, from, n);
                    KADOKA_REQUIRE(cell_at(image, to) == cell_at(base, from));
                }
            }
            const PositionIdentity back = apply_symmetry(image, inverse_symmetry(symmetry));
            KADOKA_REQUIRE(back.board == base.board);
            KADOKA_REQUIRE(back.side_to_move == base.side_to_move);
        }
    }
}

// 候補手は着手位置だけが移り、値と順番は変わらず、盤面の占有も対応する
void test_candidates_and_values_follow_board() {
    for (const std::size_t n : kSizes) {
        const SymmetricSample source = make_sample(n, 2, 77);
        for (const BoardSymmetry symmetry : kAll) {
            const SymmetricSample out = transform_symmetric_sample(source, symmetry);
            KADOKA_REQUIRE(out.applied_symmetry == symmetry);
            KADOKA_REQUIRE(out.candidates.size() == source.candidates.size());
            KADOKA_REQUIRE(out.value_target == source.value_target);
            KADOKA_REQUIRE(out.route_id == source.route_id);
            for (std::size_t i = 0; i < source.candidates.size(); ++i) {
                const Position moved = out.candidates[i].move;
                KADOKA_REQUIRE(moved == map_position_under_symmetry(symmetry, source.candidates[i].move, n));
                KADOKA_REQUIRE(out.candidates[i].value == source.candidates[i].value);
                KADOKA_REQUIRE(cell_at(out.identity, moved) == cell_at(source.identity, source.candidates[i].move));
                // 逆変換で元の着手位置に戻る
                KADOKA_REQUIRE(map_position_under_symmetry(inverse_symmetry(symmetry), moved, n) ==
                               source.candidates[i].move);
            }
        }
    }
}

// 経路の着手は移り、パスは座標変換の対象にせず、手順の並びは保つ
void test_path_moves_and_passes() {
    for (const std::size_t n : kSizes) {
        const SymmetricSample source = make_sample(n, 3, 5);
        for (const BoardSymmetry symmetry : kAll) {
            const SymmetricSample out = transform_symmetric_sample(source, symmetry);
            KADOKA_REQUIRE(out.path.size() == source.path.size());
            KADOKA_REQUIRE(out.path[1].is_pass);
            KADOKA_REQUIRE(out.path[0].move == map_position_under_symmetry(symmetry, source.path[0].move, n));
            KADOKA_REQUIRE(out.path[2].move == map_position_under_symmetry(symmetry, source.path[2].move, n));
        }
    }
}

// パスだけの経路は座標変換を受けても変わらない（pass 対応）
void test_pass_only_path_is_unchanged() {
    SymmetricSample source = make_sample(8, 4, 9);
    source.path = {PathStep{true, Position{}}, PathStep{true, Position{}}};
    for (const BoardSymmetry symmetry : kAll) {
        const SymmetricSample out = transform_symmetric_sample(source, symmetry);
        KADOKA_REQUIRE(out.path.size() == 2);
        KADOKA_REQUIRE(out.path[0].is_pass && out.path[1].is_pass);
        KADOKA_REQUIRE(out.path[0].move == Position{});
    }
}

// 学習モードごとの件数と、AllEight の展開順・NoAugmentation の複製を確かめる
void test_expansion_counts_and_modes() {
    std::vector<SymmetricSample> samples;
    for (std::uint32_t i = 0; i < 5; ++i) {
        samples.push_back(make_sample(kSizes[i % 3], i, 100 + i));
    }

    const auto none = expand_symmetric_samples(samples, SymmetryTrainingMode::NoAugmentation, 1);
    KADOKA_REQUIRE(none.size() == samples.size());
    for (const SymmetricSample& item : none) {
        KADOKA_REQUIRE(item.applied_symmetry == BoardSymmetry::Identity);
    }

    const auto all = expand_symmetric_samples(samples, SymmetryTrainingMode::AllEight, 1);
    KADOKA_REQUIRE(all.size() == samples.size() * 8);
    for (std::size_t i = 0; i < all.size(); ++i) {
        KADOKA_REQUIRE(all[i].applied_symmetry == kAll[i % 8]);
        KADOKA_REQUIRE(all[i].route_id == samples[i / 8].route_id);
    }

    const auto random_a = expand_symmetric_samples(samples, SymmetryTrainingMode::RandomSymmetry, 42);
    const auto random_b = expand_symmetric_samples(samples, SymmetryTrainingMode::RandomSymmetry, 42);
    KADOKA_REQUIRE(random_a.size() == samples.size());
    for (std::size_t i = 0; i < random_a.size(); ++i) {
        // 同じ seed・同じ入力なら同じ抽選になる（決定的）
        KADOKA_REQUIRE(random_a[i].applied_symmetry == random_b[i].applied_symmetry);
        KADOKA_REQUIRE(random_a[i].identity.board == random_b[i].identity.board);
    }

    const auto canonical = expand_symmetric_samples(samples, SymmetryTrainingMode::CanonicalOnly, 1);
    KADOKA_REQUIRE(canonical.size() == samples.size());
    for (std::size_t i = 0; i < canonical.size(); ++i) {
        const CanonicalFamily family = make_canonical_family(samples[i].identity);
        KADOKA_REQUIRE(canonical[i].identity.board == family.canonical.board);
    }

    KADOKA_REQUIRE(symmetry_training_mode_name(SymmetryTrainingMode::NoAugmentation) == "none");
    KADOKA_REQUIRE(symmetry_training_mode_name(SymmetryTrainingMode::RandomSymmetry) == "random_symmetry");
    KADOKA_REQUIRE(symmetry_training_mode_name(SymmetryTrainingMode::AllEight) == "all_eight");
    KADOKA_REQUIRE(symmetry_training_mode_name(SymmetryTrainingMode::CanonicalOnly) == "canonical_only");
}

// 8像を canonical_only で潰すと、同じ正準形・同じ family_id の1標本になる
void test_canonical_only_collapses_images() {
    for (const std::size_t n : kSizes) {
        const SymmetricSample base = make_sample(n, 6, 3);
        std::vector<SymmetricSample> images;
        for (const BoardSymmetry symmetry : kAll) {
            // 各像は、像の盤面に合わせて候補手も写した「元の標本」として扱う
            SymmetricSample image = base;
            image.identity = apply_symmetry(base.identity, symmetry);
            for (MoveValue& item : image.candidates) {
                item.move = map_position_under_symmetry(symmetry, item.move, n);
            }
            images.push_back(image);
        }
        const std::uint64_t family_id = make_canonical_family(base.identity).family_id;
        for (const SymmetricSample& image : images) {
            KADOKA_REQUIRE(make_canonical_family(image.identity).family_id == family_id);
        }
        const auto canonical = expand_symmetric_samples(images, SymmetryTrainingMode::CanonicalOnly, 0);
        KADOKA_REQUIRE(canonical.size() == images.size());
        for (const SymmetricSample& item : canonical) {
            KADOKA_REQUIRE(item.identity.board == canonical.front().identity.board);
            KADOKA_REQUIRE(make_canonical_family(item.identity).family_id == family_id);
        }
    }
}

// 変換済みの標本の再変換・盤面の大きさの不一致・盤外の着手は invalid_argument にする
void test_invalid_inputs_are_rejected() {
    const SymmetricSample source = make_sample(6, 0, 1);
    const SymmetricSample rotated = transform_symmetric_sample(source, BoardSymmetry::Rotate90);
    KADOKA_REQUIRE(throws_invalid_argument([&] { (void)transform_symmetric_sample(rotated, BoardSymmetry::Rotate90); }));

    SymmetricSample bad_board = source;
    bad_board.identity.board.pop_back();
    KADOKA_REQUIRE(throws_invalid_argument([&] { (void)transform_symmetric_sample(bad_board, BoardSymmetry::Identity); }));

    SymmetricSample outside = source;
    outside.candidates.push_back(MoveValue{Position{6, 0}, 0.5});
    KADOKA_REQUIRE(throws_invalid_argument([&] { (void)transform_symmetric_sample(outside, BoardSymmetry::Transpose); }));
}

// 8対称の展開を family 単位で分割しても、validation と train に同じ family が跨がらない
void test_family_split_has_no_leakage_after_all_eight() {
    std::vector<SymmetricSample> bases;
    for (std::uint32_t i = 0; i < 12; ++i) {
        bases.push_back(make_sample(kSizes[i % 3], 10 + i, 200 + i));
    }
    const std::vector<SymmetricSample> expanded = expand_symmetric_samples(bases, SymmetryTrainingMode::AllEight, 0);

    std::vector<std::uint64_t> family_ids;
    family_ids.reserve(expanded.size());
    for (const SymmetricSample& item : expanded) {
        family_ids.push_back(make_canonical_family(item.identity).family_id);
    }

    FamilySplitRule rule;
    rule.seed = 7;
    rule.validation_permille = 250;
    const std::vector<FamilySplitSide> sides = assign_family_splits(family_ids, rule);
    KADOKA_REQUIRE(sides.size() == expanded.size());
    KADOKA_REQUIRE(find_cross_split_families(family_ids, sides).empty());

    std::size_t validation_count = 0;
    for (const FamilySplitSide side : sides) {
        if (side == FamilySplitSide::Validation) ++validation_count;
    }
    KADOKA_REQUIRE(validation_count > 0);
    KADOKA_REQUIRE(validation_count < sides.size());
}

} // namespace

int main() {
    try {
        test_board_round_trip_for_all_symmetries();
        test_candidates_and_values_follow_board();
        test_path_moves_and_passes();
        test_pass_only_path_is_unchanged();
        test_expansion_counts_and_modes();
        test_canonical_only_collapses_images();
        test_invalid_inputs_are_rejected();
        test_family_split_has_no_leakage_after_all_eight();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "symmetry augmentation tests: OK\n";
    return 0;
}
