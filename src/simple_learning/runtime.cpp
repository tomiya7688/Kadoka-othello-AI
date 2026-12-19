#include "simple_learning/runtime.hpp"

#include <array>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/sha256.hpp"

namespace kadoka::othello::simple_learning {

namespace {

// 8 方向の差分（rules.cpp と同じ順）
constexpr std::array<std::pair<int, int>, 8> kRuntimeDirections{{
    {-1, -1}, {-1, 0}, {-1, 1},
    {0, -1},           {0, 1},
    {1, -1},  {1, 0},  {1, 1},
}};

// 文字列を 10 進の u64 として読む。数字以外・空・範囲外は拒否する
/*
{
  "責務": { "parse_decimal_u64": "10 進の文字列を u64 にする（#315）" },
  "引数": { "text": "数字だけの文字列" },
  "戻り値": { "uint64_t": "読んだ値" },
  "エラー": { "runtime_error": "空・数字以外・u64 の範囲外の時" }
}
*/
std::uint64_t parse_decimal_u64(const std::string& text, const char* name) {
    if (text.empty()) {
        throw std::runtime_error(std::string("simple_learning.invalid_model: 空の ") + name);
    }
    std::uint64_t value = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            throw std::runtime_error(std::string("simple_learning.invalid_model: 数字以外の ") + name);
        }
        const auto digit = static_cast<std::uint64_t>(ch - '0');
        if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
            throw std::runtime_error(std::string("simple_learning.invalid_model: 範囲外の ") + name);
        }
        value = value * 10 + digit;
    }
    return value;
}

// JSON のオブジェクトから文字列の項目を取る。無い・型が違う時は拒否する
/*
{
  "責務": { "require_string_member": "オブジェクトの必須の文字列項目を取る（#315）" },
  "引数": { "object": "読むオブジェクト", "key": "項目の名前" },
  "戻り値": { "string": "項目の値" },
  "エラー": { "runtime_error": "項目が無い・文字列でない時" }
}
*/
std::string require_string_member(const JsonValue& object, std::string_view key) {
    const JsonValue* value = object.find(key);
    if (value == nullptr || value->kind != JsonValue::Kind::String) {
        throw std::runtime_error(std::string("simple_learning.invalid_model: 文字列の項目が無い: ") + std::string(key));
    }
    return value->string;
}

// f32 を little-endian の 4 バイトにして末尾へ足す
/*
{
  "責務": { "append_f32_le": "f32 のビットを little-endian の 4 バイトとして追記する（#315）" },
  "引数": { "value": "書く値", "out": "追記先のバイト列" },
  "副作用": "out へ 4 バイト足す"
}
*/
void append_f32_le(float value, std::string& out) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    for (int shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<char>((bits >> shift) & 0xFFu));
    }
}

}  // namespace

std::size_t compute_legal_mask(const Board& board, Player side, LegalMask& legal) {
    legal.fill(false);
    const Cell own = to_cell(side);
    const Cell opp = to_cell(opponent(side));
    const int size = static_cast<int>(kBoardSize10);
    std::size_t count = 0;

    for (int row = 0; row < size; ++row) {
        for (int col = 0; col < size; ++col) {
            if (board.at({static_cast<std::size_t>(row), static_cast<std::size_t>(col)}) != Cell::Empty) {
                continue;
            }
            bool legal_here = false;
            for (const auto [dr, dc] : kRuntimeDirections) {
                int r = row + dr;
                int c = col + dc;
                bool passed_opponent = false;
                // 相手の石を連続して越え、その先が自石なら合法
                while (r >= 0 && r < size && c >= 0 && c < size &&
                       board.at({static_cast<std::size_t>(r), static_cast<std::size_t>(c)}) == opp) {
                    r += dr;
                    c += dc;
                    passed_opponent = true;
                }
                if (passed_opponent && r >= 0 && r < size && c >= 0 && c < size &&
                    board.at({static_cast<std::size_t>(r), static_cast<std::size_t>(c)}) == own) {
                    legal_here = true;
                    break;
                }
            }
            if (legal_here) {
                legal[static_cast<std::size_t>(row * size + col)] = true;
                ++count;
            }
        }
    }
    return count;
}

