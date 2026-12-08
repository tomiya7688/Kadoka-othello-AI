#include "kadoka_othello/teacher_label.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/canonical_family.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/position_identity.hpp"

namespace kadoka::othello {
namespace {

// 同値とみなす許容差。石差は整数、評価値は平均の丸め誤差だけを吸収する
constexpr double kTieTolerance = 1e-9;

/*
{
  "責務": { "Accumulator": "1手ぶんの評価元ごとの値を、集約前に一時保持する" },
  "フィールド": {
    "move": "対象の手",
    "source_count": "この手を含む評価元の数（同じ評価元の重複は1件）",
    "values": "採用した評価値",
    "qs": "採用した Q 値",
    "policies": "採用した方策値（0以上の有限値）"
  }
}
*/
struct Accumulator {
    Position move{};
    std::size_t source_count{};
    std::vector<double> values;
    std::vector<double> qs;
    std::vector<double> policies;
};

/*
{
  "責務": { "same_scale": "2つの評価値が同じ意味・視点・尺度か判定する" },
  "引数": { "lhs": "比較元", "rhs": "比較先" },
  "戻り値": { "bool": "意味・視点・尺度がすべて同じなら true" }
}
*/
bool same_scale(const ScoreValue& lhs, const ScoreValue& rhs) {
    return lhs.semantic == rhs.semantic &&
           lhs.perspective == rhs.perspective &&
           lhs.scale_id == rhs.scale_id;
}

/*
{
  "責務": { "find_or_add_accumulator": "手に対応する集約先を探し、無ければ作る" },
  "引数": { "accumulators": "集約先の一覧", "move": "探す手" },
  "戻り値": { "Accumulator&": "手に対応する集約先" }
}
*/
Accumulator& find_or_add_accumulator(
    std::vector<Accumulator>& accumulators,
    Position move) {
    for (auto& accumulator : accumulators) {
        if (accumulator.move == move) return accumulator;
    }
    accumulators.push_back(Accumulator{});
    accumulators.back().move = move;
    return accumulators.back();
}

/*
{
  "責務": { "mean_of": "値の平均を返す" },
  "引数": { "values": "平均を取る値（空でないこと）" },
  "戻り値": { "double": "算術平均" }
}
*/
double mean_of(const std::vector<double>& values) {
    double sum = 0.0;
    for (double value : values) sum += value;
    return sum / static_cast<double>(values.size());
}

/*
{
  "責務": { "population_stddev_of": "母集団の標準偏差を返す（評価元間の不一致の大きさ）" },
  "引数": { "values": "標準偏差を取る値（2件以上であること）" },
  "戻り値": { "double": "母集団標準偏差" }
}
*/
double population_stddev_of(const std::vector<double>& values) {
    const double mean = mean_of(values);
    double squared = 0.0;
    for (double value : values) {
        const double diff = value - mean;
        squared += diff * diff;
    }
    return std::sqrt(squared / static_cast<double>(values.size()));
}

/*
{
  "責務": { "write_optional_double": "任意の数値を JSON へ書き出す（無ければ null）" },
  "引数": { "out": "出力先", "value": "書き出す値" }
}
*/
void write_optional_double(
    std::ostringstream& out,
    const std::optional<double>& value) {
    if (value) out << std::setprecision(17) << *value;
    else out << "null";
}

/*
{
  "責務": { "write_position": "手を JSON のオブジェクトへ書き出す" },
  "引数": { "out": "出力先", "move": "書き出す手" }
}
*/
void write_position(std::ostringstream& out, Position move) {
    out << "{\"row\":" << move.row << ",\"col\":" << move.col << '}';
}

/*
{
  "責務": { "write_optional_position": "任意の手を JSON へ書き出す（無ければ null）" },
  "引数": { "out": "出力先", "move": "書き出す手" }
}
*/
void write_optional_position(
    std::ostringstream& out,
    const std::optional<Position>& move) {
    if (move) write_position(out, *move);
    else out << "null";
}

/*
{
  "責務": { "escape_json_text": "文字列を JSON の文字列として安全な形へエスケープする" },
  "引数": { "value": "エスケープする文字列" },
  "戻り値": { "string": "前後の引用符を含まない、エスケープ済みの文字列" }
}
*/
std::string escape_json_text(std::string_view value) {
    std::string escaped;
    for (char ch : value) {
        switch (ch) {
            case '"': escaped += "\\\""; break;
            case '\\': escaped += "\\\\"; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default: escaped += ch; break;
        }
    }
    return escaped;
}

/*
{
  "責務": { "derive_candidates": "評価元の候補から手ごとの集約値・最善値・regret・rank・方策目標を作り、ラベルへ入れる" },
  "引数": {
    "label": "作成中のラベル。候補・最善値・最善手・excluded_value_count を書き込む",
    "sources": "評価元ごとの候補一覧。同じ評価元の同じ手は1件として数える",
    "preferred_move": "代表手の候補。最善値の同点集合に含まれる時だけ代表手にする。無ければ同点集合の先頭"
  },
  "処理": [
    "尺度は最初に見つかった有限の評価値に合わせ、合わない値は除外して数える",
    "手ごとに評価元の平均・標準偏差・Q・方策を取り、方策は合計1に正規化する",
    "最善値と同点の手を残し、regret と rank を派生する"
  ],
  "副作用": "label の候補・excluded_value_count・best_value・teacher_best_set・selected_move を書き換える"
}
*/
void derive_candidates(
    TeacherLabel& label,
    const std::vector<const std::vector<RelabelCandidateEvaluation>*>& sources,
    std::optional<Position> preferred_move) {
    // 採用する値の尺度は、最初に見つかった有限の評価値に合わせる
    std::optional<ScoreValue> reference;
    for (const auto* source : sources) {
        for (const auto& candidate : *source) {
            if (candidate.value && std::isfinite(candidate.value->value)) {
                reference = candidate.value;
                break;
            }
        }
        if (reference) break;
    }

    std::vector<Accumulator> accumulators;
    for (const auto* source : sources) {
        std::vector<Position> seen_in_source;
        for (const auto& candidate : *source) {
            if (std::find(seen_in_source.begin(), seen_in_source.end(),
                          candidate.move) != seen_in_source.end()) {
                continue;
            }
            seen_in_source.push_back(candidate.move);

            Accumulator& accumulator =
                find_or_add_accumulator(accumulators, candidate.move);
            ++accumulator.source_count;

            if (candidate.value) {
                if (reference &&
                    std::isfinite(candidate.value->value) &&
                    same_scale(*candidate.value, *reference)) {
                    accumulator.values.push_back(candidate.value->value);
                } else {
                    ++label.excluded_value_count;
                }
            }
            if (candidate.q && std::isfinite(*candidate.q)) {
                accumulator.qs.push_back(*candidate.q);
            }
            if (candidate.policy &&
                std::isfinite(*candidate.policy) &&
                *candidate.policy >= 0.0) {
                accumulator.policies.push_back(*candidate.policy);
            }
        }
    }

    for (const auto& accumulator : accumulators) {
        TeacherLabelCandidate candidate;
        candidate.move = accumulator.move;
        candidate.engine_count = accumulator.source_count;
        if (!accumulator.values.empty()) {
            candidate.value = mean_of(accumulator.values);
        }
        if (accumulator.values.size() >= 2) {
            candidate.value_stddev = population_stddev_of(accumulator.values);
        }
        if (!accumulator.qs.empty()) {
            candidate.q = mean_of(accumulator.qs);
        }
        if (!accumulator.policies.empty()) {
            candidate.policy_target = mean_of(accumulator.policies);
        }
        label.candidates.push_back(candidate);
    }

    // 方策は候補の中で合計1に正規化する。合計が0なら目標を作らない
    double policy_sum = 0.0;
    for (const auto& candidate : label.candidates) {
        if (candidate.policy_target) policy_sum += *candidate.policy_target;
    }
    for (auto& candidate : label.candidates) {
        if (candidate.policy_target && policy_sum > 0.0) {
            candidate.policy_target = *candidate.policy_target / policy_sum;
        } else {
            candidate.policy_target.reset();
        }
    }

    // 最善値と同点の手を全部残し、regret と rank を派生する
    std::optional<double> best;
    for (const auto& candidate : label.candidates) {
        if (candidate.value && (!best || *candidate.value > *best)) {
            best = candidate.value;
        }
    }
    if (best && reference) {
        for (const auto& candidate : label.candidates) {
            if (candidate.value &&
                std::abs(*candidate.value - *best) <= kTieTolerance) {
                label.teacher_best_set.push_back(candidate.move);
            }
        }
        ScoreValue best_value = *reference;
        best_value.value = *best;
        label.best_value = best_value;

        // 代表手の候補（exact の最善手・T1 の最善手）が同点集合に含まれるなら、それを採用する
        if (preferred_move &&
            std::find(label.teacher_best_set.begin(),
                      label.teacher_best_set.end(),
                      *preferred_move) !=
                label.teacher_best_set.end()) {
            label.selected_move = preferred_move;
        } else if (!label.teacher_best_set.empty()) {
            label.selected_move = label.teacher_best_set.front();
        }

        for (auto& candidate : label.candidates) {
            if (!candidate.value) continue;
            candidate.regret = *best - *candidate.value;
            std::size_t greater = 0;
            for (const auto& other : label.candidates) {
                if (other.value &&
                    *other.value > *candidate.value + kTieTolerance) {
                    ++greater;
                }
            }
            candidate.rank = greater + 1;
        }
    }

}

/*
{
  "責務": { "write_strong_search": "T1 の要約を JSON へ書き出す（無ければ null）。ノード数は精度を失わないよう10進数の文字列で書く" },
  "引数": { "out": "出力先", "summary": "書き出す要約" }
}
*/
void write_strong_search(
    std::ostringstream& out,
    const std::optional<StrongSearchSummary>& summary) {
    if (!summary) {
        out << "null";
        return;
    }
    out << "{\"completed_depth\":" << summary->completed_depth
        << ",\"best_move\":";
    write_position(out, summary->best_move);
    out << ",\"pv\":[";
    for (std::size_t i = 0; i < summary->pv.size(); ++i) {
        if (i > 0) out << ',';
        write_position(out, summary->pv[i]);
    }
    out << "],\"nodes\":\"" << summary->nodes << "\""
        << ",\"stable_depth_count\":" << summary->stable_depth_count
        << ",\"score_gap\":";
    write_optional_double(out, summary->score_gap);
    out << ",\"best_lower_bound\":";
    write_optional_double(out, summary->best_lower_bound);
    out << ",\"best_upper_bound\":";
    write_optional_double(out, summary->best_upper_bound);
    out << '}';
}

}  // namespace

std::string_view teacher_quality_name(TeacherQuality quality) noexcept {
    switch (quality) {
        case TeacherQuality::T0Exact: return "T0_exact";
        case TeacherQuality::T1StrongDeterministic: return "T1_strong_deterministic";
        case TeacherQuality::T2StrongEnsemble: return "T2_strong_ensemble";
        case TeacherQuality::T3SingleEngine: return "T3_single_engine";
        case TeacherQuality::T4OutcomeOnly: return "T4_outcome_only";
    }
    return "unknown";
}

std::uint64_t teacher_label_family_id(
    const Board& board,
    Player side_to_move,
    RulesetIdentity rules) {
    // 盤面・手番・規則から正準形を作り、その family_id を使う（手数・履歴は含まない）
    return make_canonical_family(make_position_identity(board, side_to_move, rules)).family_id;
}

TeacherLabel with_canonical_position(TeacherLabel label, const CanonicalFamily& family) {
    // 既に別の family_id が付いたラベルへ別の正準形を混ぜると、系譜が壊れるため拒否する
    if (label.family_id && *label.family_id != family.family_id) {
        throw std::invalid_argument("教師ラベルの family_id と正準形の family_id が違います");
    }
    label.family_id = family.family_id;
    label.canonical_transform = family.transform_from_raw;
    if (label.selected_move) {
        label.canonical_move = map_move_to_canonical(
            family.transform_from_raw, *label.selected_move, label.board_size);
    } else {
        label.canonical_move.reset();
    }
    return label;
}

TeacherLabel build_teacher_label(
    const RelabelRecord& record,
    std::string label_id,
    std::optional<std::uint64_t> family_id) {
    if (label_id.empty()) {
        throw std::invalid_argument("teacher label の label_id は空にできません");
    }

    TeacherLabel label;
    label.label_id = std::move(label_id);
    label.game_id = record.game_id;
    label.ply = record.ply;
    label.board_size = record.board_size;
    label.family_id = family_id;

    // 評価元。T0 は完全読み、T2/T3 は合法なエンジン結果だけを使う
    std::vector<const std::vector<RelabelCandidateEvaluation>*> sources;
    if (record.exact.completed && !record.exact.candidates.empty()) {
        label.quality = TeacherQuality::T0Exact;
        label.exact = true;
        label.final_disc_difference = record.exact.final_disc_difference;
        sources.push_back(&record.exact.candidates);
    } else {
        std::size_t legal_engine_count = 0;
        for (const auto& engine : record.engines) {
            // 不正な提案の結果は合意の票にしない
            if (!engine.selected_move_legal) continue;
            ++legal_engine_count;
            sources.push_back(&engine.candidates);
        }
        if (legal_engine_count >= 2) {
            label.quality = TeacherQuality::T2StrongEnsemble;
        } else if (legal_engine_count == 1) {
            label.quality = TeacherQuality::T3SingleEngine;
        } else {
            label.quality = TeacherQuality::T4OutcomeOnly;
        }
    }

    // 代表手は T0 のときだけ exact の最善手を優先する。それ以外は同点集合の先頭
    std::optional<Position> preferred;
    if (label.exact) preferred = record.exact.selected_move;
    derive_candidates(label, sources, preferred);
    return label;
}

StrongSearchJudgement judge_strong_search(const StrongSearchRecord& search) {
    StrongSearchJudgement judgement;
    // 不採用の理由を返す。要約は採用時だけ残す
    auto reject = [&judgement](StrongSearchVerdict verdict) {
        judgement.verdict = verdict;
        judgement.summary.reset();
        return judgement;
    };

    if (search.depths.empty()) return reject(StrongSearchVerdict::NoDepth);
    for (std::size_t index = 0; index < search.depths.size(); ++index) {
        if (search.depths[index].depth != index + 1) {
            return reject(StrongSearchVerdict::DepthNotContiguous);
        }
    }
    const StrongSearchDepthEntry& last = search.depths.back();
    if (last.depth < kT1MinCompletedDepth) {
        return reject(StrongSearchVerdict::DepthTooShallow);
    }

    // 安定深さ数: 末尾から、最善手が最終と同じ深さの連続数
    std::uint32_t stable_depth_count = 0;
    for (auto it = search.depths.rbegin();
         it != search.depths.rend() && it->best_move == last.best_move;
         ++it) {
        ++stable_depth_count;
    }
    if (stable_depth_count < kT1MinStableDepthCount) {
        return reject(StrongSearchVerdict::BestMoveUnstable);
    }

    if (last.pv.empty() || last.pv.front() != last.best_move) {
        return reject(StrongSearchVerdict::PvInvalid);
    }
    if (!last.nodes) return reject(StrongSearchVerdict::NodesMissing);

    // 根の値: 全候補が有限・境界あり・境界内・尺度が同じ・手が重複しない
    if (search.root_values.empty()) {
        return reject(StrongSearchVerdict::RootValuesIncomplete);
    }
    const ScoreValue& reference = search.root_values.front().value;
    const StrongSearchRootValue* best_root = nullptr;
    double max_value = 0.0;
    for (std::size_t index = 0; index < search.root_values.size(); ++index) {
        const StrongSearchRootValue& root = search.root_values[index];
        if (!std::isfinite(root.value.value) ||
            !root.lower_bound || !root.upper_bound ||
            !std::isfinite(*root.lower_bound) || !std::isfinite(*root.upper_bound) ||
            *root.lower_bound > root.value.value + kTieTolerance ||
            root.value.value > *root.upper_bound + kTieTolerance ||
            !same_scale(root.value, reference)) {
            return reject(StrongSearchVerdict::RootValuesIncomplete);
        }
        for (std::size_t other = 0; other < index; ++other) {
            if (search.root_values[other].move == root.move) {
                return reject(StrongSearchVerdict::RootValuesIncomplete);
            }
        }
        if (index == 0 || root.value.value > max_value) {
            max_value = root.value.value;
        }
        if (root.move == last.best_move) best_root = &root;
    }
    // 最善手は根の値の最大（同点は可）でなければならない
    if (best_root == nullptr || best_root->value.value < max_value - kTieTolerance) {
        return reject(StrongSearchVerdict::RootValuesIncomplete);
    }

    // score gap: 最善手と、別の手の最大値との差（別の手が無ければ空）
    std::optional<double> score_gap;
    for (const auto& root : search.root_values) {
        if (root.move == last.best_move) continue;
        const double gap = best_root->value.value - root.value.value;
        if (!score_gap || gap < *score_gap) score_gap = gap;
    }

    StrongSearchSummary summary;
    summary.completed_depth = last.depth;
    summary.best_move = last.best_move;
    summary.pv = last.pv;
    summary.nodes = *last.nodes;
    summary.stable_depth_count = stable_depth_count;
    summary.score_gap = score_gap;
    summary.best_lower_bound = *best_root->lower_bound;
    summary.best_upper_bound = *best_root->upper_bound;

    judgement.verdict = StrongSearchVerdict::Accepted;
    judgement.summary = std::move(summary);
    return judgement;
}

TeacherLabel build_strong_teacher_label(
    const RelabelRecord& record,
    const StrongSearchRecord& search,
    std::string label_id,
    std::optional<std::uint64_t> family_id) {
    if (label_id.empty()) {
        throw std::invalid_argument("teacher label の label_id は空にできません");
    }

    // 完全読みが完了していれば T0 を優先し、T1 の判定はしない
    if (record.exact.completed && !record.exact.candidates.empty()) {
        return build_teacher_label(record, std::move(label_id), family_id);
    }

    const StrongSearchJudgement judgement = judge_strong_search(search);
    if (judgement.verdict != StrongSearchVerdict::Accepted || !judgement.summary) {
        return build_teacher_label(record, std::move(label_id), family_id);
    }

    TeacherLabel label;
    label.label_id = std::move(label_id);
    label.game_id = record.game_id;
    label.ply = record.ply;
    label.board_size = record.board_size;
    label.family_id = family_id;
    label.quality = TeacherQuality::T1StrongDeterministic;
    label.exact = false;
    label.strong_search = judgement.summary;

    // T1 の候補は最終深さの根の値だけから作る。エンジン結果は使わない
    std::vector<RelabelCandidateEvaluation> candidates;
    candidates.reserve(search.root_values.size());
    for (const auto& root : search.root_values) {
        RelabelCandidateEvaluation candidate;
        candidate.move = root.move;
        candidate.value = root.value;
        candidates.push_back(std::move(candidate));
    }
    const std::vector<const std::vector<RelabelCandidateEvaluation>*> sources{&candidates};
    derive_candidates(label, sources, judgement.summary->best_move);
    return label;
}

TeacherLabel upgrade_teacher_label(
    const TeacherLabel& parent,
    TeacherLabel stronger,
    std::string label_id) {
    if (label_id.empty()) {
        throw std::invalid_argument("昇格後の label_id は空にできません");
    }
    if (static_cast<int>(stronger.quality) >=
        static_cast<int>(parent.quality)) {
        throw std::invalid_argument(
            "教師ラベルは親より強い品質へだけ昇格できます");
    }
    if (stronger.game_id != parent.game_id ||
        stronger.ply != parent.ply ||
        stronger.board_size != parent.board_size) {
        throw std::invalid_argument(
            "昇格先は親と同じ局面（game_id・ply・board_size）である必要があります");
    }
    if (parent.family_id && stronger.family_id &&
        *parent.family_id != *stronger.family_id) {
        throw std::invalid_argument(
            "昇格先の family_id は親と同じである必要があります");
    }

    TeacherLabel next = std::move(stronger);
    next.label_id = std::move(label_id);
    next.label_version = parent.label_version + 1;
    next.parent_label_id = parent.label_id;
    if (!next.family_id) next.family_id = parent.family_id;
    // 同じ family なら同じ局面の変換なので、親の変換を引き継ぎ正準手は昇格先の着手から作り直す
    if (!next.canonical_transform && parent.canonical_transform &&
        parent.family_id && next.family_id == parent.family_id) {
        next.canonical_transform = parent.canonical_transform;
        next.canonical_move = next.selected_move
            ? std::optional<Position>(map_move_to_canonical(
                  *next.canonical_transform, *next.selected_move, next.board_size))
            : std::nullopt;
    }
    next.history = parent.history;
    next.history.push_back(TeacherLabelHistoryEntry{
        parent.label_version,
        parent.label_id,
        parent.quality,
        parent.exact,
        parent.selected_move,
    });
    return next;
}

std::string teacher_label_to_json(const TeacherLabel& label) {
    std::ostringstream out;
    out << "{\"format\":\"" << kTeacherLabelFormat << "\""
        << ",\"label_id\":\"" << escape_json_text(label.label_id) << "\""
        << ",\"label_version\":" << label.label_version
        << ",\"parent_label_id\":";
    if (label.parent_label_id) {
        out << "\"" << escape_json_text(*label.parent_label_id) << "\"";
    } else {
        out << "null";
    }
    out << ",\"game_id\":\"" << escape_json_text(label.game_id) << "\""
        << ",\"ply\":" << label.ply
        << ",\"board_size\":" << label.board_size
        << ",\"family_id\":";
    // uint64 は number にすると精度を失うため、10進数の文字列で書く
    if (label.family_id) out << "\"" << *label.family_id << "\"";
    else out << "null";
    // 対称変換は識別子の文字列で書き、正準手は元の手と同じ形のオブジェクトで書く
    out << ",\"canonical_transform\":";
    if (label.canonical_transform) out << "\"" << board_symmetry_name(*label.canonical_transform) << "\"";
    else out << "null";
    out << ",\"canonical_move\":";
    write_optional_position(out, label.canonical_move);
    out << ",\"teacher_quality\":\"" << teacher_quality_name(label.quality) << "\""
        << ",\"exact\":" << (label.exact ? "true" : "false")
        << ",\"selected_move\":";
    write_optional_position(out, label.selected_move);
    out << ",\"teacher_best_set\":[";
    for (std::size_t i = 0; i < label.teacher_best_set.size(); ++i) {
        if (i > 0) out << ',';
        write_position(out, label.teacher_best_set[i]);
    }
    out << "],\"best_value\":";
    if (label.best_value) {
        out << "{\"value\":" << std::setprecision(17) << label.best_value->value
            << ",\"semantic\":\"" << to_string(label.best_value->semantic) << "\""
            << ",\"perspective\":\"" << to_string(label.best_value->perspective) << "\""
            << ",\"certainty\":\"" << to_string(label.best_value->certainty) << "\""
            << ",\"scale_id\":\"" << escape_json_text(label.best_value->scale_id) << "\"}";
    } else {
        out << "null";
    }
    out << ",\"final_disc_difference\":";
    if (label.final_disc_difference) out << *label.final_disc_difference;
    else out << "null";
    out << ",\"excluded_value_count\":" << label.excluded_value_count
        << ",\"strong_search\":";
    write_strong_search(out, label.strong_search);
    out << ",\"candidates\":[";
    for (std::size_t i = 0; i < label.candidates.size(); ++i) {
        const auto& candidate = label.candidates[i];
        if (i > 0) out << ',';
        out << "{\"move\":";
        write_position(out, candidate.move);
        out << ",\"engine_count\":" << candidate.engine_count
            << ",\"value\":";
        write_optional_double(out, candidate.value);
        out << ",\"value_stddev\":";
        write_optional_double(out, candidate.value_stddev);
        out << ",\"q\":";
        write_optional_double(out, candidate.q);
        out << ",\"regret\":";
        write_optional_double(out, candidate.regret);
        out << ",\"policy_target\":";
        write_optional_double(out, candidate.policy_target);
        out << ",\"rank\":";
        if (candidate.rank) out << *candidate.rank;
        else out << "null";
        out << '}';
    }
    out << "],\"history\":[";
    for (std::size_t i = 0; i < label.history.size(); ++i) {
        const auto& entry = label.history[i];
        if (i > 0) out << ',';
        out << "{\"label_version\":" << entry.label_version
            << ",\"label_id\":\"" << escape_json_text(entry.label_id) << "\""
            << ",\"teacher_quality\":\"" << teacher_quality_name(entry.quality) << "\""
            << ",\"exact\":" << (entry.exact ? "true" : "false")
            << ",\"selected_move\":";
        write_optional_position(out, entry.selected_move);
        out << '}';
    }
    out << "]}";
    return out.str();
}

namespace {

/*
{
  "責務": { "read_field": "JSON オブジェクトの必須の項目を、期待する型で取り出す" },
  "引数": { "object": "読む対象", "key": "項目名", "kind": "期待する型" },
  "戻り値": { "JsonValue": "項目の値への参照" },
  "エラー": { "std::invalid_argument": "項目が無い、または型が違う時" }
}
*/
const JsonValue& read_field(const JsonValue& object, std::string_view key, JsonValue::Kind kind) {
    const JsonValue* value = object.find(key);
    if (value == nullptr || value->kind != kind) {
        throw std::invalid_argument("teacher label JSON の項目が不正です: " + std::string(key));
    }
    return *value;
}

/*
{
  "責務": { "read_optional_field": "JSON オブジェクトの任意の項目を取り出す。無い・null は空として扱う" },
  "引数": { "object": "読む対象", "key": "項目名", "kind": "期待する型（null 以外）" },
  "戻り値": { "JsonValue*": "項目の値。無い・null の時は nullptr" },
  "エラー": { "std::invalid_argument": "項目があって null でもなく、型が違う時" }
}
*/
const JsonValue* read_optional_field(const JsonValue& object, std::string_view key, JsonValue::Kind kind) {
    const JsonValue* value = object.find(key);
    if (value == nullptr || value->kind == JsonValue::Kind::Null) return nullptr;
    if (value->kind != kind) {
        throw std::invalid_argument("teacher label JSON の項目が不正です: " + std::string(key));
    }
    return value;
}

/*
{
  "責務": { "read_integral": "JSON の数値が範囲内の整数であることを確かめて返す" },
  "引数": {
    "value": "数値の JSON 値",
    "key": "項目名（エラー表示用）",
    "min": "許す最小値",
    "max": "許す最大値"
  },
  "戻り値": { "double": "整数の値（浮動小数点で保持）" },
  "エラー": { "std::invalid_argument": "小数・範囲外の時" }
}
*/
double read_integral(const JsonValue& value, std::string_view key, double min, double max) {
    if (!std::isfinite(value.number) || std::floor(value.number) != value.number ||
        value.number < min || value.number > max) {
        throw std::invalid_argument("teacher label JSON の整数の項目が不正です: " + std::string(key));
    }
    return value.number;
}

/*
{
  "責務": { "read_size": "非負の整数の項目を std::size_t で読む" },
  "引数": { "value": "数値の JSON 値", "key": "項目名" },
  "戻り値": { "size_t": "読んだ値" },
  "エラー": { "std::invalid_argument": "負・小数・2^53 を超える時" }
}
*/
std::size_t read_size(const JsonValue& value, std::string_view key) {
    constexpr double kMaxExactInteger = 9007199254740992.0;  // 2^53
    return static_cast<std::size_t>(read_integral(value, key, 0.0, kMaxExactInteger));
}

/*
{
  "責務": { "read_int": "符号付きの整数の項目を int で読む" },
  "引数": { "value": "数値の JSON 値", "key": "項目名" },
  "戻り値": { "int": "読んだ値" },
  "エラー": { "std::invalid_argument": "小数、または int の範囲外の時" }
}
*/
int read_int(const JsonValue& value, std::string_view key) {
    return static_cast<int>(read_integral(
        value, key,
        static_cast<double>(std::numeric_limits<int>::min()),
        static_cast<double>(std::numeric_limits<int>::max())));
}

/*
{
  "責務": { "read_finite_double": "有限の数値の項目を読む（NaN・無限大は拒否する）" },
  "引数": { "value": "数値の JSON 値", "key": "項目名" },
  "戻り値": { "double": "読んだ値" },
  "エラー": { "std::invalid_argument": "有限でない時" }
}
*/
double read_finite_double(const JsonValue& value, std::string_view key) {
    if (!std::isfinite(value.number)) {
        throw std::invalid_argument("teacher label JSON の数値が有限ではありません: " + std::string(key));
    }
    return value.number;
}

/*
{
  "責務": { "read_optional_double": "任意の有限の数値を読む。無い・null は空" },
  "引数": { "object": "読む対象", "key": "項目名" },
  "戻り値": { "optional<double>": "読んだ値。無ければ空" },
  "エラー": { "std::invalid_argument": "型が違う、または有限でない時" }
}
*/
std::optional<double> read_optional_double(const JsonValue& object, std::string_view key) {
    const JsonValue* value = read_optional_field(object, key, JsonValue::Kind::Number);
    if (value == nullptr) return std::nullopt;
    return read_finite_double(*value, key);
}

/*
{
  "責務": { "read_position": "手を表す JSON オブジェクト（row・col）を読む" },
  "引数": { "value": "手の JSON 値" },
  "戻り値": { "Position": "読んだ手" },
  "エラー": { "std::invalid_argument": "オブジェクトでない、または row・col が不正な時" }
}
*/
Position read_position(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("teacher label JSON の手はオブジェクトである必要があります");
    }
    const std::size_t row = read_size(read_field(value, "row", JsonValue::Kind::Number), "row");
    const std::size_t col = read_size(read_field(value, "col", JsonValue::Kind::Number), "col");
    return Position{row, col};
}

/*
{
  "責務": { "read_quality": "teacher_quality の文字列を TeacherQuality へ戻す" },
  "引数": { "value": "品質の JSON 文字列" },
  "戻り値": { "TeacherQuality": "対応する品質" },
  "エラー": { "std::invalid_argument": "既知の品質名でない時" }
}
*/
TeacherQuality read_quality(const JsonValue& value) {
    for (int index = 0; index <= 4; ++index) {
        const auto quality = static_cast<TeacherQuality>(index);
        if (value.string == teacher_quality_name(quality)) return quality;
    }
    throw std::invalid_argument("teacher label JSON の teacher_quality が不正です: " + value.string);
}

/*
{
  "責務": { "read_family_id": "family_id を読む。無い・null は空（旧形式・不明）、文字列は10進数として読む" },
  "引数": { "object": "ラベルの JSON オブジェクト" },
  "戻り値": { "optional<uint64_t>": "読んだ family_id。無ければ空" },
  "エラー": { "std::invalid_argument": "数字だけでない、空、uint64 の範囲を超える、または数値で書かれている時" },
  "補足": ["数値で書かれた family_id は精度を失うため拒否する"]
}
*/
std::uint64_t parse_decimal_uint64(std::string_view text, std::string_view key) {
    if (text.empty()) {
        throw std::invalid_argument("teacher label JSON の " + std::string(key) + " が空です");
    }
    std::uint64_t result = 0;
    const std::uint64_t max = std::numeric_limits<std::uint64_t>::max();
    for (char ch : text) {
        if (ch < '0' || ch > '9') {
            throw std::invalid_argument("teacher label JSON の " + std::string(key) + " は10進数である必要があります");
        }
        const auto digit = static_cast<std::uint64_t>(ch - '0');
        if (result > (max - digit) / 10) {
            throw std::invalid_argument("teacher label JSON の " + std::string(key) + " が uint64 の範囲を超えています");
        }
        result = result * 10 + digit;
    }
    return result;
}
/*
{
  "責務": { "read_family_id": "family_id を読む。無い・null は空（旧形式・不明）、文字列は10進数として読む" },
  "引数": { "object": "ラベルの JSON オブジェクト" },
  "戻り値": { "optional<uint64_t>": "読んだ family_id。無ければ空" },
  "エラー": { "std::invalid_argument": "数字だけでない、空、uint64 の範囲を超える、または数値で書かれている時" },
  "補足": ["数値で書かれた family_id は精度を失うため拒否する"]
}
*/
std::optional<std::uint64_t> read_family_id(const JsonValue& object) {
    const JsonValue* value = read_optional_field(object, "family_id", JsonValue::Kind::String);
    if (value == nullptr) return std::nullopt;
    return parse_decimal_uint64(value->string, "family_id");
}
/*
{
  "責務": { "read_uint32": "範囲内の非負の整数の項目を uint32 で読む" },
  "引数": { "value": "数値の JSON 値", "key": "項目名" },
  "戻り値": { "uint32_t": "読んだ値" },
  "エラー": { "std::invalid_argument": "小数・負・uint32 の範囲外の時" }
}
*/
std::uint32_t read_uint32(const JsonValue& value, std::string_view key) {
    return static_cast<std::uint32_t>(read_integral(
        value, key, 0.0, static_cast<double>(std::numeric_limits<std::uint32_t>::max())));
}

/*
{
  "責務": { "read_candidate": "candidates の1要素（手ごとの集約値）を読む" },
  "引数": { "object": "候補の JSON オブジェクト" },
  "戻り値": { "TeacherLabelCandidate": "読んだ候補" },
  "エラー": { "std::invalid_argument": "項目の型や範囲が不正な時" }
}
*/
TeacherLabelCandidate read_candidate(const JsonValue& object) {
    TeacherLabelCandidate candidate;
    candidate.move = read_position(read_field(object, "move", JsonValue::Kind::Object));
    candidate.engine_count = read_size(read_field(object, "engine_count", JsonValue::Kind::Number), "engine_count");
    candidate.value = read_optional_double(object, "value");
    candidate.value_stddev = read_optional_double(object, "value_stddev");
    candidate.q = read_optional_double(object, "q");
    candidate.regret = read_optional_double(object, "regret");
    candidate.policy_target = read_optional_double(object, "policy_target");
    if (const JsonValue* rank = read_optional_field(object, "rank", JsonValue::Kind::Number)) {
        candidate.rank = read_size(*rank, "rank");
    }
    return candidate;
}

/*
{
  "責務": { "read_best_value": "best_value の ScoreValue を読む。無い・null は空" },
  "引数": { "object": "ラベルの JSON オブジェクト" },
  "戻り値": { "optional<ScoreValue>": "読んだ最善値。無ければ空" },
  "エラー": { "std::invalid_argument": "意味・視点・確からしさの文字列が未知の時、または型が違う時" }
}
*/
std::optional<ScoreValue> read_best_value(const JsonValue& object) {
    const JsonValue* value = read_optional_field(object, "best_value", JsonValue::Kind::Object);
    if (value == nullptr) return std::nullopt;

    ScoreValue score;
    score.value = read_finite_double(read_field(*value, "value", JsonValue::Kind::Number), "value");

    const auto semantic = parse_score_semantic(read_field(*value, "semantic", JsonValue::Kind::String).string);
    const auto perspective = parse_score_perspective(read_field(*value, "perspective", JsonValue::Kind::String).string);
    const auto certainty = parse_score_certainty(read_field(*value, "certainty", JsonValue::Kind::String).string);
    if (!semantic || !perspective || !certainty) {
        throw std::invalid_argument("teacher label JSON の best_value の列挙値が不正です");
    }
    score.semantic = *semantic;
    score.perspective = *perspective;
    score.certainty = *certainty;
    score.scale_id = read_field(*value, "scale_id", JsonValue::Kind::String).string;
    return score;
}

/*
{
  "責務": { "read_strong_search": "strong_search の要約を読む。無い・null は空" },
  "引数": { "object": "ラベルの JSON オブジェクト" },
  "戻り値": { "optional<StrongSearchSummary>": "読んだ要約。無ければ空" },
  "エラー": { "std::invalid_argument": "項目の型や範囲が不正な時" }
}
*/
std::optional<StrongSearchSummary> read_strong_search(const JsonValue& object) {
    const JsonValue* value = read_optional_field(object, "strong_search", JsonValue::Kind::Object);
    if (value == nullptr) return std::nullopt;
    StrongSearchSummary summary;
    summary.completed_depth = read_uint32(read_field(*value, "completed_depth", JsonValue::Kind::Number), "completed_depth");
    summary.best_move = read_position(read_field(*value, "best_move", JsonValue::Kind::Object));
    for (const JsonValue& item : read_field(*value, "pv", JsonValue::Kind::Array).array) {
        summary.pv.push_back(read_position(item));
    }
    summary.nodes = parse_decimal_uint64(read_field(*value, "nodes", JsonValue::Kind::String).string, "nodes");
    summary.stable_depth_count = read_uint32(read_field(*value, "stable_depth_count", JsonValue::Kind::Number), "stable_depth_count");
    summary.score_gap = read_optional_double(*value, "score_gap");
    summary.best_lower_bound = read_finite_double(read_field(*value, "best_lower_bound", JsonValue::Kind::Number), "best_lower_bound");
    summary.best_upper_bound = read_finite_double(read_field(*value, "best_upper_bound", JsonValue::Kind::Number), "best_upper_bound");
    return summary;
}

}  // namespace

