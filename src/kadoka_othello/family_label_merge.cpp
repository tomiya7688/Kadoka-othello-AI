#include "kadoka_othello/family_label_merge.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "kadoka_othello/canonical_family.hpp"

namespace kadoka::othello {
namespace {

// 統合の群を表す鍵（family_id と正準形の着手位置）
using GroupKey = std::tuple<std::uint64_t, std::size_t, std::size_t>;

/*
{
  "責務": { "require_valid_label_ids": "統合の入力に、空でない・重複しない label_id だけがあるかを確かめる" },
  "引数": { "inputs": "確かめる入力" },
  "エラー": { "std::invalid_argument": "label_id が空、または同じ label_id が2件以上ある時" },
  "補足": ["代表を一意に決めるため、label_id は入力の中で一意でなければならない"]
}
*/
void require_valid_label_ids(const std::vector<FamilyLabelInput>& inputs) {
    std::set<std::string> seen;
    for (const FamilyLabelInput& input : inputs) {
        if (input.label.label_id.empty()) {
            throw std::invalid_argument("label_id must not be empty");
        }
        if (!seen.insert(input.label.label_id).second) {
            throw std::invalid_argument("duplicate label_id in family label merge: " + input.label.label_id);
        }
    }
}

/*
{
  "責務": { "is_preferred_representative": "同じ群の2件のうち、どちらが代表にふさわしいかを決める" },
  "処理": [
    "品質（T0 が最強。値が小さい方）を比べる",
    "同じなら版（大きい方）を比べる",
    "同じなら label_id（小さい方）を比べる"
  ],
  "引数": {
    "candidate": "代表の候補となるラベル",
    "current": "今の代表となっているラベル"
  },
  "戻り値": { "bool": "candidate を代表にすべき時 true" },
  "副作用": "なし",
  "補足": ["label_id は入力の中で一意なので、この比較は全順序になる"]
}
*/
bool is_preferred_representative(const TeacherLabel& candidate, const TeacherLabel& current) {
    const int candidate_quality = static_cast<int>(candidate.quality);
    const int current_quality = static_cast<int>(current.quality);
    if (candidate_quality != current_quality) {
        return candidate_quality < current_quality;
    }
    if (candidate.label_version != current.label_version) {
        return candidate.label_version > current.label_version;
    }
    return candidate.label_id < current.label_id;
}

/*
{
  "責務": { "exclusion_reason_against": "代表に負けたラベルの除外理由を決める（品質・版・label_id の順で最初に違う項目）" },
  "引数": {
    "representative": "代表のラベル",
    "excluded": "除外するラベル"
  },
  "戻り値": { "FamilyLabelExclusionReason": "除外理由" },
  "副作用": "なし"
}
*/
FamilyLabelExclusionReason exclusion_reason_against(const TeacherLabel& representative, const TeacherLabel& excluded) {
    if (static_cast<int>(representative.quality) != static_cast<int>(excluded.quality)) {
        return FamilyLabelExclusionReason::LowerQuality;
    }
    if (representative.label_version != excluded.label_version) {
        return FamilyLabelExclusionReason::OlderVersion;
    }
    return FamilyLabelExclusionReason::LargerLabelId;
}

/*
{
  "責務": { "write_json_string": "文字列を JSON の文字列リテラルとして書く" },
  "引数": { "out": "出力先", "value": "書く文字列（引用符・バックスラッシュ・制御文字はエスケープする）" }
}
*/
void write_json_string(std::ostringstream& out, std::string_view value) {
    out << '"';
    for (char ch : value) {
        switch (ch) {
            case '"': out << "\\\""; break;
            case '\\': out << "\\\\"; break;
            case '\n': out << "\\n"; break;
            case '\r': out << "\\r"; break;
            case '\t': out << "\\t"; break;
            default: out << ch; break;
        }
    }
    out << '"';
}

/*
{
  "責務": { "write_family_id": "family_id を JSON へ書く。uint64 は精度を失わないよう10進数の文字列にし、無ければ null" },
  "引数": { "out": "出力先", "family_id": "書く family_id" }
}
*/
void write_family_id(std::ostringstream& out, const std::optional<std::uint64_t>& family_id) {
    if (family_id) out << '"' << *family_id << '"';
    else out << "null";
}

} // namespace

std::string_view family_label_exclusion_reason_name(FamilyLabelExclusionReason reason) noexcept {
    switch (reason) {
    case FamilyLabelExclusionReason::LowerQuality: return "lower_quality";
    case FamilyLabelExclusionReason::OlderVersion: return "older_version";
    case FamilyLabelExclusionReason::LargerLabelId: return "larger_label_id";
    }
    return "unknown";
}

FamilyLabelMergeResult merge_family_labels(const std::vector<FamilyLabelInput>& inputs) {
    require_valid_label_ids(inputs);

    // 統合の対象（family_id と着手が揃う）ラベルだけ、(family_id, 正準手) の鍵を作る
    std::vector<std::optional<GroupKey>> keys(inputs.size());
    std::vector<Position> canonical_moves(inputs.size());
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        const TeacherLabel& label = inputs[i].label;
        if (!label.family_id || !label.selected_move) continue;
        canonical_moves[i] = map_move_to_canonical(inputs[i].transform_from_raw, *label.selected_move, label.board_size);
        keys[i] = GroupKey{*label.family_id, canonical_moves[i].row, canonical_moves[i].col};
    }

