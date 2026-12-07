#include "simple_learning/trainer.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numeric>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/seed_context.hpp"
#include "kadoka_othello/sha256.hpp"
#include "simple_learning/rng.hpp"

namespace fs = std::filesystem;

namespace kadoka::othello::simple_learning {

namespace {

// fingerprint の材料にする trainer の記述（版を変えたら値も変える）
constexpr std::string_view kCodeDescriptorV1 =
    "kadoka.simple_learning.trainer.code.v1;seed_derivation=1;shuffle=fisher_yates_splitmix64;"
    "update=sequential_sgd;decay=weights_only";
// 損失の記述（policy と value の式）
constexpr std::string_view kLossDescriptorV1 =
    "policy=softmax_cross_entropy_soft_target;value=weighted_squared_error_tanh";
// 乱数の導出に使う構成要素の識別子
constexpr std::string_view kTrainerComponentId = "simple_learning.mlp10";
// generation の名前の接頭辞と桁数、途中で書く一時 directory の接頭辞
constexpr std::string_view kGenerationPrefix = "gen-";
constexpr std::size_t kGenerationDigits = 6;
constexpr std::string_view kTmpPrefix = ".tmp-";
// Huber 損失の delta（value の誤差の境目）
constexpr double kHuberDelta = 1.0;
// fingerprint の接頭辞「sha256:」の長さ
constexpr std::size_t kShaPrefixLength = 7;

/*
{
  "責務": { "RunState": "学習の途中の状態（重み・epoch 数・損失の履歴・stream の状態）を保持する（#314）" },
  "フィールド": {
    "network": "現在の重み",
    "epochs_completed": "完了した epoch 数",
    "epoch_data_loss": "epoch ごとの平均のデータ損失",
    "updates": "重みを更新した回数",
    "shuffle_state": "dataset_shuffle の stream の状態",
    "minibatch_state": "minibatch_sampling の stream の状態（予約）"
  }
}
*/
struct RunState {
    Network network;
    std::size_t epochs_completed{0};
    std::vector<double> epoch_data_loss;
    std::size_t updates{0};
    std::uint64_t shuffle_state{0};
    std::uint64_t minibatch_state{0};
};

/*
{
  "責務": { "RunDescriptor": "run.json に書く run の識別情報と進み具合を保持する（#314）" },
  "フィールド": {
    "config": "学習 run の設定",
    "dataset_fp": "dataset の fingerprint",
    "run_fp": "run の fingerprint",
    "contract_fp": "contract の fingerprint",
    "seeds": "用途ごとの seed",
    "train_n": "学習の例の数",
    "holdout_n": "holdout の例の数",
    "epochs_completed": "完了した epoch 数"
  }
}
*/
struct RunDescriptor {
    TrainingRunConfig config;
    std::string dataset_fp;
    std::string run_fp;
    std::string contract_fp;
    RunStreamSeeds seeds;
    std::size_t train_n{0};
    std::size_t holdout_n{0};
    std::size_t epochs_completed{0};
};

/*
{
  "責務": { "sha_label": "バイト列の sha256 を sha256:<64桁> の形にする（#314）" },
  "戻り値": { "string": "sha256:<64桁の小文字 16 進数>" }
}
*/
std::string sha_label(std::string_view bytes) {
    return "sha256:" + sha256_hex(bytes);
}

/*
{
  "責務": { "hex_u64": "u64 を 16 桁の小文字 16 進数にする（#314）" },
  "引数": { "value": "変換する値" },
  "戻り値": { "string": "16 桁の 16 進数（先頭を 0 で埋める）" }
}
*/
std::string hex_u64(std::uint64_t value) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out(16, '0');
    for (int i = 15; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = kDigits[value & 0xFu];
        value >>= 4;
    }
    return out;
}

/*
{
  "責務": { "parse_hex_u64": "16 桁の 16 進数を u64 として読む（#314）" },
  "引数": {
    "text": "16 桁の 16 進数",
    "where": "エラー表示用の場所の名前"
  },
  "戻り値": { "uint64": "読んだ値" },
  "エラー": { "runtime_error": "16 桁でない・16 進数でない時" }
}
*/
std::uint64_t parse_hex_u64(std::string_view text, const char* where) {
    if (text.size() != 16) {
        throw std::runtime_error(std::string(where) + " は 16 桁の 16 進数でなければならない");
    }
    std::uint64_t value = 0;
    for (char c : text) {
        value <<= 4;
        if (c >= '0' && c <= '9') {
            value |= static_cast<std::uint64_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            value |= static_cast<std::uint64_t>(c - 'a' + 10);
        } else {
            throw std::runtime_error(std::string(where) + " は 16 進数でなければならない");
        }
    }
    return value;
}

/*
{
  "責務": { "f32_bits_hex": "float の IEEE のビットを 8 桁の 16 進数にする（#314）" },
  "引数": { "value": "変換する値" },
  "戻り値": { "string": "8 桁の 16 進数" },
  "補足": "表示の丸めに依らず、同じ値なら同じ文字列になる（fingerprint に使う）"
}
*/
std::string f32_bits_hex(float value) {
    std::uint32_t bits = 0;
    static_assert(sizeof(bits) == sizeof(value), "float は 32bit である必要がある");
    std::memcpy(&bits, &value, sizeof(bits));
    return hex_u64(bits).substr(8);
}

/*
{
  "責務": { "append_f32_le": "float を little-endian の 4 バイトにして末尾へ追加する（#314）" },
  "引数": {
    "out": "追加先の文字列",
    "value": "書く値"
  }
}
*/
void append_f32_le(std::string& out, float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    for (int shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<char>((bits >> shift) & 0xFFu));
    }
}

