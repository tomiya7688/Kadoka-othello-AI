#include "kadoka_othello/artifact_envelope.hpp"

#include <algorithm>
#include <functional>
#include <cstddef>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello {

namespace {

// fingerprint の算法の版。算法を変えたら版を上げ、既存の値と区別する
constexpr std::string_view kFingerprintAlgorithm = "fnv1a64-v1";

// 値を長さ付きで書く。区切り文字が値に含まれても別の envelope と混ざらない
void put(std::string& text, std::string_view key, std::string_view value) {
    text += key;
    text += '=';
    text += std::to_string(value.size());
    text += ':';
    text += value;
    text += '\n';
}

// 親参照を種類と fingerprint の順に並べ、locator を含めずに書き出す
std::string canonical_parents(const std::vector<ArtifactRef>& parents) {
    std::vector<std::pair<std::string, std::string>> items;
    items.reserve(parents.size());
    for (const ArtifactRef& parent : parents) {
        items.emplace_back(std::string(artifact_type_name(parent.type)), parent.fingerprint);
    }
    std::sort(items.begin(), items.end());

    std::string out;
    for (const auto& [type, fingerprint] : items) {
        if (!out.empty()) out += ';';
        out += type;
        out += '|';
        out += fingerprint;
    }
    return out;
}

// 親の fingerprint の形式が正しいか、親が自分を指さないかを確かめる
void check_parent_refs(const ArtifactEnvelope& envelope) {
    std::vector<std::string> seen;
    for (const ArtifactRef& parent : envelope.parents) {
        if (!is_valid_fingerprint(parent.fingerprint)) {
            throw std::invalid_argument("parent artifact fingerprint has an invalid form");
        }
        if (parent.fingerprint == envelope.fingerprint) {
            throw std::invalid_argument("artifact must not name itself as a parent");
        }
        if (std::find(seen.begin(), seen.end(), parent.fingerprint) != seen.end()) {
            throw std::invalid_argument("parent artifact fingerprint is duplicated");
        }
        seen.push_back(parent.fingerprint);
    }
}

}  // namespace

std::string_view artifact_type_name(ArtifactType type) noexcept {
    switch (type) {
        case ArtifactType::Dataset: return "dataset";
        case ArtifactType::DatasetRecipe: return "dataset_recipe";
        case ArtifactType::TrainingRun: return "training_run";
        case ArtifactType::Model: return "model";
        case ArtifactType::Book: return "book";
        case ArtifactType::Tree: return "tree";
        case ArtifactType::AIPackage: return "ai_package";
        case ArtifactType::FullEngine: return "full_engine";
        case ArtifactType::LeagueEvaluation: return "league_evaluation";
        case ArtifactType::Benchmark: return "benchmark";
        case ArtifactType::PromotionDecision: return "promotion_decision";
        case ArtifactType::ModelPack: return "model_pack";
    }
    return "dataset";
}

/*
{
  "責務": { "ruleset_identity_text": "規則の同一性を canonical な文字列にする。envelope の rules_identity の1要素に使う（#457）" },
  "処理": [
    "<勝敗規則の名前>.v<規則の版> の形で書く（例: standard.v1）",
    "規則の版が0の規則は、識別できないため拒否する"
  ],
  "引数": { "rules": "規則の同一性" },
  "戻り値": { "string": "例: standard.v1" },
  "エラー": { "invalid_argument": "規則の版が0の時" }
}
*/
std::string ruleset_identity_text(const RulesetIdentity& rules) {
    if (rules.rules_version == 0) {
        throw std::invalid_argument("ruleset version must be 1 or later");
    }
    return std::string(game_variant_name(rules.variant)) + ".v" + std::to_string(rules.rules_version);
}

