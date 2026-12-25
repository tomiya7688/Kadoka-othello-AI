#include "kadoka_othello/feature_ablation.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board_size.hpp"
#include "kadoka_othello/edge_corner_evaluator.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/empty_region.hpp"
#include "kadoka_othello/mobility_features.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/stable_evaluator.hpp"

namespace kadoka::othello::ablation {

namespace {

using evalcore::BoardProfile;
using evalcore::EvaluationContext;
using evalcore::EvaluatorConfig;
using evalcore::FeatureResult;
using evalcore::FeatureSetting;
using evalcore::FeatureValue;
using evalcore::FunctionFeature;
using evalcore::IEvalFeature;
using evalcore::InteractionResult;
using evalcore::InteractionSpec;
using evalcore::PhaseKnot;
using evalcore::ScoreBreakdown;

// 固定の評価対象 feature の識別子（config と報告で同じ綴りを使う）
constexpr const char* kEdgeCorner = "edge_corner";
constexpr const char* kMobility = "mobility";
constexpr const char* kParity = "parity";
constexpr const char* kStable = "stable";
constexpr const char* kTempoDisc = "tempo_disc";
constexpr const char* kInteraction = "mobility-x-stable";

/*
{
  "責務": { "splitmix64_next": "状態を進めて決定的な 64 bit の乱数を返す（局面生成用）" },
  "引数": { "state": "乱数の状態（更新される）" },
  "戻り値": { "uint64_t": "乱数" },
  "副作用": "state を更新する"
}
*/
std::uint64_t splitmix64_next(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "sample_ply": "局面を取る手数（面積を samples+1 等分した位置）を求める" },
  "引数": { "area": "盤面のマス数", "samples": "1 対局の局面数", "index": "何番目の局面か（0 始まり）" },
  "戻り値": { "size_t": "手数（1 以上・増加する）" },
  "副作用": "なし"
}
*/
std::size_t sample_ply(std::size_t area, std::size_t samples, std::size_t index) {
    return area * (index + 1) / (samples + 1);
}

/*
{
  "責務": { "mobility_feature": "既存の mobility 評価の正規化した着手可能数の差を feature の値にする" },
  "引数": { "context": "評価の文脈" },
  "戻り値": { "FeatureValue": "raw=着手可能数の差、normalized=mobility_diff_normalized（[-1, 1]）" },
  "副作用": "なし"
}
*/
FeatureValue mobility_feature(const EvaluationContext& context) {
    const mobility::PositionMobility value = mobility::position_mobility(*context.board, context.side);
    return FeatureValue{static_cast<double>(value.mobility_diff), value.mobility_diff_normalized};
}

/*
{
  "責務": { "tempo_disc_feature": "石差の成分だけを feature の値にする（tempo 成分は候補手単位のため含めない）" },
  "引数": { "context": "評価の文脈" },
  "戻り値": { "FeatureValue": "raw=手番側の石数 - 相手の石数、normalized=raw/盤面のマス数" },
  "副作用": "なし"
}
*/
FeatureValue tempo_disc_feature(const EvaluationContext& context) {
    const double own = static_cast<double>(context.board->count(to_cell(context.side)));
    const double other = static_cast<double>(context.board->count(to_cell(opponent(context.side))));
    const double area = static_cast<double>(context.board_size * context.board_size);
    return FeatureValue{own - other, (own - other) / area};
}

/*
{
  "責務": { "parity_feature": "空き領域の偶数・奇数の数の差を feature の値にする（手番に依存しない簡易版）" },
  "処理": [
    "empty_region の分解は 8x8 専用のため、8 以外の盤面は raw・normalized とも 0 を返す",
    "領域が無ければ 0",
    "normalized = (偶数領域の数 - 奇数領域の数) / 領域の総数。同じ値を両方の手番視点へ返す"
  ],
  "引数": { "context": "評価の文脈" },
  "戻り値": { "FeatureValue": "raw=偶数領域の数 - 奇数領域の数、normalized=raw/領域の総数（[-1, 1]）" },
  "副作用": "なし"
}
*/
FeatureValue parity_feature(const EvaluationContext& context) {
    if (context.board_size != 8) {
        return FeatureValue{0.0, 0.0};
    }
    const region::EmptyRegionMap map = region::decompose_empty_regions(*context.board);
    const std::size_t odd = region::count_regions_by_parity(map, region::RegionParity::Odd);
    const std::size_t even = region::count_regions_by_parity(map, region::RegionParity::Even);
    const std::size_t total = odd + even;
    if (total == 0) {
        return FeatureValue{0.0, 0.0};
    }
    const double raw = static_cast<double>(even) - static_cast<double>(odd);
    return FeatureValue{raw, raw / static_cast<double>(total)};
}

/*
{
  "責務": { "edge_corner_feature": "隅の所有差を feature の値にする（8x8 専用。他のサイズは 0）" },
  "処理": [
    "classify_edge_square は 8x8 専用のため、8 以外の盤面は raw・normalized とも 0 を返す",
    "隅（Corner）に置かれた石のうち、手番側の数から相手の数を引いた値を raw にする",
    "normalized = raw / 4（隅は 4 つ）"
  ],
  "引数": { "context": "評価の文脈" },
  "戻り値": { "FeatureValue": "raw=隅の所有差、normalized=raw/4" },
  "副作用": "なし"
}
*/
FeatureValue edge_corner_feature(const EvaluationContext& context) {
    if (context.board_size != 8) {
        return FeatureValue{0.0, 0.0};
    }
    const Cell own = to_cell(context.side);
    const Cell other = to_cell(opponent(context.side));
    double diff = 0.0;
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            const Position position{row, col};
            if (edge_corner::classify_edge_square(position) != edge_corner::EdgeCategory::Corner) {
                continue;
            }
            const Cell cell = context.board->at(position);
            if (cell == own) {
                diff += 1.0;
            } else if (cell == other) {
                diff -= 1.0;
            }
        }
    }
    return FeatureValue{diff, diff / 4.0};
}

