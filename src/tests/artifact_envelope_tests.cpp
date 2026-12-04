#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/artifact_envelope.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 形式が正しい envelope を作る。fingerprint は計算して入れる
ArtifactEnvelope make_envelope(ArtifactType type, std::vector<ArtifactRef> parents = {}) {
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.test_artifact";
    envelope.schema_version = 1;
    envelope.type = type;
    envelope.parents = std::move(parents);
    envelope.code_fingerprint = "fnv1a64:0000000000000001";
    envelope.config_fingerprint = "fnv1a64:0000000000000002";
    envelope.rules_identity = "standard";
    envelope.board_size = 8;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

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

// 親の順序を変えても、locator を変えても、同じ semantic fingerprint になる（#457）
void test_parent_order_and_locator_do_not_change_fingerprint() {
    const ArtifactEnvelope root = make_envelope(ArtifactType::Dataset);
    const ArtifactEnvelope other = make_envelope(ArtifactType::Book);

    ArtifactRef a{ArtifactType::Dataset, root.fingerprint, std::string("data/a.jsonl")};
    ArtifactRef b{ArtifactType::Book, other.fingerprint, std::nullopt};
    const ArtifactEnvelope child_ab = make_envelope(ArtifactType::Model, {a, b});

    ArtifactRef a_moved = a;
    a_moved.locator = std::string("elsewhere/a.jsonl");
    const ArtifactEnvelope child_ba = make_envelope(ArtifactType::Model, {b, a_moved});

    KADOKA_REQUIRE(child_ab.fingerprint == child_ba.fingerprint);
    KADOKA_REQUIRE(child_ab.fingerprint.rfind("fnv1a64:", 0) == 0);
}

// 内容が変われば fingerprint も変わり、schema の版を上げると新しい成果物になる（#457）
void test_semantic_changes_and_schema_migration_change_fingerprint() {
    const ArtifactEnvelope base = make_envelope(ArtifactType::Model);

    ArtifactEnvelope other_config = base;
    other_config.config_fingerprint = "fnv1a64:00000000000000ff";
    KADOKA_REQUIRE(compute_envelope_fingerprint(other_config) != base.fingerprint);

    ArtifactEnvelope migrated = base;
    migrated.schema_version = 2;
    KADOKA_REQUIRE(compute_envelope_fingerprint(migrated) != base.fingerprint);

    ArtifactEnvelope no_board = base;
    no_board.board_size.reset();
    KADOKA_REQUIRE(compute_envelope_fingerprint(no_board) != base.fingerprint);
}

// 形式・自己参照・重複・fingerprint の不一致を拒否する（#457）
void test_invalid_envelopes_are_rejected() {
    const ArtifactEnvelope root = make_envelope(ArtifactType::Dataset);
    validate_envelope(root);

    ArtifactEnvelope tampered = root;
    tampered.rules_identity = "misere";
    expect_invalid([&] { validate_envelope(tampered); });

    ArtifactEnvelope no_schema = make_envelope(ArtifactType::Dataset);
    no_schema.schema_id.clear();
    no_schema.fingerprint = compute_envelope_fingerprint(no_schema);
    expect_invalid([&] { validate_envelope(no_schema); });

    ArtifactRef bad{ArtifactType::Dataset, "sha256:abc", std::nullopt};
    ArtifactEnvelope bad_parent = make_envelope(ArtifactType::Model, {bad});
    expect_invalid([&] { validate_envelope(bad_parent); });

    ArtifactRef dup{ArtifactType::Dataset, root.fingerprint, std::nullopt};
    ArtifactEnvelope duplicated = make_envelope(ArtifactType::Model, {dup, dup});
    expect_invalid([&] { validate_envelope(duplicated); });

    // 自分自身を親にした envelope は、fingerprint を計算できないので形式の段階で拒否される
    ArtifactEnvelope self_parent = make_envelope(ArtifactType::Model);
    self_parent.parents.push_back(ArtifactRef{ArtifactType::Model, self_parent.fingerprint, std::nullopt});
    expect_invalid([&] { validate_envelope(self_parent); });
}

// 親が集合に無い、重複がある、正しい連鎖がある、の3つを確かめる（#457）
void test_provenance_graph_requires_known_parents() {
    const ArtifactEnvelope root = make_envelope(ArtifactType::Dataset);
    const ArtifactEnvelope child = make_envelope(
        ArtifactType::Model,
        {ArtifactRef{ArtifactType::Dataset, root.fingerprint, std::nullopt}});

    check_provenance_graph({root, child});

    expect_invalid([&] { check_provenance_graph({child}); });
    expect_invalid([&] { check_provenance_graph({root, root}); });
}

// schema 移行は新しい envelope を作り、移行元は変えず、親参照で結ぶ（#457）
void test_schema_migration_produces_new_artifact() {
    const ArtifactEnvelope source = make_envelope(ArtifactType::Dataset);
    const ArtifactEnvelope migrated = migrate_envelope(source, 2, "kadoka.test_artifact_v2");

    KADOKA_REQUIRE(migrated.fingerprint != source.fingerprint);
    KADOKA_REQUIRE(migrated.schema_version == 2);
    KADOKA_REQUIRE(migrated.schema_id == "kadoka.test_artifact_v2");
    KADOKA_REQUIRE(migrated.parents.size() == 1);
    KADOKA_REQUIRE(migrated.parents[0].fingerprint == source.fingerprint);
    validate_envelope(migrated);
    // 移行元は書き換わらず、両方を一緒に確かめられる
    validate_envelope(source);
    check_provenance_graph({source, migrated});

    // 版が上がらない移行は拒否する
    expect_invalid([&] { (void)migrate_envelope(source, 1); });
    // 移行元が壊れていれば移行しない
    ArtifactEnvelope tampered = source;
    tampered.config_fingerprint = "fnv1a64:0000000000000009";
    expect_invalid([&] { (void)migrate_envelope(tampered, 2); });
}

// 旧形式の type 名は共有の種類へ移り、知らない名前は空になる（#457）
void test_artifact_type_names_round_trip() {
    for (const ArtifactType type : {ArtifactType::Model, ArtifactType::Book, ArtifactType::Tree}) {
        const auto back = artifact_type_from_name(artifact_type_name(type));
        KADOKA_REQUIRE(back.has_value() && *back == type);
    }
    KADOKA_REQUIRE(!artifact_type_from_name("Model").has_value());
    KADOKA_REQUIRE(!artifact_type_from_name("unknown").has_value());
}

}  // namespace

int main() {
    try {
        test_parent_order_and_locator_do_not_change_fingerprint();
        test_semantic_changes_and_schema_migration_change_fingerprint();
        test_invalid_envelopes_are_rejected();
        test_provenance_graph_requires_known_parents();
        test_schema_migration_produces_new_artifact();
        test_artifact_type_names_round_trip();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "artifact envelope tests: OK\n";
    return 0;
}
