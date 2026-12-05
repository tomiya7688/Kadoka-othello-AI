#include <cmath>
#include <limits>
#include <string>

#include "kadoka_othello/relabel_record_schema.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 検査が通る最小の記録を作る（engine 1 件・候補 1 件）
RelabelRecord valid_record() {
    RelabelRecord record;
    record.game_id = "01ARZ3NDEKTSV4RRFFQ69G5FAY";
    record.ply = 3;
    record.board_size = 8;
    RelabelEngineResult engine;
    engine.model_id = "random";
    engine.model_version = "1";
    engine.rating = 1500.0;
    engine.rating_deviation = 350.0;
    engine.seed = 11;
    RelabelCandidateEvaluation candidate;
    candidate.move = Position{2, 3};
    candidate.policy = 0.5;
    candidate.q = 0.1;
    engine.candidates.push_back(candidate);
    record.engines.push_back(engine);
    record.disagreement.distinct_selected_moves = 1;
    return record;
}

// 適合する記録は違反を返さない
void test_valid_record_has_no_problems() {
    KADOKA_REQUIRE(validate_relabel_record_schema(valid_record()).empty());
}

// 同じ engine の結果が2つあれば重複として拒否する（engine 別の結果を潰さない）
void test_duplicate_engine_result_is_rejected() {
    RelabelRecord record = valid_record();
    record.engines.push_back(record.engines.front());
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());

    // seed が違えば別の結果として扱う
    record = valid_record();
    RelabelEngineResult other = record.engines.front();
    other.seed = 12;
    record.engines.push_back(other);
    KADOKA_REQUIRE(validate_relabel_record_schema(record).empty());
}

// 有限でない rating・非正の RD・不正な候補値を拒否する
void test_non_finite_metadata_is_rejected() {
    RelabelRecord record = valid_record();
    record.engines.front().rating = std::numeric_limits<double>::quiet_NaN();
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());

    record = valid_record();
    record.engines.front().rating_deviation = 0.0;
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());

    record = valid_record();
    record.engines.front().candidates.front().policy = 1.5;
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());
}

// 同じ engine が同じ手を2回持つ候補は拒否する
void test_duplicate_candidate_move_is_rejected() {
    RelabelRecord record = valid_record();
    record.engines.front().candidates.push_back(record.engines.front().candidates.front());
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());
}

// exact が未完了なのに after を exact とする記録は矛盾として拒否する
void test_exact_flags_must_be_consistent() {
    RelabelRecord record = valid_record();
    record.after.exact = true;
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());

    record = valid_record();
    record.exact.completed = true;
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());
    record.exact.selected_move = Position{2, 3};
    record.exact.final_disc_difference = 4;
    KADOKA_REQUIRE(validate_relabel_record_schema(record).empty());
}

// 相違の手数は engine の数以下でなければならず、盤面は 6・8・10 のみ
void test_distinct_moves_and_board_size() {
    RelabelRecord record = valid_record();
    record.disagreement.distinct_selected_moves = 2;
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());

    record = valid_record();
    record.board_size = 7;
    KADOKA_REQUIRE(!validate_relabel_record_schema(record).empty());
}

}  // namespace

int main() {
    test_valid_record_has_no_problems();
    test_duplicate_engine_result_is_rejected();
    test_non_finite_metadata_is_rejected();
    test_duplicate_candidate_move_is_rejected();
    test_exact_flags_must_be_consistent();
    test_distinct_moves_and_board_size();
    return 0;
}