/*
{
  "責務": { "find_contribution": "内訳から、識別子が一致する feature または interaction の寄与を探す" },
  "処理": ["feature を先に、次に interaction を探す", "見つからなければ 0"],
  "引数": { "breakdown": "探す内訳", "id": "識別子（空なら 0）" },
  "戻り値": { "double": "寄与（見つからなければ 0）" },
  "副作用": "なし"
}
*/
double find_contribution(const ScoreBreakdown& breakdown, const std::string& id) {
    if (id.empty()) {
        return 0.0;
    }
    for (const FeatureResult& feature : breakdown.features) {
        if (feature.id == id) {
            return feature.contribution;
        }
    }
    for (const InteractionResult& interaction : breakdown.interactions) {
        if (interaction.id == id) {
            return interaction.contribution;
        }
    }
    return 0.0;
}

/*
{
  "責務": { "sign_of": "値の符号（正・負・0）を -1・1・0 で返す" },
  "引数": { "value": "値" },
  "戻り値": { "int": "符号" },
  "副作用": "なし"
}
*/
int sign_of(double value) {
    if (value > 0.0) {
        return 1;
    }
    if (value < 0.0) {
        return -1;
    }
    return 0;
}

/*
{
  "責務": { "accumulate_variant": "1 つの設定の評価結果を、baseline との差として盤面サイズ別に集計する" },
  "処理": [
    "局面と手番の組（2 つずつ）ごとに total の差・符号変化・対象の寄与を足す",
    "feature_off の対象の寄与が 0 でなければ例外にする（無効化の検証）"
  ],
  "引数": {
    "variant": "集計する設定",
    "positions": "局面集合（盤面サイズの順に並ぶ）",
    "base": "baseline の内訳（局面と手番の組の順）",
    "results": "この設定の内訳（同じ順）"
  },
  "戻り値": { "VariantImpact": "集計結果（verdict と latency は呼び出し側で設定する）" },
  "副作用": "なし",
  "エラー": { "std::runtime_error": "無効化した feature に寄与が残っていた時" }
}
*/
VariantImpact accumulate_variant(
    const AblationVariant& variant,
    const std::vector<AblationPosition>& positions,
    const std::vector<ScoreBreakdown>& base,
    const std::vector<ScoreBreakdown>& results) {
    VariantImpact impact;
    impact.name = variant.name;
    impact.kind = variant.kind;
    impact.target = variant.target;
    impact.config_hash = variant.config_hash;

    double total_abs = 0.0;
    std::size_t total_count = 0;
    std::size_t total_flips = 0;
    bool any_delta = false;

    for (std::size_t pair = 0; pair < results.size(); ++pair) {
        const std::size_t size = positions[pair / 2].board_size;
        if (impact.per_size.empty() || impact.per_size.back().board_size != size) {
            SizeImpact fresh;
            fresh.board_size = size;
            impact.per_size.push_back(fresh);
        }
        SizeImpact& row = impact.per_size.back();

        const ScoreBreakdown& b = base[pair];
        const ScoreBreakdown& r = results[pair];
        const double delta = r.total - b.total;
        const bool flipped = sign_of(r.total) != sign_of(b.total);
        if (delta != 0.0) {
            any_delta = true;
        }

        row.positions += 1;
        row.mean_abs_delta += std::fabs(delta);
        row.sign_flip_rate += flipped ? 1.0 : 0.0;
        row.mean_abs_target_contribution += std::fabs(find_contribution(b, variant.target));
        const double variant_target = std::fabs(find_contribution(r, variant.target));
        if (variant.kind == "feature_off") {
            for (const FeatureResult& feature : r.features) {
                if (feature.id == variant.target && (feature.enabled || feature.contribution != 0.0)) {
                    throw std::runtime_error("ablation: disabled feature still contributes: " + variant.name);
                }
            }
        }
        if (variant_target > row.max_abs_target_in_variant) {
            row.max_abs_target_in_variant = variant_target;
        }

        total_abs += std::fabs(delta);
        total_flips += flipped ? 1 : 0;
        total_count += 1;
    }

    for (SizeImpact& row : impact.per_size) {
        const double n = static_cast<double>(row.positions);
        row.mean_abs_delta /= n;
        row.sign_flip_rate /= n;
        row.mean_abs_target_contribution /= n;
    }
    if (total_count > 0) {
        impact.mean_abs_delta = total_abs / static_cast<double>(total_count);
        impact.sign_flip_rate = static_cast<double>(total_flips) / static_cast<double>(total_count);
    }

    if (variant.kind == "feature_off" || variant.kind == "interaction_off") {
        impact.verdict = any_delta ? "affects_score" : "no_effect";
    } else {
        impact.verdict = "none";
    }
    return impact;
}

/*
{
  "責務": { "json_escape": "JSON 文字列の中に入れるため、引用符と \\ と制御文字を escape する" },
  "引数": { "text": "escape する文字列" },
  "戻り値": { "string": "escape 後の文字列（前後の引用符は含まない）" },
  "副作用": "なし"
}
*/
std::string json_escape(const std::string& text) {
    std::string out;
    for (const char ch : text) {
        switch (ch) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            default:
                out += ch;
                break;
        }
    }
    return out;
}

