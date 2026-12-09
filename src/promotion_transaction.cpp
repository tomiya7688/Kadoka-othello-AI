#include "kadoka_othello/promotion_transaction.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <filesystem>
#include <iterator>
#include <system_error>
#include <fstream>
#include <stdexcept>

#include "kadoka_othello/artifact_adapters.hpp"
#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello {

PromotionTransaction::PromotionTransaction(std::string champion) : champion_(std::move(champion)) {
    if (champion_.empty()) {
        throw std::invalid_argument("promotion requires a current champion fingerprint");
    }
}

void PromotionTransaction::prepare(
    const std::vector<ArtifactEnvelope>& envelopes,
    const std::string& decision_fingerprint,
    const std::string& candidate_fingerprint,
    const std::vector<ArtifactType>& required) {
    if (phase_ != PromotionPhase::Idle) {
        throw std::invalid_argument("promotion transaction can be prepared only once from idle");
    }
    // 検査は全て先に行い、どれかが失敗したら phase は変えない
    const ArtifactEnvelope* decision = nullptr;
    for (const ArtifactEnvelope& envelope : envelopes) {
        if (envelope.fingerprint == decision_fingerprint) decision = &envelope;
    }
    if (decision == nullptr) {
        throw std::invalid_argument("promotion decision is not in the envelope set");
    }
    require_lineage_types(envelopes, decision_fingerprint, required);
    check_promotion_target(*decision, candidate_fingerprint, candidate_fingerprint);
    candidate_ = candidate_fingerprint;
    phase_ = PromotionPhase::Prepared;
}

void PromotionTransaction::commit() {
    if (phase_ != PromotionPhase::Prepared) {
        throw std::invalid_argument("promotion can be committed only after prepare");
    }
    champion_ = candidate_;
    phase_ = PromotionPhase::Committed;
}

void PromotionTransaction::abort() {
    if (phase_ != PromotionPhase::Prepared) {
        throw std::invalid_argument("promotion can be aborted only after prepare");
    }
    phase_ = PromotionPhase::Aborted;
}


void store_champion_atomically(const std::string& path, const std::string& champion) {
    if (!is_valid_fingerprint(champion)) {
        throw std::invalid_argument("champion fingerprint has an invalid form");
    }
    namespace fs = std::filesystem;
    const fs::path target(path);
    const fs::path temporary = fs::path(path + ".tmp");
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("cannot write the champion file");
        out << "{\"format\":\"kadoka.champion.v1\",\"champion\":" << json_quote(champion) << "}\n";
        out.flush();
        if (!out) throw std::runtime_error("cannot write the champion file");
    }
    std::error_code error;
    fs::rename(temporary, target, error);
    if (error) {
        fs::remove(temporary, error);
        throw std::runtime_error("cannot replace the champion file");
    }
}

std::string load_champion(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("champion file is missing");
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const JsonValue root = parse_json_strict(text);
    const JsonValue* format = root.find("format");
    const JsonValue* champion = root.find("champion");
    if (root.kind != JsonValue::Kind::Object || format == nullptr || champion == nullptr ||
        format->kind != JsonValue::Kind::String || format->string != "kadoka.champion.v1" ||
        champion->kind != JsonValue::Kind::String || !is_valid_fingerprint(champion->string)) {
        throw std::runtime_error("champion file has an unknown format or an invalid fingerprint");
    }
    return champion->string;
}

std::string recover_champion_store(const std::string& path) {
    // 一時ファイルが残るのは、名前の変更の前に止まった時だけ。確定した内容は <path> のままである
    const std::string temporary = path + ".tmp";
    const std::string champion = load_champion(path);
    std::error_code error;
    std::filesystem::remove(temporary, error);
    return champion;
}

ChampionLock::ChampionLock(const std::string& path) : lock_path_(path + ".lock") {
    // 排他の新規作成（O_EXCL）に成功した時だけ鍵を得る。既にあれば別の昇格が保持している
    const int fd = ::open(lock_path_.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0644);
    if (fd < 0) {
        throw std::runtime_error("champion is locked by another promotion");
    }
    ::close(fd);
}

ChampionLock::~ChampionLock() {
    std::error_code error;
    std::filesystem::remove(lock_path_, error);
}

void compare_and_swap_champion(const std::string& path, const std::string& expected, const std::string& next) {
    const std::string current = load_champion(path);
    if (current != expected) {
        throw std::runtime_error("champion changed since it was read; the update is refused");
    }
    store_champion_atomically(path, next);
}

}  // namespace kadoka::othello
