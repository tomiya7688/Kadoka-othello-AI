#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

#include "kadoka_othello/league.hpp"
#include "kadoka_othello/league_registry.hpp"
#include "kadoka_othello/promotion.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "add_participant": "テスト用の manifest から seed を変えた参加者を作り、Registry へ Standard の役割で登録する（#42）" },
  "引数": {
    "registry": "登録先の League Registry",
    "manifest_path": "テスト用 manifest の場所",
    "seed": "参加者 seed。seed が違えば participant_id も違う"
  },
  "戻り値": "登録した参加者の participant_id"
}
*/
std::string add_participant(
    LeagueRegistry& registry,
    const std::string& manifest_path,
    std::uint64_t seed) {
    LeagueParticipantConfig config;
    config.manifest_path = manifest_path;
    config.board_size = 6;
    config.seed = seed;
    config.config_hash = "promotion-generation-test";

    LeagueRegistryEntry entry;
    entry.participant = load_league_participant(config);
    entry.role = LeagueParticipantRole::Standard;
    std::string participant_id = entry.participant.participant_id;
    registry.register_entry(std::move(entry));
    return participant_id;
}

/*
{
  "責務": { "make_profile": "盤面6だけを使うテスト用の昇格プロファイルを作る（#42）" },
  "戻り値": "profile_id が generation-test-profile の昇格プロファイル"
}
*/
PromotionProfile make_profile() {
    PromotionProfile profile;
    profile.profile_id = "generation-test-profile";
    profile.board_sizes = {6};
    return profile;
}

/*
{
  "責務": { "make_generation": "参加者を1人だけ持つテスト用の世代を作る（#42）" },
  "引数": {
    "generation_id": "世代 ID",
    "participant_id": "世代が持つ参加者 ID"
  },
  "戻り値": "status は既定値（Candidate）の世代"
}
*/
ModelGeneration make_generation(
    const std::string& generation_id,
    const std::string& participant_id) {
    ModelGeneration generation;
    generation.generation_id = generation_id;
    generation.profile_id = "generation-test-profile";
    generation.participant_ids = {participant_id};
    return generation;
}

/*
{
  "責務": { "expect_role": "参加者の League Registry 上の役割が期待どおりであることを確かめる（#42）" },
  "処理": [
    "役割を読み、期待と違えば std::runtime_error にする"
  ],
  "引数": {
    "registry": "確かめる League Registry",
    "participant_id": "役割を見る参加者 ID",
    "expected": "期待する役割",
    "label": "失敗時に出す検査名"
  },
  "エラー": { "std::runtime_error": "役割が期待と違う時、または参加者が無い時" }
}
*/
void expect_role(
    const LeagueRegistry& registry,
    const std::string& participant_id,
    LeagueParticipantRole expected,
    const char* label) {
    const LeagueRegistryEntry* entry = registry.find(participant_id);
    if (entry == nullptr || entry->role != expected) {
        throw std::runtime_error(
            std::string("unexpected League role: ") + label);
    }
}

/*
{
  "責務": { "expect_rejected": "処理が invalid_argument で拒否されることを確かめる（#42）" },
  "引数": {
    "label": "失敗時に出す検査名",
    "action": "拒否されるはずの処理"
  },
  "エラー": { "std::runtime_error": "拒否されなかった時" }
}
*/
template <typename Action>
void expect_rejected(const char* label, Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(std::string("expected rejection: ") + label);
}

