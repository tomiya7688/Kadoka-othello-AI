#include <cstddef>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/obake_kadoka.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 固定 seed。同じ seed なら計測と trace が一致することを確かめる（#295）
constexpr std::uint64_t kSeed = 4242;

// 盤面サイズは Obake Kadoka の対応範囲（6・8・10）
const std::vector<std::size_t> kBoardSizes{6, 8, 10};

/*
{
  "責務": { "diagnostic_value": "inspect の診断から key の値を読む。無ければ空文字（#295）" },
  "引数": {
    "inspection": "診断を読む AIInspection",
    "key": "読む診断の key"
  },
  "戻り値": "key の値。無ければ空文字"
}
*/
std::string diagnostic_value(const AIInspection& inspection, const std::string& key) {
    for (const AIDiagnostic& diagnostic : inspection.diagnostics) {
        if (diagnostic.key == key) return diagnostic.value;
    }
    return {};
}

/*
{
  "責務": { "think_trace": "同じ盤面へ think を回数分呼び、選んだ手の列を返す（#295）" },
  "引数": {
    "engine": "呼ぶ ObakeKadokaAI",
    "board": "同じ盤面",
    "calls": "呼ぶ回数"
  },
  "戻り値": "選んだ手の列",
  "副作用": "engine の内部状態を進める"
}
*/
std::vector<Position> think_trace(ObakeKadokaAI& engine, const Board& board, std::size_t calls) {
    std::vector<Position> moves;
    for (std::size_t i = 0; i < calls; ++i) {
        const AIOutput output = engine.think(AIInput{&board, Player::Black, {}});
        const auto selected = ai_output_selected_move(output);
        KADOKA_REQUIRE(selected.has_value());
        moves.push_back(*selected);
    }
    return moves;
}

/*
{
  "責務": { "test_invalid_attempts_are_counted": "同じ盤面が続いた時の推定 reject が、固定 seed のもとで理由別に数えられることを確かめる（#295）" },
  "処理": [
    "同じ盤面へ think を 3 回呼び、2 回目と 3 回目を reject と推定されることを確かめる",
    "盤面が変わった時は reject が増えないことを確かめる",
    "reject 推定の後に同じマスを選び直した回数は、reject の数を超えないことを確かめる"
  ],
  "副作用": "engine の内部状態を進める",
  "エラー": "数えが一致しない時は test requirement の例外"
}
*/
void test_invalid_attempts_are_counted() {
    const Board board(8);
    ObakeKadokaAI engine(kSeed);
    for (std::size_t i = 0; i < 3; ++i) (void)engine.think(AIInput{&board, Player::Black, {}});

    ObakeKadokaTelemetry telemetry = engine.telemetry();
    KADOKA_REQUIRE(telemetry.attempts == 3);
    KADOKA_REQUIRE(telemetry.invalid_attempts == 2);
    KADOKA_REQUIRE(telemetry.invalid_by_reason[static_cast<std::size_t>(ObakeKadokaInvalidReason::SameBoardRepeat)] == 2);
    KADOKA_REQUIRE(telemetry.rejected_square_retries <= telemetry.invalid_attempts);

    // 盤面が変われば、直前の試行は reject と推定されない
    Board next = board;
    next.set(Position{2, 3}, Cell::Black);
    (void)engine.think(AIInput{&next, Player::White, {}});
    telemetry = engine.telemetry();
    KADOKA_REQUIRE(telemetry.attempts == 4);
    KADOKA_REQUIRE(telemetry.invalid_attempts == 2);
}

/*
{
  "責務": { "test_diversity_is_deterministic": "同じ seed の計測は盤面サイズごとに完全に一致し、多様性は異なるマス数を試行数で割った値になることを確かめる（#295）" },
  "処理": [
    "6・8・10 の盤面ごとに、同じ seed の 2 つの engine で 12 回呼び、計測値を比べる",
    "diversity が distinct_squares / attempts と等しく、0 より大きく 1 以下であることを確かめる"
  ],
  "副作用": "engine の内部状態を進める",
  "エラー": "不一致は test requirement の例外"
}
*/
void test_diversity_is_deterministic() {
    for (const std::size_t size : kBoardSizes) {
        const Board board(size);
        ObakeKadokaAI first(kSeed);
        ObakeKadokaAI second(kSeed);
        (void)think_trace(first, board, 12);
        (void)think_trace(second, board, 12);

        const ObakeKadokaTelemetry a = first.telemetry();
        const ObakeKadokaTelemetry b = second.telemetry();
        KADOKA_REQUIRE(a.attempts == 12);
        KADOKA_REQUIRE(a.attempts == b.attempts);
        KADOKA_REQUIRE(a.distinct_squares == b.distinct_squares);
        KADOKA_REQUIRE(a.invalid_attempts == b.invalid_attempts);
        KADOKA_REQUIRE(a.diversity == b.diversity);
        KADOKA_REQUIRE(a.distinct_squares >= 1 && a.distinct_squares <= a.attempts);
        KADOKA_REQUIRE(a.diversity == static_cast<double>(a.distinct_squares) / static_cast<double>(a.attempts));
        KADOKA_REQUIRE(a.diversity > 0.0 && a.diversity <= 1.0);
    }
}