/*
{
  "責務": { "format_double": "数値を 17 桁の有効数字で文字列にする（決定的な出力のため）" },
  "引数": { "value": "数値（有限）" },
  "戻り値": { "string": "数値の文字列" },
  "副作用": "なし"
}
*/
std::string format_double(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

/*
{
  "責務": { "size_impact_json": "盤面サイズ別の影響を JSON のオブジェクトにする" },
  "引数": { "row": "盤面サイズ別の影響" },
  "戻り値": { "string": "JSON オブジェクト" },
  "副作用": "なし"
}
*/
std::string size_impact_json(const SizeImpact& row) {
    std::ostringstream out;
    out << "{\"board_size\":" << row.board_size << ",\"positions\":" << row.positions
        << ",\"mean_abs_delta\":" << format_double(row.mean_abs_delta)
        << ",\"sign_flip_rate\":" << format_double(row.sign_flip_rate)
        << ",\"mean_abs_target_contribution\":" << format_double(row.mean_abs_target_contribution)
        << ",\"max_abs_target_in_variant\":" << format_double(row.max_abs_target_in_variant) << "}";
    return out.str();
}

}  // namespace

std::vector<std::shared_ptr<IEvalFeature>> build_handcrafted_features() {
    std::vector<std::shared_ptr<IEvalFeature>> features;
    features.push_back(std::make_shared<FunctionFeature>(kEdgeCorner, 1, edge_corner_feature));
    features.push_back(std::make_shared<FunctionFeature>(kMobility, 1, mobility_feature));
    features.push_back(std::make_shared<FunctionFeature>(kParity, 1, parity_feature));
    features.push_back(evalcore::make_stable_feature());
    features.push_back(std::make_shared<FunctionFeature>(kTempoDisc, 1, tempo_disc_feature));
    return features;
}

EvaluatorConfig build_handcrafted_baseline_config() {
    EvaluatorConfig config;
    config.evaluator_id = "handcrafted_baseline";
    config.evaluator_revision = 1;
    config.features = {
        FeatureSetting{kEdgeCorner, 1, true},
        FeatureSetting{kMobility, 1, true},
        FeatureSetting{kParity, 1, true},
        FeatureSetting{kStable, 1, true},
        FeatureSetting{kTempoDisc, 1, true},
    };

    // 手書きの固定 weight（終盤 0・中盤・序盤の面積）。値の妥当性は採否の判断材料であり、ここでは決めない
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        const double area = static_cast<double>(size * size);
        BoardProfile profile;
        profile.board_size = size;

        PhaseKnot end;
        end.position = 0.0;
        end.weights = {{kEdgeCorner, 1.0}, {kMobility, 0.0}, {kParity, 1.0}, {kStable, 2.0}, {kTempoDisc, 2.0}};

        PhaseKnot middle;
        middle.position = area / 2.0;
        middle.weights = {{kEdgeCorner, 0.5}, {kMobility, 1.0}, {kParity, 0.5}, {kStable, 1.0}, {kTempoDisc, 0.5}};

        PhaseKnot opening;
        opening.position = area;
        opening.weights = {{kEdgeCorner, 0.5}, {kMobility, 2.0}, {kParity, 0.0}, {kStable, 0.5}, {kTempoDisc, 0.0}};

        profile.knots = {end, middle, opening};
        profile.interactions = {InteractionSpec{kInteraction, kMobility, kStable, 0.25}};
        config.profiles.push_back(profile);
    }
    evalcore::validate_evaluator_config(config);
    return config;
}

std::vector<AblationVariant> build_ablation_variants(const EvaluatorConfig& baseline, bool include_feature_only) {
    evalcore::validate_evaluator_config(baseline);
    std::vector<AblationVariant> variants;

    // 設定を 1 つ追加する。hash は正規形から求め、保存できる形にする
    const auto add = [&variants](std::string name, std::string kind, std::string target, EvaluatorConfig config) {
        evalcore::validate_evaluator_config(config);
        AblationVariant variant;
        variant.name = std::move(name);
        variant.kind = std::move(kind);
        variant.target = std::move(target);
        variant.config = std::move(config);
        variant.config_hash = evalcore::evaluator_config_hash(variant.config);
        variants.push_back(std::move(variant));
    };

    add("baseline", "baseline", "", baseline);

    for (const FeatureSetting& feature : baseline.features) {
        EvaluatorConfig config = baseline;
        for (FeatureSetting& setting : config.features) {
            if (setting.id == feature.id) {
                setting.enabled = false;
            }
        }
        add("feature_off:" + feature.id, "feature_off", feature.id, config);
    }

    // interaction は盤面サイズ別の profile に並ぶ。全 profile から同じ識別子を取り除く
    std::vector<std::string> interaction_ids;
    for (const BoardProfile& profile : baseline.profiles) {
        for (const InteractionSpec& interaction : profile.interactions) {
            bool seen = false;
            for (const std::string& id : interaction_ids) {
                seen = seen || id == interaction.id;
            }
            if (!seen) {
                interaction_ids.push_back(interaction.id);
            }
        }
    }
    for (const std::string& id : interaction_ids) {
        EvaluatorConfig config = baseline;
        for (BoardProfile& profile : config.profiles) {
            std::vector<InteractionSpec> kept;
            for (const InteractionSpec& interaction : profile.interactions) {
                if (interaction.id != id) {
                    kept.push_back(interaction);
                }
            }
            profile.interactions = kept;
        }
        add("interaction_off:" + id, "interaction_off", id, config);
    }

    if (include_feature_only) {
        for (const FeatureSetting& feature : baseline.features) {
            EvaluatorConfig config = baseline;
            for (FeatureSetting& setting : config.features) {
                setting.enabled = setting.id == feature.id;
            }
            for (BoardProfile& profile : config.profiles) {
                profile.interactions.clear();
            }
            add("feature_only:" + feature.id, "feature_only", feature.id, config);
        }
    }
    return variants;
}