/*
{
  "責務": { "rules_identity_text": "規則の一覧を envelope の rules_identity の canonical な文字列にする（#457）" },
  "処理": [
    "各規則を ruleset_identity_text で書く",
    "同じ規則は1つにまとめ、文字列として昇順に並べ、+ で連ねる（例: misere.v1+standard.v1）",
    "一覧が空なら空文字列を返す。空は規則を持たないことを表し、fingerprint では空の値として扱う"
  ],
  "引数": { "rules": "規則の同一性の一覧（並びと重複は問わない）" },
  "戻り値": { "string": "canonical な文字列。空の一覧なら空文字列" },
  "エラー": { "invalid_argument": "規則の版が0の規則を含む時" },
  "補足": ["単独の規則の文字列は ruleset_identity_text と同じになるため、既存の fingerprint は変わらない"]
}
*/
std::string rules_identity_text(const std::vector<RulesetIdentity>& rules) {
    std::vector<std::string> names;
    names.reserve(rules.size());
    for (const RulesetIdentity& item : rules) names.push_back(ruleset_identity_text(item));
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    std::string out;
    for (const std::string& name : names) {
        if (!out.empty()) out += '+';
        out += name;
    }
    return out;
}

std::string canonical_envelope_text(const ArtifactEnvelope& envelope) {
    std::string text;
    put(text, "algorithm", kFingerprintAlgorithm);
    put(text, "schema_id", envelope.schema_id);
    put(text, "schema_version", std::to_string(envelope.schema_version));
    put(text, "type", artifact_type_name(envelope.type));
    put(text, "parents", canonical_parents(envelope.parents));
    put(text, "code_fingerprint", envelope.code_fingerprint);
    put(text, "config_fingerprint", envelope.config_fingerprint);
    put(text, "rules_identity", rules_identity_text(envelope.rules_identity));
    put(text, "board_size",
        envelope.board_size ? std::to_string(*envelope.board_size) : std::string("-"));
    return text;
}

std::string compute_envelope_fingerprint(const ArtifactEnvelope& envelope) {
    return fingerprint_bytes(canonical_envelope_text(envelope));
}

void validate_envelope(const ArtifactEnvelope& envelope) {
    if (envelope.schema_id.empty()) {
        throw std::invalid_argument("artifact envelope requires schema_id");
    }
    if (envelope.fingerprint != compute_envelope_fingerprint(envelope)) {
        throw std::invalid_argument("artifact envelope fingerprint does not match its content");
    }
    check_parent_refs(envelope);
}

std::optional<ArtifactType> artifact_type_from_name(std::string_view name) noexcept {
    // 全種類を走査し、artifact_type_name と一致するものを返す
    constexpr ArtifactType kAll[] = {
        ArtifactType::Dataset,         ArtifactType::DatasetRecipe,  ArtifactType::TrainingRun,
        ArtifactType::Model,           ArtifactType::Book,           ArtifactType::Tree,
        ArtifactType::AIPackage,       ArtifactType::FullEngine,     ArtifactType::LeagueEvaluation,
        ArtifactType::Benchmark,       ArtifactType::PromotionDecision, ArtifactType::ModelPack,
    };
    for (const ArtifactType type : kAll) {
        if (artifact_type_name(type) == name) return type;
    }
    return std::nullopt;
}

ArtifactEnvelope migrate_envelope(
    const ArtifactEnvelope& source,
    std::uint32_t new_schema_version,
    std::string_view new_schema_id) {
    // 移行元が壊れていれば移行しない
    validate_envelope(source);
    if (new_schema_version <= source.schema_version) {
        throw std::invalid_argument("migration must raise the schema version");
    }

    // 移行元を唯一の親にし、既存の envelope は触らない
    ArtifactEnvelope migrated;
    migrated.schema_id = new_schema_id.empty() ? source.schema_id : std::string(new_schema_id);
    migrated.schema_version = new_schema_version;
    migrated.type = source.type;
    migrated.parents.push_back(ArtifactRef{source.type, source.fingerprint, std::nullopt});
    migrated.code_fingerprint = source.code_fingerprint;
    migrated.config_fingerprint = source.config_fingerprint;
    migrated.rules_identity = source.rules_identity;
    migrated.board_size = source.board_size;
    migrated.fingerprint = compute_envelope_fingerprint(migrated);
    return migrated;
}