/*
{
  "責務": { "test_candidate_sharing_champion_is_rejected": "現行 Champion と同じ participant の Candidate を拒否し、役割と世代の状態を変えないことを確かめる（#42）" },
  "処理": [
    "Champion を登録し、同じ participant の Candidate 登録を拒否されることを確かめる",
    "拒否の後も Champion の役割が維持され、世代数が増えていないことを確かめる",
    "別の participant の Candidate は受理され、Champion の役割が維持されることを確かめる"
  ]
}
*/
void test_candidate_sharing_champion_is_rejected(
    const std::string& manifest_path) {
    LeagueRegistry league;
    const std::string champion_p = add_participant(league, manifest_path, 2001);
    const std::string candidate_p = add_participant(league, manifest_path, 2002);

    ChampionRegistry registry;
    registry.register_profile(make_profile());
    registry.bootstrap_champion(
        make_generation("champion-1", champion_p), league);

    expect_rejected("Candidate sharing Champion", [&] {
        registry.register_candidate(
            make_generation("candidate-shared", champion_p), league);
    });
    expect_role(league, champion_p, LeagueParticipantRole::Champion,
                "Champion kept after rejected Candidate");
    if (registry.generations().size() != 1) {
        throw std::runtime_error("rejected Candidate must not be stored");
    }

    registry.register_candidate(
        make_generation("candidate-1", candidate_p), league);
    expect_role(league, champion_p, LeagueParticipantRole::Champion,
                "Champion kept after valid Candidate");
    expect_role(league, candidate_p, LeagueParticipantRole::Candidate,
                "valid Candidate role");
}

/*
{
  "責務": { "test_candidate_sharing_active_candidate_is_rejected": "active な Candidate と同じ participant の別 Candidate を拒否し、役割を変えないことを確かめる（#42）" },
  "処理": [
    "Champion と1人目の Candidate を登録する",
    "1人目の Candidate と同じ participant の2人目の Candidate が拒否されることを確かめる",
    "拒否の後も1人目の Candidate の役割が維持されることを確かめる"
  ]
}
*/
void test_candidate_sharing_active_candidate_is_rejected(
    const std::string& manifest_path) {
    LeagueRegistry league;
    const std::string champion_p = add_participant(league, manifest_path, 3001);
    const std::string candidate_p = add_participant(league, manifest_path, 3002);

    ChampionRegistry registry;
    registry.register_profile(make_profile());
    registry.bootstrap_champion(
        make_generation("champion-1", champion_p), league);
    registry.register_candidate(
        make_generation("candidate-1", candidate_p), league);

    expect_rejected("Candidate sharing active Candidate", [&] {
        registry.register_candidate(
            make_generation("candidate-2", candidate_p), league);
    });
    expect_role(league, candidate_p, LeagueParticipantRole::Candidate,
                "first Candidate role kept");
}

/*
{
  "責務": { "test_evaluation_rejects_self_pair": "Champion と Candidate が同じ participant の評価を、自己対局になる前に拒否することを確かめる（#42）" },
  "処理": [
    "同じ participant を持つ Champion と Candidate を作り、評価を拒否されることを確かめる",
    "拒否の後も役割が変わっていないことを確かめる"
  ]
}
*/
void test_evaluation_rejects_self_pair(const std::string& manifest_path) {
    LeagueRegistry league;
    const std::string shared_p = add_participant(league, manifest_path, 4001);

    ModelGeneration champion = make_generation("champion-1", shared_p);
    champion.status = ModelGenerationStatus::Champion;
    ModelGeneration candidate = make_generation("candidate-1", shared_p);
    candidate.status = ModelGenerationStatus::Candidate;

    expect_rejected("self-pair evaluation", [&] {
        (void)evaluate_candidate_generation(
            league,
            make_profile(),
            champion,
            candidate,
            PromotionSupplementalMetrics{},
            1,
            LeagueRunOutputs{});
    });
    expect_role(league, shared_p, LeagueParticipantRole::Standard,
                "role unchanged by rejected evaluation");
}

