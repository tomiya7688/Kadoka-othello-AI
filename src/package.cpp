#include "kadoka_othello/package.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello {
namespace {

// 盤面の一辺の上限。これを超える宣言は読み込みで拒否する
constexpr std::size_t kMaxManifestBoardSize = 64;

// v2 で許すトップレベルキー。これ以外は拒否する（fail closed）
const std::set<std::string> kV2TopLevelKeys{
    "schema_version", "id", "name", "version", "protocol_version",
    "interface", "entry", "model", "metadata", "capability",
    "capabilities", "transport", "executable", "timeout_ms", "extensions",
};

const std::set<std::string> kV2CapabilityKeys{
    "capability_version", "supported_board_sizes",
    "player_selectable_board_sizes", "supported_variants", "roles",
};

std::string read_all(const std::string& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("failed to open AI manifest: " + path);
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

const JsonValue& require_object(const JsonValue& value, const char* what) {
    if (value.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument(std::string(what) + " must be a JSON object");
    }
    return value;
}

const JsonValue& require_member(const JsonValue& object, const char* key) {
    const JsonValue* value = object.find(key);
    if (value == nullptr) {
        throw std::invalid_argument(std::string("AI manifest requires ") + key);
    }
    return *value;
}

std::string read_string(const JsonValue& value, const char* key) {
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument(std::string(key) + " must be a string");
    }
    return value.string;
}

std::size_t read_size(const JsonValue& value, const char* key) {
    const bool integral = value.kind == JsonValue::Kind::Number &&
                          value.number >= 0.0 &&
                          value.number == std::floor(value.number) &&
                          value.number <= 1e9;
    if (!integral) {
        throw std::invalid_argument(std::string(key) + " must be a non-negative integer");
    }
    return static_cast<std::size_t>(value.number);
}

std::vector<std::size_t> read_size_array(const JsonValue& value, const char* key) {
    if (value.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument(std::string(key) + " must be an array");
    }
    std::vector<std::size_t> out;
    for (const auto& item : value.array) {
        const std::size_t size = read_size(item, key);
        if (std::find(out.begin(), out.end(), size) != out.end()) {
            throw std::invalid_argument(std::string(key) + " has a duplicate entry");
        }
        out.push_back(size);
    }
    return out;
}

std::vector<std::string> read_string_array(const JsonValue& value, const char* key) {
    if (value.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument(std::string(key) + " must be an array");
    }
    std::vector<std::string> out;
    for (const auto& item : value.array) {
        std::string text = read_string(item, key);
        if (std::find(out.begin(), out.end(), text) != out.end()) {
            throw std::invalid_argument(std::string(key) + " has a duplicate entry");
        }
        out.push_back(std::move(text));
    }
    return out;
}

void reject_unknown_keys(const JsonValue& object, const std::set<std::string>& allowed, const char* where) {
    for (const auto& entry : object.object) {
        if (allowed.count(entry.first) == 0) {
            throw std::invalid_argument(std::string("unknown key in ") + where + ": " + entry.first);
        }
    }
}

AIRole parse_role(const std::string& value) {
    if (value == "player") return AIRole::Player;
    if (value == "benchmark") return AIRole::Benchmark;
    if (value == "teacher") return AIRole::Teacher;
    if (value == "relabeler") return AIRole::Relabeler;
    if (value == "trainer_support") return AIRole::TrainerSupport;
    throw std::invalid_argument("unknown AI role: " + value);
}

std::string_view role_name(AIRole role) {
    switch (role) {
        case AIRole::Player: return "player";
        case AIRole::Benchmark: return "benchmark";
        case AIRole::Teacher: return "teacher";
        case AIRole::Relabeler: return "relabeler";
        case AIRole::TrainerSupport: return "trainer_support";
    }
    return "unknown";
}

AIPackageInterface parse_interface(const std::string& value) {
    if (value == "native") return AIPackageInterface::Native;
    if (value == "dynamic_library") return AIPackageInterface::DynamicLibrary;
    if (value == "external_process") return AIPackageInterface::ExternalProcess;
    if (value == "python") return AIPackageInterface::Python;
    if (value == "network") return AIPackageInterface::Network;
    throw std::invalid_argument("unknown AI package interface: " + value);
}

/*
{
  "責務": { "validate_capability": "宣言の盤面・規則・役割が読み込みで受け入れられるかを確かめる" },
  "処理": [
    "版が 1 であることを確かめる",
    "対応盤面は空でなく、偶数で4以上・上限以下であることを確かめる",
    "選択可能な盤面は対応盤面の部分集合であることを確かめる",
    "対応規則と役割は空でないことを確かめる"
  ],
  "引数": { "capability": "確かめる宣言" },
  "エラー": { "invalid_argument": "どれかを満たさない時" }
}
*/
void validate_capability(const CapabilityDescriptor& capability) {
    if (capability.capability_version != 1) {
        throw std::invalid_argument("unsupported capability_version");
    }
    if (capability.supported_board_sizes.empty()) {
        throw std::invalid_argument("capability requires at least one supported board size");
    }
    const auto valid_size = [](std::size_t size) {
        return size >= 4 && size % 2 == 0 && size <= kMaxManifestBoardSize;
    };
    for (const std::size_t size : capability.supported_board_sizes) {
        if (!valid_size(size)) throw std::invalid_argument("supported board size must be even, at least 4 and at most 64");
    }
    for (const std::size_t size : capability.player_selectable_board_sizes) {
        if (std::find(capability.supported_board_sizes.begin(),
                      capability.supported_board_sizes.end(),
                      size) == capability.supported_board_sizes.end()) {
            throw std::invalid_argument("player selectable board size must be supported");
        }
    }
    if (capability.supported_variants.empty()) {
        throw std::invalid_argument("capability requires at least one supported variant");
    }
    if (capability.roles.empty()) {
        throw std::invalid_argument("capability requires at least one role");
    }
}

/*
{
  "責務": { "migrate_v1_capability": "v1 の board_sizes から v2 の宣言を作る（#445 の移行規則）" },
  "処理": [
    "対応盤面と選択可能盤面は board_sizes と同じにする",
    "対応規則は標準規則だけにする",
    "役割は全役割を許可する（v1 には役割の宣言が無いため）"
  ],
  "引数": { "board_sizes": "v1 の盤面一覧" },
  "戻り値": { "CapabilityDescriptor": "移行後の宣言" }
}
*/
CapabilityDescriptor migrate_v1_capability(const std::vector<std::size_t>& board_sizes) {
    CapabilityDescriptor capability;
    capability.supported_board_sizes = board_sizes;
    capability.player_selectable_board_sizes = board_sizes;
    capability.supported_variants = {GameVariant::Standard};
    capability.roles = {
        AIRole::Player,
        AIRole::Benchmark,
        AIRole::Teacher,
        AIRole::Relabeler,
        AIRole::TrainerSupport,
    };
    capability.capability_version = 1;
    return capability;
}

void parse_common(const JsonValue& root, AIPackageManifest& manifest) {
    manifest.id = read_string(require_member(root, "id"), "id");
    manifest.name = read_string(require_member(root, "name"), "name");
    manifest.version = read_string(require_member(root, "version"), "version");
    if (manifest.id.empty() || manifest.name.empty() || manifest.version.empty()) {
        throw std::invalid_argument("AI manifest requires id, name and version");
    }

    if (const JsonValue* value = root.find("protocol_version")) {
        manifest.protocol_version = read_size(*value, "protocol_version");
    }
    if (const JsonValue* value = root.find("interface")) {
        manifest.interface_type = parse_interface(read_string(*value, "interface"));
    }
    if (const JsonValue* value = root.find("entry")) {
        manifest.entry = read_string(*value, "entry");
    }
    if (const JsonValue* value = root.find("model")) {
        manifest.model = read_string(*value, "model");
    }
    if (const JsonValue* value = root.find("metadata")) {
        manifest.metadata = read_string(*value, "metadata");
    }
    if (const JsonValue* value = root.find("transport")) {
        manifest.transport = read_string(*value, "transport");
    }
    if (manifest.transport != "persistent" && manifest.transport != "legacy_oneshot") {
        throw std::invalid_argument("unknown AI transport: " + manifest.transport);
    }
    if (const JsonValue* value = root.find("executable")) {
        manifest.executable = read_string(*value, "executable");
    }
    if (const JsonValue* value = root.find("timeout_ms")) {
        manifest.timeout_ms = read_size(*value, "timeout_ms");
        if (manifest.timeout_ms == 0) {
            throw std::invalid_argument("timeout_ms must be greater than zero");
        }
    }
    if (const JsonValue* value = root.find("capabilities")) {
        manifest.capabilities = read_string_array(*value, "capabilities");
    }
}

void parse_v1(const JsonValue& root, AIPackageManifest& manifest) {
    manifest.schema_version = 1;
    if (const JsonValue* value = root.find("board_sizes")) {
        manifest.board_sizes = read_size_array(*value, "board_sizes");
    }
    manifest.capability = migrate_v1_capability(manifest.board_sizes);
    validate_capability(manifest.capability);
}

void parse_v2(const JsonValue& root, AIPackageManifest& manifest) {
    reject_unknown_keys(root, kV2TopLevelKeys, "AI manifest");
    manifest.schema_version = 2;

    const JsonValue& capability_json = require_object(require_member(root, "capability"), "capability");
    reject_unknown_keys(capability_json, kV2CapabilityKeys, "capability");

    CapabilityDescriptor capability;
    capability.capability_version = static_cast<std::uint32_t>(
        read_size(require_member(capability_json, "capability_version"), "capability_version"));
    capability.supported_board_sizes = read_size_array(
        require_member(capability_json, "supported_board_sizes"), "supported_board_sizes");
    capability.player_selectable_board_sizes = read_size_array(
        require_member(capability_json, "player_selectable_board_sizes"), "player_selectable_board_sizes");
    for (const std::string& variant : read_string_array(
             require_member(capability_json, "supported_variants"), "supported_variants")) {
        capability.supported_variants.push_back(parse_game_variant(variant));
    }
    for (const std::string& role : read_string_array(require_member(capability_json, "roles"), "roles")) {
        capability.roles.push_back(parse_role(role));
    }
    validate_capability(capability);

    manifest.capability = capability;
    manifest.board_sizes = capability.supported_board_sizes;
    if (const JsonValue* value = root.find("extensions")) {
        // extensions は読むが意味を持たない。未知の拡張を無視できるように型だけ確かめる
        require_object(*value, "extensions");
    }
}

std::string render_size_array(const std::vector<std::size_t>& values) {
    std::string out = "[";
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (index > 0) out += ", ";
        out += std::to_string(values[index]);
    }
    return out + "]";
}