void check_provenance_graph(const std::vector<ArtifactEnvelope>& envelopes) {
    // fingerprint から添字への対応。重複は拒否する
    std::map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < envelopes.size(); ++i) {
        validate_envelope(envelopes[i]);
        if (!index.emplace(envelopes[i].fingerprint, i).second) {
            throw std::invalid_argument("artifact envelope fingerprint is duplicated");
        }
    }

    // 親から子へ辿る DFS。0 は未訪問、1 は探索中、2 は完了
    std::vector<int> state(envelopes.size(), 0);
    for (std::size_t start = 0; start < envelopes.size(); ++start) {
        if (state[start] != 0) continue;
        std::vector<std::pair<std::size_t, std::size_t>> stack{{start, 0}};
        state[start] = 1;
        while (!stack.empty()) {
            auto& [node, next] = stack.back();
            const auto& parents = envelopes[node].parents;
            if (next == parents.size()) {
                state[node] = 2;
                stack.pop_back();
                continue;
            }
            const std::string& parent_fp = parents[next].fingerprint;
            ++next;
            const auto found = index.find(parent_fp);
            if (found == index.end()) {
                throw std::invalid_argument("artifact parent is not in the provenance set");
            }
            const std::size_t parent = found->second;
            if (state[parent] == 1) {
                throw std::invalid_argument("artifact provenance contains a cycle");
            }
            if (state[parent] == 0) {
                state[parent] = 1;
                stack.push_back({parent, 0});
            }
        }
    }
}


std::vector<std::string> provenance_lineage(
    const std::vector<ArtifactEnvelope>& envelopes,
    std::string_view root_fingerprint) {
    // 先に集合全体を検査する。欠けた親や循環があれば、系譜を返さない
    check_provenance_graph(envelopes);
    std::map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < envelopes.size(); ++i) {
        index.emplace(envelopes[i].fingerprint, i);
    }
    const auto root_found = index.find(std::string(root_fingerprint));
    if (root_found == index.end()) {
        throw std::invalid_argument("lineage root is not in the provenance set");
    }
    const std::size_t root = root_found->second;

    // 親を先に積む後順の DFS。同じ祖先は visited で1回だけ通す
    std::vector<std::string> ordered;
    std::set<std::size_t> visited{root};
    std::vector<std::pair<std::size_t, std::size_t>> stack{{root, 0}};
    while (!stack.empty()) {
        const std::size_t node = stack.back().first;
        const std::size_t next = stack.back().second;
        const auto& parents = envelopes[node].parents;
        if (next == parents.size()) {
            if (node != root) ordered.push_back(envelopes[node].fingerprint);
            stack.pop_back();
            continue;
        }
        stack.back().second = next + 1;
        const auto found = index.find(parents[next].fingerprint);
        if (found == index.end()) {
            throw std::invalid_argument("artifact parent is not in the provenance set");
        }
        if (visited.insert(found->second).second) {
            stack.push_back({found->second, 0});
        }
    }
    return ordered;
}

std::vector<ArtifactType> provenance_lineage_types(
    const std::vector<ArtifactEnvelope>& envelopes,
    std::string_view root_fingerprint) {
    const std::vector<std::string> ancestors = provenance_lineage(envelopes, root_fingerprint);
    std::map<std::string, ArtifactType> type_of;
    for (const ArtifactEnvelope& envelope : envelopes) {
        type_of.emplace(envelope.fingerprint, envelope.type);
    }
    // 祖先を先に、根を最後に並べ、種類を初めての出現順に重複なく返す
    std::vector<ArtifactType> types;
    const auto add_type = [&types](ArtifactType type) {
        if (std::find(types.begin(), types.end(), type) == types.end()) types.push_back(type);
    };
    for (const std::string& fingerprint : ancestors) add_type(type_of.at(fingerprint));
    add_type(type_of.at(std::string(root_fingerprint)));
    return types;
}