/*
{
  "責務": { "parse_decimal_u64": "数字だけの 10 進数の文字列を u64 として読む（#314）" },
  "引数": { "text": "数字だけの文字列", "where": "エラー表示用の場所の名前" },
  "戻り値": { "uint64": "読んだ値" },
  "エラー": { "runtime_error": "空・数字以外・u64 を超える時" }
}
*/
std::uint64_t parse_decimal_u64(std::string_view text, const char* where) {
    if (text.empty()) {
        throw std::runtime_error(std::string(where) + " は空にできない");
    }
    std::uint64_t value = 0;
    for (char c : text) {
        if (c < '0' || c > '9') {
            throw std::runtime_error(std::string(where) + " は 10 進数の文字列でなければならない");
        }
        const auto digit = static_cast<std::uint64_t>(c - '0');
        if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
            throw std::runtime_error(std::string(where) + " が u64 の範囲を超える");
        }
        value = value * 10 + digit;
    }
    return value;
}

/*
{
  "責務": { "format_double": "JSON の数値として、丸め無しに近い形（17 桁）で書く（#314）" },
  "引数": { "value": "書く値（有限であること）" },
  "戻り値": { "string": "10 進数の表記" }
}
*/
std::string format_double(double value) {
    std::ostringstream out;
    out.precision(17);
    out << value;
    return out.str();
}

/*
{
  "責務": { "read_bytes": "ファイル全体をバイト列として読む（#314）" },
  "引数": { "path": "読むファイル" },
  "戻り値": { "string": "内容" },
  "エラー": { "runtime_error": "開けない・読めない時" }
}
*/
std::string read_bytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("学習の出力ファイルを開けない: " + path.filename().string());
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    if (in.bad()) {
        throw std::runtime_error("学習の出力ファイルを読めない: " + path.filename().string());
    }
    return buffer.str();
}

/*
{
  "責務": { "write_bytes": "バイト列をファイルへ書く（#314）" },
  "引数": { "path": "書く先", "bytes": "内容" },
  "副作用": "ファイルを作り、上書きする",
  "エラー": { "runtime_error": "作れない・書けない時" }
}
*/
void write_bytes(const fs::path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("学習の出力ファイルを作れない: " + path.filename().string());
    }
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.flush();
    if (!out) {
        throw std::runtime_error("学習の出力ファイルを書けない: " + path.filename().string());
    }
}

/*
{
  "責務": { "write_atomic": "一時ファイルへ書いてから rename し、読む側に途中の内容を見せない（#314）" },
  "引数": { "path": "書く先", "bytes": "内容" },
  "副作用": "path と同じ場所に一時ファイルを作り、rename で置き換える",
  "エラー": { "runtime_error": "書けない・rename できない時" },
  "補足": "fsync は呼ばない。電源断に対する耐久性は保証しない（読む側の整合性は rename で保つ）"
}
*/
void write_atomic(const fs::path& path, const std::string& bytes) {
    fs::path tmp = path;
    tmp += ".tmp";
    write_bytes(tmp, bytes);
    fs::rename(tmp, path);
}

/*
{
  "責務": { "network_to_bytes": "重みを canonical tensor order の little-endian f32 のバイト列にする（#314）" },
  "引数": { "network": "重み" },
  "戻り値": { "string": "重みのバイト列（要素数 × 4）" },
  "エラー": { "invalid_argument": "形が固定 architecture と一致しない時" }
}
*/
std::string network_to_bytes(const Network& network) {
    validate_network_shapes(network);
    const std::vector<float> flat = flatten_network(network);
    std::string out;
    out.reserve(flat.size() * 4);
    for (float value : flat) {
        append_f32_le(out, value);
    }
    return out;
}

/*
{
  "責務": { "network_from_bytes": "little-endian f32 のバイト列から重みを作り、有限性と形を検査する（#314）" },
  "引数": { "bytes": "重みのバイト列" },
  "戻り値": { "Network": "読んだ重み" },
  "エラー": { "runtime_error": "サイズが一致しない・NaN や Inf を含む時" }
}
*/
Network network_from_bytes(const std::string& bytes) {
    if (bytes.size() != kParameterCount * 4) {
        throw std::runtime_error("checkpoint の重みのサイズが固定 architecture と一致しない（切り詰め・余分なバイトの疑い）");
    }
    std::vector<float> flat(kParameterCount);
    for (std::size_t i = 0; i < kParameterCount; ++i) {
        std::uint32_t bits = 0;
        for (int b = 0; b < 4; ++b) {
            bits |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i * 4 + static_cast<std::size_t>(b)])) << (8 * b);
        }
        float value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        if (!std::isfinite(value)) {
            throw std::runtime_error("checkpoint の重みに NaN または Inf がある");
        }
        flat[i] = value;
    }
    Network network = unflatten_network(flat);
    validate_network_shapes(network);
    return network;
}

/*
{
  "責務": { "contract_text": "入力契約・MoveEncoding・architecture の正準な記述を返す（#314）" },
  "戻り値": { "string": "key=value の行の並び" },
  "補足": "artifact.cpp の input_contract.json・network.json と同じ値にする。変えたら contract の fingerprint が変わる"
}
*/
std::string contract_text() {
    return std::string("input_contract=") + std::string(kSimpleLearningInputContractV1) + "\n" +
           "move_encoding=" + std::string(kSimpleLearningMoveEncodingV1) + "\n" +
           "architecture_id=" + std::string(kArchitectureIdMlp10V1) + "\n" +
           "board_size=" + std::to_string(kBoardSize10) + "\n" +
           "input_size=" + std::to_string(kInputSize) + "\n" +
           "policy_size=" + std::to_string(kPolicySize) + "\n" +
           "perspective=side_to_move\n" +
           "layout=own:0:100,opponent:100:100,legal:200:100,phase:300:1\n" +
           "phase=empty_count_div_100\n" +
           "policy_index=row_major_0_99_pass_100\n" +
           "layers=dense1:301:128:relu,dense2:128:64:relu,policy:64:101:none,value:64:1:tanh\n";
}

