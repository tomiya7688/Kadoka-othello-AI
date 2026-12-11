#include <algorithm>
#include <utility>
#include <set>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/artifact_envelope.hpp"
#include "kadoka_othello/artifact_fingerprint.hpp"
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
    envelope.rules_identity = {RulesetIdentity{}};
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
    tampered.rules_identity = {RulesetIdentity{GameVariant::Misere, 1}};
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

// 名前ごとに内容が違う envelope を作る。系譜の検査で同じ fingerprint にならないようにする（#399）
ArtifactEnvelope named_envelope(const std::string& name, ArtifactType type, std::vector<ArtifactRef> parents = {}) {
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.test_artifact";
    envelope.schema_version = 1;
    envelope.type = type;
    envelope.parents = std::move(parents);
    envelope.code_fingerprint = "fnv1a64:0000000000000001";
    envelope.config_fingerprint = fingerprint_bytes(name);
    envelope.rules_identity = {RulesetIdentity{}};
    envelope.board_size = 8;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

ArtifactRef ref_to(const ArtifactEnvelope& envelope) {
    return ArtifactRef{envelope.type, envelope.fingerprint, std::nullopt};
}

// 系譜は親が先に来る順で、同じ祖先を1回だけ返す（ダイヤモンド型の親子）
void test_lineage_is_parent_first_and_unique() {
    const ArtifactEnvelope dataset = named_envelope("dataset", ArtifactType::Dataset);
    const ArtifactEnvelope left = named_envelope("left", ArtifactType::Model, {ref_to(dataset)});
    const ArtifactEnvelope right = named_envelope("right", ArtifactType::Model, {ref_to(dataset)});
    const ArtifactEnvelope top = named_envelope("top", ArtifactType::Model, {ref_to(left), ref_to(right)});
    const std::vector<ArtifactEnvelope> all{top, right, left, dataset};

    const std::vector<std::string> lineage = provenance_lineage(all, top.fingerprint);
    KADOKA_REQUIRE(lineage.size() == 3);
    const auto position = [&lineage](const std::string& fp) {
        return static_cast<std::size_t>(std::find(lineage.begin(), lineage.end(), fp) - lineage.begin());
    };
    KADOKA_REQUIRE(position(dataset.fingerprint) < position(left.fingerprint));
    KADOKA_REQUIRE(position(dataset.fingerprint) < position(right.fingerprint));
    KADOKA_REQUIRE(std::find(lineage.begin(), lineage.end(), top.fingerprint) == lineage.end());

    // 祖先が無い成果物の系譜は空
    KADOKA_REQUIRE(provenance_lineage(all, dataset.fingerprint).empty());
    // 集合に無い根は拒否する
    expect_invalid(
        [&] { static_cast<void>(provenance_lineage(all, fingerprint_bytes("missing"))); });
}

// 系譜の種類は、根を含めて初めての出現順に重複なく返す
void test_lineage_types_cover_the_chain() {
    const ArtifactEnvelope dataset = named_envelope("dataset", ArtifactType::Dataset);
    const ArtifactEnvelope model_a = named_envelope("model-a", ArtifactType::Model, {ref_to(dataset)});
    const ArtifactEnvelope model_b = named_envelope("model-b", ArtifactType::Model, {ref_to(dataset)});
    const ArtifactEnvelope decision =
        named_envelope("decision", ArtifactType::PromotionDecision, {ref_to(model_a), ref_to(model_b)});
    const std::vector<ArtifactEnvelope> all{decision, model_b, model_a, dataset};

    const std::vector<ArtifactType> types = provenance_lineage_types(all, decision.fingerprint);
    KADOKA_REQUIRE(types.size() == 3);
    KADOKA_REQUIRE(std::find(types.begin(), types.end(), ArtifactType::Dataset) != types.end());
    KADOKA_REQUIRE(std::find(types.begin(), types.end(), ArtifactType::Model) != types.end());
    KADOKA_REQUIRE(types.back() == ArtifactType::PromotionDecision);
}

// 親が集合に無い系譜は作らない（欠けた provenance を黙って受けない）
void test_lineage_rejects_missing_parent() {
    const ArtifactEnvelope dataset = named_envelope("dataset", ArtifactType::Dataset);
    const ArtifactEnvelope child = named_envelope("child", ArtifactType::Model, {ref_to(dataset)});
    expect_invalid([&] { static_cast<void>(provenance_lineage({child}, child.fingerprint)); });
    expect_invalid([&] { static_cast<void>(provenance_lineage_types({child}, child.fingerprint)); });
}

// 規則が同じ親子は通し、Standard と Misère の混在や版の違いは拒否する（#389）
void test_rules_compatibility_rejects_mixed_variants() {
    const ArtifactEnvelope dataset = named_envelope("dataset", ArtifactType::Dataset);
    const ArtifactEnvelope model = named_envelope("model", ArtifactType::Model, {ref_to(dataset)});
    check_rules_compatibility({model, dataset});

    ArtifactEnvelope misere = named_envelope("misere-model", ArtifactType::Model, {ref_to(dataset)});
    misere.rules_identity = {RulesetIdentity{GameVariant::Misere, 1}};
    misere.fingerprint = compute_envelope_fingerprint(misere);
    expect_invalid([&] { check_rules_compatibility({misere, dataset}); });

    // 同じ勝敗規則でも、規則の版が違えば別の規則として拒否する
    ArtifactEnvelope newer = named_envelope("model-v2", ArtifactType::Model, {ref_to(dataset)});
    newer.rules_identity = {RulesetIdentity{GameVariant::Standard, 2}};
    newer.fingerprint = compute_envelope_fingerprint(newer);
    expect_invalid([&] { check_rules_compatibility({newer, dataset}); });
}

// 出所の情報は JSON に残るが、fingerprint は変えない（#399）
void test_provenance_is_kept_outside_the_fingerprint() {
    const ArtifactEnvelope dataset = named_envelope("dataset", ArtifactType::Dataset);
    ArtifactProvenance provenance;
    provenance.created_at = "2026-12-09T00:00:00Z";
    provenance.license = "CC0-1.0";
    provenance.source = "public \"records\" set";
    validate_provenance(provenance);
    const std::string json = artifact_metadata_json(dataset, provenance);
    KADOKA_REQUIRE(json.find("\"license\":\"CC0-1.0\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("public \\\"records\\\" set") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"fingerprint\":\"" + dataset.fingerprint + "\"") != std::string::npos);

    // 出所の情報を変えても envelope の fingerprint は変わらない
    ArtifactProvenance other = provenance;
    other.license = "CC-BY-4.0";
    other.created_at.clear();
    KADOKA_REQUIRE(artifact_metadata_json(dataset, other).find("\"license\":\"CC-BY-4.0\"") != std::string::npos);
    KADOKA_REQUIRE(named_envelope("dataset", ArtifactType::Dataset).fingerprint == dataset.fingerprint);

    // 空の項目は null と書く
    const std::string bare = artifact_metadata_json(dataset, ArtifactProvenance{});
    KADOKA_REQUIRE(bare.find("\"license\":null") != std::string::npos);
}

