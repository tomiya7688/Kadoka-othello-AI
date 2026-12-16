#include <cstddef>
#include <exception>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/obake_maru.hpp"
#include "kadoka_othello/rules.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// inspect の診断から key の値を読む。無ければ空文字
std::string diagnostic_value(const AIInspection& inspection, const std::string& key) {
    for (const AIDiagnostic& diagnostic : inspection.diagnostics) {
        if (diagnostic.key == key) return diagnostic.value;
    }
    return {};
}

// 指定の package ファイルを文字列として読む。CMake が渡すソースの場所を使う
std::string read_package_file(const std::string& name) {
    const std::string path = std::string(KADOKA_SOURCE_DIR) + "/official/packages/obake_maru/" + name;
    std::ifstream input(path);
    KADOKA_REQUIRE(static_cast<bool>(input));
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

// 計測値は試行と棄却を正しく数え、多様性は異なるマス数を試行数で割った値になる（#298）
void test_telemetry_counts_attempts_and_rejects() {
    const Board board(8);
    ObakeMaruAI engine(31);
    KADOKA_REQUIRE(engine.telemetry().attempts == 0);

    // 同じ盤面を 2 回見れば、2 回目は reject と推定される
    (void)engine.think(AIInput{&board, Player::Black, {}});
    (void)engine.think(AIInput{&board, Player::Black, {}});
    ObakeMaruTelemetry telemetry = engine.telemetry();
    KADOKA_REQUIRE(telemetry.attempts == 2);
    KADOKA_REQUIRE(telemetry.rejected == 1);
    KADOKA_REQUIRE(telemetry.distinct_squares >= 1 && telemetry.distinct_squares <= 2);
    KADOKA_REQUIRE(telemetry.diversity > 0.0 && telemetry.diversity <= 1.0);
    KADOKA_REQUIRE(telemetry.diversity ==
        static_cast<double>(telemetry.distinct_squares) / static_cast<double>(telemetry.attempts));

    // 盤面が変われば reject は増えない
    Board next = board;
    next.set(Position{2, 3}, Cell::Black);
    (void)engine.think(AIInput{&next, Player::White, {}});
    telemetry = engine.telemetry();
    KADOKA_REQUIRE(telemetry.attempts == 3);
    KADOKA_REQUIRE(telemetry.rejected == 1);
}

// 診断は試行・棄却・多様性・役割を含み、合法手を使わないことを示す（#298）
void test_inspection_reports_telemetry_and_role() {
    const Board board(8);
    ObakeMaruAI engine(8);
    const AIInspection inspection = engine.inspect(AIInput{&board, Player::Black, {}});
    KADOKA_REQUIRE(diagnostic_value(inspection, "legal_moves_used") == "false");
    KADOKA_REQUIRE(diagnostic_value(inspection, "role") == "weak_character");
    KADOKA_REQUIRE(diagnostic_value(inspection, "attempt_count") == "1");
    KADOKA_REQUIRE(diagnostic_value(inspection, "rejected_count") == "0");
    KADOKA_REQUIRE(!diagnostic_value(inspection, "diversity").empty());
}

// 候補は合法性に関係なく全ての空きマスで、通常の Othello の知識に依存しない（#298）
void test_candidates_do_not_use_legal_moves() {
    const Board board(8);
    ObakeMaruAI engine(12);
    const AIInspection inspection = engine.inspect(AIInput{&board, Player::Black, {}});

    // 初期局面の空きマスは 60 で、候補もそれと同じ数になる
    KADOKA_REQUIRE(inspection.candidates.size() == 60);

    // 角は初期局面で黒の合法手ではないが、Maru は候補として見る
    bool corner_is_candidate = false;
    for (const AICandidate& candidate : inspection.candidates) {
        if (candidate.move == Position{0, 0}) corner_is_candidate = true;
    }
    KADOKA_REQUIRE(corner_is_candidate);
    KADOKA_REQUIRE(!rules::is_legal_move(board, Position{0, 0}, Player::Black));
}

// 弱い character の役割と、participant の同一性に使うファイルが metadata に揃っている（#298）
void test_weak_character_metadata_and_identity_inputs() {
    const std::string metadata = read_package_file("metadata.json");
    KADOKA_REQUIRE(metadata.find("\"role\": \"weak_character\"") != std::string::npos);
    KADOKA_REQUIRE(metadata.find("\"legal_moves_used\": false") != std::string::npos);
    KADOKA_REQUIRE(metadata.find("\"band_gate\": \"random_neighborhood_below_kadoka\"") != std::string::npos);

    // participant の fingerprint は内容から作る。ファイルごとに形式どおりの値になることを確かめる
    const std::string manifest_fingerprint =
        fingerprint_file(std::string(KADOKA_SOURCE_DIR) + "/official/packages/obake_maru/manifest.json");
    const std::string metadata_fingerprint =
        fingerprint_file(std::string(KADOKA_SOURCE_DIR) + "/official/packages/obake_maru/metadata.json");
    KADOKA_REQUIRE(is_valid_fingerprint(manifest_fingerprint));
    KADOKA_REQUIRE(is_valid_fingerprint(metadata_fingerprint));
}

}  // namespace

int main() {
    try {
        test_telemetry_counts_attempts_and_rejects();
        test_inspection_reports_telemetry_and_role();
        test_candidates_do_not_use_legal_moves();
        test_weak_character_metadata_and_identity_inputs();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "obake maru telemetry tests passed\n";
    return 0;
}