void validate_ablation_options(const AblationOptions& options) {
    if (options.board_sizes.empty()) {
        throw std::invalid_argument("ablation: board_sizes must not be empty");
    }
    for (std::size_t i = 0; i < options.board_sizes.size(); ++i) {
        const std::size_t size = options.board_sizes[i];
        if (size < kBoardSizeMin || size > kBoardSizeMax || size % 2 != 0) {
            throw std::invalid_argument("ablation: board size must be even and within the supported range");
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (options.board_sizes[j] == size) {
                throw std::invalid_argument("ablation: board_sizes must be unique");
            }
        }
    }
    if (options.games_per_size < 1) {
        throw std::invalid_argument("ablation: games_per_size must be >= 1");
    }
    if (options.samples_per_game < 1 || options.samples_per_game > 8) {
        throw std::invalid_argument("ablation: samples_per_game must be within 1..8");
    }
}

std::vector<AblationPosition> build_ablation_positions(const AblationOptions& options) {
    validate_ablation_options(options);
    std::vector<AblationPosition> positions;
    for (const std::size_t size : options.board_sizes) {
        const std::size_t area = size * size;
        for (std::size_t game = 0; game < options.games_per_size; ++game) {
            // seed・盤面サイズ・対局番号から乱数の状態を決める（同じ条件なら同じ対局）
            std::uint64_t state = options.seed ^ (static_cast<std::uint64_t>(size) << 32) ^
                                  (static_cast<std::uint64_t>(game) * 0x9E3779B97F4A7C15ULL);
            Board board(size);
            Player side = Player::Black;
            std::size_t ply = 0;
            std::size_t next = 0;
            while (next < options.samples_per_game) {
                if (ply == sample_ply(area, options.samples_per_game, next)) {
                    positions.push_back(AblationPosition{size, ply, board});
                    ++next;
                    continue;
                }
                const std::vector<Position> moves = rules::legal_moves(board, side);
                if (moves.empty()) {
                    // 着手できない側は手番を渡す。両者とも着手できなければ対局を終える
                    if (!rules::has_legal_move(board, opponent(side))) {
                        break;
                    }
                    side = opponent(side);
                    continue;
                }
                const Position move = moves[splitmix64_next(state) % moves.size()];
                rules::apply_move(board, move, side);
                side = opponent(side);
                ++ply;
            }
        }
    }
    return positions;
}

AblationReport run_ablation(
    const AblationOptions& options,
    const EvaluatorConfig& baseline,
    const std::vector<std::shared_ptr<IEvalFeature>>& features) {
    validate_ablation_options(options);
    const std::vector<AblationVariant> variants = build_ablation_variants(baseline, options.include_feature_only);
    const std::vector<AblationPosition> positions = build_ablation_positions(options);
    const std::array<Player, 2> sides{Player::Black, Player::White};

    std::vector<std::unique_ptr<evalcore::Evaluator>> evaluators;
    evaluators.reserve(variants.size());
    for (const AblationVariant& variant : variants) {
        evaluators.push_back(std::make_unique<evalcore::Evaluator>(variant.config, features));
    }

    AblationReport report;
    report.evaluator_version = evaluators.front()->version();
    report.baseline_config_hash = variants.front().config_hash;
    report.options = options;
    report.position_count = positions.size();

    const std::size_t pair_count = positions.size() * sides.size();
    std::vector<ScoreBreakdown> base;
    for (std::size_t vi = 0; vi < variants.size(); ++vi) {
        std::vector<ScoreBreakdown> results;
        results.reserve(pair_count);
        const auto started = std::chrono::steady_clock::now();
        for (const AblationPosition& position : positions) {
            for (const Player side : sides) {
                results.push_back(evaluators[vi]->evaluate(position.board, side));
            }
        }
        const auto elapsed = std::chrono::steady_clock::now() - started;

        for (const ScoreBreakdown& breakdown : results) {
            if (!evalcore::breakdown_total_matches(breakdown)) {
                throw std::runtime_error("ablation: breakdown total does not match components: " + variants[vi].name);
            }
        }
        if (vi == 0) {
            base = results;
        }

        VariantImpact impact = accumulate_variant(variants[vi], positions, base, results);
        const double micros = std::chrono::duration<double, std::micro>(elapsed).count();
        impact.latency_us_per_eval = pair_count == 0 ? 0.0 : micros / static_cast<double>(pair_count);
        report.variants.push_back(std::move(impact));
    }
    apply_evidence_thresholds(report, EvidenceThresholds{});
    return report;
}

AblationReport run_handcrafted_ablation(const AblationOptions& options) {
    return run_ablation(options, build_handcrafted_baseline_config(), build_handcrafted_features());
}

namespace {

/*
{
  "責務": { "check_evidence_thresholds": "採否の根拠の閾値が使える値か検査する" },
  "処理": [
    "min_mean_abs_delta は 0 より大きく有限であること",
    "min_sign_flip_rate は 0 より大きく 1 以下であること"
  ],
  "引数": { "thresholds": "検査する閾値" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "どちらかが範囲外の時" }
}
*/
void check_evidence_thresholds(const EvidenceThresholds& thresholds) {
    // 閾値は 0 より大きく有限であること。0 以下や NaN では、効果が無い設定まで区分が崩れるため拒否する
    if (!std::isfinite(thresholds.min_mean_abs_delta) || thresholds.min_mean_abs_delta <= 0.0) {
        throw std::invalid_argument("min_mean_abs_delta は 0 より大きく有限である必要がある");
    }
    if (!std::isfinite(thresholds.min_sign_flip_rate) || thresholds.min_sign_flip_rate <= 0.0 ||
        thresholds.min_sign_flip_rate > 1.0) {
        throw std::invalid_argument("min_sign_flip_rate は 0 より大きく 1 以下である必要がある");
    }
}

}  // namespace