TeacherLabel teacher_label_from_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("teacher label JSON はオブジェクトである必要があります");
    }
    if (read_field(root, "format", JsonValue::Kind::String).string != kTeacherLabelFormat) {
        throw std::invalid_argument("teacher label の format が kadoka.teacher_label.v1 ではありません");
    }

    TeacherLabel label;
    label.label_id = read_field(root, "label_id", JsonValue::Kind::String).string;
    label.label_version = read_int(read_field(root, "label_version", JsonValue::Kind::Number), "label_version");
    if (const JsonValue* parent = read_optional_field(root, "parent_label_id", JsonValue::Kind::String)) {
        label.parent_label_id = parent->string;
    }
    label.game_id = read_field(root, "game_id", JsonValue::Kind::String).string;
    label.ply = read_size(read_field(root, "ply", JsonValue::Kind::Number), "ply");
    label.board_size = read_size(read_field(root, "board_size", JsonValue::Kind::Number), "board_size");
    label.family_id = read_family_id(root);
    // 旧形式には項目が無いため、無ければ空のまま読む
    if (const JsonValue* transform = read_optional_field(root, "canonical_transform", JsonValue::Kind::String)) {
        label.canonical_transform = board_symmetry_from_name(transform->string);
    }
    if (const JsonValue* move = read_optional_field(root, "canonical_move", JsonValue::Kind::Object)) {
        label.canonical_move = read_position(*move);
    }
    label.quality = read_quality(read_field(root, "teacher_quality", JsonValue::Kind::String));
    label.exact = read_field(root, "exact", JsonValue::Kind::Bool).boolean;
    if (const JsonValue* move = read_optional_field(root, "selected_move", JsonValue::Kind::Object)) {
        label.selected_move = read_position(*move);
    }
    for (const JsonValue& item : read_field(root, "teacher_best_set", JsonValue::Kind::Array).array) {
        label.teacher_best_set.push_back(read_position(item));
    }
    label.best_value = read_best_value(root);
    if (const JsonValue* diff = read_optional_field(root, "final_disc_difference", JsonValue::Kind::Number)) {
        label.final_disc_difference = read_int(*diff, "final_disc_difference");
    }
    label.excluded_value_count = read_size(
        read_field(root, "excluded_value_count", JsonValue::Kind::Number), "excluded_value_count");
    label.strong_search = read_strong_search(root);
    // T1 は完了深さ・PV などの根拠が無ければ成り立たないため、無い T1 は拒否する
    if (label.quality == TeacherQuality::T1StrongDeterministic && !label.strong_search) {
        throw std::invalid_argument("teacher label JSON の T1 には strong_search が必要です");
    }
    for (const JsonValue& item : read_field(root, "candidates", JsonValue::Kind::Array).array) {
        label.candidates.push_back(read_candidate(item));
    }
    for (const JsonValue& item : read_field(root, "history", JsonValue::Kind::Array).array) {
        TeacherLabelHistoryEntry entry;
        entry.label_version = read_int(read_field(item, "label_version", JsonValue::Kind::Number), "label_version");
        entry.label_id = read_field(item, "label_id", JsonValue::Kind::String).string;
        entry.quality = read_quality(read_field(item, "teacher_quality", JsonValue::Kind::String));
        entry.exact = read_field(item, "exact", JsonValue::Kind::Bool).boolean;
        if (const JsonValue* move = read_optional_field(item, "selected_move", JsonValue::Kind::Object)) {
            entry.selected_move = read_position(*move);
        }
        label.history.push_back(std::move(entry));
    }
    // 正準手は元の手と変換から決まるため、書かれた値が一致しない JSON は拒否する
    if (label.canonical_move) {
        if (!label.canonical_transform || !label.selected_move) {
            throw std::invalid_argument(
                "teacher label JSON の canonical_move には canonical_transform と selected_move が必要です");
        }
        if (map_move_to_canonical(*label.canonical_transform, *label.selected_move, label.board_size) !=
            *label.canonical_move) {
            throw std::invalid_argument(
                "teacher label JSON の canonical_move が selected_move と canonical_transform から作られた値と違います");
        }
    } else if (label.canonical_transform && label.selected_move) {
        throw std::invalid_argument("teacher label JSON には canonical_move が必要です");
    }
    return label;
}

