#include "kadoka_othello/holdout_eval.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/bitboard_exact.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/pgn_import.hpp"
#include "kadoka_othello/rules.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
namespace holdout = kadoka::othello::holdout;
namespace pgn = kadoka::othello::pgn;

namespace {

/*
{
  "責務": { "make_state": "盤面と手番から、テスト用の CoreState を作る" },
  "引数": {
    "board": "盤面",
    "side": "手番"
  },
  "戻り値": { "CoreState": "標準規則の局面" }
}
*/
CoreState make_state(const Board& board, Player side) {
    CoreStateView view;
    view.board = &board;
    view.side_to_move = side;
    return make_core_state(view);
}

/*
{
  "責務": { "fill_except": "盤面を指定の石で埋め、指定マスだけを空にする" },
  "引数": {
    "size": "盤面サイズ",
    "fill": "残りのマスに置く石",
    "empties": "空にするマス"
  },
  "戻り値": { "Board": "作った盤面" }
}
*/
Board fill_except(std::size_t size, Cell fill, const std::vector<Position>& empties) {
    Board board(size);
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            board.set(Position{row, col}, fill);
        }
    }
    for (const Position empty : empties) {
        board.set(empty, Cell::Empty);
    }
    return board;
}

/*
{
  "責務": { "naive_value": "素朴な全探索で、手番側視点の終局の石数差を求める。holdout の厳密読みの検査用" },
  "処理": [
    "枝刈りをせず、全合法手を指して終局まで読む",
    "両者とも打てない時は終局とし、perspective 側の石数差を返す"
  ],
  "引数": {
    "board": "盤面",
    "side": "手番",
    "previous_pass": "直前の手がパスだったか",
    "perspective": "値を見る側"
  },
  "戻り値": { "int": "石数差" }
}
*/
int naive_value(const Board& board, Player side, bool previous_pass, Player perspective) {
    const auto legal = rules::legal_moves(board, side);
    if (legal.empty()) {
        if (previous_pass || !rules::has_legal_move(board, opponent(side))) {
            return static_cast<int>(board.count(to_cell(perspective))) -
                static_cast<int>(board.count(to_cell(opponent(perspective))));
        }
        return naive_value(board, opponent(side), true, perspective);
    }
    int best = side == perspective ? -1000 : 1000;
    for (const Position move : legal) {
        Board child = board;
        rules::apply_move(child, move, side);
        const int value = naive_value(child, opponent(side), false, perspective);
        best = side == perspective ? std::max(best, value) : std::min(best, value);
    }
    return best;
}

/*
{
  "責務": { "test_replay_yields_every_ply_of_a_converted_game": "変換した局の全手数が再生で得られることを確かめる" },
  "処理": ["標準の5手を変換し、初期局面と5手後の計6局面が ply 順に並び、空きマス数と手番が正しいことを検査する"]
}
*/
void test_replay_yields_every_ply_of_a_converted_game() {
    // 標準の5手の定跡。変換後の局面は初期局面と、各手の後の5局面の計6件になる
    pgn::PgnGame game;
    game.tokens = {"f5", "d6", "c3", "d3", "c4"};
    const pgn::PgnConversion conversion =
        pgn::convert_pgn_game(game, "pgn-replay-test-1", pgn::PgnConversionOptions{true});
    KADOKA_REQUIRE(conversion.record.has_value());

    // 事象の ply は指した後の手数。i 手目の事象は ply i+1 になる（この5手は未終局なので terminal は無い）
    const std::vector<GameAuxRecord>& events = conversion.record->aux_events;
    KADOKA_REQUIRE(events.size() == 5);
    for (std::size_t index = 0; index < events.size(); ++index) {
        KADOKA_REQUIRE(events[index].event_type == "move");
        KADOKA_REQUIRE(events[index].ply == index + 1);
    }

    const std::vector<BoardStateRecord> states = holdout::replay_game_states(*conversion.record);
    KADOKA_REQUIRE(states.size() == 6);
    for (std::size_t index = 0; index < states.size(); ++index) {
        KADOKA_REQUIRE(states[index].ply == index);
        KADOKA_REQUIRE(holdout::count_empties(states[index].state) == 64 - 4 - index);
    }
    // 5手指した後は白番
    KADOKA_REQUIRE(states.back().state.side_to_move == Player::White);
}

