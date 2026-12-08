#include "kadoka_othello/board.hpp"
#include "kadoka_othello/canonical_family.hpp"
#include "kadoka_othello/family_split.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"
#include "test_support.hpp"

#include <cstdint>
#include <exception>
#include <iostream>
#include <map>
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

// 盤面の各マスを対称変換で移した盤面を作る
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

// 決まった手順で対局を進め、途中の局面（盤面と手番）を集める
struct State {
    Board board;
    Player side;
};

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

// 別々の family_id を決まった手順で作る（ratio や件数の検査用）
std::vector<std::uint64_t> synthetic_family_ids(std::size_t count) {
    std::vector<std::uint64_t> ids;
    ids.reserve(count);
    std::uint64_t value = 0x1234567ULL;
    for (std::size_t index = 0; index < count; ++index) {
        value = value * 6364136223846793005ULL + 1442695040888963407ULL;
        ids.push_back(value);
    }
    return ids;
}

// 同じ family の全ラベルが同じ側にあることを確かめる
void require_family_on_one_side(const std::vector<std::uint64_t>& item_family_ids,
                                const std::vector<FamilySplitSide>& sides) {
    std::map<std::uint64_t, FamilySplitSide> first_side;
    for (std::size_t index = 0; index < item_family_ids.size(); ++index) {
        const auto found = first_side.find(item_family_ids[index]);
        if (found == first_side.end()) {
            first_side.emplace(item_family_ids[index], sides[index]);
        } else {
            KADOKA_REQUIRE(found->second == sides[index]);
        }
    }
}

// 盤面の8対称形（同じ局面）が同じ family として同じ側へ入ることを確認する（6/8/10）
void test_symmetric_images_stay_on_one_side() {
    std::vector<std::uint64_t> item_family_ids;
    for (const std::size_t n : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        for (const State& state : sample_states(n, static_cast<std::uint32_t>(n * 13 + 7))) {
            for (const BoardSymmetry symmetry : kAll) {
                const Board image = transform_board(state.board, symmetry);
                const CanonicalFamily family =
                    make_canonical_family(make_position_identity(image, state.side, RulesetIdentity{}));
                item_family_ids.push_back(family.family_id);
            }
        }
    }
    // 1 局面につき8つの像を並べるため、件数は8の倍数になる
    KADOKA_REQUIRE(item_family_ids.size() % 8 == 0);

    const FamilySplitRule rule{20260101ULL, 300};
    const std::vector<FamilySplitSide> sides = assign_family_splits(item_family_ids, rule);
    KADOKA_REQUIRE(sides.size() == item_family_ids.size());
    require_family_on_one_side(item_family_ids, sides);
    KADOKA_REQUIRE(find_cross_split_families(item_family_ids, sides).empty());

    // 8つの像は同じ family_id なので、その側も全て同じ
    for (std::size_t base = 0; base < item_family_ids.size(); base += 8) {
        for (std::size_t offset = 1; offset < 8; ++offset) {
            KADOKA_REQUIRE(item_family_ids[base + offset] == item_family_ids[base]);
            KADOKA_REQUIRE(sides[base + offset] == sides[base]);
        }
    }
}

// seed と family 集合が同じなら、分割は何度作っても同じになることを確認する
void test_seed_is_reproducible() {
    const std::vector<std::uint64_t> ids = synthetic_family_ids(500);
    const FamilySplitRule rule{42ULL, 200};
    const std::vector<FamilySplitSide> first = assign_family_splits(ids, rule);
    const std::vector<FamilySplitSide> second = assign_family_splits(ids, rule);
    KADOKA_REQUIRE(first == second);

    // ラベルの並びを逆にしても、同じ family は同じ側のまま（family ごとに決めるため）
    std::vector<std::uint64_t> reversed(ids.rbegin(), ids.rend());
    const std::vector<FamilySplitSide> reversed_sides = assign_family_splits(reversed, rule);
    for (std::size_t index = 0; index < ids.size(); ++index) {
        KADOKA_REQUIRE(reversed_sides[ids.size() - 1 - index] == first[index]);
    }

    // seed が違えば別の分割になる（同じ family 集合でも並びが変わる）
    const std::vector<FamilySplitSide> other_seed = assign_family_splits(ids, FamilySplitRule{43ULL, 200});
    KADOKA_REQUIRE(other_seed != first);
}

