#include "simple_learning/artifact.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kadoka_othello/input_contract.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/sha256.hpp"
#include "simple_learning/runtime.hpp"

namespace kadoka::othello::simple_learning {

namespace {

// 各 JSON 書式の識別名
constexpr std::string_view kManifestFormatV1 = "kadoka.simple_learning.manifest.v1";
constexpr std::string_view kModelFormatV1 = "kadoka.simple_learning.model.v1";
constexpr std::string_view kMetadataFormatV1 = "kadoka.simple_learning.metadata.v1";
constexpr std::string_view kInputContractFormatV1 = "kadoka.simple_learning.input_contract.v1";

// 固定 architecture の tensor order（名前と形）。network.json に書き、読み込み時に照合する
/*
{
  "責務": {
    "TensorSpec": "tensor の名前と形を保持する（#313）"
  },
  "フィールド": {
    "name": "tensor の名前",
    "shape": "形（次元ごとの長さ）"
  }
}
*/
struct TensorSpec {
    const char* name;
    std::vector<std::size_t> shape;
};

/*
{
  "責務": {
    "canonical_tensors": "固定 architecture の tensor order（名前と形）を返す（#313）"
  },
  "戻り値": {
    "vector<TensorSpec>": "8 個の tensor の記述"
  }
}
*/
std::vector<TensorSpec> canonical_tensors() {
    return {
        {"dense1.weight", {kHidden1Size, kInputSize}},
        {"dense1.bias", {kHidden1Size}},
        {"dense2.weight", {kHidden2Size, kHidden1Size}},
        {"dense2.bias", {kHidden2Size}},
        {"policy.weight", {kPolicySize, kHidden2Size}},
        {"policy.bias", {kPolicySize}},
        {"value.weight", {1, kHidden2Size}},
        {"value.bias", {1}},
    };
}

// 「sha256:<64桁>」の形にする
/*
{
  "責務": {
    "sha256_label": "バイト列の sha256 を sha256:<64桁> の形にする（#313）"
  },
  "戻り値": {
    "string": "sha256:<64桁の小文字 16 進数>"
  }
}
*/
std::string sha256_label(std::string_view bytes) {
    return "sha256:" + sha256_hex(bytes);
}

// 形の並びを JSON の配列にする（例: [128,301]）
/*
{
  "責務": {
    "shape_json": "形の並びを JSON の配列の文字列にする（#313）"
  },
  "戻り値": {
    "string": "例: [128,301]"
  }
}
*/
std::string shape_json(const std::vector<std::size_t>& shape) {
    std::string out = "[";
    for (std::size_t i = 0; i < shape.size(); ++i) {
        if (i > 0) out += ",";
        out += std::to_string(shape[i]);
    }
    return out + "]";
}

// float を little-endian の 4 バイトにして末尾へ追加する（処理系のエンディアンに依らない）
/*
{
  "責務": {
    "append_f32_le": "float を little-endian の 4 バイトにして末尾へ追加する（#313）"
  },
  "引数": {
    "out": "追加先の文字列",
    "value": "書く値"
  },
  "補足": [
    "処理系のエンディアンに依らない書式にする"
  ]
}
*/
void append_f32_le(std::string& out, float value) {
    std::uint32_t bits = 0;
    static_assert(sizeof(bits) == sizeof(value), "float は 32bit である必要がある");
    std::memcpy(&bits, &value, sizeof(bits));
    for (int shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<char>((bits >> shift) & 0xFFu));
    }
}

// little-endian の 4 バイトから float を作る
/*
{
  "責務": {
    "read_f32_le": "little-endian の 4 バイトから float を作る（#313）"
  },
  "引数": {
    "bytes": "バイト列",
    "offset": "先頭バイトの位置（4 バイト読む）"
  },
  "戻り値": {
    "float": "読んだ値"
  }
}
*/
float read_f32_le(const std::string& bytes, std::size_t offset) {
    std::uint32_t bits = 0;
    for (int i = 0; i < 4; ++i) {
        bits |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset + i])) << (8 * i);
    }
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

// ファイル全体を読む。読めなければ例外
/*
{
  "責務": {
    "read_file": "ファイル全体をバイト列として読む（#313）"
  },
  "エラー": {
    "runtime_error": "開けない・読めない時"
  }
}
*/
std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("artifact のファイルを開けない: " + path.filename().string());
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    if (in.bad()) {
        throw std::runtime_error("artifact のファイルを読めない: " + path.filename().string());
    }
    return buffer.str();
}

