#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/confidence.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/relabel.hpp"
#include "kadoka_othello/relabel_checkpoint.hpp"
#include "kadoka_othello/relabel_checkpoint_file.hpp"
#include "kadoka_othello/relabel_planner.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

RelabelInput make_initial_input(
    std::size_t board_size,
    std::string game_id,
    std::string source_dataset_id) {
    Game game(board_size);

    BoardStateRecord board_state;
    board_state.game_id = game_id;
    board_state.ply = 0;
    board_state.state = make_core_state(CoreStateView{
        &game.board(),
        game.current_player(),
        {},
    });

    RelabelOriginalLabel original;
    const auto legal = game.legal_moves();
    if (!legal.empty()) {
        original.selected_move = legal.back();
    }
    original.value = ScoreValue{-0.25, ScoreSemantic::Heuristic, ScorePerspective::SideToMove, ScoreCertainty::Estimated, "test.v1"};
    original.source = "obake_generated_label";

    RelabelInput input;
    input.position = make_relabel_position(
        board_state,
        original,
        std::move(source_dataset_id));
    input.confidence.game_id = board_state.game_id;
    input.confidence.ply = board_state.ply;
    input.confidence.board_size = board_size;
    input.confidence.factors.set(
        confidence_factor::kSourceRatingDeviation,
        300.0);
    input.confidence.factors.set(
        confidence_factor::kMultiAiMoveDisagreement,
        1.0);
    input.confidence.factors.set(
        confidence_factor::kTopCandidateGap,
        0.01);
    input.confidence.factors.set(
        confidence_factor::kEmptyCount,
        static_cast<double>(
            board_state.state.cells.size() - 4));
    return input;
}

RelabelInput make_late_6x6_input() {
    Game game(6);
    CoreState chosen;
    std::size_t chosen_ply = 0;
    bool found = false;

    while (game.status() == GameStatus::Playing) {
        const std::size_t empty =
            game.board().count(Cell::Empty);
        if (empty <= 8 &&
            !game.can_pass() &&
            !game.legal_moves().empty()) {
            chosen = make_core_state(CoreStateView{
                &game.board(),
                game.current_player(),
                {},
            });
            chosen_ply = game.ply();
            found = true;
        }

        if (game.can_pass()) {
            KADOKA_REQUIRE(game.pass());
            continue;
        }
        const auto legal = game.legal_moves();
        if (legal.empty()) break;
        KADOKA_REQUIRE(game.play(legal.front()));
    }

    KADOKA_REQUIRE(found);

    BoardStateRecord board_state;
    board_state.game_id =
        "01ARZ3NDEKTSV4RRFFQ69G5FAX";
    board_state.ply = chosen_ply;
    board_state.state = chosen;

    RelabelInput input;
    input.position = make_relabel_position(
        board_state,
        {},
        "obake-late-game");
    input.confidence.game_id = board_state.game_id;
    input.confidence.ply = board_state.ply;
    input.confidence.board_size = 6;
    input.confidence.factors.set(
        confidence_factor::kEmptyCount,
        static_cast<double>(
            std::count(
                chosen.cells.begin(),
                chosen.cells.end(),
                Cell::Empty)));
    input.confidence.factors.set(
        confidence_factor::kExactEndgameAvailable,
        1.0);
    input.confidence.factors.set(
        confidence_factor::kMultiAiMoveDisagreement,
        1.0);
    return input;
}

RelabelEngineSpec make_engine(
    std::string manifest_path,
    std::uint64_t seed,
    double rating,
    double rd,
    std::string search_config) {
    RelabelEngineSpec spec;
    spec.manifest_path = std::move(manifest_path);
    spec.seed = seed;
    spec.rating = rating;
    spec.rating_deviation = rd;
    spec.search_config = std::move(search_config);
    return spec;
}

