#include "kadoka_othello/teacher_label.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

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

TeacherLabel build_teacher_label(
    const RelabelRecord& record,
    std::string label_id) {
    if (label_id.empty()) {
        throw std::invalid_argument("teacher label の label_id は空にできません");
    }

    TeacherLabel label;
    label.label_id = std::move(label_id);
    label.game_id = record.game_id;
    label.ply = record.ply;
    label.board_size = record.board_size;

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

        // exact の最善手が同点集合に含まれるなら、それを代表手にする
        if (label.exact && record.exact.selected_move &&
            std::find(label.teacher_best_set.begin(),
                      label.teacher_best_set.end(),
                      *record.exact.selected_move) !=
                label.teacher_best_set.end()) {
            label.selected_move = record.exact.selected_move;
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

    TeacherLabel next = std::move(stronger);
    next.label_id = std::move(label_id);
    next.label_version = parent.label_version + 1;
    next.parent_label_id = parent.label_id;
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
        << ",\"teacher_quality\":\"" << teacher_quality_name(label.quality) << "\""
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
        << ",\"candidates\":[";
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

}  // namespace kadoka::othello
