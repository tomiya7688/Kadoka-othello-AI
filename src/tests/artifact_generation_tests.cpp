#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/artifact_generation.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
namespace fs = std::filesystem;

namespace {

template <typename Callable>
void expect_runtime_error(Callable&& callable) {
    bool rejected = false;
    try {
        callable();
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 書き込みが成功した時だけ確定し、途中で失敗した時は確定した場所を作らない（#410）
void test_generation_is_published_only_when_complete() {
    const fs::path root = kadoka::othello::test::temp_root() / "kadoka_generation_test";
    fs::remove_all(root);
    fs::create_directories(root);
    const fs::path final_dir = root / "gen-1";

    write_generation_atomically(final_dir, [](const fs::path& staging) {
        std::ofstream(staging / "manifest.json") << "{}";
    });
    KADOKA_REQUIRE(fs::exists(final_dir / "manifest.json"));
    KADOKA_REQUIRE(!fs::exists(final_dir.string() + ".staging"));

    // 既に確定した世代は上書きしない
    expect_runtime_error([&] {
        write_generation_atomically(final_dir, [](const fs::path&) {});
    });

    // 書き込みの途中で失敗すると、確定した場所も一時の場所も残らない
    const fs::path broken = root / "gen-2";
    expect_runtime_error([&] {
        write_generation_atomically(broken, [](const fs::path& staging) {
            std::ofstream(staging / "partial.bin") << "half";
            throw std::runtime_error("disk failed");
        });
    });
    KADOKA_REQUIRE(!fs::exists(broken));
    KADOKA_REQUIRE(!fs::exists(broken.string() + ".staging"));

    fs::remove_all(root);
}

ArtifactEnvelope generation_envelope() {
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.test_artifact";
    envelope.schema_version = 1;
    envelope.type = ArtifactType::Model;
    envelope.code_fingerprint = fingerprint_bytes("gen-code");
    envelope.config_fingerprint = fingerprint_bytes("gen-config");
    envelope.rules_identity = {RulesetIdentity{}};
    envelope.board_size = 8;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

// 世代の整合性: 記録した sha256 と違うファイル・欠けたファイル・単純でない名前を拒否する（#410）
void test_generation_manifest_detects_changes() {
    const fs::path root = kadoka::othello::test::temp_root() / "kadoka_generation_manifest_test";
    fs::remove_all(root);
    fs::create_directories(root);
    std::ofstream(root / "weights.bin") << "weights-v1";
    std::ofstream(root / "model.json") << "{}";
    const ArtifactEnvelope envelope = generation_envelope();
    write_generation_manifest(root, envelope, {"weights.bin", "model.json"});
    verify_generation_manifest(root);

    std::ofstream(root / "weights.bin", std::ios::trunc) << "weights-changed";
    expect_runtime_error([&] { verify_generation_manifest(root); });
    std::ofstream(root / "weights.bin", std::ios::trunc) << "weights-v1";
    verify_generation_manifest(root);

    fs::remove(root / "model.json");
    expect_runtime_error([&] { verify_generation_manifest(root); });

    expect_runtime_error([&] { verify_generation_manifest(root / "absent"); });
    bool rejected = false;
    try {
        write_generation_manifest(root, envelope, {"../escape.bin"});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
    fs::remove_all(root);
}

}  // namespace

int main() {
    try {
        test_generation_is_published_only_when_complete();
        test_generation_manifest_detects_changes();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "artifact generation tests: OK\n";
    return 0;
}
