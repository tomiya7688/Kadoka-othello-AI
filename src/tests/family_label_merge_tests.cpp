#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/canonical_family.hpp"
#include "kadoka_othello/family_label_merge.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/types.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

constexpr std::size_t kBoardSize = 8;

/*
{
  "責務": { "make_label": "テスト用に family_id・品質・版・着手を決めた教師ラベルを作る" },
  "引数": {
    "label_id": "ラベルの識別子",
    "version": "版番号",
    "quality": "教師の品質",
    "family_id": "family_id（空なら未設定）",
    "move": "teacher の最善手（selected_move）"
  },
  "戻り値": { "TeacherLabel": "テスト用のラベル" }
}
*/
TeacherLabel make_label(const char* label_id, int version, TeacherQuality quality,
                        std::optional<std::uint64_t> family_id, Position move) {
    TeacherLabel label;
    label.label_id = label_id;
    label.label_version = version;
    label.game_id = "game-1";
    label.ply = 10;
    label.board_size = kBoardSize;
    label.family_id = family_id;
    label.quality = quality;
    label.selected_move = move;
    label.teacher_best_set = {move};
    return label;
}

/*
{
  "責務": { "input_of": "ラベルと対称変換の組を作る（テスト用）" },
  "引数": { "label": "ラベル", "transform": "元の局面から正準形への対称変換" }
}
*/
FamilyLabelInput input_of(TeacherLabel label, BoardSymmetry transform = BoardSymmetry::Identity) {
    return FamilyLabelInput{std::move(label), transform};
}

void test_symmetric_duplicates_merge_into_one() {
    // 同じ局面を90度回転して記録した2件は、同じ family・同じ正準手として1件に統合される
    const Position move{2, 3};
    const BoardSymmetry rotation = BoardSymmetry::Rotate90;
    const Position rotated_move = map_position_under_symmetry(rotation, move, kBoardSize);
    const BoardSymmetry rotated_transform = inverse_symmetry(rotation);
    KADOKA_REQUIRE(map_move_to_canonical(rotated_transform, rotated_move, kBoardSize) == move);

    const std::vector<FamilyLabelInput> inputs{
        input_of(make_label("label-a", 1, TeacherQuality::T2StrongEnsemble, 77, move)),
        input_of(make_label("label-b", 1, TeacherQuality::T2StrongEnsemble, 77, rotated_move), rotated_transform),
    };
    const FamilyLabelMergeResult result = merge_family_labels(inputs);

    KADOKA_REQUIRE(result.kept.size() == 1);
    KADOKA_REQUIRE(result.kept[0].label_id == "label-a");
    KADOKA_REQUIRE(result.exclusions.size() == 1);
    KADOKA_REQUIRE(result.exclusions[0].label.label_id == "label-b");
    KADOKA_REQUIRE(result.exclusions[0].representative_label_id == "label-a");
    KADOKA_REQUIRE(result.exclusions[0].canonical_move == move);
    KADOKA_REQUIRE(result.exclusions[0].reason == FamilyLabelExclusionReason::LargerLabelId);
    KADOKA_REQUIRE(result.group_count == 1);
    KADOKA_REQUIRE(result.unmerged_count == 0);
}

void test_t0_beats_newer_t2() {
    // 品質は版より優先する。新しい版の T2 があっても、T0 が代表になる
    const Position move{4, 2};
    const std::vector<FamilyLabelInput> inputs{
        input_of(make_label("label-t2", 5, TeacherQuality::T2StrongEnsemble, 9, move)),
        input_of(make_label("label-t0", 1, TeacherQuality::T0Exact, 9, move)),
    };
    const FamilyLabelMergeResult result = merge_family_labels(inputs);

    KADOKA_REQUIRE(result.kept.size() == 1);
    KADOKA_REQUIRE(result.kept[0].label_id == "label-t0");
    KADOKA_REQUIRE(result.kept[0].quality == TeacherQuality::T0Exact);
    KADOKA_REQUIRE(result.exclusions.size() == 1);
    KADOKA_REQUIRE(result.exclusions[0].label.label_id == "label-t2");
    KADOKA_REQUIRE(result.exclusions[0].reason == FamilyLabelExclusionReason::LowerQuality);
}