// バイト列を書く。失敗したら例外
/*
{
  "責務": {
    "write_file": "バイト列をファイルへ書く（#313）"
  },
  "副作用": "ファイルを作り、上書きする",
  "エラー": {
    "runtime_error": "作れない・書けない時"
  }
}
*/
void write_file(const std::filesystem::path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("artifact のファイルを作れない: " + path.filename().string());
    }
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.flush();
    if (!out) {
        throw std::runtime_error("artifact のファイルを書けない: " + path.filename().string());
    }
}

// オブジェクトから必須のキーを探す。無ければ例外
/*
{
  "責務": {
    "require_field": "オブジェクトから必須のキーの値を探す（#313）"
  },
  "戻り値": {
    "JsonValue": "値への参照"
  },
  "エラー": {
    "runtime_error": "オブジェクトでない・キーが無い時"
  }
}
*/
const JsonValue& require_field(const JsonValue& object, std::string_view key, const char* where) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::runtime_error(std::string(where) + " はオブジェクトでなければならない");
    }
    const JsonValue* value = object.find(key);
    if (value == nullptr) {
        throw std::runtime_error(std::string(where) + " に必須のキーが無い: " + std::string(key));
    }
    return *value;
}

// 必須の文字列を読む
/*
{
  "責務": {
    "string_field": "必須の文字列の値を読む（#313）"
  },
  "エラー": {
    "runtime_error": "文字列でない時"
  }
}
*/
std::string string_field(const JsonValue& object, std::string_view key, const char* where) {
    const JsonValue& value = require_field(object, key, where);
    if (value.kind != JsonValue::Kind::String) {
        throw std::runtime_error(std::string(where) + " の " + std::string(key) + " は文字列");
    }
    return value.string;
}

// 数字だけの字句を非負整数として読む（小数・符号・指数は拒否する）
/*
{
  "責務": {
    "digits_to_uint": "数字だけの字句を非負整数（u64）として読む。u64 の範囲を超える値は拒否する（#313・#314）"
  },
  "エラー": {
    "runtime_error": "数字以外・空・u64 を超える時"
  }
}
*/
std::uint64_t digits_to_uint(const std::string& token, const char* where) {
    if (token.empty()) {
        throw std::runtime_error(std::string(where) + " は非負整数の字句でなければならない");
    }
    std::uint64_t value = 0;
    for (char c : token) {
        if (c < '0' || c > '9') {
            throw std::runtime_error(std::string(where) + " は非負整数の字句でなければならない");
        }
        const auto digit = static_cast<std::uint64_t>(c - '0');
        // 64bit の seed は 20 桁になりうるため、桁数ではなく溢れで判定する
        if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
            throw std::runtime_error(std::string(where) + " が u64 の範囲を超える");
        }
        value = value * 10 + digit;
    }
    return value;
}

// 必須の非負整数（JSON の数値）を読む
/*
{
  "責務": {
    "uint_field": "必須の非負整数（JSON の数値）を読む（#313）"
  },
  "エラー": {
    "runtime_error": "数値でない・小数を含む時"
  }
}
*/
std::uint64_t uint_field(const JsonValue& object, std::string_view key, const char* where) {
    const JsonValue& value = require_field(object, key, where);
    if (value.kind != JsonValue::Kind::Number) {
        throw std::runtime_error(std::string(where) + " の " + std::string(key) + " は数値");
    }
    return digits_to_uint(value.number_token, where);
}

// 文字列として書かれた 64bit の整数（seed）を読む
/*
{
  "責務": {
    "string_uint_field": "文字列として書かれた 64bit の整数（seed）を読む（#313）"
  },
  "エラー": {
    "runtime_error": "数字の文字列でない時"
  }
}
*/
std::uint64_t string_uint_field(const JsonValue& object, std::string_view key, const char* where) {
    return digits_to_uint(string_field(object, key, where), where);
}

// 文字列が期待値と一致することを確かめる
/*
{
  "責務": {
    "expect_equal": "文字列が期待値と一致することを確かめる（#313）"
  },
  "エラー": {
    "runtime_error": "一致しない時"
  }
}
*/
void expect_equal(const std::string& actual, std::string_view expected, const char* what) {
    if (actual != expected) {
        throw std::runtime_error(std::string(what) + " が期待と一致しない: " + actual);
    }
}