void test_multi_engine_preserves_provenance(
    const std::string& random_manifest,
    const std::string& obake_manifest) {
    BaselineConfidenceCalculator calculator;
    const auto confidence_parameters =
        default_confidence_board_parameters();
    const auto relabel_parameters =
        default_relabel_board_parameters();

    const RelabelInput input = make_initial_input(
        8,
        "01ARZ3NDEKTSV4RRFFQ69G5FAY",
        "obake-raw-dataset");

    RelabelBudget budget;
    budget.max_positions = 1;
    budget.max_engine_calls = 2;
    budget.max_elapsed_ms = 10000;
    budget.enable_exact_endgame = false;
    budget.candidate_mode =
        RelabelCandidateMode::AllLegal;

    const RelabelBatchResult result = relabel_positions(
        {input},
        {
            make_engine(
                random_manifest,
                1001,
                1800.0,
                60.0,
                "mode=random-control"),
            make_engine(
                obake_manifest,
                1002,
                1200.0,
                180.0,
                "mode=character-reference"),
        },
        calculator,
        confidence_parameters,
        relabel_parameters,
        budget,
        777);

    KADOKA_REQUIRE(result.records.size() == 1);
    KADOKA_REQUIRE(result.engine_calls == 2);

    const RelabelRecord& record = result.records.front();
    KADOKA_REQUIRE(
        record.source_dataset_id ==
        "obake-raw-dataset");
    KADOKA_REQUIRE(
        record.before.source ==
        "obake_generated_label");
    KADOKA_REQUIRE(record.engines.size() == 2);
    KADOKA_REQUIRE(
        record.engines[0].rating == 1800.0);
    KADOKA_REQUIRE(
        record.engines[0].rating_deviation == 60.0);
    KADOKA_REQUIRE(
        record.engines[0].search_config ==
        "mode=random-control");
    KADOKA_REQUIRE(
        !record.engines[0].model_version.empty());
    KADOKA_REQUIRE(
        record.engines[0].candidates.size() ==
        record.legal_moves.size());
    KADOKA_REQUIRE(
        record.engines[1].candidates.size() ==
        record.legal_moves.size());

    KADOKA_REQUIRE(
        record.disagreement.move_disagreement >= 0.0);
    KADOKA_REQUIRE(
        record.disagreement.move_disagreement <= 1.0);
    KADOKA_REQUIRE(
        record.after.selected_move.has_value());
    KADOKA_REQUIRE(!record.after.exact);
    KADOKA_REQUIRE(
        record.after.source.find(
            "engine:kadoka.random@") == 0);

    const std::string json =
        relabel_record_to_json(record);
    // 実際の run の記録も読み戻して同じ JSON になる（#206 の round-trip）
    KADOKA_REQUIRE(
        relabel_record_to_json(relabel_record_from_json(json)) ==
        json);
    KADOKA_REQUIRE(
        json.find(
            "\"format\":\"kadoka.relabel_record.v1\"") !=
        std::string::npos);
    KADOKA_REQUIRE(
        json.find("\"before\"") != std::string::npos);
    KADOKA_REQUIRE(
        json.find("\"after\"") != std::string::npos);
    KADOKA_REQUIRE(
        json.find("\"rating_deviation\":60") !=
        std::string::npos);
    KADOKA_REQUIRE(
        json.find("mode=random-control") !=
        std::string::npos);
    KADOKA_REQUIRE(
        json.find("\"disagreement\"") !=
        std::string::npos);

    DatasetEntry parent;
    parent.dataset_id = "obake-raw-dataset";
    parent.usage = DatasetUsage::Training;
    parent.provenance.source_type = "obake";
    parent.provenance.board_size = 8;
    parent.provenance.created_at =
        "2026-09-25T00:00:00Z";
    parent.provenance.license = "MIT";
    parent.provenance.game_ids = {
        record.game_id,
    };
    parent.artifacts = {
        "board-state.jsonl",
        "game-aux.jsonl",
    };

    const DatasetEntry derived =
        make_relabelled_dataset_entry(
            parent,
            "obake-relabelled",
            "relabel-run-001",
            "2026-09-25T01:00:00Z",
            "relabel-output.jsonl",
            result);
    KADOKA_REQUIRE(
        derived.provenance.parent_dataset ==
        std::optional<std::string>{
            "obake-raw-dataset"});
    KADOKA_REQUIRE(
        derived.provenance.relabel_history.size() == 1);
    KADOKA_REQUIRE(
        derived.provenance.relabel_history.back().find(
            "run=relabel-run-001") !=
        std::string::npos);
    KADOKA_REQUIRE(
        std::find(
            derived.artifacts.begin(),
            derived.artifacts.end(),
            "relabel-output.jsonl") !=
        derived.artifacts.end());
}

void test_top_k_and_engine_budget(
    const std::string& random_manifest,
    const std::string& obake_manifest) {
    BaselineConfidenceCalculator calculator;
    const RelabelInput input = make_initial_input(
        8,
        "01ARZ3NDEKTSV4RRFFQ69G5FAZ",
        "top-k-source");

    RelabelBudget budget;
    budget.max_positions = 1;
    budget.max_engine_calls = 1;
    budget.max_elapsed_ms = 10000;
    budget.enable_exact_endgame = false;
    budget.candidate_mode =
        RelabelCandidateMode::TopK;
    budget.top_k = 2;

    const auto result = relabel_positions(
        {input},
        {
            make_engine(
                random_manifest,
                1,
                1700.0,
                50.0,
                "depth=0"),
            make_engine(
                obake_manifest,
                2,
                1300.0,
                200.0,
                "character"),
        },
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        budget,
        123);

    KADOKA_REQUIRE(result.records.size() == 1);
    KADOKA_REQUIRE(result.engine_calls == 1);
    KADOKA_REQUIRE(result.engine_budget_exhausted);
    KADOKA_REQUIRE(
        result.records[0].engines.size() == 1);
    KADOKA_REQUIRE(
        result.records[0].engines[0].
            candidates.size() <= 2);
}

void test_default_candidate_mode_is_all_legal() {
    // 既定の候補モードは従来どおり AllLegal で、coverage の予算は使われない
    const RelabelBudget budget;
    KADOKA_REQUIRE(budget.candidate_mode == RelabelCandidateMode::AllLegal);
    KADOKA_REQUIRE(budget.coverage_budget.max_candidates == 12);
}

