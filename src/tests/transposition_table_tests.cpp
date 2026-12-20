#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <stdexcept>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/strong_search.hpp"
#include "kadoka_othello/transposition_table.hpp"
#include "kadoka_othello/zobrist.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
namespace strong = kadoka::othello::strong_search;

namespace {

/*
{
  "責務": { "center_board": "盤面の一辺から、中央4マスに初期配置を置いた盤面を作る（合成の局面）" },
  "引数": { "size": "盤面の一辺（偶数）" },
  "戻り値": { "Board": "初期配置の盤面" }
}
*/
Board center_board(std::size_t size) {
    Board board(size);
    const std::size_t mid = size / 2;
    board.set(Position{mid - 1, mid - 1}, Cell::White);
    board.set(Position{mid - 1, mid}, Cell::Black);
    board.set(Position{mid, mid - 1}, Cell::Black);
    board.set(Position{mid, mid}, Cell::White);
    return board;
}

/*
{
  "責務": { "random_position": "中央配置から、乱数を固定して合法手を指した合成の局面を作る" },
  "処理": [
    "合法手を乱数で選んで指す。両者とも打てなければ止める",
    "片方だけ打てない時はパスして相手番にする"
  ],
  "引数": {
    "size": "盤面の一辺",
    "seed": "乱数の種",
    "moves": "指す手数の目標"
  },
  "戻り値": { "CoreState": "作った局面" }
}
*/
CoreState random_position(std::size_t size, std::uint32_t seed, std::size_t moves) {
    Board board = center_board(size);
    Player side = Player::Black;
    std::mt19937 rng(seed);
    for (std::size_t played = 0; played < moves;) {
        const auto legal = rules::legal_moves(board, side);
        if (legal.empty()) {
            if (!rules::has_legal_move(board, opponent(side))) break;
            side = opponent(side);
            continue;
        }
        rules::apply_move(board, legal[rng() % legal.size()], side);
        side = opponent(side);
        ++played;
    }
    CoreStateView view;
    view.board = &board;
    view.side_to_move = side;
    return make_core_state(view);
}

/*
{
  "責務": { "plain_value": "置換表を使わず、全窓で固定深さの値を求める（比較の基準）" },
  "引数": {
    "board": "盤面",
    "side": "手番",
    "depth": "残り深さ"
  },
  "戻り値": { "int": "手番側視点の値" }
}
*/
int plain_value(const Board& board, Player side, std::size_t depth) {
    strong::SearchCounter counter{};
    const auto value = strong::negamax_fixed_depth(
        board,
        side,
        depth,
        std::numeric_limits<int>::min() / 2,
        std::numeric_limits<int>::max() / 2,
        false,
        counter,
        nullptr);
    KADOKA_REQUIRE(value.has_value());
    return *value;
}

/*
{
  "責務": { "table_value": "置換表を使って、全窓で固定深さの値を求める" },
  "引数": {
    "board": "盤面",
    "side": "手番",
    "depth": "残り深さ",
    "table": "置換表",
    "pv": "主要変化の書き出し先。null なら書かない"
  },
  "戻り値": { "int": "手番側視点の値" }
}
*/
int table_value(const Board& board, Player side, std::size_t depth, TranspositionTable& table, std::vector<Position>* pv) {
    strong::SearchCounter counter{};
    const auto value = strong::negamax_fixed_depth(
        board,
        side,
        depth,
        std::numeric_limits<int>::min() / 2,
        std::numeric_limits<int>::max() / 2,
        false,
        counter,
        pv,
        &table);
    KADOKA_REQUIRE(value.has_value());
    return *value;
}

/*
{
  "責務": { "test_zobrist_distinguishes_inputs": "盤面・手番・パス・盤面の一辺の違いで hash が変わり、同じ入力では変わらないことを確かめる" },
  "処理": [
    "同じ入力は同じ hash になる",
    "手番・パス状態・石の有無・盤面の一辺のどれかが違えば hash が違う"
  ]
}
*/
void test_zobrist_distinguishes_inputs() {
    const Board eight = center_board(8);
    const auto base = zobrist::zobrist_hash(eight, Player::Black, false);
    KADOKA_REQUIRE(base == zobrist::zobrist_hash(eight, Player::Black, false));
    KADOKA_REQUIRE(base != zobrist::zobrist_hash(eight, Player::White, false));
    KADOKA_REQUIRE(base != zobrist::zobrist_hash(eight, Player::Black, true));

    Board moved = eight;
    moved.set(Position{2, 3}, Cell::Black);
    KADOKA_REQUIRE(base != zobrist::zobrist_hash(moved, Player::Black, false));

    // 空の盤面でも一辺が違えば hash は違う（6・8・10 を混同しない）
    const auto empty6 = zobrist::zobrist_hash(Board(6), Player::Black, false);
    const auto empty8 = zobrist::zobrist_hash(Board(8), Player::Black, false);
    const auto empty10 = zobrist::zobrist_hash(Board(10), Player::Black, false);
    KADOKA_REQUIRE(empty6 != empty8);
    KADOKA_REQUIRE(empty8 != empty10);
    KADOKA_REQUIRE(empty6 != empty10);
}

/*
{
  "責務": { "test_table_capacity_and_config": "件数は2の冪に切り下げられ、0 件は拒否されることを確かめる" }
}
*/
void test_table_capacity_and_config() {
    KADOKA_REQUIRE(TranspositionTable(100).capacity() == 64);
    KADOKA_REQUIRE(TranspositionTable(64).capacity() == 64);
    KADOKA_REQUIRE(TranspositionTable(1).capacity() == 1);
    bool thrown = false;
    try {
        TranspositionTable zero(0);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

/*
{
  "責務": { "test_table_probe_store_and_collision": "格納した件が鍵と盤面の一辺で引けること、衝突と盤面違いを拒否することを確かめる" }
}
*/
void test_table_probe_store_and_collision() {
    TranspositionTable table(16);
    TranspositionEntry entry;
    entry.key = 0x12345;  // 下位4ビットで位置 5
    entry.board_size = 8;
    entry.depth = 3;
    entry.score = 42;
    entry.bound = TranspositionBound::Exact;
    entry.best_move = Position{2, 3};
    KADOKA_REQUIRE(!table.probe(entry.key, 8, 3).has_value());
    table.store(entry);

    const auto found = table.probe(entry.key, 8, 3);
    KADOKA_REQUIRE(found.has_value());
    KADOKA_REQUIRE(found->score == 42);
    KADOKA_REQUIRE(found->best_move == std::optional<Position>(Position{2, 3}));
    KADOKA_REQUIRE(table.stats().usable_hits == 1);

    // 同じ位置でも別の鍵は拒否し、衝突として数える
    KADOKA_REQUIRE(!table.probe(entry.key + 16, 8, 3).has_value());
    KADOKA_REQUIRE(table.stats().collisions == 1);
    // 同じ鍵でも盤面の一辺が違えば拒否する（6 と 8 を混同しない）
    KADOKA_REQUIRE(!table.probe(entry.key, 6, 3).has_value());
    KADOKA_REQUIRE(table.stats().collisions == 2);
    // 残り深さが違えば件は返すが、打ち切りに使える件（usable）は増やさない
    KADOKA_REQUIRE(table.probe(entry.key, 8, 2).has_value());
    KADOKA_REQUIRE(table.stats().usable_hits == 1);
    KADOKA_REQUIRE(table.stats().probes == 5);
}

/*
{
  "責務": { "test_table_replacement_policy": "同じ世代で浅い件は深い件を置き換えず、古い世代の件は置き換えることを確かめる" }
}
*/
void test_table_replacement_policy() {
    TranspositionTable table(1);  // 件数1にして、位置の衝突を必ず起こす
    TranspositionEntry deep;
    deep.key = 1;
    deep.board_size = 8;
    deep.depth = 5;
    deep.score = 1;
    table.store(deep);

    TranspositionEntry shallow = deep;
    shallow.key = 2;
    shallow.depth = 3;
    table.store(shallow);  // 同じ世代で浅いので拒否する
    KADOKA_REQUIRE(table.stats().rejects == 1);
    KADOKA_REQUIRE(table.probe(1, 8, 5).has_value());
    KADOKA_REQUIRE(!table.probe(2, 8, 3).has_value());

    table.new_generation();  // 古い世代になった件は置き換える
    table.store(shallow);
    KADOKA_REQUIRE(table.stats().replacements == 1);
    KADOKA_REQUIRE(table.probe(2, 8, 3).has_value());

    // 同じ局面の件は上書きする（置き換えと数えない）
    TranspositionEntry updated = shallow;
    updated.score = 7;
    table.store(updated);
    KADOKA_REQUIRE(table.probe(2, 8, 3)->score == 7);
    KADOKA_REQUIRE(table.stats().replacements == 1);
}

/*
{
  "責務": { "test_table_clear_resets_state": "clear で件・統計・世代が初期化されることを確かめる" }
}
*/
void test_table_clear_resets_state() {
    TranspositionTable table(8);
    TranspositionEntry entry;
    entry.key = 3;
    entry.board_size = 6;
    entry.depth = 1;
    table.store(entry);
    table.new_generation();
    table.clear();
    KADOKA_REQUIRE(table.stats().stores == 0);
    KADOKA_REQUIRE(!table.probe(3, 6, 1).has_value());
}

/*
{
  "責務": { "test_mismatched_depth_entry_is_ignored": "残り深さが違う件は値を使わず、置換表なしと同じ値になることを確かめる" },
  "処理": [
    "初期局面の子の値を置換表なしで求める",
    "同じ局面に、残り深さが違う誤った値の件を入れる",
    "置換表ありの値が、置換表なしの値と一致することを確かめる"
  ]
}
*/
void test_mismatched_depth_entry_is_ignored() {
    const Board board = center_board(8);
    const int expected = plain_value(board, Player::Black, 3);
    TranspositionTable table(1024);
    TranspositionEntry bogus;
    bogus.key = zobrist::zobrist_hash(board, Player::Black, false);
    bogus.board_size = 8;
    bogus.depth = 2;  // 要求は深さ3。深さが違うので使ってはいけない
    bogus.score = expected + 1000;
    bogus.bound = TranspositionBound::Exact;
    table.store(bogus);
    KADOKA_REQUIRE(table_value(board, Player::Black, 3, table, nullptr) == expected);
    KADOKA_REQUIRE(table.stats().cutoffs == 0);
}

/*
{
  "責務": { "test_matching_exact_entry_cuts": "残り深さが一致する Exact の件は値で打ち切ることを確かめる（打ち切りの経路が働くことの確認）" }
}
*/
void test_matching_exact_entry_cuts() {
    const Board board = center_board(8);
    TranspositionTable table(1024);
    TranspositionEntry planted;
    planted.key = zobrist::zobrist_hash(board, Player::Black, false);
    planted.board_size = 8;
    planted.depth = 3;
    planted.score = 12345;
    planted.bound = TranspositionBound::Exact;
    table.store(planted);
    KADOKA_REQUIRE(table_value(board, Player::Black, 3, table, nullptr) == 12345);
    KADOKA_REQUIRE(table.stats().cutoffs == 1);
}

/*
{
  "責務": { "test_illegal_best_move_is_not_adopted": "件の最善手が合法手でない時、pv に書かないことを確かめる" }
}
*/
void test_illegal_best_move_is_not_adopted() {
    const Board board = center_board(8);
    const int expected = plain_value(board, Player::Black, 3);
    TranspositionTable table(1024);
    TranspositionEntry collided;
    collided.key = zobrist::zobrist_hash(board, Player::Black, false);
    collided.board_size = 8;
    collided.depth = 3;
    collided.score = expected;
    collided.bound = TranspositionBound::Exact;
    collided.best_move = Position{0, 0};  // 初期局面では黒の合法手ではない
    table.store(collided);

    std::vector<Position> pv{Position{7, 7}};
    KADOKA_REQUIRE(table_value(board, Player::Black, 3, table, &pv) == expected);
    KADOKA_REQUIRE(table.stats().cutoffs == 1);
    KADOKA_REQUIRE(pv.empty());
}

/*
{
  "責務": { "test_root_values_match_without_table": "6・8・10 の盤面で、置換表の有無で根の値と根の最善手が同じになることを確かめる" },
  "処理": [
    "盤面ごとに乱数の局面を作り、置換表なしと置換表ありで反復深化探索を行う",
    "各反復の完了・最善手・根の全候補の値が一致することを確かめる",
    "8x8 では置換表が打ち切りと候補の順序に使われたことを、統計で確かめる"
  ]
}
*/
void test_root_values_match_without_table() {
    const std::size_t sizes[] = {6, 8, 10};
    for (const std::size_t size : sizes) {
        for (const std::uint32_t seed : {1u, 2u}) {
            const CoreState state = random_position(size, seed, size);
            strong::StrongSearchOptions options;
            options.max_depth = size == 10 ? 3 : 4;
            options.max_nodes = strong::kUnlimitedNodes;

            const auto plain = strong::run_iterative_deepening(state, options);
            TranspositionTable table(1 << 16);
            const auto with_table = strong::run_iterative_deepening(state, options, &table);

            KADOKA_REQUIRE(plain.iterations.size() == with_table.iterations.size());
            for (std::size_t i = 0; i < plain.iterations.size(); ++i) {
                const auto& a = plain.iterations[i];
                const auto& b = with_table.iterations[i];
                KADOKA_REQUIRE(a.depth == b.depth);
                KADOKA_REQUIRE(a.completed == b.completed);
                KADOKA_REQUIRE(a.best_move == b.best_move);
                KADOKA_REQUIRE(a.root_values.size() == b.root_values.size());
                for (std::size_t j = 0; j < a.root_values.size(); ++j) {
                    KADOKA_REQUIRE(a.root_values[j].move == b.root_values[j].move);
                    KADOKA_REQUIRE(a.root_values[j].value.value == b.root_values[j].value.value);
                }
            }
            KADOKA_REQUIRE(table.stats().probes > 0);
            KADOKA_REQUIRE(table.stats().stores > 0);
            if (size == 8) {
                KADOKA_REQUIRE(table.stats().usable_hits > 0);
                KADOKA_REQUIRE(table.stats().cutoffs > 0);
            }
        }
    }
}

}  // namespace

int main() {
    test_zobrist_distinguishes_inputs();
    test_table_capacity_and_config();
    test_table_probe_store_and_collision();
    test_table_replacement_policy();
    test_table_clear_resets_state();
    test_mismatched_depth_entry_is_ignored();
    test_matching_exact_entry_cuts();
    test_illegal_best_move_is_not_adopted();
    test_root_values_match_without_table();
    return 0;
}
