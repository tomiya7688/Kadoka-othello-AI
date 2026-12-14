#include "kadoka_othello/relabel_checkpoint.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello {
namespace {

// engine_id と run_id の最大長（checkpoint を読む時の上限として使う）
constexpr std::size_t kMaxIdLength = 128;

/*
{
  "責務": { "is_control_character": "文字が制御文字（0x00〜0x1F と 0x7F）かを判定する" },
  "引数": { "c": "判定する文字" },
  "戻り値": { "bool": "制御文字なら true" },
  "副作用": "なし"
}
*/
bool is_control_character(char c) {
    const auto code = static_cast<unsigned char>(c);
    return code < 0x20 || code == 0x7f;
}

/*
{
  "責務": { "validate_engine_id": "engine_id が key の区切りと JSON に安全に使えるかを確かめる" },
  "処理": [
    "空、または長すぎる（128 文字超）なら拒否する",
    "区切りの '/' と制御文字を含めば拒否する"
  ],
  "引数": { "engine_id": "確かめる識別子" },
  "エラー": { "std::invalid_argument": "上の規則に反する時" },
  "副作用": "なし"
}
*/
void validate_engine_id(std::string_view engine_id) {
    if (engine_id.empty() || engine_id.size() > kMaxIdLength) {
        throw std::invalid_argument("engine_id は1文字以上128文字以下である必要があります");
    }
    for (char c : engine_id) {
        if (c == '/' || is_control_character(c)) {
            throw std::invalid_argument("engine_id に '/' や制御文字は使えません");
        }
    }
}

/*
{
  "責務": { "validate_run_id": "run_id が空でなく、JSON に安全な文字列かを確かめる" },
  "引数": { "run_id": "確かめる識別子" },
  "エラー": { "std::invalid_argument": "空、長すぎる、または制御文字を含む時" },
  "副作用": "なし"
}
*/
void validate_run_id(std::string_view run_id) {
    if (run_id.empty() || run_id.size() > kMaxIdLength) {
        throw std::invalid_argument("run_id は1文字以上128文字以下である必要があります");
    }
    for (char c : run_id) {
        if (is_control_character(c)) {
            throw std::invalid_argument("run_id に制御文字は使えません");
        }
    }
}

/*
{
  "責務": { "parse_decimal_uint64": "10進数の文字列を厳密に uint64 へ読む（符号・空白・先頭の0・溢れを拒否）" },
  "処理": [
    "空、数字以外の文字、先頭の0（1桁の0を除く）を拒否する",
    "uint64 の最大値を超える時は拒否する"
  ],
  "引数": {
    "text": "読む文字列",
    "name": "エラーメッセージに使う項目名"
  },
  "戻り値": { "uint64": "読んだ値" },
  "エラー": { "std::invalid_argument": "上の規則に反する時" },
  "副作用": "なし"
}
*/
std::uint64_t parse_decimal_uint64(std::string_view text, const char* name) {
    if (text.empty() || (text.size() > 1 && text.front() == '0')) {
        throw std::invalid_argument(std::string(name) + " は先頭の0を含まない10進数である必要があります");
    }
    std::uint64_t value = 0;
    for (char c : text) {
        if (c < '0' || c > '9') {
            throw std::invalid_argument(std::string(name) + " は10進数である必要があります");
        }
        const auto digit = static_cast<std::uint64_t>(c - '0');
        if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
            throw std::invalid_argument(std::string(name) + " が uint64 の範囲を超えています");
        }
        value = value * 10 + digit;
    }
    return value;
}

/*
{
  "責務": { "work_kind_from_name": "JSON の種類の文字列（exact・engine）を WorkKind へ戻す" },
  "引数": { "name": "読んだ種類の文字列" },
  "戻り値": { "WorkKind": "対応する種類" },
  "エラー": { "std::invalid_argument": "exact・engine 以外の時" },
  "副作用": "なし"
}
*/
WorkKind work_kind_from_name(std::string_view name) {
    if (name == "exact") {
        return WorkKind::Exact;
    }
    if (name == "engine") {
        return WorkKind::Engine;
    }
    throw std::invalid_argument("work item の kind が exact・engine ではありません");
}