void apply_evidence_thresholds(AblationReport& report, const EvidenceThresholds& thresholds) {
    check_evidence_thresholds(thresholds);
    report.thresholds = thresholds;
    for (VariantImpact& impact : report.variants) {
        // 区分は採否ではない。baseline と feature_only には根拠の区分を付けない
        if (impact.kind != "feature_off" && impact.kind != "interaction_off") {
            impact.evidence = "none";
            continue;
        }
        const bool material = impact.mean_abs_delta >= thresholds.min_mean_abs_delta ||
                              impact.sign_flip_rate >= thresholds.min_sign_flip_rate;
        impact.evidence = material ? "material" : "negligible";
    }
}

std::string ablation_report_to_markdown(const AblationReport& report) {
    std::ostringstream out;
    out << "# handcrafted feature ablation 要約\n\n";
    out << "- schema: " << report.schema_version << "\n";
    out << "- 評価器: " << report.evaluator_version << "\n";
    out << "- baseline hash: `" << report.baseline_config_hash << "`\n";
    out << "- 条件: 盤面サイズ ";
    for (std::size_t i = 0; i < report.options.board_sizes.size(); ++i) {
        out << (i == 0 ? "" : ",") << report.options.board_sizes[i];
    }
    out << "、seed " << report.options.seed << "、対局 " << report.options.games_per_size << "/サイズ、局面 "
        << report.options.samples_per_game << "/対局、feature_only "
        << (report.options.include_feature_only ? "あり" : "なし") << "\n";
    out << "- 局面数（盤面サイズ合計）: " << report.position_count << "\n";
    out << "- 閾値: min_mean_abs_delta " << format_double(report.thresholds.min_mean_abs_delta)
        << "、min_sign_flip_rate " << format_double(report.thresholds.min_sign_flip_rate) << "\n\n";
    out << "| 設定 | 種類 | 対象 | config hash | mean abs delta（全体） |";
    for (const std::size_t size : report.options.board_sizes) {
        out << " mean abs delta（" << size << "） |";
    }
    out << " 符号変化率 | verdict | evidence |\n";
    out << "| --- | --- | --- | --- | ---: |";
    for (std::size_t i = 0; i < report.options.board_sizes.size(); ++i) {
        out << " ---: |";
    }
    out << " ---: | --- | --- |\n";
    for (const VariantImpact& impact : report.variants) {
        out << "| " << impact.name << " | " << impact.kind << " | " << impact.target << " | `" << impact.config_hash
            << "` | " << format_double(impact.mean_abs_delta);
        for (const SizeImpact& row : impact.per_size) {
            out << " | " << format_double(row.mean_abs_delta);
        }
        out << " | " << format_double(impact.sign_flip_rate) << " | " << impact.verdict << " | " << impact.evidence
            << " |\n";
    }
    out << "\n> evidence は閾値に対する根拠の区分であり、採否ではない。残す・外す・weight を変えるかは人が決める。\n";
    return out.str();
}

std::string ablation_report_to_json(const AblationReport& report, bool include_timing) {
    std::ostringstream out;
    out << "{\"schema_version\":" << report.schema_version << ",\"evaluator_version\":\""
        << json_escape(report.evaluator_version) << "\",\"baseline_config_hash\":\""
        << json_escape(report.baseline_config_hash) << "\",\"options\":{\"board_sizes\":[";
    for (std::size_t i = 0; i < report.options.board_sizes.size(); ++i) {
        out << (i == 0 ? "" : ",") << report.options.board_sizes[i];
    }
    out << "],\"seed\":" << report.options.seed << ",\"games_per_size\":" << report.options.games_per_size
        << ",\"samples_per_game\":" << report.options.samples_per_game << ",\"include_feature_only\":"
        << (report.options.include_feature_only ? "true" : "false") << "},\"position_count\":"
        << report.position_count << ",\"thresholds\":{\"min_mean_abs_delta\":"
        << format_double(report.thresholds.min_mean_abs_delta) << ",\"min_sign_flip_rate\":"
        << format_double(report.thresholds.min_sign_flip_rate) << "},\"variants\":[";
    for (std::size_t vi = 0; vi < report.variants.size(); ++vi) {
        const VariantImpact& impact = report.variants[vi];
        out << (vi == 0 ? "" : ",") << "{\"name\":\"" << json_escape(impact.name) << "\",\"kind\":\""
            << json_escape(impact.kind) << "\",\"target\":\"" << json_escape(impact.target)
            << "\",\"config_hash\":\"" << json_escape(impact.config_hash) << "\",\"mean_abs_delta\":"
            << format_double(impact.mean_abs_delta) << ",\"sign_flip_rate\":"
            << format_double(impact.sign_flip_rate) << ",\"verdict\":\"" << json_escape(impact.verdict)
            << "\",\"evidence\":\"" << json_escape(impact.evidence) << "\",\"per_size\":[";
        for (std::size_t i = 0; i < impact.per_size.size(); ++i) {
            out << (i == 0 ? "" : ",") << size_impact_json(impact.per_size[i]);
        }
        out << "]";
        if (include_timing) {
            out << ",\"latency_us_per_eval\":" << format_double(impact.latency_us_per_eval);
        }
        out << "}";
    }
    out << "]}";
    return out.str();
}

