#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <random>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/confidence.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/holdout_eval.hpp"
#include "kadoka_othello/relabel.hpp"
#include "kadoka_othello/relabel_checkpoint.hpp"
#include "kadoka_othello/relabel_checkpoint_file.hpp"
#include "kadoka_othello/relabel_planner.hpp"
#include "kadoka_othello/relabel_record_schema.hpp"
#include "kadoka_othello/rules.hpp"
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
            "\"format\":\"kadoka.relabel_record.v2\"") !=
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
    // engine が一部しか揃わないため partial。通常の after label を作らない（#51）
    KADOKA_REQUIRE(!result.records[0].engine_set_complete);
    KADOKA_REQUIRE(!result.records[0].after.selected_move.has_value());
    KADOKA_REQUIRE(!result.records[0].after.value.has_value());
    KADOKA_REQUIRE(result.records[0].after.source.empty());
    KADOKA_REQUIRE(result.partial_positions == 1);
    KADOKA_REQUIRE(result.completed_positions == 0);
    KADOKA_REQUIRE(result.started_positions == 1);
}

// engine の予算境界で partial になった局面は、engine 設定の順に依らず通常の label を作らない（#51）
void test_engine_budget_boundary_is_order_independent(
    const std::string& random_manifest,
    const std::string& obake_manifest) {
    BaselineConfidenceCalculator calculator;
    const RelabelInput input = make_initial_input(
        8,
        "01ARZ3NDEKTSV4RRFFQ69G5FB0",
        "budget-boundary-source");

    RelabelBudget budget;
    budget.max_positions = 1;
    budget.max_elapsed_ms = 10000;
    budget.enable_exact_endgame = false;
    budget.candidate_mode = RelabelCandidateMode::AllLegal;

    const RelabelEngineSpec random_engine = make_engine(
        random_manifest, 1, 1800.0, 60.0, "mode=random-control");
    const RelabelEngineSpec obake_engine = make_engine(
        obake_manifest, 2, 1200.0, 180.0, "mode=character-reference");

    // 予算1回: 1番目の engine だけが走る。engine 順を入れ替えても、どちらも partial になる
    budget.max_engine_calls = 1;
    const RelabelBatchResult forward = relabel_positions(
        {input}, {random_engine, obake_engine},
        calculator, default_confidence_board_parameters(),
        default_relabel_board_parameters(), budget, 99);
    const RelabelBatchResult reversed = relabel_positions(
        {input}, {obake_engine, random_engine},
        calculator, default_confidence_board_parameters(),
        default_relabel_board_parameters(), budget, 99);
    for (const RelabelBatchResult* partial : {&forward, &reversed}) {
        KADOKA_REQUIRE(partial->records.size() == 1);
        const RelabelRecord& record = partial->records.front();
        KADOKA_REQUIRE(!record.engine_set_complete);
        KADOKA_REQUIRE(!record.after.selected_move.has_value());
        KADOKA_REQUIRE(!record.after.value.has_value());
        KADOKA_REQUIRE(record.after.source.empty());
        KADOKA_REQUIRE(std::find(record.provenance.begin(), record.provenance.end(), "engine_set=partial") != record.provenance.end());
        KADOKA_REQUIRE(partial->partial_positions == 1);
        KADOKA_REQUIRE(partial->completed_positions == 0);
        KADOKA_REQUIRE(partial->engine_calls == 1);
        // 記録の検査と JSON の読み戻しを通る（partial と判る形で残る）
        KADOKA_REQUIRE(validate_relabel_record_schema(record).empty());
        const RelabelRecord reread =
            relabel_record_from_json(relabel_record_to_json(record));
        KADOKA_REQUIRE(!reread.engine_set_complete);
        KADOKA_REQUIRE(reread.after.source.empty());
    }

    // 予算に余裕がある時は2 engine とも走り、完全な通常の label を作る
    budget.max_engine_calls = 2;
    const RelabelBatchResult complete = relabel_positions(
        {input}, {random_engine, obake_engine},
        calculator, default_confidence_board_parameters(),
        default_relabel_board_parameters(), budget, 99);
    KADOKA_REQUIRE(complete.records.size() == 1);
    KADOKA_REQUIRE(complete.records.front().engine_set_complete);
    KADOKA_REQUIRE(!complete.records.front().after.source.empty());
    KADOKA_REQUIRE(complete.completed_positions == 1);
    KADOKA_REQUIRE(complete.partial_positions == 0);
    KADOKA_REQUIRE(complete.started_positions == 1);

    // 旧い記録（engine_set_complete を持たない JSON）は完全とみなして読める
    std::string legacy = relabel_record_to_json(complete.records.front());
    const std::string marker = "\"engine_set_complete\":true,";
    const std::size_t at = legacy.find(marker);
    KADOKA_REQUIRE(at != std::string::npos);
    legacy.erase(at, marker.size());
    KADOKA_REQUIRE(relabel_record_from_json(legacy).engine_set_complete);
}