void test_coverage_mode_connects_to_runner(
    const std::string& random_manifest) {
    BaselineConfidenceCalculator calculator;
    const RelabelInput input = make_initial_input(
        8,
        "01ARZ3NDEKTSV4RRFFQ69G5FAX",
        "coverage-source");

    RelabelBudget budget;
    budget.max_positions = 1;
    budget.max_engine_calls = 1;
    budget.max_elapsed_ms = 10000;
    budget.enable_exact_endgame = false;
    budget.candidate_mode = RelabelCandidateMode::Coverage;
    // 初期局面の合法手は 4 手。上限 2 で部分選択にする
    budget.coverage_budget.max_candidates = 2;

    const RelabelBatchResult result = relabel_positions(
        {input},
        {
            make_engine(
                random_manifest,
                1,
                1700.0,
                50.0,
                "depth=0"),
        },
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        budget,
        123);

    KADOKA_REQUIRE(result.records.size() == 1);
    const RelabelEngineResult& engine = result.records[0].engines[0];
    KADOKA_REQUIRE(!engine.candidates.empty());
    KADOKA_REQUIRE(engine.candidates.size() <= 2);
    bool has_coverage = false;
    for (const auto& diagnostic : engine.diagnostics) {
        if (diagnostic.key == "candidate_coverage" &&
            diagnostic.value.find("kadoka.candidate_coverage.v1") != std::string::npos) {
            has_coverage = true;
        }
    }
    KADOKA_REQUIRE(has_coverage);
}