/*
{
  "責務": { "test_recorder_ply_matches_replay": "Recorder が書いた対局を再生すると、各事象の ply と盤面が Recorder の書いた局面と一致することを確かめる" },
  "処理": [
    "Game に合法手を順に指し、Recorder で記録する",
    "accepted_move の ply が 1 から順に増えることを検査する",
    "再生した局面の ply と盤面・手番が、Recorder の BoardState と1件ずつ一致することを検査する"
  ]
}
*/
void test_recorder_ply_matches_replay() {
    Game game(8);
    GameRecordRecorder recorder(game, "01ARZ3NDEKTSV4RRFFQ69G5FAV");
    std::size_t played = 0;
    while (game.status() == GameStatus::Playing && played < 12) {
        const std::vector<Position> moves = rules::legal_moves(game.board(), game.current_player());
        if (moves.empty()) break;
        KADOKA_REQUIRE(game.play(moves.front()));
        ++played;
    }
    KADOKA_REQUIRE(played > 0);

    const GameRecord& record = recorder.record();
    std::size_t ordinal = 0;
    for (const GameAuxRecord& event : record.aux_events) {
        if (event.event_type != "accepted_move") continue;
        ++ordinal;
        KADOKA_REQUIRE(event.ply == ordinal);
    }
    KADOKA_REQUIRE(ordinal == played);

    const std::vector<BoardStateRecord> states = holdout::replay_game_states(record);
    KADOKA_REQUIRE(states.size() == record.board_states.size());
    for (std::size_t index = 0; index < states.size(); ++index) {
        KADOKA_REQUIRE(states[index].ply == record.board_states[index].ply);
        KADOKA_REQUIRE(states[index].ply == index);
        KADOKA_REQUIRE(states[index].state.cells == record.board_states[index].state.cells);
        KADOKA_REQUIRE(states[index].state.side_to_move == record.board_states[index].state.side_to_move);
    }
}

/*
{
  "責務": { "test_split_is_deterministic_and_game_level": "対局ID単位の分割が決定的であることを確かめる" },
  "処理": ["同じ対局IDは何度呼んでも同じ側になることを検査する"]
}
*/
void test_split_is_deterministic_and_game_level() {
    const holdout::HoldoutSplitRule rule{7, 300};
    for (int index = 0; index < 50; ++index) {
        const std::string id = "pgn-x-" + std::to_string(index);
        KADOKA_REQUIRE(holdout::assign_game_split(id, rule) == holdout::assign_game_split(id, rule));
    }
}

/*
{
  "責務": { "test_split_extremes_and_balance": "分割の割合の両端と、50%付近の散らばりを確かめる" },
  "処理": ["permille 0 は全件 train、1000 は全件 holdout、500 は 1000 件で 400 超 600 未満に入ることを検査する"]
}
*/
void test_split_extremes_and_balance() {
    for (int index = 0; index < 50; ++index) {
        const std::string id = "pgn-y-" + std::to_string(index);
        KADOKA_REQUIRE(holdout::assign_game_split(id, {1, 0}) == holdout::HoldoutSide::Train);
        KADOKA_REQUIRE(holdout::assign_game_split(id, {1, 1000}) == holdout::HoldoutSide::Holdout);
    }

    std::size_t holdout_count = 0;
    for (int index = 0; index < 1000; ++index) {
        const std::string id = "pgn-z-" + std::to_string(index);
        if (holdout::assign_game_split(id, {1, 500}) == holdout::HoldoutSide::Holdout) {
            ++holdout_count;
        }
    }
    // 1000 件の対局で、50% 付近に散ること（決定的な規則なので結果は再現する）
    KADOKA_REQUIRE(holdout_count > 400 && holdout_count < 600);
}

/*
{
  "責務": { "test_split_depends_on_seed": "seed を変えると分割が変わることを確かめる" },
  "処理": ["200 件のうち seed 1 と 2 で側が変わる対局が1件以上あることを検査する"]
}
*/
void test_split_depends_on_seed() {
    std::size_t differs = 0;
    for (int index = 0; index < 200; ++index) {
        const std::string id = "pgn-s-" + std::to_string(index);
        if (holdout::assign_game_split(id, {1, 500}) != holdout::assign_game_split(id, {2, 500})) {
            ++differs;
        }
    }
    KADOKA_REQUIRE(differs > 0);
}