// validation の比率が family 数に対して守られることを確認する
void test_ratio_is_kept_per_family() {
    const std::vector<std::uint64_t> ids = synthetic_family_ids(1000);
    for (const std::uint32_t permille : {0U, 1U, 100U, 250U, 500U, 1000U}) {
        const std::vector<FamilySplitSide> sides = assign_family_splits(ids, FamilySplitRule{7ULL, permille});
        std::size_t validation = 0;
        for (const FamilySplitSide side : sides) {
            if (side == FamilySplitSide::Validation) {
                ++validation;
            }
        }
        // 1 family = 1 ラベルなので、ラベル数の比率が family 数の床と一致する
        KADOKA_REQUIRE(validation == (1000U * permille) / 1000U);
    }

    // 同じ family_id が複数回あっても、family 数に対する比率で数える
    std::vector<std::uint64_t> repeated;
    for (const std::uint64_t id : ids) {
        repeated.push_back(id);
        repeated.push_back(id);
    }
    const std::vector<FamilySplitSide> repeated_sides = assign_family_splits(repeated, FamilySplitRule{7ULL, 100});
    std::size_t validation_items = 0;
    for (const FamilySplitSide side : repeated_sides) {
        if (side == FamilySplitSide::Validation) {
            ++validation_items;
        }
    }
    KADOKA_REQUIRE(validation_items == 100 * 2);
    require_family_on_one_side(repeated, repeated_sides);
}

// 同じ family が両方の側に現れた時に、検査関数が検出することを確認する
void test_cross_split_is_detected() {
    const std::vector<std::uint64_t> ids{11ULL, 22ULL, 22ULL, 33ULL};
    const std::vector<FamilySplitSide> crossing{FamilySplitSide::Train, FamilySplitSide::Train,
                                                FamilySplitSide::Validation, FamilySplitSide::Validation};
    const std::vector<std::uint64_t> found = find_cross_split_families(ids, crossing);
    KADOKA_REQUIRE(found.size() == 1);
    KADOKA_REQUIRE(found[0] == 22ULL);

    bool threw = false;
    try {
        require_no_cross_split_families(ids, crossing);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    // 規則どおりに作った分割は跨がらないので、検査は通る
    const std::vector<FamilySplitSide> clean = assign_family_splits(ids, FamilySplitRule{1ULL, 500});
    KADOKA_REQUIRE(find_cross_split_families(ids, clean).empty());
    require_no_cross_split_families(ids, clean);

    // 長さが違う入力は拒否する
    bool length_rejected = false;
    try {
        static_cast<void>(find_cross_split_families(ids, std::vector<FamilySplitSide>{FamilySplitSide::Train}));
    } catch (const std::invalid_argument&) {
        length_rejected = true;
    }
    KADOKA_REQUIRE(length_rejected);
}

// 比率の範囲外と、空の入力を確認する
void test_bounds_and_empty_input() {
    bool threw = false;
    try {
        static_cast<void>(assign_family_splits(synthetic_family_ids(3), FamilySplitRule{1ULL, 1001}));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    KADOKA_REQUIRE(assign_family_splits({}, FamilySplitRule{1ULL, 100}).empty());
}

// 決定の理由を含む JSON が、規定の形式名と件数を持つことを確認する
void test_json_records_rule_and_counts() {
    const std::vector<std::uint64_t> ids = synthetic_family_ids(10);
    const FamilySplitRule rule{9ULL, 300};
    const std::vector<FamilySplitSide> sides = assign_family_splits(ids, rule);
    const std::string json = family_split_to_json(rule, ids, sides);

    KADOKA_REQUIRE(json.find("\"format\":\"kadoka.family_split.v1\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"seed\":\"9\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"validation_permille\":300") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"families\":10") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"validation_families\":3") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"cross_split_families\":0") != std::string::npos);
}

} // namespace

int main() {
    try {
        test_symmetric_images_stay_on_one_side();
        test_seed_is_reproducible();
        test_ratio_is_kept_per_family();
        test_cross_split_is_detected();
        test_bounds_and_empty_input();
        test_json_records_rule_and_counts();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "family split tests: OK\n";
    return 0;
}
