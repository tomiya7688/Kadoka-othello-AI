#include <cstddef>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/obake_kadoka.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 盤面ごとに同じ局面へ呼ぶ回数。retry と inferred reject の流れを十分に見るため 12 回にする
constexpr std::size_t kCallsPerBoard = 12;

// 固定 seed。同じ seed なら trace が完全に一致する（fixed-seed replay）
constexpr std::uint64_t kTraceSeed = 4242;

// 適用対象の盤面サイズ（6・8・10）
const std::vector<std::size_t> kBoardSizes{6, 8, 10};

/*
{
  "責務": { "AttemptStep": "同じ局面へ 1 回呼んだ結果（選んだ手と、reject と推定された試行数）を保持する（#294）" },
  "フィールド": {
    "move": "選ばれた手",
    "inferred_rejected": "inspect の inferred_rejected_attempts の値",
    "empty": "選ばれた手のマスが空かどうか（非合法手でも空マスなら true）"
  },
  "副作用": "なし",
  "補足": ["illegal-attempt の意味論（同じ盤面が再び来た時だけ reject と推定する）を固定するために使う"]
}
*/
struct AttemptStep {
    Position move{};
    std::size_t inferred_rejected = 0;
    bool empty = false;
};

/*
{
  "責務": { "diagnostic_value": "inspect の診断から key の値を読む。無ければ空文字（#294）" },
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
  "責務": { "run_same_board": "同じ盤面へ inspect を繰り返し、各回の手と推定 reject 数を返す（#294）" },
  "処理": [
    "盤面と手番を固定して inspect を calls 回呼ぶ",
    "各回の選択手、空マス判定、inferred_rejected_attempts の値を記録する"
  ],
  "引数": {
    "engine": "呼ぶ ObakeKadokaAI",
    "board": "同じ盤面",
    "calls": "呼ぶ回数"
  },
  "戻り値": "各回の AttemptStep の列",
  "エラー": "選択手が無い時は test requirement の例外"
}
*/
std::vector<AttemptStep> run_same_board(ObakeKadokaAI& engine, const Board& board, std::size_t calls) {
    std::vector<AttemptStep> steps;
    for (std::size_t i = 0; i < calls; ++i) {
        const AIInspection inspection = engine.inspect(AIInput{&board, Player::Black, {}});
        const auto selected = ai_output_selected_move(inspection.output);
        KADOKA_REQUIRE(selected.has_value());

        AttemptStep step;
        step.move = *selected;
        step.empty = board.at(*selected) == Cell::Empty;
        step.inferred_rejected = static_cast<std::size_t>(
            std::stoul(diagnostic_value(inspection, "inferred_rejected_attempts")));
        steps.push_back(step);
    }
    return steps;
}

/*
{
  "責務": { "test_fixed_seed_trace_replays": "同じ seed の trace は完全に一致し、別の seed では一致しないことを確かめる（#294）" },
  "処理": [
    "6・8・10 の盤面ごとに、同じ seed の 2 つの engine で trace を取り比べる",
    "別の seed の trace とは、少なくとも 1 手で違うことを確かめる"
  ],
  "副作用": "engine の内部状態だけを進める",
  "エラー": "不一致は test requirement の例外"
}
*/
void test_fixed_seed_trace_replays() {
    for (const std::size_t size : kBoardSizes) {
        const Board board(size);
        ObakeKadokaAI first(kTraceSeed);
        ObakeKadokaAI second(kTraceSeed);
        ObakeKadokaAI other(kTraceSeed + 1);

        const std::vector<AttemptStep> a = run_same_board(first, board, kCallsPerBoard);
        const std::vector<AttemptStep> b = run_same_board(second, board, kCallsPerBoard);
        const std::vector<AttemptStep> c = run_same_board(other, board, kCallsPerBoard);

        KADOKA_REQUIRE(a.size() == b.size());
        bool differs = false;
        for (std::size_t i = 0; i < a.size(); ++i) {
            KADOKA_REQUIRE(a[i].move == b[i].move);
            KADOKA_REQUIRE(a[i].inferred_rejected == b[i].inferred_rejected);
            if (!(a[i].move == c[i].move)) differs = true;
        }
        KADOKA_REQUIRE(differs);
    }
}

