#include "kadoka_othello/model_descriptor.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello {
namespace {

std::string read_all(const std::string& path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error("failed to open model descriptor: " + path);
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

/*
{
  "責務": { "parse_model_json": "model descriptor の JSON を共有の厳密 parser で読み、不正な書式は runtime_error にする" },
  "引数": { "text": "descriptor の全文" },
  "戻り値": { "JsonValue": "読んだ構文木" },
  "エラー": { "std::runtime_error": "JSON として不正な時（余分な文字・重複キーを含む）" }
}
*/
JsonValue parse_model_json(const std::string& text) {
    try {
        return parse_json_strict(text);
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(std::string("invalid model descriptor JSON: ") + error.what());
    }
}

/*
{
  "責務": { "object_member": "JSON オブジェクトから、同じ階層のキーの値を探す（検索ではなく構文木の階層で読む）" },
  "引数": {
    "object": "探す対象の JSON オブジェクト",
    "key": "キー名"
  },
  "戻り値": { "JsonValue*": "値。キーが無ければ nullptr" },
  "エラー": { "std::runtime_error": "object がオブジェクトでない時" }
}
*/
const JsonValue* object_member(const JsonValue& object, const std::string& key) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::runtime_error("model descriptor expects a JSON object");
    }
    return object.find(key);
}

/*
{
  "責務": { "string_member": "オブジェクトの文字列の項目を読む。項目が無ければ fallback、型が違えば例外にする" },
  "引数": {
    "object": "探す対象の JSON オブジェクト",
    "key": "キー名",
    "fallback": "項目が無い時に返す値"
  },
  "戻り値": { "string": "読んだ文字列、または fallback" },
  "エラー": { "std::runtime_error": "項目が文字列でない時" }
}
*/
std::string string_member(const JsonValue& object, const std::string& key, const std::string& fallback = {}) {
    const JsonValue* value = object_member(object, key);
    if (value == nullptr) return fallback;
    if (value->kind != JsonValue::Kind::String) {
        throw std::runtime_error("model descriptor field must be a string: " + key);
    }
    return value->string;
}

/*
{
  "責務": { "bool_member": "オブジェクトの真偽値の項目を読む。項目が無ければ fallback、型が違えば例外にする" },
  "引数": {
    "object": "探す対象の JSON オブジェクト",
    "key": "キー名",
    "fallback": "項目が無い時に返す値"
  },
  "戻り値": { "bool": "読んだ真偽値、または fallback" },
  "エラー": { "std::runtime_error": "項目が真偽値でない時" }
}
*/
bool bool_member(const JsonValue& object, const std::string& key, bool fallback) {
    const JsonValue* value = object_member(object, key);
    if (value == nullptr) return fallback;
    if (value->kind != JsonValue::Kind::Bool) {
        throw std::runtime_error("model descriptor field must be a boolean: " + key);
    }
    return value->boolean;
}

/*
{
  "責務": { "parse_assets": "model descriptor の assets 配列を構文木から読み、各 asset の id・type・path を必須として検証する" },
  "引数": { "root": "descriptor 全体の JSON オブジェクト" },
  "戻り値": { "vector<ModelAssetDescriptor>": "読んだ asset の並び。assets が無ければ空" },
  "エラー": { "std::runtime_error": "assets が配列でない、要素がオブジェクトでない、または必須項目が欠けている時" }
}
*/
std::vector<ModelAssetDescriptor> parse_assets(const JsonValue& root) {
    std::vector<ModelAssetDescriptor> assets;
    const JsonValue* list = object_member(root, "assets");
    if (list == nullptr) return assets;
    if (list->kind != JsonValue::Kind::Array) {
        throw std::runtime_error("model descriptor assets must be an array");
    }
    for (const JsonValue& object : list->array) {
        if (object.kind != JsonValue::Kind::Object) {
            throw std::runtime_error("model asset must be an object");
        }
        ModelAssetDescriptor asset;
        asset.id = string_member(object, "id");
        asset.type = string_member(object, "type");
        asset.path = string_member(object, "path");
        asset.required = bool_member(object, "required", true);
        if (asset.id.empty() || asset.type.empty() || asset.path.empty()) {
            throw std::runtime_error("model asset requires id, type and path");
        }
        assets.push_back(std::move(asset));
    }
    return assets;
}

}  // namespace

ModelRootDescriptor load_model_root_descriptor(const std::string& path) {
    const std::string text = read_all(path);
    const JsonValue root = parse_model_json(text);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::runtime_error("model descriptor must be a JSON object");
    }
    ModelRootDescriptor descriptor;
    descriptor.format = string_member(root, "format", descriptor.format);
    descriptor.model_id = string_member(root, "model_id");
    descriptor.model_kind = string_member(root, "model_kind");
    descriptor.engine = string_member(root, "engine");
    descriptor.assets = parse_assets(root);
    descriptor.source_directory = std::filesystem::absolute(std::filesystem::path(path)).parent_path().string();

    if (descriptor.model_id.empty() || descriptor.model_kind.empty() || descriptor.engine.empty()) {
        throw std::runtime_error("model descriptor requires model_id, model_kind and engine");
    }
    return descriptor;
}

std::string find_model_asset_path(
    const ModelRootDescriptor& descriptor,
    const std::string& asset_id) {
    namespace fs = std::filesystem;
    for (const auto& asset : descriptor.assets) {
        if (asset.id != asset_id) continue;
        fs::path path(asset.path);
        if (path.is_relative()) path = fs::path(descriptor.source_directory) / path;
        return path.string();
    }
    return {};
}

}  // namespace kadoka::othello