// partial の記録に通常の after label を入れると、schema 検査で拒否される（#51）
void test_partial_record_rejects_normal_after_label(
    const std::string& random_manifest,
    const std::string& obake_manifest) {
    BaselineConfidenceCalculator calculator;
    const RelabelInput input = make_initial_input(
        8,
        "01ARZ3NDEKTSV4RRFFQ69G5FB1",
        "partial-schema-source");
    RelabelBudget budget;
    budget.max_positions = 1;
    budget.max_engine_calls = 1;
    budget.max_elapsed_ms = 10000;
    budget.enable_exact_endgame = false;
    budget.candidate_mode = RelabelCandidateMode::AllLegal;
    const RelabelBatchResult result = relabel_positions(
        {input},
        {make_engine(random_manifest, 1, 1800.0, 60.0, "mode=random-control"),
         make_engine(obake_manifest, 2, 1200.0, 180.0, "mode=character-reference")},
        calculator, default_confidence_board_parameters(),
        default_relabel_board_parameters(), budget, 99);
    KADOKA_REQUIRE(result.records.size() == 1);
    RelabelRecord broken = result.records.front();
    KADOKA_REQUIRE(validate_relabel_record_schema(broken).empty());
    broken.after.source = "engine:forged@1";
    KADOKA_REQUIRE(!validate_relabel_record_schema(broken).empty());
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

/*
{
  "責務": { "test_invalid_engine_metadata_is_rejected_before_run": "API を直接呼んでも、非有限の rating や非正・非有限の RD を engine の実行前に拒否することを確かめる（#57）" },
  "処理": [
    "正しい manifest を持つ engine に不正な rating・RD を入れ、relabel_positions を呼ぶ",
    "invalid_argument が投げられ、結果が返らないことを確かめる",
    "局面数の上限が 0 でも、不正な engine は同じく拒否されることを確かめる"
  ],
  "引数": { "random_manifest": "読み込めば有効な engine の manifest のパス" },
  "戻り値": { "void": "なし。違反があれば KADOKA_REQUIRE で失敗する" },
  "副作用": "なし"
}
*/
void test_invalid_engine_metadata_is_rejected_before_run(
    const std::string& random_manifest) {
    BaselineConfidenceCalculator calculator;
    const RelabelInput input = make_initial_input(
        8,
        "01ARZ3NDEKTSV4RRFFQ69G5FAW",
        "invalid-engine-metadata");

    RelabelBudget budget;
    budget.max_positions = 1;

    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    // (rating, rating_deviation) の組。どれも engine を動かす前に拒否する
    const std::vector<std::pair<double, double>> invalid_cases = {
        {nan, 350.0},
        {inf, 350.0},
        {1500.0, 0.0},
        {1500.0, -1.0},
        {1500.0, nan},
        {1500.0, inf},
    };
    for (const auto& [rating, rd] : invalid_cases) {
        bool rejected = false;
        try {
            (void)relabel_positions(
                {input},
                {make_engine(random_manifest, 1, rating, rd, "")},
                calculator,
                default_confidence_board_parameters(),
                default_relabel_board_parameters(),
                budget,
                1);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        KADOKA_REQUIRE(rejected);
    }

    // 上限が 0 の早期 return より前に検査するため、局面数 0 でも不正な engine は拒否する
    RelabelBudget zero_budget;
    zero_budget.max_positions = 0;
    bool rejected_with_zero_budget = false;
    try {
        (void)relabel_positions(
            {input},
            {make_engine(random_manifest, 1, nan, 350.0, "")},
            calculator,
            default_confidence_board_parameters(),
            default_relabel_board_parameters(),
            zero_budget,
            1);
    } catch (const std::invalid_argument&) {
        rejected_with_zero_budget = true;
    }
    KADOKA_REQUIRE(rejected_with_zero_budget);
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

// 局面を一括で relabel しても、局面ごとの結果（手・seed・合法性）は1局面ずつ実行した時と同じになる（#45）
// package を共有しても、AI の実体は局面ごとに作るため、局面の間で状態が持ち越されないことを確かめる
void test_batch_engine_results_match_single_position_runs(
    const std::string& random_manifest) {
    BaselineConfidenceCalculator calculator;
    const auto confidence_parameters =
        default_confidence_board_parameters();
    const auto relabel_parameters =
        default_relabel_board_parameters();

    std::vector<RelabelInput> inputs;
    for (const char* game_id : {"01ARZ3NDEKTSV4RRFFQ69G5FB0",
                                "01ARZ3NDEKTSV4RRFFQ69G5FB1",
                                "01ARZ3NDEKTSV4RRFFQ69G5FB2"}) {
        inputs.push_back(make_initial_input(8, game_id, "pool-batch-dataset"));
    }

    RelabelBudget budget;
    budget.max_engine_calls = 100;
    budget.max_elapsed_ms = 60000;
    budget.enable_exact_endgame = false;
    budget.candidate_mode = RelabelCandidateMode::AllLegal;

    const std::vector<RelabelEngineSpec> engines{
        make_engine(random_manifest, 3001, 1500.0, 350.0, "mode=batch-a"),
    };

    RelabelBudget batch_budget = budget;
    batch_budget.max_positions = inputs.size();
    const RelabelBatchResult batch = relabel_positions(
        inputs,
        engines,
        calculator,
        confidence_parameters,
        relabel_parameters,
        batch_budget,
        77);
    KADOKA_REQUIRE(batch.engine_failures.empty());
    KADOKA_REQUIRE(batch.records.size() == inputs.size());

    for (const RelabelInput& input : inputs) {
        RelabelBudget single_budget = budget;
        single_budget.max_positions = 1;
        const RelabelBatchResult single = relabel_positions(
            {input},
            engines,
            calculator,
            confidence_parameters,
            relabel_parameters,
            single_budget,
            77);
        KADOKA_REQUIRE(single.engine_failures.empty());
        KADOKA_REQUIRE(single.records.size() == 1);

        const RelabelRecord* batched = nullptr;
        for (const RelabelRecord& record : batch.records) {
            if (record.game_id == input.position.game_id) batched = &record;
        }
        KADOKA_REQUIRE(batched != nullptr);
        const RelabelRecord& alone = single.records.front();
        KADOKA_REQUIRE(batched->engines.size() == alone.engines.size());
        for (std::size_t i = 0; i < alone.engines.size(); ++i) {
            KADOKA_REQUIRE(batched->engines[i].seed == alone.engines[i].seed);
            KADOKA_REQUIRE(batched->engines[i].selected_move == alone.engines[i].selected_move);
            KADOKA_REQUIRE(
                batched->engines[i].selected_move_legal == alone.engines[i].selected_move_legal);
        }
    }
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

/*
{
  "責務": { "make_midgame_input": "決定的に指した手順で中盤の局面を作り、合法手が多い入力を返す（#205）" },
  "処理": [
    "盤を初期化し、固定 seed の乱数で合法手を指す（打てない側はパス）",
    "8 手以上進み、合法手が min_legal 手以上になった局面で止める",
    "入力は initial と同じ作り方で組み、合法手数を legal_out に返す"
  ],
  "引数": {
    "board_size": "盤面の一辺",
    "game_id": "局面の game_id",
    "source_dataset_id": "元データの id",
    "min_legal": "止める条件の合法手数の下限",
    "seed": "手順を決める乱数の seed",
    "legal_out": "止めた局面の合法手数の出力先"
  },
  "戻り値": { "RelabelInput": "作った中盤の入力" },
  "副作用": { "legal_out": "合法手数を書く" },
  "エラー": { "std::runtime_error": "合法手の多い局面が作れなかった時（テストの前提が崩れた）" }
}
*/
RelabelInput make_midgame_input(
    std::size_t board_size,
    std::string game_id,
    std::string source_dataset_id,
    std::size_t min_legal,
    std::uint32_t seed,
    std::size_t& legal_out) {
    std::mt19937 rng(seed);
    Board board(board_size);
    board.reset();
    Player side = Player::Black;
    for (int step = 0; step < 200; ++step) {
        const auto legal = rules::legal_moves(board, side);
        if (!legal.empty() && legal.size() >= min_legal && step >= 8) {
            break;
        }
        if (legal.empty()) {
            if (!rules::has_legal_move(board, opponent(side))) break;
            side = opponent(side);
            continue;
        }
        rules::apply_move(board, legal[rng() % legal.size()], side);
        side = opponent(side);
    }
    legal_out = rules::legal_moves(board, side).size();
    if (legal_out < min_legal) {
        throw std::runtime_error("midgame position with enough legal moves was not reached");
    }

    BoardStateRecord board_state;
    board_state.game_id = game_id;
    board_state.ply = 8;
    board_state.state = make_core_state(CoreStateView{&board, side, {}});

    RelabelOriginalLabel original;
    original.selected_move = rules::legal_moves(board, side).back();
    original.value = ScoreValue{-0.25, ScoreSemantic::Heuristic, ScorePerspective::SideToMove, ScoreCertainty::Estimated, "test.v1"};
    original.source = "obake_generated_label";

    RelabelInput input;
    input.position = make_relabel_position(board_state, original, std::move(source_dataset_id));
    input.confidence.game_id = board_state.game_id;
    input.confidence.ply = board_state.ply;
    input.confidence.board_size = board_size;
    input.confidence.factors.set(confidence_factor::kExactEndgameAvailable, 0.0);
    return input;
}

// 計画経由（teacher_plan）の負例数が、中盤の局面でちょうど固定数になり、足りない分は shortfall に残る（#205）
void test_teacher_plan_negative_count_on_midgame(
    const std::string& random_manifest) {
    BaselineConfidenceCalculator calculator;
    std::size_t legal = 0;
    const RelabelInput input = make_midgame_input(8, "01ARZ3NDEKTSV4RRFFQ69G5FAZ", "midgame-negative", 9, 4242, legal);
    KADOKA_REQUIRE(legal >= 9);

    auto run_with_negatives = [&](std::size_t negative_count) {
        RelabelBudget budget;
        budget.max_positions = 1;
        budget.max_engine_calls = 1;
        budget.max_elapsed_ms = 10000;
        budget.enable_exact_endgame = false;
        budget.top_k = 2;
        RelabelTeacherPlanPolicy policy;
        policy.requested_level = TeacherQuality::T3SingleEngine;
        policy.nodes_per_engine_call = 1000;
        policy.elapsed_ms_per_engine_call = 1000;
        // 上限 2 を超えるので、計画は全手ではなく負例つきの候補モードになる
        policy.limits.full_legal_cap = 2;
        policy.negative_count = negative_count;
        budget.teacher_plan = policy;
        return relabel_positions(
            {input},
            {make_engine(random_manifest, 1, 1800.0, 60.0, "mode=random-control")},
            calculator,
            default_confidence_board_parameters(),
            default_relabel_board_parameters(),
            budget,
            888);
    };
    const auto diagnostic_of = [](const RelabelBatchResult& result) -> std::string {
        KADOKA_REQUIRE(result.records.size() == 1);
        for (const auto& engine : result.records.front().engines) {
            for (const auto& diagnostic : engine.diagnostics) {
                if (diagnostic.key == "candidate_coverage") {
                    return diagnostic.value;
                }
            }
        }
        return {};
    };

    // 余裕のある固定数 3 は、ちょうど 3 件選ばれ、不足は 0 になる
    const RelabelBatchResult exact = run_with_negatives(3);
    KADOKA_REQUIRE(has_provenance_containing(exact.records.front(), "\"mode\":\"top_k_plus_random_negatives\""));
    const std::string exact_diag = diagnostic_of(exact);
    KADOKA_REQUIRE(exact_diag.find("\"negative_count_fixed\":true") != std::string::npos);
    KADOKA_REQUIRE(exact_diag.find("\"negative_target\":3") != std::string::npos);
    KADOKA_REQUIRE(exact_diag.find("\"negative_selected\":3") != std::string::npos);
    KADOKA_REQUIRE(exact_diag.find("\"negative_shortfall\":0") != std::string::npos);
    // 記録の候補は上位 2 手と負例 3 手の計 5 手
    for (const auto& engine : exact.records.front().engines) {
        KADOKA_REQUIRE(engine.candidates.size() == 5);
    }

    // 固定数が上位以外の手の数（legal - 2）を超える時は、計画が全手評価（Full）になる。負例の目標は 0 とし、不足も残さない
    const RelabelBatchResult full_run = run_with_negatives(legal);
    KADOKA_REQUIRE(has_provenance_containing(full_run.records.front(), "\"mode\":\"full_legal\""));
    // 全手評価の経路は候補選択を通らないため、評価した手の数が合法手数と等しいことで確かめる
    for (const auto& engine : full_run.records.front().engines) {
        KADOKA_REQUIRE(engine.candidates.size() == legal);
    }
}

// 負例数の固定（coverage_budget.negative_count）が runner を通り、診断に目標・選んだ数として残る（#205）
void test_fixed_negative_count_reaches_runner(
    const std::string& random_manifest) {
    BaselineConfidenceCalculator calculator;
    const RelabelInput input = make_initial_input(8, "01ARZ3NDEKTSV4RRFFQ69G5FAY", "fixed-negative");

    RelabelBudget budget;
    budget.max_positions = 1;
    budget.max_engine_calls = 1;
    budget.max_elapsed_ms = 10000;
    budget.enable_exact_endgame = false;
    budget.candidate_mode = RelabelCandidateMode::Coverage;
    // 初期局面の合法手は 4 手。上限 2 で部分選択にし、負例は割合ではなく固定の 1 手にする
    budget.coverage_budget.max_candidates = 2;
    budget.coverage_budget.negative_count = 1;

    const RelabelBatchResult result = relabel_positions(
        {input},
        {make_engine(random_manifest, 1, 1800.0, 60.0, "mode=random-control")},
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        budget,
        555);
    KADOKA_REQUIRE(result.records.size() == 1);
    bool saw_coverage = false;
    for (const auto& engine : result.records.front().engines) {
        for (const auto& diagnostic : engine.diagnostics) {
            if (diagnostic.key != "candidate_coverage") {
                continue;
            }
            KADOKA_REQUIRE(diagnostic.value.find("\"negative_count_fixed\":true") != std::string::npos);
            KADOKA_REQUIRE(diagnostic.value.find("\"negative_target\":1") != std::string::npos);
            KADOKA_REQUIRE(diagnostic.value.find("\"negative_selected\":1") != std::string::npos);
            KADOKA_REQUIRE(diagnostic.value.find("\"negative_shortfall\":0") != std::string::npos);
            saw_coverage = true;
        }
    }
    KADOKA_REQUIRE(saw_coverage);
}

// 計測（benchmark_engines）は記録を変えず、engine ごとに計測を1件ずつ残し、読み込みは1回だけ行う（#204）
void test_engine_benchmark_connects_to_runner(
    const std::string& random_manifest,
    const std::string& obake_manifest) {
    BaselineConfidenceCalculator calculator;
    const auto confidence_parameters = default_confidence_board_parameters();
    const auto relabel_parameters = default_relabel_board_parameters();
    const RelabelInput input = make_initial_input(8, "01ARZ3NDEKTSV4RRFFQ69G5FB4", "benchmark-dataset");
    const std::vector<RelabelEngineSpec> engines = {
        make_engine(random_manifest, 2001, 1800.0, 60.0, "mode=random-control"),
        make_engine(obake_manifest, 2002, 1200.0, 180.0, "mode=character-reference"),
    };

    RelabelBudget budget;
    budget.max_positions = 1;
    budget.max_engine_calls = 4;
    budget.enable_exact_endgame = false;

    // 計測なし（既定）の基準
    const RelabelBatchResult plain = relabel_positions(
        {input}, engines, calculator, confidence_parameters, relabel_parameters, budget, 888);
    KADOKA_REQUIRE(plain.engine_benchmark.samples.empty());

    // 計測ありの run。記録と engine 呼び出し数は計測なしと同じで、計測は engine ごとに1件
    budget.benchmark_engines = true;
    budget.benchmark_repetitions = 2;
    const RelabelBatchResult measured = relabel_positions(
        {input}, engines, calculator, confidence_parameters, relabel_parameters, budget, 888);
    KADOKA_REQUIRE(measured.records.size() == plain.records.size());
    KADOKA_REQUIRE(measured.engine_calls == plain.engine_calls);
    KADOKA_REQUIRE(measured.records.front().engines.size() == plain.records.front().engines.size());
    for (std::size_t i = 0; i < plain.records.front().engines.size(); ++i) {
        KADOKA_REQUIRE(measured.records.front().engines[i].selected_move ==
                       plain.records.front().engines[i].selected_move);
    }
    KADOKA_REQUIRE(measured.engine_benchmark.samples.size() == 2);
    for (const EngineBenchmarkSample& sample : measured.engine_benchmark.samples) {
        KADOKA_REQUIRE(!sample.failed);
        KADOKA_REQUIRE(sample.evaluations == 2);
        KADOKA_REQUIRE(sample.engine_key.find('@') != std::string::npos);
    }
    // 読み込みは計測の時に1回ずつ。本番の run は pool から再利用する
    KADOKA_REQUIRE(measured.engine_package_loads == 2);
    KADOKA_REQUIRE(measured.engine_package_reuses >= 2);

    // 計測の繰り返し回数 0 は拒否する
    budget.benchmark_repetitions = 0;
    bool rejected = false;
    try {
        (void)relabel_positions({input}, engines, calculator, confidence_parameters, relabel_parameters, budget, 888);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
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

    // engine の無い計画は拒否する（checkpoint との併用は test_teacher_plan_with_checkpoint_resumes で確かめる）
    budget.teacher_plan->limits.full_legal_cap = 32;
    bool rejected = false;
    try {
        (void)relabel_positions({input}, {}, calculator,
            confidence_parameters, relabel_parameters, budget, 777);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 独立に書いた全幅の minimax（剪定なし）。exact 解の照合に使う参照実装
int reference_disc_difference(const Board& board, Player perspective) {
    return static_cast<int>(board.count(to_cell(perspective))) -
        static_cast<int>(board.count(to_cell(opponent(perspective))));
}

int reference_value(
    const Board& board,
    Player side,
    Player perspective,
    bool previous_pass) {
    const auto legal = rules::legal_moves(board, side);
    if (legal.empty()) {
        if (previous_pass ||
            !rules::has_legal_move(board, opponent(side))) {
            return reference_disc_difference(board, perspective);
        }
        return reference_value(board, opponent(side), perspective, true);
    }
    int best = side == perspective
        ? std::numeric_limits<int>::min()
        : std::numeric_limits<int>::max();
    for (const Position move : legal) {
        Board child = board;
        KADOKA_REQUIRE(rules::apply_move(child, move, side));
        const int value = reference_value(
            child, opponent(side), perspective, false);
        best = side == perspective
            ? std::max(best, value)
            : std::min(best, value);
    }
    return best;
}

// 対局の途中（局面の候補）の種類
enum class SampleKind { Endgame, Pass, Terminal };

struct SampledPosition {
    Board board;
    Player side{Player::Black};
    std::size_t ply{};
    SampleKind kind{SampleKind::Endgame};
};

// 乱数（seed 固定）で対局を進め、空きが少ない局面・手番がパスの局面・終局の局面を集める
std::vector<SampledPosition> sample_positions(
    std::size_t board_size,
    std::uint32_t seed,
    std::size_t max_empties) {
    std::vector<SampledPosition> samples;
    std::mt19937 rng(seed);
    Game game(board_size);
    while (game.status() == GameStatus::Playing) {
        const std::size_t empty = game.board().count(Cell::Empty);
        if (game.can_pass()) {
            if (empty <= max_empties) {
                samples.push_back(SampledPosition{
                    game.board(),
                    game.current_player(),
                    game.ply(),
                    SampleKind::Pass,
                });
            }
            KADOKA_REQUIRE(game.pass());
            continue;
        }
        const auto legal = game.legal_moves();
        if (legal.empty()) break;
        if (empty <= max_empties) {
            samples.push_back(SampledPosition{
                game.board(),
                game.current_player(),
                game.ply(),
                SampleKind::Endgame,
            });
        }
        KADOKA_REQUIRE(game.play(legal[rng() % legal.size()]));
    }
    // 終局の局面（両者とも指せない）も集める
    if (game.board().count(Cell::Empty) <= max_empties) {
        samples.push_back(SampledPosition{
            game.board(),
            game.current_player(),
            game.ply(),
            SampleKind::Terminal,
        });
    }
    return samples;
}

// 盤面と手番から relabel の入力を作る（make_initial_input と同じ作り方）
RelabelInput input_from_sample(
    const SampledPosition& sample,
    const std::string& game_id) {
    BoardStateRecord board_state;
    board_state.game_id = game_id;
    board_state.ply = sample.ply;
    board_state.state = make_core_state(CoreStateView{
        &sample.board,
        sample.side,
        {},
    });
    RelabelOriginalLabel original;
    original.value = ScoreValue{0.0, ScoreSemantic::Heuristic, ScorePerspective::SideToMove, ScoreCertainty::Estimated, "test.v1"};
    original.source = "exact_test";
    RelabelInput input;
    input.position = make_relabel_position(board_state, original, "exact-dataset");
    input.confidence.game_id = game_id;
    input.confidence.ply = sample.ply;
    input.confidence.board_size = sample.board.size();
    input.confidence.factors.set(confidence_factor::kExactEndgameAvailable, 1.0);
    return input;
}

RelabelBudget exact_only_budget() {
    RelabelBudget budget;
    budget.max_positions = 1;
    budget.max_engine_calls = 0;
    budget.max_exact_nodes = 5000000;
    budget.max_elapsed_ms = 60000;
    budget.enable_exact_endgame = true;
    return budget;
}

// 勝敗（WDL）は終局石差（手番側の視点）から決まる。正は win・0 は draw・負は loss（#207）
void test_wdl_is_derived_from_disc_difference() {
    KADOKA_REQUIRE(exact_wdl_from_difference(-4) == "loss");
    KADOKA_REQUIRE(exact_wdl_from_difference(0) == "draw");
    KADOKA_REQUIRE(exact_wdl_from_difference(2) == "win");
}

// ノード上限で途中で切れた完全読みは、同じ入力なら同じ partial になる（時間ではなくノードで打ち切る）（#207）
void test_exact_node_limit_partial_is_deterministic() {
    BaselineConfidenceCalculator calculator;
    const auto confidence_parameters = default_confidence_board_parameters();
    const auto relabel_parameters = default_relabel_board_parameters();
    // runner が完全読みを試す終盤の局面を探す（同じ seed の標本は毎回同じ）
    std::optional<RelabelInput> probe;
    for (std::uint32_t seed = 1; seed <= 60 && !probe; ++seed) {
        for (const SampledPosition& sample : sample_positions(6, seed, 10)) {
            if (sample.kind != SampleKind::Endgame) continue;
            const RelabelInput candidate = input_from_sample(sample, "01ARZ3NDEKTSV4RRFFQ69G5FD1");
            const RelabelBatchResult full = relabel_positions(
                {candidate}, {}, calculator, confidence_parameters, relabel_parameters, exact_only_budget(), 7);
            if (!full.records.empty() && full.records.front().exact.attempted) {
                probe = candidate;
                break;
            }
        }
    }
    KADOKA_REQUIRE(probe.has_value());

    RelabelBudget budget = exact_only_budget();
    // 投入判定を通り、途中で切れる上限を、決まった候補の中から選ぶ（同じ入力なら同じ上限になる）
    std::optional<std::uint64_t> limit;
    for (const std::uint64_t candidate_limit : {50ULL, 200ULL, 1000ULL, 5000ULL, 20000ULL, 100000ULL}) {
        budget.max_exact_nodes = candidate_limit;
        const RelabelBatchResult trial = relabel_positions(
            {*probe}, {}, calculator, confidence_parameters, relabel_parameters, budget, 7);
        if (!trial.records.empty() && trial.records.front().exact.attempted &&
            !trial.records.front().exact.completed) {
            limit = candidate_limit;
            break;
        }
    }
    KADOKA_REQUIRE(limit.has_value());
    budget.max_exact_nodes = *limit;
    const auto run_once = [&]() {
        return relabel_positions({*probe}, {}, calculator, confidence_parameters, relabel_parameters, budget, 7);
    };
    const RelabelBatchResult first = run_once();
    const RelabelBatchResult second = run_once();
    KADOKA_REQUIRE(first.records.size() == 1);
    const RelabelRecord& record = first.records.front();
    // 途中で切れたので exact は完了しない。石差・WDL は無く、完全ラベルとして扱わない
    KADOKA_REQUIRE(record.exact.attempted);
    KADOKA_REQUIRE(!record.exact.completed);
    KADOKA_REQUIRE(record.exact.budget_exhausted);
    KADOKA_REQUIRE(!record.exact.final_disc_difference.has_value());
    KADOKA_REQUIRE(!record.after.exact);
    KADOKA_REQUIRE(relabel_record_to_json(record).find("\"wdl\":null") != std::string::npos);
    KADOKA_REQUIRE(validate_relabel_record_schema(record).empty());
    // 同じ入力・同じノード上限なら、記録は1バイトも違わない
    KADOKA_REQUIRE(relabel_record_to_json(first.records.front()) == relabel_record_to_json(second.records.front()));
    KADOKA_REQUIRE(first.records.front().exact.nodes == second.records.front().exact.nodes);
}

// 6x6 の局面で、exact の候補ごとの値・最善手の集合・選んだ手を独立した参照実装と照合する（#207）
void test_exact_matches_reference_on_6x6() {
    BaselineConfidenceCalculator calculator;
    const auto confidence_parameters = default_confidence_board_parameters();
    const auto relabel_parameters = default_relabel_board_parameters();
    std::size_t compared = 0;
    bool saw_black = false;
    bool saw_white = false;
    for (std::uint32_t seed = 1; seed <= 60 && compared < 12; ++seed) {
        for (const SampledPosition& sample : sample_positions(6, seed, 10)) {
            if (sample.kind != SampleKind::Endgame) continue;
            const RelabelBatchResult result = relabel_positions(
                {input_from_sample(sample, "01ARZ3NDEKTSV4RRFFQ69G5FC0")},
                {}, calculator, confidence_parameters, relabel_parameters,
                exact_only_budget(), 7);
            if (result.records.empty()) continue;
            const RelabelRecord& record = result.records.front();
            // 投入判定で見送られた局面は照合の対象にしない
            if (!record.exact.attempted) continue;
            KADOKA_REQUIRE(record.exact.completed);
            KADOKA_REQUIRE(validate_relabel_record_schema(record).empty());
            KADOKA_REQUIRE(record.exact.candidates.size() == record.legal_moves.size());
            // 勝敗（WDL）は石差から決まり、記録の JSON に手番側の視点で出る（#207）
            KADOKA_REQUIRE(record.exact.final_disc_difference.has_value());
            KADOKA_REQUIRE(relabel_record_to_json(record).find(
                "\"wdl\":\"" + exact_wdl_from_difference(*record.exact.final_disc_difference) + "\"") !=
                std::string::npos);

            // 候補ごとの exact 値は、参照実装の値（手番側の視点）と一致する
            std::optional<int> reference_best;
            std::vector<Position> reference_optimal;
            for (const RelabelCandidateEvaluation& candidate : record.exact.candidates) {
                Board child = sample.board;
                KADOKA_REQUIRE(rules::apply_move(child, candidate.move, sample.side));
                const int expected = reference_value(child, opponent(sample.side), sample.side, false);
                KADOKA_REQUIRE(candidate.value.has_value());
                KADOKA_REQUIRE(static_cast<int>(candidate.value->value) == expected);
                if (!reference_best || expected > *reference_best) {
                    reference_best = expected;
                    reference_optimal.clear();
                }
                if (expected == *reference_best) {
                    reference_optimal.push_back(candidate.move);
                }
            }

            // 最善手の集合は参照実装と同じで、選んだ手はその中に入る
            const std::vector<Position> optimal = exact_optimal_moves(record.exact);
            KADOKA_REQUIRE(optimal.size() == reference_optimal.size());
            for (const Position move : reference_optimal) {
                KADOKA_REQUIRE(std::find(optimal.begin(), optimal.end(), move) != optimal.end());
            }
            KADOKA_REQUIRE(record.exact.selected_move.has_value());
            KADOKA_REQUIRE(std::find(optimal.begin(), optimal.end(), *record.exact.selected_move) != optimal.end());
            KADOKA_REQUIRE(record.exact.final_disc_difference == reference_best);

            // exact の結果は after の値に優先して使われる
            KADOKA_REQUIRE(record.after.exact);
            KADOKA_REQUIRE(record.after.source == "exact_endgame");
            KADOKA_REQUIRE(record.after.selected_move == record.exact.selected_move);
            (sample.side == Player::Black ? saw_black : saw_white) = true;
            ++compared;
            if (compared >= 12) break;
        }
    }
    KADOKA_REQUIRE(compared >= 6);
    // 手番の両方（黒と白）で視点が正しいことを確かめる
    KADOKA_REQUIRE(saw_black);
    KADOKA_REQUIRE(saw_white);
}

// パス（手が無いが対局は続く）と終局の局面は、完全読みの石差を持ち、手は持たない（#207）
void test_exact_handles_pass_and_terminal_positions() {
    BaselineConfidenceCalculator calculator;
    std::size_t passes = 0;
    std::size_t terminals = 0;
    for (std::uint32_t seed = 1; seed <= 300 && (passes < 3 || terminals < 1); ++seed) {
        for (const SampledPosition& sample : sample_positions(6, seed, 12)) {
            if (sample.kind == SampleKind::Endgame) continue;
            const RelabelBatchResult result = relabel_positions(
                {input_from_sample(sample, "01ARZ3NDEKTSV4RRFFQ69G5FC1")},
                {}, calculator, default_confidence_board_parameters(),
                default_relabel_board_parameters(), exact_only_budget(), 7);
            KADOKA_REQUIRE(result.records.size() == 1);
            const RelabelRecord& record = result.records.front();
            KADOKA_REQUIRE(record.legal_moves.empty());
            KADOKA_REQUIRE(record.exact.attempted);
            KADOKA_REQUIRE(record.exact.completed);
            KADOKA_REQUIRE(!record.exact.selected_move.has_value());
            KADOKA_REQUIRE(record.exact.candidates.empty());
            KADOKA_REQUIRE(record.exact.final_disc_difference ==
                reference_value(sample.board, sample.side, sample.side, false));
            KADOKA_REQUIRE(validate_relabel_record_schema(record).empty());
            // 手が無くても exact の値を after に使い、手は空のままにする
            KADOKA_REQUIRE(record.after.exact);
            KADOKA_REQUIRE(record.after.source == "exact_endgame");
            KADOKA_REQUIRE(!record.after.selected_move.has_value());
            KADOKA_REQUIRE(exact_optimal_moves(record.exact).empty());
            if (sample.kind == SampleKind::Pass) ++passes;
            if (sample.kind == SampleKind::Terminal) ++terminals;
        }
    }
    KADOKA_REQUIRE(passes >= 3);
    KADOKA_REQUIRE(terminals >= 1);
}

// 投入判定で見送った exact は、理由を provenance に残し、exact を試みたことにはしない（#207）
void test_declined_exact_handoff_is_recorded() {
    BaselineConfidenceCalculator calculator;
    for (std::uint32_t seed = 1; seed <= 60; ++seed) {
        for (const SampledPosition& sample : sample_positions(6, seed, 10)) {
            if (sample.kind != SampleKind::Endgame) continue;
            if (sample.board.count(Cell::Empty) < 4 ||
                rules::legal_moves(sample.board, sample.side).size() < 2) {
                continue;
            }
            RelabelBudget budget = exact_only_budget();
            // 残りの nodes が 1 では、分岐のある局面の見込みに届かない
            budget.max_exact_nodes = 1;
            const RelabelBatchResult result = relabel_positions(
                {input_from_sample(sample, "01ARZ3NDEKTSV4RRFFQ69G5FC2")},
                {}, calculator, default_confidence_board_parameters(),
                default_relabel_board_parameters(), budget, 7);
            KADOKA_REQUIRE(result.records.size() == 1);
            const RelabelRecord& record = result.records.front();
            KADOKA_REQUIRE(!record.exact.attempted);
            KADOKA_REQUIRE(result.exact_nodes == 0);
            KADOKA_REQUIRE(has_provenance_containing(record, "exact_handoff=budget_too_small"));
            KADOKA_REQUIRE(!record.after.exact);
            KADOKA_REQUIRE(validate_relabel_record_schema(record).empty());
            return;
        }
    }
    KADOKA_REQUIRE(false);
}

// 最善手の集合と、engine の手と exact の食い違いの理由を、既知の結果で確かめる（#207）
void test_optimal_set_and_mismatch_reasons() {
    const auto candidate = [](Position move, double value) {
        RelabelCandidateEvaluation item;
        item.move = move;
        item.value = ScoreValue{value, ScoreSemantic::DiscDifference, ScorePerspective::SideToMove, ScoreCertainty::Exact, "test"};
        item.exact = true;
        return item;
    };
    RelabelExactResult exact;
    exact.attempted = true;
    exact.completed = true;
    exact.selected_move = Position{0, 1};
    exact.final_disc_difference = 4;
    exact.candidates = {candidate(Position{0, 1}, 4), candidate(Position{1, 0}, 2), candidate(Position{2, 3}, 4)};

    // 最善値を持つ手は全て集合に入る（同点の複数の最善手）
    const std::vector<Position> optimal = exact_optimal_moves(exact);
    KADOKA_REQUIRE(optimal.size() == 2);
    KADOKA_REQUIRE(optimal[0] == (Position{0, 1}));
    KADOKA_REQUIRE(optimal[1] == (Position{2, 3}));

    const std::vector<Position> legal = {Position{0, 1}, Position{1, 0}, Position{2, 3}};
    RelabelEngineResult engine;
    engine.selected_move_legal = true;
    engine.selected_move = Position{2, 3};
    KADOKA_REQUIRE(!exact_mismatch_reason(engine, exact, legal).has_value());

    engine.selected_move = Position{1, 0};
    KADOKA_REQUIRE(exact_mismatch_reason(engine, exact, legal).value() == "not_optimal:exact=2;best=4");

    engine.selected_move = Position{5, 5};
    KADOKA_REQUIRE(exact_mismatch_reason(engine, exact, legal).value() == "unknown_move");

    engine.selected_move_legal = false;
    KADOKA_REQUIRE(exact_mismatch_reason(engine, exact, legal).value() == "illegal_move");

    // 完全読みが無い、または手が無い局面では比べない
    RelabelExactResult partial = exact;
    partial.completed = false;
    KADOKA_REQUIRE(exact_optimal_moves(partial).empty());
    KADOKA_REQUIRE(!exact_mismatch_reason(engine, partial, legal).has_value());
    KADOKA_REQUIRE(!exact_mismatch_reason(engine, exact, {}).has_value());
}

// 計画（teacher_plan）を checkpoint と併用し、途中で止めた run を再開できることを確かめる（#205）
/*
{
  "責務": {
    "test_teacher_plan_with_checkpoint_resumes": "計画つきの run を checkpoint で途中で止め、再開すると完了済みの engine を再実行せず二重計上もしないことを検査する"
  },
  "処理": [
    "計画つき・checkpoint なしの基準の結果を作る",
    "engine 呼び出し上限1で止め、1 engine だけ完了した checkpoint を作る",
    "同じ checkpoint で再開し、残りの engine だけを実行し、engine の識別子・seed・選んだ手が基準と一致することを確かめる",
    "全件完了後の再実行では何も実行せず、消費量と計画の実績が変わらないことを確かめる",
    "計画の候補モードや見込みが変わると run_id が変わり、別の run の checkpoint として拒否されることを確かめる",
    "予算超過の計画は実行せず、checkpoint の不整合を起こさないことを確かめる"
  ],
  "引数": {
    "random_manifest": "random engine の manifest",
    "obake_manifest": "obake engine の manifest"
  },
  "副作用": "作業ディレクトリに checkpoint ファイルを作って消す"
}
*/
void test_teacher_plan_with_checkpoint_resumes(
    const std::string& random_manifest,
    const std::string& obake_manifest) {
    const std::filesystem::path directory = "relabel_teacher_plan_checkpoint_work";
    std::filesystem::create_directories(directory);
    BaselineConfidenceCalculator calculator;
    const auto confidence_parameters = default_confidence_board_parameters();
    const auto relabel_parameters = default_relabel_board_parameters();
    const RelabelInput input = make_initial_input(
        8,
        "01ARZ3NDEKTSV4RRFFQ69G5FC1",
        "plan-checkpoint");
    const std::vector<RelabelEngineSpec> engines = {
        make_engine(random_manifest, 2001, 1800.0, 60.0, "mode=random-control"),
        make_engine(obake_manifest, 2002, 1200.0, 180.0, "mode=character-reference"),
    };
    const std::uint64_t sampler_seed = 99;
    const std::string path = (directory / "teacher_plan_resume.json").string();
    std::filesystem::remove(path);

    // 計画つきの予算。checkpoint のパスと engine 呼び出し上限だけを変える
    const auto make_budget = [](std::size_t max_engine_calls, const std::string& checkpoint_path) {
        RelabelBudget budget;
        budget.max_positions = 1;
        budget.max_engine_calls = max_engine_calls;
        budget.max_elapsed_ms = 60000;
        budget.enable_exact_endgame = false;
        RelabelTeacherPlanPolicy policy;
        policy.requested_level = TeacherQuality::T2StrongEnsemble;
        policy.nodes_per_engine_call = 1000;
        policy.elapsed_ms_per_engine_call = 1000;
        budget.teacher_plan = policy;
        budget.checkpoint.checkpoint_path = checkpoint_path;
        return budget;
    };

    // 基準: checkpoint なしで一度に実行した結果
    const RelabelBatchResult baseline = relabel_positions(
        {input}, engines, calculator, confidence_parameters,
        relabel_parameters, make_budget(4, ""), sampler_seed);
    KADOKA_REQUIRE(baseline.records.size() == 1);
    KADOKA_REQUIRE(baseline.records.front().engines.size() == 2);

    // 1回目: engine 呼び出し上限1で止める。1 engine だけ完了し、記録は出す
    const RelabelBatchResult first = relabel_positions(
        {input}, engines, calculator, confidence_parameters,
        relabel_parameters, make_budget(1, path), sampler_seed);
    KADOKA_REQUIRE(first.checkpoint_status == "fresh");
    KADOKA_REQUIRE(first.engine_calls == 1);
    KADOKA_REQUIRE(first.completed_work_items == 1);
    KADOKA_REQUIRE(first.records.size() == 1);
    KADOKA_REQUIRE(has_provenance_containing(first.records.front(), "teacher_plan="));
    KADOKA_REQUIRE(std::filesystem::exists(path));

    // 2回目: 完了済みの1 engine は再実行せず、残りの1 engine だけを実行する
    const RelabelBatchResult resumed = relabel_positions(
        {input}, engines, calculator, confidence_parameters,
        relabel_parameters, make_budget(4, path), sampler_seed);
    KADOKA_REQUIRE(resumed.checkpoint_status == "resumed");
    KADOKA_REQUIRE(resumed.checkpoint_run_id == first.checkpoint_run_id);
    KADOKA_REQUIRE(resumed.skipped_work_items == 1);
    KADOKA_REQUIRE(resumed.engine_calls == 1);
    KADOKA_REQUIRE(resumed.completed_work_items == 1);
    KADOKA_REQUIRE(resumed.records.size() == 1);
    const RelabelRecord& resumed_record = resumed.records.front();
    KADOKA_REQUIRE(resumed_record.engines.size() == 2);
    // 記録の engine の並びと識別子は、基準（一度に実行した結果）と一致する。実行時間は毎回違うため比べない
    for (std::size_t i = 0; i < 2; ++i) {
        KADOKA_REQUIRE(resumed_record.engines[i].model_id ==
                       baseline.records.front().engines[i].model_id);
        KADOKA_REQUIRE(resumed_record.engines[i].seed ==
                       baseline.records.front().engines[i].seed);
        KADOKA_REQUIRE(resumed_record.engines[i].selected_move.row ==
                       baseline.records.front().engines[i].selected_move.row);
        KADOKA_REQUIRE(resumed_record.engines[i].selected_move.col ==
                       baseline.records.front().engines[i].selected_move.col);
    }
    // 今回実行した分だけが計画の実績に入る（完了済みの nodes を二重に数えない）
    KADOKA_REQUIRE(resumed.plan_telemetry.actual_engine_calls == 1);

    // 3回目: 全件が完了済み。何も実行せず、記録も実績も増えず、消費量は変わらない
    const RelabelBatchResult again = relabel_positions(
        {input}, engines, calculator, confidence_parameters,
        relabel_parameters, make_budget(4, path), sampler_seed);
    KADOKA_REQUIRE(again.records.empty());
    KADOKA_REQUIRE(again.engine_calls == 0);
    KADOKA_REQUIRE(again.skipped_work_items == 2);
    KADOKA_REQUIRE(again.plan_telemetry.actual_engine_calls == 0);
    KADOKA_REQUIRE(again.work_usage.nodes == resumed.work_usage.nodes);
    KADOKA_REQUIRE(again.work_usage.elapsed_ms == resumed.work_usage.elapsed_ms);

    // 計画の内容が変わると run_id が変わり、別の run の checkpoint として拒否される
    // （見込みの経過時間の変更と、候補モードの変更）
    RelabelBudget changed_estimate = make_budget(4, path);
    changed_estimate.teacher_plan->elapsed_ms_per_engine_call = 1500;
    RelabelBudget changed_mode = make_budget(4, path);
    // 上位 2 手だけに絞ると、4 手の局面でも計画の候補数が変わる（全手に届く時は Full になり変わらないため）
    changed_mode.teacher_plan->limits.full_legal_cap = 2;
    changed_mode.top_k = 2;
    for (const RelabelBudget* changed : {&changed_estimate, &changed_mode}) {
        bool rejected = false;
        try {
            (void)relabel_positions({input}, engines, calculator, confidence_parameters,
                relabel_parameters, *changed, sampler_seed);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        KADOKA_REQUIRE(rejected);
    }

    // 予算超過の計画は実行せず、理由を残す。work item を作らないので checkpoint は壊れない
    const std::string over_path = (directory / "teacher_plan_over.json").string();
    std::filesystem::remove(over_path);
    RelabelBudget over = make_budget(4, over_path);
    over.teacher_plan->elapsed_ms_per_engine_call = 40000;
    const RelabelBatchResult suppressed = relabel_positions(
        {input}, engines, calculator, confidence_parameters,
        relabel_parameters, over, sampler_seed);
    KADOKA_REQUIRE(suppressed.records.empty());
    KADOKA_REQUIRE(suppressed.engine_calls == 0);
    KADOKA_REQUIRE(suppressed.suppressed_inputs.size() == 1);
    KADOKA_REQUIRE(suppressed.suppressed_inputs.front().reason ==
                   "over_budget:max_elapsed_ms");

    std::filesystem::remove(path);
    std::filesystem::remove(over_path);
    std::filesystem::remove_all(directory);
}

// exact の版と設定を provenance に残し、checkpoint から復元した exact にも同じ行を付けることを確かめる（#207）
/*
{
  "責務": {
    "test_exact_provenance_records_solver_config": "exact の結果に solver の名前・版・盤面サイズ・閾値・ノード上限の provenance を付け、復元した結果にも付けることを検査する"
  },
  "処理": [
    "1回目は engine 呼び出し上限0で実行し、exact だけを完了させて checkpoint に残す（engine は未完了）",
    "1回目の記録の provenance に exact_solver の行があることを確かめる",
    "2回目は engine を1回実行する。exact は復元され、復元した結果にも exact_solver の行が付くことを確かめる"
  ],
  "引数": {
    "directory": "checkpoint を置く作業ディレクトリ",
    "random_manifest": "random engine の manifest"
  },
  "副作用": "作業ディレクトリに checkpoint ファイルを作って消す"
}
*/
void test_exact_provenance_records_solver_config(
    const std::string& random_manifest) {
    const std::filesystem::path directory = "relabel_exact_provenance_work";
    std::filesystem::create_directories(directory);
    const std::string expected_prefix =
        "exact_solver=kadoka-exact-alphabeta/1;board_size=6;empty_threshold=";
    const std::string expected_node_limit = ";node_limit=2000000";
    BaselineConfidenceCalculator calculator;
    const auto inputs = make_distinct_late_6x6_inputs(1);
    const std::vector<RelabelEngineSpec> engines = {
        make_engine(random_manifest, 3001, 1800.0, 60.0, "mode=random-control"),
    };
    const std::string path = (directory / "exact_provenance.json").string();
    std::filesystem::remove(path);

    // 1回目: engine は呼ばず（上限0）、exact だけを完了させる
    const RelabelBatchResult first = relabel_positions(
        inputs,
        engines,
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        make_checkpoint_test_budget(path),
        11);
    KADOKA_REQUIRE(first.records.size() == 1);
    KADOKA_REQUIRE(first.records.front().exact.completed);
    KADOKA_REQUIRE(first.records.front().engines.empty());
    KADOKA_REQUIRE(has_provenance_containing(first.records.front(), expected_prefix));
    KADOKA_REQUIRE(has_provenance_containing(first.records.front(), expected_node_limit));

    // 2回目: exact は復元し、engine を1回実行する。復元した exact にも同じ provenance を付ける
    RelabelBudget resume_budget = make_checkpoint_test_budget(path);
    resume_budget.max_engine_calls = 1;
    const RelabelBatchResult resumed = relabel_positions(
        inputs,
        engines,
        calculator,
        default_confidence_board_parameters(),
        default_relabel_board_parameters(),
        resume_budget,
        11);
    KADOKA_REQUIRE(resumed.checkpoint_status == "resumed");
    KADOKA_REQUIRE(resumed.skipped_work_items == 1);
    KADOKA_REQUIRE(resumed.records.size() == 1);
    KADOKA_REQUIRE(resumed.records.front().engines.size() == 1);
    KADOKA_REQUIRE(resumed.records.front().exact.completed);
    KADOKA_REQUIRE(has_provenance_containing(resumed.records.front(), expected_prefix));
    KADOKA_REQUIRE(has_provenance_containing(resumed.records.front(), expected_node_limit));

    std::filesystem::remove(path);
    std::filesystem::remove_all(directory);
}

int main(int argc, char** argv) {
    KADOKA_REQUIRE(argc == 3);
    const std::string random_manifest = argv[1];
    const std::string obake_manifest = argv[2];
    test_engine_packages_are_loaded_once_per_run(random_manifest);
    test_batch_engine_results_match_single_position_runs(random_manifest);
    test_duplicate_game_ply_is_suppressed_with_reason();

    test_multi_engine_preserves_provenance(
        random_manifest,
        obake_manifest);
    test_top_k_and_engine_budget(
        random_manifest,
        obake_manifest);
    test_engine_budget_boundary_is_order_independent(
        random_manifest,
        obake_manifest);
    test_partial_record_rejects_normal_after_label(
        random_manifest,
        obake_manifest);
    test_default_candidate_mode_is_all_legal();
    test_coverage_mode_connects_to_runner(random_manifest);
    test_coverage_mode_rejects_zero_budget();
    test_invalid_engine_metadata_is_rejected_before_run(
        random_manifest);
    test_exact_endgame_and_node_budget();
    test_6_8_10_common_interface(
        random_manifest);
    test_checkpoint_resume_suite();
    test_engine_benchmark_connects_to_runner(
        random_manifest,
        obake_manifest);
    test_fixed_negative_count_reaches_runner(random_manifest);
    test_teacher_plan_negative_count_on_midgame(random_manifest);
    test_teacher_plan_drives_runner(
        random_manifest,
        obake_manifest);
    test_teacher_plan_with_checkpoint_resumes(
        random_manifest,
        obake_manifest);
    test_exact_provenance_records_solver_config(random_manifest);
    test_exact_matches_reference_on_6x6();
    test_wdl_is_derived_from_disc_difference();
    test_exact_node_limit_partial_is_deterministic();
    test_exact_handles_pass_and_terminal_positions();
    test_declined_exact_handoff_is_recorded();
    test_optimal_set_and_mismatch_reasons();
    return 0;
}
