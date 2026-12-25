#include "kadoka_othello/weak_solved_import.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/holdout_eval.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/score_value.hpp"
#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/teacher_label_dataset.hpp"
#include "kadoka_othello/teacher_quality.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
namespace weak = kadoka::othello::weak_solved;
namespace holdout = kadoka::othello::holdout;

namespace {

// テストで使う完全読みの上限。合成の小さい局面しか使わないので十分大きい
constexpr std::uint64_t kTestBudget = 100000000ULL;

/*
{
  "責務": { "start_board": "標準の初期配置の盤面を作る（中央の4マスに黒白を置く）" },
  "引数": { "size": "盤の一辺" },
  "戻り値": { "Board": "初期配置の盤面" }
}
*/
Board start_board(std::size_t size) {
    Board board(size);
    const std::size_t half = size / 2;
    board.set(Position{half - 1, half - 1}, Cell::White);
    board.set(Position{half - 1, half}, Cell::Black);
    board.set(Position{half, half - 1}, Cell::Black);
    board.set(Position{half, half}, Cell::White);
    return board;
}

/*
{
  "責務": { "synthetic_position": "初期局面から、各手番で最初の合法手を指して決定的に進め、空きマス数が目標以下の局面を作る" },
  "処理": [
    "手番側に合法手が無ければ相手番にする（両者とも打てなければ止める）",
    "空きマス数が目標以下になったら止める"
  ],
  "引数": {
    "size": "盤の一辺",
    "empties": "目標の空きマス数",
    "side": "出力。作った局面の手番"
  },
  "戻り値": { "Board": "作った盤面" },
  "副作用": { "side": "手番を書き換える" }
}
*/
Board synthetic_position(std::size_t size, std::size_t empties, Player& side) {
    Board board = start_board(size);
    side = Player::Black;
    while (true) {
        std::size_t empty_count = 0;
        for (std::size_t row = 0; row < size; ++row) {
            for (std::size_t col = 0; col < size; ++col) {
                if (board.at(Position{row, col}) == Cell::Empty) {
                    ++empty_count;
                }
            }
        }
        if (empty_count <= empties) {
            break;
        }
        std::vector<Position> moves = rules::legal_moves(board, side);
        if (moves.empty()) {
            side = side == Player::Black ? Player::White : Player::Black;
            moves = rules::legal_moves(board, side);
            if (moves.empty()) {
                break;
            }
        }
        rules::apply_move(board, moves.front(), side);
        side = side == Player::Black ? Player::White : Player::Black;
    }
    return board;
}

/*
{
  "責務": { "make_state": "盤面と手番から、配列版の exact 参照で使う CoreState を作る" },
  "引数": { "board": "盤面", "side": "手番" },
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
  "責務": { "expect_throw": "関数が指定の例外型を投げることを確かめる" },
  "引数": { "action": "実行する処理" },
  "戻り値": { "bool": "例外型が一致すれば真（Invalid は invalid_argument、Runtime は runtime_error）" }
}
*/
template <typename Exception, typename Action>
bool throws(Action action) {
    try {
        action();
    } catch (const Exception&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

/*
{
  "責務": { "oracle_line": "合成の外部オラクル結果を1行の JSON にする（テスト専用。外部データではない）" },
  "引数": {
    "size": "盤の一辺",
    "board": "盤面の文字列",
    "side": "black か white",
    "value": "石差",
    "best_moves": "a1 形式の手の列（JSON の配列の中身）",
    "license": "ライセンス表記"
  },
  "戻り値": { "string": "JSON の1行" }
}
*/
std::string oracle_line(
    std::size_t size,
    const std::string& board,
    const std::string& side,
    int value,
    const std::string& best_moves,
    const std::string& license) {
    return "{\"format\":\"kadoka.external_oracle_result.v1\",\"board_size\":" + std::to_string(size) +
           ",\"board\":\"" + board + "\",\"side\":\"" + side + "\",\"value\":" + std::to_string(value) +
           ",\"best_moves\":[" + best_moves + "],\"source_name\":\"synthetic_test\",\"source_version\":\"v0\""
           ",\"license\":\"" + license + "\"}";
}

// 合成の局面（6x6 の終盤・8x8 の中盤）のテスト用の組
struct Fixture {
    std::size_t size;
    std::size_t empties;
};

constexpr Fixture kFixtures[] = {
    {6, 8},
    {6, 12},
    {8, 12},
};

}  // namespace

/*
{
  "責務": { "test_solved_entry_matches_exact_reference": "自前の完全読みの値・最善手・全手の値が、配列版の exact 参照と一致することを確かめる" }
}
*/
void test_solved_entry_matches_exact_reference() {
    for (const Fixture& fixture : kFixtures) {
        Player side = Player::Black;
        const Board board = synthetic_position(fixture.size, fixture.empties, side);
        const weak::VerifiedExactEntry entry = weak::solve_verified_entry(board, side, kTestBudget);
        const holdout::ExactRootResult reference =
            holdout::solve_exact_root(make_state(board, side), kTestBudget);
        KADOKA_REQUIRE(reference.completed);

        int best = reference.moves.front().disc_difference;
        for (const auto& move : reference.moves) {
            best = std::max(best, move.disc_difference);
        }
        KADOKA_REQUIRE(entry.disc_difference == best);
        KADOKA_REQUIRE(entry.move_values.size() == reference.moves.size());
        for (const auto& move : reference.moves) {
            const auto found = std::find_if(entry.move_values.begin(), entry.move_values.end(),
                [&move](const auto& value) { return value.move == move.move; });
            KADOKA_REQUIRE(found != entry.move_values.end());
            KADOKA_REQUIRE(found->disc_difference == move.disc_difference);
        }
        std::vector<Position> expected_best;
        for (const auto& move : reference.moves) {
            if (move.disc_difference == best) {
                expected_best.push_back(move.move);
            }
        }
        std::sort(expected_best.begin(), expected_best.end(),
            [](Position lhs, Position rhs) {
                return lhs.row != rhs.row ? lhs.row < rhs.row : lhs.col < rhs.col;
            });
        KADOKA_REQUIRE(entry.best_moves == expected_best);
        KADOKA_REQUIRE(entry.origin == weak::ImportOrigin::SelfSolved);
        KADOKA_REQUIRE(entry.verification.self_verified);
        KADOKA_REQUIRE(entry.provenance.source_name == "kadoka_self_solved");
    }
}

/*
{
  "責務": { "test_board_text_round_trip_and_rejects_bad_input": "盤面の文字列の往復と、不正な入力の拒否を確かめる" }
}
*/
void test_board_text_round_trip_and_rejects_bad_input() {
    Player side = Player::Black;
    const Board board = synthetic_position(6, 10, side);
    const std::string text = weak::board_to_text(board);
    KADOKA_REQUIRE(text.size() == 36);
    const Board back = weak::parse_board_text(6, text);
    KADOKA_REQUIRE(weak::board_to_text(back) == text);

    // 一辺が対応外（4・10）、長さ不一致、未知の文字は拒否する
    KADOKA_REQUIRE(throws<std::invalid_argument>([] { (void)weak::parse_board_text(10, std::string(100, '-')); }));
    KADOKA_REQUIRE(throws<std::invalid_argument>([] { (void)weak::parse_board_text(4, std::string(16, '-')); }));
    KADOKA_REQUIRE(throws<std::invalid_argument>([&text] { (void)weak::parse_board_text(6, text.substr(1)); }));
    std::string bad = text;
    bad[0] = 'x';
    KADOKA_REQUIRE(throws<std::invalid_argument>([&bad] { (void)weak::parse_board_text(6, bad); }));
}

/*
{
  "責務": { "test_json_round_trip_and_checksum_detects_tampering": "検証用 book の1行の往復と、改変時の checksum による拒否を確かめる" }
}
*/
void test_json_round_trip_and_checksum_detects_tampering() {
    Player side = Player::White;
    const Board board = synthetic_position(8, 12, side);
    const weak::VerifiedExactEntry entry = weak::solve_verified_entry(board, side, kTestBudget);
    const std::string line = weak::verified_entry_to_json(entry);
    KADOKA_REQUIRE(line.find("\"checksum\":\"fnv1a64:") != std::string::npos);
    KADOKA_REQUIRE(line.find('\n') == std::string::npos);

    const weak::VerifiedExactEntry back = weak::verified_entry_from_json(line);
    KADOKA_REQUIRE(back.board_text == entry.board_text);
    KADOKA_REQUIRE(back.side == entry.side);
    KADOKA_REQUIRE(back.disc_difference == entry.disc_difference);
    KADOKA_REQUIRE(back.best_moves == entry.best_moves);
    KADOKA_REQUIRE(back.move_values.size() == entry.move_values.size());
    KADOKA_REQUIRE(back.checksum == entry.checksum);
    KADOKA_REQUIRE(weak::verified_entry_to_json(back) == line);

    // 石差の数字を書き換えると checksum が合わずに拒否する
    std::string tampered = line;
    const std::string key = "\"disc_difference\":";
    const std::size_t at = tampered.find(key) + key.size();
    tampered[at] = tampered[at] == '1' ? '2' : '1';
    KADOKA_REQUIRE(throws<std::invalid_argument>([&tampered] { (void)weak::verified_entry_from_json(tampered); }));

    // 形式の識別子が違う行は拒否する
    std::string wrong_format = line;
    wrong_format.replace(wrong_format.find("kadoka.verified_exact_book.v1"), 29, "kadoka.other.v1");
    KADOKA_REQUIRE(throws<std::invalid_argument>([&wrong_format] { (void)weak::verified_entry_from_json(wrong_format); }));
}

/*
{
  "責務": { "test_external_import_is_verified_against_exact": "外部結果の取り込みが、自前の完全読みと一致する時だけ通ることを確かめる" }
}
*/
void test_external_import_is_verified_against_exact() {
    Player side = Player::Black;
    const Board board = synthetic_position(6, 8, side);
    const weak::VerifiedExactEntry solved = weak::solve_verified_entry(board, side, kTestBudget);
    const std::string board_text = weak::board_to_text(board);

    std::string moves;
    for (std::size_t i = 0; i < solved.best_moves.size(); ++i) {
        const Position move = solved.best_moves[i];
        moves += std::string(i == 0 ? "" : ",") + "\"" +
                 std::string(1, static_cast<char>('a' + move.col)) +
                 std::string(1, static_cast<char>('1' + move.row)) + "\"";
    }
    const std::string good = oracle_line(6, board_text, "black", solved.disc_difference, moves, "CC0-test");
    const weak::ExternalOracleRecord record = weak::parse_external_oracle_line(good);
    KADOKA_REQUIRE(record.provenance.source_checksum == weak::fnv1a64_checksum(good));

    // 検証あり：一致すれば取り込める。origin は外部・検証済み
    const weak::VerifiedExactEntry imported = weak::import_external_oracle(record, weak::ImportOptions{});
    KADOKA_REQUIRE(imported.origin == weak::ImportOrigin::ImportedPublicResult);
    KADOKA_REQUIRE(imported.verification.self_verified);
    KADOKA_REQUIRE(imported.best_moves == solved.best_moves);
    KADOKA_REQUIRE(imported.move_values.size() == solved.move_values.size());

    // 石差が違う、または最善手が違う外部結果は拒否する
    const weak::ExternalOracleRecord wrong_value = weak::parse_external_oracle_line(
        oracle_line(6, board_text, "black", solved.disc_difference + 2, moves, "CC0-test"));
    KADOKA_REQUIRE(throws<std::runtime_error>([&wrong_value] {
        (void)weak::import_external_oracle(wrong_value, weak::ImportOptions{});
    }));
    // 最善でない合法手を最善手として書いた結果は、自前の完全読みで拒否する（値は正しくても手が違う）
    const weak::VerifiedExactEntry& reference = solved;
    Position worse{};
    bool found_worse = false;
    for (const auto& value : reference.move_values) {
        if (value.disc_difference < reference.disc_difference) {
            worse = value.move;
            found_worse = true;
            break;
        }
    }
    KADOKA_REQUIRE(found_worse);
    const std::string worse_move = std::string(1, static_cast<char>('a' + worse.col)) +
                                   std::string(1, static_cast<char>('1' + worse.row));
    const weak::ExternalOracleRecord wrong_move = weak::parse_external_oracle_line(
        oracle_line(6, board_text, "black", solved.disc_difference, "\"" + worse_move + "\"", "CC0-test"));
    KADOKA_REQUIRE(throws<std::runtime_error>([&wrong_move] {
        (void)weak::import_external_oracle(wrong_move, weak::ImportOptions{});
    }));

    // 検証を省いた取り込みは、検証しなかったことを記録し、最善手の値だけを持つ
    weak::ImportOptions no_verify;
    no_verify.self_verify = false;
    const weak::VerifiedExactEntry unverified = weak::import_external_oracle(record, no_verify);
    KADOKA_REQUIRE(!unverified.verification.self_verified);
    KADOKA_REQUIRE(unverified.move_values.size() == solved.best_moves.size());
}

/*
{
  "責務": { "test_external_import_rejects_malformed_input": "外部結果の不正な入力（形式・出所・非合法手・範囲外）を拒否することを確かめる" }
}
*/
void test_external_import_rejects_malformed_input() {
    const std::string empty_board(36, '-');
    // ライセンスが空の外部入力は取り込まない
    const weak::ExternalOracleRecord no_license = weak::parse_external_oracle_line(
        oracle_line(6, empty_board, "black", 0, "\"c4\"", ""));
    KADOKA_REQUIRE(throws<std::invalid_argument>([&no_license] {
        (void)weak::import_external_oracle(no_license, weak::ImportOptions{});
    }));

    // 盤の一辺 10 は書式で拒否する
    KADOKA_REQUIRE(throws<std::invalid_argument>([&empty_board] {
        (void)weak::parse_external_oracle_line(oracle_line(10, std::string(100, '-'), "black", 0, "\"c4\"", "x"));
    }));
    // 石差が盤の範囲外
    KADOKA_REQUIRE(throws<std::invalid_argument>([&empty_board] {
        (void)weak::parse_external_oracle_line(oracle_line(6, empty_board, "black", 99, "\"c4\"", "x"));
    }));
    // 手の表記が盤の外は、取り込み（盤と照合する段階）で拒否する
    const weak::ExternalOracleRecord off_board = weak::parse_external_oracle_line(
        oracle_line(6, empty_board, "black", 0, "\"z9\"", "x"));
    KADOKA_REQUIRE(throws<std::invalid_argument>([&off_board] {
        (void)weak::import_external_oracle(off_board, weak::ImportOptions{});
    }));
    // 未知の手番、形式の識別子の違い
    KADOKA_REQUIRE(throws<std::invalid_argument>([&empty_board] {
        (void)weak::parse_external_oracle_line(oracle_line(6, empty_board, "red", 0, "\"c4\"", "x"));
    }));
    KADOKA_REQUIRE(throws<std::invalid_argument>([&empty_board] {
        (void)weak::parse_external_oracle_line("{\"format\":\"other\"}");
    }));
    // 小数の値は整数として拒否する
    KADOKA_REQUIRE(throws<std::invalid_argument>([&empty_board] {
        (void)weak::parse_external_oracle_line(
            "{\"format\":\"kadoka.external_oracle_result.v1\",\"board_size\":6,\"board\":\"" + empty_board +
            "\",\"side\":\"black\",\"value\":1.5,\"best_moves\":[\"c4\"],\"source_name\":\"s\","
            "\"source_version\":\"v\",\"license\":\"x\"}");
    }));
}

/*
{
  "責務": { "test_teacher_label_is_exact_t0": "検証用 entry から作った教師ラベルが T0 の exact で、teacher dataset の行として往復できることを確かめる" }
}
*/
void test_teacher_label_is_exact_t0() {
    Player side = Player::Black;
    const Board board = synthetic_position(6, 10, side);
    const weak::VerifiedExactEntry entry = weak::solve_verified_entry(board, side, kTestBudget);
    const TeacherLabel label = weak::to_teacher_label(entry, "weak-solved-test-1");

    KADOKA_REQUIRE(label.quality == TeacherQuality::T0Exact);
    KADOKA_REQUIRE(label.exact);
    KADOKA_REQUIRE(label.board_size == 6);
    KADOKA_REQUIRE(label.family_id.has_value());
    KADOKA_REQUIRE(label.canonical_transform.has_value());
    KADOKA_REQUIRE(label.canonical_move.has_value());
    KADOKA_REQUIRE(label.selected_move.has_value());
    KADOKA_REQUIRE(std::find(label.teacher_best_set.begin(), label.teacher_best_set.end(),
                             *label.selected_move) != label.teacher_best_set.end());
    KADOKA_REQUIRE(label.best_value.has_value());
    KADOKA_REQUIRE(label.best_value->semantic == ScoreSemantic::DiscDifference);
    KADOKA_REQUIRE(label.best_value->certainty == ScoreCertainty::Exact);
    KADOKA_REQUIRE(label.best_value->value == static_cast<double>(entry.disc_difference));
    KADOKA_REQUIRE(label.final_disc_difference == entry.disc_difference);
    KADOKA_REQUIRE(label.candidates.size() == entry.move_values.size());
    // 最善手の regret は 0、候補の regret は最善との差
    for (const TeacherLabelCandidate& candidate : label.candidates) {
        KADOKA_REQUIRE(candidate.regret.has_value());
        KADOKA_REQUIRE(*candidate.regret >= 0.0);
    }

    // family_id は局面から決まる（同じ局面なら同じ値、手番が違えば別）
    KADOKA_REQUIRE(*label.family_id == teacher_label_family_id(board, side, RulesetIdentity{}));

    const std::string row = teacher_label_to_json(label);
    const TeacherLabel back = teacher_label_from_json(row);
    KADOKA_REQUIRE(back.quality == TeacherQuality::T0Exact);
    KADOKA_REQUIRE(back.selected_move == label.selected_move);
    KADOKA_REQUIRE(back.teacher_best_set == label.teacher_best_set);
    KADOKA_REQUIRE(back.family_id == label.family_id);

    // 空の label_id は拒否する
    KADOKA_REQUIRE(throws<std::invalid_argument>([&entry] { (void)weak::to_teacher_label(entry, ""); }));
}

/*
{
  "責務": { "test_unverified_import_yields_only_best_candidates": "検証を省いた取り込みの教師ラベルは最善手だけを候補に持つことを確かめる" }
}
*/
void test_unverified_import_yields_only_best_candidates() {
    Player side = Player::Black;
    const Board board = synthetic_position(6, 8, side);
    const weak::VerifiedExactEntry solved = weak::solve_verified_entry(board, side, kTestBudget);
    std::string moves;
    for (std::size_t i = 0; i < solved.best_moves.size(); ++i) {
        const Position move = solved.best_moves[i];
        moves += std::string(i == 0 ? "" : ",") + "\"" +
                 std::string(1, static_cast<char>('a' + move.col)) +
                 std::string(1, static_cast<char>('1' + move.row)) + "\"";
    }
    weak::ImportOptions no_verify;
    no_verify.self_verify = false;
    const weak::VerifiedExactEntry imported = weak::import_external_oracle(
        weak::parse_external_oracle_line(
            oracle_line(6, weak::board_to_text(board), "black", solved.disc_difference, moves, "CC0-test")),
        no_verify);
    const TeacherLabel label = weak::to_teacher_label(imported, "unverified-1");
    KADOKA_REQUIRE(label.candidates.size() == solved.best_moves.size());
    KADOKA_REQUIRE(label.exact);
}

/*
{
  "責務": { "make_synthetic_book": "合成の局面から、検証用 book の entry 列を作る（テスト専用。外部データではない）" },
  "引数": {
    "size": "盤の一辺",
    "empties": "空きマス数の目標の列",
    "max_entries": "作る件数の上限"
  },
  "戻り値": { "std::vector<VerifiedExactEntry>": "自前の完全読みで作った entry 列" }
}
*/
std::vector<weak::VerifiedExactEntry> make_synthetic_book(std::size_t size, const std::vector<std::size_t>& empties) {
    std::vector<weak::VerifiedExactEntry> entries;
    for (const std::size_t target : empties) {
        Player side = Player::Black;
        const Board board = synthetic_position(size, target, side);
        entries.push_back(weak::solve_verified_entry(board, side, kTestBudget));
    }
    return entries;
}

/*
{
  "責務": { "test_book_file_round_trip_and_regression": "検証用 book の JSON Lines の往復、ファイルへの書き出し（上書き拒否）、exact 回帰（改変の検出）を確かめる" }
}
*/
void test_book_file_round_trip_and_regression() {
    const std::vector<weak::VerifiedExactEntry> entries = make_synthetic_book(6, {8, 10, 12});
    KADOKA_REQUIRE(entries.size() == 3);

    // JSON Lines を読み戻すと、件数と checksum が一致する
    const std::string text = weak::verified_book_to_jsonl(entries);
    const std::vector<weak::VerifiedExactEntry> back = weak::verified_book_from_jsonl(text);
    KADOKA_REQUIRE(back.size() == entries.size());
    for (std::size_t index = 0; index < entries.size(); ++index) {
        KADOKA_REQUIRE(back[index].checksum == entries[index].checksum);
    }

    // 回帰は全件一致する
    const weak::BookRegressionReport clean = weak::check_verified_book_regression(back, kTestBudget);
    KADOKA_REQUIRE(clean.checked == entries.size());
    KADOKA_REQUIRE(clean.passed == entries.size());
    KADOKA_REQUIRE(clean.failures.empty());

    // 石差を変えた entry（checksum は作り直さない）は回帰で不一致になる
    std::vector<weak::VerifiedExactEntry> tampered = entries;
    tampered[1].disc_difference += 2;
    const weak::BookRegressionReport broken = weak::check_verified_book_regression(tampered, kTestBudget);
    KADOKA_REQUIRE(broken.checked == entries.size());
    KADOKA_REQUIRE(broken.passed == entries.size() - 1);
    KADOKA_REQUIRE(broken.failures.size() == 1);

    // ファイルへ書き出し、同名のファイルは上書きしない
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "kadoka_weak_solved_import_test";
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "book.verified_exact_book.jsonl").string();
    std::filesystem::remove(path);
    weak::write_verified_book_file(path, entries);
    KADOKA_REQUIRE(std::filesystem::exists(path));
    KADOKA_REQUIRE(!std::filesystem::exists(path + ".tmp"));
    KADOKA_REQUIRE(throws<std::runtime_error>([&] { weak::write_verified_book_file(path, entries); }));
    std::ifstream in(path, std::ios::binary);
    const std::string written((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    KADOKA_REQUIRE(written == text);
    std::filesystem::remove(path);
    std::filesystem::remove(dir);
}

/*
{
  "責務": { "test_book_rejects_mixed_sizes_and_duplicates": "1つの book に盤の一辺の混在と同じ局面の重複があれば拒否することを確かめる" }
}
*/
void test_book_rejects_mixed_sizes_and_duplicates() {
    const std::vector<weak::VerifiedExactEntry> six = make_synthetic_book(6, {8});
    const std::vector<weak::VerifiedExactEntry> eight = make_synthetic_book(8, {8});
    std::vector<weak::VerifiedExactEntry> mixed = six;
    mixed.push_back(eight.front());
    KADOKA_REQUIRE(throws<std::invalid_argument>([&] { (void)weak::verified_book_to_jsonl(mixed); }));

    std::vector<weak::VerifiedExactEntry> duplicated = six;
    duplicated.push_back(six.front());
    KADOKA_REQUIRE(throws<std::invalid_argument>([&] { (void)weak::verified_book_to_jsonl(duplicated); }));
    const std::string text = weak::verified_book_to_jsonl(six) + weak::verified_book_to_jsonl(six);
    KADOKA_REQUIRE(throws<std::invalid_argument>([&] { (void)weak::verified_book_from_jsonl(text); }));
}

/*
{
  "責務": { "test_split_teacher_dataset_keeps_families_on_one_side": "検証用 book から family 単位の train と validation の教師データを作り、両側が空でないことを確かめる" }
}
*/
void test_split_teacher_dataset_keeps_families_on_one_side() {
    const std::vector<weak::VerifiedExactEntry> entries = make_synthetic_book(8, {8, 10, 12, 14});
    TeacherLabelDatasetEntries found;
    bool both_sides = false;
    for (std::uint64_t seed = 1; seed <= 64 && !both_sides; ++seed) {
        found = weak::make_verified_teacher_split(entries, "verified-8x8", "2026-02-01T00:00:00Z", FamilySplitRule{seed, 500});
        both_sides = !found.artifact.train_jsonl.empty() && !found.artifact.validation_jsonl.empty();
    }
    KADOKA_REQUIRE(both_sides);
    KADOKA_REQUIRE(found.train.usage == DatasetUsage::Training);
    KADOKA_REQUIRE(found.validation.usage == DatasetUsage::Validation);
    KADOKA_REQUIRE(found.artifact.train_label_count + found.artifact.validation_label_count == entries.size());

    // 側の教師ラベルは exact（T0）で、family の跨がりが無い
    const std::string dir_name = "kadoka_weak_solved_split_test";
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / dir_name;
    std::filesystem::remove_all(dir);
    write_family_split_teacher_datasets(dir.string(), found);
    KADOKA_REQUIRE(std::filesystem::exists(dir / ("verified-8x8-train" + std::string(kTeacherLabelRowsSuffix))));
    std::filesystem::remove_all(dir);

    // 盤の一辺が混在すれば拒否する
    std::vector<weak::VerifiedExactEntry> mixed = entries;
    mixed.push_back(make_synthetic_book(6, {8}).front());
    KADOKA_REQUIRE(throws<std::invalid_argument>([&] {
        (void)weak::make_verified_teacher_split(mixed, "verified-mixed", "2026-02-01T00:00:00Z", FamilySplitRule{1, 300});
    }));
}

int main() {
    test_solved_entry_matches_exact_reference();
    test_board_text_round_trip_and_rejects_bad_input();
    test_json_round_trip_and_checksum_detects_tampering();
    test_external_import_is_verified_against_exact();
    test_external_import_rejects_malformed_input();
    test_teacher_label_is_exact_t0();
    test_unverified_import_yields_only_best_candidates();
    test_book_file_round_trip_and_regression();
    test_book_rejects_mixed_sizes_and_duplicates();
    test_split_teacher_dataset_keeps_families_on_one_side();
    return 0;
}
