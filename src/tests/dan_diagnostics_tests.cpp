#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/dan_diagnostics.hpp"
#include "kadoka_othello/dan_fixture.hpp"
#include "kadoka_othello/rules.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::dan;

namespace {

// fixture を置くディレクトリ。CMake が絶対パスを渡す
#ifndef KADOKA_DAN_FIXTURE_DIR
#define KADOKA_DAN_FIXTURE_DIR "src/tests/fixtures/dan"
#endif

/*
{
  "責務": { "board_from_rows": "8 行の文字列（. 空き・B 黒・W 白）から盤面を作る" },
  "引数": { "rows": "行の文字列 8 件" },
  "戻り値": { "Board": "盤面" }
}
*/
Board board_from_rows(const std::array<std::string, 8>& rows) {
    Board board(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            Cell cell = Cell::Empty;
            if (rows[row][col] == 'B') {
                cell = Cell::Black;
            } else if (rows[row][col] == 'W') {
                cell = Cell::White;
            }
            board.set(Position{row, col}, cell);
        }
    }
    return board;
}

/*
{
  "責務": { "transform_board": "盤面を写像で作り直す。色反転と転置の対称性の検査に使う" },
  "引数": {
    "board": "元の盤面",
    "map_position": "元の位置から新しい位置を返す関数",
    "map_cell": "元の石の色から新しい石の色を返す関数"
  },
  "戻り値": { "Board": "変換後の盤面" },
  "副作用": "なし"
}
*/
Board transform_board(const Board& board,
                      const std::function<Position(Position)>& map_position,
                      const std::function<Cell(Cell)>& map_cell) {
    Board result(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            const Position from{row, col};
            result.set(map_position(from), map_cell(board.at(from)));
        }
    }
    return result;
}

/*
{
  "責務": { "same_board": "2 つの盤面の全マスが同じかを比べる" },
  "引数": { "lhs": "左の盤面", "rhs": "右の盤面" },
  "戻り値": { "bool": "全マスが同じなら true" }
}
*/
bool same_board(const Board& lhs, const Board& rhs) {
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            if (lhs.at(Position{row, col}) != rhs.at(Position{row, col})) {
                return false;
            }
        }
    }
    return true;
}

/*
{
  "責務": { "run_fixture_checked": "fixture を実行し、全 assertion が成立することを確認する" },
  "処理": ["run_dan_fixture で trace を作り、check_dan_fixture の全件が成立することを確かめる", "不成立の件は理由と一緒に例外にする"],
  "引数": { "fixture": "実行する fixture" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "不成立の assertion がある時" }
}
*/
void run_fixture_checked(const DanFixture& fixture) {
    const DanTrace trace = run_dan_fixture(fixture);
    std::ostringstream failures;
    for (const DanAssertionOutcome& outcome : check_dan_fixture(fixture, trace)) {
        if (!outcome.passed) {
            failures << " [" << outcome.type << ": " << outcome.detail << "]";
        }
    }
    if (!failures.str().empty()) {
        throw std::runtime_error("fixture " + fixture.id + " failed:" + failures.str());
    }
}

/*
{
  "責務": { "load_fixture_dir": "fixture ディレクトリの JSON を名前順に読み、tier の条件に合うものを返す" },
  "処理": [
    "ディレクトリ内の .json を名前順に読む",
    "extended の時は全件、fast の時は tier が fast の件だけを返す"
  ],
  "引数": { "dir": "fixture のディレクトリ", "extended": "拡張 CI かどうか" },
  "戻り値": { "vector<DanFixture>": "実行対象の fixture" },
  "エラー": { "std::runtime_error": "ディレクトリが無い時" }
}
*/
std::vector<DanFixture> load_fixture_dir(const std::filesystem::path& dir, bool extended) {
    if (!std::filesystem::is_directory(dir)) {
        throw std::runtime_error("fixture directory is missing: " + dir.string());
    }
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.path().extension() == ".json") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());

    std::vector<DanFixture> fixtures;
    for (const auto& file : files) {
        std::ifstream in(file);
        std::stringstream buffer;
        buffer << in.rdbuf();
        DanFixture fixture = load_dan_fixture(buffer.str());
        if (extended || fixture.tier == "fast") {
            fixtures.push_back(std::move(fixture));
        }
    }
    return fixtures;
}

