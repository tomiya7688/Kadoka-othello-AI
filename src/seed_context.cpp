#include "kadoka_othello/seed_context.hpp"

#include "kadoka_othello/json_reader.hpp"

#include <stdexcept>

namespace kadoka::othello {

namespace {

// FNV-1a 64 bit の初期値と素数（position_identity と同じ方式）
constexpr std::uint64_t kFnvOffset = 0xcbf29ce484222325ULL;
constexpr std::uint64_t kFnvPrime = 0x100000001b3ULL;

// 文字列を長さ付きで書式へ追加する（区切り文字の衝突を避けるため）
void append_text(std::string& out, std::string_view key, std::string_view value) {
    out += key;
    out += '=';
    out += std::to_string(value.size());
    out += ':';
    out.append(value.data(), value.size());
    out += '|';
}

// 任意指定の数値を書式へ追加する。未指定は "-" とする
void append_optional(std::string& out, std::string_view key, const std::optional<std::uint64_t>& value) {
    out += key;
    out += '=';
    out += value ? std::to_string(*value) : std::string("-");
    out += '|';
}

// SplitMix64 の仕上げ関数。FNV の出力の下位ビットを十分に攪拌する
std::uint64_t finalize(std::uint64_t value) noexcept {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31U);
}

// 文脈の妥当性を検査し、問題があれば例外にする
void validate(const SeedContext& context) {
    if (context.derivation_version != kSeedDerivationVersion) {
        throw std::invalid_argument("未対応の seed 導出の版です");
    }
    if (context.purpose.empty()) {
        throw std::invalid_argument("seed の purpose は空にできません");
    }
    if (context.component_id.empty()) {
        throw std::invalid_argument("seed の component_id は空にできません");
    }
}

}  // namespace

std::string serialize_seed_context(const SeedContext& context) {
    validate(context);
    std::string out = "kadoka.seed.v1|";
    out += "derivation=" + std::to_string(context.derivation_version) + "|";
    out += "root=" + std::to_string(context.root_seed) + "|";
    append_text(out, "game", context.game_id);
    out += "ply=" + std::to_string(context.ply) + "|";
    append_text(out, "component", context.component_id);
    append_optional(out, "candidate", context.candidate_index);
    append_optional(out, "worker", context.worker_index);
    append_text(out, "purpose", context.purpose);
    return out;
}

std::uint64_t derive_seed(const SeedContext& context) {
    // 書式の文字列を FNV-1a で畳み、仕上げ関数で攪拌する
    const std::string text = serialize_seed_context(context);
    std::uint64_t hash = kFnvOffset;
    for (const unsigned char byte : text) {
        hash ^= byte;
        hash *= kFnvPrime;
    }
    const std::uint64_t seed = finalize(hash);
    // 0 は「乱数を OS から取る」を意味する既存の規約と衝突するため 1 に置き換える
    return seed == 0 ? 1 : seed;
}

std::mt19937_64 make_seed_rng(const SeedContext& context) {
    return std::mt19937_64(derive_seed(context));
}

std::string_view candidate_order_name(CandidateOrderPolicy policy) noexcept {
    switch (policy) {
        case CandidateOrderPolicy::MovePositionAscendingV1:
            return "move_position_ascending:v1";
    }
    return "unknown";
}


namespace {

// 任意の項目（候補・ワーカー）を null か数値の文字列で書く
std::string optional_number_json(const std::optional<std::uint64_t>& value) {
    return value ? "\"" + std::to_string(*value) + "\"" : std::string("null");
}

const JsonValue& seed_member(const JsonValue& object, std::string_view key) {
    const JsonValue* found = object.find(key);
    if (found == nullptr) {
        throw std::invalid_argument("seed replay record is missing " + std::string(key));
    }
    return *found;
}

std::string seed_text_member(const JsonValue& object, std::string_view key) {
    const JsonValue& value = seed_member(object, key);
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("seed replay " + std::string(key) + " must be a string");
    }
    return value.string;
}

// 桁落ちを避けるため、数は文字列で受け取って 64bit で読む
std::uint64_t seed_u64_member(const JsonValue& object, std::string_view key) {
    const std::string text = seed_text_member(object, key);
    if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument("seed replay " + std::string(key) + " must be a decimal number");
    }
    return static_cast<std::uint64_t>(std::stoull(text));
}

std::optional<std::uint64_t> seed_optional_member(const JsonValue& object, std::string_view key) {
    const JsonValue& value = seed_member(object, key);
    if (value.kind == JsonValue::Kind::Null) return std::nullopt;
    if (value.kind != JsonValue::Kind::String || value.string.empty() ||
        value.string.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument("seed replay " + std::string(key) + " must be a number or null");
    }
    return static_cast<std::uint64_t>(std::stoull(value.string));
}

}  // namespace

std::string seed_replay_json(const SeedContext& context) {
    const std::uint64_t seed = derive_seed(context);  // 検査を兼ねる
    std::string out = "{\"format\":\"kadoka.seed_replay.v1\"";
    out += ",\"derivation_version\":\"" + std::to_string(context.derivation_version) + "\"";
    out += ",\"root_seed\":\"" + std::to_string(context.root_seed) + "\"";
    out += ",\"game_id\":" + json_quote(context.game_id);
    out += ",\"ply\":\"" + std::to_string(context.ply) + "\"";
    out += ",\"component_id\":" + json_quote(context.component_id);
    out += ",\"candidate_index\":" + optional_number_json(context.candidate_index);
    out += ",\"worker_index\":" + optional_number_json(context.worker_index);
    out += ",\"purpose\":" + json_quote(context.purpose);
    out += ",\"derived_seed\":\"" + std::to_string(seed) + "\"}";
    return out;
}

SeedContext parse_seed_replay_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("seed replay record must be a JSON object");
    }
    if (seed_text_member(root, "format") != "kadoka.seed_replay.v1") {
        throw std::invalid_argument("unsupported seed replay format");
    }
    SeedContext context;
    context.derivation_version = static_cast<std::uint32_t>(seed_u64_member(root, "derivation_version"));
    context.root_seed = seed_u64_member(root, "root_seed");
    context.game_id = seed_text_member(root, "game_id");
    context.ply = seed_u64_member(root, "ply");
    context.component_id = seed_text_member(root, "component_id");
    context.candidate_index = seed_optional_member(root, "candidate_index");
    context.worker_index = seed_optional_member(root, "worker_index");
    context.purpose = seed_text_member(root, "purpose");

    // 記録された seed を、読んだ文脈から導き直して照合する。書き換えられていれば拒否する
    const std::uint64_t recorded = seed_u64_member(root, "derived_seed");
    if (derive_seed(context) != recorded) {
        throw std::invalid_argument("seed replay derived seed does not match its context");
    }
    return context;
}

SeedContext worker_independent_context(const SeedContext& context) {
    SeedContext normalized = context;
    normalized.worker_index.reset();
    return normalized;
}

}  // namespace kadoka::othello
