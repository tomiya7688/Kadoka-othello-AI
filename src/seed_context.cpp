#include "kadoka_othello/seed_context.hpp"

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

}  // namespace kadoka::othello