/*
{
  "責務": { "validate_config": "学習 run の設定が前提（値の範囲・空でない識別子・減衰の安定条件）を満たすかを検査する（#314）" },
  "引数": { "config": "検査する設定" },
  "エラー": { "invalid_argument": "いずれかを満たさない時" }
}
*/
void validate_config(const TrainingRunConfig& config) {
    if (config.model_id.empty()) {
        throw std::invalid_argument("model_id は空にできない");
    }
    if (config.dataset_recipe.empty()) {
        throw std::invalid_argument("dataset_recipe は空にできない");
    }
    if (!std::isfinite(config.learning_rate) || config.learning_rate <= 0.0f) {
        throw std::invalid_argument("学習率は 0 より大きく有限でなければならない");
    }
    if (!std::isfinite(config.value_loss_weight) || config.value_loss_weight < 0.0f) {
        throw std::invalid_argument("value 損失の重みは 0 以上の有限値でなければならない");
    }
    if (!std::isfinite(config.l2_weight_decay) || config.l2_weight_decay < 0.0f) {
        throw std::invalid_argument("L2 の係数は 0 以上の有限値でなければならない");
    }
    // 減衰の係数（1 − 学習率 × L2）が正であること（符号が反転すると発散する）
    if (static_cast<double>(config.learning_rate) * static_cast<double>(config.l2_weight_decay) >= 1.0) {
        throw std::invalid_argument("学習率と L2 の係数の積は 1 未満でなければならない");
    }
    if (config.epochs == 0) {
        throw std::invalid_argument("epoch 数は 1 以上でなければならない");
    }
    if (config.holdout_period < 2) {
        throw std::invalid_argument("holdout の周期は 2 以上でなければならない");
    }
}

/*
{
  "責務": { "generation_name": "generation 番号から directory の名前（gen-000001 の形）を作る（#314）" },
  "引数": { "generation": "generation 番号" },
  "戻り値": { "string": "gen- に 6 桁の番号を続けた名前" }
}
*/
std::string generation_name(std::uint64_t generation) {
    std::string digits = std::to_string(generation);
    if (digits.size() < kGenerationDigits) {
        digits.insert(0, kGenerationDigits - digits.size(), '0');
    }
    return std::string(kGenerationPrefix) + digits;
}

/*
{
  "責務": { "parse_generation_name": "directory の名前から generation 番号を読む（#314）" },
  "引数": { "name": "directory の名前" },
  "戻り値": { "optional<uint64>": "gen-NNNNNN の形なら番号、そうでなければ空" }
}
*/
std::optional<std::uint64_t> parse_generation_name(const std::string& name) {
    if (name.size() != kGenerationPrefix.size() + kGenerationDigits ||
        name.compare(0, kGenerationPrefix.size(), kGenerationPrefix) != 0) {
        return std::nullopt;
    }
    const std::string digits = name.substr(kGenerationPrefix.size());
    if (digits.find_first_not_of("0123456789") != std::string::npos) {
        return std::nullopt;
    }
    return parse_decimal_u64(digits, "generation 番号");
}

/*
{
  "責務": { "require_member": "JSON オブジェクトから必須のキーの値を探す（#314）" },
  "引数": { "object": "オブジェクト", "key": "キー", "where": "エラー表示用の場所" },
  "戻り値": { "JsonValue": "値への参照" },
  "エラー": { "runtime_error": "オブジェクトでない・キーが無い時" }
}
*/
const JsonValue& require_member(const JsonValue& object, std::string_view key, const char* where) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::runtime_error(std::string(where) + " はオブジェクトでなければならない");
    }
    const JsonValue* value = object.find(key);
    if (value == nullptr) {
        throw std::runtime_error(std::string(where) + " に必須のキーが無い: " + std::string(key));
    }
    return *value;
}

/*
{
  "責務": { "text_member": "必須の文字列の値を読む（#314）" },
  "戻り値": { "string": "文字列" },
  "エラー": { "runtime_error": "文字列でない時" }
}
*/
std::string text_member(const JsonValue& object, std::string_view key, const char* where) {
    const JsonValue& value = require_member(object, key, where);
    if (value.kind != JsonValue::Kind::String) {
        throw std::runtime_error(std::string(where) + " の " + std::string(key) + " は文字列");
    }
    return value.string;
}

/*
{
  "責務": { "uint_member": "必須の非負整数（JSON の数値）を読む（#314）" },
  "戻り値": { "uint64": "値" },
  "エラー": { "runtime_error": "数値でない・数字以外を含む時" }
}
*/
std::uint64_t uint_member(const JsonValue& object, std::string_view key, const char* where) {
    const JsonValue& value = require_member(object, key, where);
    if (value.kind != JsonValue::Kind::Number) {
        throw std::runtime_error(std::string(where) + " の " + std::string(key) + " は数値");
    }
    return parse_decimal_u64(value.number_token, where);
}

/*
{
  "責務": { "decimal_member": "文字列として書かれた 10 進数の u64（seed や stream の状態）を読む（#314）" },
  "戻り値": { "uint64": "値" },
  "エラー": { "runtime_error": "文字列でない・10 進数でない時" }
}
*/
std::uint64_t decimal_member(const JsonValue& object, std::string_view key, const char* where) {
    return parse_decimal_u64(text_member(object, key, where), where);
}

/*
{
  "責務": { "run_id_of": "run の fingerprint の接頭辞を外し、run_id（先頭 16 桁）を返す（#314）" },
  "引数": { "run_fingerprint": "sha256:<64桁>" },
  "戻り値": { "string": "先頭 16 桁" }
}
*/
std::string run_id_of(const std::string& run_fingerprint) {
    return run_fingerprint.substr(kShaPrefixLength, 16);
}

