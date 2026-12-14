#include "kadoka_othello/model_pack_manifest.hpp"

#include <cmath>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello {

namespace {

constexpr std::size_t kMinBoardSize = 4;
constexpr std::size_t kSha256HexDigits = 64;
constexpr std::string_view kSha256Prefix = "sha256:";

// 失敗の理由を invalid_argument として投げる
[[noreturn]] void reject(const std::string& reason) {
    throw std::invalid_argument("model pack: " + reason);
}

// 値の種類を確かめ、違えば理由付きで拒否する
const JsonValue& require_kind(const JsonValue& value, JsonValue::Kind kind, const std::string& where) {
    if (value.kind != kind) {
        reject(where + " の型が正しくありません");
    }
    return value;
}

// オブジェクトのキーを列挙し、許していないキーがあれば拒否する
void check_known_keys(const JsonValue& object, std::initializer_list<std::string_view> allowed, const std::string& where) {
    require_kind(object, JsonValue::Kind::Object, where);
    for (const auto& [key, value] : object.object) {
        bool known = false;
        for (const auto name : allowed) {
            if (key == name) {
                known = true;
                break;
            }
        }
        if (!known) {
            reject(where + " に未知のキーがあります: " + key);
        }
    }
}

// 必須のキーの値を探す。無ければ拒否する
const JsonValue& required(const JsonValue& object, std::string_view key, const std::string& where) {
    const JsonValue* value = object.find(key);
    if (value == nullptr) {
        reject(where + " に " + std::string(key) + " がありません");
    }
    return *value;
}

// 空でない文字列を読む
std::string read_nonempty_string(const JsonValue& value, const std::string& where) {
    require_kind(value, JsonValue::Kind::String, where);
    if (value.string.empty()) {
        reject(where + " は空にできません");
    }
    return value.string;
}

// 非負の整数を読む。小数・負数・大きすぎる値は拒否する
std::uint64_t read_uint(const JsonValue& value, const std::string& where) {
    require_kind(value, JsonValue::Kind::Number, where);
    constexpr double kMax = 9007199254740992.0;  // 2^53。JSON の数値として安全に表せる上限
    if (!(value.number >= 0.0) || value.number > kMax || std::floor(value.number) != value.number) {
        reject(where + " は 0 以上の整数にしてください");
    }
    return static_cast<std::uint64_t>(value.number);
}

// 盤面の一辺の一覧を読む。偶数で 4 以上であることは validate で確かめる
std::vector<std::size_t> read_size_list(const JsonValue& value, const std::string& where) {
    require_kind(value, JsonValue::Kind::Array, where);
    std::vector<std::size_t> sizes;
    for (const auto& item : value.array) {
        sizes.push_back(static_cast<std::size_t>(read_uint(item, where + " の要素")));
    }
    return sizes;
}

GameVariant read_variant(const JsonValue& value, const std::string& where) {
    const auto& name = require_kind(value, JsonValue::Kind::String, where).string;
    if (name == "standard") return GameVariant::Standard;
    if (name == "misere") return GameVariant::Misere;
    reject(where + " に未知の規則があります: " + name);
}

AIRole read_role(const JsonValue& value, const std::string& where) {
    const auto& name = require_kind(value, JsonValue::Kind::String, where).string;
    if (name == "player") return AIRole::Player;
    if (name == "benchmark") return AIRole::Benchmark;
    if (name == "teacher") return AIRole::Teacher;
    if (name == "relabeler") return AIRole::Relabeler;
    if (name == "trainer_support") return AIRole::TrainerSupport;
    reject(where + " に未知の役割があります: " + name);
}

GpuPolicy read_gpu_policy(const JsonValue& value, const std::string& where) {
    const auto& name = require_kind(value, JsonValue::Kind::String, where).string;
    if (name == "cpu_only") return GpuPolicy::CpuOnly;
    if (name == "gpu_optional") return GpuPolicy::GpuOptional;
    if (name == "gpu_recommended") return GpuPolicy::GpuRecommended;
    if (name == "gpu_required") return GpuPolicy::GpuRequired;
    reject(where + " に未知の GPU の扱いがあります: " + name);
}

// capability オブジェクトを読む。値の検証は validate で行う
CapabilityDescriptor read_capability(const JsonValue& value) {
    check_known_keys(value, {"supported_board_sizes", "player_selectable_board_sizes", "supported_variants", "roles", "capability_version"}, "capability");
    CapabilityDescriptor capability;
    capability.supported_board_sizes = read_size_list(required(value, "supported_board_sizes", "capability"), "capability.supported_board_sizes");
    capability.player_selectable_board_sizes = read_size_list(required(value, "player_selectable_board_sizes", "capability"), "capability.player_selectable_board_sizes");
    for (const auto& item : require_kind(required(value, "supported_variants", "capability"), JsonValue::Kind::Array, "capability.supported_variants").array) {
        capability.supported_variants.push_back(read_variant(item, "capability.supported_variants"));
    }
    for (const auto& item : require_kind(required(value, "roles", "capability"), JsonValue::Kind::Array, "capability.roles").array) {
        capability.roles.push_back(read_role(item, "capability.roles"));
    }
    if (const JsonValue* version = value.find("capability_version")) {
        capability.capability_version = static_cast<std::uint32_t>(read_uint(*version, "capability.capability_version"));
    }
    return capability;
}

ModelResourceRequirements read_resources(const JsonValue& value) {
    check_known_keys(value, {"ram_mb", "vram_mb", "gpu", "threads", "expected_move_ms"}, "resources");
    ModelResourceRequirements resources;
    if (const JsonValue* item = value.find("ram_mb")) resources.ram_mb = read_uint(*item, "resources.ram_mb");
    if (const JsonValue* item = value.find("vram_mb")) resources.vram_mb = read_uint(*item, "resources.vram_mb");
    if (const JsonValue* item = value.find("gpu")) resources.gpu = read_gpu_policy(*item, "resources.gpu");
    if (const JsonValue* item = value.find("threads")) {
        resources.threads = static_cast<std::uint32_t>(read_uint(*item, "resources.threads"));
    }
    if (const JsonValue* item = value.find("expected_move_ms")) {
        resources.expected_move_ms = static_cast<std::uint32_t>(read_uint(*item, "resources.expected_move_ms"));
    }
    return resources;
}

ModelPackArtifact read_artifact(const JsonValue& value) {
    check_known_keys(value, {"path", "size_bytes", "sha256"}, "artifacts[]");
    ModelPackArtifact artifact;
    artifact.path = read_nonempty_string(required(value, "path", "artifacts[]"), "artifacts[].path");
    artifact.size_bytes = read_uint(required(value, "size_bytes", "artifacts[]"), "artifacts[].size_bytes");
    artifact.sha256 = read_nonempty_string(required(value, "sha256", "artifacts[]"), "artifacts[].sha256");
    return artifact;
}

// 盤面の一辺の一覧を JSON の配列にする
std::string size_list_json(const std::vector<std::size_t>& sizes) {
    std::string out = "[";
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        if (i > 0) out += ", ";
        out += std::to_string(sizes[i]);
    }
    return out + "]";
}