/*
{
  "責務": { "require_field": "オブジェクトから必須項目を型付きで取り出す" },
  "引数": {
    "object": "読む対象のオブジェクト",
    "key": "項目名",
    "kind": "期待する型"
  },
  "戻り値": { "JsonValue": "取り出した値（オブジェクトの要素への参照）" },
  "エラー": { "std::invalid_argument": "項目が無い、または型が違う時" },
  "副作用": "なし"
}
*/
const JsonValue& require_field(const JsonValue& object, std::string_view key, JsonValue::Kind kind) {
    const JsonValue* value = object.find(key);
    if (value == nullptr || value->kind != kind) {
        throw std::invalid_argument("checkpoint の項目が無い、または型が違います: " + std::string(key));
    }
    return *value;
}

/*
{
  "責務": { "completed_key_less": "checkpoint の完了済みを key の昇順に並べるための比較" },
  "引数": {
    "left": "左の完了済み",
    "right": "右の完了済み"
  },
  "戻り値": { "bool": "left の key が right より小さい時 true" },
  "副作用": "なし"
}
*/
bool completed_key_less(const CompletedWorkItem& left, const CompletedWorkItem& right) {
    return work_item_key(left.item) < work_item_key(right.item);
}

}  // namespace

void validate_work_budget_limits(const WorkBudgetLimits& limits) {
    if (limits.max_nodes == 0 || limits.max_elapsed_ms == 0 || limits.max_engines == 0 ||
        limits.full_legal_cap == 0 || limits.exact_nodes == 0) {
        throw std::invalid_argument("budget の上限は0にできません（無制限は表せない）");
    }
    if (limits.exact_nodes > limits.max_nodes) {
        throw std::invalid_argument("exact_nodes は max_nodes 以下である必要があります");
    }
}

std::string_view work_kind_name(WorkKind kind) noexcept {
    return kind == WorkKind::Exact ? "exact" : "engine";
}

std::string_view budget_verdict_name(BudgetVerdict verdict) noexcept {
    switch (verdict) {
        case BudgetVerdict::Allowed:
            return "allowed";
        case BudgetVerdict::NodesExceeded:
            return "nodes_exceeded";
        case BudgetVerdict::ElapsedExceeded:
            return "elapsed_exceeded";
        case BudgetVerdict::EnginesExceeded:
            return "engines_exceeded";
        case BudgetVerdict::ExactNodesExceeded:
            return "exact_nodes_exceeded";
        case BudgetVerdict::FullLegalCapExceeded:
            return "full_legal_cap_exceeded";
    }
    return "unknown";
}

std::string work_item_key(const WorkItem& item) {
    validate_engine_id(item.engine_id);
    return std::to_string(item.family_id) + "/" + item.engine_id + "/" + std::string(work_kind_name(item.kind));
}

BudgetUsage charge_work_item(const BudgetUsage& usage, const WorkItem& item, const WorkItemUsage& consumed) {
    validate_engine_id(item.engine_id);
    BudgetUsage next = usage;
    next.nodes += consumed.nodes;
    next.elapsed_ms += consumed.elapsed_ms;
    if (item.kind == WorkKind::Exact) {
        next.exact_nodes += consumed.nodes;
    } else {
        next.engine_ids.insert(item.engine_id);
    }
    return next;
}