// ---- 単体の検査 ----

/*
{
  "責務": { "test_move_notation_round_trip": "手の記号の往復変換と、範囲外・形式不正の拒否を確かめる" },
  "副作用": "なし（fixture と盤面は読むだけ）"
}
*/
void test_move_notation_round_trip() {
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            const Position p{row, col};
            const Position back = parse_move_notation(move_notation(p));
            KADOKA_REQUIRE(back.row == row && back.col == col);
        }
    }
    KADOKA_REQUIRE(move_notation(Position{0, 0}) == "a1");
    KADOKA_REQUIRE(move_notation(Position{7, 7}) == "h8");
    bool rejected = false;
    try {
        parse_move_notation("i9");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 合法手が無い局面では候補が空で、選択も無い
/*
{
  "責務": { "test_no_legal_move_gives_empty_trace": "合法手が無い局面で、候補が空で選択も無いことを確かめる" },
  "副作用": "なし（fixture と盤面は読むだけ）"
}
*/
void test_no_legal_move_gives_empty_trace() {
    const Board full = board_from_rows({"BBBBBBBB", "BBBBBBBB", "BBBBBBBB", "BBBBBBBB",
                                        "BBBBBBBB", "BBBBBBBB", "BBBBBBBB", "BBBBBBBB"});
    const phase::PhaseInput input = phase::phase_input_from_board(full, false, false, false);
    const phase::PhaseDecision decision =
        phase::detect_phase(input, *phase::find_builtin_phase_profile("dan_like_standard"));
    const DanTrace trace = inspect_dan(full, Player::White, decision, DanTraceConfig{}, std::nullopt);
    KADOKA_REQUIRE(trace.candidates.empty());
    KADOKA_REQUIRE(!trace.selected.has_value());
}

/*
{
  "責務": { "load_fixture_by_id": "fixture ディレクトリから id が一致する fixture を 1 件読む（診断の検査に使う）" },
  "引数": { "id": "fixture の識別子" },
  "戻り値": { "DanFixture": "読んだ fixture" },
  "エラー": { "std::runtime_error": "見つからない時" }
}
*/
DanFixture load_fixture_by_id(const std::string& id) {
    for (const DanFixture& fixture : load_fixture_dir(KADOKA_DAN_FIXTURE_DIR, true)) {
        if (fixture.id == id) {
            return fixture;
        }
    }
    throw std::runtime_error("fixture is missing: " + id);
}

/*
{
  "責務": { "has_key_prefix": "診断の中に、指定の接頭辞で始まる key があるかを調べる" },
  "引数": { "diagnostics": "診断の一覧", "prefix": "接頭辞" },
  "戻り値": { "bool": "1 件でもあれば true" }
}
*/
bool has_key_prefix(const std::vector<AIDiagnostic>& diagnostics, const std::string& prefix) {
    for (const AIDiagnostic& diagnostic : diagnostics) {
        if (diagnostic.key.compare(0, prefix.size(), prefix) == 0) {
            return true;
        }
    }
    return false;
}

// 診断の section 版と候補単位の key が出ること。偶数理論は parity 重みが有効な局面だけ、終盤は late 重みが有効な局面だけ出ること
/*
{
  "責務": { "test_diagnostics_sections_and_component_gating": "診断の section 版と、評価器の成分が重みに応じて出ることを確かめる" },
  "副作用": "なし（fixture と盤面は読むだけ）"
}
*/
void test_diagnostics_sections_and_component_gating() {
    const std::vector<AIDiagnostic> parity_diag =
        dan_trace_diagnostics(run_dan_fixture(load_fixture_by_id("phase-parity-001")));
    KADOKA_REQUIRE(has_key_prefix(parity_diag, "dan.section.parity"));
    KADOKA_REQUIRE(has_key_prefix(parity_diag, "dan.candidate."));
    bool parity_component = false;
    bool late_component = false;
    for (const AIDiagnostic& diagnostic : parity_diag) {
        if (diagnostic.key.find(".parity.") != std::string::npos) {
            parity_component = true;
        }
        if (diagnostic.key.find(".late.") != std::string::npos) {
            late_component = true;
        }
    }
    KADOKA_REQUIRE(parity_component);
    KADOKA_REQUIRE(!late_component);

    const std::vector<AIDiagnostic> late_diag =
        dan_trace_diagnostics(run_dan_fixture(load_fixture_by_id("phase-late-001")));
    KADOKA_REQUIRE(has_key_prefix(late_diag, "dan.section.late"));
    bool late_seen = false;
    for (const AIDiagnostic& diagnostic : late_diag) {
        if (diagnostic.key.find(".late.") != std::string::npos) {
            late_seen = true;
        }
    }
    KADOKA_REQUIRE(late_seen);
}

// fixture の書式の検査。未実装の assertion 種類と不正な tier は拒否する
/*
{
  "責務": { "test_fixture_loader_rejects_bad_input": "fixture の読み込みが未実装の assertion と不正な tier を拒否することを確かめる" },
  "副作用": "なし（fixture と盤面は読むだけ）"
}
*/
void test_fixture_loader_rejects_bad_input() {
    const std::string base_head =
        R"({"id":"x-001","tier":"fast","fixture_version":1,"provenance":{"source_kind":"artificial",)"
        R"("created_by":"test","expected_theory":"t"},"phase_profile":"dan_like_standard",)"
        R"("selection_profile":"deterministic","seed":1,"side":"B","board":)"
        R"(["........","........","........","...WB...","...BW...","........","........","........"],)";

    const std::string unsupported = base_head + R"("assertions":[{"type":"book_hit"}]})";
    bool rejected = false;
    try {
        (void)load_dan_fixture(unsupported);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    const std::string bad_tier = base_head + R"("assertions":[{"type":"phase_is","value":"MIDGAME"}]})";
    const std::string bad_tier_text = bad_tier.substr(0, bad_tier.find(R"("tier":"fast")")) + R"("tier":"nightly")" +
                                      bad_tier.substr(bad_tier.find(R"("tier":"fast")") + 13);
    rejected = false;
    try {
        (void)load_dan_fixture(bad_tier_text);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    const DanFixture ok = load_dan_fixture(bad_tier);
    KADOKA_REQUIRE(ok.id == "x-001");
    KADOKA_REQUIRE(ok.assertions.size() == 1);
}

// ---- 性質の検査（golden の手ではなく、全候補に当てはまる性質）----

// 候補は合法手と一致し、全ての score が有限であること。盤面は変えないこと
/*
{
  "責務": { "check_legal_and_finite_and_pure": "候補が合法手と一致し、score が有限で、盤面を変えないことを確かめる" },
  "副作用": "なし（fixture と盤面は読むだけ）"
}
*/
void check_legal_and_finite_and_pure(const DanFixture& fixture) {
    const Board before = fixture.board;
    const DanTrace trace = run_dan_fixture(fixture);
    KADOKA_REQUIRE(same_board(before, fixture.board));

    const std::vector<Position> legal = rules::legal_moves(fixture.board, fixture.side);
    std::set<std::string> expected;
    for (const Position& move : legal) {
        expected.insert(move_notation(move));
    }
    std::set<std::string> actual;
    for (const DanCandidateTrace& candidate : trace.candidates) {
        actual.insert(move_notation(candidate.move));
        KADOKA_REQUIRE(std::isfinite(candidate.total_score));
        KADOKA_REQUIRE(candidate.probability >= 0.0 && candidate.probability <= 1.0);
    }
    KADOKA_REQUIRE(actual == expected);
}

// 同じ入力からは同じ trace になること（inspect は決定的）
/*
{
  "責務": { "check_deterministic": "同じ入力から同じ trace と診断になることを確かめる" },
  "副作用": "なし（fixture と盤面は読むだけ）"
}
*/
void check_deterministic(const DanFixture& fixture) {
    const DanTrace first = run_dan_fixture(fixture);
    const DanTrace second = run_dan_fixture(fixture);
    KADOKA_REQUIRE(first.selected.has_value() == second.selected.has_value());
    if (first.selected) {
        KADOKA_REQUIRE(first.selected->row == second.selected->row && first.selected->col == second.selected->col);
    }
    const std::vector<AIDiagnostic> a = dan_trace_diagnostics(first);
    const std::vector<AIDiagnostic> b = dan_trace_diagnostics(second);
    KADOKA_REQUIRE(a.size() == b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        KADOKA_REQUIRE(a[i].key == b[i].key && a[i].value == b[i].value);
    }
}

// 色反転（黒白を入れ替え、手番も入れ替える）で、候補の合成 score が変わらないこと
/*
{
  "責務": { "check_color_inversion": "黒白と手番を入れ替えても、候補の合成 score が変わらないことを確かめる" },
  "副作用": "なし（fixture と盤面は読むだけ）"
}
*/
void check_color_inversion(const DanFixture& fixture) {
    const DanTrace original = run_dan_fixture(fixture);

    DanFixture flipped = fixture;
    flipped.board = transform_board(
        fixture.board, [](Position p) { return p; }, [](Cell c) {
            if (c == Cell::Black) {
                return Cell::White;
            }
            if (c == Cell::White) {
                return Cell::Black;
            }
            return c;
        });
    flipped.side = fixture.side == Player::Black ? Player::White : Player::Black;
    const DanTrace mirrored = run_dan_fixture(flipped);

    KADOKA_REQUIRE(original.candidates.size() == mirrored.candidates.size());
    for (std::size_t i = 0; i < original.candidates.size(); ++i) {
        const DanCandidateTrace& a = original.candidates[i];
        const DanCandidateTrace& b = mirrored.candidates[i];
        KADOKA_REQUIRE(a.move.row == b.move.row && a.move.col == b.move.col);
        if (std::fabs(a.total_score - b.total_score) > 1e-9) {
            throw std::runtime_error("color inversion changed the score of " + fixture.id + " at " +
                                     move_notation(a.move));
        }
    }
}

// 転置（行と列を入れ替える）で、候補の合成 score が手の位置だけ入れ替わること（拡張 CI）
/*
{
  "責務": { "check_transpose_symmetry": "転置した局面で、候補の合成 score が手の位置だけ入れ替わることを確かめる（拡張 CI）" },
  "副作用": "なし（fixture と盤面は読むだけ）"
}
*/
void check_transpose_symmetry(const DanFixture& fixture) {
    const DanTrace original = run_dan_fixture(fixture);

    DanFixture transposed = fixture;
    transposed.board = transform_board(
        fixture.board, [](Position p) { return Position{p.col, p.row}; }, [](Cell c) { return c; });
    const DanTrace mirrored = run_dan_fixture(transposed);

    KADOKA_REQUIRE(original.candidates.size() == mirrored.candidates.size());
    for (const DanCandidateTrace& a : original.candidates) {
        const Position moved{a.move.col, a.move.row};
        const DanCandidateTrace* found = nullptr;
        for (const DanCandidateTrace& b : mirrored.candidates) {
            if (b.move.row == moved.row && b.move.col == moved.col) {
                found = &b;
            }
        }
        KADOKA_REQUIRE(found != nullptr);
        if (std::fabs(a.total_score - found->total_score) > 1e-9) {
            throw std::runtime_error("transpose changed the score of " + fixture.id + " at " + move_notation(a.move));
        }
    }
}

// 拡張 CI: 同じ局面を seed を変えて繰り返し、softmax 系の選択が 1 手に固定されないこと（多様性）
/*
{
  "責務": { "check_seed_diversity": "seed を変えた時に、候補が複数あるのに 1 手へ固定されないことを確かめる（拡張 CI）" },
  "副作用": "なし（fixture と盤面は読むだけ）"
}
*/
void check_seed_diversity(const DanFixture& fixture) {
    DanFixture repeated = fixture;
    repeated.selection_profile = "dan_like_standard";
    std::set<std::string> chosen;
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
        repeated.seed = seed;
        const DanTrace trace = run_dan_fixture(repeated);
        if (trace.selected) {
            chosen.insert(move_notation(*trace.selected));
        }
    }
    const DanTrace probe = run_dan_fixture(repeated);
    std::size_t eligible = 0;
    for (const DanCandidateTrace& candidate : probe.candidates) {
        if (candidate.eligible) {
            ++eligible;
        }
    }
    if (eligible >= 2 && chosen.size() < 2) {
        throw std::runtime_error("seed diversity: " + fixture.id + " always selected one move");
    }
}

// ---- 実行 ----

/*
{
  "責務": { "run_all": "単体・fixture・性質の検査を順に実行し、失敗の件数を返す" },
  "副作用": "なし（fixture と盤面は読むだけ）"
}
*/
int run_all(bool extended) {
    const std::vector<std::pair<std::string, std::function<void()>>> unit{
        {"move_notation_round_trip", test_move_notation_round_trip},
        {"no_legal_move_gives_empty_trace", test_no_legal_move_gives_empty_trace},
        {"fixture_loader_rejects_bad_input", test_fixture_loader_rejects_bad_input},
        {"diagnostics_sections_and_component_gating", test_diagnostics_sections_and_component_gating},
    };

    int failures = 0;
    auto report = [&failures](const std::string& name, const std::function<void()>& body) {
        try {
            body();
            std::cout << "PASS " << name << "\n";
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "FAIL " << name << ": " << error.what() << "\n";
        }
    };

    for (const auto& [name, body] : unit) {
        report(name, body);
    }

    const std::vector<DanFixture> fixtures = load_fixture_dir(KADOKA_DAN_FIXTURE_DIR, extended);
    for (const DanFixture& fixture : fixtures) {
        report("fixture " + fixture.id, [&fixture] { run_fixture_checked(fixture); });
        report("legal_and_finite_and_pure " + fixture.id, [&fixture] { check_legal_and_finite_and_pure(fixture); });
        report("deterministic " + fixture.id, [&fixture] { check_deterministic(fixture); });
        report("color_inversion " + fixture.id, [&fixture] { check_color_inversion(fixture); });
        if (extended) {
            report("transpose_symmetry " + fixture.id, [&fixture] { check_transpose_symmetry(fixture); });
            report("seed_diversity " + fixture.id, [&fixture] { check_seed_diversity(fixture); });
        }
    }

    std::cout << (extended ? "extended" : "fast") << ": " << fixtures.size() << " fixtures, " << failures
              << " failures\n";
    return failures == 0 ? 0 : 1;
}

}  // namespace

/*
{
  "責務": { "main": "引数で tier（fast か extended）を選び、検査を実行する" },
  "副作用": "なし（fixture と盤面は読むだけ）"
}
*/
int main(int argc, char** argv) {
    const std::string mode = argc >= 2 ? argv[1] : "fast";
    if (mode != "fast" && mode != "extended") {
        std::cerr << "usage: kadoka_dan_diagnostics_tests [fast|extended]\n";
        return 2;
    }
    try {
        return run_all(mode == "extended");
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << "\n";
        return 1;
    }
}