std::string render_manifest_v2(const AIPackageManifest& manifest) {
    std::string variants;
    for (const GameVariant variant : manifest.capability.supported_variants) {
        if (!variants.empty()) variants += ", ";
        variants += json_quote(game_variant_name(variant));
    }
    std::string roles;
    for (const AIRole role : manifest.capability.roles) {
        if (!roles.empty()) roles += ", ";
        roles += json_quote(role_name(role));
    }
    std::string tags;
    for (const std::string& tag : manifest.capabilities) {
        if (!tags.empty()) tags += ", ";
        tags += json_quote(tag);
    }

    std::string out;
    out += "{\n";
    out += "  \"schema_version\": 2,\n";
    out += "  \"id\": " + json_quote(manifest.id) + ",\n";
    out += "  \"name\": " + json_quote(manifest.name) + ",\n";
    out += "  \"version\": " + json_quote(manifest.version) + ",\n";
    out += "  \"protocol_version\": " + std::to_string(manifest.protocol_version) + ",\n";
    out += "  \"interface\": " + json_quote(package_interface_name(manifest.interface_type)) + ",\n";
    out += "  \"entry\": " + json_quote(manifest.entry) + ",\n";
    out += "  \"model\": " + json_quote(manifest.model) + ",\n";
    out += "  \"metadata\": " + json_quote(manifest.metadata) + ",\n";
    out += "  \"transport\": " + json_quote(manifest.transport) + ",\n";
    out += "  \"executable\": " + json_quote(manifest.executable) + ",\n";
    out += "  \"timeout_ms\": " + std::to_string(manifest.timeout_ms) + ",\n";
    out += "  \"capability\": {\n";
    out += "    \"capability_version\": " + std::to_string(manifest.capability.capability_version) + ",\n";
    out += "    \"supported_board_sizes\": " + render_size_array(manifest.capability.supported_board_sizes) + ",\n";
    out += "    \"player_selectable_board_sizes\": " + render_size_array(manifest.capability.player_selectable_board_sizes) + ",\n";
    out += "    \"supported_variants\": [" + variants + "],\n";
    out += "    \"roles\": [" + roles + "]\n";
    out += "  },\n";
    out += "  \"capabilities\": [" + tags + "]\n";
    out += "}\n";
    return out;
}

}  // namespace