void test_coverage_mode_rejects_zero_budget() {
    BaselineConfidenceCalculator calculator;
    const RelabelInput input = make_initial_input(
        8,
        "01ARZ3NDEKTSV4RRFFQ69G5FAW",
        "coverage-zero");

    RelabelBudget budget;
    budget.max_positions = 1;
    // エンジン無しでも厳密解が使えるようにし、coverage の予算の検査だけで拒否させる
    budget.enable_exact_endgame = true;
    budget.candidate_mode = RelabelCandidateMode::Coverage;
    budget.coverage_budget.max_candidates = 0;

    bool thrown = false;
    try {
        (void)relabel_positions(
            {input},
            {},
            calculator,
            default_confidence_board_parameters(),
            default_relabel_board_parameters(),
            budget,
            1);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

void test_exact_endgame_and_node_budget() {
    BaselineConfidenceCalculator calculator;
    const RelabelInput input = make_late_6x6_input();

    RelabelBudget complete_budget;
    complete_budget.max_positions = 1;
    complete_budget.max_engine_calls = 0;
    complete_budget.max_exact_nodes = 2000000;
    complete_budget.max_elapsed_ms = 10000;
    complete_budget.enable_exact_endgame = true;

    const auto complete = relabel_positions(
        {input},
        {},
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        complete_budget,
        7);

    KADOKA_REQUIRE(complete.records.size() == 1);
    const auto& record = complete.records.front();
    KADOKA_REQUIRE(record.exact.attempted);
    KADOKA_REQUIRE(record.exact.completed);
    KADOKA_REQUIRE(
        record.exact.candidates.size() ==
        record.legal_moves.size());
    KADOKA_REQUIRE(
        record.exact.final_disc_difference.has_value());
    KADOKA_REQUIRE(record.after.exact);
    KADOKA_REQUIRE(
        record.after.source == "exact_endgame");

    for (const auto& candidate :
         record.exact.candidates) {
        KADOKA_REQUIRE(candidate.exact);
        KADOKA_REQUIRE(candidate.value.has_value());
    }

    RelabelBudget tiny_budget = complete_budget;
    tiny_budget.max_exact_nodes = 0;

    const auto limited = relabel_positions(
        {input},
        {},
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        tiny_budget,
        7);

    KADOKA_REQUIRE(limited.records.size() == 1);
    KADOKA_REQUIRE(
        limited.records[0].exact.attempted);
    KADOKA_REQUIRE(
        !limited.records[0].exact.completed);
    KADOKA_REQUIRE(
        limited.records[0].exact.budget_exhausted);
    KADOKA_REQUIRE(
        limited.exact_node_budget_exhausted);
}

void test_6_8_10_common_interface(
    const std::string& random_manifest) {
    BaselineConfidenceCalculator calculator;
    std::vector<RelabelInput> inputs;
    inputs.push_back(make_initial_input(
        6,
        "01ARZ3NDEKTSV4RRFFQ69G5FB0",
        "size6"));
    inputs.push_back(make_initial_input(
        8,
        "01ARZ3NDEKTSV4RRFFQ69G5FB1",
        "size8"));
    inputs.push_back(make_initial_input(
        10,
        "01ARZ3NDEKTSV4RRFFQ69G5FB2",
        "size10"));

    RelabelBudget budget;
    budget.max_positions = 3;
    budget.max_engine_calls = 3;
    budget.max_elapsed_ms = 10000;
    budget.enable_exact_endgame = false;

    const auto result = relabel_positions(
        inputs,
        {
            make_engine(
                random_manifest,
                404,
                1500.0,
                350.0,
                "random"),
        },
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        budget,
        909);

    KADOKA_REQUIRE(result.records.size() == 3);
    bool found6 = false;
    bool found8 = false;
    bool found10 = false;
    for (const auto& record : result.records) {
        if (record.board_size == 6) found6 = true;
        if (record.board_size == 8) found8 = true;
        if (record.board_size == 10) found10 = true;
        KADOKA_REQUIRE(record.engines.size() == 1);
        KADOKA_REQUIRE(
            record.engines[0].selected_move_legal);
        KADOKA_REQUIRE(
            record.board_analysis.legal_move_count ==
            record.legal_moves.size());
    }
    KADOKA_REQUIRE(found6);
    KADOKA_REQUIRE(found8);
    KADOKA_REQUIRE(found10);
}

}  // namespace

// 空きマス数が互いに異なる終盤局面を count 件作る（盤面の石数が違うので family も異なる）
/*
{
  "責務": {
    "make_distinct_late_6x6_inputs": "空きマス数が互いに異なる6x6の終盤局面を count 件作る（盤面が異なるので family も異なる）"
  },
  "引数": {
    "count": "作る件数"
  },
  "戻り値": {
    "vector<RelabelInput>": "exact の対象になる入力の並び"
  },
  "副作用": "なし"
}
*/
std::vector<RelabelInput> make_distinct_late_6x6_inputs(
    std::size_t count) {
    Game game(6);
    std::vector<RelabelInput> inputs;
    std::vector<std::size_t> used_empty_counts;
    while (game.status() == GameStatus::Playing &&
           inputs.size() < count) {
        const std::size_t empty =
            game.board().count(Cell::Empty);
        const bool used =
            std::find(
                used_empty_counts.begin(),
                used_empty_counts.end(),
                empty) != used_empty_counts.end();
        if (empty <= 8 && !used &&
            !game.can_pass() &&
            !game.legal_moves().empty()) {
            BoardStateRecord board_state;
            board_state.game_id =
                "01ARZ3NDEKTSV4RRFFQ69G5FA" +
                std::to_string(inputs.size());
            board_state.ply = game.ply();
            board_state.state = make_core_state(CoreStateView{
                &game.board(),
                game.current_player(),
                {},
            });
            RelabelInput input;
            input.position = make_relabel_position(
                board_state,
                {},
                "checkpoint-6x6");
            input.confidence.game_id = board_state.game_id;
            input.confidence.ply = board_state.ply;
            input.confidence.board_size = 6;
            input.confidence.factors.set(
                confidence_factor::kEmptyCount,
                static_cast<double>(empty));
            input.confidence.factors.set(
                confidence_factor::kExactEndgameAvailable,
                1.0);
            input.confidence.factors.set(
                confidence_factor::kMultiAiMoveDisagreement,
                1.0);
            inputs.push_back(std::move(input));
            used_empty_counts.push_back(empty);
        }

        if (game.can_pass()) {
            KADOKA_REQUIRE(game.pass());
            continue;
        }
        const auto legal = game.legal_moves();
        if (legal.empty()) break;
        KADOKA_REQUIRE(game.play(legal.front()));
    }
    KADOKA_REQUIRE(inputs.size() == count);
    return inputs;
}

// checkpoint の試験用の予算（exact だけを使う。エンジンは使わない）
/*
{
  "責務": {
    "make_checkpoint_test_budget": "checkpoint の試験に使う予算を作る（exact だけを使い、エンジンは使わない）"
  },
  "引数": {
    "checkpoint_path": "checkpoint のパス（空なら無効）"
  },
  "戻り値": {
    "RelabelBudget": "試験用の予算"
  },
  "副作用": "なし"
}
*/
RelabelBudget make_checkpoint_test_budget(
    const std::string& checkpoint_path) {
    RelabelBudget budget;
    budget.max_positions = 3;
    budget.max_engine_calls = 0;
    budget.max_exact_nodes = 2000000;
    budget.max_elapsed_ms = 60000;
    budget.enable_exact_endgame = true;
    budget.checkpoint.checkpoint_path = checkpoint_path;
    return budget;
}

/*
{
  "責務": {
    "read_text_file": "ファイルの内容を文字列で読む"
  },
  "引数": {
    "path": "読むファイル"
  },
  "戻り値": {
    "string": "ファイルの内容"
  },
  "副作用": "なし"
}
*/
std::string read_text_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::in | std::ios::binary);
    std::ostringstream text;
    text << input.rdbuf();
    return text.str();
}