/*
{
  "責務": { "test_roles_follow_generation_status": "世代の状態（Champion・Candidate・Rejected）と League の役割が対応し続けることを確かめる（#42）" },
  "処理": [
    "Champion と Candidate を登録し、役割が Champion と Candidate になることを確かめる",
    "Candidate を棄却し、役割が Standard に戻り、Champion の役割は変わらないことを確かめる"
  ]
}
*/
void test_roles_follow_generation_status(const std::string& manifest_path) {
    LeagueRegistry league;
    const std::string champion_p = add_participant(league, manifest_path, 5001);
    const std::string candidate_p = add_participant(league, manifest_path, 5002);

    ChampionRegistry registry;
    registry.register_profile(make_profile());
    registry.bootstrap_champion(
        make_generation("champion-1", champion_p), league);
    registry.register_candidate(
        make_generation("candidate-1", candidate_p), league);

    PromotionDecision rejected;
    rejected.promoted = false;
    rejected.evaluation.profile_id = "generation-test-profile";
    rejected.evaluation.candidate_generation_id = "candidate-1";
    rejected.evaluation.champion_generation_id = "champion-1";
    registry.apply_decision(rejected, league);

    expect_role(league, candidate_p, LeagueParticipantRole::Standard,
                "rejected Candidate becomes Standard");
    expect_role(league, champion_p, LeagueParticipantRole::Champion,
                "Champion kept after rejection");
    if (registry.find_generation("candidate-1")->status !=
        ModelGenerationStatus::Rejected) {
        throw std::runtime_error("Candidate status must be Rejected");
    }
}

/*
{
  "責務": { "make_passing_evaluation": "現在の閾値（盤面6・20局・勝率0.6・信頼下限0.6）をすべて満たす評価を作る（#41）" },
  "引数": {
    "candidate_id": "Candidate の世代 ID",
    "champion_id": "Champion の世代 ID"
  },
  "戻り値": "閾値を通過する PromotionEvaluation"
}
*/
PromotionEvaluation make_passing_evaluation(
    const std::string& candidate_id,
    const std::string& champion_id) {
    PromotionEvaluation evaluation;
    evaluation.profile_id = "generation-test-profile";
    evaluation.candidate_generation_id = candidate_id;
    evaluation.champion_generation_id = champion_id;
    PromotionBoardMetrics metrics;
    metrics.board_size = 6;
    metrics.games = 20;
    metrics.score_rate = 0.6;
    metrics.confidence_lower_bound = 0.6;
    evaluation.board_metrics.push_back(metrics);
    return evaluation;
}

/*
{
  "責務": { "setup_promotion_fixture": "Champion と再現可能な Candidate を登録し、昇格判定を試せる状態を作る（#41）" },
  "処理": [
    "participant を2人登録する",
    "Champion を bootstrap し、Candidate を登録して再現可能にする"
  ],
  "引数": {
    "manifest_path": "テスト用 manifest の場所",
    "league": "役割を置く League Registry",
    "registry": "世代を置く ChampionRegistry",
    "champion_p": "Champion の participant ID（出力）",
    "candidate_p": "Candidate の participant ID（出力）"
  },
  "副作用": {
    "league": "participant と役割を登録する",
    "registry": "Profile・Champion・Candidate を登録する"
  }
}
*/
void setup_promotion_fixture(
    const std::string& manifest_path,
    LeagueRegistry& league,
    ChampionRegistry& registry,
    std::string& champion_p,
    std::string& candidate_p) {
    champion_p = add_participant(league, manifest_path, 6001);
    candidate_p = add_participant(league, manifest_path, 6002);
    registry.register_profile(make_profile());
    registry.bootstrap_champion(
        make_generation("champion-1", champion_p), league);
    registry.register_candidate(
        make_generation("candidate-1", candidate_p), league);
    registry.find_generation("candidate-1")->reproducibility.reproducible = true;
}

