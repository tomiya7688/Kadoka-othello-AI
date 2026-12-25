#include "kadoka_othello/distill_target.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/json_escape.hpp"

namespace kadoka::othello {

namespace {

// 合計の許容誤差（教師側の正規化の丸め誤差を許す）
constexpr double kSumTolerance = 1e-6;

/*
{
  "責務": { "require_finite_value": "値が有限であることを確かめる" },
  "引数": { "value": "確かめる値", "name": "エラーに出す項目名" },
  "エラー": { "invalid_argument": "NaN または無限大の時" }
}
*/
void require_finite_value(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string("distill target: ") + name + " が有限ではありません");
    }
}

/*
{
  "責務": { "clamp_unit": "値を -1 以上 1 以下へ丸める（有限であること）" },
  "引数": { "value": "丸める値（有限）" },
  "戻り値": { "double": "-1 から 1 の範囲へ収めた値" }
}
*/
double clamp_unit(double value) noexcept {
    return std::clamp(value, -1.0, 1.0);
}

/*
{
  "責務": { "position_in_board": "座標が盤面の内側かを判定する" },
  "引数": { "move": "判定する座標", "board_size": "盤面の一辺" },
  "戻り値": { "bool": "盤内なら真" }
}
*/
bool position_in_board(Position move, std::size_t board_size) noexcept {
    return move.row < board_size && move.col < board_size;
}