void check_rules_compatibility(const std::vector<ArtifactEnvelope>& envelopes) {
    // 集合の形と親の存在は先に検査する
    check_provenance_graph(envelopes);
    std::map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < envelopes.size(); ++i) {
        index.emplace(envelopes[i].fingerprint, i);
    }
    for (const ArtifactEnvelope& child : envelopes) {
        for (const ArtifactRef& parent_ref : child.parents) {
            const ArtifactEnvelope& parent = envelopes[index.at(parent_ref.fingerprint)];
            const std::string parent_rules = rules_identity_text(parent.rules_identity);
            const std::string child_rules = rules_identity_text(child.rules_identity);
            if (parent_rules != child_rules) {
                throw std::invalid_argument(
                    "artifact parent and child use different rules: " + parent_rules + " and " + child_rules);
            }
        }
    }
}


namespace {

// JSON の文字列にする（引用符・逆斜線・制御文字をエスケープする）
std::string json_text(const std::string& value) {
    std::string out = "\"";
    for (const char raw : value) {
        const auto ch = static_cast<unsigned char>(raw);
        if (raw == '"') out += "\\\"";
        else if (raw == '\\') out += "\\\\";
        else if (ch < 0x20) {
            static const char* hex = "0123456789abcdef";
            out += "\\u00";
            out += hex[ch >> 4];
            out += hex[ch & 0x0f];
        } else out += raw;
    }
    return out + "\"";
}

// 空の項目は null にする
std::string json_optional_text(const std::string& value) {
    return value.empty() ? std::string("null") : json_text(value);
}

bool is_digits(const std::string& text, std::size_t from, std::size_t count) {
    for (std::size_t i = from; i < from + count; ++i) {
        if (text[i] < '0' || text[i] > '9') return false;
    }
    return true;
}

}  // namespace

void validate_provenance(const ArtifactProvenance& provenance) {
    const std::string& when = provenance.created_at;
    if (!when.empty()) {
        // YYYY-MM-DDTHH:MM:SSZ の 20 文字の形だけを受け付ける（時刻の範囲までは検査しない）
        const bool shaped = when.size() == 20 && is_digits(when, 0, 4) && when[4] == '-' &&
                            is_digits(when, 5, 2) && when[7] == '-' && is_digits(when, 8, 2) &&
                            when[10] == 'T' && is_digits(when, 11, 2) && when[13] == ':' &&
                            is_digits(when, 14, 2) && when[16] == ':' && is_digits(when, 17, 2) &&
                            when[19] == 'Z';
        if (!shaped) {
            throw std::invalid_argument("provenance created_at must be YYYY-MM-DDTHH:MM:SSZ");
        }
    }
    for (const std::string* text : {&provenance.license, &provenance.source}) {
        if (text->size() > 256) {
            throw std::invalid_argument("provenance text is too long");
        }
        for (const char raw : *text) {
            if (static_cast<unsigned char>(raw) < 0x20) {
                throw std::invalid_argument("provenance text must not contain control characters");
            }
        }
    }
}

std::string artifact_metadata_json(
    const ArtifactEnvelope& envelope,
    const ArtifactProvenance& provenance) {
    validate_provenance(provenance);
    std::string out = "{\"format\":\"kadoka.artifact_record.v1\"" +
                      std::string(",\"schema_id\":") + json_text(envelope.schema_id) +
                      ",\"schema_version\":" + std::to_string(envelope.schema_version) +
                      ",\"type\":" + json_text(std::string(artifact_type_name(envelope.type))) +
                      ",\"fingerprint\":" + json_text(envelope.fingerprint) +
                      ",\"code_fingerprint\":" + json_optional_text(envelope.code_fingerprint) +
                      ",\"config_fingerprint\":" + json_optional_text(envelope.config_fingerprint) +
                      ",\"rules_identity\":" + json_optional_text(rules_identity_text(envelope.rules_identity)) +
                      ",\"board_size\":" +
                      (envelope.board_size ? std::to_string(*envelope.board_size) : std::string("null")) +
                      ",\"parents\":[";
    for (std::size_t i = 0; i < envelope.parents.size(); ++i) {
        const ArtifactRef& parent = envelope.parents[i];
        if (i > 0) out += ",";
        out += "{\"type\":" + json_text(std::string(artifact_type_name(parent.type))) +
               ",\"fingerprint\":" + json_text(parent.fingerprint) + ",\"locator\":" +
               (parent.locator ? json_text(*parent.locator) : std::string("null")) + "}";
    }
    out += "],\"provenance\":{\"created_at\":" + json_optional_text(provenance.created_at) +
           ",\"license\":" + json_optional_text(provenance.license) +
           ",\"source\":" + json_optional_text(provenance.source) + "}}";
    return out;
}