/*
{
  "責務": { "test_crafted_promotion_is_rejected": "閾値未達の Candidate を promoted=true の手書き判定で昇格できないことを確かめる（#41）" },
  "処理": [
    "評価が空（閾値未達）の promoted=true の判定を apply_decision に渡し、拒否されることを確かめる",
    "profile が登録されていない判定も拒否されることを確かめる",
    "拒否の後も Champion・Candidate の状態と役割が変わらないことを確かめる"
  ]
}
*/
void test_crafted_promotion_is_rejected(const std::string& manifest_path) {
    LeagueRegistry league;
    ChampionRegistry registry;
    std::string champion_p;
    std::string candidate_p;
    setup_promotion_fixture(manifest_path, league, registry, champion_p, candidate_p);

    PromotionDecision crafted;
    crafted.promoted = true;
    crafted.evaluation = make_passing_evaluation("candidate-1", "champion-1");
    crafted.evaluation.board_metrics.clear();
    expect_rejected("crafted promoted decision with failing evaluation", [&] {
        registry.apply_decision(crafted, league);
    });

    PromotionDecision unknown_profile = crafted;
    unknown_profile.evaluation.profile_id = "unknown-profile";
    expect_rejected("decision with unknown profile", [&] {
        registry.apply_decision(unknown_profile, league);
    });

    expect_role(league, champion_p, LeagueParticipantRole::Champion,
                "Champion kept after crafted promotion");
    expect_role(league, candidate_p, LeagueParticipantRole::Candidate,
                "Candidate kept after crafted promotion");
    if (registry.find_generation("champion-1")->status !=
            ModelGenerationStatus::Champion ||
        registry.find_generation("candidate-1")->status !=
            ModelGenerationStatus::Candidate) {
        throw std::runtime_error("crafted promotion must not change generation status");
    }
}

/*
{
  "責務": { "test_judged_promotion_applies": "現在の閾値を通過した判定だけで昇格し、旧 Champion が退くことを確かめる（#41）" },
  "処理": [
    "閾値を通過する評価を decide_promotion で判定する",
    "その判定を apply_decision に渡し、昇格して役割と状態が入れ替わることを確かめる",
    "返された判定が promoted であることを確かめる"
  ]
}
*/
void test_judged_promotion_applies(const std::string& manifest_path) {
    LeagueRegistry league;
    ChampionRegistry registry;
    std::string champion_p;
    std::string candidate_p;
    setup_promotion_fixture(manifest_path, league, registry, champion_p, candidate_p);

    const PromotionDecision judged = decide_promotion(
        *registry.find_profile("generation-test-profile"),
        *registry.find_generation("candidate-1"),
        make_passing_evaluation("candidate-1", "champion-1"));
    if (!judged.promoted) {
        throw std::runtime_error("passing evaluation must be judged promoted");
    }

    const PromotionDecision applied = registry.apply_decision(judged, league);
    if (!applied.promoted) {
        throw std::runtime_error("applied decision must report promoted");
    }
    expect_role(league, candidate_p, LeagueParticipantRole::Champion,
                "promoted Candidate becomes Champion");
    expect_role(league, champion_p, LeagueParticipantRole::HallOfFame,
                "former Champion becomes HallOfFame");
    if (registry.find_generation("candidate-1")->status !=
            ModelGenerationStatus::Champion ||
        registry.find_generation("champion-1")->status !=
            ModelGenerationStatus::Retired) {
        throw std::runtime_error("promotion must swap generation statuses");
    }
}

/*
{
  "責務": { "test_promoted_flag_must_match_rejudgment": "promoted の値が現在の閾値による判定と違う時、どちらの向きでも拒否し状態を変えないことを確かめる（#41）" },
  "処理": [
    "閾値を通過する評価で promoted=false の判定を拒否されることを確かめる",
    "閾値未達の評価で promoted=true の判定を拒否されることを確かめる",
    "拒否の後も Champion が維持されることを確かめる"
  ]
}
*/
void test_promoted_flag_must_match_rejudgment(const std::string& manifest_path) {
    LeagueRegistry league;
    ChampionRegistry registry;
    std::string champion_p;
    std::string candidate_p;
    setup_promotion_fixture(manifest_path, league, registry, champion_p, candidate_p);

    PromotionDecision passing_but_rejected;
    passing_but_rejected.promoted = false;
    passing_but_rejected.evaluation = make_passing_evaluation("candidate-1", "champion-1");
    expect_rejected("passing evaluation with promoted=false", [&] {
        registry.apply_decision(passing_but_rejected, league);
    });

    PromotionDecision failing_but_promoted;
    failing_but_promoted.promoted = true;
    failing_but_promoted.evaluation = make_passing_evaluation("candidate-1", "champion-1");
    failing_but_promoted.evaluation.board_metrics[0].games = 5;
    expect_rejected("failing evaluation with promoted=true", [&] {
        registry.apply_decision(failing_but_promoted, league);
    });

    expect_role(league, champion_p, LeagueParticipantRole::Champion,
                "Champion kept after mismatched decisions");
    if (registry.find_generation("champion-1")->status !=
        ModelGenerationStatus::Champion) {
        throw std::runtime_error("Champion status must be kept");
    }
}