/*
{
  "責務": { "find_candidate_index": "手に対応する候補の添字を探す" },
  "引数": { "label": "教師ラベル", "move": "探す手" },
  "戻り値": { "optional<size_t>": "候補の添字。無ければ空" }
}
*/
std::optional<std::size_t> find_candidate_index(const TeacherLabel& label, Position move) {
    for (std::size_t i = 0; i < label.candidates.size(); ++i) {
        if (label.candidates[i].move == move) {
            return i;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "write_double": "有限な数値を、読み直しても同じ値になる 17 桁で書く" },
  "引数": { "out": "書き出し先", "value": "書く値（有限であること）" }
}
*/
void write_double(std::ostringstream& out, double value) {
    out << std::setprecision(std::numeric_limits<double>::max_digits10) << value;
}

/*
{
  "責務": { "write_optional_double": "値が有れば数値、無ければ null を書く" },
  "引数": { "out": "書き出し先", "value": "書く値" }
}
*/
void write_optional_double(std::ostringstream& out, const std::optional<double>& value) {
    if (value) {
        write_double(out, *value);
    } else {
        out << "null";
    }
}

/*
{
  "責務": { "target_source_text": "目標の出所を JSON 用の固定文字列にする（training_sample.cpp の同名関数と同じ文字列）" },
  "引数": { "source": "変換する目標の出所" },
  "戻り値": { "string_view": "exact・search・terminal のいずれか" }
}
*/
std::string_view target_source_text(TargetSource source) noexcept {
    switch (source) {
        case TargetSource::Exact:
            return "exact";
        case TargetSource::Search:
            return "search";
        case TargetSource::Terminal:
            return "terminal";
    }
    return "unknown";
}

/*
{
  "責務": { "write_move": "座標を {row, col} の JSON にする" },
  "引数": { "out": "書き出し先", "move": "書く座標" }
}
*/
void write_move(std::ostringstream& out, Position move) {
    out << "{\"row\":" << move.row << ",\"col\":" << move.col << "}";
}

/*
{
  "責務": { "policy_from_teacher": "教師ラベルの policy_target から policy 目標を作る（合計1に再正規化する）" },
  "処理": [
    "policy_target を持つ候補だけを集める。負の値・有限でない値は拒否する",
    "合計が 0 なら作れない理由を返す"
  ],
  "引数": { "label": "教師ラベル", "probs": "候補ごとの確率の出力先（候補と同じ長さ）", "reason": "作れない時の理由の出力先" },
  "戻り値": { "bool": "作れたら真" },
  "エラー": { "invalid_argument": "policy_target が負・有限でない時" }
}
*/
bool policy_from_teacher(const TeacherLabel& label, std::vector<double>& probs, std::string& reason) {
    double sum = 0.0;
    for (std::size_t i = 0; i < label.candidates.size(); ++i) {
        const auto& target = label.candidates[i].policy_target;
        if (!target) {
            continue;
        }
        require_finite_value(*target, "policy_target");
        if (*target < 0.0) {
            throw std::invalid_argument("distill target: policy_target が負です");
        }
        probs[i] = *target;
        sum += *target;
    }
    if (sum <= 0.0) {
        reason = "no_policy_target";
        return false;
    }
    for (double& p : probs) {
        p /= sum;
    }
    return true;
}

/*
{
  "責務": { "policy_from_q_softmax": "候補の Q（q が無ければ value）を温度つき softmax にかけて policy 目標を作る" },
  "処理": [
    "Q を持つ候補だけを対象にする。最大値を引いてから exp を取り、オーバーフローを防ぐ",
    "Q が1つも無ければ作れない理由を返す"
  ],
  "引数": { "label": "教師ラベル", "temperature": "温度（0 より大きいこと）", "probs": "候補ごとの確率の出力先", "reason": "作れない時の理由の出力先" },
  "戻り値": { "bool": "作れたら真" }
}
*/
bool policy_from_q_softmax(const TeacherLabel& label, double temperature, std::vector<double>& probs, std::string& reason) {
    double q_max = -std::numeric_limits<double>::infinity();
    bool any = false;
    for (const auto& candidate : label.candidates) {
        const auto q = candidate.q ? candidate.q : candidate.value;
        if (q) {
            any = true;
            q_max = std::max(q_max, *q);
        }
    }
    if (!any) {
        reason = "no_q";
        return false;
    }
    double sum = 0.0;
    for (std::size_t i = 0; i < label.candidates.size(); ++i) {
        const auto& candidate = label.candidates[i];
        const auto q = candidate.q ? candidate.q : candidate.value;
        if (!q) {
            continue;
        }
        probs[i] = std::exp((*q - q_max) / temperature);
        sum += probs[i];
    }
    for (double& p : probs) {
        p /= sum;
    }
    return true;
}

/*
{
  "責務": { "policy_from_visits": "探索の訪問数を正規化して policy 目標を作る" },
  "処理": [
    "訪問数の手は候補の手であることを確かめる（同じ手の重複は合算する）",
    "訪問数の合計が 0 なら作れない理由を返す"
  ],
  "引数": { "label": "教師ラベル", "visits": "訪問数", "probs": "候補ごとの確率の出力先", "reason": "作れない時の理由の出力先" },
  "戻り値": { "bool": "作れたら真" },
  "エラー": { "invalid_argument": "訪問数の手が候補に無い時" }
}
*/
bool policy_from_visits(
    const TeacherLabel& label,
    const std::vector<DistillVisitCount>& visits,
    std::vector<double>& probs,
    std::string& reason) {
    std::vector<std::uint64_t> counts(label.candidates.size(), 0);
    std::uint64_t total = 0;
    for (const auto& visit : visits) {
        const auto index = find_candidate_index(label, visit.move);
        if (!index) {
            throw std::invalid_argument("distill target: 訪問数の手が候補にありません");
        }
        counts[*index] += visit.visits;
        total += visit.visits;
    }
    if (total == 0) {
        reason = "no_visits";
        return false;
    }
    for (std::size_t i = 0; i < counts.size(); ++i) {
        probs[i] = static_cast<double>(counts[i]) / static_cast<double>(total);
    }
    return true;
}

/*
{
  "責務": { "policy_from_teacher_best": "同点の最善手（teacher_best_set）へ一様な policy 目標を作る" },
  "引数": { "label": "教師ラベル", "probs": "候補ごとの確率の出力先", "reason": "作れない時の理由の出力先" },
  "戻り値": { "bool": "作れたら真" }
}
*/
bool policy_from_teacher_best(const TeacherLabel& label, std::vector<double>& probs, std::string& reason) {
    std::size_t count = 0;
    for (const Position move : label.teacher_best_set) {
        const auto index = find_candidate_index(label, move);
        if (index && probs[*index] == 0.0) {
            probs[*index] = 1.0;
            ++count;
        }
    }
    if (count == 0) {
        reason = "no_teacher_best";
        return false;
    }
    const double each = 1.0 / static_cast<double>(count);
    for (double& p : probs) {
        if (p != 0.0) {
            p = each;
        }
    }
    return true;
}

}  // namespace