/*
{
  "責務": { "test_split_rejects_invalid_permille": "holdout_permille が 1000 を超えたら拒否することを確かめる" },
  "処理": ["1001 を渡して std::invalid_argument が出ることを検査する"]
}
*/
void test_split_rejects_invalid_permille() {
    bool thrown = false;
    try {
        const auto side = holdout::assign_game_split("pgn-bad", {1, 1001});
        KADOKA_REQUIRE(side == holdout::HoldoutSide::Train);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

/*
{
  "責務": { "test_empty_count_and_range": "残り空きマス数と範囲の判定を確かめる" },
  "処理": ["初期配置の空き60、1石足すと59、範囲の両端を含む判定を検査する"]
}
*/
void test_empty_count_and_range() {
    // Board(8) は初期配置（石4個・空60）。角に1石足すと空は59になる
    Board board(8);
    KADOKA_REQUIRE(holdout::count_empties(make_state(board, Player::Black)) == 60);
    board.set(Position{0, 0}, Cell::Black);
    const CoreState state = make_state(board, Player::Black);

    KADOKA_REQUIRE(holdout::count_empties(state) == 59);
    KADOKA_REQUIRE(holdout::in_empty_range(state, {59, 59}));
    KADOKA_REQUIRE(!holdout::in_empty_range(state, {1, 16}));
}

/*
{
  "責務": { "test_exact_single_move_value": "1手だけの局面の厳密値を確かめる" },
  "処理": ["最後の1マスに黒が指すと白を返して全面が黒になり、石差64になることを検査する"]
}
*/
void test_exact_single_move_value() {
    // 最後の1マス（0,0）だけが空。黒が指すと (0,1) の白を返し、盤が全部黒になる
    Board board = fill_except(8, Cell::Black, {Position{0, 0}});
    board.set(Position{0, 1}, Cell::White);
    const CoreState state = make_state(board, Player::Black);

    const holdout::ExactRootResult result = holdout::solve_exact_root(state, 1000);
    KADOKA_REQUIRE(result.completed);
    KADOKA_REQUIRE(!result.budget_exhausted);
    KADOKA_REQUIRE(result.moves.size() == 1);
    KADOKA_REQUIRE(result.moves.front().move == (Position{0, 0}));
    KADOKA_REQUIRE(result.moves.front().disc_difference == 64);
}

/*
{
  "責務": { "test_exact_matches_naive_search": "厳密読みが素朴な全探索と一致することを確かめる" },
  "処理": ["固定 seed の合法手列で残り6マス以下にした局面で、全合法手の値を素朴な全探索と比べる"]
}
*/
void test_exact_matches_naive_search() {
    // 乱数を固定して合法手を選び、残り6マス以下まで進めた局面で、厳密値を素朴な全探索と比べる
    Board board(8);
    board.set(Position{3, 3}, Cell::White);
    board.set(Position{3, 4}, Cell::Black);
    board.set(Position{4, 3}, Cell::Black);
    board.set(Position{4, 4}, Cell::White);
    Player side = Player::Black;
    std::mt19937 rng(20260501U);
    while (holdout::count_empties(make_state(board, side)) > 6) {
        const auto legal = rules::legal_moves(board, side);
        if (legal.empty()) {
            // 両者とも打てない時は途中で止め、下の検査で失敗させる（無限ループを避ける）
            if (!rules::has_legal_move(board, opponent(side))) break;
            side = opponent(side);
            continue;
        }
        const Position pick = legal[rng() % legal.size()];
        rules::apply_move(board, pick, side);
        side = opponent(side);
    }
    KADOKA_REQUIRE(!rules::legal_moves(board, side).empty());

    const CoreState state = make_state(board, side);
    const holdout::ExactRootResult result = holdout::solve_exact_root(state, 10000000);
    KADOKA_REQUIRE(result.completed);
    KADOKA_REQUIRE(result.moves.size() == rules::legal_moves(board, side).size());
    for (const holdout::ExactMoveValue& value : result.moves) {
        Board child = board;
        rules::apply_move(child, value.move, side);
        const int expected = naive_value(child, opponent(side), false, side);
        KADOKA_REQUIRE(value.disc_difference == expected);
    }
}

/*
{
  "責務": { "test_exact_budget_is_reported": "ノード上限に達した時に打ち切りが報告されることを確かめる" },
  "処理": ["上限1と0で completed が偽・budget_exhausted が真・moves が空になることを検査する"]
}
*/
void test_exact_budget_is_reported() {
    const Board board = [] {
        Board b(8);
        b.set(Position{3, 3}, Cell::White);
        b.set(Position{3, 4}, Cell::Black);
        b.set(Position{4, 3}, Cell::Black);
        b.set(Position{4, 4}, Cell::White);
        return b;
    }();
    const CoreState state = make_state(board, Player::Black);

    const holdout::ExactRootResult tight = holdout::solve_exact_root(state, 1);
    KADOKA_REQUIRE(!tight.completed);
    KADOKA_REQUIRE(tight.budget_exhausted);
    KADOKA_REQUIRE(tight.moves.empty());

    const holdout::ExactRootResult zero = holdout::solve_exact_root(state, 0);
    KADOKA_REQUIRE(!zero.completed);
    KADOKA_REQUIRE(zero.budget_exhausted);
}

/*
{
  "責務": { "test_exact_root_without_moves_is_complete_and_empty": "合法手が無い根が完了扱いで空になることを確かめる" },
  "処理": ["全マスが黒の局面で completed が真、moves が空であることを検査する"]
}
*/
void test_exact_root_without_moves_is_complete_and_empty() {
    // 全マスが黒なら、黒は合法手が無く、終局として扱う（完了だが対象の手は無い）
    const Board board = fill_except(8, Cell::Black, {});
    const holdout::ExactRootResult result =
        holdout::solve_exact_root(make_state(board, Player::Black), 1000);
    KADOKA_REQUIRE(result.completed);
    KADOKA_REQUIRE(result.moves.empty());
}

/*
{
  "責務": { "test_score_teacher_move_cases": "教師の手の照合（最善・同点・符号・非合法）を確かめる" },
  "処理": ["最善・同点の最善・勝ちの次善・負けの手・合法手に無い手・厳密値が無い時の結果を検査する"]
}
*/
void test_score_teacher_move_cases() {
    holdout::ExactRootResult exact;
    exact.completed = true;
    exact.moves = {
        holdout::ExactMoveValue{Position{0, 0}, 4},
        holdout::ExactMoveValue{Position{0, 1}, 2},
        holdout::ExactMoveValue{Position{0, 2}, -2},
        holdout::ExactMoveValue{Position{0, 3}, 4},
    };

    const auto best = holdout::score_teacher_move(exact, Position{0, 0});
    KADOKA_REQUIRE(best && best->best_match && best->wdl_match && best->regret == 0);

    // 最善値と同点の手も最善手として一致する
    const auto tie = holdout::score_teacher_move(exact, Position{0, 3});
    KADOKA_REQUIRE(tie && tie->best_match && tie->regret == 0);

    // 勝ちの符号は同じだが、最善手ではない
    const auto second = holdout::score_teacher_move(exact, Position{0, 1});
    KADOKA_REQUIRE(second && !second->best_match && second->wdl_match && second->regret == 2);

    // 負けの手は符号も一致せず、regret は最善との差
    const auto losing = holdout::score_teacher_move(exact, Position{0, 2});
    KADOKA_REQUIRE(losing && !losing->best_match && !losing->wdl_match && losing->regret == 6);

    // 合法手に無い手は照合できない
    KADOKA_REQUIRE(!holdout::score_teacher_move(exact, Position{7, 7}).has_value());

    // 厳密値が無い時も照合できない
    holdout::ExactRootResult empty_exact;
    KADOKA_REQUIRE(!holdout::score_teacher_move(empty_exact, Position{0, 0}).has_value());
}

/*
{
  "責務": { "test_summary_counts_and_rates": "集計の件数と率が正しいことを確かめる" },
  "処理": ["完了・未完了・教師の手が無い3局面を足し、件数・regret・ノード・時間の最大を検査する"]
}
*/
void test_summary_counts_and_rates() {
    holdout::ExactRootResult completed;
    completed.completed = true;
    completed.nodes = 10;
    completed.moves = {
        holdout::ExactMoveValue{Position{0, 0}, 4},
        holdout::ExactMoveValue{Position{0, 1}, 2},
    };

    holdout::ExactRootResult incomplete;
    incomplete.budget_exhausted = true;
    incomplete.nodes = 5;

    holdout::HoldoutSummary summary;
    holdout::add_to_summary(summary, completed, Position{0, 1}, 1.5);
    holdout::add_to_summary(summary, incomplete, Position{0, 1}, 0.5);
    holdout::add_to_summary(summary, completed, std::nullopt, 0.25);

    KADOKA_REQUIRE(summary.positions == 3);
    KADOKA_REQUIRE(summary.excluded_budget == 1);
    KADOKA_REQUIRE(summary.illegal_teacher == 1);
    KADOKA_REQUIRE(summary.evaluated == 1);
    KADOKA_REQUIRE(summary.best_match == 0);
    KADOKA_REQUIRE(summary.regret_max == 2);
    KADOKA_REQUIRE(summary.regret_mean() == 2.0);
    KADOKA_REQUIRE(summary.best_match_rate() == 0.0);
    KADOKA_REQUIRE(summary.exact_nodes == 25);
    KADOKA_REQUIRE(summary.exact_ms_max == 1.5);
}

/*
{
  "責務": { "test_summary_is_zero_without_evaluations": "評価が0件の時に率が0になることを確かめる" },
  "処理": ["空の集計の各率が0であることを検査する"]
}
*/
void test_summary_is_zero_without_evaluations() {
    const holdout::HoldoutSummary empty;
    KADOKA_REQUIRE(empty.best_match_rate() == 0.0);
    KADOKA_REQUIRE(empty.regret_mean() == 0.0);
    KADOKA_REQUIRE(empty.wdl_match_rate() == 0.0);
}

/*
{
  "責務": { "test_reference_teacher_is_legal_and_deterministic": "参照教師が合法手を返し、決定的であることを確かめる" },
  "処理": ["深さ0と2で同じ合法手を2回返すことを検査し、合法手が無い局面では空を返すことも検査する"]
}
*/
void test_reference_teacher_is_legal_and_deterministic() {
    Board board(8);
    board.set(Position{3, 3}, Cell::White);
    board.set(Position{3, 4}, Cell::Black);
    board.set(Position{4, 3}, Cell::Black);
    board.set(Position{4, 4}, Cell::White);
    const CoreState state = make_state(board, Player::Black);
    const auto legal = rules::legal_moves(board, Player::Black);

    for (const std::size_t depth : {std::size_t{0}, std::size_t{2}}) {
        const auto first = holdout::reference_teacher_move(state, depth);
        const auto second = holdout::reference_teacher_move(state, depth);
        KADOKA_REQUIRE(first.has_value());
        KADOKA_REQUIRE(first == second);
        KADOKA_REQUIRE(std::find(legal.begin(), legal.end(), *first) != legal.end());
    }

    // 合法手が無い局面では手を返さない
    const Board full = fill_except(8, Cell::Black, {});
    KADOKA_REQUIRE(!holdout::reference_teacher_move(make_state(full, Player::Black), 2).has_value());
}

/*
{
  "責務": { "test_exact_6x6_matches_naive_search": "6x6 の中盤の局面で、置換表と並べ替えを使った厳密読みが素朴な全探索と一致することを確かめる（#207）" },
  "処理": ["固定 seed の合法手列で残り10マス以下にした局面で、全合法手の値を素朴な全探索と比べる"]
}
*/
void test_exact_6x6_matches_naive_search() {
    std::mt19937 rng(20260607U);
    std::size_t checked = 0;
    for (int game = 0; game < 40; ++game) {
        Board board(6);
        board.reset();
        Player side = Player::Black;
        while (holdout::count_empties(make_state(board, side)) > 10) {
            const auto legal = rules::legal_moves(board, side);
            if (legal.empty()) {
                if (!rules::has_legal_move(board, opponent(side))) break;
                side = opponent(side);
                continue;
            }
            rules::apply_move(board, legal[rng() % legal.size()], side);
            side = opponent(side);
        }
        if (rules::legal_moves(board, side).empty()) continue;
        const holdout::ExactRootResult result =
            holdout::solve_exact_root(make_state(board, side), 10000000);
        KADOKA_REQUIRE(result.completed);
        for (const holdout::ExactMoveValue& value : result.moves) {
            Board child = board;
            rules::apply_move(child, value.move, side);
            KADOKA_REQUIRE(value.disc_difference == naive_value(child, opponent(side), false, side));
        }
        ++checked;
    }
    KADOKA_REQUIRE(checked >= 10);
}

/*
{
  "責務": { "legacy_solve_exact_root": "切替前（5333659）の solve_exact_root と同じ手順で、bitboard_exact::solve_root を直接呼んで ExactRootResult を作る。一致検査の基準" },
  "引数": { "state": "根の局面", "max_nodes": "ノード上限" },
  "戻り値": { "holdout::ExactRootResult": "切替前と同じ写し方の結果" }
}
*/
holdout::ExactRootResult legacy_solve_exact_root(const CoreState& state, std::uint64_t max_nodes) {
    const Board board = board_from_core_state(state);
    const bitboard_exact::BitboardExactResult solved =
        bitboard_exact::solve_root(board, state.side_to_move, max_nodes);
    holdout::ExactRootResult result;
    result.completed = solved.completed;
    result.budget_exhausted = solved.budget_exhausted;
    result.nodes = solved.nodes;
    for (const bitboard_exact::BitboardExactMove& move : solved.moves) {
        result.moves.push_back(holdout::ExactMoveValue{move.move, move.disc_difference});
    }
    return result;
}

/*
{
  "責務": { "require_same_exact_result": "2つの ExactRootResult が completed・budget_exhausted・nodes・moves まで同じことを検査する" },
  "引数": { "actual": "切替後の結果", "expected": "切替前の結果" }
}
*/
void require_same_exact_result(
    const holdout::ExactRootResult& actual,
    const holdout::ExactRootResult& expected) {
    KADOKA_REQUIRE(actual.completed == expected.completed);
    KADOKA_REQUIRE(actual.budget_exhausted == expected.budget_exhausted);
    KADOKA_REQUIRE(actual.nodes == expected.nodes);
    KADOKA_REQUIRE(actual.moves.size() == expected.moves.size());
    for (std::size_t i = 0; i < actual.moves.size(); ++i) {
        KADOKA_REQUIRE(actual.moves[i].move == expected.moves[i].move);
        KADOKA_REQUIRE(actual.moves[i].disc_difference == expected.moves[i].disc_difference);
    }
}

/*
{
  "責務": { "test_exact_adapter_matches_legacy_results": "アダプタ経由の solve_exact_root が切替前の直接呼び出しと同じ結果になることを確かめる" },
  "処理": [
    "固定 seed の乱択局面（終局間際を含む）を、十分な上限・小さい上限・0 で比べる",
    "全マス同色の終局局面と、片側だけ打てる pass の根も比べる"
  ]
}
*/
void test_exact_adapter_matches_legacy_results() {
    std::size_t truncated = 0;
    std::mt19937 rng(20261215U);
    for (int game = 0; game < 60; ++game) {
        Board board(6);
        board.reset();
        Player side = Player::Black;
        // 空きが 8〜12 になるまでランダムに進め、pass も自然に混ぜる
        const std::size_t stop = 8 + static_cast<std::size_t>(game % 5);
        while (holdout::count_empties(make_state(board, side)) > stop) {
            const auto legal = rules::legal_moves(board, side);
            if (legal.empty()) {
                if (!rules::has_legal_move(board, opponent(side))) break;
                side = opponent(side);
                continue;
            }
            rules::apply_move(board, legal[rng() % legal.size()], side);
            side = opponent(side);
        }
        for (const Player root_side : {side, opponent(side)}) {
            const CoreState state = make_state(board, root_side);
            for (const std::uint64_t budget : {std::uint64_t{0}, std::uint64_t{1}, std::uint64_t{50}, std::uint64_t{10000000}}) {
                const holdout::ExactRootResult actual = holdout::solve_exact_root(state, budget);
                require_same_exact_result(actual, legacy_solve_exact_root(state, budget));
                if (actual.budget_exhausted && budget > 0) ++truncated;
            }
        }
    }
    // 打ち切りの局面が実際に含まれていること（pass・終局は下の固定局面で確かめる）
    KADOKA_REQUIRE(truncated >= 1);

    // 全マス黒（黒番は終局、白番も合法手なしの終局）
    const Board full = fill_except(8, Cell::Black, {});
    for (const Player root_side : {Player::Black, Player::White}) {
        const CoreState state = make_state(full, root_side);
        require_same_exact_result(holdout::solve_exact_root(state, 1000), legacy_solve_exact_root(state, 1000));
    }

    // 黒だけが打てる 1 マス空きの盤を白番で見る pass の根（白は盤の端の1石だけで打てない）
    Board pass_board = fill_except(8, Cell::Black, {Position{0, 0}});
    pass_board.set(Position{0, 1}, Cell::White);
    const CoreState white_root = make_state(pass_board, Player::White);
    KADOKA_REQUIRE(rules::legal_moves(pass_board, Player::White).empty());
    KADOKA_REQUIRE(rules::has_legal_move(pass_board, Player::Black));
    require_same_exact_result(
        holdout::solve_exact_root(white_root, 1000), legacy_solve_exact_root(white_root, 1000));
    KADOKA_REQUIRE(holdout::solve_exact_root(white_root, 1000).completed);
}

/*
{
  "責務": { "test_exact_root_routes_large_board_to_reference": "一辺10の盤で solve_exact_root が配列版の参照実装と同じ結果になることを確かめる（#382）" },
  "処理": [
    "固定 seed の乱択で、空きが 6〜9 の一辺10の局面を作る",
    "合法手がある根の手番ごとに、上限 0・50・100000 で solve_exact_root と solve_exact_root_reference を比べる"
  ],
  "補足": ["一辺10以上は standard 契約の対象外のため、配列版の参照実装へ振り分けられる"]
}
*/
void test_exact_root_routes_large_board_to_reference() {
    // 一辺10の盤は既定の初期配置から、固定 seed の乱択で進める
    std::mt19937 rng(20261217U);
    std::size_t compared = 0;
    for (int game = 0; game < 12; ++game) {
        Board board(10);
        board.reset();
        Player side = Player::Black;
        // 空きが 6〜9 になるまで進め、pass も自然に混ぜる
        const std::size_t stop = 6 + static_cast<std::size_t>(game % 4);
        while (holdout::count_empties(make_state(board, side)) > stop) {
            const auto legal = rules::legal_moves(board, side);
            if (legal.empty()) {
                if (!rules::has_legal_move(board, opponent(side))) break;
                side = opponent(side);
                continue;
            }
            rules::apply_move(board, legal[rng() % legal.size()], side);
            side = opponent(side);
        }
        for (const Player root_side : {side, opponent(side)}) {
            // 合法手が無い根は比べる対象が無いので飛ばす
            if (!rules::has_legal_move(board, root_side)) continue;
            const CoreState state = make_state(board, root_side);
            for (const std::uint64_t budget : {std::uint64_t{0}, std::uint64_t{50}, std::uint64_t{100000}}) {
                require_same_exact_result(
                    holdout::solve_exact_root(state, budget),
                    holdout::solve_exact_root_reference(state, budget));
                ++compared;
            }
        }
    }
    // 比べた局面が実際に存在すること
    KADOKA_REQUIRE(compared >= 1);
}

}  // namespace

int main() {
    test_replay_yields_every_ply_of_a_converted_game();
    test_recorder_ply_matches_replay();
    test_split_is_deterministic_and_game_level();
    test_split_extremes_and_balance();
    test_split_depends_on_seed();
    test_split_rejects_invalid_permille();
    test_empty_count_and_range();
    test_exact_single_move_value();
    test_exact_matches_naive_search();
    test_exact_budget_is_reported();
    test_exact_6x6_matches_naive_search();
    test_exact_root_without_moves_is_complete_and_empty();
    test_exact_adapter_matches_legacy_results();
    test_exact_root_routes_large_board_to_reference();
    test_score_teacher_move_cases();
    test_summary_counts_and_rates();
    test_summary_is_zero_without_evaluations();
    test_reference_teacher_is_legal_and_deterministic();
    return 0;
}