// 中断（上限超過で打ち切り）→ 再開で、完了済みを再実行せず二重計上もしないことを確かめる
/*
{
  "責務": {
    "test_checkpoint_interrupt_and_resume": "上限超過で打ち切った run を再開すると、完了済みを再実行せず消費量を二重計上しないことを検査する"
  },
  "処理": [
    "通し実行の exact ノード数を求める",
    "2件目の完了で run 上限を超える設定で中断する",
    "上限を戻して再開し、完了済み2件が再実行されず、記録が通し実行と一致することを確かめる",
    "全件完了後の再実行で何も実行されず消費量が変わらないことを確かめる"
  ],
  "引数": {
    "directory": "checkpoint を置く作業ディレクトリ"
  },
  "副作用": "作業ディレクトリに checkpoint ファイルを作って消す"
}
*/
void test_checkpoint_interrupt_and_resume(
    const std::filesystem::path& directory) {
    BaselineConfidenceCalculator calculator;
    const auto inputs = make_distinct_late_6x6_inputs(3);
    const std::uint64_t sampler_seed = 7;

    const auto baseline = relabel_positions(
        inputs,
        {},
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        make_checkpoint_test_budget(""),
        sampler_seed);
    KADOKA_REQUIRE(baseline.records.size() == 3);
    KADOKA_REQUIRE(baseline.checkpoint_status == "disabled");
    const std::uint64_t n1 = baseline.records[0].exact.nodes;
    const std::uint64_t n2 = baseline.records[1].exact.nodes;
    const std::uint64_t n3 = baseline.records[2].exact.nodes;
    KADOKA_REQUIRE(n1 > 0 && n2 > 0 && n3 > 0);
    KADOKA_REQUIRE(n1 + n2 + n3 == baseline.exact_nodes);

    const std::string path = (directory / "interrupt.json").string();
    std::filesystem::remove(path);

    // 1回目: 2件目の完了で exact の run 上限を超えるように設定する。3件目は実行されない
    RelabelBudget interrupted = make_checkpoint_test_budget(path);
    interrupted.checkpoint.run_limits.exact_nodes = n1 + n2 - 1;
    const auto first_run = relabel_positions(
        inputs,
        {},
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        interrupted,
        sampler_seed);
    KADOKA_REQUIRE(first_run.checkpoint_status == "fresh");
    KADOKA_REQUIRE(
        first_run.budget_stop_reason ==
        budget_verdict_name(BudgetVerdict::ExactNodesExceeded));
    KADOKA_REQUIRE(first_run.records.size() == 2);
    KADOKA_REQUIRE(first_run.completed_work_items == 2);
    KADOKA_REQUIRE(first_run.work_usage.exact_nodes == n1 + n2);
    KADOKA_REQUIRE(std::filesystem::exists(path));
    KADOKA_REQUIRE(!std::filesystem::exists(path + ".tmp"));

    // 2回目: 上限を戻して再開する。完了済みの2件は再実行せず、消費量も加えない
    const auto resumed = relabel_positions(
        inputs,
        {},
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        make_checkpoint_test_budget(path),
        sampler_seed);
    KADOKA_REQUIRE(resumed.checkpoint_status == "resumed");
    KADOKA_REQUIRE(
        resumed.checkpoint_run_id == first_run.checkpoint_run_id);
    KADOKA_REQUIRE(resumed.skipped_work_items == 2);
    KADOKA_REQUIRE(resumed.completed_work_items == 1);
    KADOKA_REQUIRE(resumed.records.size() == 1);
    KADOKA_REQUIRE(
        resumed.records[0].game_id ==
        baseline.records[2].game_id);
    KADOKA_REQUIRE(resumed.records[0].exact.nodes == n3);
    // 再開後の記録は、通し実行の同じ局面の記録と一致する
    KADOKA_REQUIRE(
        relabel_record_to_json(resumed.records[0]) ==
        relabel_record_to_json(baseline.records[2]));
    KADOKA_REQUIRE(resumed.budget_stop_reason.empty());
    KADOKA_REQUIRE(
        resumed.work_usage.exact_nodes == n1 + n2 + n3);

    // 3回目: 全件が完了済み。何も実行せず、消費量は変わらない
    const auto again = relabel_positions(
        inputs,
        {},
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        make_checkpoint_test_budget(path),
        sampler_seed);
    KADOKA_REQUIRE(again.records.empty());
    KADOKA_REQUIRE(again.skipped_work_items == 3);
    KADOKA_REQUIRE(again.completed_work_items == 0);
    KADOKA_REQUIRE(
        again.work_usage.exact_nodes == n1 + n2 + n3);

    std::filesystem::remove(path);
}

// 破損・旧形式の checkpoint は使わず、最初から実行する
/*
{
  "責務": {
    "test_corrupt_checkpoint_restarts_from_scratch": "破損・旧形式の checkpoint は使わず、最初から実行されることを検査する"
  },
  "引数": {
    "directory": "checkpoint を置く作業ディレクトリ"
  },
  "副作用": "作業ディレクトリに checkpoint ファイルを作って消す"
}
*/
void test_corrupt_checkpoint_restarts_from_scratch(
    const std::filesystem::path& directory) {
    BaselineConfidenceCalculator calculator;
    const auto inputs = make_distinct_late_6x6_inputs(3);
    const std::uint64_t sampler_seed = 7;
    const auto baseline = relabel_positions(
        inputs,
        {},
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        make_checkpoint_test_budget(""),
        sampler_seed);

    const std::vector<std::string> broken_texts{
        "{broken",
        R"({"format":"kadoka.relabel_checkpoint.v0","run_id":"old","completed":[]})",
    };
    for (const auto& text : broken_texts) {
        const std::string path =
            (directory / "corrupt.json").string();
        {
            std::ofstream output(path, std::ios::trunc);
            output << text;
        }

        const auto run = relabel_positions(
            inputs,
            {},
            calculator,
            default_confidence_board_parameters(),
            default_relabel_board_parameters(),
            make_checkpoint_test_budget(path),
            sampler_seed);
        KADOKA_REQUIRE(
            run.checkpoint_status ==
            "restarted_after_invalid_checkpoint");
        KADOKA_REQUIRE(!run.checkpoint_rejection.empty());
        KADOKA_REQUIRE(run.skipped_work_items == 0);
        KADOKA_REQUIRE(run.records.size() == 3);
        // 破損した内容の消費は加えず、全件分だけを数える
        KADOKA_REQUIRE(
            run.work_usage.exact_nodes == baseline.exact_nodes);

        // 置き換えられた checkpoint は正しく読める
        const auto loaded = load_relabel_checkpoint_file(path);
        KADOKA_REQUIRE(
            loaded.status == CheckpointFileStatus::Loaded);
        KADOKA_REQUIRE(loaded.checkpoint.completed.size() == 3);
        std::filesystem::remove(path);
    }
}