/*
{
  "責務": { "test_attempts_are_empty_squares": "ObakeKadoka の試行は空マスだけを選ぶことを確かめる。合法性は見ない（legal_moves_used=false）（#294）" },
  "処理": [
    "6・8・10 の盤面で trace を取り、選んだマスがすべて空であることを確かめる",
    "legal_moves_used の診断が false であることを確かめる"
  ],
  "副作用": "engine の内部状態だけを進める",
  "エラー": "空でないマスを選んだ時、または診断が不一致の時は test requirement の例外"
}
*/
void test_attempts_are_empty_squares() {
    for (const std::size_t size : kBoardSizes) {
        const Board board(size);
        ObakeKadokaAI engine(kTraceSeed);
        const AIInspection inspection = engine.inspect(AIInput{&board, Player::Black, {}});
        KADOKA_REQUIRE(diagnostic_value(inspection, "legal_moves_used") == "false");

        for (const AttemptStep& step : run_same_board(engine, board, kCallsPerBoard)) {
            KADOKA_REQUIRE(step.empty);
        }
    }
}

/*
{
  "責務": { "test_retry_on_same_board_is_inferred_as_rejected": "同じ盤面が再び来たら直前の試行を reject と推定し、初回は推定しないことを確かめる（#294）" },
  "処理": [
    "盤面ごとに、最初の呼び出しの推定 reject 数が 0 であることを確かめる",
    "2 回目以降は、同じ盤面が続くので推定 reject 数が 1 以上になることを確かめる"
  ],
  "副作用": "engine の内部状態だけを進める",
  "エラー": "意味論が合わない時は test requirement の例外"
}
*/
void test_retry_on_same_board_is_inferred_as_rejected() {
    for (const std::size_t size : kBoardSizes) {
        const Board board(size);
        ObakeKadokaAI engine(kTraceSeed);
        const std::vector<AttemptStep> steps = run_same_board(engine, board, kCallsPerBoard);
        KADOKA_REQUIRE(steps.front().inferred_rejected == 0);
        for (std::size_t i = 1; i < steps.size(); ++i) {
            KADOKA_REQUIRE(steps[i].inferred_rejected >= 1);
        }
    }
}

/*
{
  "責務": { "behavior_artifact_json": "盤面ごとの trace と推定 reject 数を、固定書式の JSON 文字列にする（#294）" },
  "処理": [
    "盤面サイズごとに、kTraceSeed の engine で trace を取る",
    "手は行と列で書き、推定 reject 数は整数で書く",
    "キーの順と空白は固定する"
  ],
  "戻り値": "regression artifact の JSON 文字列（末尾に改行）"
}
*/
std::string behavior_artifact_json() {
    std::ostringstream out;
    out << "{\n  \"schema\": \"obake-kadoka-behavior-artifact-v1\",\n";
    out << "  \"seed\": " << kTraceSeed << ",\n";
    out << "  \"calls_per_board\": " << kCallsPerBoard << ",\n";
    out << "  \"boards\": [\n";
    for (std::size_t b = 0; b < kBoardSizes.size(); ++b) {
        const Board board(kBoardSizes[b]);
        ObakeKadokaAI engine(kTraceSeed);
        const std::vector<AttemptStep> steps = run_same_board(engine, board, kCallsPerBoard);
        out << "    {\n      \"size\": " << kBoardSizes[b] << ",\n      \"trace\": [";
        for (std::size_t i = 0; i < steps.size(); ++i) {
            out << (i == 0 ? "" : ", ") << "[" << steps[i].move.row << ", " << steps[i].move.col << "]";
        }
        out << "],\n      \"inferred_rejected\": [";
        for (std::size_t i = 0; i < steps.size(); ++i) {
            out << (i == 0 ? "" : ", ") << steps[i].inferred_rejected;
        }
        out << "]\n    }" << (b + 1 < kBoardSizes.size() ? "," : "") << "\n";
    }
    out << "  ]\n}\n";
    return out.str();
}

/*
{
  "責務": { "test_behavior_artifact_matches_fixture": "trace の要約が、リポジトリに置いた fixture と一致することを確かめる（#294）" },
  "処理": [
    "fixture を読み、生成した JSON と一字一句比べる",
    "差があれば生成結果を標準エラーに出してから失敗する"
  ],
  "エラー": "fixture が無い、または差がある時は test requirement の例外"
}
*/
void test_behavior_artifact_matches_fixture() {
    const std::string path = std::string(KADOKA_SOURCE_DIR) +
        "/official/tests/fixtures/obake_kadoka/behavior-artifact-001.json";
    std::ifstream input(path);
    KADOKA_REQUIRE(static_cast<bool>(input));
    std::ostringstream buffer;
    buffer << input.rdbuf();
    const std::string generated = behavior_artifact_json();
    if (generated != buffer.str()) {
        std::cerr << generated;
        KADOKA_REQUIRE(generated == buffer.str());
    }
}

}  // namespace

int main() {
    try {
        test_fixed_seed_trace_replays();
        test_attempts_are_empty_squares();
        test_retry_on_same_board_is_inferred_as_rejected();
        test_behavior_artifact_matches_fixture();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "obake kadoka behavior tests passed\n";
    return 0;
}
