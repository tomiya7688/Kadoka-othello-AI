#include "kadoka_othello/handwritten_evaluator.hpp"

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/evaluator_features.hpp"
#include "kadoka_othello/stable_evaluator.hpp"

namespace kadoka::othello::evalcore::handwritten {

namespace {

/*
{
  "責務": { "WeightRow": "1 つの feature の手書き weight を、終盤・中盤・序盤の 3 点で保持する（表の 1 行）" },
  "フィールド": {
    "id": "feature の識別子",
    "end": "空きマス数 0 の時の weight（終盤）",
    "middle": "盤面面積の半分の時の weight（中盤）",
    "opening": "盤面面積の時の weight（序盤）"
  }
}
*/
struct WeightRow {
    const char* id;
    double end;
    double middle;
    double opening;
};

// 手書きの weight 表。値は人間が理論と局面を見て決めた初期値で、学習によって求めたものではない
const std::vector<WeightRow>& weight_table() {
    static const std::vector<WeightRow> table = {
        // 識別子は昇順に並べる（config の feature の順になる）
        {"corner", 4.0, 3.0, 2.0},
        {"corner_access", 3.0, 2.0, 1.0},
        {"edge", 1.0, 1.0, 0.5},
        {"empty_parity", 1.0, 0.25, 0.0},
        {"exposure", 0.0, 0.5, 1.0},
        {"frontier", 0.0, 0.5, 1.0},
        {"frontier_ratio", 0.0, 0.25, 0.5},
        {"late_disc", 4.0, 1.0, 0.0},
        {"mobility", 0.0, 1.0, 2.0},
        {"pass_pressure", 1.0, 0.5, 0.0},
        {"potential_mobility", 0.0, 0.5, 1.0},
        {"region_parity", 2.0, 0.5, 0.0},
        {"stable", 4.0, 2.0, 1.0},
        {"xc_risk", 1.0, 1.5, 2.0},
    };
    return table;
}

// 手書き interaction の識別子・両端の feature・固定 weight
constexpr const char* kInteractionId = "mobility-x-corner_access";
constexpr const char* kInteractionA = "mobility";
constexpr const char* kInteractionB = "corner_access";
constexpr double kInteractionWeight = 0.25;

// 手書き評価で扱う盤面サイズ（6x6 / 8x8 / 10x10）
const std::vector<std::size_t>& supported_sizes() {
    static const std::vector<std::size_t> sizes = {6, 8, 10};
    return sizes;
}

}  // namespace

/*
{
  "責務": { "handwritten_feature_ids": "手書き評価に含める feature の識別子を昇順で返す" },
  "処理": ["weight_table の識別子を順に返す（表は昇順に並んでいる）"],
  "戻り値": { "vector<string>": "識別子の昇順の一覧（重複なし）" },
  "副作用": "なし"
}
*/
std::vector<std::string> handwritten_feature_ids() {
    std::vector<std::string> ids;
    ids.reserve(weight_table().size());
    for (const WeightRow& row : weight_table()) {
        ids.emplace_back(row.id);
    }
    return ids;
}

/*
{
  "責務": { "build_handwritten_features": "手書き評価の feature 実装を作る（config の feature と同じ識別子・版）" },
  "処理": [
    "mobility・potential_mobility・pass_pressure・frontier・frontier_ratio・exposure の adapter を作る",
    "corner・corner_access・xc_risk・edge の adapter を作る",
    "region_parity・empty_parity・late_disc の adapter を作る",
    "stable は make_stable_feature で作る",
    "識別子の昇順に並べ直して返す"
  ],
  "戻り値": { "vector<shared_ptr<IEvalFeature>>": "handwritten_feature_ids の順の feature 実装（版は全て 1）" },
  "副作用": "なし"
}
*/
std::vector<std::shared_ptr<IEvalFeature>> build_handwritten_features() {
    using namespace features;
    std::vector<std::shared_ptr<IEvalFeature>> out;
    out.push_back(make_corner_edge_feature(CornerEdgeComponent::Corner));
    out.push_back(make_corner_edge_feature(CornerEdgeComponent::CornerAccess));
    out.push_back(make_corner_edge_feature(CornerEdgeComponent::Edge));
    out.push_back(make_tempo_disc_feature(TempoDiscComponent::EmptyParity));
    out.push_back(make_frontier_feature(FrontierComponent::Exposure));
    out.push_back(make_frontier_feature(FrontierComponent::Frontier));
    out.push_back(make_frontier_feature(FrontierComponent::FrontierRatio));
    out.push_back(make_tempo_disc_feature(TempoDiscComponent::LateDisc));
    out.push_back(make_mobility_feature(MobilityComponent::Mobility));
    out.push_back(make_mobility_feature(MobilityComponent::PassPressure));
    out.push_back(make_mobility_feature(MobilityComponent::PotentialMobility));
    out.push_back(make_tempo_disc_feature(TempoDiscComponent::RegionParity));
    out.push_back(make_stable_feature());
    out.push_back(make_corner_edge_feature(CornerEdgeComponent::XcRisk));

    // 識別子の昇順になっているかを確かめる（config の順と一致させるため）
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i]->id() != weight_table()[i].id) {
            throw std::invalid_argument("build_handwritten_features: feature order mismatch: " + out[i]->id());
        }
    }
    return out;
}

