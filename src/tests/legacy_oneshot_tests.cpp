#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/package.hpp"
#include "kadoka_othello/package_loader.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// テストが作った一時ディレクトリ（終了時にまとめて消す）
std::vector<std::filesystem::path> g_test_directories;

// 盤面の一覧と手番から、判断の入力を作る
AIInput make_input(const Game& game) {
    return AIInput{&game.board(), game.current_player(), {}};
}

// 応答の行を返す合成のスクリプトを作る（盤面は使わず、固定の応答だけを書く）
std::string write_response_script(const std::string& response_lines, const std::string& tag) {
    namespace fs = std::filesystem;
    const auto stamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
    const fs::path directory = kadoka::othello::test::temp_root() / ("kadoka_legacy_oneshot_test_" + tag + "_" + std::to_string(stamp));
    fs::create_directories(directory);
    g_test_directories.push_back(directory);

    // --kadoka-output の直後の引数へ、固定の応答を書く
    const fs::path script = directory / "fake_ai.sh";
    std::ofstream out(script);
    out << "#!/bin/sh\n"
        << "out=\"\"\n"
        << "while [ \"$#\" -gt 0 ]; do\n"
        << "  if [ \"$1\" = \"--kadoka-output\" ]; then out=\"$2\"; fi\n"
        << "  shift\n"
        << "done\n"
        << "cat > \"$out\" <<'KADOKA_RESPONSE_EOF'\n"
        << response_lines << "\n"
        << "KADOKA_RESPONSE_EOF\n";
    out.close();
    fs::permissions(script, fs::perms::owner_all | fs::perms::group_read | fs::perms::others_read);
    return script.string();
}

// legacy_oneshot の宣言から、外部プロセスの実体を作る
std::unique_ptr<IAIEngine> make_legacy_engine(const std::string& entry, const std::string& id) {
    const std::string json = R"({
        "id": ")" + id + R"(",
        "name": "Test Legacy",
        "version": "0.1.0",
        "protocol_version": 1,
        "board_sizes": [8],
        "interface": "external_process",
        "entry": ")" + entry + R"(",
        "transport": "legacy_oneshot"
    })";
    const LoadedAIPackage package = load_ai_package(parse_ai_manifest(json, "."));
    return package.create_match_instance(MatchAIContext{"legacy-match", "p", 1});
}

