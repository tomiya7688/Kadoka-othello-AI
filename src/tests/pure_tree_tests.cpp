#include <cstdint>
#include <exception>
#include <optional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/pure_tree.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 盤面の大きさごとの開始局面（合成データ）を作る。盤面は Board の初期配置をそのまま使う
PositionIdentity start_identity(std::size_t size, Player side = Player::Black, GameVariant variant = GameVariant::Standard) {
    Board board(size);
    board.reset();
    RulesetIdentity rules;
    rules.variant = variant;
    return make_position_identity(board, side, rules);
}

// 盤面の1マスだけを書き換えた局面を作る（合成データ。合法性は見ない）
PositionIdentity with_cell(PositionIdentity base, std::size_t row, std::size_t col, char value) {
    base.board[row * base.board_size + col] = value;
    return base;
}

// 空の木は根だけを持ち、統計は全て 0、根の鍵は局面の鍵と一致する
void test_empty_tree() {
    const PositionIdentity root = start_identity(8);
    const PureTree tree(root);

    KADOKA_REQUIRE(tree.node_count() == 1);
    KADOKA_REQUIRE(tree.board_size() == 8);
    KADOKA_REQUIRE(tree.rules().variant == GameVariant::Standard);

    const PureTreeNode& top = tree.node(kPureTreeRootId);
    KADOKA_REQUIRE(top.parent == kPureTreeNoParent);
    KADOKA_REQUIRE(top.children.empty());
    KADOKA_REQUIRE(top.stats.visits == 0);
    KADOKA_REQUIRE(top.stats.wins == 0 && top.stats.draws == 0 && top.stats.losses == 0);
    KADOKA_REQUIRE(top.stats.final_disc_diff_sum == 0);
    KADOKA_REQUIRE(top.position_key == canonical_position_key(root));

    KADOKA_REQUIRE(tree.find_path({}) == std::optional<PureTreeNodeId>(kPureTreeRootId));
    KADOKA_REQUIRE(tree.path_moves(kPureTreeRootId).empty());

    // 盤面の一辺が受理できない木は作れない（奇数は拒否）
    bool rejected = false;
    try {
        PositionIdentity odd = start_identity(8);
        odd.board_size = 7;
        const PureTree bad_odd(odd);
        (void)bad_odd;
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 辺の追加と対局結果の加算で、根から葉まで統計が差分で増え、W/D/L と石差の向きが手番側になる
void test_update_accumulates_along_path() {
    PureTree tree(start_identity(8));
    const PositionIdentity after_black = with_cell(start_identity(8, Player::White), 0, 0, 'B');
    const PureTreeNodeId child = tree.add_child(kPureTreeRootId, Position{2, 3}, after_black);

    // 黒が +4 で勝つ。根（黒番）は勝ち、子（白番）は負け
    tree.record_result(child, 4);
    KADOKA_REQUIRE(tree.node(kPureTreeRootId).stats.visits == 1);
    KADOKA_REQUIRE(tree.node(kPureTreeRootId).stats.wins == 1);
    KADOKA_REQUIRE(tree.node(kPureTreeRootId).stats.final_disc_diff_sum == 4);
    KADOKA_REQUIRE(tree.node(child).stats.visits == 1);
    KADOKA_REQUIRE(tree.node(child).stats.losses == 1);
    KADOKA_REQUIRE(tree.node(child).stats.final_disc_diff_sum == -4);

    // 引き分けは両方の draws に入り、石差の合計は変わらない
    tree.record_result(child, 0);
    KADOKA_REQUIRE(tree.node(kPureTreeRootId).stats.draws == 1);
    KADOKA_REQUIRE(tree.node(child).stats.draws == 1);
    KADOKA_REQUIRE(tree.node(child).stats.final_disc_diff_sum == -4);

    // 根の訪問数は、子の訪問数以上で、不変条件（visits = wins + draws + losses）を保つ
    const PureTreeStats& root_stats = tree.node(kPureTreeRootId).stats;
    KADOKA_REQUIRE(root_stats.visits == root_stats.wins + root_stats.draws + root_stats.losses);
    KADOKA_REQUIRE(root_stats.visits == 2);
    KADOKA_REQUIRE(tree.node(child).stats.visits == 2);

    // 同じ着手の辺を再び追加すると、既存の子を返し、ノード数は増えない
    KADOKA_REQUIRE(tree.add_child(kPureTreeRootId, Position{2, 3}, after_black) == child);
    KADOKA_REQUIRE(tree.node_count() == 2);
}

// 対局結果の符号は規則で決まる。misère は石数が少ない側が勝つ
void test_outcome_respects_variant() {
    KADOKA_REQUIRE(pure_tree_outcome_for(Player::Black, 3, GameVariant::Standard) == 1);
    KADOKA_REQUIRE(pure_tree_outcome_for(Player::White, 3, GameVariant::Standard) == -1);
    KADOKA_REQUIRE(pure_tree_outcome_for(Player::Black, 3, GameVariant::Misere) == -1);
    KADOKA_REQUIRE(pure_tree_outcome_for(Player::White, 3, GameVariant::Misere) == 1);
    KADOKA_REQUIRE(pure_tree_outcome_for(Player::White, 0, GameVariant::Misere) == 0);

    // misère の木では、石数が少ない根（黒番）が勝ちとして数えられる
    PureTree tree(start_identity(6, Player::Black, GameVariant::Misere));
    tree.record_result(kPureTreeRootId, -2);
    KADOKA_REQUIRE(tree.node(kPureTreeRootId).stats.wins == 1);
    KADOKA_REQUIRE(tree.node(kPureTreeRootId).stats.final_disc_diff_sum == -2);
}

// 直列化して復元すると、木の全ノード・統計・辺が一致し、書式も同じになる
void test_round_trip() {
    PureTree tree(start_identity(10));
    const PositionIdentity a = with_cell(start_identity(10), 1, 1, 'B');
    const PositionIdentity b = with_cell(start_identity(10), 1, 2, 'W');
    const PureTreeNodeId na = tree.add_child(kPureTreeRootId, Position{4, 4}, a);
    const PureTreeNodeId nb = tree.add_child(kPureTreeRootId, Position{4, 5}, b);
    const PureTreeNodeId nab = tree.add_child(na, Position{5, 5}, with_cell(a, 1, 2, 'W'));
    tree.record_result(nab, -7);
    tree.record_result(nb, 12);
    tree.record_result(kPureTreeRootId, 0);

    const std::string text = tree.serialize();
    const PureTree restored = PureTree::parse(text);

    KADOKA_REQUIRE(restored.serialize() == text);
    KADOKA_REQUIRE(restored.node_count() == tree.node_count());
    KADOKA_REQUIRE(restored.board_size() == 10);
    for (PureTreeNodeId id = 0; id < tree.node_count(); ++id) {
        const PureTreeNode& original = tree.node(id);
        const PureTreeNode& copy = restored.node(id);
        KADOKA_REQUIRE(copy.parent == original.parent);
        KADOKA_REQUIRE(copy.move_from_parent == original.move_from_parent);
        KADOKA_REQUIRE(copy.side_to_move == original.side_to_move);
        KADOKA_REQUIRE(copy.position_key == original.position_key);
        KADOKA_REQUIRE(copy.stats.visits == original.stats.visits);
        KADOKA_REQUIRE(copy.stats.wins == original.stats.wins);
        KADOKA_REQUIRE(copy.stats.draws == original.stats.draws);
        KADOKA_REQUIRE(copy.stats.losses == original.stats.losses);
        KADOKA_REQUIRE(copy.stats.final_disc_diff_sum == original.stats.final_disc_diff_sum);
        KADOKA_REQUIRE(copy.children.size() == original.children.size());
        for (std::size_t i = 0; i < copy.children.size(); ++i) {
            KADOKA_REQUIRE(copy.children[i].move == original.children[i].move);
            KADOKA_REQUIRE(copy.children[i].child == original.children[i].child);
        }
    }
    KADOKA_REQUIRE(restored.find_path({Position{4, 4}, Position{5, 5}}) == std::optional<PureTreeNodeId>(nab));
    KADOKA_REQUIRE(restored.path_moves(nab) == (std::vector<Position>{Position{4, 4}, Position{5, 5}}));
}

// 版・規則・統計の不整合は復元で拒否する
void test_parse_rejects_bad_input() {
    PureTree tree(start_identity(8));
    tree.record_result(kPureTreeRootId, 1);
    const std::string good = tree.serialize();

    const auto rejects = [](const std::string& text) {
        try {
            (void)PureTree::parse(text);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };

    // 版が違う書式
    std::string other_version = good;
    other_version.replace(0, std::string("kadoka.pure_tree.v1").size(), "kadoka.pure_tree.v2");
    KADOKA_REQUIRE(rejects(other_version));

    // 勝ち・引き分け・負けの合計と訪問数の不一致
    std::string bad_visits = good;
    const std::size_t visits_at = bad_visits.find("|1|1|0|0|");
    KADOKA_REQUIRE(visits_at != std::string::npos);
    bad_visits.replace(visits_at, 9, "|2|1|0|0|");
    KADOKA_REQUIRE(rejects(bad_visits));

    // 空の文字列と、ノードの無い書式
    KADOKA_REQUIRE(rejects(""));
    KADOKA_REQUIRE(rejects("kadoka.pure_tree.v1|rules=standard:1|size=8\n"));
}

// 同じ局面（対称変換・経路の違い）は同じ鍵になり、経路が違うノードは別々に残る（同一性方針）
void test_identity_policy() {
    const PositionIdentity root = start_identity(8);
    const PositionIdentity x = with_cell(with_cell(root, 0, 0, 'B'), 0, 7, 'W');

    // 対称な像は正準形で同じ鍵になる。手番・規則が違えば別の鍵
    const PositionIdentity rotated = apply_symmetry(x, BoardSymmetry::Rotate90);
    KADOKA_REQUIRE(canonical_position_key(x) == canonical_position_key(rotated));
    KADOKA_REQUIRE(canonical_position_key(x) != canonical_position_key(PositionIdentity{
                                                 x.rules, x.board_size, Player::White, x.board}));
    PositionIdentity other_rules = x;
    other_rules.rules.variant = GameVariant::Misere;
    KADOKA_REQUIRE(canonical_position_key(x) != canonical_position_key(other_rules));

    // 2 手の順番を入れ替えて同じ局面に着いても、経路が違うので別のノードになる。鍵は同じ
    PureTree tree(root);
    const PositionIdentity after_a = with_cell(root, 2, 3, 'B');
    const PositionIdentity after_ab = with_cell(after_a, 4, 4, 'W');
    const PositionIdentity after_b = with_cell(root, 4, 4, 'W');
    const PositionIdentity after_ba = with_cell(after_b, 2, 3, 'B');
    const PureTreeNodeId via_ab = tree.add_child(
        tree.add_child(kPureTreeRootId, Position{2, 3}, after_a), Position{4, 4}, after_ab);
    const PureTreeNodeId via_ba = tree.add_child(
        tree.add_child(kPureTreeRootId, Position{4, 4}, after_b), Position{2, 3}, after_ba);
    KADOKA_REQUIRE(via_ab != via_ba);
    KADOKA_REQUIRE(tree.node(via_ab).position_key == tree.node(via_ba).position_key);
    KADOKA_REQUIRE(tree.path_moves(via_ab) != tree.path_moves(via_ba));

    // 同じ着手の辺に、鍵の違う局面を入れると拒否する（一つの辺は一つの局面）
    bool rejected = false;
    try {
        (void)tree.add_child(kPureTreeRootId, Position{2, 3}, x);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    // 規則が違う局面は同じ木へ入れられない
    rejected = false;
    try {
        (void)tree.add_child(kPureTreeRootId, Position{5, 5}, other_rules);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 6・8・10 の盤面で、空の木・更新・直列化の往復が成り立つ
void test_sizes_six_eight_ten() {
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        PureTree tree(start_identity(size));
        const PositionIdentity child_identity = with_cell(start_identity(size), 0, 0, 'B');
        const PureTreeNodeId child = tree.add_child(kPureTreeRootId, Position{size - 1, size - 1}, child_identity);
        tree.record_result(child, 2);
        KADOKA_REQUIRE(tree.board_size() == size);
        KADOKA_REQUIRE(tree.node(kPureTreeRootId).stats.visits == 1);

        const PureTree restored = PureTree::parse(tree.serialize());
        KADOKA_REQUIRE(restored.board_size() == size);
        KADOKA_REQUIRE(restored.serialize() == tree.serialize());
    }

    // 盤面の一辺が 6・8・10 以外（奇数）の局面は受理しない
    PositionIdentity odd = start_identity(6);
    odd.board_size = 5;
    bool rejected = false;
    try {
        (void)PureTree(odd);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

}  // namespace

int main() {
    try {
        test_empty_tree();
        test_update_accumulates_along_path();
        test_outcome_respects_variant();
        test_round_trip();
        test_parse_rejects_bad_input();
        test_identity_policy();
        test_sizes_six_eight_ten();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "pure tree tests: OK\n";
    return 0;
}
