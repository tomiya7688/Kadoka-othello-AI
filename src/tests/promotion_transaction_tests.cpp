#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/artifact_adapters.hpp"
#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/promotion_transaction.hpp"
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
void expect_throw(Callable&& callable) {
    bool thrown = false;
    try {
        callable();
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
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

// 準備と確定の順で、確定の時だけチャンピオンが変わる（#398）
void test_champion_changes_only_on_commit() {
    const ArtifactEnvelope dataset = named("tx-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope candidate = named("tx-candidate", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope champion = named("tx-champion", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope decision = make_promotion_decision_envelope(
        PromotionDecision{}, fingerprint_bytes("code"), RulesetIdentity{GameVariant::Standard, 1},
        {ref(candidate), ref(champion)});
    const std::vector<ArtifactEnvelope> all{decision, candidate, champion, dataset};
    const std::vector<ArtifactType> needed{ArtifactType::Dataset, ArtifactType::Model};

    PromotionTransaction tx(champion.fingerprint);
    KADOKA_REQUIRE(tx.phase() == PromotionPhase::Idle);
    tx.prepare(all, decision.fingerprint, candidate.fingerprint, needed);
    KADOKA_REQUIRE(tx.phase() == PromotionPhase::Prepared);
    KADOKA_REQUIRE(tx.champion() == champion.fingerprint);
    tx.commit();
    KADOKA_REQUIRE(tx.phase() == PromotionPhase::Committed);
    KADOKA_REQUIRE(tx.champion() == candidate.fingerprint);
}

// 準備せずに確定・取り消しはできず、確定後の再利用も拒否し、チャンピオンは変わらない（#398）
void test_out_of_order_steps_are_rejected() {
    const ArtifactEnvelope dataset = named("tx2-dataset", ArtifactType::Dataset);
    const ArtifactEnvelope candidate = named("tx2-candidate", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope champion = named("tx2-champion", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope decision = make_promotion_decision_envelope(
        PromotionDecision{}, fingerprint_bytes("code"), RulesetIdentity{GameVariant::Standard, 1},
        {ref(candidate), ref(champion)});
    const std::vector<ArtifactEnvelope> all{decision, candidate, champion, dataset};
    const std::vector<ArtifactType> needed{ArtifactType::Dataset};

    PromotionTransaction tx(champion.fingerprint);
    expect_invalid([&] { tx.commit(); });
    expect_invalid([&] { tx.abort(); });
    KADOKA_REQUIRE(tx.champion() == champion.fingerprint);

    // 評価していない候補の準備は失敗し、phase も変えない
    expect_invalid([&] { tx.prepare(all, decision.fingerprint, fingerprint_bytes("unseen"), needed); });
    KADOKA_REQUIRE(tx.phase() == PromotionPhase::Idle);

    // 系譜が足りない（Benchmark が無い）時も準備は失敗する
    expect_invalid([&] {
        tx.prepare(all, decision.fingerprint, candidate.fingerprint, {ArtifactType::Benchmark});
    });
    KADOKA_REQUIRE(tx.phase() == PromotionPhase::Idle);

    // 取り消しは champion を変えず、取り消し後の確定は拒否する
    tx.prepare(all, decision.fingerprint, candidate.fingerprint, needed);
    tx.abort();
    KADOKA_REQUIRE(tx.phase() == PromotionPhase::Aborted);
    KADOKA_REQUIRE(tx.champion() == champion.fingerprint);
    expect_invalid([&] { tx.commit(); });
    expect_invalid([&] { tx.prepare(all, decision.fingerprint, candidate.fingerprint, needed); });
}

// 保存したチャンピオンは読み直せ、置き換えでも古い内容は残らず、壊れた内容は拒否する（#398）
void test_champion_store_is_atomic_and_checked() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "kadoka_champion_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "champion.json").string();

    store_champion_atomically(path, fingerprint_bytes("first"));
    KADOKA_REQUIRE(load_champion(path) == fingerprint_bytes("first"));
    store_champion_atomically(path, fingerprint_bytes("second"));
    KADOKA_REQUIRE(load_champion(path) == fingerprint_bytes("second"));
    // 置き換えの後に一時ファイルは残らない
    KADOKA_REQUIRE(!std::filesystem::exists(path + ".tmp"));

    expect_invalid([&] { store_champion_atomically(path, "not-a-fingerprint"); });
    KADOKA_REQUIRE(load_champion(path) == fingerprint_bytes("second"));

    {
        std::ofstream broken(path, std::ios::binary | std::ios::trunc);
        broken << "{\"format\":\"kadoka.champion.v9\",\"champion\":\"" << fingerprint_bytes("x") << "\"}";
    }
    expect_throw([&] { static_cast<void>(load_champion(path)); });
    expect_throw([&] { static_cast<void>(load_champion((dir / "missing.json").string())); });

    // 名前の変更の前に止まった残骸は片付け、確定していた内容を返す
    store_champion_atomically(path, fingerprint_bytes("confirmed"));
    {
        std::ofstream leftover(path + ".tmp", std::ios::binary | std::ios::trunc);
        leftover << "{\"format\":\"partial";
    }
    KADOKA_REQUIRE(recover_champion_store(path) == fingerprint_bytes("confirmed"));
    KADOKA_REQUIRE(!std::filesystem::exists(path + ".tmp"));
    std::filesystem::remove_all(dir);
}

// 鍵を持っている間は、別の取得を拒否し、破棄で解放される（#398・複数プロセス）
void test_champion_lock_is_exclusive() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "kadoka_lock_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "champion.json").string();
    {
        ChampionLock first(path);
        expect_throw([&] { ChampionLock second(path); });
    }
    // 破棄の後は取り直せる
    ChampionLock again(path);
    std::filesystem::remove_all(dir);
}

// 読んだ時点と同じチャンピオンの時だけ置き換え、古い読み取りによる上書きは拒否する（#410）
void test_compare_and_swap_refuses_stale_updates() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "kadoka_cas_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "champion.json").string();
    store_champion_atomically(path, fingerprint_bytes("one"));

    compare_and_swap_champion(path, fingerprint_bytes("one"), fingerprint_bytes("two"));
    KADOKA_REQUIRE(load_champion(path) == fingerprint_bytes("two"));
    // 古い読み取り（one）に基づく更新は、新しい値（two）を壊さずに拒否する
    expect_throw([&] { compare_and_swap_champion(path, fingerprint_bytes("one"), fingerprint_bytes("three")); });
    KADOKA_REQUIRE(load_champion(path) == fingerprint_bytes("two"));
    std::filesystem::remove_all(dir);
}

}  // namespace

int main() {
    try {
        test_champion_changes_only_on_commit();
        test_out_of_order_steps_are_rejected();
        test_champion_store_is_atomic_and_checked();
        test_champion_lock_is_exclusive();
        test_compare_and_swap_refuses_stale_updates();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "promotion transaction tests: OK\n";
    return 0;
}