std::string ablation_report_to_text(const AblationReport& report) {
    std::ostringstream out;
    out << "handcrafted feature ablation (schema " << report.schema_version << ")\n";
    out << "baseline hash: " << report.baseline_config_hash << "\n";
    out << "positions: " << report.position_count << " (seed " << report.options.seed << ")\n\n";
    char line[256];
    std::snprintf(line, sizeof(line), "%-34s %-16s %12s %10s  %s\n", "variant", "kind", "mean|delta|", "flip", "verdict");
    out << line;
    for (const VariantImpact& impact : report.variants) {
        std::snprintf(
            line,
            sizeof(line),
            "%-34s %-16s %12.6f %9.4f%%  %s\n",
            impact.name.c_str(),
            impact.kind.c_str(),
            impact.mean_abs_delta,
            impact.sign_flip_rate * 100.0,
            impact.verdict.c_str());
        out << line;
    }
    return out.str();
}

namespace {

/*
{
  "責務": { "json_bool_of": "JSON の値を真偽値として読む（真偽値でなければ拒否する）" },
  "引数": { "value": "読む値", "what": "エラー表示用の項目名" },
  "戻り値": { "bool": "読んだ真偽値" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "真偽値でない時" }
}
*/
bool json_bool_of(const JsonValue& value, const std::string& what) {
    if (value.kind != JsonValue::Kind::Bool) {
        throw std::invalid_argument(what + " が真偽値ではない");
    }
    return value.boolean;
}

/*
{
  "責務": { "json_size_list_of": "JSON の配列を盤面サイズ（0 以上の整数）の一覧として読む" },
  "引数": { "value": "読む配列", "what": "エラー表示用の項目名" },
  "戻り値": { "vector<size_t>": "読んだ一覧" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "配列でない・要素が整数でない時" }
}
*/
std::vector<std::size_t> json_size_list_of(const JsonValue& value, const std::string& what) {
    std::vector<std::size_t> sizes;
    for (const JsonValue& item : json_array_of(value, what)) {
        sizes.push_back(static_cast<std::size_t>(json_uint64(item, what + " の要素")));
    }
    return sizes;
}

/*
{
  "責務": { "near_value": "2 つの数値が許容以内で等しいかを確かめる（NaN は一致しない）" },
  "引数": { "a": "数値", "b": "数値", "tolerance": "許容する差の絶対値" },
  "戻り値": { "bool": "許容以内なら true" },
  "副作用": "なし"
}
*/
bool near_value(double a, double b, double tolerance) {
    return std::fabs(a - b) <= tolerance;
}

}  // namespace

/*
{
  "責務": { "parse_ablation_snapshot": "保存された ablation の JSON（report の JSON）を読み、比較に使う値の AblationSnapshot にする" },
  "処理": [
    "parse_json_strict で厳密に読む",
    "schema_version が kAblationSchemaVersion と違えば拒否する",
    "必要なキーの欠落・型の違いは json_member・json_*_of の例外として拒否する"
  ],
  "引数": { "json_text": "保存された JSON の文字列" },
  "戻り値": { "AblationSnapshot": "読んだ値" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "JSON として不正、キーの欠落、型の違い、schema_version の不一致の時" }
}
*/
AblationSnapshot parse_ablation_snapshot(std::string_view json_text) {
    const JsonValue root = parse_json_strict(json_text);
    AblationSnapshot snapshot;
    snapshot.schema_version = static_cast<std::uint32_t>(json_uint64(json_member(root, "schema_version"), "schema_version"));
    if (snapshot.schema_version != kAblationSchemaVersion) {
        throw std::invalid_argument("固定 baseline の schema_version が対応外: " + std::to_string(snapshot.schema_version));
    }
    snapshot.evaluator_version = json_string_of(json_member(root, "evaluator_version"), "evaluator_version");
    snapshot.baseline_config_hash = json_string_of(json_member(root, "baseline_config_hash"), "baseline_config_hash");

    const JsonValue& options = json_object_of(json_member(root, "options"), "options");
    snapshot.options.board_sizes = json_size_list_of(json_member(options, "board_sizes"), "board_sizes");
    snapshot.options.seed = json_uint64(json_member(options, "seed"), "seed");
    snapshot.options.games_per_size = static_cast<std::size_t>(json_uint64(json_member(options, "games_per_size"), "games_per_size"));
    snapshot.options.samples_per_game = static_cast<std::size_t>(json_uint64(json_member(options, "samples_per_game"), "samples_per_game"));
    snapshot.options.include_feature_only = json_bool_of(json_member(options, "include_feature_only"), "include_feature_only");
    snapshot.position_count = static_cast<std::size_t>(json_uint64(json_member(root, "position_count"), "position_count"));

    const JsonValue& thresholds = json_object_of(json_member(root, "thresholds"), "thresholds");
    snapshot.thresholds.min_mean_abs_delta = json_number_of(json_member(thresholds, "min_mean_abs_delta"), "min_mean_abs_delta");
    snapshot.thresholds.min_sign_flip_rate = json_number_of(json_member(thresholds, "min_sign_flip_rate"), "min_sign_flip_rate");

    for (const JsonValue& item : json_array_of(json_member(root, "variants"), "variants")) {
        AblationSnapshotVariant variant;
        variant.name = json_string_of(json_member(item, "name"), "variants.name");
        variant.kind = json_string_of(json_member(item, "kind"), "variants.kind");
        variant.target = json_string_of(json_member(item, "target"), "variants.target");
        variant.config_hash = json_string_of(json_member(item, "config_hash"), "variants.config_hash");
        variant.mean_abs_delta = json_number_of(json_member(item, "mean_abs_delta"), "variants.mean_abs_delta");
        variant.sign_flip_rate = json_number_of(json_member(item, "sign_flip_rate"), "variants.sign_flip_rate");
        variant.verdict = json_string_of(json_member(item, "verdict"), "variants.verdict");
        variant.evidence = json_string_of(json_member(item, "evidence"), "variants.evidence");
        for (const JsonValue& size : json_array_of(json_member(item, "per_size"), "variants.per_size")) {
            AblationSnapshotSize row;
            row.board_size = static_cast<std::size_t>(json_uint64(json_member(size, "board_size"), "per_size.board_size"));
            row.mean_abs_delta = json_number_of(json_member(size, "mean_abs_delta"), "per_size.mean_abs_delta");
            row.sign_flip_rate = json_number_of(json_member(size, "sign_flip_rate"), "per_size.sign_flip_rate");
            variant.per_size.push_back(row);
        }
        snapshot.variants.push_back(std::move(variant));
    }
    return snapshot;
}

