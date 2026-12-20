#include "kadoka_othello/package.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello {
namespace {

// 盤面の一辺の上限。これを超える宣言は読み込みで拒否する
constexpr std::size_t kMaxManifestBoardSize = 64;

// v2 で許すトップレベルキー。これ以外は拒否する（fail closed）
const std::set<std::string> kV2TopLevelKeys{
    "schema_version", "id", "name", "version", "protocol_version",
    "interface", "entry", "model", "metadata", "capability",
    "capabilities", "transport", "executable", "timeout_ms", "session_mode", "time_control", "extensions",
    "artifacts",
};

const std::set<std::string> kArtifactKeys{"type", "path", "fingerprint"};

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
    if (const auto role = parse_ai_role_name(value)) return *role;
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
  "責務": { "validate_player_allowlist": "10x10 をプレイヤーの選択可能盤面に宣言できるのは許可一覧の AI だけであることを確かめる（#153）" },
  "処理": [
    "選択可能盤面に 10x10 が無ければ何もしない",
    "10x10 があれば、AI の id が許可一覧（is_ten_by_ten_player_allowed）に入っていることを確かめる"
  ],
  "引数": {
    "ai_id": "AI package の id",
    "capability": "確かめる宣言"
  },
  "エラー": { "invalid_argument": "許可一覧に無い AI が 10x10 を選択可能にした時" },
  "補足": ["対応盤面（Benchmark などの内部用途）に 10x10 を入れることは、この検査の対象外"]
}
*/
void validate_player_allowlist(std::string_view ai_id, const CapabilityDescriptor& capability) {
    const auto& selectable = capability.player_selectable_board_sizes;
    if (std::find(selectable.begin(), selectable.end(), kTenByTenBoardSize) == selectable.end()) {
        return;
    }
    if (!is_ten_by_ten_player_allowed(ai_id)) {
        throw std::invalid_argument(
            "10x10 player selection is not allowed for AI: " + std::string(ai_id));
    }
}

/*
{
  "責務": { "read_time_control": "マニフェストの任意項目 time_control（move_ms・bank_ms・on_timeout）を TimeControl に変換する" },
  "処理": [
    "キーは move_ms・bank_ms・on_timeout だけを受け付け、未知のキーは拒否する",
    "move_ms と bank_ms は 0 以上の整数。0 は『指定なし』（make_time_control の規約）",
    "両方のキーが書かれていれば、値が 0 でも拒否する",
    "on_timeout は loss か auto_move。既定は loss"
  ],
  "引数": { "value": "time_control の JSON 値" },
  "戻り値": { "TimeControl": "検証済みの時間制御（指定なしなら無制限）" },
  "エラー": { "invalid_argument": "オブジェクトでない・未知のキー・負や非整数・同時指定・不明な on_timeout の時" }
}
*/
TimeControl read_time_control(const JsonValue& value) {
    require_object(value, "time_control");
    reject_unknown_keys(value, {"move_ms", "bank_ms", "on_timeout"}, "time_control");
    std::optional<std::uint64_t> move_ms;
    std::optional<std::uint64_t> bank_ms;
    if (const JsonValue* v = value.find("move_ms")) move_ms = read_size(*v, "time_control.move_ms");
    if (const JsonValue* v = value.find("bank_ms")) bank_ms = read_size(*v, "time_control.bank_ms");
    if (move_ms && bank_ms) {
        throw std::invalid_argument("time_control must not specify both move_ms and bank_ms");
    }
    TimeoutPolicy policy = TimeoutPolicy::Loss;
    if (const JsonValue* v = value.find("on_timeout")) {
        const std::string name = read_string(*v, "time_control.on_timeout");
        if (name == "loss") {
            policy = TimeoutPolicy::Loss;
        } else if (name == "auto_move") {
            policy = TimeoutPolicy::AutoMove;
        } else {
            throw std::invalid_argument("unknown time_control.on_timeout: " + name);
        }
    }
    return make_time_control(move_ms, bank_ms, policy);
}

/*
{
  "責務": { "read_protocol_version": "manifest の protocol_version を読み、現在対応する版だけを受け入れる" },
  "処理": [
    "整数（非負・整数値）として読む。文字列や小数は型エラーにする",
    "対応する版（1 と 2）以外は拒否する。0 や将来の版は未知として扱う"
  ],
  "引数": { "value": "protocol_version の JSON 値" },
  "戻り値": { "size_t": "検証済みの protocol_version" },
  "エラー": { "invalid_argument": "型が不正、または未知の版の時" }
}
*/
std::size_t read_protocol_version(const JsonValue& value) {
    const std::size_t version = read_size(value, "protocol_version");
    // 現在対応する版は 1（従来の外部プロセス）と 2（lifecycle を持つ）だけ
    if (version != 1 && version != 2) {
        throw std::invalid_argument("unsupported protocol_version: " + std::to_string(version));
    }
    return version;
}