// 応答を与えて think を呼び、例外が出ることを確かめる
bool think_is_rejected(const std::string& response_lines, const std::string& tag) {
    const Game game(8);
    const AIInput input = make_input(game);
    const auto engine = make_legacy_engine(write_response_script(response_lines, tag), "kadoka.test_legacy_" + tag);
    try {
        static_cast<void>(engine->think(input));
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

// 正常な move は従来どおり指した手として返る
void test_valid_move_is_accepted() {
    const Game game(8);
    const AIInput input = make_input(game);
    const auto engine = make_legacy_engine(write_response_script("move 2 3", "valid_move"), "kadoka.test_legacy_valid_move");
    const AIOutput output = engine->think(input);
    const auto move = ai_output_selected_move(output);
    KADOKA_REQUIRE(move.has_value());
    KADOKA_REQUIRE(move->row == 2 && move->col == 3);
}

// 範囲の端（盤面の最後の行・列）は正常な座標として通る
void test_boundary_move_is_accepted() {
    const Game game(8);
    const AIInput input = make_input(game);
    const auto engine = make_legacy_engine(write_response_script("move 7 0", "boundary_move"), "kadoka.test_legacy_boundary_move");
    const auto move = ai_output_selected_move(engine->think(input));
    KADOKA_REQUIRE(move.has_value());
    KADOKA_REQUIRE(move->row == 7 && move->col == 0);
}

// 正常な candidate（q あり・なし）と move が並ぶ応答は、従来どおり手を返す
void test_valid_candidates_are_accepted() {
    const Game game(8);
    const AIInput input = make_input(game);
    const std::string response = "candidate 2 3 0.42 0.70 0.38\ncandidate 4 5 0.10 0.20\nmove 2 3";
    const auto engine = make_legacy_engine(write_response_script(response, "valid_candidates"), "kadoka.test_legacy_valid_candidates");
    const auto move = ai_output_selected_move(engine->think(input));
    KADOKA_REQUIRE(move.has_value());
    KADOKA_REQUIRE(move->row == 2 && move->col == 3);

    // inspect の判断は think と同じ手になる（候補は inspect だけが保持する）
    const auto inspect_engine = make_legacy_engine(write_response_script(response, "valid_candidates_inspect"), "kadoka.test_legacy_valid_candidates_inspect");
    const AIInspection inspection = inspect_engine->inspect(input);
    KADOKA_REQUIRE(ai_output_selected_move(inspection.output) == move);
    KADOKA_REQUIRE(inspection.candidates.size() == 2);
}

// 範囲外の座標（盤面の外の行・列）は拒否する
void test_out_of_range_coordinates_are_rejected() {
    KADOKA_REQUIRE(think_is_rejected("move 8 0", "oor_move_row"));
    KADOKA_REQUIRE(think_is_rejected("move 0 8", "oor_move_col"));
    KADOKA_REQUIRE(think_is_rejected("move 99 99", "oor_move_both"));
    KADOKA_REQUIRE(think_is_rejected("move 1234567890123 0", "oor_move_huge"));
    KADOKA_REQUIRE(think_is_rejected("candidate 8 0 0.1 0.5\nmove 2 3", "oor_candidate"));
}

// 非数値・符号付き・小数の座標は拒否する
void test_non_numeric_coordinates_are_rejected() {
    KADOKA_REQUIRE(think_is_rejected("move a 1", "nan_move_row"));
    KADOKA_REQUIRE(think_is_rejected("move 1 b", "nan_move_col"));
    KADOKA_REQUIRE(think_is_rejected("move -1 2", "neg_move"));
    KADOKA_REQUIRE(think_is_rejected("move +1 2", "plus_move"));
    KADOKA_REQUIRE(think_is_rejected("move 1.5 2", "frac_move"));
    KADOKA_REQUIRE(think_is_rejected("candidate x 1 0.1 0.5\nmove 2 3", "nan_candidate"));
    KADOKA_REQUIRE(think_is_rejected("candidate 1 2 nope 0.5\nmove 2 3", "nan_candidate_value"));
    KADOKA_REQUIRE(think_is_rejected("candidate 1 2 0.1 nope\nmove 2 3", "nan_candidate_policy"));
}

// 欠落した座標や、手の行が無い応答は拒否する（0 を既定の座標として使わない）
void test_missing_coordinates_are_rejected() {
    KADOKA_REQUIRE(think_is_rejected("move", "missing_move"));
    KADOKA_REQUIRE(think_is_rejected("move 3", "missing_move_col"));
    KADOKA_REQUIRE(think_is_rejected("candidate 1 2 0.1 0.5\ncandidate 3", "missing_candidate"));
    KADOKA_REQUIRE(think_is_rejected("candidate 1 2", "missing_candidate_values"));
    KADOKA_REQUIRE(think_is_rejected("diag nodes=1", "no_move_record"));
}

/*
{
  "責務": { "test_invalid_standard_metrics_are_rejected": "標準AI metricの不正値（負の unsigned・overflow・nan/inf・負の search_effort）を含む legacy 応答を、Headless・League が使う think と inspect の両方で拒否することを確認する（#54）" },
  "処理": [
    "不正な標準 metric を1つずつ含む応答で think を呼び、runtime_error で拒否されることを確認する",
    "正しい標準 metric を含む応答は受理し、inspect で計測値が反映されることを確認する"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": { "一時ディレクトリ": "合成スクリプトを作り、main の終了時に消す" },
  "エラー": {},
  "補足": [
    "値の検査は apply_standard_ai_metric に集約されており、この経路（package_loader）は同じ規則で拒否する"
  ]
}
*/
// 不正な標準 metric を含む応答は、think では通さないことを確認し、正しい metric は inspect に反映することを確認する（#54）
void test_invalid_standard_metrics_are_rejected() {
    const char* bad_metrics[] = {
        "diag nodes=-1",
        "diag simulations=-1",
        "diag depth=-1",
        "diag nodes=18446744073709551616",
        "diag nodes=+1",
        "diag search_effort=nan",
        "diag search_effort=inf",
        "diag search_effort=-inf",
        "diag search_effort=-1",
    };
    int index = 0;
    for (const char* metric : bad_metrics) {
        const std::string response = std::string("move 2 3\n") + metric;
        KADOKA_REQUIRE(think_is_rejected(response, "bad_metric_" + std::to_string(index)));
        ++index;
    }

    // 正しい標準 metric は受理し、inspect の計測値に反映する（既存の応答との互換）
    const Game game(8);
    const AIInput input = make_input(game);
    const std::string valid = "move 2 3\ndiag nodes=5\ndiag search_effort=1.5";
    const auto engine = make_legacy_engine(write_response_script(valid, "valid_metrics"), "kadoka.test_legacy_valid_metrics");
    const AIInspection inspection = engine->inspect(input);
    KADOKA_REQUIRE(inspection.output.metrics.nodes == std::optional<std::uint64_t>(5));
    KADOKA_REQUIRE(inspection.output.metrics.search_effort.has_value());
}

}  // namespace

int main() {
    try {
        test_valid_move_is_accepted();
        test_boundary_move_is_accepted();
        test_valid_candidates_are_accepted();
        test_out_of_range_coordinates_are_rejected();
        test_non_numeric_coordinates_are_rejected();
        test_missing_coordinates_are_rejected();
        test_invalid_standard_metrics_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        for (const auto& directory : g_test_directories) std::filesystem::remove_all(directory);
        return 1;
    }
    for (const auto& directory : g_test_directories) std::filesystem::remove_all(directory);
    std::cout << "legacy oneshot tests: OK\n";
    return 0;
}