/*
{
  "責務": { "policy_source_name": "policy 元を JSON 用の固定文字列にする" },
  "引数": { "source": "変換する policy 元" },
  "戻り値": { "string_view": "teacher_policy・q_softmax・visits・teacher_best_uniform のいずれか" }
}
*/
std::string_view policy_source_name(DistillPolicySource source) noexcept {
    switch (source) {
        case DistillPolicySource::TeacherPolicy:
            return "teacher_policy";
        case DistillPolicySource::QSoftmax:
            return "q_softmax";
        case DistillPolicySource::Visits:
            return "visits";
        case DistillPolicySource::TeacherBestUniform:
            return "teacher_best_uniform";
    }
    return "unknown";
}

/*
{
  "責務": { "validate_distill_recipe": "規則の値が範囲内か（温度・尺度・重み・閾値・識別子）を確かめる" },
  "引数": { "recipe": "確かめる規則" },
  "エラー": { "invalid_argument": "識別子が空、温度・尺度が 0 以下または有限でない、重みが 0〜1 の外、閾値が負または有限でない時" }
}
*/
void validate_distill_recipe(const DistillRecipe& recipe) {
    if (recipe.recipe_id.empty()) {
        throw std::invalid_argument("distill recipe: recipe_id が空です");
    }
    require_finite_value(recipe.q_temperature, "q_temperature");
    if (recipe.q_temperature <= 0.0) {
        throw std::invalid_argument("distill recipe: q_temperature は 0 より大きいこと");
    }
    require_finite_value(recipe.value_scale, "value_scale");
    if (recipe.value_scale <= 0.0) {
        throw std::invalid_argument("distill recipe: value_scale は 0 より大きいこと");
    }
    require_finite_value(recipe.root_value_weight, "root_value_weight");
    if (recipe.root_value_weight < 0.0 || recipe.root_value_weight > 1.0) {
        throw std::invalid_argument("distill recipe: root_value_weight は 0 以上 1 以下");
    }
    require_finite_value(recipe.alternative_regret_threshold, "alternative_regret_threshold");
    if (recipe.alternative_regret_threshold < 0.0) {
        throw std::invalid_argument("distill recipe: alternative_regret_threshold は 0 以上");
    }
}

/*
{
  "責務": { "validate_distill_target": "蒸留目標の不変条件（盤内・重複なし・確率の合計・範囲・代替手の整合）を確かめる" },
  "引数": { "target": "確かめる蒸留目標" },
  "エラー": { "invalid_argument": "いずれかの不変条件を満たさない時（理由を含む）" }
}
*/
void validate_distill_target(const DistillTarget& target) {
    if (target.schema_version != kDistillTargetVersion) {
        throw std::invalid_argument("distill target: 未知の schema_version です");
    }
    if (!is_supported_sample_board_size(target.board_size)) {
        throw std::invalid_argument("distill target: 盤面サイズは 6・8・10 のいずれか");
    }
    if (target.recipe_id.empty()) {
        throw std::invalid_argument("distill target: recipe_id が空です");
    }

    std::vector<Position> seen;
    double policy_sum = 0.0;
    for (const auto& action : target.actions) {
        if (!position_in_board(action.move, target.board_size)) {
            throw std::invalid_argument("distill target: 手が盤面の外です");
        }
        if (std::find(seen.begin(), seen.end(), action.move) != seen.end()) {
            throw std::invalid_argument("distill target: 同じ手が重複しています");
        }
        seen.push_back(action.move);
        require_finite_value(action.policy, "policy");
        if (action.policy < 0.0 || action.policy > 1.0) {
            throw std::invalid_argument("distill target: policy は 0 以上 1 以下");
        }
        policy_sum += action.policy;
        if (action.q) {
            require_finite_value(*action.q, "q");
        }
        if (action.regret) {
            require_finite_value(*action.regret, "regret");
            if (*action.regret < 0.0) {
                throw std::invalid_argument("distill target: regret は 0 以上");
            }
        }
    }
    if (target.policy_available) {
        if (std::fabs(policy_sum - 1.0) > kSumTolerance) {
            throw std::invalid_argument("distill target: policy の合計が 1 ではありません");
        }
    } else if (policy_sum != 0.0) {
        throw std::invalid_argument("distill target: policy が作れないのに確率が入っています");
    }

    for (const Position move : target.alternative_moves) {
        const bool listed = std::find(seen.begin(), seen.end(), move) != seen.end();
        if (!listed) {
            throw std::invalid_argument("distill target: 代替手が actions にありません");
        }
        if (target.selected_move && *target.selected_move == move) {
            throw std::invalid_argument("distill target: 選んだ手が代替手に入っています");
        }
    }
    for (const auto* value : {&target.root_value, &target.terminal_value, &target.value}) {
        if (*value) {
            require_finite_value(**value, "value");
            if (**value < -1.0 || **value > 1.0) {
                throw std::invalid_argument("distill target: value 系は -1 以上 1 以下");
            }
        }
    }
}