std::vector<FamilySplitSide> assign_teacher_label_splits(
    const std::vector<TeacherLabel>& labels,
    const FamilySplitRule& rule) {
    std::vector<std::uint64_t> family_ids;
    family_ids.reserve(labels.size());
    for (const TeacherLabel& label : labels) {
        // family が決まらないラベルを分割すると、同じ family の跨がりを防げないため拒否する
        if (!label.family_id) {
            throw std::invalid_argument(
                "family_id の無いラベルは family 単位で分割できません: " + label.label_id);
        }
        family_ids.push_back(*label.family_id);
    }
    return assign_family_splits(family_ids, rule);
}

StrongSearchRecord strong_search_record_from_trace(const StrongSearchTrace& trace) {
    StrongSearchRecord search;
    // 途中で止まった反復は入れない。最後に完了した反復の根の値を最終深さの値とする
    for (const StrongSearchTraceIteration& iteration : trace.iterations) {
        if (!iteration.completed) continue;

        StrongSearchDepthEntry entry;
        entry.depth = iteration.depth;
        entry.best_move = iteration.best_move;
        entry.pv = iteration.pv;
        entry.nodes = iteration.nodes;
        search.depths.push_back(std::move(entry));
        search.root_values = iteration.root_values;
    }
    return search;
}