    // 群ごとに代表（入力の添字）を選ぶ
    std::map<GroupKey, std::size_t> representative_of;
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        if (!keys[i]) continue;
        auto [it, inserted] = representative_of.emplace(*keys[i], i);
        if (!inserted && is_preferred_representative(inputs[i].label, inputs[it->second].label)) {
            it->second = i;
        }
    }

    // 入力と同じ順に、残す・除外するを振り分ける
    FamilyLabelMergeResult result;
    result.group_count = representative_of.size();
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        if (!keys[i]) {
            result.kept.push_back(inputs[i].label);
            ++result.unmerged_count;
            continue;
        }
        const std::size_t rep_index = representative_of.at(*keys[i]);
        if (rep_index == i) {
            result.kept.push_back(inputs[i].label);
            continue;
        }
        const TeacherLabel& representative = inputs[rep_index].label;
        FamilyLabelExclusion exclusion;
        exclusion.label = inputs[i].label;
        exclusion.canonical_move = canonical_moves[i];
        exclusion.representative_label_id = representative.label_id;
        exclusion.reason = exclusion_reason_against(representative, inputs[i].label);
        result.exclusions.push_back(std::move(exclusion));
    }
    return result;
}

std::string family_label_merge_to_json(const FamilyLabelMergeResult& result) {
    std::ostringstream out;
    out << "{\"format\":\"" << kFamilyLabelMergeFormat << "\"";
    out << ",\"counts\":{\"input\":" << (result.kept.size() + result.exclusions.size())
        << ",\"kept\":" << result.kept.size()
        << ",\"excluded\":" << result.exclusions.size()
        << ",\"groups\":" << result.group_count
        << ",\"unmerged\":" << result.unmerged_count << "}";

    out << ",\"kept\":[";
    for (std::size_t i = 0; i < result.kept.size(); ++i) {
        const TeacherLabel& label = result.kept[i];
        if (i > 0) out << ',';
        out << "{\"label_id\":";
        write_json_string(out, label.label_id);
        out << ",\"family_id\":";
        write_family_id(out, label.family_id);
        out << ",\"teacher_quality\":\"" << teacher_quality_name(label.quality) << "\""
            << ",\"label_version\":" << label.label_version << "}";
    }
    out << "]";

    // 除外したラベルは全内容を入れ、統合の前の情報（昇格履歴を含む）を失わないようにする
    out << ",\"exclusions\":[";
    for (std::size_t i = 0; i < result.exclusions.size(); ++i) {
        const FamilyLabelExclusion& exclusion = result.exclusions[i];
        if (i > 0) out << ',';
        out << "{\"reason\":\"" << family_label_exclusion_reason_name(exclusion.reason) << "\""
            << ",\"representative_label_id\":";
        write_json_string(out, exclusion.representative_label_id);
        out << ",\"family_id\":";
        write_family_id(out, exclusion.label.family_id);
        out << ",\"canonical_move\":{\"row\":" << exclusion.canonical_move.row
            << ",\"col\":" << exclusion.canonical_move.col << '}';
        out << ",\"label\":" << teacher_label_to_json(exclusion.label) << "}";
    }
    out << "]}";
    return out.str();
}

} // namespace kadoka::othello