AIPackageManifest parse_ai_manifest(std::string_view json, const std::string& source_directory) {
    const JsonValue root = parse_json_strict(json);
    require_object(root, "AI manifest");

    AIPackageManifest manifest;
    manifest.source_directory = source_directory;

    std::size_t schema_version = 1;
    if (const JsonValue* value = root.find("schema_version")) {
        schema_version = read_size(*value, "schema_version");
    }
    parse_common(root, manifest);
    if (schema_version == 1) {
        parse_v1(root, manifest);
    } else if (schema_version == 2) {
        parse_v2(root, manifest);
    } else {
        throw std::invalid_argument("unsupported AI manifest schema_version");
    }
    return manifest;
}

AIPackageManifest load_ai_manifest(const std::string& path) {
    const std::string json = read_all(path);
    return parse_ai_manifest(json, std::filesystem::path(path).parent_path().string());
}

std::string migrate_ai_manifest_v1_to_v2(std::string_view v1_json) {
    const AIPackageManifest manifest = parse_ai_manifest(v1_json, {});
    if (manifest.schema_version != 1) {
        throw std::invalid_argument("input is not a v1 AI manifest");
    }
    return render_manifest_v2(manifest);
}

std::string package_interface_name(AIPackageInterface type) {
    switch (type) {
        case AIPackageInterface::Native: return "native";
        case AIPackageInterface::DynamicLibrary: return "dynamic_library";
        case AIPackageInterface::ExternalProcess: return "external_process";
        case AIPackageInterface::Python: return "python";
        case AIPackageInterface::Network: return "network";
    }
    return "unknown";
}

}  // namespace kadoka::othello
