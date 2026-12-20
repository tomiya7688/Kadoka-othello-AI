#include <cstddef>
#include <cstdint>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/pgn_import.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/slime_experience.hpp"
#include "kadoka_othello/slime_memory.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::slime;
namespace pgn = kadoka::othello::pgn;

namespace {

/*
{
  "責務": { "SyntheticGame": "テスト用に、合成した1局の手順と結果を保持する" },
  "フィールド": {
    "tokens": "パスを含まない手順トークン（例: f5）",
    "passes": "手順の途中で打てる手が無く、推定されるパスの数",
    "black": "終局時の黒石数",
    "white": "終局時の白石数"
  }
}
*/
struct SyntheticGame {
    std::vector<std::string> tokens;
    std::size_t passes{};
    std::size_t black{};
    std::size_t white{};
};

/*
{
  "責務": { "to_token": "盤上の座標を手のトークン（例: f5）にする" },
  "引数": { "position": "座標（col は a=0、row は 1段目=0）" },
  "戻り値": { "string": "列記号と行記号の2文字" }
}
*/
std::string to_token(Position position) {
    return std::string(1, static_cast<char>('a' + position.col)) +
           std::string(1, static_cast<char>('1' + position.row));
}

/*
{
  "責務": { "generate_game": "乱数の種から、合法手を一様に選んで終局まで打つ合成の1局を作る" },
  "処理": [
    "手番側に打てる手が無ければ、相手番へ移す（パスとして数える）",
    "両者とも打てなくなるまで、合法手から乱数で1手選ぶ"
  ],
  "引数": { "seed": "乱数の種" },
  "戻り値": { "SyntheticGame": "手順、パスの数、終局時の石数" }
}
*/
SyntheticGame generate_game(std::uint32_t seed) {
    std::mt19937 rng(seed);
    Board board(8);
    Player side = Player::Black;
    SyntheticGame game;
    while (true) {
        const std::vector<Position> moves = rules::legal_moves(board, side);
        if (moves.empty()) {
            if (!rules::has_legal_move(board, opponent(side))) break;
            ++game.passes;
            side = opponent(side);
            continue;
        }
        const Position choice = moves[rng() % moves.size()];
        game.tokens.push_back(to_token(choice));
        rules::apply_move(board, choice, side);
        side = opponent(side);
    }
    game.black = board.count(Cell::Black);
    game.white = board.count(Cell::White);
    return game;
}

/*
{
  "責務": { "expected_result": "石数から、空きマスを勝者に加えた Result の文字列（黒-白）を作る" },
  "引数": { "black": "黒石数", "white": "白石数" },
  "戻り値": { "string": "例: 33-31" }
}
*/
std::string expected_result(std::size_t black, std::size_t white) {
    const std::size_t empties = 64 - black - white;
    if (black > white) black += empties;
    else if (white > black) white += empties;
    else {
        black += empties / 2;
        white += empties - empties / 2;
    }
    return std::to_string(black) + "-" + std::to_string(white);
}

/*
{
  "責務": { "render_pgn": "合成した1局を PGN のテキストにする（テスト用の入力）" },
  "処理": [
    "タグ Event と Result を書く",
    "手番番号を付けて手順を並べ、最後に石数の形式の結果を書く"
  ],
  "引数": { "game": "書き出す合成の1局", "result": "Result タグの値。空なら書かない" },
  "戻り値": { "string": "PGN のテキスト" }
}
*/
std::string render_pgn(const SyntheticGame& game, const std::string& result) {
    std::ostringstream out;
    out << "[Event \"synthetic\"]\n";
    if (!result.empty()) out << "[Result \"" << result << "\"]\n";
    out << "\n";
    for (std::size_t index = 0; index < game.tokens.size(); ++index) {
        if (index % 2 == 0) out << (index / 2 + 1) << ". ";
        out << game.tokens[index] << ' ';
    }
    out << "31-33\n";
    return out.str();
}

/*
{
  "責務": { "count_events": "変換した局の指し手の数（事象の種類ごと）" }
}
*/
std::size_t count_events(const GameRecord& record, const std::string& type) {
    std::size_t count = 0;
    for (const GameAuxRecord& event : record.aux_events) {
        if (event.event_type == type) ++count;
    }
    return count;
}

/*
{
  "責務": { "test_parse_headers_and_movetext": "手順の解析: タグ・手番番号・注釈・変化・NAG・結果記号を除き、局を分ける" }
}
*/
void test_parse_headers_and_movetext() {
    const std::string text =
        "[Event \"fixture\"]\n"
        "[Result \"33-31\"]\n"
        "\n"
        "1. f5 {comment\n"
        "spanning two lines} d6 ; line comment e6\n"
        "2. c3 $1 (2. f4 e3) d3 31-33 1-0\n"
        "\n"
        "[Event \"second\"]\n"
        "\n"
        "1. f5 *\n";
    const std::vector<pgn::PgnGame> games = pgn::parse_pgn_games(text);
    KADOKA_REQUIRE(games.size() == 2);
    KADOKA_REQUIRE(games[0].headers.at("Result") == "33-31");
    const std::vector<std::string> expected{"f5", "d6", "c3", "d3"};
    KADOKA_REQUIRE(games[0].tokens == expected);
    KADOKA_REQUIRE(games[1].headers.at("Event") == "second");
    KADOKA_REQUIRE(games[1].tokens == std::vector<std::string>{"f5"});
    KADOKA_REQUIRE(pgn::parse_pgn_games("").empty());
}

/*
{
  "責務": { "test_complete_games_convert_with_implicit_passes": "合成の完全な局は、パスを推定して終局まで変換され、記録の不変条件と取り込み形を満たす" }
}
*/
void test_complete_games_convert_with_implicit_passes() {
    std::size_t games_with_pass = 0;
    for (std::uint32_t seed = 1; seed <= 200; ++seed) {
        const SyntheticGame game = generate_game(seed);
        if (game.passes > 0) ++games_with_pass;

        const std::string id = "fixture-game-" + std::to_string(seed);
        const std::vector<pgn::PgnGame> parsed =
            pgn::parse_pgn_games(render_pgn(game, expected_result(game.black, game.white)));
        KADOKA_REQUIRE(parsed.size() == 1);
        const pgn::PgnConversion conversion =
            pgn::convert_pgn_game(parsed.front(), id, pgn::PgnConversionOptions{});

        KADOKA_REQUIRE(conversion.status == pgn::PgnConversionStatus::Converted);
        KADOKA_REQUIRE(conversion.result_check == pgn::PgnResultCheck::Match);
        KADOKA_REQUIRE(conversion.moves == game.tokens.size());
        KADOKA_REQUIRE(conversion.passes == game.passes);
        KADOKA_REQUIRE(conversion.record.has_value());

        const GameRecord& record = *conversion.record;
        KADOKA_REQUIRE(validate_game_record(record));
        // 初期局面と、指し手・pass の後ごとの局面（ply 0 から連続する）を持つ（#149）
        KADOKA_REQUIRE(record.board_states.size() == game.tokens.size() + game.passes + 1);
        KADOKA_REQUIRE(record.board_states.front().ply == 0);
        KADOKA_REQUIRE(record.board_states.back().ply == game.tokens.size() + game.passes);
        KADOKA_REQUIRE(count_events(record, "move") == game.tokens.size());
        KADOKA_REQUIRE(count_events(record, "pass") == game.passes);
        KADOKA_REQUIRE(count_events(record, "terminal") == 1);

        // 終局は最後の事象で、手数は指し手とパスの合計
        const GameAuxRecord& last = record.aux_events.back();
        KADOKA_REQUIRE(last.event_type == "terminal");
        KADOKA_REQUIRE(last.ply == game.tokens.size() + game.passes);
        KADOKA_REQUIRE(last.terminal.has_value());
        KADOKA_REQUIRE(last.terminal->black_discs == game.black);
        KADOKA_REQUIRE(last.terminal->white_discs == game.white);
        const Winner winner = game.black > game.white ? Winner::Black
                              : game.white > game.black ? Winner::White
                                                        : Winner::Draw;
        KADOKA_REQUIRE(last.terminal->winner == winner);

        // 推定したパスは、行為者つきで打てる手が無い時だけ書かれる
        for (const GameAuxRecord& event : record.aux_events) {
            KADOKA_REQUIRE(event.actor.has_value() || event.event_type == "terminal");
            KADOKA_REQUIRE(event.game_id == id);
        }
    }
    // パスを含む局が実際に検査されていることを確かめる
    KADOKA_REQUIRE(games_with_pass > 0);
}

/*
{
  "責務": { "test_converted_games_enter_existing_import_path": "変換結果は既存の取り込み経路（import_game_records）に入り、件数が一致する" }
}
*/
void test_converted_games_enter_existing_import_path() {
    std::vector<GameRecord> records;
    std::size_t expected_moves = 0;
    std::size_t expected_passes = 0;
    for (std::uint32_t seed = 500; seed < 505; ++seed) {
        const SyntheticGame game = generate_game(seed);
        const pgn::PgnConversion conversion = pgn::convert_pgn_game(
            pgn::parse_pgn_games(render_pgn(game, expected_result(game.black, game.white))).front(),
            "import-game-" + std::to_string(seed),
            pgn::PgnConversionOptions{});
        KADOKA_REQUIRE(conversion.status == pgn::PgnConversionStatus::Converted);
        records.push_back(*conversion.record);
        expected_moves += game.tokens.size();
        expected_passes += game.passes;
    }

    SlimeMemoryStore store(400, 3);
    ExperienceImportOptions options;
    options.source = ExperienceSource::Teacher;
    options.repeat_exposure = 1;
    const ExperienceImportSummary summary = import_game_records(store, records, options);
    KADOKA_REQUIRE(summary.games == records.size());
    KADOKA_REQUIRE(summary.moves == expected_moves);
    KADOKA_REQUIRE(summary.passes == expected_passes);
    KADOKA_REQUIRE(store.check_invariants());
}

/*
{
  "責務": { "test_converted_record_round_trips_through_jsonl": "記録は JSONL へ書いて読み直しても同じ内容になる" }
}
*/
void test_converted_record_round_trips_through_jsonl() {
    const SyntheticGame game = generate_game(7);
    const pgn::PgnConversion conversion = pgn::convert_pgn_game(
        pgn::parse_pgn_games(render_pgn(game, expected_result(game.black, game.white))).front(),
        "jsonl-game-7",
        pgn::PgnConversionOptions{});
    KADOKA_REQUIRE(conversion.status == pgn::PgnConversionStatus::Converted);
    const GameRecord& record = *conversion.record;

    std::ostringstream board_out;
    std::ostringstream aux_out;
    write_game_record_jsonl(record, board_out, aux_out);
    std::istringstream board_in(board_out.str());
    std::istringstream aux_in(aux_out.str());
    const GameRecord restored = read_game_record_jsonl(board_in, aux_in);

    KADOKA_REQUIRE(validate_game_record(restored));
    KADOKA_REQUIRE(restored.game_id == record.game_id);
    KADOKA_REQUIRE(restored.aux_events.size() == record.aux_events.size());
    KADOKA_REQUIRE(restored.board_states.front().state.cells == record.board_states.front().state.cells);
}

/*
{
  "責務": { "test_unfinished_game_is_discarded_by_default": "未終局の局は既定で捨て、指定した時だけ terminal の無い記録を返す" }
}
*/
void test_unfinished_game_is_discarded_by_default() {
    const std::vector<pgn::PgnGame> games = pgn::parse_pgn_games("1. f5 d6 *\n");
    KADOKA_REQUIRE(games.size() == 1);

    const pgn::PgnConversion discarded =
        pgn::convert_pgn_game(games.front(), "unfinished-1", pgn::PgnConversionOptions{});
    KADOKA_REQUIRE(discarded.status == pgn::PgnConversionStatus::Unfinished);
    KADOKA_REQUIRE(!discarded.record.has_value());

    pgn::PgnConversionOptions keep;
    keep.include_unfinished = true;
    const pgn::PgnConversion kept = pgn::convert_pgn_game(games.front(), "unfinished-1", keep);
    KADOKA_REQUIRE(kept.status == pgn::PgnConversionStatus::Unfinished);
    KADOKA_REQUIRE(kept.record.has_value());
    KADOKA_REQUIRE(validate_game_record(*kept.record));
    KADOKA_REQUIRE(count_events(*kept.record, "terminal") == 0);
    KADOKA_REQUIRE(count_events(*kept.record, "move") == 2);
}

/*
{
  "責務": { "test_illegal_and_malformed_tokens_are_reported": "非合法手、終局後の手、解釈できないトークンは、それぞれの状態で返す" }
}
*/
void test_illegal_and_malformed_tokens_are_reported() {
    const pgn::PgnConversion illegal = pgn::convert_pgn_game(
        pgn::parse_pgn_games("1. a1 *\n").front(), "illegal-1", pgn::PgnConversionOptions{});
    KADOKA_REQUIRE(illegal.status == pgn::PgnConversionStatus::Illegal);
    KADOKA_REQUIRE(!illegal.record.has_value());

    const pgn::PgnConversion malformed = pgn::convert_pgn_game(
        pgn::parse_pgn_games("1. zz *\n").front(), "malformed-1", pgn::PgnConversionOptions{});
    KADOKA_REQUIRE(malformed.status == pgn::PgnConversionStatus::Malformed);

    // 終局した局に続く手は、非合法として扱う
    const SyntheticGame game = generate_game(11);
    std::string text = render_pgn(game, expected_result(game.black, game.white));
    text.insert(text.find("31-33"), "f5 ");
    const pgn::PgnConversion after_end = pgn::convert_pgn_game(
        pgn::parse_pgn_games(text).front(), "after-end-1", pgn::PgnConversionOptions{});
    KADOKA_REQUIRE(after_end.status == pgn::PgnConversionStatus::Illegal);
}

/*
{
  "責務": { "test_result_check_is_reported_without_rejecting": "結果の照合: 一致・不一致・Result なしを区別し、不一致でも変換は続ける" }
}
*/
void test_result_check_is_reported_without_rejecting() {
    const SyntheticGame game = generate_game(21);
    const pgn::PgnConversion mismatch = pgn::convert_pgn_game(
        pgn::parse_pgn_games(render_pgn(game, "1-63")).front(),
        "result-1",
        pgn::PgnConversionOptions{});
    KADOKA_REQUIRE(mismatch.status == pgn::PgnConversionStatus::Converted);
    KADOKA_REQUIRE(mismatch.result_check == pgn::PgnResultCheck::Mismatch);

    const pgn::PgnConversion absent = pgn::convert_pgn_game(
        pgn::parse_pgn_games(render_pgn(game, "")).front(),
        "result-2",
        pgn::PgnConversionOptions{});
    KADOKA_REQUIRE(absent.status == pgn::PgnConversionStatus::Converted);
    KADOKA_REQUIRE(absent.result_check == pgn::PgnResultCheck::Absent);
}

/*
{
  "責務": { "test_empty_game_id_is_rejected": "空の識別子は受け付けない" }
}
*/
void test_empty_game_id_is_rejected() {
    bool thrown = false;
    try {
        static_cast<void>(pgn::convert_pgn_game(
            pgn::PgnGame{}, "", pgn::PgnConversionOptions{}));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

/*
{
  "責務": { "test_summary_counts_add_up": "内訳の合算: 局数は各区分の合計に一致する" }
}
*/
void test_summary_counts_add_up() {
    pgn::PgnImportSummary summary;
    const SyntheticGame game = generate_game(33);
    const std::string text = render_pgn(game, expected_result(game.black, game.white));
    summary.add(pgn::convert_pgn_game(pgn::parse_pgn_games(text).front(), "sum-1", {}));
    summary.add(pgn::convert_pgn_game(pgn::parse_pgn_games("1. f5 *\n").front(), "sum-2", {}));
    summary.add(pgn::convert_pgn_game(pgn::parse_pgn_games("1. a1 *\n").front(), "sum-3", {}));
    summary.add(pgn::convert_pgn_game(pgn::parse_pgn_games("1. zz *\n").front(), "sum-4", {}));

    KADOKA_REQUIRE(summary.games == 4);
    KADOKA_REQUIRE(summary.converted == 1);
    KADOKA_REQUIRE(summary.unfinished == 1);
    KADOKA_REQUIRE(summary.illegal == 1);
    KADOKA_REQUIRE(summary.malformed == 1);
    KADOKA_REQUIRE(summary.converted + summary.unfinished + summary.illegal + summary.malformed == summary.games);
    KADOKA_REQUIRE(summary.moves == game.tokens.size());
    KADOKA_REQUIRE(summary.result_match == 1);
}

}  // namespace

int main() {
    try {
        test_parse_headers_and_movetext();
        test_complete_games_convert_with_implicit_passes();
        test_converted_games_enter_existing_import_path();
        test_converted_record_round_trips_through_jsonl();
        test_unfinished_game_is_discarded_by_default();
        test_illegal_and_malformed_tokens_are_reported();
        test_result_check_is_reported_without_rejecting();
        test_empty_game_id_is_rejected();
        test_summary_counts_add_up();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_pgn_import_tests passed\n";
    return 0;
}
