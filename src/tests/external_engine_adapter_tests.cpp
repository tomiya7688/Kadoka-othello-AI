#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/external_engine_adapter.hpp"
#include "kadoka_othello/rules.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// テスト用の作業フォルダ。リポジトリの外に作り、終わったら消す
std::filesystem::path make_work_dir(const std::string& name) {
    const auto dir = std::filesystem::temp_directory_path() / ("kadoka_ext_test_" + name);
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
}

// 外部 engine の代わりに動く sh スクリプトを書く（テスト専用。リポジトリには置かない）
std::string write_script(const std::filesystem::path& dir, const std::string& body) {
    const auto path = dir / "fake_engine.sh";
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << "#!/bin/sh\n" << body;
    out.close();
    return "sh \"" + path.string() + "\"";
}

ExternalEngineSpec make_spec(const std::filesystem::path& dir, const std::string& command) {
    ExternalEngineSpec spec;
    spec.id = "fake_external";
    spec.version = "0.0.1";
    spec.command = command;
    spec.license_spdx = "GPL-3.0-only";
    spec.license_confirmed = true;
    spec.work_dir = dir.string();
    return spec;
}

// 初期局面の黒の合法手の1つを返す
Position first_legal_black_move(const Board& board) {
    const auto legal = rules::legal_moves(board, Player::Black);
    KADOKA_REQUIRE(!legal.empty());
    return legal.front();
}

// ライセンスが確認できていない engine は、枠があっても実行しない（入力ファイルも作らない）（#204）
void test_unconfirmed_license_is_not_run() {
    const auto dir = make_work_dir("unconfirmed");
    const std::string command = write_script(dir, "echo \"0 0 1\"\n");
    ExternalEngineSpec spec = make_spec(dir, command);
    spec.license_confirmed = false;
    bool rejected = false;
    try {
        (void)run_external_engine_batch(spec, {ExternalEngineRequest{Board(8), Player::Black}});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
    KADOKA_REQUIRE(!std::filesystem::exists(dir / "kadoka_external_input.txt"));
    std::filesystem::remove_all(dir);
}

// 1 局面 1 行の入力は盤面と手番から決定的に作られる（#204）
void test_request_line_is_deterministic() {
    Board board(8);
    const std::string line = encode_external_engine_request_line(board, Player::Black);
    KADOKA_REQUIRE(line.size() == 8 * 8 + 2);
    KADOKA_REQUIRE(line.substr(line.size() - 2) == " X");
    std::size_t blacks = 0;
    std::size_t whites = 0;
    for (char c : line) {
        if (c == 'X') ++blacks;
        if (c == 'O') ++whites;
    }
    // 黒 X は手番の表示も含むので 2 + 1、白 O は 2
    KADOKA_REQUIRE(blacks == 3);
    KADOKA_REQUIRE(whites == 2);
    KADOKA_REQUIRE(encode_external_engine_request_line(board, Player::White).substr(line.size() - 2) == " O");
}

// 正常な出力は局面と同じ順の手として返る（#204）
void test_valid_output_is_returned_in_order() {
    const auto dir = make_work_dir("valid");
    const Board board(8);
    const Position move = first_legal_black_move(board);
    const std::string body = "while IFS= read -r line; do echo \"" + std::to_string(move.row) + " " +
                             std::to_string(move.col) + " 7\"; done < \"$1\"\n";
    const ExternalEngineSpec spec = make_spec(dir, write_script(dir, body));
    const auto results = run_external_engine_batch(
        spec, {ExternalEngineRequest{board, Player::Black}, ExternalEngineRequest{board, Player::Black}});
    KADOKA_REQUIRE(results.size() == 2);
    for (const auto& result : results) {
        KADOKA_REQUIRE(result.move.has_value());
        KADOKA_REQUIRE(*result.move == move);
        KADOKA_REQUIRE(result.score == 7);
    }
    std::filesystem::remove_all(dir);
}

// 出力の行数が入力と違えば拒否する（順序を合わせられないため）（#204）
void test_line_count_mismatch_is_rejected() {
    const auto dir = make_work_dir("count");
    const Board board(8);
    const Position move = first_legal_black_move(board);
    const std::string body = "echo \"" + std::to_string(move.row) + " " + std::to_string(move.col) + " 1\"\n";
    const ExternalEngineSpec spec = make_spec(dir, write_script(dir, body));
    bool rejected = false;
    try {
        (void)run_external_engine_batch(
            spec, {ExternalEngineRequest{board, Player::Black}, ExternalEngineRequest{board, Player::Black}});
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
    std::filesystem::remove_all(dir);
}

// 合法でない手と、合法手があるのにパスを返す出力は拒否する（#204）
void test_illegal_move_and_bad_pass_are_rejected() {
    const auto dir = make_work_dir("illegal");
    const Board board(8);
    // (0,0) は初期局面で黒の合法手ではない
    const ExternalEngineSpec illegal = make_spec(dir, write_script(dir, "echo \"0 0 1\"\n"));
    bool rejected = false;
    try {
        (void)run_external_engine_batch(illegal, {ExternalEngineRequest{board, Player::Black}});
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    const ExternalEngineSpec bad_pass = make_spec(dir, write_script(dir, "echo \"pass 0\"\n"));
    rejected = false;
    try {
        (void)run_external_engine_batch(bad_pass, {ExternalEngineRequest{board, Player::Black}});
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
    std::filesystem::remove_all(dir);
}

// 実行が失敗した（終了コードが 0 以外）時は拒否する（#204）
void test_failed_command_is_rejected() {
    const auto dir = make_work_dir("fail");
    const ExternalEngineSpec spec = make_spec(dir, write_script(dir, "exit 3\n"));
    bool rejected = false;
    try {
        (void)run_external_engine_batch(spec, {ExternalEngineRequest{Board(8), Player::Black}});
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
    std::filesystem::remove_all(dir);
}

}  // namespace

int main() {
    test_unconfirmed_license_is_not_run();
    test_request_line_is_deterministic();
    test_valid_output_is_returned_in_order();
    test_line_count_mismatch_is_rejected();
    test_illegal_move_and_bad_pass_are_rejected();
    test_failed_command_is_rejected();
    return 0;
}