void test_quality_order_follows_t0_to_t4() {
    // T1 は T2 より強く、T3・T4 は弱い。品質の順に代表が決まる
    const Position move{0, 0};
    const std::vector<FamilyLabelInput> inputs{
        input_of(make_label("label-t4", 9, TeacherQuality::T4OutcomeOnly, 3, move)),
        input_of(make_label("label-t2", 1, TeacherQuality::T2StrongEnsemble, 3, move)),
        input_of(make_label("label-t1", 1, TeacherQuality::T1StrongDeterministic, 3, move)),
        input_of(make_label("label-t3", 1, TeacherQuality::T3SingleEngine, 3, move)),
    };
    const FamilyLabelMergeResult result = merge_family_labels(inputs);

    KADOKA_REQUIRE(result.kept.size() == 1);
    KADOKA_REQUIRE(result.kept[0].label_id == "label-t1");
    KADOKA_REQUIRE(result.exclusions.size() == 3);
}

void test_same_quality_newer_version_wins() {
    // 同じ品質なら版が新しい方が残り、古い方は OlderVersion で除外される
    const Position move{5, 5};
    const std::vector<FamilyLabelInput> inputs{
        input_of(make_label("label-old", 1, TeacherQuality::T3SingleEngine, 4, move)),
        input_of(make_label("label-new", 2, TeacherQuality::T3SingleEngine, 4, move)),
    };
    const FamilyLabelMergeResult result = merge_family_labels(inputs);

    KADOKA_REQUIRE(result.kept.size() == 1);
    KADOKA_REQUIRE(result.kept[0].label_id == "label-new");
    KADOKA_REQUIRE(result.exclusions.size() == 1);
    KADOKA_REQUIRE(result.exclusions[0].reason == FamilyLabelExclusionReason::OlderVersion);
}

void test_exclusions_keep_history() {
    // 除外したラベルは全内容（昇格履歴を含む）が残り、統合で失われない
    const Position move{1, 6};
    TeacherLabel excluded = make_label("label-upgraded", 2, TeacherQuality::T3SingleEngine, 5, move);
    TeacherLabelHistoryEntry entry;
    entry.label_version = 1;
    entry.label_id = "label-root";
    entry.quality = TeacherQuality::T4OutcomeOnly;
    excluded.history.push_back(entry);
    excluded.parent_label_id = "label-root";

    const std::vector<FamilyLabelInput> inputs{
        input_of(make_label("label-strong", 1, TeacherQuality::T1StrongDeterministic, 5, move)),
        input_of(excluded),
    };
    const FamilyLabelMergeResult result = merge_family_labels(inputs);

    KADOKA_REQUIRE(result.exclusions.size() == 1);
    const TeacherLabel& kept_history = result.exclusions[0].label;
    KADOKA_REQUIRE(kept_history.label_id == "label-upgraded");
    KADOKA_REQUIRE(kept_history.history.size() == 1);
    KADOKA_REQUIRE(kept_history.history[0].label_id == "label-root");
    KADOKA_REQUIRE(kept_history.parent_label_id.has_value());

    // JSON にも除外したラベルの履歴が残る
    const std::string json = family_label_merge_to_json(result);
    KADOKA_REQUIRE(json.find("label-root") != std::string::npos);
    KADOKA_REQUIRE(json.find("kadoka.teacher_label.v1") != std::string::npos);
}

void test_different_family_is_not_merged() {
    // 同じ着手でも family_id が違えば別の局面なので統合しない
    const Position move{3, 3};
    const std::vector<FamilyLabelInput> inputs{
        input_of(make_label("label-f1", 1, TeacherQuality::T2StrongEnsemble, 1, move)),
        input_of(make_label("label-f2", 1, TeacherQuality::T2StrongEnsemble, 2, move)),
    };
    const FamilyLabelMergeResult result = merge_family_labels(inputs);

    KADOKA_REQUIRE(result.kept.size() == 2);
    KADOKA_REQUIRE(result.exclusions.empty());
    KADOKA_REQUIRE(result.group_count == 2);
}

void test_different_canonical_move_in_same_family_is_kept() {
    // 同じ family でも正準手が違う（不一致の手）は統合せず、両方残す
    const std::vector<FamilyLabelInput> inputs{
        input_of(make_label("label-x", 1, TeacherQuality::T0Exact, 8, Position{2, 3})),
        input_of(make_label("label-y", 1, TeacherQuality::T2StrongEnsemble, 8, Position{4, 4})),
    };
    const FamilyLabelMergeResult result = merge_family_labels(inputs);

    KADOKA_REQUIRE(result.kept.size() == 2);
    KADOKA_REQUIRE(result.exclusions.empty());
    KADOKA_REQUIRE(result.group_count == 2);
}