// 別の run の checkpoint は上書きせず、拒否する
/*
{
  "責務": {
    "test_other_run_checkpoint_is_refused": "別の run の checkpoint を拒否し、上書きしないことを検査する"
  },
  "引数": {
    "directory": "checkpoint を置く作業ディレクトリ"
  },
  "副作用": "作業ディレクトリに checkpoint ファイルを作って消す"
}
*/
void test_other_run_checkpoint_is_refused(
    const std::filesystem::path& directory) {
    BaselineConfidenceCalculator calculator;
    const auto inputs = make_distinct_late_6x6_inputs(3);
    const std::string path =
        (directory / "other_run.json").string();
    std::filesystem::remove(path);

    (void)relabel_positions(
        inputs,
        {},
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        make_checkpoint_test_budget(path),
        7);
    const std::string before = read_text_file(path);

    bool refused = false;
    try {
        (void)relabel_positions(
            inputs,
            {},
            calculator,
            default_confidence_board_parameters(),
            default_relabel_board_parameters(),
            make_checkpoint_test_budget(path),
            8);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    KADOKA_REQUIRE(refused);
    KADOKA_REQUIRE(read_text_file(path) == before);
    std::filesystem::remove(path);
}

// 同じ family の局面を1つの checkpoint 付きの run に入れると拒否する
/*
{
  "責務": {
    "test_duplicate_family_is_refused_with_checkpoint": "checkpoint 付きの run で、同じ family の局面を拒否することを検査する"
  },
  "引数": {
    "directory": "checkpoint を置く作業ディレクトリ"
  },
  "副作用": "なし"
}
*/
void test_duplicate_family_is_refused_with_checkpoint(
    const std::filesystem::path& directory) {
    BaselineConfidenceCalculator calculator;
    auto inputs = make_distinct_late_6x6_inputs(2);
    inputs[1] = inputs[0];
    inputs[1].position.game_id =
        "01ARZ3NDEKTSV4RRFFQ69G5FB";
    inputs[1].confidence.game_id = inputs[1].position.game_id;

    bool refused = false;
    try {
        (void)relabel_positions(
            inputs,
            {},
            calculator,
            default_confidence_board_parameters(),
            default_relabel_board_parameters(),
            make_checkpoint_test_budget(
                (directory / "duplicate.json").string()),
            7);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    KADOKA_REQUIRE(refused);
}

// checkpoint が無効（既定）の時は、従来どおりの結果と状態になる
/*
{
  "責務": {
    "test_checkpoint_disabled_keeps_default_behavior": "checkpoint が無効な時、結果と状態が従来どおりであることを検査する"
  },
  "副作用": "なし"
}
*/
void test_checkpoint_disabled_keeps_default_behavior() {
    BaselineConfidenceCalculator calculator;
    const auto inputs = make_distinct_late_6x6_inputs(3);
    const auto first = relabel_positions(
        inputs,
        {},
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        make_checkpoint_test_budget(""),
        7);
    const auto second = relabel_positions(
        inputs,
        {},
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        make_checkpoint_test_budget(""),
        7);

    KADOKA_REQUIRE(first.checkpoint_status == "disabled");
    KADOKA_REQUIRE(first.skipped_work_items == 0);
    KADOKA_REQUIRE(first.completed_work_items == 0);
    KADOKA_REQUIRE(first.budget_stop_reason.empty());
    KADOKA_REQUIRE(first.records.size() == 3);
    KADOKA_REQUIRE(first.records.size() == second.records.size());
    for (std::size_t i = 0; i < first.records.size(); ++i) {
        KADOKA_REQUIRE(
            relabel_record_to_json(first.records[i]) ==
            relabel_record_to_json(second.records[i]));
    }
}

/*
{
  "責務": {
    "test_duplicate_game_ply_is_suppressed_with_reason": "同じ (game_id, ply) の2件目を再評価から外し、理由と計画の provenance を残すことを確かめる（#208）"
  },
  "副作用": "なし"
}
*/
void test_duplicate_game_ply_is_suppressed_with_reason() {
    BaselineConfidenceCalculator calculator;
    auto inputs = make_distinct_late_6x6_inputs(3);
    // 4件目は1件目と同じ (game_id, ply) の重複
    inputs.push_back(inputs[0]);

    const auto result = relabel_positions(
        inputs,
        {},
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        make_checkpoint_test_budget(""),
        7);

    KADOKA_REQUIRE(result.suppressed_inputs.size() == 1);
    KADOKA_REQUIRE(result.suppressed_inputs[0].input_index == 3);
    KADOKA_REQUIRE(result.suppressed_inputs[0].reason ==
                   "duplicate_game_ply");
    KADOKA_REQUIRE(result.suppressed_inputs[0].game_id ==
                   inputs[0].position.game_id);
    KADOKA_REQUIRE(result.suppressed_inputs[0].ply ==
                   inputs[0].position.ply);
    KADOKA_REQUIRE(result.selected_positions == 3);
    KADOKA_REQUIRE(result.records.size() == 3);
    KADOKA_REQUIRE(!result.reanalysis_plan_json.empty());
    // 重複を除いた入力だけで計画すると、選ばれる局面の記録は同じになる
    const auto unique = relabel_positions(
        std::vector<RelabelInput>(inputs.begin(), inputs.begin() + 3),
        {},
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        make_checkpoint_test_budget(""),
        7);
    KADOKA_REQUIRE(unique.suppressed_inputs.empty());
    KADOKA_REQUIRE(unique.records.size() == result.records.size());
    for (std::size_t i = 0; i < result.records.size(); ++i) {
        KADOKA_REQUIRE(
            relabel_record_to_json(result.records[i]) ==
            relabel_record_to_json(unique.records[i]));
    }
}

/*
{
  "責務": {
    "test_checkpoint_resume_suite": "checkpoint と再開に関する試験をまとめて実行する"
  },
  "副作用": "作業ディレクトリを作り、終了時に消す"
}
*/
void test_checkpoint_resume_suite() {
    const std::filesystem::path directory =
        "relabel_checkpoint_test_work";
    std::filesystem::create_directories(directory);
    test_checkpoint_disabled_keeps_default_behavior();
    test_checkpoint_interrupt_and_resume(directory);
    test_corrupt_checkpoint_restarts_from_scratch(directory);
    test_other_run_checkpoint_is_refused(directory);
    test_duplicate_family_is_refused_with_checkpoint(directory);
    std::filesystem::remove_all(directory);
}

// 同じ manifest の engine を2つ指定しても、package は run 中に1回だけ読み、残りは再利用する（#204）
void test_engine_packages_are_loaded_once_per_run(
    const std::string& random_manifest) {
    BaselineConfidenceCalculator calculator;
    const auto confidence_parameters =
        default_confidence_board_parameters();
    const auto relabel_parameters =
        default_relabel_board_parameters();

    std::vector<RelabelInput> inputs;
    for (const char* game_id : {"01ARZ3NDEKTSV4RRFFQ69G5FAY",
                                "01ARZ3NDEKTSV4RRFFQ69G5FAZ",
                                "01ARZ3NDEKTSV4RRFFQ69G5FA0"}) {
        inputs.push_back(make_initial_input(8, game_id, "pool-dataset"));
    }

    RelabelBudget budget;
    budget.max_positions = inputs.size();
    budget.max_engine_calls = 100;
    budget.max_elapsed_ms = 60000;
    budget.enable_exact_endgame = false;
    budget.candidate_mode = RelabelCandidateMode::AllLegal;

    const RelabelBatchResult result = relabel_positions(
        inputs,
        {
            make_engine(random_manifest, 2001, 1500.0, 350.0, "mode=pool-a"),
            make_engine(random_manifest, 2002, 1500.0, 350.0, "mode=pool-b"),
        },
        calculator,
        confidence_parameters,
        relabel_parameters,
        budget,
        99);

    KADOKA_REQUIRE(result.engine_failures.empty());
    KADOKA_REQUIRE(result.engine_package_loads == 1);
    KADOKA_REQUIRE(result.engine_package_reuses == result.engine_calls - 1);
    KADOKA_REQUIRE(result.engine_calls == 2 * inputs.size());
}

// 記録の provenance に指定の文字列を含む項目があるか
bool has_provenance_containing(
    const RelabelRecord& record,
    const std::string& needle) {
    return std::any_of(
        record.provenance.begin(),
        record.provenance.end(),
        [&needle](const std::string& item) {
            return item.find(needle) != std::string::npos;
        });
}

// 計画（teacher_plan）が教師レベル・予算・候補モードを決め、実行と記録に反映する（#205）
void test_teacher_plan_drives_runner(
    const std::string& random_manifest,
    const std::string& obake_manifest) {
    BaselineConfidenceCalculator calculator;
    const auto confidence_parameters =
        default_confidence_board_parameters();
    const auto relabel_parameters =
        default_relabel_board_parameters();
    const RelabelInput input = make_initial_input(
        8,
        "01ARZ3NDEKTSV4RRFFQ69G5FB3",
        "plan-dataset");
    const std::vector<RelabelEngineSpec> two_engines = {
        make_engine(random_manifest, 1001, 1800.0, 60.0, "mode=random-control"),
        make_engine(obake_manifest, 1002, 1200.0, 180.0, "mode=character-reference"),
    };

    RelabelBudget budget;
    budget.max_positions = 1;
    budget.max_engine_calls = 4;
    budget.max_elapsed_ms = 60000;
    budget.enable_exact_endgame = false;
    RelabelTeacherPlanPolicy policy;
    policy.requested_level = TeacherQuality::T2StrongEnsemble;
    policy.nodes_per_engine_call = 1000;
    policy.elapsed_ms_per_engine_call = 1000;
    budget.teacher_plan = policy;

    // 上限内なら計画は complete で、2 engine とも実行し、計画を provenance と合計に残す
    const RelabelBatchResult complete = relabel_positions(
        {input}, two_engines, calculator, confidence_parameters,
        relabel_parameters, budget, 777);
    KADOKA_REQUIRE(complete.records.size() == 1);
    KADOKA_REQUIRE(complete.records.front().engines.size() == 2);
    KADOKA_REQUIRE(has_provenance_containing(
        complete.records.front(), "teacher_plan="));
    KADOKA_REQUIRE(has_provenance_containing(
        complete.records.front(), "\"status\":\"complete\""));
    KADOKA_REQUIRE(complete.plan_telemetry.estimated_engine_calls == 2);
    KADOKA_REQUIRE(complete.plan_telemetry.actual_engine_calls == 2);
    KADOKA_REQUIRE(complete.plan_telemetry.estimated_elapsed_ms == 2000);

    // 経過時間の見込み（2 engine × 40 秒）が上限を超えれば実行せず、理由を残す
    budget.teacher_plan->elapsed_ms_per_engine_call = 40000;
    const RelabelBatchResult over = relabel_positions(
        {input}, two_engines, calculator, confidence_parameters,
        relabel_parameters, budget, 777);
    KADOKA_REQUIRE(over.records.empty());
    KADOKA_REQUIRE(over.engine_calls == 0);
    KADOKA_REQUIRE(over.suppressed_inputs.size() == 1);
    KADOKA_REQUIRE(over.suppressed_inputs.front().reason ==
                   "over_budget:max_elapsed_ms");

    // engine が1つで T2 を達成できない時は partial とし、使えるレベルは T3 と残す
    budget.teacher_plan->elapsed_ms_per_engine_call = 1000;
    const RelabelBatchResult partial = relabel_positions(
        {input},
        {two_engines.front()},
        calculator, confidence_parameters, relabel_parameters, budget, 777);
    KADOKA_REQUIRE(partial.records.size() == 1);
    KADOKA_REQUIRE(has_provenance_containing(
        partial.records.front(), "\"status\":\"partial\""));
    KADOKA_REQUIRE(has_provenance_containing(
        partial.records.front(), "\"usable_level\":\"T3\""));

    // 合法手が full_legal_cap を超えると、計画が負例つきの候補モードを選び、候補数は見込みに合わせる
    budget.teacher_plan->limits.full_legal_cap = 2;
    budget.top_k = 2;
    budget.teacher_plan->negative_count = 1;
    const RelabelBatchResult sampled = relabel_positions(
        {input}, two_engines, calculator, confidence_parameters,
        relabel_parameters, budget, 777);
    KADOKA_REQUIRE(sampled.records.size() == 1);
    KADOKA_REQUIRE(has_provenance_containing(
        sampled.records.front(), "\"mode\":\"top_k_plus_random_negatives\""));
    for (const auto& engine : sampled.records.front().engines) {
        KADOKA_REQUIRE(!engine.candidates.empty());
        KADOKA_REQUIRE(engine.candidates.size() <= 3);
    }

    // 6・8・10 の盤面で同じ計画が動く
    budget.teacher_plan->limits.full_legal_cap = 32;
    budget.teacher_plan->negative_count = 0;
    for (const std::size_t size : {std::size_t{6}, std::size_t{10}}) {
        const RelabelInput sized = make_initial_input(
            size,
            "01ARZ3NDEKTSV4RRFFQ69G5FB4",
            "plan-size");
        const RelabelBatchResult result = relabel_positions(
            {sized}, two_engines, calculator, confidence_parameters,
            relabel_parameters, budget, 777);
        KADOKA_REQUIRE(result.records.size() == 1);
        KADOKA_REQUIRE(result.records.front().board_size == size);
    }

    // checkpoint と併用する設定、engine の無い計画は拒否する
    budget.teacher_plan->limits.full_legal_cap = 32;
    RelabelBudget with_checkpoint = budget;
    with_checkpoint.checkpoint.checkpoint_path = "teacher_plan_rejected_checkpoint.json";
    bool rejected = false;
    try {
        (void)relabel_positions({input}, two_engines, calculator,
            confidence_parameters, relabel_parameters, with_checkpoint, 777);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    rejected = false;
    try {
        (void)relabel_positions({input}, {}, calculator,
            confidence_parameters, relabel_parameters, budget, 777);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

int main(int argc, char** argv) {
    KADOKA_REQUIRE(argc == 3);
    const std::string random_manifest = argv[1];
    const std::string obake_manifest = argv[2];
    test_engine_packages_are_loaded_once_per_run(random_manifest);
    test_duplicate_game_ply_is_suppressed_with_reason();

    test_multi_engine_preserves_provenance(
        random_manifest,
        obake_manifest);
    test_top_k_and_engine_budget(
        random_manifest,
        obake_manifest);
    test_default_candidate_mode_is_all_legal();
    test_coverage_mode_connects_to_runner(random_manifest);
    test_coverage_mode_rejects_zero_budget();
    test_exact_endgame_and_node_budget();
    test_6_8_10_common_interface(
        random_manifest);
    test_checkpoint_resume_suite();
    test_teacher_plan_drives_runner(
        random_manifest,
        obake_manifest);
    return 0;
}