/*
{
  "責務": { "parse_common": "v1・v2 に共通の必須項目と任意項目を読み、manifest へ写す" },
  "処理": [
    "id・name・version・protocol_version・interface・entry を必須として読む（欠落・型不正は拒否する）",
    "protocol_version は対応する版だけを受け入れる",
    "entry は空文字を拒否する",
    "任意項目（model・metadata・transport 等）は、書かれていた時だけ型を確かめて読む"
  ],
  "引数": {
    "root": "パース済みの manifest のトップレベル",
    "manifest": "読んだ値を書き込む宣言"
  },
  "副作用": { "manifest": "必須・任意の項目を書き込む" },
  "エラー": { "invalid_argument": "必須項目の欠落・型不正・未知の protocol_version・空の id/name/version/entry の時" },
  "補足": ["欠落を既定値で埋めて成功扱いにしない（fail closed）"]
}
*/
void parse_common(const JsonValue& root, AIPackageManifest& manifest) {
    manifest.id = read_string(require_member(root, "id"), "id");
    manifest.name = read_string(require_member(root, "name"), "name");
    manifest.version = read_string(require_member(root, "version"), "version");
    if (manifest.id.empty() || manifest.name.empty() || manifest.version.empty()) {
        throw std::invalid_argument("AI manifest requires id, name and version");
    }

    manifest.protocol_version = read_protocol_version(require_member(root, "protocol_version"));
    manifest.interface_type = parse_interface(read_string(require_member(root, "interface"), "interface"));
    manifest.entry = read_string(require_member(root, "entry"), "entry");
    if (manifest.entry.empty()) {
        throw std::invalid_argument("AI manifest requires a non-empty entry");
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
    if (const JsonValue* value = root.find("time_control")) {
        manifest.time_control = read_time_control(*value);
    }
    if (const JsonValue* value = root.find("session_mode")) {
        // 子プロセスの寿命（#452）。未知の値は拒否し、再利用は protocol v2 だけに許す
        if (value->kind != JsonValue::Kind::String) {
            throw std::invalid_argument("session_mode must be a string");
        }
        if (value->string != "process_per_match" && value->string != "reusable_with_reset") {
            throw std::invalid_argument("session_mode is not known: " + value->string);
        }
        if (value->string == "reusable_with_reset" && manifest.protocol_version < 2) {
            throw std::invalid_argument("reusable_with_reset requires protocol_version 2");
        }
        manifest.session_mode = value->string;
    }
    if (const JsonValue* value = root.find("capabilities")) {
        manifest.capabilities = read_string_array(*value, "capabilities");
    }
}

/*
{
  "責務": { "parse_v1": "v1 の board_sizes を必須として読み、v2 の宣言へ移行して検証する" },
  "処理": [
    "board_sizes を必須にし、欠落・型不正・重複・空を拒否する（盤面の宣言が無い AI を任意の盤面で使わせない）",
    "board_sizes を v2 の対応規則へ移行し、宣言として検証する"
  ],
  "引数": {
    "root": "パース済みの manifest のトップレベル",
    "manifest": "読んだ値を書き込む宣言"
  },
  "副作用": { "manifest": "schema_version・board_sizes・capability を書き込む" },
  "エラー": { "invalid_argument": "board_sizes が欠落・空・型不正・許容外の盤面を含む時" }
}
*/
void parse_v1(const JsonValue& root, AIPackageManifest& manifest) {
    manifest.schema_version = 1;
    manifest.board_sizes = read_size_array(require_member(root, "board_sizes"), "board_sizes");
    if (manifest.board_sizes.empty()) {
        throw std::invalid_argument("board_sizes must declare at least one board size");
    }
    manifest.capability = migrate_v1_capability(manifest.id, manifest.board_sizes);
    validate_capability(manifest.capability);
    validate_player_allowlist(manifest.id, manifest.capability);
}

/*
{
  "責務": { "validate_artifact_path": "成果物の相対パスが manifest の外へ出ないことを確かめる（#445）" },
  "処理": [
    "空・絶対パス・ドライブ名・.. を含むパスを拒否する"
  ],
  "引数": { "path": "確かめるパス" },
  "エラー": { "invalid_argument": "パスが相対でない、または外へ出る時" }
}
*/
void validate_artifact_path(const std::string& path) {
    const std::filesystem::path relative(path);
    if (path.empty() || relative.is_absolute() || relative.has_root_name()) {
        throw std::invalid_argument("artifact path must be relative: " + path);
    }
    for (const auto& part : relative) {
        if (part == "..") {
            throw std::invalid_argument("artifact path must not leave the manifest directory: " + path);
        }
    }
}

/*
{
  "責務": { "parse_artifacts": "v2 の artifacts を読み、型・パス・fingerprint の形式を検証する。共有の ArtifactRef に移す（#445・#457）" },
  "処理": [
    "各要素は type・path・fingerprint だけを持つ宣言として読む（未知の項目は拒否）",
    "type は model・book・tree のいずれかで、ArtifactType の Model・Book・Tree に変換する",
    "path は locator に入れる（場所の情報であり、fingerprint の対象ではない）",
    "同じパスの重複は拒否する"
  ],
  "引数": { "value": "artifacts の JSON 値" },
  "戻り値": { "vector<ArtifactRef>": "検証済みの参照" },
  "エラー": { "invalid_argument": "形式・型・パス・fingerprint のどれかが不正な時" }
}
*/
std::vector<ArtifactRef> parse_artifacts(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("artifacts must be an array");
    }
    std::vector<ArtifactRef> out;
    for (const JsonValue& item : value.array) {
        const JsonValue& object = require_object(item, "artifact");
        reject_unknown_keys(object, kArtifactKeys, "artifact");

        // 旧形式の type 名（model・book・tree）を共有の種類へ移す
        const std::string type_name = read_string(require_member(object, "type"), "type");
        const std::optional<ArtifactType> type = artifact_type_from_name(type_name);
        if (!type || (*type != ArtifactType::Model && *type != ArtifactType::Book && *type != ArtifactType::Tree)) {
            throw std::invalid_argument("unknown artifact type: " + type_name);
        }
        const std::string path = read_string(require_member(object, "path"), "path");
        validate_artifact_path(path);
        ArtifactRef ref{*type, read_string(require_member(object, "fingerprint"), "fingerprint"), path};
        if (!is_valid_fingerprint(ref.fingerprint)) {
            throw std::invalid_argument("artifact fingerprint has an invalid form: " + path);
        }
        for (const ArtifactRef& existing : out) {
            if (existing.locator == ref.locator) {
                throw std::invalid_argument("artifact path is duplicated: " + path);
            }
        }
        out.push_back(std::move(ref));
    }
    return out;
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
    validate_player_allowlist(manifest.id, capability);

    manifest.capability = capability;
    manifest.board_sizes = capability.supported_board_sizes;
    if (const JsonValue* value = root.find("extensions")) {
        // extensions は読むが意味を持たない。未知の拡張を無視できるように型だけ確かめる
        require_object(*value, "extensions");
    }
    if (const JsonValue* value = root.find("artifacts")) {
        manifest.artifacts = parse_artifacts(*value);
    }
}