std::string_view variant_name(GameVariant variant) noexcept {
    return variant == GameVariant::Misere ? "misere" : "standard";
}

}  // namespace

bool is_valid_model_pack_path(std::string_view path) noexcept {
    if (path.empty() || path.front() == '/') return false;
    if (path.find(':') != std::string_view::npos || path.find('\\') != std::string_view::npos) return false;
    // 『.』『..』の要素を拒否する。区切りは『/』
    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t end = path.find('/', start);
        const std::string_view part = path.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (end == std::string_view::npos) break;
        start = end + 1;
    }
    return true;
}

bool is_valid_sha256_text(std::string_view text) noexcept {
    if (text.size() != kSha256Prefix.size() + kSha256HexDigits) return false;
    if (text.substr(0, kSha256Prefix.size()) != kSha256Prefix) return false;
    for (const char c : text.substr(kSha256Prefix.size())) {
        const bool digit = c >= '0' && c <= '9';
        const bool lower = c >= 'a' && c <= 'f';
        if (!digit && !lower) return false;
    }
    return true;
}

std::string_view model_class_name(ModelClass model_class) noexcept {
    return model_class == ModelClass::Advanced ? "advanced" : "standard";
}

std::string_view gpu_policy_name(GpuPolicy policy) noexcept {
    switch (policy) {
        case GpuPolicy::CpuOnly: return "cpu_only";
        case GpuPolicy::GpuOptional: return "gpu_optional";
        case GpuPolicy::GpuRecommended: return "gpu_recommended";
        case GpuPolicy::GpuRequired: return "gpu_required";
    }
    return "cpu_only";
}

