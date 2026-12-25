// relabel 記録から防御型ラベルを作って JSON Lines へ書き出す経路のテスト。
// 合成の relabel 記録だけを使い、学習データは読まない。

#include <cstddef>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/defensive_label.hpp"
#include "kadoka_othello/defensive_label_export.hpp"
#include "kadoka_othello/relabel.hpp"
#include "kadoka_othello/teacher_quality.hpp"
#include "kadoka_othello/types.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "expect_invalid": "式が invalid_argument を投げることを確かめる" },
  "引数": { "callable": "投げることを期待する処理" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
template <typename Callable>
void expect_invalid(Callable callable) {
    bool thrown = false;
    try {
        callable();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

/*
{
  "責務": { "make_score": "合成の評価値（石差・手番側視点・完全読み）を作る" },
  "引数": { "value": "石差" },
  "戻り値": { "ScoreValue": "合成の評価値" }
}
*/
ScoreValue make_disc_score(double value) {
    return ScoreValue{
        value,
        ScoreSemantic::DiscDifference,
        ScorePerspective::SideToMove,
        ScoreCertainty::Exact,
        "disc_difference.v1",
    };
}

/*
{
  "責務": { "make_record": "盤面サイズ 8 の合成の relabel 記録を作る（game_id と手数を指定できる）" },
  "引数": { "game_id": "対局 ID", "ply": "手数" },
  "戻り値": { "RelabelRecord": "候補を持たない合成の記録" }
}
*/
RelabelRecord make_record(const std::string& game_id, std::size_t ply) {
    RelabelRecord record;
    record.game_id = game_id;
    record.ply = ply;
    record.board_size = 8;
    return record;
}

/*
{
  "責務": { "make_exact_record": "完全読みが完了した T0 の合成記録を作る（最善は石差 4、regret は 0・0・4・6）" },
  "引数": { "game_id": "対局 ID", "ply": "手数" },
  "戻り値": { "RelabelRecord": "完全読みの候補を4手持つ合成の記録" }
}
*/
RelabelRecord make_exact_record(const std::string& game_id, std::size_t ply) {
    RelabelRecord record = make_record(game_id, ply);
    record.exact.attempted = true;
    record.exact.completed = true;
    record.exact.nodes = 100;
    record.exact.final_disc_difference = 4;
    record.exact.selected_move = Position{2, 3};
    for (auto [move, diff] : std::vector<std::pair<Position, double>>{
             {Position{2, 3}, 4.0},
             {Position{4, 4}, 4.0},
             {Position{0, 0}, 0.0},
             {Position{7, 7}, -2.0},
         }) {
        RelabelCandidateEvaluation candidate;
        candidate.move = move;
        candidate.value = make_disc_score(diff);
        candidate.exact = true;
        record.exact.candidates.push_back(candidate);
    }
    return record;
}

/*
{
  "責務": { "make_engine_result": "合成のエンジン結果を1件作る（候補の評価値は値の列で指定）" },
  "引数": { "model_id": "エンジン ID", "values": "手 (2,3) と (4,4) の評価値" },
  "戻り値": { "RelabelEngineResult": "合法な選択手を持つ合成のエンジン結果" }
}
*/
RelabelEngineResult make_engine_result(const std::string& model_id, double first, double second) {
    RelabelEngineResult engine;
    engine.model_id = model_id;
    engine.model_version = "1";
    engine.selected_move = Position{2, 3};
    engine.selected_move_legal = true;
    for (auto [move, value] : std::vector<std::pair<Position, double>>{
             {Position{2, 3}, first},
             {Position{4, 4}, second},
         }) {
        RelabelCandidateEvaluation candidate;
        candidate.move = move;
        candidate.value = ScoreValue{
            value,
            ScoreSemantic::Value,
            ScorePerspective::SideToMove,
            ScoreCertainty::Estimated,
            "test.v1",
        };
        engine.candidates.push_back(candidate);
    }
    return engine;
}

/*
{
  "責務": { "make_ensemble_record": "2つのエンジンが揃った T2 の合成記録を作る（完全読みは無い）" },
  "引数": { "game_id": "対局 ID", "ply": "手数" },
  "戻り値": { "RelabelRecord": "エンジン2件を持つ合成の記録" }
}
*/
RelabelRecord make_ensemble_record(const std::string& game_id, std::size_t ply) {
    RelabelRecord record = make_record(game_id, ply);
    record.engines.push_back(make_engine_result("a", 0.5, -0.25));
    record.engines.push_back(make_engine_result("b", 0.75, -0.5));
    return record;
}

/*
{
  "責務": { "read_lines": "ファイルを行ごとに読む（改行を除く）" },
  "引数": { "path": "読むファイルのパス" },
  "戻り値": { "vector<string>": "行の列" },
  "エラー": { "runtime_error": "ファイルを開けない時" }
}
*/
std::vector<std::string> read_lines(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("ファイルを開けません");
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line)) lines.push_back(line);
    return lines;
}

void test_exact_records_become_rows() {
    // T0 の記録は候補4手ぶんの行になり、出所は exact・信頼度は 1
    const DefensiveLabelExport exported =
        build_defensive_label_export({make_exact_record("game-exact", 10)});

    KADOKA_REQUIRE(exported.rows.size() == 4);
    KADOKA_REQUIRE(exported.skipped_t4 == 0);
    KADOKA_REQUIRE(exported.skipped_without_regret == 0);
    for (const DefensiveLabelRow& row : exported.rows) {
        KADOKA_REQUIRE(row.teacher_quality == TeacherQuality::T0Exact);
        KADOKA_REQUIRE(row.label_source == DefensiveLabelSource::Exact);
        KADOKA_REQUIRE(row.exact);
        KADOKA_REQUIRE(row.label_id == "relabel:game-exact:10");
        KADOKA_REQUIRE(row.game_id == "game-exact");
        KADOKA_REQUIRE(row.ply == 10);
        KADOKA_REQUIRE(row.board_size == 8);
        KADOKA_REQUIRE(row.confidence == 1.0);
    }
    // 最善手（石差 4）の regret は 0、最悪手（石差 -2）の regret は 6
    for (const DefensiveLabelRow& row : exported.rows) {
        if (row.move == (Position{2, 3})) KADOKA_REQUIRE(row.eval_drop == 0.0);
        if (row.move == (Position{7, 7})) KADOKA_REQUIRE(row.eval_drop == 6.0);
    }
}

void test_ensemble_record_keeps_provenance() {
    // T2 の記録は2エンジンの平均と分散を持ち、出所は multi_engine
    const DefensiveLabelExport exported =
        build_defensive_label_export({make_ensemble_record("game-ens", 4)});

    KADOKA_REQUIRE(!exported.rows.empty());
    for (const DefensiveLabelRow& row : exported.rows) {
        KADOKA_REQUIRE(row.teacher_quality == TeacherQuality::T2StrongEnsemble);
        KADOKA_REQUIRE(row.label_source == DefensiveLabelSource::MultiEngine);
        KADOKA_REQUIRE(!row.exact);
        KADOKA_REQUIRE(row.engine_count == 2);
        KADOKA_REQUIRE(row.value_stddev.has_value());
    }
}

void test_t4_record_is_counted_not_written() {
    // 候補の無い記録は T4 として数えるだけで、行を作らない
    const DefensiveLabelExport exported =
        build_defensive_label_export({make_record("game-t4", 2), make_exact_record("game-t0", 3)});

    KADOKA_REQUIRE(exported.skipped_t4 == 1);
    KADOKA_REQUIRE(exported.rows.size() == 4);
    for (const DefensiveLabelRow& row : exported.rows) {
        KADOKA_REQUIRE(row.game_id == "game-t0");
    }
}

void test_empty_input_gives_empty_export() {
    const DefensiveLabelExport exported = build_defensive_label_export({});
    KADOKA_REQUIRE(exported.rows.empty());
    KADOKA_REQUIRE(exported.skipped_t4 == 0);
    KADOKA_REQUIRE(exported.skipped_without_regret == 0);
}

void test_rejects_unsupported_board_size() {
    // 盤面サイズ 7 は防御型ラベルの閾値が無いので拒否する
    RelabelRecord record = make_exact_record("game-size", 5);
    record.board_size = 7;
    expect_invalid([&] { (void)build_defensive_label_export({record}); });
}

void test_write_jsonl_round_trip() {
    // 書き出した行を読み直すと、同じ行の JSON と一致する
    const DefensiveLabelExport exported = build_defensive_label_export(
        {make_exact_record("game-write", 7), make_ensemble_record("game-write", 8)});
    KADOKA_REQUIRE(exported.rows.size() >= 4);

    const std::string path = (test::temp_root() / "defensive_labels.jsonl").string();
    write_defensive_label_jsonl(path, exported.rows);

    const std::vector<std::string> lines = read_lines(path);
    KADOKA_REQUIRE(lines.size() == exported.rows.size());
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const DefensiveLabelRow back = defensive_label_row_from_json(lines[i]);
        KADOKA_REQUIRE(defensive_label_row_to_json(back) == lines[i]);
        KADOKA_REQUIRE(back.label_id == exported.rows[i].label_id);
        KADOKA_REQUIRE(back.move == exported.rows[i].move);
    }
    // 一時ファイルは残らない
    KADOKA_REQUIRE(!std::ifstream(path + ".tmp").good());
}

void test_write_empty_rows_creates_empty_file() {
    const std::string path = (test::temp_root() / "empty.jsonl").string();
    write_defensive_label_jsonl(path, {});
    KADOKA_REQUIRE(read_lines(path).empty());
}

void test_write_rejects_empty_path() {
    expect_invalid([] { write_defensive_label_jsonl("", {}); });
}

}  // namespace

int main() {
    test_exact_records_become_rows();
    test_ensemble_record_keeps_provenance();
    test_t4_record_is_counted_not_written();
    test_empty_input_gives_empty_export();
    test_rejects_unsupported_board_size();
    test_write_jsonl_round_trip();
    test_write_empty_rows_creates_empty_file();
    test_write_rejects_empty_path();
    return 0;
}