/*
{
  "責務": { "derive_stream_seed": "用途を指定して、学習 run の stream の seed を導出する（#314・#455）" },
  "引数": { "root_seed": "根の seed", "purpose": "用途（kSeedPurpose* のいずれか）" },
  "戻り値": { "uint64": "導出した seed" }
}
*/
std::uint64_t derive_stream_seed(std::uint64_t root_seed, std::string_view purpose) {
    SeedContext context;
    context.root_seed = root_seed;
    context.component_id = std::string(kTrainerComponentId);
    context.purpose = std::string(purpose);
    return derive_seed(context);
}

/*
{
  "責務": { "append_example": "学習の 1 例を fingerprint 用の固定の並びのバイト列にして追加する（#314）" },
  "引数": { "out": "追加先", "example": "書く例" },
  "補足": "入力・合法性・policy の目標・value の目標の順に、f32 のビットと 0 か 1 で書く"
}
*/
void append_example(std::string& out, const TrainingExample& example) {
    for (float value : example.input) {
        append_f32_le(out, value);
    }
    for (bool legal : example.legal) {
        out.push_back(legal ? '1' : '0');
    }
    for (float target : example.policy_target) {
        append_f32_le(out, target);
    }
    append_f32_le(out, example.value_target);
}

/*
{
  "責務": { "apply_weight_decay": "重みの行列（偏りは除く）に減衰の係数を掛ける（#314）" },
  "引数": {
    "network": "更新する重み",
    "factor": "掛ける係数（1 − 学習率 × L2 の係数）"
  },
  "副作用": "network の重みを書き換える"
}
*/
void apply_weight_decay(Network& network, float factor) {
    for (std::vector<float>* weights : {&network.dense1_weight, &network.dense2_weight,
                                        &network.policy_weight, &network.value_weight}) {
        for (float& weight : *weights) {
            weight *= factor;
        }
    }
}

/*
{
  "責務": { "run_json_text": "run.json の内容を作る（#314）" },
  "引数": {
    "descriptor": "run の識別情報と進み具合",
    "status": "running か completed",
    "holdout": "holdout の評価（完了していなければ null）"
  },
  "戻り値": { "string": "JSON の本文" }
}
*/
std::string run_json_text(const RunDescriptor& descriptor, std::string_view status, const HoldoutMetrics* holdout) {
    const TrainingRunConfig& config = descriptor.config;
    std::string holdout_text = "null";
    if (holdout != nullptr) {
        holdout_text = "{\"count\": " + std::to_string(holdout->count) +
                       ", \"policy_top1_agreement\": " + format_double(holdout->policy_top1_agreement) +
                       ", \"policy_cross_entropy\": " + format_double(holdout->policy_cross_entropy) +
                       ", \"value_huber\": " + format_double(holdout->value_huber) +
                       ", \"value_mae\": " + format_double(holdout->value_mae) + "}";
    }
    return "{\n"
           "  \"format\": " + json_quote(kRunFormatV1) + ",\n"
           "  \"trainer_version\": " + json_quote(kTrainerVersionV1) + ",\n"
           "  \"status\": " + json_quote(status) + ",\n"
           "  \"run_id\": " + json_quote(run_id_of(descriptor.run_fp)) + ",\n"
           "  \"run_fingerprint\": " + json_quote(descriptor.run_fp) + ",\n"
           "  \"contract_fingerprint\": " + json_quote(descriptor.contract_fp) + ",\n"
           "  \"dataset_fingerprint\": " + json_quote(descriptor.dataset_fp) + ",\n"
           "  \"recipe_fingerprint\": " + json_quote(sha_label(config.dataset_recipe)) + ",\n"
           "  \"code_fingerprint\": " + json_quote(sha_label(kCodeDescriptorV1)) + ",\n"
           "  \"architecture_id\": " + json_quote(kArchitectureIdMlp10V1) + ",\n"
           "  \"board_identity\": " + json_quote(kBoardIdentityV1) + ",\n"
           "  \"move_encoding\": " + json_quote(kSimpleLearningMoveEncodingV1) + ",\n"
           "  \"input_contract\": " + json_quote(kSimpleLearningInputContractV1) + ",\n"
           "  \"optimizer\": " + json_quote(kOptimizerSgdV1) + ",\n"
           "  \"loss\": " + json_quote(kLossDescriptorV1) + ",\n"
           "  \"determinism\": " + json_quote(kDeterminismLevelV1) + ",\n"
           "  \"model_id\": " + json_quote(config.model_id) + ",\n"
           "  \"dataset_recipe\": " + json_quote(config.dataset_recipe) + ",\n"
           "  \"root_seed\": " + json_quote(std::to_string(config.root_seed)) + ",\n"
           "  \"seeds\": {\"parameter_init\": " + json_quote(std::to_string(descriptor.seeds.parameter_init)) +
           ", \"dataset_shuffle\": " + json_quote(std::to_string(descriptor.seeds.dataset_shuffle)) +
           ", \"minibatch_sampling\": " + json_quote(std::to_string(descriptor.seeds.minibatch_sampling)) + "},\n"
           "  \"config\": {\"learning_rate_f32_bits\": " + json_quote(f32_bits_hex(config.learning_rate)) +
           ", \"value_loss_weight_f32_bits\": " + json_quote(f32_bits_hex(config.value_loss_weight)) +
           ", \"l2_weight_decay_f32_bits\": " + json_quote(f32_bits_hex(config.l2_weight_decay)) +
           ", \"holdout_period\": " + std::to_string(config.holdout_period) +
           ", \"epochs_target\": " + std::to_string(config.epochs) + "},\n"
           "  \"examples\": {\"train\": " + std::to_string(descriptor.train_n) +
           ", \"holdout\": " + std::to_string(descriptor.holdout_n) + "},\n"
           "  \"epochs_completed\": " + std::to_string(descriptor.epochs_completed) + ",\n"
           "  \"holdout\": " + holdout_text + "\n"
           "}\n";
}