// 整数が期待値と一致することを確かめる
/*
{
  "責務": {
    "expect_uint": "整数が期待値と一致することを確かめる（#313）"
  },
  "エラー": {
    "runtime_error": "一致しない時"
  }
}
*/
void expect_uint(std::uint64_t actual, std::uint64_t expected, const char* what) {
    if (actual != expected) {
        throw std::runtime_error(std::string(what) + " が期待と一致しない");
    }
}

// 必須の JSON ファイルを読んで厳密に parse する
/*
{
  "責務": {
    "read_json": "必須の JSON ファイルを読み、厳密に parse する（#313）"
  },
  "エラー": {
    "runtime_error": "ファイルが無い・JSON として不正な時"
  }
}
*/
JsonValue read_json(const std::map<std::string, std::string>& files, const std::string& name) {
    const auto found = files.find(name);
    if (found == files.end()) {
        throw std::runtime_error("artifact に必須のファイルが無い: " + name);
    }
    return parse_json_strict(found->second);
}

}  // namespace

std::string artifact_namespace_dir(
    const std::string& root,
    std::size_t board_size,
    const std::string& run_fingerprint) {
    if (board_size != kBoardSize10) {
        throw std::invalid_argument("simple_learning.unsupported_board: 名前空間は盤面 10 のみ（#316）");
    }
    // sha256:<64桁の小文字 16 進数> の形だけを受け付ける
    const bool well_formed = run_fingerprint.size() == 7 + 64 &&
                             run_fingerprint.compare(0, 7, "sha256:") == 0 &&
                             run_fingerprint.find_first_not_of("0123456789abcdef", 7) == std::string::npos;
    if (!well_formed) {
        throw std::invalid_argument("run_fingerprint は sha256:<64桁> の形でなければならない");
    }
    // 人が読める名前（盤面サイズを含む）。run_id は fingerprint の先頭 16 桁
    const std::string run_id = run_fingerprint.substr(7, 16);
    return root + "/othello/standard/" + std::to_string(board_size) + "x" + std::to_string(board_size) +
           "/simple_learning/" + run_id;
}

std::string promotion_identity_key(
    std::string_view system,
    std::size_t board_size,
    const std::string& fingerprint) {
    if (system.empty()) {
        throw std::invalid_argument("昇格の系統の名前は空にできない（#316）");
    }
    if (board_size != kBoardSize10) {
        throw std::invalid_argument("simple_learning.unsupported_board: 昇格の識別子は盤面 10 のみ（#316）");
    }
    const bool well_formed = fingerprint.size() == 7 + 64 && fingerprint.compare(0, 7, "sha256:") == 0 &&
                             fingerprint.find_first_not_of("0123456789abcdef", 7) == std::string::npos;
    if (!well_formed) {
        throw std::invalid_argument("昇格の fingerprint は sha256:<64桁> の形でなければならない");
    }
    return std::string(system) + "/othello/standard/" + std::to_string(board_size) + "x" +
           std::to_string(board_size) + "/" + fingerprint;
}