std::string_view ai_role_name(AIRole role) noexcept {
    switch (role) {
        case AIRole::Player: return "player";
        case AIRole::Benchmark: return "benchmark";
        case AIRole::Teacher: return "teacher";
        case AIRole::Relabeler: return "relabeler";
        case AIRole::TrainerSupport: return "trainer_support";
    }
    return "player";
}

void validate_model_pack_manifest(const ModelPackManifest& manifest) {
    if (manifest.id.empty()) reject("id は空にできません");
    for (const char c : manifest.id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) reject("id に使えない文字があります: " + manifest.id);
    }
    if (manifest.version.empty()) reject("version は空にできません");
    if (manifest.model_type.empty()) reject("model_type は空にできません");
    if (manifest.license.empty()) reject("license は空にできません");
    if (manifest.training_version.empty()) reject("training_version は空にできません");

    const auto& capability = manifest.capability;
    if (capability.capability_version != 1) reject("capability_version は 1 である必要があります");
    if (capability.supported_board_sizes.empty()) reject("supported_board_sizes は空にできません");
    for (const std::size_t size : capability.supported_board_sizes) {
        if (size % 2 != 0 || size < kMinBoardSize) reject("盤面の一辺は偶数で 4 以上にしてください");
    }
    for (const std::size_t size : capability.player_selectable_board_sizes) {
        bool supported = false;
        for (const std::size_t s : capability.supported_board_sizes) supported = supported || s == size;
        if (!supported) reject("player_selectable_board_sizes は supported_board_sizes の部分集合にしてください");
    }
    if (capability.supported_variants.empty()) reject("supported_variants は空にできません");
    if (capability.roles.empty()) reject("roles は空にできません");

    if (manifest.resources.threads.has_value() && *manifest.resources.threads == 0) {
        reject("resources.threads は 1 以上にしてください");
    }

    if (manifest.model_class == ModelClass::Standard && !manifest.artifacts.empty()) {
        reject("Standard は成果物を持てません（重みは同梱しない）");
    }
    if (manifest.model_class == ModelClass::Advanced && manifest.artifacts.empty()) {
        reject("Advanced は成果物を 1 件以上持つ必要があります");
    }
    for (const auto& artifact : manifest.artifacts) {
        if (!is_valid_model_pack_path(artifact.path)) reject("成果物のパスが不正です: " + artifact.path);
        if (!is_valid_sha256_text(artifact.sha256)) reject("成果物の sha256 の形式が不正です: " + artifact.path);
    }
}

ModelPackManifest parse_model_pack_manifest(std::string_view json) {
    const JsonValue root = parse_json_strict(json);
    check_known_keys(
        root,
        {"schema_id", "schema_version", "id", "version", "model_class", "model_type", "capability",
         "resources", "artifacts", "license", "training_version", "strength_estimate"},
        "トップレベル");

    const auto& schema_id = read_nonempty_string(required(root, "schema_id", "トップレベル"), "schema_id");
    if (schema_id != kModelPackSchemaId) reject("schema_id が model pack ではありません");
    const std::uint64_t schema_version = read_uint(required(root, "schema_version", "トップレベル"), "schema_version");
    if (schema_version != kModelPackSchemaVersion) reject("未対応の schema_version です");

    ModelPackManifest manifest;
    manifest.id = read_nonempty_string(required(root, "id", "トップレベル"), "id");
    manifest.version = read_nonempty_string(required(root, "version", "トップレベル"), "version");
    const auto& class_name = read_nonempty_string(required(root, "model_class", "トップレベル"), "model_class");
    if (class_name == "standard") {
        manifest.model_class = ModelClass::Standard;
    } else if (class_name == "advanced") {
        manifest.model_class = ModelClass::Advanced;
    } else {
        reject("model_class は standard か advanced にしてください");
    }
    manifest.model_type = read_nonempty_string(required(root, "model_type", "トップレベル"), "model_type");
    manifest.capability = read_capability(required(root, "capability", "トップレベル"));
    if (const JsonValue* resources = root.find("resources")) {
        manifest.resources = read_resources(*resources);
    }
    if (const JsonValue* artifacts = root.find("artifacts")) {
        for (const auto& item : require_kind(*artifacts, JsonValue::Kind::Array, "artifacts").array) {
            manifest.artifacts.push_back(read_artifact(item));
        }
    }
    manifest.license = read_nonempty_string(required(root, "license", "トップレベル"), "license");
    manifest.training_version = read_nonempty_string(required(root, "training_version", "トップレベル"), "training_version");
    if (const JsonValue* strength = root.find("strength_estimate")) {
        manifest.strength_estimate = read_nonempty_string(*strength, "strength_estimate");
    }

    validate_model_pack_manifest(manifest);
    return manifest;
}