/*
{
  "責務": { "test_judgment_uses_current_thresholds": "判定の後で閾値を厳しくしたら、古い promoted=true の判定は現在の Profile で拒否されることを確かめる（#41）" },
  "処理": [
    "閾値を通過する評価で判定を作る",
    "Profile の勝率閾値を現在の判定より厳しくする",
    "古い判定を apply_decision に渡し、拒否されることを確かめる"
  ]
}
*/
void test_judgment_uses_current_thresholds(const std::string& manifest_path) {
    LeagueRegistry league;
    ChampionRegistry registry;
    std::string champion_p;
    std::string candidate_p;
    setup_promotion_fixture(manifest_path, league, registry, champion_p, candidate_p);

    const PromotionDecision judged = decide_promotion(
        *registry.find_profile("generation-test-profile"),
        *registry.find_generation("candidate-1"),
        make_passing_evaluation("candidate-1", "champion-1"));
    registry.find_profile("generation-test-profile")->thresholds.min_score_rate = 0.9;

    expect_rejected("decision judged before thresholds were tightened", [&] {
        registry.apply_decision(judged, league);
    });
    expect_role(league, candidate_p, LeagueParticipantRole::Candidate,
                "Candidate kept when thresholds changed");
}

/*
{
  "責務": { "test_rejection_keeps_reasons": "閾値未達の判定を棄却する時、理由を含む判定を返し、Candidate を Rejected にすることを確かめる（#41）" },
  "処理": [
    "対局数が足りない評価を判定し、棄却の判定（promoted=false・理由あり）になることを確かめる",
    "apply_decision が理由を含む判定を返し、Candidate が Rejected・Champion が維持されることを確かめる"
  ]
}
*/
void test_rejection_keeps_reasons(const std::string& manifest_path) {
    LeagueRegistry league;
    ChampionRegistry registry;
    std::string champion_p;
    std::string candidate_p;
    setup_promotion_fixture(manifest_path, league, registry, champion_p, candidate_p);

    PromotionEvaluation evaluation = make_passing_evaluation("candidate-1", "champion-1");
    evaluation.board_metrics[0].games = 5;
    const PromotionDecision judged = decide_promotion(
        *registry.find_profile("generation-test-profile"),
        *registry.find_generation("candidate-1"),
        evaluation);
    if (judged.promoted || judged.reasons.empty()) {
        throw std::runtime_error("insufficient games must be judged rejected with reasons");
    }

    const PromotionDecision applied = registry.apply_decision(judged, league);
    if (applied.promoted || applied.reasons != judged.reasons) {
        throw std::runtime_error("rejection must return the judged reasons");
    }
    expect_role(league, candidate_p, LeagueParticipantRole::Standard,
                "rejected Candidate becomes Standard");
    expect_role(league, champion_p, LeagueParticipantRole::Champion,
                "Champion kept after rejection");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: kadoka_promotion_generation_tests <manifest.json>\n";
        return 1;
    }
    const std::string manifest_path = argv[1];
    try {
        test_candidate_sharing_champion_is_rejected(manifest_path);
        test_candidate_sharing_active_candidate_is_rejected(manifest_path);
        test_evaluation_rejects_self_pair(manifest_path);
        test_roles_follow_generation_status(manifest_path);
        test_crafted_promotion_is_rejected(manifest_path);
        test_judged_promotion_applies(manifest_path);
        test_promoted_flag_must_match_rejudgment(manifest_path);
        test_judgment_uses_current_thresholds(manifest_path);
        test_rejection_keeps_reasons(manifest_path);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "promotion generation tests: OK\n";
    return 0;
}
