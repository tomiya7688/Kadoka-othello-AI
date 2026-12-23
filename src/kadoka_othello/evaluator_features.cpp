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

/*
{
  "責務": { "count_frontier": "指定した色の石のうち、8 近傍に空きマスがある石（前線石）の数を数える" },
  "処理": ["盤面の各マスについて、指定色の石なら 8 近傍を見て、空きマスが 1 つでもあれば 1 と数える"],
  "引数": { "board": "数える盤面", "color": "数える石の色（Black または White）" },
  "戻り値": { "size_t": "前線石の数" },
  "副作用": "なし"
}
*/
std::size_t count_frontier(const Board& board, Cell color) {
    std::size_t count = 0;
    const long long size = static_cast<long long>(board.size());
    for (long long r = 0; r < size; ++r) {
        for (long long c = 0; c < size; ++c) {
            const Position position{static_cast<std::size_t>(r), static_cast<std::size_t>(c)};
            if (board.at(position) != color) {
                continue;
            }
            // 8 近傍に空きマスがあれば前線石
            bool touches_empty = false;
            for (long long dr = -1; dr <= 1 && !touches_empty; ++dr) {
                for (long long dc = -1; dc <= 1 && !touches_empty; ++dc) {
                    if (dr == 0 && dc == 0) {
                        continue;
                    }
                    const long long nr = r + dr;
                    const long long nc = c + dc;
                    if (nr < 0 || nc < 0 || nr >= size || nc >= size) {
                        continue;
                    }
                    const Position neighbor{static_cast<std::size_t>(nr), static_cast<std::size_t>(nc)};
                    touches_empty = board.at(neighbor) == Cell::Empty;
                }
            }
            if (touches_empty) {
                ++count;
            }
        }
    }
    return count;
}

/*
{
  "責務": { "frontier_feature_id": "成分に対応する frontier 系 feature の識別子を返す" },
  "引数": { "component": "成分" },
  "戻り値": { "string": "frontier・frontier_ratio・exposure のいずれか" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "component が不明な時" }
}
*/
std::string frontier_feature_id(FrontierComponent component) {
    switch (component) {
        case FrontierComponent::Frontier:
            return "frontier";
        case FrontierComponent::FrontierRatio:
            return "frontier_ratio";
        case FrontierComponent::Exposure:
            return "exposure";
    }
    throw std::invalid_argument("frontier feature: unknown component");
}

/*
{
  "責務": { "FrontierFeature": "前線石の数え方を 1 成分ずつ IEvalFeature として返す adapter" },
  "フィールド": { "component_": "返す成分" },
  "補足": ["状態を持たない。同じ盤面と視点なら同じ値を返す"]
}
*/
class FrontierFeature final : public IEvalFeature {
public:
    explicit FrontierFeature(FrontierComponent component) : component_(component) {}

    [[nodiscard]] std::string id() const override { return frontier_feature_id(component_); }

    [[nodiscard]] std::uint32_t version() const override { return 1; }

    /*
    {
      "責務": { "FrontierFeature::evaluate": "手番側と相手の前線石を数え、成分の raw と normalized を返す" },
      "引数": { "context": "評価の文脈（盤面と視点）" },
      "戻り値": { "FeatureValue": "成分の値（手番側の視点）" },
      "副作用": "なし",
      "エラー": { "std::invalid_argument": "盤面が無い時、または成分が不明な時" }
    }
    */
    [[nodiscard]] FeatureValue evaluate(const EvaluationContext& context) const override {
        if (context.board == nullptr) {
            throw std::invalid_argument("frontier feature: board is null");
        }
        const Board& board = *context.board;
        const Cell own_cell = to_cell(context.side);
        const Cell opp_cell = to_cell(opponent(context.side));
        const double own_frontier = static_cast<double>(count_frontier(board, own_cell));
        const double opp_frontier = static_cast<double>(count_frontier(board, opp_cell));
        const double own_discs = static_cast<double>(board.count(own_cell));
        const double opp_discs = static_cast<double>(board.count(opp_cell));
        const double area = static_cast<double>(board.size() * board.size());
        switch (component_) {
            case FrontierComponent::Frontier: {
                const double raw = opp_frontier - own_frontier;
                return FeatureValue{raw, clamp_unit(raw / area)};
            }
            case FrontierComponent::FrontierRatio: {
                // 石が無い側の割合は 0 とする（0 除算を避ける）
                const double own_ratio = own_discs > 0.0 ? own_frontier / own_discs : 0.0;
                const double opp_ratio = opp_discs > 0.0 ? opp_frontier / opp_discs : 0.0;
                const double value = clamp_unit(opp_ratio - own_ratio);
                return FeatureValue{value, value};
            }
            case FrontierComponent::Exposure:
                return FeatureValue{-own_frontier, clamp_unit(-own_frontier / area)};
        }
        throw std::invalid_argument("frontier feature: unknown component");
    }

private:
    FrontierComponent component_;
};

}  // namespace

std::shared_ptr<IEvalFeature> make_mobility_feature(MobilityComponent component) {
    return std::make_shared<MobilityFeature>(component);
}

std::shared_ptr<IEvalFeature> make_frontier_feature(FrontierComponent component) {
    return std::make_shared<FrontierFeature>(component);
}

}  // namespace kadoka::othello::evalcore::features