// 形の正しくない日時と、制御文字を含む文字列は拒否する（#399）
void test_provenance_rejects_malformed_values() {
    ArtifactProvenance bad_time;
    bad_time.created_at = "2026-12-09 00:00:00";
    expect_invalid([&] { validate_provenance(bad_time); });
    ArtifactProvenance control;
    control.source = "line\nbreak";
    expect_invalid([&] { validate_provenance(control); });
    ArtifactProvenance too_long;
    too_long.license = std::string(257, 'x');
    expect_invalid([&] { validate_provenance(too_long); });
}

// 昇格判定の系譜に必要な種類が揃っているかを確かめる（promotion gate・#399）
void test_promotion_gate_checks_lineage_completeness() {
    const ArtifactEnvelope dataset = named_envelope("gate-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope model = named_envelope("gate-model", ArtifactType::Model, {ref_to(dataset)});
    const ArtifactEnvelope decision =
        named_envelope("gate-decision", ArtifactType::PromotionDecision, {ref_to(model)});
    const std::vector<ArtifactEnvelope> all{decision, model, dataset};

    const std::vector<ArtifactType> needed{ArtifactType::Dataset, ArtifactType::Model};
    KADOKA_REQUIRE(missing_lineage_types(all, decision.fingerprint, needed).empty());
    require_lineage_types(all, decision.fingerprint, needed);

    // 系譜に無い種類（ここでは Benchmark）は、足りない一覧に入り、確認は拒否する
    const std::vector<ArtifactType> with_benchmark{ArtifactType::Model, ArtifactType::Benchmark, ArtifactType::Benchmark};
    const std::vector<ArtifactType> missing = missing_lineage_types(all, decision.fingerprint, with_benchmark);
    KADOKA_REQUIRE(missing.size() == 1);
    KADOKA_REQUIRE(missing[0] == ArtifactType::Benchmark);
    expect_invalid([&] { require_lineage_types(all, decision.fingerprint, with_benchmark); });
}

// 書いた記録を読み直すと、envelope と出所の情報が同じになる（#399）
void test_artifact_record_round_trips() {
    ArtifactEnvelope dataset = named_envelope("record-dataset", ArtifactType::Dataset);
    ArtifactRef parent = ref_to(dataset);
    parent.locator = std::string("records/dataset.jsonl");
    ArtifactEnvelope model = named_envelope("record-model", ArtifactType::Model, {parent});
    ArtifactProvenance provenance;
    provenance.created_at = "2026-12-09T00:00:00Z";
    provenance.license = "CC0-1.0";

    const std::string text = artifact_metadata_json(model, provenance);
    const ArtifactRecord back = parse_artifact_record_json(text);
    KADOKA_REQUIRE(back.envelope.fingerprint == model.fingerprint);
    KADOKA_REQUIRE(back.envelope.type == ArtifactType::Model);
    KADOKA_REQUIRE(back.envelope.code_fingerprint == model.code_fingerprint);
    KADOKA_REQUIRE(back.envelope.config_fingerprint == model.config_fingerprint);
    KADOKA_REQUIRE(rules_identity_text(back.envelope.rules_identity) == rules_identity_text(model.rules_identity));
    KADOKA_REQUIRE(back.envelope.board_size == model.board_size);
    KADOKA_REQUIRE(back.envelope.parents.size() == 1);
    KADOKA_REQUIRE(back.envelope.parents[0].locator == parent.locator);
    KADOKA_REQUIRE(back.provenance.created_at == provenance.created_at);
    KADOKA_REQUIRE(back.provenance.license == provenance.license);
    KADOKA_REQUIRE(back.provenance.source.empty());
}

// 内容を書き換えた記録は、fingerprint の照合で拒否する（#399）
void test_artifact_record_rejects_tampering() {
    const ArtifactEnvelope dataset = named_envelope("tamper-dataset", ArtifactType::Dataset);
    const std::string text = artifact_metadata_json(dataset, ArtifactProvenance{});
    const std::string config = dataset.config_fingerprint;
    std::string tampered = text;
    tampered.replace(tampered.find(config), config.size(), fingerprint_bytes("other-config"));
    expect_invalid([&] { static_cast<void>(parse_artifact_record_json(tampered)); });

    // 形式の違う記録と、知らない種類の名前は拒否する
    std::string unknown_format = text;
    unknown_format.replace(unknown_format.find("kadoka.artifact_record.v1"), 25, "kadoka.artifact_record.v9");
    expect_invalid([&] { static_cast<void>(parse_artifact_record_json(unknown_format)); });
    std::string unknown_type = text;
    unknown_type.replace(unknown_type.find("\"type\":\"dataset\""), 16, "\"type\":\"mystery\"");
    expect_invalid([&] { static_cast<void>(parse_artifact_record_json(unknown_type)); });
    expect_invalid([&] { static_cast<void>(parse_artifact_record_json("[]")); });
    // 知らない項目（記録の本体・親・出所のどこでも）は拒否する（fail-closed）
    std::string extra_top = text;
    extra_top.insert(1, "\"future_field\":1,");
    expect_invalid([&] { static_cast<void>(parse_artifact_record_json(extra_top)); });
    std::string extra_provenance = text;
    extra_provenance.replace(extra_provenance.find("\"provenance\":{"), 14, "\"provenance\":{\"x\":1,");
    expect_invalid([&] { static_cast<void>(parse_artifact_record_json(extra_provenance)); });
}

// 残す根の系譜は守られ、それ以外だけが回収の候補になる（#431）
void test_retention_protects_the_lineage_of_kept_roots() {
    const ArtifactEnvelope dataset = named_envelope("keep-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope champion = named_envelope("keep-champion", ArtifactType::Model, {ref_to(dataset)});
    const ArtifactEnvelope old_model = named_envelope("keep-old", ArtifactType::Model, {ref_to(dataset)});
    const ArtifactEnvelope orphan = named_envelope("keep-orphan", ArtifactType::Dataset);
    const std::vector<ArtifactEnvelope> all{orphan, old_model, champion, dataset};

    const std::set<std::string> kept = protected_artifacts(all, {champion.fingerprint});
    KADOKA_REQUIRE(kept.size() == 2);
    KADOKA_REQUIRE(kept.count(champion.fingerprint) == 1);
    KADOKA_REQUIRE(kept.count(dataset.fingerprint) == 1);

    // 回収の候補は、守られない古いモデルと孤立したデータだけ。入力の順に返す
    const std::vector<std::string> collectable = collectable_artifacts(all, {champion.fingerprint});
    KADOKA_REQUIRE(collectable.size() == 2);
    KADOKA_REQUIRE(collectable[0] == orphan.fingerprint);
    KADOKA_REQUIRE(collectable[1] == old_model.fingerprint);

    // 集合に無い根は拒否する
    expect_invalid([&] { static_cast<void>(protected_artifacts(all, {fingerprint_bytes("gone")})); });
}

// 読み手の対応範囲の外の schema は、古くても新しくても読まない（fail-closed・#400）
void test_reader_rejects_unsupported_schema_versions() {
    const ArtifactEnvelope v1 = named_envelope("schema-v1", ArtifactType::Dataset);
    const ArtifactEnvelope v2 = migrate_envelope(v1, 2);
    const SchemaSupport reader_v1{1, 1};
    check_schema_supported(v1, reader_v1);
    // 新しい版（v2）は、v1 しか読めない読み手では拒否する
    expect_invalid([&] { check_schema_supported(v2, reader_v1); });
    // 古い版（v1）は、v2 以上しか読めない読み手では拒否する
    expect_invalid([&] { check_schema_supported(v1, SchemaSupport{2, 3}); });
    // 範囲が空の読み手は、どの版も読まない
    expect_invalid([&] { check_schema_supported(v1, SchemaSupport{3, 2}); });
    // 移行しても元の envelope は変わらない（移行後は新しい fingerprint）
    KADOKA_REQUIRE(v1.schema_version == 1);
    KADOKA_REQUIRE(v2.fingerprint != v1.fingerprint);
    check_schema_supported(v2, SchemaSupport{1, 2});
}

// 世代は前の世代を親に持つ一本の鎖でなければならず、未来の世代を参照してはならない（#429）
void test_generation_chain_is_linear_and_acyclic() {
    const ArtifactEnvelope data = named_envelope("gen-data", ArtifactType::Dataset);
    const ArtifactEnvelope gen0 = named_envelope("gen-0", ArtifactType::Model, {ref_to(data)});
    const ArtifactEnvelope gen1 = named_envelope("gen-1", ArtifactType::Model, {ref_to(gen0), ref_to(data)});
    const ArtifactEnvelope gen2 = named_envelope("gen-2", ArtifactType::Model, {ref_to(gen1)});
    const std::vector<ArtifactEnvelope> all{gen2, gen1, gen0, data};
    check_generation_chain(all, {gen0.fingerprint, gen1.fingerprint, gen2.fingerprint});

    // 世代を飛ばした鎖（gen1 が gen0 を親に持たない）は拒否する
    const ArtifactEnvelope skipped = named_envelope("gen-skip", ArtifactType::Model, {ref_to(data)});
    const ArtifactEnvelope after_skip = named_envelope("gen-after", ArtifactType::Model, {ref_to(skipped)});
    expect_invalid([&] {
        check_generation_chain({after_skip, skipped, gen0, data}, {gen0.fingerprint, skipped.fingerprint, after_skip.fingerprint});
    });
    // 集合に無い世代、同じ世代の重複も拒否する
    expect_invalid([&] { check_generation_chain(all, {gen0.fingerprint, fingerprint_bytes("ghost")}); });
    expect_invalid([&] { check_generation_chain(all, {gen0.fingerprint, gen0.fingerprint}); });
    // 未来の世代を親に持つ（古い世代 A が後の世代 B を親に持つ）参照は、循環になるので拒否する
    const ArtifactEnvelope later = named_envelope("gen-later", ArtifactType::Model, {ref_to(data)});
    const ArtifactEnvelope earlier = named_envelope("gen-earlier", ArtifactType::Model, {ref_to(later)});
    expect_invalid([&] { check_generation_chain({earlier, later, data}, {earlier.fingerprint, later.fingerprint}); });
}

// 系譜の報告は根から親へ字下げし、展開済みの祖先は参照だけにする（#399）
void test_provenance_report_lists_the_lineage() {
    const ArtifactEnvelope dataset = named_envelope("rep-dataset", ArtifactType::Dataset);
    ArtifactRef located = ref_to(dataset);
    located.locator = std::string("data/rep.jsonl");
    const ArtifactEnvelope left = named_envelope("rep-left", ArtifactType::Model, {located});
    const ArtifactEnvelope right = named_envelope("rep-right", ArtifactType::Model, {ref_to(dataset)});
    const ArtifactEnvelope top = named_envelope("rep-top", ArtifactType::PromotionDecision, {ref_to(left), ref_to(right)});
    const std::vector<ArtifactEnvelope> all{top, right, left, dataset};

    const std::vector<std::string> lines = provenance_report(all, top.fingerprint);
    KADOKA_REQUIRE(lines.size() == 5);
    KADOKA_REQUIRE(lines[0].rfind("promotion_decision " + top.fingerprint, 0) == 0);
    KADOKA_REQUIRE(lines[1].rfind("  model " + left.fingerprint, 0) == 0);
    KADOKA_REQUIRE(lines[2].rfind("    dataset " + dataset.fingerprint, 0) == 0);
    KADOKA_REQUIRE(lines[2].find("at data/rep.jsonl") != std::string::npos);
    // 2 回目に出る同じ成果物は、展開せず参照だけにする
    KADOKA_REQUIRE(lines[4].find("(see above)") != std::string::npos);
    expect_invalid([&] { static_cast<void>(provenance_report(all, fingerprint_bytes("nope"))); });
}

constexpr const char* kGoldenSchemaV1Fingerprint = "fnv1a64:3a07e24be6eaf56d";

// 固定の入力から作る envelope の fingerprint は固定値（golden）で、移行は元を変えない（#400）
void test_golden_envelope_and_migration_preserves_source() {
    ArtifactEnvelope source;
    source.schema_id = "kadoka.golden";
    source.schema_version = 1;
    source.type = ArtifactType::Dataset;
    source.code_fingerprint = "fnv1a64:0000000000000011";
    source.config_fingerprint = "fnv1a64:0000000000000022";
    source.rules_identity = {RulesetIdentity{}};
    source.board_size = 8;
    source.fingerprint = compute_envelope_fingerprint(source);
    // 固定値。schema の規則（対象の項目・並び・版）を変えたら、この値も変わるので更新が必要になる
    KADOKA_REQUIRE(source.fingerprint == std::string(kGoldenSchemaV1Fingerprint));

    // 移行は元を変えず、新しい版の fingerprint を持つ新しい成果物を作る
    const ArtifactEnvelope migrated = migrate_envelope(source, 2, "kadoka.golden");
    KADOKA_REQUIRE(source.schema_version == 1);
    KADOKA_REQUIRE(source.fingerprint == std::string(kGoldenSchemaV1Fingerprint));
    KADOKA_REQUIRE(migrated.fingerprint != source.fingerprint);
    validate_envelope(migrated);
    KADOKA_REQUIRE(migrated.parents.size() == 1);
    KADOKA_REQUIRE(migrated.parents[0].fingerprint == source.fingerprint);
}

// 保持方針の根は、役割の先と、新しい方から keep_last 個の世代（重複なし）（#431）
void test_retention_roots_keep_aliases_and_newest_generations() {
    const std::vector<std::string> roots = retention_roots({"a", "c"}, {"a", "b", "c", "d"}, 2);
    KADOKA_REQUIRE(roots == std::vector<std::string>({"a", "c", "d"}));
    KADOKA_REQUIRE(retention_roots({}, {"x", "y"}, 5) == std::vector<std::string>({"x", "y"}));
    KADOKA_REQUIRE(retention_roots({"x"}, {}, 3) == std::vector<std::string>({"x"}));
    KADOKA_REQUIRE(retention_roots({}, {"x", "y"}, 0).empty());
}

// 蒸留は、固定した教師の fingerprint を親に持つ時だけ通す（#429）
void test_distillation_pins_its_teacher() {
    const ArtifactEnvelope data = named_envelope("distill-data", ArtifactType::Dataset);
    const ArtifactEnvelope teacher = named_envelope("distill-teacher", ArtifactType::Model, {ref_to(data)});
    const ArtifactEnvelope pupil = named_envelope("distill-pupil", ArtifactType::Model, {ref_to(data), ref_to(teacher)});
    require_teacher_pin(pupil, teacher.fingerprint);
    // 教師が親に無い、または別の教師を固定しているなら拒否する
    const ArtifactEnvelope other = named_envelope("distill-other", ArtifactType::Model, {ref_to(data)});
    expect_invalid([&] { require_teacher_pin(pupil, other.fingerprint); });
    expect_invalid([&] { require_teacher_pin(named_envelope("distill-bare", ArtifactType::Model, {ref_to(data)}), teacher.fingerprint); });
}

// 成果物の種類の名前は固定（#437）。名前を変えると、すべての fingerprint が変わるため
void test_artifact_type_names_are_pinned() {
    const std::vector<std::pair<ArtifactType, std::string>> expected{
        {ArtifactType::Dataset, "dataset"},
        {ArtifactType::DatasetRecipe, "dataset_recipe"},
        {ArtifactType::TrainingRun, "training_run"},
        {ArtifactType::Model, "model"},
        {ArtifactType::Book, "book"},
        {ArtifactType::Tree, "tree"},
        {ArtifactType::AIPackage, "ai_package"},
        {ArtifactType::FullEngine, "full_engine"},
        {ArtifactType::LeagueEvaluation, "league_evaluation"},
        {ArtifactType::Benchmark, "benchmark"},
        {ArtifactType::PromotionDecision, "promotion_decision"},
        {ArtifactType::ModelPack, "model_pack"},
    };
    for (const auto& [type, name] : expected) {
        KADOKA_REQUIRE(artifact_type_name(type) == name);
        KADOKA_REQUIRE(artifact_type_from_name(name) == std::optional<ArtifactType>(type));
    }
}

// 次の世代は基を変えずに新しい fingerprint で作られ、基を親に持つ（#410）
void test_next_generation_leaves_base_unchanged() {
    const ArtifactEnvelope data = named_envelope("gen-data2", ArtifactType::Dataset);
    const ArtifactEnvelope base = named_envelope("gen-base", ArtifactType::Model, {ref_to(data)});
    const std::string base_fingerprint = base.fingerprint;
    const ArtifactEnvelope next = make_next_generation(base, fingerprint_bytes("gen-next"), {ref_to(data)});
    validate_envelope(next);
    KADOKA_REQUIRE(base.fingerprint == base_fingerprint);
    KADOKA_REQUIRE(next.fingerprint != base.fingerprint);
    KADOKA_REQUIRE(next.parents.size() == 2);
    KADOKA_REQUIRE(next.parents[0].fingerprint == base.fingerprint);
    KADOKA_REQUIRE(next.type == base.type);
    // 設定が同じ次の世代は作らない
    expect_invalid([&] { static_cast<void>(make_next_generation(base, base.config_fingerprint, {})); });
}

// 移行の計画は、古い成果物を移行の候補に、新しすぎる成果物を読めないものに分け、何も変えない（#400）
void test_migration_plan_classifies_without_changing() {
    const ArtifactEnvelope v1 = named_envelope("plan-v1", ArtifactType::Dataset);
    const ArtifactEnvelope v2 = migrate_envelope(v1, 2, "kadoka.test_artifact");
    const ArtifactEnvelope v3 = migrate_envelope(v2, 3, "kadoka.test_artifact");
    const auto plan = plan_schema_migrations({v1, v2, v3}, SchemaSupport{2, 2});
    KADOKA_REQUIRE(plan.first == std::vector<std::string>({v1.fingerprint}));
    KADOKA_REQUIRE(plan.second == std::vector<std::string>({v3.fingerprint}));
    KADOKA_REQUIRE(v1.schema_version == 1);
    expect_invalid([&] { static_cast<void>(plan_schema_migrations({v1}, SchemaSupport{3, 2})); });
}

// 規則の一覧は canonical な文字列にまとめる。単独の規則は従来の文字列と同じ（#457）
void test_rules_identity_text_is_canonical() {
    KADOKA_REQUIRE(rules_identity_text({}).empty());
    KADOKA_REQUIRE(rules_identity_text({RulesetIdentity{}}) == "standard.v1");
    KADOKA_REQUIRE(rules_identity_text({RulesetIdentity{GameVariant::Standard, 2}}) == "standard.v2");
    // 並びと重複に依らず、名前の昇順で1回ずつ書く
    const std::vector<RulesetIdentity> mixed{
        RulesetIdentity{GameVariant::Standard, 1},
        RulesetIdentity{GameVariant::Misere, 1},
        RulesetIdentity{GameVariant::Standard, 1},
    };
    KADOKA_REQUIRE(rules_identity_text(mixed) == "misere.v1+standard.v1");
    // 境界: 規則の版0は識別できないため拒否する
    expect_invalid([] { static_cast<void>(ruleset_identity_text(RulesetIdentity{GameVariant::Standard, 0})); });
    expect_invalid([] { static_cast<void>(rules_identity_text({RulesetIdentity{GameVariant::Misere, 0}})); });
}

// 複数の規則を持つ envelope は記録と往復し、規則を持たない envelope は null と往復する（#457）
void test_rules_identity_round_trips_through_records() {
    const ArtifactEnvelope dataset = named_envelope("rules-dataset", ArtifactType::Dataset);
    ArtifactEnvelope engine = named_envelope("rules-engine", ArtifactType::FullEngine, {ref_to(dataset)});
    engine.rules_identity = {RulesetIdentity{GameVariant::Standard, 1}, RulesetIdentity{GameVariant::Misere, 1}};
    engine.fingerprint = compute_envelope_fingerprint(engine);
    validate_envelope(engine);

    ArtifactProvenance provenance;
    provenance.created_at = "2026-12-09T00:00:00Z";
    const std::string text = artifact_metadata_json(engine, provenance);
    KADOKA_REQUIRE(text.find("\"rules_identity\":\"misere.v1+standard.v1\"") != std::string::npos);
    const ArtifactRecord back = parse_artifact_record_json(text);
    KADOKA_REQUIRE(back.envelope.fingerprint == engine.fingerprint);
    KADOKA_REQUIRE(rules_identity_text(back.envelope.rules_identity) == "misere.v1+standard.v1");

    ArtifactEnvelope none = named_envelope("rules-none", ArtifactType::Dataset);
    none.rules_identity.clear();
    none.fingerprint = compute_envelope_fingerprint(none);
    const ArtifactRecord none_back = parse_artifact_record_json(artifact_metadata_json(none, provenance));
    KADOKA_REQUIRE(none_back.envelope.rules_identity.empty());
    KADOKA_REQUIRE(none_back.envelope.fingerprint == none.fingerprint);
}

// 読み込みの境界では、正規でない規則の文字列を拒否する（並び・重複・未知の名前・版の形式）（#457）
void test_rules_identity_reader_rejects_noncanonical_text() {
    const ArtifactEnvelope dataset = named_envelope("reader-dataset", ArtifactType::Dataset);
    ArtifactEnvelope engine = named_envelope("reader-engine", ArtifactType::FullEngine, {ref_to(dataset)});
    engine.rules_identity = {RulesetIdentity{GameVariant::Standard, 1}, RulesetIdentity{GameVariant::Misere, 1}};
    engine.fingerprint = compute_envelope_fingerprint(engine);
    ArtifactProvenance provenance;
    provenance.created_at = "2026-12-09T00:00:00Z";
    const std::string text = artifact_metadata_json(engine, provenance);
    const std::string field_text = "\"rules_identity\":\"misere.v1+standard.v1\"";
    KADOKA_REQUIRE(text.find(field_text) != std::string::npos);

    const std::vector<std::string> invalid{
        "standard.v1+misere.v1",  // 正規の並びでない
        "misere.v1+misere.v1",    // 重複
        "misere.v1+",             // 空の要素
        "+misere.v1",             // 空の要素
        "misere.v0",              // 版0
        "misere.v01",             // 先頭が0の版
        "misere.v",               // 版がない
        "misere",                 // 区切りがない
        "Misere.v1",              // 名前の大文字小文字
        "chess.v1",               // 未知の勝敗規則
        "misere.v1x",             // 版に数字以外
    };
    for (const std::string& value : invalid) {
        std::string tampered = text;
        tampered.replace(tampered.find(field_text), field_text.size(), "\"rules_identity\":\"" + value + "\"");
        expect_invalid([&] { parse_artifact_record_json(tampered); });
    }
}

int main() {
    try {
        test_parent_order_and_locator_do_not_change_fingerprint();
        test_semantic_changes_and_schema_migration_change_fingerprint();
        test_invalid_envelopes_are_rejected();
        test_provenance_graph_requires_known_parents();
        test_schema_migration_produces_new_artifact();
        test_artifact_type_names_round_trip();
        test_lineage_is_parent_first_and_unique();
        test_lineage_types_cover_the_chain();
        test_lineage_rejects_missing_parent();
        test_rules_compatibility_rejects_mixed_variants();
        test_provenance_is_kept_outside_the_fingerprint();
        test_provenance_rejects_malformed_values();
        test_promotion_gate_checks_lineage_completeness();
        test_artifact_record_round_trips();
        test_artifact_record_rejects_tampering();
        test_retention_protects_the_lineage_of_kept_roots();
        test_reader_rejects_unsupported_schema_versions();
        test_generation_chain_is_linear_and_acyclic();
        test_provenance_report_lists_the_lineage();
        test_golden_envelope_and_migration_preserves_source();
        test_retention_roots_keep_aliases_and_newest_generations();
        test_distillation_pins_its_teacher();
        test_artifact_type_names_are_pinned();
        test_next_generation_leaves_base_unchanged();
        test_migration_plan_classifies_without_changing();
        test_rules_identity_text_is_canonical();
        test_rules_identity_round_trips_through_records();
        test_rules_identity_reader_rejects_noncanonical_text();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "artifact envelope tests: OK\n";
    return 0;
}
