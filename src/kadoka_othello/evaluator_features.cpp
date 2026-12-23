#include "kadoka_othello/evaluator_features.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "kadoka_othello/mobility_features.hpp"

namespace kadoka::othello::evalcore::features {

namespace {

/*
{
  "責務": { "clamp_unit": "値を [-1, 1] に丸める（normalized の範囲を保証する）" },
  "引数": { "value": "丸める有限の値" },
  "戻り値": { "double": "[-1, 1] に収めた値" },
  "副作用": "なし"
}
*/
double clamp_unit(double value) {
    return std::clamp(value, -1.0, 1.0);
}

/*
{
  "責務": { "mobility_feature_id": "成分に対応する feature の識別子を返す" },
  "引数": { "component": "成分" },
  "戻り値": { "string": "mobility・potential_mobility・pass_pressure のいずれか" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "component が不明な時" }
}
*/
std::string mobility_feature_id(MobilityComponent component) {
    switch (component) {
        case MobilityComponent::Mobility:
            return "mobility";
        case MobilityComponent::PotentialMobility:
            return "potential_mobility";
        case MobilityComponent::PassPressure:
            return "pass_pressure";
    }
    throw std::invalid_argument("mobility feature: unknown component");
}

/*
{
  "責務": { "MobilityFeature": "mobility_features の計算を 1 成分ずつ IEvalFeature として返す adapter" },
  "フィールド": { "component_": "返す成分" },
  "補足": ["状態を持たない。同じ盤面と視点なら同じ値を返す"]
}
*/
class MobilityFeature final : public IEvalFeature {
public:
    explicit MobilityFeature(MobilityComponent component) : component_(component) {}

    [[nodiscard]] std::string id() const override { return mobility_feature_id(component_); }

    [[nodiscard]] std::uint32_t version() const override { return 1; }

    /*
    {
      "責務": { "MobilityFeature::evaluate": "盤面を side の視点で数え、成分の raw と normalized を返す" },
      "引数": { "context": "評価の文脈（盤面と視点）" },
      "戻り値": { "FeatureValue": "成分の値" },
      "副作用": "なし",
      "エラー": { "std::invalid_argument": "盤面が無い時" }
    }
    */
    [[nodiscard]] FeatureValue evaluate(const EvaluationContext& context) const override {
        if (context.board == nullptr) {
            throw std::invalid_argument("mobility feature: board is null");
        }
        // 手番側の視点で合法手数と潜在 mobility を数える（相手の色は mobility_features 側で扱う）
        const mobility::PositionMobility position = mobility::position_mobility(*context.board, context.side);
        switch (component_) {
            case MobilityComponent::Mobility:
                return FeatureValue{static_cast<double>(position.mobility_diff),
                                    clamp_unit(position.mobility_diff_normalized)};
            case MobilityComponent::PotentialMobility:
                return FeatureValue{static_cast<double>(position.potential_diff),
                                    clamp_unit(position.potential_diff_normalized)};
            case MobilityComponent::PassPressure: {
                // 相手がパスで自分だけ打てる時に +1。逆は -1。raw と normalized は同じ値にする
                const double value = (position.opp_pass_risk ? 1.0 : 0.0) - (position.own_pass_risk ? 1.0 : 0.0);
                return FeatureValue{value, value};
            }
        }
        throw std::invalid_argument("mobility feature: unknown component");
    }

private:
    MobilityComponent component_;
};

}  // namespace

std::shared_ptr<IEvalFeature> make_mobility_feature(MobilityComponent component) {
    return std::make_shared<MobilityFeature>(component);
}

}  // namespace kadoka::othello::evalcore::features