std::vector<ArtifactType> missing_lineage_types(
    const std::vector<ArtifactEnvelope>& envelopes,
    std::string_view root_fingerprint,
    const std::vector<ArtifactType>& required) {
    const std::vector<ArtifactType> present = provenance_lineage_types(envelopes, root_fingerprint);
    std::vector<ArtifactType> missing;
    for (const ArtifactType type : required) {
        const bool found = std::find(present.begin(), present.end(), type) != present.end();
        if (!found && std::find(missing.begin(), missing.end(), type) == missing.end()) {
            missing.push_back(type);
        }
    }
    return missing;
}

void require_lineage_types(
    const std::vector<ArtifactEnvelope>& envelopes,
    std::string_view root_fingerprint,
    const std::vector<ArtifactType>& required) {
    const std::vector<ArtifactType> missing = missing_lineage_types(envelopes, root_fingerprint, required);
    if (missing.empty()) return;
    std::string names;
    for (const ArtifactType type : missing) {
        if (!names.empty()) names += ", ";
        names += std::string(artifact_type_name(type));
    }
    throw std::invalid_argument("artifact lineage is missing required types: " + names);
}


namespace {

// 必須の項目を取り出す。無ければ拒否する
const JsonValue& required_member(const JsonValue& object, std::string_view key) {
    const JsonValue* found = object.find(key);
    if (found == nullptr) {
        throw std::invalid_argument("artifact record is missing " + std::string(key));
    }
    return *found;
}

std::string text_member(const JsonValue& object, std::string_view key) {
    const JsonValue& value = required_member(object, key);
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("artifact record " + std::string(key) + " must be a string");
    }
    return value.string;
}

// null は空の文字列として読む（writer の json_optional_text と対応する）
std::string nullable_text_member(const JsonValue& object, std::string_view key) {
    const JsonValue& value = required_member(object, key);
    if (value.kind == JsonValue::Kind::Null) return {};
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("artifact record " + std::string(key) + " must be a string or null");
    }
    return value.string;
}

std::size_t unsigned_member(const JsonValue& object, std::string_view key) {
    const JsonValue& value = required_member(object, key);
    if (value.kind != JsonValue::Kind::Number || value.number_token.empty() ||
        value.number_token.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument("artifact record " + std::string(key) + " must be a non-negative integer");
    }
    return static_cast<std::size_t>(std::stoull(value.number_token));
}

}  // namespace