/*
{
  "責務": { "test_think_result_is_independent_of_telemetry": "計測を読んでも、inspect の診断を使っても、think が選ぶ手は変わらないことを確かめる（#295）" },
  "処理": [
    "同じ seed の 3 つの engine を用意する",
    "A は think だけを呼ぶ、B は think の後に毎回 telemetry を読む、C は inspect の出力の手を使う",
    "3 つの手の列が一致することを確かめる"
  ],
  "副作用": "engine の内部状態を進める",
  "エラー": "手の列が一致しない時は test requirement の例外"
}
*/
void test_think_result_is_independent_of_telemetry() {
    for (const std::size_t size : kBoardSizes) {
        const Board board(size);
        ObakeKadokaAI plain(kSeed);
        ObakeKadokaAI observed(kSeed);
        ObakeKadokaAI inspected(kSeed);

        const std::vector<Position> expected = think_trace(plain, board, 12);

        std::vector<Position> with_reads;
        for (std::size_t i = 0; i < 12; ++i) {
            const AIOutput output = observed.think(AIInput{&board, Player::Black, {}});
            const auto selected = ai_output_selected_move(output);
            KADOKA_REQUIRE(selected.has_value());
            with_reads.push_back(*selected);
            (void)observed.telemetry();
        }

        std::vector<Position> via_inspect;
        for (std::size_t i = 0; i < 12; ++i) {
            const AIInspection inspection = inspected.inspect(AIInput{&board, Player::Black, {}});
            const auto selected = ai_output_selected_move(inspection.output);
            KADOKA_REQUIRE(selected.has_value());
            via_inspect.push_back(*selected);
        }

        KADOKA_REQUIRE(expected.size() == with_reads.size());
        KADOKA_REQUIRE(expected.size() == via_inspect.size());
        for (std::size_t i = 0; i < expected.size(); ++i) {
            KADOKA_REQUIRE(expected[i] == with_reads[i]);
            KADOKA_REQUIRE(expected[i] == via_inspect[i]);
        }
    }
}

/*
{
  "責務": { "test_profile_and_telemetry_are_in_diagnostics": "診断に profile（id・版・役割）と計測値が出て、版が manifest と揃っていることを確かめる（#295）" },
  "処理": [
    "inspect の診断から profile.id・profile.version・profile.role を読み、obake_kadoka_profile() の値と一致することを確かめる",
    "1 回目の inspect の attempt_count が 1、invalid_attempt_count が 0 であることを確かめる",
    "manifest.json の version が profile の版と一致することを確かめる"
  ],
  "副作用": "engine の内部状態を進める",
  "エラー": "診断が無い・一致しない時は test requirement の例外"
}
*/
void test_profile_and_telemetry_are_in_diagnostics() {
    const Board board(6);
    ObakeKadokaAI engine(kSeed);
    const AIInspection inspection = engine.inspect(AIInput{&board, Player::Black, {}});

    const ObakeKadokaProfile profile = obake_kadoka_profile();
    KADOKA_REQUIRE(diagnostic_value(inspection, "profile.id") == profile.id);
    KADOKA_REQUIRE(diagnostic_value(inspection, "profile.version") == profile.version);
    KADOKA_REQUIRE(diagnostic_value(inspection, "profile.role") == "weak_character");
    KADOKA_REQUIRE(diagnostic_value(inspection, "attempt_count") == "1");
    KADOKA_REQUIRE(diagnostic_value(inspection, "invalid_attempt_count") == "0");
    KADOKA_REQUIRE(!diagnostic_value(inspection, "diversity").empty());

    const std::string path = std::string(KADOKA_SOURCE_DIR) + "/official/packages/obake_kadoka/manifest.json";
    std::ifstream input(path);
    KADOKA_REQUIRE(static_cast<bool>(input));
    std::ostringstream buffer;
    buffer << input.rdbuf();
    KADOKA_REQUIRE(buffer.str().find("\"version\": \"" + profile.version + "\"") != std::string::npos);
}

}  // namespace

int main() {
    try {
        test_invalid_attempts_are_counted();
        test_diversity_is_deterministic();
        test_think_result_is_independent_of_telemetry();
        test_profile_and_telemetry_are_in_diagnostics();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "obake kadoka telemetry tests passed\n";
    return 0;
}
