#include "kadoka_othello/full_engine.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <set>
#include <stdexcept>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello {
namespace {

// フルエンジン宣言の schema の識別名と版（#109）
const char* const kManifestSchema = "kadoka.full_engine_manifest";
constexpr std::size_t kManifestSchemaVersion = 1;

// キーと値を長さ付きで書く（区切りの位置で別の内容と混ざらないため）
std::string field(const std::string& key, const std::string& value) {
    return std::to_string(key.size()) + ":" + key + "=" + std::to_string(value.size()) + ":" + value + "\n";
}

std::string ruleset_text(const RulesetIdentity& rules) {
    return std::string(game_variant_name(rules.variant)) + ".v" + std::to_string(rules.rules_version);
}

void require_fp(const std::string& value, const char* what) {
    if (!is_valid_fingerprint(value)) {
        throw std::invalid_argument(std::string(what) + " has an invalid form");
    }
}

void validate_spec(const FullEngineSpec& spec) {
    if (spec.engine_id.empty() || spec.engine_version.empty()) {
        throw std::invalid_argument("full engine requires an id and a version");
    }
    require_fp(spec.package_fingerprint, "package_fingerprint");
    if (!spec.config_fingerprint.empty()) require_fp(spec.config_fingerprint, "config_fingerprint");
    if (spec.variants.empty()) {
        throw std::invalid_argument("full engine must support at least one variant");
    }
    if (spec.board_sizes.empty()) {
        throw std::invalid_argument("full engine must support at least one board size");
    }
}

// 規則の一覧を、並べ替えた文字列の並びにする
std::vector<std::string> sorted_rulesets(const std::vector<RulesetIdentity>& variants) {
    std::vector<std::string> names;
    for (const RulesetIdentity& rules : variants) names.push_back(ruleset_text(rules));
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

std::vector<std::size_t> sorted_sizes(const std::vector<std::size_t>& sizes) {
    std::vector<std::size_t> sorted = sizes;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
    return sorted;
}

// "<名前>.v<版>" の文字列を規則の同一性に戻す。ruleset_identity_text の逆写像（#109）
RulesetIdentity parse_ruleset_text(const std::string& text) {
    const std::size_t split = text.rfind(".v");
    if (split == std::string::npos || split == 0) {
        throw std::invalid_argument("ruleset must be <name>.v<version>: " + text);
    }
    const std::string version_text = text.substr(split + 2);
    if (version_text.empty() || version_text.size() > 9 ||
        !std::all_of(version_text.begin(), version_text.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
        throw std::invalid_argument("ruleset version must be a number: " + text);
    }
    RulesetIdentity rules;
    rules.variant = parse_game_variant(text.substr(0, split));
    rules.rules_version = static_cast<std::uint32_t>(std::stoul(version_text));
    if (rules.rules_version == 0) {
        throw std::invalid_argument("ruleset version must be 1 or more: " + text);
    }
    return rules;
}

}  // namespace

std::string full_engine_fingerprint(const FullEngineSpec& spec) {
    validate_spec(spec);
    std::string text;
    text += field("engine_id", spec.engine_id);
    text += field("engine_version", spec.engine_version);
    text += field("package", spec.package_fingerprint);
    text += field("config", spec.config_fingerprint.empty() ? std::string("none") : spec.config_fingerprint);
    for (const std::string& name : sorted_rulesets(spec.variants)) text += field("variant", name);
    for (const std::size_t size : sorted_sizes(spec.board_sizes)) text += field("board_size", std::to_string(size));
    return fingerprint_bytes("kadoka.full_engine.v1\n" + text);
}

ArtifactEnvelope make_full_engine_envelope(
    const FullEngineSpec& spec,
    const std::string& code_fingerprint,
    const std::vector<ArtifactRef>& parents) {
    const std::string config = full_engine_fingerprint(spec);  // 検査を兼ねる
    require_fp(code_fingerprint, "code_fingerprint");
    const bool has_package = std::any_of(parents.begin(), parents.end(), [&](const ArtifactRef& parent) {
        return parent.type == ArtifactType::AIPackage && parent.fingerprint == spec.package_fingerprint;
    });
    if (!has_package) {
        throw std::invalid_argument("full engine must name its AI package as a parent");
    }
    const std::vector<std::size_t> sizes = sorted_sizes(spec.board_sizes);
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.full_engine";
    envelope.schema_version = 1;
    envelope.type = ArtifactType::FullEngine;
    envelope.parents = parents;
    envelope.code_fingerprint = code_fingerprint;
    envelope.config_fingerprint = config;
    envelope.rules_identity = spec.variants;
    // 盤面は 1 つの大きさの時だけ書く。複数の大きさを対応するエンジンは、盤面に依らない扱いにする
    envelope.board_size = sizes.size() == 1 ? std::optional<std::size_t>(sizes.front()) : std::nullopt;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

std::string serialize_full_engine_manifest(const FullEngineSpec& spec) {
    const std::string fingerprint = full_engine_fingerprint(spec);  // 検査を兼ねる
    std::string out = "{";
    out += "\"schema\":" + json_quote(kManifestSchema) + ",";
    out += "\"schema_version\":" + std::to_string(kManifestSchemaVersion) + ",";
    out += "\"engine_id\":" + json_quote(spec.engine_id) + ",";
    out += "\"engine_version\":" + json_quote(spec.engine_version) + ",";
    out += "\"package_fingerprint\":" + json_quote(spec.package_fingerprint) + ",";
    out += "\"config_fingerprint\":" +
           (spec.config_fingerprint.empty() ? std::string("null") : json_quote(spec.config_fingerprint)) + ",";
    out += "\"variants\":[";
    const std::vector<std::string> rulesets = sorted_rulesets(spec.variants);
    for (std::size_t i = 0; i < rulesets.size(); ++i) {
        out += (i == 0 ? "" : ",") + json_quote(rulesets[i]);
    }
    out += "],\"board_sizes\":[";
    const std::vector<std::size_t> sizes = sorted_sizes(spec.board_sizes);
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        out += (i == 0 ? "" : ",") + std::to_string(sizes[i]);
    }
    out += "],\"fingerprint\":" + json_quote(fingerprint);
    out += "}";
    return out;
}

FullEngineSpec parse_full_engine_manifest(std::string_view json) {
    const JsonValue root = parse_json_strict(json);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("full engine manifest must be a JSON object");
    }
    const std::set<std::string> known{"schema", "schema_version", "engine_id", "engine_version",
                                      "package_fingerprint", "config_fingerprint", "variants",
                                      "board_sizes", "fingerprint"};
    for (const auto& entry : root.object) {
        if (known.count(entry.first) == 0) {
            throw std::invalid_argument("unknown key in full engine manifest: " + entry.first);
        }
    }
    if (json_string_of(json_member(root, "schema"), "schema") != kManifestSchema) {
        throw std::invalid_argument("full engine manifest has an unknown schema");
    }
    if (json_uint64(json_member(root, "schema_version"), "schema_version") != kManifestSchemaVersion) {
        throw std::invalid_argument("full engine manifest has an unsupported schema_version");
    }
    FullEngineSpec spec;
    spec.engine_id = json_string_of(json_member(root, "engine_id"), "engine_id");
    spec.engine_version = json_string_of(json_member(root, "engine_version"), "engine_version");
    spec.package_fingerprint = json_string_of(json_member(root, "package_fingerprint"), "package_fingerprint");
    const JsonValue& config = json_member(root, "config_fingerprint");
    if (config.kind != JsonValue::Kind::Null) {
        spec.config_fingerprint = json_string_of(config, "config_fingerprint");
    }
    for (const JsonValue& rules : json_array_of(json_member(root, "variants"), "variants")) {
        spec.variants.push_back(parse_ruleset_text(json_string_of(rules, "variants")));
    }
    for (const JsonValue& size : json_array_of(json_member(root, "board_sizes"), "board_sizes")) {
        spec.board_sizes.push_back(static_cast<std::size_t>(json_uint64(size, "board_sizes")));
    }
    const std::string declared = json_string_of(json_member(root, "fingerprint"), "fingerprint");
    const std::string actual = full_engine_fingerprint(spec);  // 必須項目と形式もここで検査する
    if (declared != actual) {
        throw std::invalid_argument("full engine manifest fingerprint does not match its content");
    }
    return spec;
}

void require_full_engine_package(const FullEngineSpec& spec, const AIPackageManifest& package) {
    validate_spec(spec);
    if (effective_manifest_identity(package) != spec.package_fingerprint) {
        throw std::invalid_argument("full engine package fingerprint does not match the loaded package");
    }
    for (const std::size_t size : spec.board_sizes) {
        if (std::find(package.board_sizes.begin(), package.board_sizes.end(), size) == package.board_sizes.end()) {
            throw std::invalid_argument("full engine board size is not supported by its package");
        }
    }
}

}  // namespace kadoka::othello