/*
{
  "責務": { "compare_ablation_to_snapshot": "今回の report を固定 baseline と比べ、一致しない項目を列挙する（決定的）" },
  "処理": [
    "全体の項目（schema・評価器の版・baseline の hash・条件・局面数・閾値）を比べる。数値は tolerance 以内なら一致",
    "設定の数と並びを確かめ、名前・種類・対象・hash・判定・根拠の区分は完全一致で比べる",
    "設定ごとの平均の絶対差・符号変化の割合・盤面サイズ別の値は tolerance 以内で比べる",
    "一致しない項目は differences に 1 件ずつ書き、途中で止めない"
  ],
  "引数": {
    "report": "今回の ablation の結果",
    "snapshot": "固定 baseline",
    "tolerance": "数値の差の許容（0 以上・有限）"
  },
  "戻り値": { "AblationComparison": "比較の結果" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "tolerance が負または有限でない時" }
}
*/
AblationComparison compare_ablation_to_snapshot(
    const AblationReport& report,
    const AblationSnapshot& snapshot,
    double tolerance) {
    if (!std::isfinite(tolerance) || tolerance < 0.0) {
        throw std::invalid_argument("tolerance は 0 以上の有限な値である必要がある");
    }
    AblationComparison result;
    const auto mismatch = [&result](const std::string& text) {
        result.matches = false;
        result.differences.push_back(text);
    };

    if (report.schema_version != snapshot.schema_version) {
        mismatch("schema_version が違う");
    }
    if (report.evaluator_version != snapshot.evaluator_version) {
        mismatch("evaluator_version: 基準 " + snapshot.evaluator_version + " / 今回 " + report.evaluator_version);
    }
    if (report.baseline_config_hash != snapshot.baseline_config_hash) {
        mismatch("baseline_config_hash: 基準 " + snapshot.baseline_config_hash + " / 今回 " + report.baseline_config_hash);
    }
    if (report.options.board_sizes != snapshot.options.board_sizes) {
        mismatch("options.board_sizes が違う");
    }
    if (report.options.seed != snapshot.options.seed) {
        mismatch("options.seed が違う");
    }
    if (report.options.games_per_size != snapshot.options.games_per_size) {
        mismatch("options.games_per_size が違う");
    }
    if (report.options.samples_per_game != snapshot.options.samples_per_game) {
        mismatch("options.samples_per_game が違う");
    }
    if (report.options.include_feature_only != snapshot.options.include_feature_only) {
        mismatch("options.include_feature_only が違う");
    }
    if (report.position_count != snapshot.position_count) {
        mismatch("position_count: 基準 " + std::to_string(snapshot.position_count) + " / 今回 " + std::to_string(report.position_count));
    }
    if (!near_value(report.thresholds.min_mean_abs_delta, snapshot.thresholds.min_mean_abs_delta, tolerance) ||
        !near_value(report.thresholds.min_sign_flip_rate, snapshot.thresholds.min_sign_flip_rate, tolerance)) {
        mismatch("thresholds が違う");
    }

    if (report.variants.size() != snapshot.variants.size()) {
        mismatch("設定の数が違う: 基準 " + std::to_string(snapshot.variants.size()) + " / 今回 " +
                 std::to_string(report.variants.size()));
        return result;
    }
    for (std::size_t vi = 0; vi < report.variants.size(); ++vi) {
        const VariantImpact& now = report.variants[vi];
        const AblationSnapshotVariant& base = snapshot.variants[vi];
        const std::string label = "variants[" + std::to_string(vi) + "] " + base.name;
        if (now.name != base.name) {
            mismatch(label + ": 設定の名前が違う（今回 " + now.name + "）");
            continue;
        }
        if (now.kind != base.kind || now.target != base.target || now.config_hash != base.config_hash) {
            mismatch(label + ": 種類・対象・設定 hash のどれかが違う");
        }
        if (now.verdict != base.verdict) {
            mismatch(label + ": verdict が違う（基準 " + base.verdict + " / 今回 " + now.verdict + "）");
        }
        if (now.evidence != base.evidence) {
            mismatch(label + ": evidence が違う（基準 " + base.evidence + " / 今回 " + now.evidence + "）");
        }
        if (!near_value(now.mean_abs_delta, base.mean_abs_delta, tolerance)) {
            mismatch(label + ": mean_abs_delta が違う（基準 " + format_double(base.mean_abs_delta) + " / 今回 " +
                     format_double(now.mean_abs_delta) + "）");
        }
        if (!near_value(now.sign_flip_rate, base.sign_flip_rate, tolerance)) {
            mismatch(label + ": sign_flip_rate が違う（基準 " + format_double(base.sign_flip_rate) + " / 今回 " +
                     format_double(now.sign_flip_rate) + "）");
        }
        if (now.per_size.size() != base.per_size.size()) {
            mismatch(label + ": 盤面サイズの数が違う");
            continue;
        }
        for (std::size_t si = 0; si < now.per_size.size(); ++si) {
            const SizeImpact& size_now = now.per_size[si];
            const AblationSnapshotSize& size_base = base.per_size[si];
            if (size_now.board_size != size_base.board_size) {
                mismatch(label + ": 盤面サイズの並びが違う");
                break;
            }
            if (!near_value(size_now.mean_abs_delta, size_base.mean_abs_delta, tolerance) ||
                !near_value(size_now.sign_flip_rate, size_base.sign_flip_rate, tolerance)) {
                mismatch(label + ": 盤面サイズ " + std::to_string(size_now.board_size) + " の値が違う");
            }
        }
    }
    return result;
}