/*
{
  "責務": { "verify_artifacts": "成果物の内容が宣言の fingerprint と一致することを、読み込みの時に確かめる（#445）" },
  "処理": [
    "manifest の置かれたフォルダから相対パスで成果物を開き、内容の fingerprint を計算する",
    "一致しない時、または読めない時は宣言全体を拒否する（fail closed）"
  ],
  "引数": { "manifest": "成果物の参照を持つ宣言" },
  "エラー": { "invalid_argument": "成果物が無い、読めない、または一致しない時" }
}
*/
void verify_artifacts(const AIPackageManifest& manifest) {
    for (const ArtifactRef& ref : manifest.artifacts) {
        // locator は parse_artifacts が必ず入れる manifest からの相対パス
        const std::string& relative = ref.locator.value_or(std::string());
        const std::string path =
            (std::filesystem::path(manifest.source_directory) / relative).string();
        std::string actual;
        try {
            actual = fingerprint_file(path);
        } catch (const std::runtime_error&) {
            throw std::invalid_argument("artifact is missing or unreadable: " + relative);
        }
        if (actual != ref.fingerprint) {
            throw std::invalid_argument("artifact fingerprint mismatch: " + relative);
        }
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

/*
{
  "責務": { "migrate_v1_capability": "v1 の board_sizes から v2 の宣言を作る（#445 の移行規則・#153 の許可一覧）" },
  "処理": [
    "対応盤面は board_sizes と同じにする",
    "選択可能盤面は board_sizes と同じにし、ただし許可一覧に無い AI からは 10x10 を外す",
    "対応規則は標準規則だけにする",
    "役割は全役割を許可する（v1 には役割の宣言が無いため）"
  ],
  "引数": {
    "ai_id": "AI package の id（許可一覧の判定に使う）",
    "board_sizes": "v1 の盤面一覧"
  },
  "戻り値": { "CapabilityDescriptor": "移行後の宣言" }
}
*/
CapabilityDescriptor migrate_v1_capability(
    std::string_view ai_id,
    const std::vector<std::size_t>& board_sizes) {
    CapabilityDescriptor capability;
    capability.supported_board_sizes = board_sizes;
    capability.player_selectable_board_sizes = board_sizes;
    // 許可一覧に無い AI は 10x10 をプレイヤーに選ばせない（安全側の既定値）
    if (!is_ten_by_ten_player_allowed(ai_id)) {
        auto& selectable = capability.player_selectable_board_sizes;
        selectable.erase(std::remove(selectable.begin(), selectable.end(), kTenByTenBoardSize),
                         selectable.end());
    }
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

/*
{
  "責務": { "check_ai_admission": "manifest の AI が対局の要求で使えるかを、製品上の許可一覧も含めて確かめる（#311）" },
  "処理": [
    "manifest の id と宣言を check_mode_selection に渡す",
    "読み込みの前に呼ぶ。AI の実体・モデル・外部プロセスは作らない"
  ],
  "引数": {
    "manifest": "検証済みの宣言",
    "request": "対局の要求（盤面の一辺・規則・役割）"
  },
  "戻り値": { "CapabilityCheck": "判定結果と理由" }
}
*/
CapabilityCheck check_ai_admission(const AIPackageManifest& manifest, const MatchRequest& request) {
    return check_mode_selection(manifest.id, manifest.capability, request);
}

/*
{
  "責務": { "require_ai_admission": "対局の要求で AI が使えなければ、機械可読な理由を含めて拒否する（#311）" },
  "処理": [
    "check_ai_admission で判定する",
    "拒否なら、理由の名前・AI の id・盤面の一辺・役割を含む invalid_argument を投げる",
    "拒否の時は、AI の読み込みや対局の開始へ進ませない"
  ],
  "引数": {
    "manifest": "検証済みの宣言",
    "request": "対局の要求"
  },
  "副作用": "なし",
  "エラー": { "invalid_argument": "判定で拒否された時。メッセージは reject=<理由> の形で固定する" }
}
*/
void require_ai_admission(const AIPackageManifest& manifest, const MatchRequest& request) {
    const CapabilityCheck check = check_ai_admission(manifest, request);
    if (check.ok) return;
    throw std::invalid_argument(
        "reject=" + std::string(capability_error_name(check.error)) +
        " ai=" + manifest.id +
        " board_size=" + std::to_string(request.board_size) +
        " role=" + std::string(role_name(request.role)));
}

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
        verify_artifacts(manifest);
    } else {
        throw std::invalid_argument("unsupported AI manifest schema_version");
    }
    return manifest;
}

std::string effective_manifest_identity(const AIPackageManifest& manifest) {
    // 並べ替えても同じ宣言になるように、順序のない項目は並べ替えてから書く
    auto sorted_sizes = [](std::vector<std::size_t> values) {
        std::sort(values.begin(), values.end());
        return render_size_array(values);
    };
    std::vector<std::string> variants;
    for (const GameVariant variant : manifest.capability.supported_variants) {
        variants.emplace_back(game_variant_name(variant));
    }
    std::sort(variants.begin(), variants.end());
    std::vector<std::string> roles;
    for (const AIRole role : manifest.capability.roles) {
        roles.emplace_back(role_name(role));
    }
    std::sort(roles.begin(), roles.end());
    std::vector<std::string> artifacts;
    for (const ArtifactRef& ref : manifest.artifacts) {
        artifacts.push_back(std::string(artifact_type_name(ref.type)) + "|" +
                            ref.locator.value_or(std::string()) + "|" + ref.fingerprint);
    }
    std::sort(artifacts.begin(), artifacts.end());

    // 値は長さを付けて書き、区切り文字を含む値でも別の宣言と混ざらないようにする
    std::string text;
    auto line = [&text](std::string_view key, const std::string& value) {
        text += key;
        text += '=';
        text += std::to_string(value.size());
        text += ':';
        text += value;
        text += '\n';
    };
    auto join = [](const std::vector<std::string>& values) {
        std::string out;
        for (const std::string& value : values) {
            if (!out.empty()) out += ';';
            out += value;
        }
        return out;
    };
    line("identity", "v1");
    line("id", manifest.id);
    line("version", manifest.version);
    line("protocol_version", std::to_string(manifest.protocol_version));
    line("interface", std::string(package_interface_name(manifest.interface_type)));
    line("entry", manifest.entry);
    line("model", manifest.model);
    line("transport", manifest.transport);
    line("executable", manifest.executable);
    line("timeout_ms", std::to_string(manifest.timeout_ms));
    // 既定の寿命（process_per_match）の時は書かない。既存のパッケージの同一性を変えないため（#452）
    if (manifest.session_mode != "process_per_match") {
        line("session_mode", manifest.session_mode);
    }
    line("capability_version", std::to_string(manifest.capability.capability_version));
    line("supported_board_sizes", sorted_sizes(manifest.capability.supported_board_sizes));
    line("player_selectable_board_sizes", sorted_sizes(manifest.capability.player_selectable_board_sizes));
    line("supported_variants", join(variants));
    line("roles", join(roles));
    line("artifacts", join(artifacts));
    return fingerprint_bytes(text);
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
