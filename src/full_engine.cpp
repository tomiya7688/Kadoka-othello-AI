#include "kadoka_othello/full_engine.hpp"

#include <algorithm>
#include <stdexcept>

#include "kadoka_othello/artifact_fingerprint.hpp"

namespace kadoka::othello {
namespace {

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
    std::string rules;
    for (const std::string& name : sorted_rulesets(spec.variants)) {
        if (!rules.empty()) rules += "+";
        rules += name;
    }
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.full_engine";
    envelope.schema_version = 1;
    envelope.type = ArtifactType::FullEngine;
    envelope.parents = parents;
    envelope.code_fingerprint = code_fingerprint;
    envelope.config_fingerprint = config;
    envelope.rules_identity = rules;
    // 盤面は 1 つの大きさの時だけ書く。複数の大きさを対応するエンジンは、盤面に依らない扱いにする
    envelope.board_size = sizes.size() == 1 ? std::optional<std::size_t>(sizes.front()) : std::nullopt;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

}  // namespace kadoka::othello