void encode_into(const Board& board, Player side, const LegalMask& legal, EncodedInput& input) {
    input.fill(0.0f);
    const Cell own = to_cell(side);
    const Cell opp = to_cell(opponent(side));
    std::size_t empty_count = 0;

    for (std::size_t row = 0; row < kBoardSize10; ++row) {
        for (std::size_t col = 0; col < kBoardSize10; ++col) {
            const std::size_t square = row * kBoardSize10 + col;
            const Cell cell = board.at({row, col});
            if (cell == own) {
                input[kOwnOffset + square] = 1.0f;
            } else if (cell == opp) {
                input[kOpponentOffset + square] = 1.0f;
            } else {
                ++empty_count;
            }
            if (legal[square]) {
                input[kLegalOffset + square] = 1.0f;
            }
        }
    }
    // encode_position と同じ段階の値（空きマス ÷ 100）
    input[kPhaseOffset] = static_cast<float>(empty_count) / 100.0f;
}

SimpleLearningModel::SimpleLearningModel(
    Network network,
    std::string model_id,
    std::string weights_fingerprint)
    : network_(std::move(network)), model_id_(std::move(model_id)) {
    if (model_id_.empty()) {
        throw std::invalid_argument("simple_learning.invalid_model: model_id が空");
    }
    // 形を先に検査する（違う形の重みは推論に入れない）
    validate_network_shapes(network_);
    if (!network_is_finite(network_)) {
        throw std::runtime_error("simple_learning.corrupted_weights: 重みに NaN または Inf がある");
    }
    weights_fingerprint_ = weights_fingerprint.empty() ? weights_fingerprint_of(network_) : std::move(weights_fingerprint);
}

std::string weights_fingerprint_of(const Network& network) {
    validate_network_shapes(network);
    std::string bytes;
    bytes.reserve(kParameterCount * 4);
    for (const float value : flatten_network(network)) {
        append_f32_le(value, bytes);
    }
    return std::string(kSha256Prefix) + sha256_hex(bytes);
}

SimpleLearningModel load_package_model(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("simple_learning.invalid_model: model.json を開けない: " + path);
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    const JsonValue root = parse_json_strict(buffer.str());
    if (root.kind != JsonValue::Kind::Object) {
        throw std::runtime_error("simple_learning.invalid_model: model.json の根はオブジェクトでなければならない");
    }

    if (require_string_member(root, "format") != kPackageModelFormatV1) {
        throw std::runtime_error("simple_learning.invalid_model: format が一致しない");
    }
    if (require_string_member(root, "architecture") != kArchitectureIdMlp10V1) {
        throw std::runtime_error("simple_learning.contract_mismatch: architecture が一致しない");
    }
    const std::string model_id = require_string_member(root, "model_id");
    const std::uint64_t seed = parse_decimal_u64(require_string_member(root, "init_seed"), "init_seed");
    const std::string declared = require_string_member(root, "weights_fingerprint");

    // 固定の seed から重みを作り、宣言された fingerprint と一致する時だけ使う
    Network network = initialize_network(seed);
    const std::string actual = weights_fingerprint_of(network);
    if (actual != declared) {
        throw std::runtime_error(
            "simple_learning.weights_fingerprint_mismatch: 宣言 " + declared + " と一致しない（seed から作った重みは " + actual + "）");
    }
    return SimpleLearningModel(std::move(network), model_id, declared);
}

SimpleLearningModel model_from_artifact(const LoadedArtifact& artifact) {
    return SimpleLearningModel(artifact.network, artifact.metadata.model_id, artifact.weights_sha256);
}

}  // namespace kadoka::othello::simple_learning
