#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/full_engine.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

template <typename Callable>
void expect_invalid(Callable&& callable) {
    bool rejected = false;
    try {
        callable();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

FullEngineSpec sample_spec() {
    FullEngineSpec spec;
    spec.engine_id = "kadoka.engine";
    spec.engine_version = "1.0.0";
    spec.package_fingerprint = fingerprint_bytes("package");
    spec.config_fingerprint = fingerprint_bytes("config");
    spec.variants = {RulesetIdentity{GameVariant::Standard, 1}, RulesetIdentity{GameVariant::Misere, 1}};
    spec.board_sizes = {8, 6};
    return spec;
}

// 規則と盤面の並びは同一性に影響しない。版と内容は影響する（#399）
void test_fingerprint_ignores_order_but_not_content() {
    const FullEngineSpec spec = sample_spec();
    const std::string expected = full_engine_fingerprint(spec);
    FullEngineSpec reordered = spec;
    std::swap(reordered.variants[0], reordered.variants[1]);
    std::swap(reordered.board_sizes[0], reordered.board_sizes[1]);
    KADOKA_REQUIRE(full_engine_fingerprint(reordered) == expected);
    FullEngineSpec newer = spec;
    newer.engine_version = "1.0.1";
    KADOKA_REQUIRE(full_engine_fingerprint(newer) != expected);
    FullEngineSpec no_config = spec;
    no_config.config_fingerprint.clear();
    KADOKA_REQUIRE(full_engine_fingerprint(no_config) != expected);
}

// 親には元のパッケージが必要。複数の盤面を対応するエンジンは盤面に依らない扱いにする（#399）
void test_envelope_requires_its_package_parent() {
    const FullEngineSpec spec = sample_spec();
    ArtifactRef package{ArtifactType::AIPackage, spec.package_fingerprint, std::nullopt};
    const ArtifactEnvelope envelope = make_full_engine_envelope(spec, fingerprint_bytes("code"), {package});
    validate_envelope(envelope);
    KADOKA_REQUIRE(envelope.type == ArtifactType::FullEngine);
    KADOKA_REQUIRE(!envelope.board_size.has_value());
    KADOKA_REQUIRE(rules_identity_text(envelope.rules_identity) == "misere.v1+standard.v1");
    expect_invalid([&] { static_cast<void>(make_full_engine_envelope(spec, fingerprint_bytes("code"), {})); });
    FullEngineSpec single = spec;
    single.board_sizes = {8};
    const ArtifactEnvelope one_size = make_full_engine_envelope(single, fingerprint_bytes("code"), {package});
    KADOKA_REQUIRE(one_size.board_size.value_or(0) == 8);
}

// 形式が違う fingerprint や空の必須項目は拒否する
void test_invalid_specs_are_rejected() {
    FullEngineSpec bad_package = sample_spec();
    bad_package.package_fingerprint = "sha256:x";
    expect_invalid([&] { static_cast<void>(full_engine_fingerprint(bad_package)); });
    FullEngineSpec no_variants = sample_spec();
    no_variants.variants.clear();
    expect_invalid([&] { static_cast<void>(full_engine_fingerprint(no_variants)); });
    FullEngineSpec no_id = sample_spec();
    no_id.engine_id.clear();
    expect_invalid([&] { static_cast<void>(full_engine_fingerprint(no_id)); });
}

}  // namespace

int main() {
    try {
        test_fingerprint_ignores_order_but_not_content();
        test_envelope_requires_its_package_parent();
        test_invalid_specs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "full engine tests: OK\n";
    return 0;
}