/*
{
  "責務": { "verify_run_file": "既存の run.json が、今の run の fingerprint と contract に一致することを確かめる（#314）" },
  "引数": {
    "run_path": "run.json の場所",
    "run_fp": "今の run の fingerprint",
    "contract_fp": "今の contract の fingerprint"
  },
  "エラー": { "runtime_error": "書式が違う・別の run のものである時（別の run の出力先は使わない）" }
}
*/
void verify_run_file(const fs::path& run_path, const std::string& run_fp, const std::string& contract_fp) {
    const JsonValue doc = parse_json_strict(read_bytes(run_path));
    if (text_member(doc, "format", "run") != kRunFormatV1) {
        throw std::runtime_error("run.json の書式が違う");
    }
    if (text_member(doc, "run_fingerprint", "run") != run_fp ||
        text_member(doc, "contract_fingerprint", "run") != contract_fp) {
        throw std::runtime_error("run.json は別の学習 run のもので、この出力先は使えない（fingerprint が一致しない）");
    }
}

/*
{
  "責務": { "checkpoint_json_text": "checkpoint.json の内容を作る（#314）" },
  "引数": {
    "run_fp": "run の fingerprint",
    "contract_fp": "contract の fingerprint",
    "generation": "generation 番号",
    "state": "書く時点の学習の状態",
    "weights": "重みのバイト列（sha256 を入れる）"
  },
  "戻り値": { "string": "JSON の本文" },
  "補足": "損失は f32 と同様にビットの 16 進数で書き、表示の丸めで値が変わらないようにする"
}
*/
std::string checkpoint_json_text(
    const std::string& run_fp,
    const std::string& contract_fp,
    std::uint64_t generation,
    const RunState& state,
    const std::string& weights) {
    std::string losses;
    for (double loss : state.epoch_data_loss) {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &loss, sizeof(bits));
        if (!losses.empty()) losses += ", ";
        losses += json_quote(hex_u64(bits));
    }
    return "{\n"
           "  \"format\": " + json_quote(kCheckpointFormatV1) + ",\n"
           "  \"generation\": " + std::to_string(generation) + ",\n"
           "  \"run_fingerprint\": " + json_quote(run_fp) + ",\n"
           "  \"contract_fingerprint\": " + json_quote(contract_fp) + ",\n"
           "  \"epochs_completed\": " + std::to_string(state.epochs_completed) + ",\n"
           "  \"updates\": " + std::to_string(state.updates) + ",\n"
           "  \"epoch_data_loss_bits\": [" + losses + "],\n"
           "  \"rng\": {\"dataset_shuffle\": " + json_quote(std::to_string(state.shuffle_state)) +
           ", \"minibatch_sampling\": " + json_quote(std::to_string(state.minibatch_state)) + "},\n"
           "  \"weights\": {\"file\": " + json_quote(kCheckpointWeightsFileName) +
           ", \"bytes\": " + std::to_string(weights.size()) +
           ", \"sha256\": " + json_quote(sha_label(weights)) + "}\n"
           "}\n";
}

/*
{
  "責務": { "write_generation": "学習の状態を新しい generation として書く。一時 directory に全部書いてから rename する（#314）" },
  "処理": [
    "既に同じ番号の generation があれば、上書きせず拒否する（generation は immutable）",
    "残っている一時 directory（途中で止まった書き込みの残骸）は消してから作り直す",
    "weights.f32 と checkpoint.json を一時 directory に書き、最後に directory を rename する"
  ],
  "引数": {
    "checkpoints": "checkpoints directory",
    "generation": "generation 番号（完了した epoch 数と同じ）",
    "run_fp": "run の fingerprint",
    "contract_fp": "contract の fingerprint",
    "state": "書く時点の学習の状態"
  },
  "副作用": "checkpoints の下に一時 directory を作り、generation directory にする",
  "エラー": { "runtime_error": "既存の generation がある・書けない時" }
}
*/
void write_generation(
    const fs::path& checkpoints,
    std::uint64_t generation,
    const std::string& run_fp,
    const std::string& contract_fp,
    const RunState& state) {
    fs::create_directories(checkpoints);
    const std::string name = generation_name(generation);
    const fs::path final_dir = checkpoints / name;
    if (fs::exists(final_dir)) {
        throw std::runtime_error("既存の generation は上書きしない: " + name);
    }
    const fs::path tmp_dir = checkpoints / (std::string(kTmpPrefix) + name);
    if (fs::exists(tmp_dir)) {
        fs::remove_all(tmp_dir);  // 途中で止まった書き込みの残骸（generation ではない）
    }
    fs::create_directories(tmp_dir);
    const std::string weights = network_to_bytes(state.network);
    write_bytes(tmp_dir / std::string(kCheckpointWeightsFileName), weights);
    write_bytes(tmp_dir / std::string(kCheckpointFileName),
                checkpoint_json_text(run_fp, contract_fp, generation, state, weights));
    fs::rename(tmp_dir, final_dir);
}