BudgetVerdict check_budget_usage(const WorkBudgetLimits& limits, const BudgetUsage& usage) {
    validate_work_budget_limits(limits);
    if (usage.nodes > limits.max_nodes) {
        return BudgetVerdict::NodesExceeded;
    }
    if (usage.elapsed_ms > limits.max_elapsed_ms) {
        return BudgetVerdict::ElapsedExceeded;
    }
    if (usage.engine_ids.size() > limits.max_engines) {
        return BudgetVerdict::EnginesExceeded;
    }
    if (usage.exact_nodes > limits.exact_nodes) {
        return BudgetVerdict::ExactNodesExceeded;
    }
    return BudgetVerdict::Allowed;
}

BudgetVerdict check_full_legal_admission(
    const WorkBudgetLimits& position_limits,
    const WorkBudgetLimits& run_limits,
    const BudgetUsage& run_usage,
    std::size_t legal_move_count) {
    validate_work_budget_limits(position_limits);
    validate_work_budget_limits(run_limits);
    if (legal_move_count > position_limits.full_legal_cap) {
        return BudgetVerdict::FullLegalCapExceeded;
    }
    if (run_usage.full_legal_uses + 1 > run_limits.full_legal_cap) {
        return BudgetVerdict::FullLegalCapExceeded;
    }
    return BudgetVerdict::Allowed;
}

void validate_relabel_checkpoint(const RelabelCheckpoint& checkpoint) {
    validate_run_id(checkpoint.run_id);
    std::string previous_key;
    bool first = true;
    for (const CompletedWorkItem& entry : checkpoint.completed) {
        // work_item_key が engine_id と kind を検査する
        const std::string key = work_item_key(entry.item);
        if (!first && !(previous_key < key)) {
            // 昇順かつ一意であることを同時に確かめる（重複は二重計上の原因になる）
            throw std::invalid_argument("checkpoint の work item が重複、または昇順ではありません: " + key);
        }
        // 結果は再開時に記録へ戻すため必須。JSON オブジェクトとして読めることを確かめる
        if (entry.result_json.empty()) {
            throw std::invalid_argument("checkpoint の work item に結果がありません: " + key);
        }
        const JsonValue result = parse_json_strict(entry.result_json);
        if (result.kind != JsonValue::Kind::Object) {
            throw std::invalid_argument("checkpoint の work item の結果は JSON オブジェクトである必要があります: " + key);
        }
        previous_key = key;
        first = false;
    }
}

std::string relabel_checkpoint_to_json(const RelabelCheckpoint& checkpoint) {
    validate_relabel_checkpoint(checkpoint);
    std::string json = "{\"format\":";
    json += json_quote(kRelabelCheckpointFormat);
    json += ",\"run_id\":";
    json += json_quote(checkpoint.run_id);
    json += ",\"completed\":[";
    bool first = true;
    for (const CompletedWorkItem& entry : checkpoint.completed) {
        if (!first) {
            json += ",";
        }
        first = false;
        // 精度を失わないよう、整数は10進数の文字列で書く
        json += "{\"family_id\":\"" + std::to_string(entry.item.family_id) + "\"";
        json += ",\"engine_id\":" + json_quote(entry.item.engine_id);
        json += ",\"kind\":\"" + std::string(work_kind_name(entry.item.kind)) + "\"";
        json += ",\"nodes\":\"" + std::to_string(entry.usage.nodes) + "\"";
        json += ",\"elapsed_ms\":\"" + std::to_string(entry.usage.elapsed_ms) + "\"";
        // 結果は JSON の文字列として書く（中身は relabel 側が読む）
        json += ",\"result\":" + json_quote(entry.result_json) + "}";
    }
    json += "]}";
    return json;
}