void save_artifact(
    const std::string& directory,
    const Network& network,
    const ArtifactMetadata& metadata) {
    validate_network_shapes(network);
    if (!network_is_finite(network)) {
        throw std::invalid_argument("NaN または Inf の重みは保存できない");
    }
    if (metadata.model_id.empty()) {
        throw std::invalid_argument("model_id は空にできない");
    }
    // 学習 run の情報は 3 つとも設定するか、3 つとも空にする（#314）
    const bool has_run_info = !metadata.trainer_version.empty() || !metadata.run_id.empty() ||
                              !metadata.run_fingerprint.empty();
    const bool has_all_run_info = !metadata.trainer_version.empty() && !metadata.run_id.empty() &&
                                  !metadata.run_fingerprint.empty();
    if (has_run_info && !has_all_run_info) {
        throw std::invalid_argument("学習 run の情報は trainer_version・run_id・run_fingerprint をそろえて設定する");
    }

    const std::filesystem::path root(directory);
    if (std::filesystem::exists(root / kManifestFileName)) {
        throw std::runtime_error("既存の artifact があるため上書きしない");
    }
    std::filesystem::create_directories(root);

    // weights.f32: canonical tensor order の little-endian f32
    std::string weights;
    const std::vector<float> flat = flatten_network(network);
    weights.reserve(flat.size() * 4);
    for (float value : flat) {
        append_f32_le(weights, value);
    }
    const std::string weights_sha = sha256_label(weights);

    // network.json: 固定 architecture の記述と重みの参照
    std::string tensor_order;
    for (const TensorSpec& tensor : canonical_tensors()) {
        if (!tensor_order.empty()) tensor_order += ",";
        tensor_order += "{\"name\":" + json_quote(tensor.name) +
                        ",\"shape\":" + shape_json(tensor.shape) + "}";
    }
    const std::string network_json =
        "{\n"
        "  \"format\": \"" + std::string(kNetworkFormatV1) + "\",\n"
        "  \"version\": 1,\n"
        "  \"architecture_id\": \"" + std::string(kArchitectureIdMlp10V1) + "\",\n"
        "  \"dtype\": \"f32\",\n"
        "  \"endianness\": \"little\",\n"
        "  \"input_size\": " + std::to_string(kInputSize) + ",\n"
        "  \"layers\": [\n"
        "    {\"name\":\"dense1\",\"in\":" + std::to_string(kInputSize) + ",\"out\":" + std::to_string(kHidden1Size) + ",\"activation\":\"relu\"},\n"
        "    {\"name\":\"dense2\",\"in\":" + std::to_string(kHidden1Size) + ",\"out\":" + std::to_string(kHidden2Size) + ",\"activation\":\"relu\"},\n"
        "    {\"name\":\"policy\",\"in\":" + std::to_string(kHidden2Size) + ",\"out\":" + std::to_string(kPolicySize) + ",\"activation\":\"none\"},\n"
        "    {\"name\":\"value\",\"in\":" + std::to_string(kHidden2Size) + ",\"out\":1,\"activation\":\"tanh\"}\n"
        "  ],\n"
        "  \"tensor_order\": [" + tensor_order + "],\n"
        "  \"move_encoding\": " + json_quote(kSimpleLearningMoveEncodingV1) + ",\n"
        "  \"weights\": {\"file\":\"" + std::string(kWeightsFileName) + "\",\"element_count\":" +
        std::to_string(kParameterCount) + ",\"bytes\":" + std::to_string(weights.size()) +
        ",\"sha256\":" + json_quote(weights_sha) + "}\n"
        "}\n";

    // input_contract.json: 入力の並びと盤面・MoveEncoding の版。契約の fingerprint も書く（#406）
    const std::string contract_fingerprint = input_contract_fingerprint(simple_learning_runtime_contract());
    const std::string input_contract_json =
        "{\n"
        "  \"format\": \"" + std::string(kInputContractFormatV1) + "\",\n"
        "  \"input_contract\": " + json_quote(kSimpleLearningInputContractV1) + ",\n"
        "  \"board_size\": " + std::to_string(kBoardSize10) + ",\n"
        "  \"input_size\": " + std::to_string(kInputSize) + ",\n"
        "  \"perspective\": \"side_to_move\",\n"
        "  \"contract_fingerprint\": " + json_quote(contract_fingerprint) + ",\n"
        "  \"layout\": [\n"
        "    {\"name\":\"own\",\"offset\":0,\"size\":100},\n"
        "    {\"name\":\"opponent\",\"offset\":100,\"size\":100},\n"
        "    {\"name\":\"legal\",\"offset\":200,\"size\":100},\n"
        "    {\"name\":\"phase\",\"offset\":300,\"size\":1}\n"
        "  ],\n"
        "  \"phase\": \"empty_count_div_100\",\n"
        "  \"policy_index\": \"row_major_0_99_pass_100\",\n"
        "  \"move_encoding\": " + json_quote(kSimpleLearningMoveEncodingV1) + "\n"
        "}\n";

    // model.json: engine・architecture・参照先
    const std::string model_json =
        "{\n"
        "  \"engine\": \"" + std::string(kEngineSimpleLearningV1) + "\",\n"
        "  \"format\": \"" + std::string(kModelFormatV1) + "\",\n"
        "  \"model_id\": " + json_quote(metadata.model_id) + ",\n"
        "  \"architecture_id\": \"" + std::string(kArchitectureIdMlp10V1) + "\",\n"
        "  \"network\": \"" + std::string(kNetworkFileName) + "\",\n"
        "  \"input_contract\": \"" + std::string(kInputContractFileName) + "\"\n"
        "}\n";

    // metadata.json: seed は JSON の数値の精度を避けるため文字列で書く
    // 学習 run の情報は設定されている時だけ書く（#313 の artifact と同じ形を保つ）
    std::string run_info;
    if (has_run_info) {
        run_info = ",\n  \"trainer_version\": " + json_quote(metadata.trainer_version) +
                   ",\n  \"run_id\": " + json_quote(metadata.run_id) +
                   ",\n  \"run_fingerprint\": " + json_quote(metadata.run_fingerprint);
    }
    const std::string metadata_json =
        "{\n"
        "  \"format\": \"" + std::string(kMetadataFormatV1) + "\",\n"
        "  \"model_id\": " + json_quote(metadata.model_id) + ",\n"
        "  \"init_seed\": \"" + std::to_string(metadata.init_seed) + "\",\n"
        "  \"training_seed\": \"" + std::to_string(metadata.training_seed) + "\",\n"
        "  \"training_examples\": " + std::to_string(metadata.training_examples) + ",\n"
        "  \"training_updates\": " + std::to_string(metadata.training_updates) + run_info + "\n"
        "}\n";

    // 各ファイルを書いてから、最後に sha256 を持つ manifest を書く
    const std::vector<std::pair<std::string, std::string>> files = {
        {std::string(kModelFileName), model_json},
        {std::string(kMetadataFileName), metadata_json},
        {std::string(kInputContractFileName), input_contract_json},
        {std::string(kNetworkFileName), network_json},
        {std::string(kWeightsFileName), weights},
    };
    std::string manifest_files;
    for (const auto& [name, bytes] : files) {
        write_file(root / name, bytes);
        if (!manifest_files.empty()) manifest_files += ",\n";
        manifest_files += "    {\"path\":" + json_quote(name) + ",\"bytes\":" +
                          std::to_string(bytes.size()) + ",\"sha256\":" +
                          json_quote(sha256_label(bytes)) + "}";
    }
    const std::string manifest_json =
        "{\n"
        "  \"format\": \"" + std::string(kManifestFormatV1) + "\",\n"
        "  \"engine\": \"" + std::string(kEngineSimpleLearningV1) + "\",\n"
        "  \"files\": [\n" + manifest_files + "\n  ]\n"
        "}\n";
    write_file(root / kManifestFileName, manifest_json);
}

