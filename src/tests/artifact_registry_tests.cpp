#include <algorithm>
#include <algorithm>
#include <iostream>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/artifact_registry.hpp"
#include "kadoka_othello/league_resolution.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

ArtifactEnvelope named(const std::string& name, ArtifactType type, std::vector<ArtifactRef> parents = {}) {
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.test_artifact";
    envelope.schema_version = 1;
    envelope.type = type;
    envelope.parents = std::move(parents);
    envelope.code_fingerprint = fingerprint_bytes("code");
    envelope.config_fingerprint = fingerprint_bytes(name);
    envelope.rules_identity = {RulesetIdentity{}};
    envelope.board_size = 8;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

ArtifactRef ref(const ArtifactEnvelope& envelope) {
    return ArtifactRef{envelope.type, envelope.fingerprint, std::nullopt};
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

// 登録した成果物は変わらず、同じ内容の再登録は何もしない。未登録の親は拒否する（#397）
void test_artifacts_are_immutable_and_need_registered_parents() {
    ArtifactRegistry registry;
    const ArtifactEnvelope dataset = named("reg-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope model = named("reg-model", ArtifactType::Model, {ref(dataset)});
    expect_invalid([&] { registry.add(model); });  // 親が無い
    registry.add(dataset);
    registry.add(model);
    registry.add(model);  // 再登録は何もしない
    KADOKA_REQUIRE(registry.get(model.fingerprint).config_fingerprint == model.config_fingerprint);
    KADOKA_REQUIRE(!registry.contains(fingerprint_bytes("unknown")));
    expect_invalid([&] { static_cast<void>(registry.get(fingerprint_bytes("unknown"))); });
}

// 役割は fingerprint への切り替えで、履歴から戻せる。成果物自体は変わらない（#397）
void test_alias_switch_and_rollback_leave_artifacts_unchanged() {
    ArtifactRegistry registry;
    const ArtifactEnvelope dataset = named("alias-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope first = named("alias-first", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope second = named("alias-second", ArtifactType::Model, {ref(dataset)});
    registry.add(dataset);
    registry.add(first);
    registry.add(second);

    registry.set_alias("champion", first.fingerprint);
    registry.set_alias("champion", second.fingerprint);
    KADOKA_REQUIRE(registry.alias("champion") == second.fingerprint);
    // 切り替えの後も、昇格した候補の内容は変わらない
    KADOKA_REQUIRE(registry.get(second.fingerprint).fingerprint == second.fingerprint);
    registry.rollback_alias("champion");
    KADOKA_REQUIRE(registry.alias("champion") == first.fingerprint);
    expect_invalid([&] { registry.rollback_alias("champion"); });
    expect_invalid([&] { registry.set_alias("champion", fingerprint_bytes("unregistered")); });
    expect_invalid([&] { registry.set_alias("", first.fingerprint); });
}

// 保持すべき成果物は役割の指す先と、その系譜。それ以外は回収の候補になる（#431）
void test_retained_set_follows_aliases() {
    ArtifactRegistry registry;
    const ArtifactEnvelope dataset = named("keep2-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope champion = named("keep2-champion", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope old = named("keep2-old", ArtifactType::Model, {ref(dataset)});
    registry.add(dataset);
    registry.add(champion);
    registry.add(old);
    registry.set_alias("champion", champion.fingerprint);
    const std::vector<std::string> retained = registry.retained_fingerprints();
    KADOKA_REQUIRE(retained.size() == 2);
    KADOKA_REQUIRE(std::find(retained.begin(), retained.end(), old.fingerprint) == retained.end());
    KADOKA_REQUIRE(ArtifactRegistry{}.retained_fingerprints().empty());
}

// 保持される成果物は消せず、保持されない候補だけが消える（#397・#431）
void test_collect_removes_only_unretained_candidates() {
    ArtifactRegistry registry;
    const ArtifactEnvelope dataset = named("col-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope champion = named("col-champion", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope old = named("col-old", ArtifactType::Model, {ref(dataset)});
    registry.add(dataset);
    registry.add(champion);
    registry.add(old);
    registry.set_alias("champion", champion.fingerprint);

    // 系譜（データ）と役割の先（チャンピオン）は消さず、古いモデルだけが消える
    const std::vector<std::string> removed =
        registry.collect({dataset.fingerprint, champion.fingerprint, old.fingerprint});
    KADOKA_REQUIRE(removed.size() == 1);
    KADOKA_REQUIRE(removed[0] == old.fingerprint);
    KADOKA_REQUIRE(!registry.contains(old.fingerprint));
    KADOKA_REQUIRE(registry.contains(champion.fingerprint));
    KADOKA_REQUIRE(registry.contains(dataset.fingerprint));
    // 登録の無い候補があれば、何も消さずに拒否する
    expect_invalid([&] { registry.collect({fingerprint_bytes("ghost")}); });
    KADOKA_REQUIRE(registry.contains(champion.fingerprint));
}

// 残る成果物が消す成果物を親に持つなら、何も消さずに拒否する。両方を候補にすれば消せる（#397）
void test_collect_refuses_to_break_a_remaining_child() {
    ArtifactRegistry registry;
    const ArtifactEnvelope dataset = named("col2-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope champion = named("col2-champion", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope old = named("col2-old", ArtifactType::Model, {ref(dataset)});
    // loose は役割にも候補にもならない。残ったまま old を親に持つ
    const ArtifactEnvelope loose = named("col2-loose", ArtifactType::Model, {ref(old)});
    registry.add(dataset);
    registry.add(champion);
    registry.add(old);
    registry.add(loose);
    registry.set_alias("champion", champion.fingerprint);

    expect_invalid([&] { registry.collect({old.fingerprint}); });
    KADOKA_REQUIRE(registry.contains(old.fingerprint));
    const std::vector<std::string> removed = registry.collect({old.fingerprint, loose.fingerprint});
    KADOKA_REQUIRE(removed.size() == 2);
    KADOKA_REQUIRE(!registry.contains(old.fingerprint));
}

// 登録簿の保存と読み直しは、成果物と役割を戻し、改ざんと欠けた親を拒否する（#397・永続化）
void test_registry_snapshot_round_trips_and_rejects_tampering() {
    ArtifactRegistry registry;
    const ArtifactEnvelope dataset = named("snap-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope model = named("snap-model", ArtifactType::Model, {ref(dataset)});
    registry.add(dataset);
    registry.add(model);
    registry.set_alias("champion", model.fingerprint);
    const std::string text = registry_snapshot_text(registry);

    const ArtifactRegistry back = load_registry_snapshot(text);
    KADOKA_REQUIRE(back.contains(model.fingerprint) && back.contains(dataset.fingerprint));
    KADOKA_REQUIRE(back.alias("champion") == model.fingerprint);
    KADOKA_REQUIRE(back.get(model.fingerprint).config_fingerprint == model.config_fingerprint);

    // 成果物の記録を書き換えると、fingerprint の照合で拒否する
    std::string forged = text;
    const std::string marker = model.config_fingerprint;
    forged.replace(forged.find(marker), marker.size(), fingerprint_bytes("forged"));
    expect_invalid([&] { static_cast<void>(load_registry_snapshot(forged)); });
    // 親（dataset）の記録を抜くと、子が未登録の親を持つので拒否する
    std::string without_parent;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        // 記録の先頭が dataset の記録だけを抜く（モデルの親の一覧にある dataset とは区別する）
        const std::string dataset_prefix = "{\"format\":\"kadoka.artifact_record.v1\",\"schema_id\":\"kadoka.test_artifact\",\"schema_version\":1,\"type\":\"dataset\"";
        if (line.rfind(dataset_prefix, 0) != 0) without_parent += line + "\n";
    }
    KADOKA_REQUIRE(std::count(text.begin(), text.end(), '\n') - std::count(without_parent.begin(), without_parent.end(), '\n') == 1);
    expect_invalid([&] { static_cast<void>(load_registry_snapshot(without_parent)); });
}

// 過去の対局記録の参加者と metrics は、登録簿の成果物として辿れる。欠けた参照は報告する（#397）
void test_league_record_references_resolve_to_artifacts() {
    ArtifactRegistry registry;
    const ArtifactEnvelope black = named("res-black", ArtifactType::AIPackage);
    const ArtifactEnvelope white = named("res-white", ArtifactType::AIPackage);
    registry.add(black);
    registry.add(white);
    LeagueGameRecord record;
    record.schema_version = 2;
    record.black_participant_fingerprint = black.fingerprint;
    record.white_participant_fingerprint = white.fingerprint;
    KADOKA_REQUIRE(resolve_league_references(registry, record).size() == 2);

    // metrics を登録すると、3 つ目として解決される。空の参照は解決しない
    const ArtifactEnvelope metrics = named("res-metrics", ArtifactType::LeagueEvaluation, {ref(black)});
    registry.add(metrics);
    record.metrics_ref = ArtifactRef{ArtifactType::LeagueEvaluation, metrics.fingerprint, std::nullopt};
    KADOKA_REQUIRE(resolve_league_references(registry, record).size() == 3);
    record.white_participant_fingerprint.clear();
    KADOKA_REQUIRE(resolve_league_references(registry, record).size() == 2);

    // 登録されていない metrics は、黙って省かず拒否する
    record.metrics_ref = ArtifactRef{ArtifactType::LeagueEvaluation, fingerprint_bytes("absent"), std::nullopt};
    expect_invalid([&] { static_cast<void>(resolve_league_references(registry, record)); });
}

// 対局記録の実行環境は、実際に使った環境の fingerprint と一致する時だけ通す（#402）
void test_record_environment_must_match() {
    ExecutionEnvironment env;
    env.os = "linux-6";
    env.arch = "x86_64";
    env.compiler = "gcc-13";
    env.build_type = "Release";
    env.cpu_model = "model-a";
    env.logical_cpus = 4;
    LeagueGameRecord record;
    record.schema_version = 2;
    expect_invalid([&] { check_record_environment(record, env); });  // 未知の環境
    record.execution_environment_fingerprint = execution_environment_fingerprint(env);
    check_record_environment(record, env);
    ExecutionEnvironment other = env;
    other.cpu_model = "model-b";
    expect_invalid([&] { check_record_environment(record, other); });
}

// 巻き戻し先と固定された成果物は保持され、回収の候補にならない（#431）
void test_rollback_targets_and_pins_are_protected() {
    ArtifactRegistry registry;
    const ArtifactEnvelope dataset = named("pin-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope first = named("pin-first", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope second = named("pin-second", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope pinned = named("pin-pinned", ArtifactType::Model, {ref(dataset)});
    registry.add(dataset);
    registry.add(first);
    registry.add(second);
    registry.add(pinned);
    registry.set_alias("champion", first.fingerprint);
    registry.set_alias("champion", second.fingerprint);
    registry.pin(pinned.fingerprint);
    // 現在の役割の先（second）、巻き戻し先（first）、固定（pinned）は保持される
    const std::vector<std::string> retained = registry.retained_fingerprints();
    for (const ArtifactEnvelope* kept : {&first, &second, &pinned}) {
        KADOKA_REQUIRE(std::find(retained.begin(), retained.end(), kept->fingerprint) != retained.end());
    }
    KADOKA_REQUIRE(registry.collect({first.fingerprint, pinned.fingerprint}).empty());
    expect_invalid([&] { registry.pin(fingerprint_bytes("unregistered")); });
}

// 複数の役割は全部切り替わるか、1 つも切り替わらない（バンドル昇格・#398）
void test_bundle_alias_switch_is_all_or_nothing() {
    ArtifactRegistry registry;
    const ArtifactEnvelope dataset = named("bundle-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope model = named("bundle-model", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope book = named("bundle-book", ArtifactType::Book, {ref(dataset)});
    const ArtifactEnvelope model_old = named("bundle-model-old", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope book_old = named("bundle-book-old", ArtifactType::Book, {ref(dataset)});
    for (const ArtifactEnvelope* envelope : {&dataset, &model, &book, &model_old, &book_old}) registry.add(*envelope);
    registry.set_aliases({{"champion_model", model_old.fingerprint}, {"champion_book", book_old.fingerprint}});

    // 1 つでも未登録なら、どちらの役割も変わらない
    expect_invalid([&] {
        registry.set_aliases({{"champion_model", model.fingerprint}, {"champion_book", fingerprint_bytes("ghost")}});
    });
    KADOKA_REQUIRE(registry.alias("champion_model") == model_old.fingerprint);
    KADOKA_REQUIRE(registry.alias("champion_book") == book_old.fingerprint);

    // 全部が通れば、全部切り替わる
    registry.set_aliases({{"champion_model", model.fingerprint}, {"champion_book", book.fingerprint}});
    KADOKA_REQUIRE(registry.alias("champion_model") == model.fingerprint);
    KADOKA_REQUIRE(registry.alias("champion_book") == book.fingerprint);
    // 同じ役割を1回の切り替えで2度書くのは拒否する
    expect_invalid([&] { registry.set_aliases({{"champion_model", model.fingerprint}, {"champion_model", model_old.fingerprint}}); });
}

// 削除の監査の記録は、削除した成果物・理由・時刻を含み、時刻の形式が違えば拒否する（#431）
void test_deletion_audit_record() {
    const std::string line = deletion_audit_json({fingerprint_bytes("old-a")}, "superseded", "2026-12-09T00:00:00Z");
    KADOKA_REQUIRE(line.find("\"reason\":\"superseded\"") != std::string::npos);
    KADOKA_REQUIRE(line.find("\"at\":\"2026-12-09T00:00:00Z\"") != std::string::npos);
    KADOKA_REQUIRE(line.find(fingerprint_bytes("old-a")) != std::string::npos);
    expect_invalid([] { static_cast<void>(deletion_audit_json({}, "superseded", "2026-12-09T00:00:00Z")); });
    expect_invalid([] { static_cast<void>(deletion_audit_json({"x"}, "", "2026-12-09T00:00:00Z")); });
    expect_invalid([] { static_cast<void>(deletion_audit_json({"x"}, "superseded", "yesterday")); });
}

// 保持される成果物を評価した昇格の判定は、根拠として一緒に保持される（#431）
void test_promotion_decision_is_retained_as_evidence() {
    ArtifactRegistry registry;
    const ArtifactEnvelope dataset = named("evd-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope champion = named("evd-champion", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope rival = named("evd-rival", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope decision = make_promotion_decision_envelope(
        PromotionDecision{}, fingerprint_bytes("code"), RulesetIdentity{GameVariant::Standard, 1},
        {ref(champion), ref(rival)});
    // other は、残る成果物のどれにも評価されていない。その判定は根拠として残らない
    const ArtifactEnvelope other = named("evd-other", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope unrelated = named("evd-unrelated", ArtifactType::PromotionDecision, {ref(other)});
    for (const ArtifactEnvelope* envelope : {&dataset, &champion, &rival, &other}) registry.add(*envelope);
    registry.add(decision);
    registry.add(unrelated);
    registry.set_alias("champion", champion.fingerprint);
    const std::vector<std::string> retained = registry.retained_fingerprints();
    KADOKA_REQUIRE(std::find(retained.begin(), retained.end(), decision.fingerprint) != retained.end());
    KADOKA_REQUIRE(std::find(retained.begin(), retained.end(), unrelated.fingerprint) == retained.end());
    KADOKA_REQUIRE(std::find(retained.begin(), retained.end(), other.fingerprint) == retained.end());
}

}  // namespace

int main() {
    try {
        test_artifacts_are_immutable_and_need_registered_parents();
        test_alias_switch_and_rollback_leave_artifacts_unchanged();
        test_retained_set_follows_aliases();
        test_collect_removes_only_unretained_candidates();
        test_collect_refuses_to_break_a_remaining_child();
        test_registry_snapshot_round_trips_and_rejects_tampering();
        test_league_record_references_resolve_to_artifacts();
        test_rollback_targets_and_pins_are_protected();
        test_bundle_alias_switch_is_all_or_nothing();
        test_deletion_audit_record();
        test_promotion_decision_is_retained_as_evidence();
        test_record_environment_must_match();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "artifact registry tests: OK\n";
    return 0;
}