namespace {

// 知らない項目は拒否する（読み手が知らない意味を黙って捨てないため・#400）
void require_known_keys(const JsonValue& object, const std::set<std::string>& known, const char* where) {
    for (const auto& [key, value] : object.object) {
        static_cast<void>(value);
        if (known.count(key) == 0) {
            throw std::invalid_argument(std::string("artifact record has an unknown key in ") + where + ": " + key);
        }
    }
}

/*
{
  "責務": { "parse_rules_identity_text": "記録の rules_identity の文字列を規則の一覧に戻す（#457）" },
  "処理": [
    "空文字列は規則を持たない（空の一覧）",
    "+ で区切った各要素を <勝敗規則の名前>.v<版> として読む。版は 1 以上の10進数（先頭の0は不可）",
    "読んだ一覧を rules_identity_text で書き直し、元の文字列と一致しない時は拒否する（順序・重複の違いで fingerprint がずれるのを防ぐ）"
  ],
  "引数": { "text": "記録の rules_identity の値" },
  "戻り値": { "vector<RulesetIdentity>": "読んだ規則の一覧" },
  "エラー": { "invalid_argument": "形式が不正・未知の勝敗規則・正規の並びでない時" },
  "補足": ["fail-closed にするため、知らない形式は推測せず拒否する"]
}
*/
std::vector<RulesetIdentity> parse_rules_identity_text(const std::string& text) {
    std::vector<RulesetIdentity> rules;
    if (text.empty()) return rules;
    std::size_t start = 0;
    while (true) {
        const std::size_t end = text.find('+', start);
        const std::string part = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
        const std::size_t dot = part.rfind(".v");
        if (dot == std::string::npos || dot == 0) {
            throw std::invalid_argument("artifact record rules_identity has an invalid form");
        }
        const std::string digits = part.substr(dot + 2);
        const bool numeric = !digits.empty() && digits.size() <= 9 && digits.front() != '0' &&
                             digits.find_first_not_of("0123456789") == std::string::npos;
        if (!numeric) {
            throw std::invalid_argument("artifact record rules_identity has an invalid version");
        }
        RulesetIdentity identity;
        identity.variant = parse_game_variant(part.substr(0, dot));
        identity.rules_version = static_cast<std::uint32_t>(std::stoul(digits));
        rules.push_back(identity);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (rules_identity_text(rules) != text) {
        throw std::invalid_argument("artifact record rules_identity must be in canonical form");
    }
    return rules;
}

}  // namespace

ArtifactRecord parse_artifact_record_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("artifact record must be a JSON object");
    }
    require_known_keys(root,
                       {"format", "schema_id", "schema_version", "type", "fingerprint", "code_fingerprint",
                        "config_fingerprint", "rules_identity", "board_size", "parents", "provenance"},
                       "the record");
    if (text_member(root, "format") != "kadoka.artifact_record.v1") {
        throw std::invalid_argument("unsupported artifact record format");
    }

    ArtifactRecord record;
    ArtifactEnvelope& envelope = record.envelope;
    envelope.schema_id = text_member(root, "schema_id");
    envelope.schema_version = static_cast<std::uint32_t>(unsigned_member(root, "schema_version"));
    const std::optional<ArtifactType> type = artifact_type_from_name(text_member(root, "type"));
    if (!type) {
        throw std::invalid_argument("artifact record has an unknown type");
    }
    envelope.type = *type;
    envelope.fingerprint = text_member(root, "fingerprint");
    envelope.code_fingerprint = nullable_text_member(root, "code_fingerprint");
    envelope.config_fingerprint = nullable_text_member(root, "config_fingerprint");
    envelope.rules_identity = parse_rules_identity_text(nullable_text_member(root, "rules_identity"));
    const JsonValue& board = required_member(root, "board_size");
    if (board.kind != JsonValue::Kind::Null) {
        envelope.board_size = unsigned_member(root, "board_size");
    }

    const JsonValue& parents = required_member(root, "parents");
    if (parents.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("artifact record parents must be an array");
    }
    for (const JsonValue& item : parents.array) {
        if (item.kind != JsonValue::Kind::Object) {
            throw std::invalid_argument("artifact record parent must be an object");
        }
        require_known_keys(item, {"type", "fingerprint", "locator"}, "a parent");
        const std::optional<ArtifactType> parent_type = artifact_type_from_name(text_member(item, "type"));
        if (!parent_type) {
            throw std::invalid_argument("artifact record parent has an unknown type");
        }
        ArtifactRef ref;
        ref.type = *parent_type;
        ref.fingerprint = text_member(item, "fingerprint");
        const std::string locator = nullable_text_member(item, "locator");
        if (!locator.empty()) ref.locator = locator;
        envelope.parents.push_back(std::move(ref));
    }

    const JsonValue& provenance = required_member(root, "provenance");
    if (provenance.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("artifact record provenance must be an object");
    }
    require_known_keys(provenance, {"created_at", "license", "source"}, "provenance");
    record.provenance.created_at = nullable_text_member(provenance, "created_at");
    record.provenance.license = nullable_text_member(provenance, "license");
    record.provenance.source = nullable_text_member(provenance, "source");

    // 読んだ内容から fingerprint を計算し直して照合する。書き換えられていれば、ここで拒否する
    validate_envelope(envelope);
    validate_provenance(record.provenance);
    return record;
}