void test_labels_without_family_or_move_are_kept_unmerged() {
    // family_id が無い・着手が無いラベルは統合の対象外で、そのまま残す
    TeacherLabel no_move = make_label("label-no-move", 1, TeacherQuality::T4OutcomeOnly, 6, Position{0, 0});
    no_move.selected_move.reset();
    const std::vector<FamilyLabelInput> inputs{
        input_of(make_label("label-no-family-a", 1, TeacherQuality::T3SingleEngine, std::nullopt, Position{1, 1})),
        input_of(make_label("label-no-family-b", 1, TeacherQuality::T3SingleEngine, std::nullopt, Position{1, 1})),
        input_of(no_move),
    };
    const FamilyLabelMergeResult result = merge_family_labels(inputs);

    KADOKA_REQUIRE(result.kept.size() == 3);
    KADOKA_REQUIRE(result.exclusions.empty());
    KADOKA_REQUIRE(result.unmerged_count == 3);
    KADOKA_REQUIRE(result.group_count == 0);
}

void test_empty_input() {
    // 空入力は空の結果になり、JSON も件数0で書ける
    const FamilyLabelMergeResult result = merge_family_labels({});

    KADOKA_REQUIRE(result.kept.empty());
    KADOKA_REQUIRE(result.exclusions.empty());
    KADOKA_REQUIRE(result.group_count == 0);
    KADOKA_REQUIRE(result.unmerged_count == 0);

    const std::string json = family_label_merge_to_json(result);
    KADOKA_REQUIRE(json.find("\"input\":0") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"format\":\"kadoka.family_label_merge.v1\"") != std::string::npos);
    (void)parse_json_strict(json);
}

void test_json_is_strict_json() {
    // 統合の決定 JSON は厳密な JSON として読める
    const Position move{2, 2};
    const std::vector<FamilyLabelInput> inputs{
        input_of(make_label("label-a", 1, TeacherQuality::T1StrongDeterministic, 18446744073709551615ULL, move)),
        input_of(make_label("label-b", 1, TeacherQuality::T3SingleEngine, 18446744073709551615ULL, move)),
    };
    const std::string json = family_label_merge_to_json(merge_family_labels(inputs));
    (void)parse_json_strict(json);
    KADOKA_REQUIRE(json.find("\"reason\":\"lower_quality\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"family_id\":\"18446744073709551615\"") != std::string::npos);
}

void test_invalid_inputs_throw() {
    // 空の label_id と、同じ label_id の重複は代表を決められないので拒否する
    bool empty_rejected = false;
    try {
        (void)merge_family_labels({input_of(make_label("", 1, TeacherQuality::T0Exact, 1, Position{0, 0}))});
    } catch (const std::invalid_argument&) {
        empty_rejected = true;
    }
    KADOKA_REQUIRE(empty_rejected);

    bool duplicate_rejected = false;
    try {
        (void)merge_family_labels({
            input_of(make_label("same", 1, TeacherQuality::T0Exact, 1, Position{0, 0})),
            input_of(make_label("same", 2, TeacherQuality::T0Exact, 1, Position{0, 0})),
        });
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    KADOKA_REQUIRE(duplicate_rejected);
}

void test_reason_names() {
    KADOKA_REQUIRE(family_label_exclusion_reason_name(FamilyLabelExclusionReason::LowerQuality) == "lower_quality");
    KADOKA_REQUIRE(family_label_exclusion_reason_name(FamilyLabelExclusionReason::OlderVersion) == "older_version");
    KADOKA_REQUIRE(family_label_exclusion_reason_name(FamilyLabelExclusionReason::LargerLabelId) == "larger_label_id");
}

} // namespace

int main() {
    test_symmetric_duplicates_merge_into_one();
    test_t0_beats_newer_t2();
    test_quality_order_follows_t0_to_t4();
    test_same_quality_newer_version_wins();
    test_exclusions_keep_history();
    test_different_family_is_not_merged();
    test_different_canonical_move_in_same_family_is_kept();
    test_labels_without_family_or_move_are_kept_unmerged();
    test_empty_input();
    test_json_is_strict_json();
    test_invalid_inputs_throw();
    test_reason_names();
    return 0;
}