/*
{
  "責務": { "load_latest_generation": "最新の generation を検査して読み、学習の状態を戻す（#314）" },
  "処理": [
    "gen-NNNNNN の directory を番号で比べ、最大のものを選ぶ。一時 directory は読まない",
    "checkpoint.json の書式・generation 番号・run と contract の fingerprint・epoch 数（目標以下）を検査する",
    "weights.f32 のサイズと sha256 を検査してから重みを読む。損失の履歴と stream の状態も戻す"
  ],
  "引数": {
    "checkpoints": "checkpoints directory",
    "run_fp": "run の fingerprint",
    "contract_fp": "contract の fingerprint",
    "epochs_target": "目標の epoch 数",
    "state": "読んだ状態を入れる先",
    "generation": "読んだ generation 番号を入れる先"
  },
  "戻り値": { "bool": "generation があって読めた時 true、無ければ false" },
  "副作用": "なし（読むだけ）",
  "エラー": { "runtime_error": "generation が壊れている・別の run や contract のもの・目標を超えている時（黙って別の generation にしない）" }
}
*/
bool load_latest_generation(
    const fs::path& checkpoints,
    const std::string& run_fp,
    const std::string& contract_fp,
    std::size_t epochs_target,
    RunState& state,
    std::uint64_t& generation) {
    if (!fs::exists(checkpoints)) {
        return false;
    }
    std::optional<std::uint64_t> latest;
    for (const fs::directory_entry& entry : fs::directory_iterator(checkpoints)) {
        const std::string name = entry.path().filename().string();
        if (name.rfind(std::string(kTmpPrefix), 0) == 0) {
            continue;  // 途中で止まった一時 directory は generation ではない
        }
        if (name.rfind(std::string(kGenerationPrefix), 0) != 0) {
            continue;
        }
        const std::optional<std::uint64_t> number = parse_generation_name(name);
        if (!number || !entry.is_directory()) {
            throw std::runtime_error("generation の名前または種類が不正: " + name);
        }
        if (!latest || *number > *latest) {
            latest = number;
        }
    }
    if (!latest) {
        return false;
    }

    const fs::path dir = checkpoints / generation_name(*latest);
    const JsonValue doc = parse_json_strict(read_bytes(dir / std::string(kCheckpointFileName)));
    if (text_member(doc, "format", "checkpoint") != kCheckpointFormatV1) {
        throw std::runtime_error("checkpoint の書式が違う");
    }
    const std::uint64_t stored_generation = uint_member(doc, "generation", "checkpoint");
    if (stored_generation != *latest) {
        throw std::runtime_error("checkpoint の generation が directory 名と一致しない");
    }
    if (text_member(doc, "run_fingerprint", "checkpoint") != run_fp) {
        throw std::runtime_error("checkpoint は別の学習 run のもので、再開できない（run fingerprint が一致しない）");
    }
    if (text_member(doc, "contract_fingerprint", "checkpoint") != contract_fp) {
        throw std::runtime_error("checkpoint の入力契約が一致しない。再開できない");
    }
    const std::uint64_t epochs_completed = uint_member(doc, "epochs_completed", "checkpoint");
    if (epochs_completed != stored_generation) {
        throw std::runtime_error("checkpoint の epoch 数が generation と一致しない");
    }
    if (epochs_completed > epochs_target) {
        throw std::runtime_error("checkpoint の epoch 数が目標を超えている（目標を下げて再開はできない）");
    }

    // 損失の履歴は、epoch 数と同じ本数で、ビットから復元する
    const JsonValue& loss_bits = require_member(doc, "epoch_data_loss_bits", "checkpoint");
    if (loss_bits.kind != JsonValue::Kind::Array || loss_bits.array.size() != epochs_completed) {
        throw std::runtime_error("checkpoint の損失の履歴の本数が epoch 数と一致しない");
    }
    std::vector<double> losses;
    for (const JsonValue& item : loss_bits.array) {
        if (item.kind != JsonValue::Kind::String) {
            throw std::runtime_error("checkpoint の損失の履歴は文字列でなければならない");
        }
        const std::uint64_t bits = parse_hex_u64(item.string, "損失の履歴");
        double loss = 0.0;
        std::memcpy(&loss, &bits, sizeof(loss));
        losses.push_back(loss);
    }

    const JsonValue& rng = require_member(doc, "rng", "checkpoint");
    const JsonValue& weights_ref = require_member(doc, "weights", "checkpoint");
    if (text_member(weights_ref, "file", "checkpoint.weights") != kCheckpointWeightsFileName) {
        throw std::runtime_error("checkpoint の重みの参照先が違う");
    }
    const std::string weights = read_bytes(dir / std::string(kCheckpointWeightsFileName));
    if (weights.size() != uint_member(weights_ref, "bytes", "checkpoint.weights")) {
        throw std::runtime_error("checkpoint の重みのサイズが一致しない（切り詰め・余分なバイトの疑い）");
    }
    if (sha_label(weights) != text_member(weights_ref, "sha256", "checkpoint.weights")) {
        throw std::runtime_error("checkpoint の重みの sha256 が一致しない");
    }

    state.network = network_from_bytes(weights);
    state.epochs_completed = static_cast<std::size_t>(epochs_completed);
    state.epoch_data_loss = std::move(losses);
    state.updates = static_cast<std::size_t>(uint_member(doc, "updates", "checkpoint"));
    state.shuffle_state = decimal_member(rng, "dataset_shuffle", "checkpoint.rng");
    state.minibatch_state = decimal_member(rng, "minibatch_sampling", "checkpoint.rng");
    generation = stored_generation;
    return true;
}

/*
{
  "責務": { "holdout_or_null": "完了した run の holdout の評価を、完了していなければ空を返す（#314）" },
  "引数": { "completed": "完了したか", "holdout": "評価の結果" },
  "戻り値": { "HoldoutMetrics のポインタ": "完了していれば holdout、そうでなければ nullptr" }
}
*/
const HoldoutMetrics* holdout_or_null(bool completed, const HoldoutMetrics& holdout) {
    return completed ? &holdout : nullptr;
}

}  // namespace

RunStreamSeeds derive_run_stream_seeds(std::uint64_t root_seed) {
    RunStreamSeeds seeds;
    seeds.parameter_init = derive_stream_seed(root_seed, kSeedPurposeParameterInit);
    seeds.dataset_shuffle = derive_stream_seed(root_seed, kSeedPurposeDatasetShuffle);
    seeds.minibatch_sampling = derive_stream_seed(root_seed, kSeedPurposeMinibatchSampling);
    return seeds;
}