std::set<std::string> protected_artifacts(
    const std::vector<ArtifactEnvelope>& envelopes,
    const std::vector<std::string>& roots) {
    check_provenance_graph(envelopes);
    std::set<std::string> kept;
    for (const std::string& root : roots) {
        // 根自身と、その系譜（祖先）を守る。系譜は provenance_lineage と同じ検査を通る
        kept.insert(root);
        for (const std::string& ancestor : provenance_lineage(envelopes, root)) {
            kept.insert(ancestor);
        }
    }
    return kept;
}

std::vector<std::string> collectable_artifacts(
    const std::vector<ArtifactEnvelope>& envelopes,
    const std::vector<std::string>& roots) {
    const std::set<std::string> kept = protected_artifacts(envelopes, roots);
    std::vector<std::string> collectable;
    for (const ArtifactEnvelope& envelope : envelopes) {
        if (kept.count(envelope.fingerprint) == 0) {
            collectable.push_back(envelope.fingerprint);
        }
    }
    return collectable;
}

void check_schema_supported(const ArtifactEnvelope& envelope, SchemaSupport support) {
    if (support.min_version > support.max_version) {
        throw std::invalid_argument("reader schema support range is empty");
    }
    if (envelope.schema_version < support.min_version) {
        throw std::invalid_argument("artifact schema is older than this reader supports; migrate it first");
    }
    if (envelope.schema_version > support.max_version) {
        throw std::invalid_argument("artifact schema is newer than this reader supports");
    }
}

void check_generation_chain(
    const std::vector<ArtifactEnvelope>& envelopes,
    const std::vector<std::string>& generations) {
    check_provenance_graph(envelopes);
    std::map<std::string, const ArtifactEnvelope*> by_fingerprint;
    for (const ArtifactEnvelope& envelope : envelopes) {
        by_fingerprint.emplace(envelope.fingerprint, &envelope);
    }
    // 世代の位置（古い順）。同じ世代が2回現れたら拒否する
    std::map<std::string, std::size_t> position;
    for (std::size_t i = 0; i < generations.size(); ++i) {
        if (by_fingerprint.count(generations[i]) == 0) {
            throw std::invalid_argument("generation is not in the envelope set");
        }
        if (!position.emplace(generations[i], i).second) {
            throw std::invalid_argument("generation appears more than once in the chain");
        }
    }
    for (std::size_t i = 0; i < generations.size(); ++i) {
        const ArtifactEnvelope& generation = *by_fingerprint.at(generations[i]);
        bool links_previous = i == 0;
        for (const ArtifactRef& parent : generation.parents) {
            const auto found = position.find(parent.fingerprint);
            if (found == position.end()) continue;  // 世代の外の成果物（データなど）は鎖の検査の対象外
            // 未来の世代を親に持つと、自己教師の循環になる
            if (found->second >= i) {
                throw std::invalid_argument("generation refers to a later or the same generation");
            }
            if (i > 0 && found->second == i - 1) links_previous = true;
        }
        if (!links_previous) {
            throw std::invalid_argument("generation chain is broken: it does not descend from the previous one");
        }
    }
}