LoadedArtifact load_artifact(const std::string& directory) {
    const std::filesystem::path root(directory);

    // 1. manifest の各ファイルのサイズと sha256 を確かめ、読んだ内容を保持する
    const JsonValue manifest = parse_json_strict(read_file(root / kManifestFileName));
    expect_equal(string_field(manifest, "format", "manifest"), kManifestFormatV1, "manifest の形式");
    expect_equal(string_field(manifest, "engine", "manifest"), kEngineSimpleLearningV1, "manifest の engine");

    const JsonValue& listed = require_field(manifest, "files", "manifest");
    if (listed.kind != JsonValue::Kind::Array) {
        throw std::runtime_error("manifest の files は配列でなければならない");
    }
    std::map<std::string, std::string> files;
    for (const JsonValue& entry : listed.array) {
        const std::string name = string_field(entry, "path", "manifest.files[]");
        // パス区切りや親ディレクトリを許さず、既知の名前だけを読む
        const bool known = name == kModelFileName || name == kMetadataFileName ||
                           name == kInputContractFileName || name == kNetworkFileName ||
                           name == kWeightsFileName;
        if (!known) {
            throw std::runtime_error("manifest に未知のファイルがある: " + name);
        }
        if (files.count(name) != 0) {
            throw std::runtime_error("manifest にファイルが重複している: " + name);
        }
        const std::string bytes = read_file(root / name);
        if (bytes.size() != uint_field(entry, "bytes", "manifest.files[]")) {
            throw std::runtime_error("artifact のファイルのサイズが一致しない（切り詰め・余分なバイトの疑い）: " + name);
        }
        if (sha256_label(bytes) != string_field(entry, "sha256", "manifest.files[]")) {
            throw std::runtime_error("artifact のファイルの sha256 が一致しない: " + name);
        }
        files.emplace(name, bytes);
    }
    for (std::string_view required : {kModelFileName, kMetadataFileName, kInputContractFileName,
                                      kNetworkFileName, kWeightsFileName}) {
        if (files.count(std::string(required)) == 0) {
            throw std::runtime_error("manifest に必須のファイルが無い: " + std::string(required));
        }
    }

    // 2. 入力契約: 盤面の一辺・入力の並び・MoveEncoding の版を検査する
    const JsonValue contract = read_json(files, std::string(kInputContractFileName));
    expect_equal(string_field(contract, "format", "input_contract"), kInputContractFormatV1, "input_contract の形式");
    expect_equal(string_field(contract, "input_contract", "input_contract"), kSimpleLearningInputContractV1, "入力契約");
    expect_uint(uint_field(contract, "board_size", "input_contract"), kBoardSize10, "盤面の一辺（10 のみ対応）");
    expect_uint(uint_field(contract, "input_size", "input_contract"), kInputSize, "入力の長さ");
    expect_equal(string_field(contract, "move_encoding", "input_contract"), kSimpleLearningMoveEncodingV1, "MoveEncoding の版");
    expect_equal(string_field(contract, "perspective", "input_contract"), "side_to_move", "入力の視点");
    // 学習時の契約を読み直し、実行時の契約と一致することと、記録された fingerprint が一致することを確かめる（#406）
    InputContract trained;
    trained.name = string_field(contract, "input_contract", "input_contract");
    trained.board_size = uint_field(contract, "board_size", "input_contract");
    trained.input_size = uint_field(contract, "input_size", "input_contract");
    trained.move_encoding = string_field(contract, "move_encoding", "input_contract");
    trained.perspective = string_field(contract, "perspective", "input_contract");
    const std::string recorded = string_field(contract, "contract_fingerprint", "input_contract");
    if (recorded != input_contract_fingerprint(trained)) {
        throw std::runtime_error("input_contract の fingerprint が内容と一致しない（改ざんまたは破損）");
    }
    check_input_contract_compatible(trained, simple_learning_runtime_contract());

    // 3. model.json: engine・architecture・参照先
    const JsonValue model = read_json(files, std::string(kModelFileName));
    expect_equal(string_field(model, "engine", "model"), kEngineSimpleLearningV1, "model の engine");
    expect_equal(string_field(model, "format", "model"), kModelFormatV1, "model の形式");
    expect_equal(string_field(model, "architecture_id", "model"), kArchitectureIdMlp10V1, "architecture id");
    expect_equal(string_field(model, "network", "model"), kNetworkFileName, "network の参照");
    expect_equal(string_field(model, "input_contract", "model"), kInputContractFileName, "input_contract の参照");
    const std::string model_id = string_field(model, "model_id", "model");
    if (model_id.empty()) {
        throw std::runtime_error("model_id は空にできない");
    }

    // 4. network.json: 形・tensor order・MoveEncoding・重みの参照
    const JsonValue network_doc = read_json(files, std::string(kNetworkFileName));
    expect_equal(string_field(network_doc, "format", "network"), kNetworkFormatV1, "network の形式");
    expect_uint(uint_field(network_doc, "version", "network"), 1, "network の版");
    expect_equal(string_field(network_doc, "architecture_id", "network"), kArchitectureIdMlp10V1, "network の architecture id");
    expect_equal(string_field(network_doc, "dtype", "network"), "f32", "dtype");
    expect_equal(string_field(network_doc, "endianness", "network"), "little", "endianness");
    expect_uint(uint_field(network_doc, "input_size", "network"), kInputSize, "network の入力長");
    expect_equal(string_field(network_doc, "move_encoding", "network"), kSimpleLearningMoveEncodingV1, "network の MoveEncoding");

    const JsonValue& order = require_field(network_doc, "tensor_order", "network");
    const std::vector<TensorSpec> expected_order = canonical_tensors();
    if (order.kind != JsonValue::Kind::Array || order.array.size() != expected_order.size()) {
        throw std::runtime_error("tensor_order の数が固定 architecture と一致しない");
    }
    for (std::size_t i = 0; i < expected_order.size(); ++i) {
        const JsonValue& tensor = order.array[i];
        expect_equal(string_field(tensor, "name", "tensor_order[]"), expected_order[i].name, "tensor order の名前");
        const JsonValue& shape = require_field(tensor, "shape", "tensor_order[]");
        if (shape.kind != JsonValue::Kind::Array || shape.array.size() != expected_order[i].shape.size()) {
            throw std::runtime_error("tensor の形の次元数が一致しない");
        }
        for (std::size_t d = 0; d < shape.array.size(); ++d) {
            if (shape.array[d].kind != JsonValue::Kind::Number) {
                throw std::runtime_error("tensor の形は数値でなければならない");
            }
            expect_uint(digits_to_uint(shape.array[d].number_token, "tensor の形"),
                        expected_order[i].shape[d], "tensor の形");
        }
    }

    const JsonValue& weights_ref = require_field(network_doc, "weights", "network");
    expect_equal(string_field(weights_ref, "file", "network.weights"), kWeightsFileName, "重みの参照先");
    expect_uint(uint_field(weights_ref, "element_count", "network.weights"), kParameterCount, "重みの要素数");
    const std::string& weights = files.at(std::string(kWeightsFileName));
    expect_uint(uint_field(weights_ref, "bytes", "network.weights"), kParameterCount * 4, "重みのバイト数");
    // 切り詰め・余分なバイトは要素数の整合で拒否する
    if (weights.size() != kParameterCount * 4) {
        throw std::runtime_error("weights.f32 のサイズが固定 architecture と一致しない（切り詰め・余分なバイトの疑い）");
    }
    const std::string weights_sha = sha256_label(weights);
    expect_equal(string_field(weights_ref, "sha256", "network.weights"), weights_sha, "重みの sha256");

    // 5. 重みを読み、NaN と Inf を拒否する
    std::vector<float> flat(kParameterCount);
    for (std::size_t i = 0; i < kParameterCount; ++i) {
        flat[i] = read_f32_le(weights, i * 4);
        if (!std::isfinite(flat[i])) {
            throw std::runtime_error("weights.f32 に NaN または Inf がある");
        }
    }

    // 6. metadata.json: model_id は model.json と一致しなければならない
    const JsonValue metadata_doc = read_json(files, std::string(kMetadataFileName));
    expect_equal(string_field(metadata_doc, "format", "metadata"), kMetadataFormatV1, "metadata の形式");
    expect_equal(string_field(metadata_doc, "model_id", "metadata"), model_id, "metadata の model_id");

    LoadedArtifact loaded;
    loaded.network = unflatten_network(flat);
    validate_network_shapes(loaded.network);
    loaded.metadata.model_id = model_id;
    loaded.metadata.init_seed = string_uint_field(metadata_doc, "init_seed", "metadata");
    loaded.metadata.training_seed = string_uint_field(metadata_doc, "training_seed", "metadata");
    loaded.metadata.training_examples = static_cast<std::size_t>(uint_field(metadata_doc, "training_examples", "metadata"));
    loaded.metadata.training_updates = static_cast<std::size_t>(uint_field(metadata_doc, "training_updates", "metadata"));
    // 学習 run の情報は任意（#313 の artifact には無い）。あるなら 3 つとも揃い、fingerprint の書式が正しいこと
    if (metadata_doc.find("run_fingerprint") != nullptr || metadata_doc.find("trainer_version") != nullptr ||
        metadata_doc.find("run_id") != nullptr) {
        loaded.metadata.trainer_version = string_field(metadata_doc, "trainer_version", "metadata");
        loaded.metadata.run_id = string_field(metadata_doc, "run_id", "metadata");
        loaded.metadata.run_fingerprint = string_field(metadata_doc, "run_fingerprint", "metadata");
        const std::string& fingerprint = loaded.metadata.run_fingerprint;
        const bool well_formed = fingerprint.size() == 7 + 64 && fingerprint.compare(0, 7, "sha256:") == 0 &&
                                 fingerprint.find_first_not_of("0123456789abcdef", 7) == std::string::npos;
        if (!well_formed || loaded.metadata.run_id.size() != 16 ||
            fingerprint.compare(7, 16, loaded.metadata.run_id) != 0) {
            throw std::runtime_error("metadata の run_fingerprint・run_id の書式が不正、または一致しない");
        }
    }
    loaded.weights_sha256 = weights_sha;
    return loaded;
}

}  // namespace kadoka::othello::simple_learning