std::string compute_contract_fingerprint() {
    return sha_label(contract_text());
}

std::string compute_dataset_fingerprint(
    const std::vector<TrainingExample>& train,
    const std::vector<TrainingExample>& holdout) {
    std::string bytes;
    bytes += "train:" + std::to_string(train.size()) + "\n";
    for (const TrainingExample& example : train) {
        append_example(bytes, example);
    }
    bytes += "holdout:" + std::to_string(holdout.size()) + "\n";
    for (const TrainingExample& example : holdout) {
        append_example(bytes, example);
    }
    return sha_label(bytes);
}

std::string compute_run_fingerprint(const TrainingRunConfig& config, const std::string& dataset_fingerprint) {
    if (config.model_id.empty() || config.dataset_recipe.empty()) {
        throw std::invalid_argument("run の fingerprint には model_id と dataset_recipe が要る");
    }
    const RunStreamSeeds seeds = derive_run_stream_seeds(config.root_seed);

    // 固定の順の key=value の行にする（順序と書式を変えたら版を上げる）
    std::string text;
    auto line = [&text](std::string_view key, std::string_view value) {
        text += key;
        text += '=';
        text += value;
        text += '\n';
    };
    line("trainer_version", kTrainerVersionV1);
    line("seed_derivation_version", std::to_string(kSeedDerivationVersion));
    line("code_fingerprint", sha_label(kCodeDescriptorV1));
    line("contract_fingerprint", compute_contract_fingerprint());
    line("recipe_fingerprint", sha_label(config.dataset_recipe));
    line("dataset_fingerprint", dataset_fingerprint);
    line("board_identity", kBoardIdentityV1);
    line("model_id", json_quote(config.model_id));
    line("root_seed", std::to_string(config.root_seed));
    line("seed.parameter_init", std::to_string(seeds.parameter_init));
    line("seed.dataset_shuffle", std::to_string(seeds.dataset_shuffle));
    line("seed.minibatch_sampling", std::to_string(seeds.minibatch_sampling));
    line("optimizer", kOptimizerSgdV1);
    line("loss", kLossDescriptorV1);
    line("learning_rate_f32", f32_bits_hex(config.learning_rate));
    line("value_loss_weight_f32", f32_bits_hex(config.value_loss_weight));
    line("l2_weight_decay_f32", f32_bits_hex(config.l2_weight_decay));
    line("holdout_period", std::to_string(config.holdout_period));
    line("determinism", kDeterminismLevelV1);
    return sha_label(text);
}

HoldoutSplit split_by_game(
    const std::vector<std::vector<TrainingExample>>& games,
    std::size_t holdout_period) {
    if (holdout_period < 2) {
        throw std::invalid_argument("holdout の周期は 2 以上でなければならない");
    }
    HoldoutSplit split;
    for (std::size_t game = 0; game < games.size(); ++game) {
        // 同じ局の例は必ず片方（train か holdout）だけに入る
        std::vector<TrainingExample>& target =
            (game % holdout_period == holdout_period - 1) ? split.holdout : split.train;
        target.insert(target.end(), games[game].begin(), games[game].end());
    }
    return split;
}

HoldoutMetrics evaluate_holdout(const Network& network, const std::vector<TrainingExample>& holdout) {
    if (holdout.empty()) {
        throw std::invalid_argument("holdout が空では評価できない");
    }
    validate_network_shapes(network);

    HoldoutMetrics metrics;
    metrics.count = holdout.size();
    std::size_t agreed = 0;
    double cross_entropy_sum = 0.0;
    double huber_sum = 0.0;
    double mae_sum = 0.0;
    for (const TrainingExample& example : holdout) {
        const ForwardOutput output = forward(network, example.input);

        // 合法手の argmax が、目標で質量を持つ手（最善手）なら一致
        const std::size_t chosen = select_legal_index(output, example.legal);
        if (example.policy_target[chosen] > 0.0f) {
            ++agreed;
        }

        // 合法手だけの softmax に対する、目標分布の交差エントロピー（数値安定のため最大値を引く）
        float max_logit = 0.0f;
        bool found = false;
        for (std::size_t i = 0; i < kPolicySize; ++i) {
            if (!example.legal[i]) continue;
            if (!found || output.logits[i] > max_logit) {
                max_logit = output.logits[i];
                found = true;
            }
        }
        double partition = 0.0;
        for (std::size_t i = 0; i < kPolicySize; ++i) {
            if (example.legal[i]) {
                partition += std::exp(static_cast<double>(output.logits[i] - max_logit));
            }
        }
        const double log_partition = std::log(partition);
        double cross_entropy = 0.0;
        for (std::size_t i = 0; i < kPolicySize; ++i) {
            const double target = example.policy_target[i];
            if (example.legal[i] && target > 0.0) {
                const double log_p = static_cast<double>(output.logits[i] - max_logit) - log_partition;
                cross_entropy -= target * log_p;
            }
        }
        cross_entropy_sum += cross_entropy;

        // value の誤差（Huber は delta = 1 で、小さい誤差は二乗、大きい誤差は直線）
        const double diff = static_cast<double>(output.value) - static_cast<double>(example.value_target);
        const double magnitude = std::fabs(diff);
        mae_sum += magnitude;
        huber_sum += magnitude <= kHuberDelta ? 0.5 * diff * diff : kHuberDelta * (magnitude - 0.5 * kHuberDelta);
    }

    const auto n = static_cast<double>(holdout.size());
    metrics.policy_top1_agreement = static_cast<double>(agreed) / n;
    metrics.policy_cross_entropy = cross_entropy_sum / n;
    metrics.value_huber = huber_sum / n;
    metrics.value_mae = mae_sum / n;
    return metrics;
}