namespace {

/*
{
  "責務": { "parse_cli_number": "CLI の数値の引数を double にする（全ての文字が数値として読めること）" },
  "引数": { "key": "引数の名前（エラー表示用）", "text": "引数の値" },
  "戻り値": { "double": "読めた値" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "数値として読めない時" }
}
*/
double parse_cli_number(const std::string& key, const std::string& text) {
    std::size_t consumed = 0;
    double value = 0.0;
    try {
        value = std::stod(text, &consumed);
    } catch (const std::exception&) {
        throw std::invalid_argument(key + " の値が数値ではない: " + text);
    }
    if (consumed != text.size()) {
        throw std::invalid_argument(key + " の値が数値ではない: " + text);
    }
    return value;
}

/*
{
  "責務": { "write_text_file": "文字列をファイルへ書く（失敗を err に説明する）" },
  "処理": ["バイナリで開いて書き、閉じた後に状態を確かめる"],
  "引数": { "path": "出力先", "text": "書く内容", "err": "失敗の説明の出力先" },
  "戻り値": { "bool": "書けたら true" },
  "副作用": "ファイルを作る。失敗時は err に書く"
}
*/
bool write_text_file(const std::string& path, const std::string& text, std::ostream& err) {
    std::ofstream file(path, std::ios::binary);
    file << text;
    file.close();
    if (!file) {
        err << "出力に失敗: " << path << "\n";
        return false;
    }
    return true;
}

}  // namespace

AblationCliOptions parse_ablation_cli_args(const std::vector<std::string>& args) {
    AblationCliOptions options;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& key = args[i];
        if (key == "--with-feature-only") {
            options.include_feature_only = true;
            continue;
        }
        const bool takes_value = key == "--out" || key == "--summary" || key == "--min-mean-abs-delta" ||
                                 key == "--min-sign-flip-rate" || key == "--compare" || key == "--tolerance";
        if (!takes_value) {
            throw std::invalid_argument("未知の引数: " + key);
        }
        if (i + 1 >= args.size() || args[i + 1].empty()) {
            throw std::invalid_argument(key + " の値が無い");
        }
        const std::string& value = args[++i];
        if (key == "--out") {
            options.json_path = value;
        } else if (key == "--summary") {
            options.markdown_path = value;
        } else if (key == "--compare") {
            options.compare_path = value;
        } else if (key == "--tolerance") {
            options.tolerance = parse_cli_number(key, value);
            if (!std::isfinite(options.tolerance) || options.tolerance < 0.0) {
                throw std::invalid_argument("--tolerance は 0 以上の有限な値である必要がある");
            }
        } else if (key == "--min-mean-abs-delta") {
            options.thresholds.min_mean_abs_delta = parse_cli_number(key, value);
        } else {
            options.thresholds.min_sign_flip_rate = parse_cli_number(key, value);
        }
    }
    check_evidence_thresholds(options.thresholds);
    return options;
}

int run_ablation_cli(const std::vector<std::string>& args, std::ostream& out, std::ostream& err) {
    AblationCliOptions cli;
    try {
        cli = parse_ablation_cli_args(args);
    } catch (const std::invalid_argument& error) {
        err << "引数の誤り: " << error.what() << "\n"
            << "使い方: kadoka_feature_ablation_tool [--out <json>] [--summary <md>] "
            << "[--min-mean-abs-delta <x>] [--min-sign-flip-rate <x>] [--with-feature-only] "
            << "[--compare <baseline.json>] [--tolerance <x>]\n";
        return 2;
    }

    AblationReport report;
    try {
        AblationOptions options;
        options.include_feature_only = cli.include_feature_only;
        report = run_handcrafted_ablation(options);
        apply_evidence_thresholds(report, cli.thresholds);
    } catch (const std::exception& error) {
        err << "ablation の実行に失敗: " << error.what() << "\n";
        return 1;
    }

    const std::string json = ablation_report_to_json(report, false);
    if (cli.json_path.empty()) {
        out << json << "\n";
    } else if (!write_text_file(cli.json_path, json + "\n", err)) {
        return 1;
    }
    if (!cli.markdown_path.empty() && !write_text_file(cli.markdown_path, ablation_report_to_markdown(report), err)) {
        return 1;
    }
    if (cli.compare_path.empty()) {
        return 0;
    }

    // 固定 baseline と比べる（JSON の出力は比較の前に終えている）
    AblationSnapshot snapshot;
    try {
        std::ifstream file(cli.compare_path, std::ios::binary);
        if (!file) {
            err << "基準の読み込みに失敗: " << cli.compare_path << "\n";
            return 1;
        }
        std::ostringstream buffer;
        buffer << file.rdbuf();
        snapshot = parse_ablation_snapshot(buffer.str());
    } catch (const std::exception& error) {
        err << "基準の読み込みに失敗: " << error.what() << "\n";
        return 1;
    }
    const AblationComparison comparison = compare_ablation_to_snapshot(report, snapshot, cli.tolerance);
    if (!comparison.matches) {
        err << "固定 baseline と一致しない（" << comparison.differences.size() << " 件）\n";
        for (const std::string& line : comparison.differences) {
            err << "- " << line << "\n";
        }
        return 3;
    }
    err << "固定 baseline と一致\n";
    return 0;
}

}  // namespace kadoka::othello::ablation