std::string serialize_model_pack_manifest(const ModelPackManifest& manifest) {
    std::string out = "{\n";
    out += "  \"schema_id\": " + json_quote(kModelPackSchemaId) + ",\n";
    out += "  \"schema_version\": " + std::to_string(kModelPackSchemaVersion) + ",\n";
    out += "  \"id\": " + json_quote(manifest.id) + ",\n";
    out += "  \"version\": " + json_quote(manifest.version) + ",\n";
    out += "  \"model_class\": " + json_quote(model_class_name(manifest.model_class)) + ",\n";
    out += "  \"model_type\": " + json_quote(manifest.model_type) + ",\n";

    const auto& capability = manifest.capability;
    out += "  \"capability\": {\n";
    out += "    \"supported_board_sizes\": " + size_list_json(capability.supported_board_sizes) + ",\n";
    out += "    \"player_selectable_board_sizes\": " + size_list_json(capability.player_selectable_board_sizes) + ",\n";
    out += "    \"supported_variants\": [";
    for (std::size_t i = 0; i < capability.supported_variants.size(); ++i) {
        if (i > 0) out += ", ";
        out += json_quote(variant_name(capability.supported_variants[i]));
    }
    out += "],\n    \"roles\": [";
    for (std::size_t i = 0; i < capability.roles.size(); ++i) {
        if (i > 0) out += ", ";
        out += json_quote(ai_role_name(capability.roles[i]));
    }
    out += "],\n    \"capability_version\": " + std::to_string(capability.capability_version) + "\n  },\n";

    // 資源は値があるキーだけを書く。未宣言は省略で表す
    const auto& resources = manifest.resources;
    std::vector<std::string> resource_items;
    if (resources.ram_mb) resource_items.push_back("\"ram_mb\": " + std::to_string(*resources.ram_mb));
    if (resources.vram_mb) resource_items.push_back("\"vram_mb\": " + std::to_string(*resources.vram_mb));
    if (resources.gpu) resource_items.push_back("\"gpu\": " + json_quote(gpu_policy_name(*resources.gpu)));
    if (resources.threads) resource_items.push_back("\"threads\": " + std::to_string(*resources.threads));
    if (resources.expected_move_ms) resource_items.push_back("\"expected_move_ms\": " + std::to_string(*resources.expected_move_ms));
    out += "  \"resources\": {";
    for (std::size_t i = 0; i < resource_items.size(); ++i) {
        out += (i > 0 ? ", " : "") + resource_items[i];
    }
    out += "},\n";

    out += "  \"artifacts\": [";
    for (std::size_t i = 0; i < manifest.artifacts.size(); ++i) {
        const auto& artifact = manifest.artifacts[i];
        out += (i > 0 ? ", " : "");
        out += "{\"path\": " + json_quote(artifact.path) + ", \"size_bytes\": " + std::to_string(artifact.size_bytes) +
               ", \"sha256\": " + json_quote(artifact.sha256) + "}";
    }
    out += "],\n";

    out += "  \"license\": " + json_quote(manifest.license) + ",\n";
    out += "  \"training_version\": " + json_quote(manifest.training_version);
    if (manifest.strength_estimate) {
        out += ",\n  \"strength_estimate\": " + json_quote(*manifest.strength_estimate);
    }
    out += "\n}\n";
    return out;
}

CapabilityDescriptor build_capability_for_pack(const ModelPackManifest& manifest) {
    return manifest.capability;
}

}  // namespace kadoka::othello