TrainingRunResult run_training(
    const std::string& run_directory,
    const std::vector<std::vector<TrainingExample>>& games,
    const TrainingRunConfig& config,
    const TrainingRunOptions& options) {
    validate_config(config);
    if (games.empty()) {
        throw std::invalid_argument("学習の局が無い");
    }
    for (const std::vector<TrainingExample>& game : games) {
        for (const TrainingExample& example : game) {
            validate_training_example(example);
        }
    }

    // 局単位で分け、fingerprint を作る（holdout が空なら評価できないので拒否する）
    const HoldoutSplit split = split_by_game(games, config.holdout_period);
    if (split.train.empty()) {
        throw std::invalid_argument("holdout 以外の学習の例が無い（局数を増やす）");
    }
    if (split.holdout.empty()) {
        throw std::invalid_argument("holdout の例が無い（局数が holdout の周期より少ない）");
    }
    const std::string dataset_fp = compute_dataset_fingerprint(split.train, split.holdout);
    const std::string run_fp = compute_run_fingerprint(config, dataset_fp);
    const std::string contract_fp = compute_contract_fingerprint();
    const RunStreamSeeds seeds = derive_run_stream_seeds(config.root_seed);

    const fs::path root(run_directory);
    const fs::path checkpoints = root / std::string(kCheckpointDirName);
    const fs::path run_path = root / std::string(kRunFileName);

    // 既存の run は fingerprint が一致する時だけ使う。最新の generation があれば再開する
    const bool has_run = fs::exists(run_path);
    if (has_run) {
        verify_run_file(run_path, run_fp, contract_fp);
    }
    RunState state;
    std::uint64_t generation = 0;
    const bool resumed = load_latest_generation(checkpoints, run_fp, contract_fp, config.epochs, state, generation);
    if (resumed && !has_run) {
        throw std::runtime_error("checkpoint があるのに run.json が無い（出力先が壊れている）");
    }
    RunDescriptor descriptor;
    descriptor.config = config;
    descriptor.dataset_fp = dataset_fp;
    descriptor.run_fp = run_fp;
    descriptor.contract_fp = contract_fp;
    descriptor.seeds = seeds;
    descriptor.train_n = split.train.size();
    descriptor.holdout_n = split.holdout.size();
    if (!resumed) {
        state.network = initialize_network(seeds.parameter_init);
        state.shuffle_state = seeds.dataset_shuffle;
        state.minibatch_state = seeds.minibatch_sampling;
        fs::create_directories(root);
        write_atomic(run_path, run_json_text(descriptor, "running", nullptr));
    }

    // epoch ごとに、例の並べ替え（dataset_shuffle）・1 例ずつの SGD・L2 の減衰を行い、generation を書く
    const std::size_t n = split.train.size();
    const float decay_factor = 1.0f - config.learning_rate * config.l2_weight_decay;
    const bool use_decay = config.l2_weight_decay > 0.0f;
    std::size_t epochs_this_call = 0;
    while (state.epochs_completed < config.epochs) {
        if (options.max_epochs_this_call != 0 && epochs_this_call >= options.max_epochs_this_call) {
            break;  // この呼び出しの上限に達した（checkpoint は書いてある）
        }
        SplitMix64 shuffle{state.shuffle_state};
        std::vector<std::size_t> order(n);
        std::iota(order.begin(), order.end(), std::size_t{0});
        for (std::size_t i = n; i > 1; --i) {
            std::swap(order[i - 1], order[shuffle.next_index(i)]);
        }

        double total = 0.0;
        for (std::size_t index : order) {
            total += train_one_example(state.network, split.train[index], config.learning_rate, config.value_loss_weight);
            if (use_decay) {
                apply_weight_decay(state.network, decay_factor);
            }
        }
        if (!network_is_finite(state.network)) {
            throw std::runtime_error("学習で重みが NaN または Inf になった（checkpoint は書かない）");
        }
        state.shuffle_state = shuffle.state;
        state.epoch_data_loss.push_back(total / static_cast<double>(n));
        state.epochs_completed += 1;
        state.updates += n;
        ++epochs_this_call;
        generation = state.epochs_completed;
        write_generation(checkpoints, generation, run_fp, contract_fp, state);
    }

    TrainingRunResult result;
    result.run_id = run_id_of(run_fp);
    result.run_fingerprint = run_fp;
    result.contract_fingerprint = contract_fp;
    result.dataset_fingerprint = dataset_fp;
    result.seeds = seeds;
    result.network = state.network;
    result.epoch_data_loss = state.epoch_data_loss;
    result.epochs_completed = state.epochs_completed;
    result.updates = state.updates;
    result.train_examples = split.train.size();
    result.holdout_examples = split.holdout.size();
    result.completed = state.epochs_completed == config.epochs;
    result.generation = generation;
    if (result.completed) {
        result.holdout = evaluate_holdout(state.network, split.holdout);
    }

    descriptor.epochs_completed = state.epochs_completed;
    write_atomic(run_path, run_json_text(descriptor, result.completed ? "completed" : "running",
                                         holdout_or_null(result.completed, result.holdout)));
    return result;
}

ArtifactMetadata make_artifact_metadata(const TrainingRunConfig& config, const TrainingRunResult& result) {
    if (!result.completed) {
        throw std::invalid_argument("完了していない学習 run は artifact にしない");
    }
    ArtifactMetadata metadata;
    metadata.model_id = config.model_id;
    metadata.init_seed = result.seeds.parameter_init;
    metadata.training_seed = result.seeds.dataset_shuffle;
    metadata.training_examples = result.train_examples;
    metadata.training_updates = result.updates;
    metadata.trainer_version = std::string(kTrainerVersionV1);
    metadata.run_id = result.run_id;
    metadata.run_fingerprint = result.run_fingerprint;
    return metadata;
}

}  // namespace kadoka::othello::simple_learning