RelabelCheckpoint relabel_checkpoint_from_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("checkpoint JSON はオブジェクトである必要があります");
    }
    // 旧形式や未知の形式は読み替えず拒否する（安全側）
    if (require_field(root, "format", JsonValue::Kind::String).string != kRelabelCheckpointFormat) {
        throw std::invalid_argument(std::string("checkpoint の format が ") + kRelabelCheckpointFormat + " ではありません");
    }

    RelabelCheckpoint checkpoint;
    checkpoint.run_id = require_field(root, "run_id", JsonValue::Kind::String).string;
    for (const JsonValue& row : require_field(root, "completed", JsonValue::Kind::Array).array) {
        if (row.kind != JsonValue::Kind::Object) {
            throw std::invalid_argument("checkpoint の completed の要素はオブジェクトである必要があります");
        }
        CompletedWorkItem entry;
        entry.item.family_id = parse_decimal_uint64(
            require_field(row, "family_id", JsonValue::Kind::String).string, "family_id");
        entry.item.engine_id = require_field(row, "engine_id", JsonValue::Kind::String).string;
        entry.item.kind = work_kind_from_name(require_field(row, "kind", JsonValue::Kind::String).string);
        entry.usage.nodes = parse_decimal_uint64(
            require_field(row, "nodes", JsonValue::Kind::String).string, "nodes");
        entry.usage.elapsed_ms = parse_decimal_uint64(
            require_field(row, "elapsed_ms", JsonValue::Kind::String).string, "elapsed_ms");
        entry.result_json = require_field(row, "result", JsonValue::Kind::String).string;
        checkpoint.completed.push_back(std::move(entry));
    }
    validate_relabel_checkpoint(checkpoint);
    return checkpoint;
}

RelabelCheckpoint record_completed_work_item(
    const RelabelCheckpoint& checkpoint,
    std::string_view run_id,
    const WorkItem& item,
    const WorkItemUsage& usage,
    std::string_view result_json) {
    validate_run_id(run_id);
    validate_relabel_checkpoint(checkpoint);
    if (checkpoint.run_id != run_id) {
        throw std::invalid_argument("checkpoint の run_id と記録先の run_id が一致しません");
    }
    const std::string key = work_item_key(item);
    for (const CompletedWorkItem& entry : checkpoint.completed) {
        if (work_item_key(entry.item) == key) {
            // 同じ work item の二重記録は消費量の二重計上になるため拒否する
            throw std::invalid_argument("work item は既に完了として記録されています: " + key);
        }
    }

    RelabelCheckpoint next = checkpoint;
    next.completed.push_back(CompletedWorkItem{item, usage, std::string(result_json)});
    std::sort(next.completed.begin(), next.completed.end(), completed_key_less);
    // 結果も含めて検査する（空や不正な結果を checkpoint に入れない）
    validate_relabel_checkpoint(next);
    return next;
}

ResumePlan plan_resume(
    const RelabelCheckpoint& checkpoint,
    std::string_view run_id,
    const std::vector<WorkItem>& planned) {
    validate_run_id(run_id);
    validate_relabel_checkpoint(checkpoint);
    if (checkpoint.run_id != run_id) {
        // 別の run の checkpoint を混ぜると、消費量の取り違えと二重計上の原因になる
        throw std::invalid_argument("checkpoint の run_id が今回の run と一致しません");
    }

    std::map<std::string, const CompletedWorkItem*> completed_by_key;
    for (const CompletedWorkItem& entry : checkpoint.completed) {
        completed_by_key.emplace(work_item_key(entry.item), &entry);
    }

    ResumePlan plan;
    std::set<std::string> planned_keys;
    for (const WorkItem& item : planned) {
        const std::string key = work_item_key(item);
        if (!planned_keys.insert(key).second) {
            throw std::invalid_argument("計画に同じ work item が2件あります: " + key);
        }
        if (completed_by_key.count(key) != 0) {
            plan.skipped.push_back(item);
        } else {
            plan.pending.push_back(item);
        }
    }

    // 既消費量は checkpoint の完了済みだけから数える（1件ずつ一度だけ）
    for (const CompletedWorkItem& entry : checkpoint.completed) {
        plan.carried_usage = charge_work_item(plan.carried_usage, entry.item, entry.usage);
    }
    return plan;
}

}  // namespace kadoka::othello