/*
{
  "責務": { "build_handwritten_config": "手書き評価の設定（weight schema）を作る。6・8・10 の profile と 1 つの interaction を含む" },
  "処理": [
    "全 feature を版 1・有効で宣言する",
    "盤面サイズごとに knot を空きマス数 0・面積の半分・面積の 3 行にする",
    "各 knot の weight は weight_table の値を使う",
    "interaction（mobility と corner_access の積）を各 profile に置く",
    "validate_evaluator_config で検査して返す"
  ],
  "戻り値": { "EvaluatorConfig": "検査済みの手書き評価の設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "内部の設定が検査に通らない時（通常は起きない）" }
}
*/
EvaluatorConfig build_handwritten_config() {
    EvaluatorConfig config;
    config.schema_version = kEvalCoreSchemaVersion;
    config.evaluator_id = kHandwrittenEvaluatorId;
    config.evaluator_revision = kHandwrittenRevision;
    config.phase_detector = "empties";

    for (const WeightRow& row : weight_table()) {
        config.features.push_back(FeatureSetting{row.id, 1, true});
    }

    for (const std::size_t size : supported_sizes()) {
        const double area = static_cast<double>(size * size);

        BoardProfile profile;
        profile.board_size = size;

        PhaseKnot end;
        end.position = 0.0;
        PhaseKnot middle;
        middle.position = area / 2.0;
        PhaseKnot opening;
        opening.position = area;
        for (const WeightRow& row : weight_table()) {
            end.weights[row.id] = row.end;
            middle.weights[row.id] = row.middle;
            opening.weights[row.id] = row.opening;
        }
        profile.knots = {end, middle, opening};
        profile.interactions = {InteractionSpec{kInteractionId, kInteractionA, kInteractionB, kInteractionWeight}};
        config.profiles.push_back(profile);
    }

    validate_evaluator_config(config);
    return config;
}

/*
{
  "責務": { "make_handwritten_evaluator": "手書き評価の設定と feature 実装から、評価器を作る" },
  "処理": ["build_handwritten_config と build_handwritten_features を渡して Evaluator を構築する"],
  "戻り値": { "shared_ptr<Evaluator>": "構築した評価器" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "設定が不正な時（通常は起きない）" }
}
*/
std::shared_ptr<Evaluator> make_handwritten_evaluator() {
    return std::make_shared<Evaluator>(build_handwritten_config(), build_handwritten_features());
}

}  // namespace kadoka::othello::evalcore::handwritten