/*
{
  "責務": { "build_distill_target": "教師ラベルと規則から、policy・Q・value・代替手・出所を持つ蒸留目標を作る（#170）" },
  "引数": {
    "label": "元の教師ラベル",
    "recipe": "作り方の規則",
    "visits": "探索の訪問数（policy 元が Visits の時だけ使う。候補の手であること）"
  },
  "戻り値": { "DistillTarget": "作った蒸留目標" },
  "副作用": "なし（入力を変更しない）",
  "エラー": { "invalid_argument": "規則が不正・盤面サイズが対象外・訪問数の手が候補に無い時、または検査で落ちる時" }
}
*/
DistillTarget build_distill_target(
    const TeacherLabel& label,
    const DistillRecipe& recipe,
    const std::vector<DistillVisitCount>& visits) {
    validate_distill_recipe(recipe);
    if (!is_supported_sample_board_size(label.board_size)) {
        throw std::invalid_argument("distill target: 盤面サイズは 6・8・10 のいずれか");
    }
    for (std::size_t i = 0; i < label.candidates.size(); ++i) {
        for (std::size_t j = i + 1; j < label.candidates.size(); ++j) {
            if (label.candidates[i].move == label.candidates[j].move) {
                throw std::invalid_argument("distill target: 候補の手が重複しています");
            }
        }
    }

    DistillTarget target;
    target.label_id = label.label_id;
    target.label_version = label.label_version;
    target.recipe_id = recipe.recipe_id;
    target.board_size = label.board_size;
    target.teacher_quality = label.quality;
    target.target_source = target_source_for_quality(label.quality);
    target.exact = label.exact;
    target.selected_move = label.selected_move;
    target.policy_source = recipe.policy_source;
    target.excluded_value_count = label.excluded_value_count;

    // policy 目標（候補ごとの確率）。作れない時は理由を残し、確率は全て 0 のまま
    std::vector<double> probs(label.candidates.size(), 0.0);
    std::string reason;
    bool available = false;
    switch (recipe.policy_source) {
        case DistillPolicySource::TeacherPolicy:
            available = policy_from_teacher(label, probs, reason);
            break;
        case DistillPolicySource::QSoftmax:
            available = policy_from_q_softmax(label, recipe.q_temperature, probs, reason);
            break;
        case DistillPolicySource::Visits:
            available = policy_from_visits(label, visits, probs, reason);
            break;
        case DistillPolicySource::TeacherBestUniform:
            available = policy_from_teacher_best(label, probs, reason);
            break;
    }
    if (!available) {
        std::fill(probs.begin(), probs.end(), 0.0);
    }
    target.policy_available = available;
    target.policy_unavailable_reason = available ? std::string() : reason;

    // 値の系（根の評価値と終局の石数差を [-1, 1] へ写し、重みで混ぜる）
    std::optional<double> root;
    if (label.best_value) {
        require_finite_value(label.best_value->value, "best_value");
        root = clamp_unit(label.best_value->value / recipe.value_scale);
    }
    std::optional<double> terminal;
    if (label.final_disc_difference) {
        terminal = clamp_unit(static_cast<double>(*label.final_disc_difference) / recipe.value_scale);
    }
    target.root_value = root;
    target.terminal_value = terminal;
    if (root && terminal) {
        target.value = recipe.root_value_weight * *root + (1.0 - recipe.root_value_weight) * *terminal;
    } else if (root) {
        target.value = root;
    } else if (terminal) {
        target.value = terminal;
    }

    // 候補ごとの目標と代替手
    for (std::size_t i = 0; i < label.candidates.size(); ++i) {
        const auto& candidate = label.candidates[i];
        DistillActionTarget action;
        action.move = candidate.move;
        action.policy = probs[i];
        action.q = candidate.q ? candidate.q : candidate.value;
        action.regret = candidate.regret;
        action.teacher_best =
            std::find(label.teacher_best_set.begin(), label.teacher_best_set.end(), candidate.move) !=
            label.teacher_best_set.end();
        const bool is_selected = label.selected_move && *label.selected_move == candidate.move;
        action.alternative = !is_selected && candidate.regret && *candidate.regret <= recipe.alternative_regret_threshold;
        if (action.alternative) {
            target.alternative_moves.push_back(action.move);
        }
        target.actions.push_back(action);
    }

    // 選んだ手の由来（評価元の数・不確かさ・探索の記録）
    if (label.selected_move) {
        if (const auto index = find_candidate_index(label, *label.selected_move)) {
            target.engine_count = label.candidates[*index].engine_count;
            target.value_stddev = label.candidates[*index].value_stddev;
        }
    }
    if (label.strong_search) {
        target.search_depth = label.strong_search->completed_depth;
        target.search_nodes = label.strong_search->nodes;
        target.stable_depth_count = label.strong_search->stable_depth_count;
    }

    validate_distill_target(target);
    return target;
}