std::vector<std::string> provenance_report(
    const std::vector<ArtifactEnvelope>& envelopes,
    std::string_view root_fingerprint) {
    check_provenance_graph(envelopes);
    std::map<std::string, const ArtifactEnvelope*> by_fingerprint;
    for (const ArtifactEnvelope& envelope : envelopes) {
        by_fingerprint.emplace(envelope.fingerprint, &envelope);
    }
    const auto root_found = by_fingerprint.find(std::string(root_fingerprint));
    if (root_found == by_fingerprint.end()) {
        throw std::invalid_argument("report root is not in the provenance set");
    }

    // 根から親へ字下げして並べる。展開済みの成果物は、2 回目以降は参照だけを書く
    std::vector<std::string> lines;
    std::set<std::string> expanded;
    const std::function<void(const ArtifactEnvelope&, std::size_t)> visit =
        [&](const ArtifactEnvelope& node, std::size_t depth) {
            std::string line(depth * 2, ' ');
            line += std::string(artifact_type_name(node.type)) + " " + node.fingerprint;
            const std::string rules = rules_identity_text(node.rules_identity);
            if (!rules.empty()) line += " rules=" + rules;
            if (node.board_size) line += " board=" + std::to_string(*node.board_size);
            if (!expanded.insert(node.fingerprint).second) {
                lines.push_back(line + " (see above)");
                return;
            }
            lines.push_back(line);
            for (const ArtifactRef& parent : node.parents) {
                const ArtifactEnvelope& next = *by_fingerprint.at(parent.fingerprint);
                if (parent.locator) {
                    // 場所は報告の末尾に付ける。fingerprint の対象ではない
                    const std::size_t before = lines.size();
                    visit(next, depth + 1);
                    lines[before] += " at " + *parent.locator;
                } else {
                    visit(next, depth + 1);
                }
            }
        };
    visit(*root_found->second, 0);
    return lines;
}

std::vector<std::string> retention_roots(
    const std::vector<std::string>& aliases,
    const std::vector<std::string>& generations,
    std::size_t keep_last) {
    std::vector<std::string> roots;
    const auto add_once = [&roots](const std::string& fingerprint) {
        if (std::find(roots.begin(), roots.end(), fingerprint) == roots.end()) roots.push_back(fingerprint);
    };
    for (const std::string& alias : aliases) add_once(alias);
    const std::size_t count = std::min(keep_last, generations.size());
    for (std::size_t i = generations.size() - count; i < generations.size(); ++i) {
        add_once(generations[i]);
    }
    return roots;
}

void require_teacher_pin(const ArtifactEnvelope& distilled, const std::string& teacher_fingerprint) {
    const bool pinned = std::any_of(distilled.parents.begin(), distilled.parents.end(), [&](const ArtifactRef& parent) {
        return parent.type == ArtifactType::Model && parent.fingerprint == teacher_fingerprint;
    });
    if (!pinned) {
        throw std::invalid_argument("distilled artifact does not pin the expected teacher model");
    }
}

ArtifactEnvelope make_next_generation(
    const ArtifactEnvelope& base,
    const std::string& new_config_fingerprint,
    const std::vector<ArtifactRef>& extra_parents) {
    validate_envelope(base);
    if (!is_valid_fingerprint(new_config_fingerprint)) {
        throw std::invalid_argument("new generation config fingerprint has an invalid form");
    }
    if (new_config_fingerprint == base.config_fingerprint) {
        throw std::invalid_argument("a new generation must change its config; the base would be the same content");
    }
    ArtifactEnvelope next;
    next.schema_id = base.schema_id;
    next.schema_version = base.schema_version;
    next.type = base.type;
    next.parents.push_back(ArtifactRef{base.type, base.fingerprint, std::nullopt});
    next.parents.insert(next.parents.end(), extra_parents.begin(), extra_parents.end());
    next.code_fingerprint = base.code_fingerprint;
    next.config_fingerprint = new_config_fingerprint;
    next.rules_identity = base.rules_identity;
    next.board_size = base.board_size;
    next.fingerprint = compute_envelope_fingerprint(next);
    return next;
}

std::pair<std::vector<std::string>, std::vector<std::string>> plan_schema_migrations(
    const std::vector<ArtifactEnvelope>& envelopes,
    SchemaSupport support) {
    if (support.min_version > support.max_version) {
        throw std::invalid_argument("reader schema support range is empty");
    }
    std::vector<std::string> needs_migration;
    std::vector<std::string> unsupported;
    for (const ArtifactEnvelope& envelope : envelopes) {
        if (envelope.schema_version < support.min_version) {
            needs_migration.push_back(envelope.fingerprint);
        } else if (envelope.schema_version > support.max_version) {
            unsupported.push_back(envelope.fingerprint);
        }
    }
    return {needs_migration, unsupported};
}

}  // namespace kadoka::othello
