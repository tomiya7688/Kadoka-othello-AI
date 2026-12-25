#include "kadoka_othello/opening_cycle.hpp"

#include <exception>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::opening_cycle;

namespace {

// 例外が投げられることを確かめる
template <typename Ex, typename Fn>
void expect_throw(Fn fn) {
    bool thrown = false;
    try {
        fn();
    } catch (const Ex&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

// engine が評価した回数と、評価に失敗させる局面を記録する（合成データ）
struct EngineProbe {
    int calls{0};
    std::string failing_key;
};

// 目標の手を値 1、他の手を値 0 とする合成 engine。局面キーごとの目標は targets で決める
candidate_score::NamedEngine make_engine(const std::string& id, const std::map<std::string, Position>& targets,
                                         EngineProbe& probe) {
    candidate_score::NamedEngine e;
    e.provenance = candidate_score::EngineProvenance{id, "1", "cfg", 1, std::nullopt};
    e.evaluate = [&targets, &probe, id](const candidate_score::FrontierPosition& fp) {
        ++probe.calls;
        if (fp.position_key == probe.failing_key) throw std::runtime_error("engine crashed");
        candidate_score::EngineResult r;
        r.provenance = candidate_score::EngineProvenance{id, "1", "cfg", 1, std::nullopt};
        const Position target = targets.at(fp.position_key);
        for (const Position m : fp.legal_moves) {
            r.values.push_back(candidate_score::EngineMoveValue{m, m == target ? 1.0 : 0.0});
        }
        r.complete = true;
        return r;
    };
    return e;
}

// 合成の観測を 1 件作る
Observation obs(const std::string& key, const std::string& route, bool on_book, std::size_t freq, double unc,
                std::vector<Position> moves) {
    Observation o;
    o.position_key = key;
    o.route_id = route;
    o.on_book = on_book;
    o.frequency = freq;
    o.uncertainty = unc;
    o.legal_moves = std::move(moves);
    o.payload = "payload:" + key;
    return o;
}

// 合成の観測の一覧。B は 2 経路から観測され、E は on-book、F は合法手が無い
std::vector<Observation> synthetic_observations() {
    return {
        obs("B", "r1", false, 3, 0.5, {Position{0, 0}, Position{1, 1}, Position{2, 2}}),
        obs("B", "r2", false, 2, 0.9, {Position{0, 0}, Position{1, 1}, Position{2, 2}}),
        obs("C", "r3", false, 1, 0.9, {Position{4, 4}}),  // 頻度が下限未満
        obs("D", "r4", false, 4, 0.2, {Position{3, 3}}),
        obs("E", "r5", true, 9, 0.9, {Position{5, 5}}),     // on-book なので除く
        obs("F", "r6", false, 5, 0.9, {}),                  // 合法手が無いので除く
    };
}

// 正式版の初期状態。A だけを持つ
ChampionBook initial_champion() {
    ChampionBook c;
    c.entries["A"] = book_proposal::ChampionEntryView{Position{2, 3}, false, "seed-A"};
    c.checksum = book_checksum_of(c.entries);
    c.generation = 0;
    return c;
}

// テスト用の 1 周の設定。学習関数は model の結果を固定で返す
struct Fixture {
    std::map<std::string, Position> targets{{"B", Position{2, 2}}, {"D", Position{3, 3}}, {"C", Position{4, 4}}};
    EngineProbe probe_a;
    EngineProbe probe_b;
    CycleOptions options;
    double train_regression{0.0};
    bool trainer_enabled{true};
    TrainFunction trainer;

    Fixture() {
        options.seed_checksum = "sha256:seed";
        options.config_hash = "sha256:config";
        options.code_version = "code-1";
        options.engines.push_back(make_engine("engine-a", targets, probe_a));
        options.engines.push_back(make_engine("engine-b", targets, probe_b));
        options.worst_reply_risk = {{"B", false}, {"D", false}, {"C", false}};
        trainer = [this](const std::vector<book_proposal::BookProposal>& eligible, const ChampionBook&) {
            ModelResult m;
            m.checksum = "sha256:model-" + std::to_string(eligible.size());
            m.holdout_before = 0.5;
            m.holdout_after = 0.7;
            m.global_regression = train_regression;
            return m;
        };
    }
};

// 1 周を実行する。Fixture の学習関数の有無を反映する
OpeningCycleReport run_with(Fixture& f, opening_generation::ArtifactStore& store, CyclePayloadStore& payloads,
                            bool dry_run = false) {
    f.options.train = f.trainer_enabled ? f.trainer : TrainFunction{};
    return run_opening_cycle(synthetic_observations(), initial_champion(), f.options, store, payloads, dry_run);
}

// 指定の段階の記録を探す
const opening_generation::StageRecord& record_of(const OpeningCycleReport& r, opening_generation::StageKind kind) {
    for (const auto& rec : r.run.records) {
        if (rec.kind == kind) return rec;
    }
    throw std::runtime_error("record not found");
}

// 1 周が collect から promote まで通り、安全に 1 段拡張される（E2E）
void test_cycle_extends_book_by_one_safe_step() {
    Fixture f;
    opening_generation::ArtifactStore store;
    CyclePayloadStore payloads;
    const OpeningCycleReport r = run_with(f, store, payloads);

    KADOKA_REQUIRE(r.run.decision == "accepted");
    KADOKA_REQUIRE(r.run.champion_changed);
    KADOKA_REQUIRE(r.run.records.size() == 10);
    for (const auto& rec : r.run.records) KADOKA_REQUIRE(rec.state == opening_generation::StageState::Succeeded);

    // on-book と合法手の無い観測は除かれ、頻度の下限未満の C は frontier に入らない
    KADOKA_REQUIRE(r.payload.dropped_no_legal_moves == 1);
    KADOKA_REQUIRE(r.frontier_count == 2);
    KADOKA_REQUIRE(r.payload.observations.size() == 2);
    KADOKA_REQUIRE(r.payload.observations[0].position_key == "B");
    KADOKA_REQUIRE(r.payload.observations[1].position_key == "D");
    KADOKA_REQUIRE(r.payload.observations[0].frequency == 5);  // 2 経路の頻度の合計
    KADOKA_REQUIRE(r.payload.observations[0].route_id == "r1,r2");

    // 両方の engine が目標の手を選ぶので、提案は eligible になる
    KADOKA_REQUIRE(r.payload.eligible_count == 2);
    KADOKA_REQUIRE(r.payload.reject_count == 0);
    KADOKA_REQUIRE(r.payload.promotable);

    // 正式版は A・B・D を持つ。A は変わらず、世代は 1 になる
    KADOKA_REQUIRE(r.champion_after.entries.size() == 3);
    KADOKA_REQUIRE(r.champion_after.entries.at("A").move == (Position{2, 3}));
    KADOKA_REQUIRE(r.champion_after.entries.at("B").move == (Position{2, 2}));
    KADOKA_REQUIRE(r.champion_after.entries.at("D").move == (Position{3, 3}));
    KADOKA_REQUIRE(r.champion_after.generation == 1);
    KADOKA_REQUIRE(r.champion_after.checksum != r.champion_before.checksum);
    KADOKA_REQUIRE(r.champion_after.checksum == book_checksum_of(r.champion_after.entries));

    // frontier の coverage は 0 から 1 へ上がる
    KADOKA_REQUIRE(r.coverage_before == 0.0);
    KADOKA_REQUIRE(r.coverage_after == 1.0);

    const std::string json = opening_cycle_report_to_json(r);
    KADOKA_REQUIRE(json.find("\"format\": \"kadoka.opening_cycle_report.v1\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"decision\": \"accepted\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"book_version_after\": \"" + r.champion_after.checksum + "\"") != std::string::npos);
}

// gate が不合格（global の退行が上限を超える）なら、正式版は変わらない
void test_gate_failure_keeps_champion() {
    Fixture f;
    f.train_regression = 0.2;
    opening_generation::ArtifactStore store;
    CyclePayloadStore payloads;
    const OpeningCycleReport r = run_with(f, store, payloads);

    KADOKA_REQUIRE(r.run.decision == "rejected");
    KADOKA_REQUIRE(!r.run.champion_changed);
    KADOKA_REQUIRE(!r.payload.promotable);
    KADOKA_REQUIRE(r.payload.gate_reasons.size() == 1);
    KADOKA_REQUIRE(r.payload.gate_reasons[0] == "global_regression_over_limit");
    KADOKA_REQUIRE(r.champion_after.checksum == r.champion_before.checksum);
    KADOKA_REQUIRE(r.champion_after.entries.size() == 1);
    KADOKA_REQUIRE(r.coverage_after == 0.0);
}

// 監査の結果が無い局面は危険扱いになり、提案は hold のまま正式版は変わらない
void test_missing_audit_holds_everything() {
    Fixture f;
    f.options.worst_reply_risk.clear();
    opening_generation::ArtifactStore store;
    CyclePayloadStore payloads;
    const OpeningCycleReport r = run_with(f, store, payloads);

    KADOKA_REQUIRE(r.payload.eligible_count == 0);
    KADOKA_REQUIRE(r.payload.hold_count == 2);
    KADOKA_REQUIRE(!r.run.champion_changed);
    KADOKA_REQUIRE(r.champion_after.entries.size() == 1);
    KADOKA_REQUIRE(r.payload.gate_reasons.size() == 1);
    KADOKA_REQUIRE(r.payload.gate_reasons[0] == "no_eligible_proposal");
}

// 学習関数が無い時は train が failed になり、promote は実行されない
void test_missing_trainer_fails_without_promotion() {
    Fixture f;
    f.trainer_enabled = false;
    opening_generation::ArtifactStore store;
    CyclePayloadStore payloads;
    const OpeningCycleReport r = run_with(f, store, payloads);

    KADOKA_REQUIRE(r.run.decision == "failed");
    KADOKA_REQUIRE(!r.run.champion_changed);
    const auto& train = record_of(r, opening_generation::StageKind::Train);
    KADOKA_REQUIRE(train.state == opening_generation::StageState::Failed);
    KADOKA_REQUIRE(train.failure == "trainer_not_configured");
    KADOKA_REQUIRE(record_of(r, opening_generation::StageKind::Promote).state == opening_generation::StageState::Blocked);
    KADOKA_REQUIRE(r.champion_after.checksum == r.champion_before.checksum);
}

// 途中で落ちた周は正式版を変えず、再実行では成功済みの段階を中身ごと再利用して完了する
void test_interrupted_cycle_resumes_from_payloads() {
    Fixture f;
    f.trainer_enabled = false;
    opening_generation::ArtifactStore store;
    CyclePayloadStore payloads;
    const OpeningCycleReport first = run_with(f, store, payloads);
    KADOKA_REQUIRE(first.run.decision == "failed");
    const int calls_after_first = f.probe_a.calls + f.probe_b.calls;
    KADOKA_REQUIRE(calls_after_first == 4);  // frontier は B と D の 2 局面。2 engine で各 1 回ずつ評価する

    f.trainer_enabled = true;
    const OpeningCycleReport second = run_with(f, store, payloads);
    KADOKA_REQUIRE(second.run.decision == "accepted");
    KADOKA_REQUIRE(second.run.champion_changed);
    KADOKA_REQUIRE(second.champion_after.entries.size() == 3);

    // relabel より前は再利用され、engine は呼ばれ直さない。train から先は新しく実行する
    KADOKA_REQUIRE(record_of(second, opening_generation::StageKind::Mine).reused);
    KADOKA_REQUIRE(record_of(second, opening_generation::StageKind::Relabel).reused);
    KADOKA_REQUIRE(record_of(second, opening_generation::StageKind::Propose).reused);
    KADOKA_REQUIRE(!record_of(second, opening_generation::StageKind::Train).reused);
    KADOKA_REQUIRE(f.probe_a.calls + f.probe_b.calls == calls_after_first);
}

// 同じ store と payloads で完了済みの周を再実行しても二重に登録せず、同じ正式版を返す
void test_rerun_of_completed_cycle_is_idempotent() {
    Fixture f;
    opening_generation::ArtifactStore store;
    CyclePayloadStore payloads;
    const OpeningCycleReport first = run_with(f, store, payloads);
    const int calls = f.probe_a.calls + f.probe_b.calls;

    const OpeningCycleReport again = run_with(f, store, payloads);
    KADOKA_REQUIRE(again.run.decision == "accepted_previously");
    KADOKA_REQUIRE(!again.run.champion_changed);
    KADOKA_REQUIRE(again.run.generation_id == first.run.generation_id);
    KADOKA_REQUIRE(again.champion_after.checksum == first.champion_after.checksum);
    KADOKA_REQUIRE(f.probe_a.calls + f.probe_b.calls == calls);
}

// dry-run は promote を飛ばし、正式版を変えない
void test_dry_run_keeps_champion() {
    Fixture f;
    opening_generation::ArtifactStore store;
    CyclePayloadStore payloads;
    const OpeningCycleReport r = run_with(f, store, payloads, true);
    KADOKA_REQUIRE(r.run.decision == "dry_run");
    KADOKA_REQUIRE(!r.run.champion_changed);
    KADOKA_REQUIRE(r.champion_after.checksum == r.champion_before.checksum);
    KADOKA_REQUIRE(r.payload.eligible_count == 2);
}

// 全 engine が失敗した局面は unresolved として reject され、正式版へ入らない
void test_unresolved_relabel_is_never_promoted() {
    Fixture f;
    f.probe_a.failing_key = "B";
    f.probe_b.failing_key = "B";
    opening_generation::ArtifactStore store;
    CyclePayloadStore payloads;
    const OpeningCycleReport r = run_with(f, store, payloads);

    KADOKA_REQUIRE(r.payload.relabel.unresolved == 1);
    KADOKA_REQUIRE(r.payload.reject_count == 1);
    KADOKA_REQUIRE(r.payload.eligible_count == 1);
    KADOKA_REQUIRE(r.run.decision == "accepted");
    KADOKA_REQUIRE(r.champion_after.entries.count("B") == 0);
    KADOKA_REQUIRE(r.champion_after.entries.count("D") == 1);
}

// engine が空の時は段階に入る前に拒否する
void test_empty_engines_are_rejected() {
    Fixture f;
    f.options.engines.clear();
    opening_generation::ArtifactStore store;
    CyclePayloadStore payloads;
    expect_throw<std::invalid_argument>([&] { run_with(f, store, payloads); });
}

// 正式版の checksum は entries から決まり、entry が変わると変わる
void test_book_checksum_follows_entries() {
    ChampionBook c = initial_champion();
    const std::string before = book_checksum_of(c.entries);
    KADOKA_REQUIRE(before == c.checksum);
    c.entries["B"] = book_proposal::ChampionEntryView{Position{2, 2}, false, "p-b"};
    KADOKA_REQUIRE(book_checksum_of(c.entries) != before);
}

}  // namespace

int main() {
    try {
        test_cycle_extends_book_by_one_safe_step();
        test_gate_failure_keeps_champion();
        test_missing_audit_holds_everything();
        test_missing_trainer_fails_without_promotion();
        test_interrupted_cycle_resumes_from_payloads();
        test_rerun_of_completed_cycle_is_idempotent();
        test_dry_run_keeps_champion();
        test_unresolved_relabel_is_never_promoted();
        test_empty_engines_are_rejected();
        test_book_checksum_follows_entries();
    } catch (const std::exception& ex) {
        std::cerr << "opening_cycle_tests failed: " << ex.what() << '\n';
        return 1;
    }
    std::cout << "opening_cycle_tests passed\n";
    return 0;
}