TeacherLabel build_strong_teacher_label_from_trace(
    const RelabelRecord& record,
    const StrongSearchTrace& trace,
    std::string label_id,
    std::optional<std::uint64_t> family_id) {
    return build_strong_teacher_label(
        record,
        strong_search_record_from_trace(trace),
        std::move(label_id),
        family_id);
}

TeacherLabelSplitArtifact build_family_split_teacher_artifact(
    const std::vector<TeacherLabel>& labels,
    const FamilySplitRule& rule) {
    // 側の決定。family_id の無いラベルはここで拒否される
    const std::vector<FamilySplitSide> sides = assign_teacher_label_splits(labels, rule);

    std::vector<std::uint64_t> family_ids;
    family_ids.reserve(labels.size());
    for (const TeacherLabel& label : labels) {
        family_ids.push_back(*label.family_id);
    }
    // 跨がりが無いことを確認してから書き出す。跨がりがあれば例外で、内容は返さない
    require_no_cross_split_families(family_ids, sides);

    TeacherLabelSplitArtifact artifact;
    std::set<std::uint64_t> train_families;
    std::set<std::uint64_t> validation_families;
    for (std::size_t index = 0; index < labels.size(); ++index) {
        const std::string line = teacher_label_to_json(labels[index]) + "\n";
        if (sides[index] == FamilySplitSide::Train) {
            artifact.train_jsonl += line;
            ++artifact.train_label_count;
            train_families.insert(family_ids[index]);
        } else {
            artifact.validation_jsonl += line;
            ++artifact.validation_label_count;
            validation_families.insert(family_ids[index]);
        }
    }
    artifact.train_family_count = train_families.size();
    artifact.validation_family_count = validation_families.size();

    artifact.split_manifest = family_split_to_json(rule, family_ids, sides);

    // 跨がりは require_no_cross_split_families を通ったので 0 件として書く
    std::ostringstream history;
    history << "family_split=" << kFamilySplitFormat
            << ";seed=" << rule.seed
            << ";validation_permille=" << rule.validation_permille
            << ";train_families=" << artifact.train_family_count
            << ";validation_families=" << artifact.validation_family_count
            << ";cross_split_families=0";
    artifact.relabel_history_line = history.str();
    return artifact;
}

}  // namespace kadoka::othello
