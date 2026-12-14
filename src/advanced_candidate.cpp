#include "kadoka_othello/advanced_candidate.hpp"

#include <stdexcept>

namespace kadoka::othello {

namespace {

// 候補の資源の目安を作る。値は未計測の設計値であり、実測ではない
ModelResourceRequirements declared(std::uint64_t ram_mb,
                                   std::uint64_t vram_mb,
                                   GpuPolicy gpu,
                                   std::uint32_t threads,
                                   std::uint32_t move_ms) {
    ModelResourceRequirements resources;
    resources.ram_mb = ram_mb;
    resources.vram_mb = vram_mb;
    resources.gpu = gpu;
    resources.threads = threads;
    resources.expected_move_ms = move_ms;
    return resources;
}

// 実データと実機が要る完了条件の未完了の記録。次の単位で順に減らす
const std::vector<AdvancedCandidateDefinition> kDefinitions = {
    {
        AdvancedCandidateKind::DeepEvaluate, 343, "advanced.deep-evaluate", "大型盤面評価モデル", "deep_evaluate",
        declared(2048, 1024, GpuPolicy::GpuOptional, 4, 200),
        "同梱の Standard 評価関数",
        {
            "separate model artifact: 学習済みの重みが未生成",
            "resource benchmark: 実機の計測が未実施",
            "standard counterpart comparison: 比較対象の重みが揃うまで未実施",
            "strength/latency result: 対局と計測が未実施",
            "pack install/load: 実際の重みが無いため未実施",
        },
    },
    {
        AdvancedCandidateKind::LargePolicyValue, 344, "advanced.policy-value-large", "large policy/value network", "policy_value_large",
        declared(4096, 2048, GpuPolicy::GpuRecommended, 4, 500),
        "より小さい policy/value network（control）",
        {
            "packageable: 実際の重みの生成が未実施",
            "holdout/League result: holdout と League の対局が未実施",
            "resource limits documented: 実測に基づく上限は未決定",
        },
    },
    {
        AdvancedCandidateKind::LargeHistoryPath, 345, "advanced.history-path-large", "large history/path model", "history_path",
        declared(3072, 1024, GpuPolicy::GpuOptional, 2, 300),
        "同梱の Mine（#79・#128 系の標準 model）",
        {
            "standard Mine control: 比較の対局が未実施",
            "resource benchmark: 実機の計測が未実施",
            "strength evidence: 対局の証拠が未実施",
        },
    },
    {
        AdvancedCandidateKind::HeavyEndgame, 346, "advanced.endgame-heavy", "heavy endgame specialist", "endgame_specialist",
        declared(8192, 0, GpuPolicy::CpuOnly, 4, 2000),
        "標準の終盤読み（厳密読み）",
        {
            "exact/accuracy comparison: 厳密解との比較データが未生成",
            "resource benchmark: 実機の計測が未実施",
            "safe handoff: handoff 閾値の検証が未実施",
            "pack distribution: 実際の pack が無いため未実施",
        },
    },
    {
        AdvancedCandidateKind::HighBudgetMc, 347, "advanced.mc-high-budget", "high-budget parallel MC profile", "",
        declared(1024, 0, GpuPolicy::CpuOnly, 8, 3000),
        "標準 MC（#74・#75・#139 の core）",
        {
            "wall-clock/resource benchmark: 実機の計測が未実施",
            "strength comparison: 標準 MC との対局が未実施",
            "Advanced pack/profile integration: profile の配布経路が未決定",
        },
    },
};

}  // namespace

const std::vector<AdvancedCandidateDefinition>& advanced_candidate_definitions() {
    return kDefinitions;
}

const AdvancedCandidateDefinition& find_advanced_candidate(AdvancedCandidateKind kind) {
    for (const auto& definition : kDefinitions) {
        if (definition.kind == kind) return definition;
    }
    throw std::logic_error("未定義の Advanced candidate です");
}

std::vector<std::string> undeclared_resource_names(const ModelResourceRequirements& resources) {
    std::vector<std::string> names;
    if (!resources.ram_mb) names.emplace_back("ram_mb");
    if (!resources.vram_mb) names.emplace_back("vram_mb");
    if (!resources.gpu) names.emplace_back("gpu");
    if (!resources.threads) names.emplace_back("threads");
    if (!resources.expected_move_ms) names.emplace_back("expected_move_ms");
    return names;
}

void validate_high_budget_mc_profile(const HighBudgetMcProfile& profile, const std::string& standard_profile_id) {
    if (profile.id.empty()) throw std::invalid_argument("MC profile の id が空です");
    // 標準の profile と同じ識別名なら、別の profile として区別できない
    if (profile.id == standard_profile_id) throw std::invalid_argument("MC profile の id が標準 MC と同じです");
    if (profile.standard_core_id.empty()) throw std::invalid_argument("標準 MC の core を指定していません");
    if (profile.time_ms < 1 || profile.playouts < 1 || profile.threads < 1) {
        throw std::invalid_argument("MC profile の時間・playout・並列数は 1 以上にしてください");
    }
}

CandidateRegistration register_advanced_pack(
    ModelPackCatalog& catalog,
    const ModelPackManifest& manifest,
    const std::string& pack_dir,
    const SignatureVerifier& signature) {
    CandidateRegistration result;
    // Standard は重みを持たないので、この門の対象外（Advanced 専用）
    if (manifest.model_class != ModelClass::Advanced) {
        result.reason = "区分が Advanced ではないため、この登録の門では扱いません";
        return result;
    }
    const auto missing = undeclared_resource_names(manifest.resources);
    if (!missing.empty()) {
        result.reason = "資源が未宣言です:";
        for (const auto& name : missing) result.reason += " " + name;
        return result;
    }
    // 成果物（重み）の存在・サイズ・sha256 を確かめる。ここを通らなければ登録しない
    const PackVerifyResult verified = verify_model_pack(manifest, pack_dir, manifest.version, signature);
    if (!verified.ok) {
        result.reason = verified.message;
        result.verify_error = verified.error;
        return result;
    }
    ModelPackRecord record;
    record.manifest = manifest;
    record.installed = true;
    catalog.add(record);
    result.ok = true;
    return result;
}

}  // namespace kadoka::othello
