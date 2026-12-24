#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/full_engine.hpp"
#include "kadoka_othello/package.hpp"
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

// マニフェストは同じ内容に戻せる。書き換えた宣言・未知の項目・欠けた項目は拒否する（#109）
void test_manifest_round_trip_and_validation() {
    const FullEngineSpec spec = sample_spec();
    const std::string text = serialize_full_engine_manifest(spec);
    const FullEngineSpec back = parse_full_engine_manifest(text);
    KADOKA_REQUIRE(full_engine_fingerprint(back) == full_engine_fingerprint(spec));
    KADOKA_REQUIRE(serialize_full_engine_manifest(back) == text);
    KADOKA_REQUIRE(back.variants.size() == 2 && back.board_sizes.size() == 2);

    FullEngineSpec no_config = spec;
    no_config.config_fingerprint.clear();
    const std::string no_config_text = serialize_full_engine_manifest(no_config);
    KADOKA_REQUIRE(no_config_text.find("\"config_fingerprint\":null") != std::string::npos);
    KADOKA_REQUIRE(parse_full_engine_manifest(no_config_text).config_fingerprint.empty());

    // 版を書き換えると fingerprint が合わず拒否される
    std::string tampered = text;
    const std::size_t at = tampered.find("1.0.0");
    KADOKA_REQUIRE(at != std::string::npos);
    tampered.replace(at, 5, "9.9.9");
    expect_invalid([&] { static_cast<void>(parse_full_engine_manifest(tampered)); });
    // 未知の項目は拒否する
    std::string extra = text;
    extra.insert(1, "\"extra\":1,");
    expect_invalid([&] { static_cast<void>(parse_full_engine_manifest(extra)); });
    // 必須の項目が無い時は拒否する
    expect_invalid([&] { static_cast<void>(parse_full_engine_manifest("{\"schema\":\"kadoka.full_engine_manifest\"}")); });
    // 未知の勝敗規則と形式の違う規則は拒否する
    std::string bad_rule = text;
    bad_rule.replace(bad_rule.find("misere.v1"), 9, "unknown.v1");
    expect_invalid([&] { static_cast<void>(parse_full_engine_manifest(bad_rule)); });
    // 空の識別名は書く前に拒否する
    FullEngineSpec no_id = spec;
    no_id.engine_id.clear();
    expect_invalid([&] { static_cast<void>(serialize_full_engine_manifest(no_id)); });
}

// パッケージの fingerprint と盤面の大きさが合う時だけ通す（#109）
void test_package_must_match_the_full_engine() {
    const char* const kPackage = R"({
  "id": "kadoka.random",
  "name": "Kadoka Random AI",
  "version": "0.1.0",
  "protocol_version": 1,
  "board_sizes": [6, 8, 10],
  "interface": "native",
  "entry": "builtin:kadoka.random",
  "capabilities": ["move", "inspection"]
})";
    const AIPackageManifest package = parse_ai_manifest(kPackage, ".");
    FullEngineSpec spec = sample_spec();
    spec.package_fingerprint = effective_manifest_identity(package);
    require_full_engine_package(spec, package);

    FullEngineSpec wrong_package = spec;
    wrong_package.package_fingerprint = fingerprint_bytes("other");
    expect_invalid([&] { require_full_engine_package(wrong_package, package); });

    FullEngineSpec wrong_size = spec;
    wrong_size.board_sizes = {12};
    expect_invalid([&] { require_full_engine_package(wrong_size, package); });
}

}  // namespace

int main() {
    try {
        test_fingerprint_ignores_order_but_not_content();
        test_envelope_requires_its_package_parent();
        test_invalid_specs_are_rejected();
        test_manifest_round_trip_and_validation();
        test_package_must_match_the_full_engine();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "full engine tests: OK\n";
    return 0;
}