/*
{
  "責務": { "distill_target_to_json": "蒸留目標を1行の JSON 文字列にする。キーの順序は固定し、同じ目標なら同じ文字列になる（#170）" },
  "処理": [
    "検査してから書く（不正な目標は書かない）",
    "数値は 17 桁で書く"
  ],
  "引数": { "target": "書き出す蒸留目標" },
  "戻り値": { "string": "1行の JSON 文字列" },
  "エラー": { "invalid_argument": "目標が検査で落ちる時" }
}
*/
std::string distill_target_to_json(const DistillTarget& target) {
    validate_distill_target(target);

    std::ostringstream out;
    out << "{\"format\":\"" << kDistillTargetFormat << "\""
        << ",\"schema_version\":" << target.schema_version
        << ",\"label_id\":\"" << json_escape_string(target.label_id) << "\""
        << ",\"label_version\":" << target.label_version
        << ",\"recipe_id\":\"" << json_escape_string(target.recipe_id) << "\""
        << ",\"board_size\":" << target.board_size
        << ",\"teacher_quality\":\"" << teacher_quality_name(target.teacher_quality) << "\""
        << ",\"target_source\":\"" << target_source_text(target.target_source) << "\""
        << ",\"exact\":" << (target.exact ? "true" : "false")
        << ",\"selected_move\":";
    if (target.selected_move) {
        write_move(out, *target.selected_move);
    } else {
        out << "null";
    }
    out << ",\"policy\":{\"source\":\"" << policy_source_name(target.policy_source) << "\""
        << ",\"available\":" << (target.policy_available ? "true" : "false")
        << ",\"unavailable_reason\":\"" << json_escape_string(target.policy_unavailable_reason) << "\""
        << "},\"actions\":[";
    for (std::size_t i = 0; i < target.actions.size(); ++i) {
        const auto& action = target.actions[i];
        if (i > 0) out << ",";
        out << "{\"row\":" << action.move.row << ",\"col\":" << action.move.col << ",\"policy\":";
        write_double(out, action.policy);
        out << ",\"q\":";
        write_optional_double(out, action.q);
        out << ",\"regret\":";
        write_optional_double(out, action.regret);
        out << ",\"teacher_best\":" << (action.teacher_best ? "true" : "false")
            << ",\"alternative\":" << (action.alternative ? "true" : "false") << "}";
    }
    out << "],\"alternative_moves\":[";
    for (std::size_t i = 0; i < target.alternative_moves.size(); ++i) {
        if (i > 0) out << ",";
        write_move(out, target.alternative_moves[i]);
    }
    out << "],\"value\":{\"root\":";
    write_optional_double(out, target.root_value);
    out << ",\"terminal\":";
    write_optional_double(out, target.terminal_value);
    out << ",\"target\":";
    write_optional_double(out, target.value);
    out << "},\"provenance\":{\"engine_count\":" << target.engine_count << ",\"value_stddev\":";
    write_optional_double(out, target.value_stddev);
    out << ",\"search_depth\":";
    if (target.search_depth) {
        out << *target.search_depth;
    } else {
        out << "null";
    }
    out << ",\"search_nodes\":";
    if (target.search_nodes) {
        out << *target.search_nodes;
    } else {
        out << "null";
    }
    out << ",\"stable_depth_count\":";
    if (target.stable_depth_count) {
        out << *target.stable_depth_count;
    } else {
        out << "null";
    }
    out << ",\"excluded_value_count\":" << target.excluded_value_count << "}}";
    return out.str();
}

}  // namespace kadoka::othello
