#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/stable_evaluator.hpp"
#include "kadoka_othello/types.hpp"

// 非学習 Evaluator の共通基盤（Issue #174）。
// runtime は人間が書いた設定だけを読む。checkpoint・Dataset・学習済み parameter は要求しない。
// score の視点は常に「side（評価する手番側）から見た値」。正なら side が有利。
namespace kadoka::othello::evalcore {

// 評価基盤の schema 版。config の構文や意味を変える時に上げる
inline constexpr std::uint32_t kEvalCoreSchemaVersion = 1;

/*
{
  "責務": { "EvaluationContext": "feature へ渡す評価の文脈（盤面・視点・盤面サイズ・空きマス数）を保持する" },
  "フィールド": {
    "board": "評価する盤面（呼び出し中だけ有効な参照）",
    "side": "score の視点になる手番側。feature は side から見た値を返す",
    "board_size": "盤面の一辺",
    "empties": "空きマス数"
  }
}
*/
struct EvaluationContext {
    const Board* board{nullptr};
    Player side{Player::Black};
    std::size_t board_size{0};
    std::size_t empties{0};
};

/*
{
  "責務": { "FeatureValue": "feature が返す生の値と正規化した値を保持する" },
  "フィールド": {
    "raw": "生の値（石数差など。診断用。有限であること）",
    "normalized": "正規化した値（side から見て [-1, 1]、有限であること）。weight はこの値に掛ける"
  }
}
*/
struct FeatureValue {
    double raw{0.0};
    double normalized{0.0};
};

/*
{
  "責務": { "IEvalFeature": "非学習 feature の共通 I/F。盤面と視点だけから決定的に値を返す純粋関数として実装する" },
  "補足": ["内部に学習済みの状態を持たない。同じ文脈なら必ず同じ値を返す"]
}
*/
class IEvalFeature {
public:
    virtual ~IEvalFeature() = default;
    // feature の識別子（小文字英数字と _ . - のみ）
    [[nodiscard]] virtual std::string id() const = 0;
    // feature の版（config の version と一致する必要がある）
    [[nodiscard]] virtual std::uint32_t version() const = 0;
    // 文脈から値を求める（side から見た値）
    [[nodiscard]] virtual FeatureValue evaluate(const EvaluationContext& context) const = 0;
};

/*
{
  "責務": { "IPhaseDetector": "phase の座標を求める共通 I/F。weight table の knot の position と同じ単位の値を返す" },
  "補足": ["標準は空きマス数（EmptiesPhaseDetector）。値は小さいほど終盤"]
}
*/
class IPhaseDetector {
public:
    virtual ~IPhaseDetector() = default;
    // 検出器の識別子（config の phase_detector と一致する必要がある）
    [[nodiscard]] virtual std::string id() const = 0;
    // 文脈から phase の座標を求める
    [[nodiscard]] virtual double position(const EvaluationContext& context) const = 0;
};

/*
{
  "責務": { "EmptiesPhaseDetector": "空きマス数をそのまま phase の座標にする標準の検出器" }
}
*/
class EmptiesPhaseDetector final : public IPhaseDetector {
public:
    [[nodiscard]] std::string id() const override;
    [[nodiscard]] double position(const EvaluationContext& context) const override;
};

/*
{
  "責務": { "FunctionFeature": "関数から feature を作る薄い adapter。既存の evaluator を共通 I/F へ接続する時に使う" },
  "フィールド": {
    "id_": "識別子",
    "version_": "版",
    "function_": "文脈から FeatureValue を返す関数"
  }
}
*/
class FunctionFeature final : public IEvalFeature {
public:
    using Function = FeatureValue (*)(const EvaluationContext&);
    FunctionFeature(std::string id, std::uint32_t version, Function function);
    [[nodiscard]] std::string id() const override;
    [[nodiscard]] std::uint32_t version() const override;
    [[nodiscard]] FeatureValue evaluate(const EvaluationContext& context) const override;

private:
    std::string id_;
    std::uint32_t version_;
    Function function_;
};

/*
{
  "責務": { "make_stable_feature": "既存の安定石評価（stable evaluator）を共通 I/F の feature にする" },
  "処理": ["analyze_stable の正規化 score を normalized、証明済みの石数差を raw にする（既存の評価の振る舞いは変えない）"],
  "引数": { "config": "安定石評価の設定（既定値は stable_v1）" },
  "戻り値": { "shared_ptr<IEvalFeature>": "id が stable、版が config.profile_version の feature" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::shared_ptr<IEvalFeature> make_stable_feature(
    const stable::StableConfig& config = stable::StableConfig{});

/*
{
  "責務": { "FeatureSetting": "config が宣言する feature の識別子・版・有効無効を保持する" },
  "フィールド": {
    "id": "feature の識別子",
    "version": "期待する feature の版（1 以上）",
    "enabled": "false なら寄与は 0（weight があっても使わない）"
  }
}
*/
struct FeatureSetting {
    std::string id;
    std::uint32_t version{1};
    bool enabled{true};
};

/*
{
  "責務": { "PhaseKnot": "phase の座標ごとの feature weight（weight table の1行）を保持する" },
  "フィールド": {
    "position": "phase の座標（空きマス数など。有限）",
    "weights": "feature の識別子から weight への表（全 feature を含む。有限）"
  }
}
*/
struct PhaseKnot {
    double position{0.0};
    std::map<std::string, double> weights;
};

/*
{
  "責務": { "InteractionSpec": "2 つの feature の積に weight を掛ける interaction を保持する" },
  "フィールド": {
    "id": "interaction の識別子",
    "feature_a": "1 つ目の feature の識別子",
    "feature_b": "2 つ目の feature の識別子",
    "weight": "寄与 = weight * normalized_a * normalized_b。phase では変えない（固定）"
  },
  "補足": ["どちらかの feature が無効なら寄与は 0"]
}
*/
struct InteractionSpec {
    std::string id;
    std::string feature_a;
    std::string feature_b;
    double weight{0.0};
};

/*
{
  "責務": { "BoardProfile": "盤面サイズごとの phase 別 weight table と interaction を保持する" },
  "フィールド": {
    "board_size": "この profile を適用する盤面の一辺（偶数）。不一致の盤面には適用しない",
    "knots": "position の昇順の weight 表（1 行以上）。隣り合う 2 行の間は線形補間し、範囲外は端の行に丸める",
    "interactions": "interaction の一覧"
  }
}
*/
struct BoardProfile {
    std::size_t board_size{8};
    std::vector<PhaseKnot> knots;
    std::vector<InteractionSpec> interactions;
};

/*
{
  "責務": { "EvaluatorConfig": "評価器の設定全体（人間が書く唯一の入力）を保持する" },
  "フィールド": {
    "schema_version": "config の schema 版（kEvalCoreSchemaVersion と一致）",
    "evaluator_id": "評価器の識別子",
    "evaluator_revision": "評価器の版（1 以上）。weight の意味を変えたら上げる",
    "phase_detector": "使う phase 検出器の識別子",
    "features": "feature の宣言（識別子の昇順・重複なし）",
    "profiles": "盤面サイズ別の profile（board_size の昇順・重複なし）"
  }
}
*/
struct EvaluatorConfig {
    std::uint32_t schema_version{kEvalCoreSchemaVersion};
    std::string evaluator_id;
    std::uint32_t evaluator_revision{1};
    std::string phase_detector{"empties"};
    std::vector<FeatureSetting> features;
    std::vector<BoardProfile> profiles;
};

/*
{
  "責務": { "validate_evaluator_config": "設定を検査し、不正なら例外にする（fail closed）" },
  "処理": [
    "schema 版・識別子・revision を確認する",
    "feature の識別子が書式どおりで、昇順・重複なしであることを確認する",
    "profile の盤面サイズが偶数で、昇順・重複なしであることを確認する",
    "knot が position 昇順（重複なし）で、全 feature の weight を持ち、未知の feature を含まず、全て有限であることを確認する",
    "interaction が既知の feature を参照し、識別子が重複せず、weight が有限であることを確認する"
  ],
  "引数": { "config": "検査する設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件のどれかに反する時" }
}
*/
void validate_evaluator_config(const EvaluatorConfig& config);

/*
{
  "責務": { "evaluator_config_to_text": "設定を正規形の文字列にする（round-trip と hash の元）" },
  "処理": ["検査してから、行ごとに固定の順序・書式（数値は 17 桁）で書く"],
  "引数": { "config": "文字列にする設定" },
  "戻り値": { "string": "正規形の文字列" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "設定が不正な時" }
}
*/
[[nodiscard]] std::string evaluator_config_to_text(const EvaluatorConfig& config);

/*
{
  "責務": { "evaluator_config_from_text": "正規形の文字列から設定を読み、検査する" },
  "引数": { "text": "evaluator_config_to_text の形式の文字列" },
  "戻り値": { "EvaluatorConfig": "読んだ設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "書式が不正、または検査に失敗した時" }
}
*/
[[nodiscard]] EvaluatorConfig evaluator_config_from_text(const std::string& text);

/*
{
  "責務": { "evaluator_config_hash": "正規形の文字列の SHA-256（sha256:<64桁>）を返す" },
  "引数": { "config": "hash を求める設定" },
  "戻り値": { "string": "config hash" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "設定が不正な時" }
}
*/
[[nodiscard]] std::string evaluator_config_hash(const EvaluatorConfig& config);

/*
{
  "責務": { "FeatureResult": "1 つの feature の結果（値・weight・寄与）を保持する" },
  "フィールド": {
    "id": "feature の識別子",
    "version": "feature の版",
    "enabled": "有効だったか",
    "raw": "生の値（無効なら 0）",
    "normalized": "正規化した値（無効なら 0）",
    "weight": "補間後の weight（無効なら 0）",
    "contribution": "寄与 = weight * normalized（無効なら 0）"
  }
}
*/
struct FeatureResult {
    std::string id;
    std::uint32_t version{1};
    bool enabled{true};
    double raw{0.0};
    double normalized{0.0};
    double weight{0.0};
    double contribution{0.0};
};

/*
{
  "責務": { "InteractionResult": "1 つの interaction の結果を保持する" },
  "フィールド": {
    "id": "interaction の識別子",
    "value": "normalized_a * normalized_b（どちらかが無効なら 0）",
    "weight": "固定の weight",
    "contribution": "寄与 = weight * value"
  }
}
*/
struct InteractionResult {
    std::string id;
    double value{0.0};
    double weight{0.0};
    double contribution{0.0};
};

/*
{
  "責務": { "ScoreBreakdown": "1 局面の評価の内訳（component 一覧と総和）を保持する" },
  "フィールド": {
    "evaluator_id": "評価器の識別子",
    "evaluator_version": "評価器の版の文字列（evalcore/<schema>:<id>:r<revision>）",
    "config_hash": "設定の hash",
    "board_size": "盤面の一辺",
    "side": "score の視点",
    "empties": "空きマス数",
    "phase_position": "phase 検出器が返した座標",
    "features": "feature の結果（config の順）",
    "interactions": "interaction の結果（profile の順）",
    "total": "features と interactions の寄与を、この順に足した総和（side から見た値）"
  }
}
*/
struct ScoreBreakdown {
    std::string evaluator_id;
    std::string evaluator_version;
    std::string config_hash;
    std::size_t board_size{0};
    Player side{Player::Black};
    std::size_t empties{0};
    double phase_position{0.0};
    std::vector<FeatureResult> features;
    std::vector<InteractionResult> interactions;
    double total{0.0};
};

/*
{
  "責務": { "CandidateBreakdown": "候補手とその着手後の局面の内訳を保持する" },
  "フィールド": {
    "move": "候補手",
    "breakdown": "着手後の盤面を、着手した側（root の side）の視点で評価した内訳"
  }
}
*/
struct CandidateBreakdown {
    Position move{};
    ScoreBreakdown breakdown;
};

/*
{
  "責務": { "interpolate_weights": "knot 表から、phase の座標での weight を隣接 knot の線形補間で求める" },
  "処理": ["範囲外は端の knot の値", "2 つの knot の間は線形補間（境界で連続）"],
  "引数": {
    "knots": "position 昇順の knot（1 行以上）",
    "position": "phase の座標（有限）",
    "feature_id": "weight を求める feature"
  },
  "戻り値": { "double": "補間後の weight" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "knots が空、feature が無い、position が非有限の時" }
}
*/
[[nodiscard]] double interpolate_weights(
    const std::vector<PhaseKnot>& knots,
    double position,
    const std::string& feature_id);

/*
{
  "責務": { "Evaluator": "設定と feature 実装から、手番側視点の score と内訳を決定的に求める評価器" },
  "補足": ["設定の検査・feature の欠落や版の不一致の検査は構築時に行う（fail closed）", "状態を持たず const で何度呼んでも同じ結果になる"]
}
*/
class Evaluator {
public:
    /*
    {
      "責務": { "Evaluator::Evaluator": "設定・feature 実装・phase 検出器から評価器を作る" },
      "引数": {
        "config": "評価器の設定",
        "features": "feature の実装（有効な feature は全て必要。版が config と一致すること）",
        "detector": "phase 検出器（nullptr なら EmptiesPhaseDetector。id が config と一致すること）"
      },
      "副作用": "なし",
      "エラー": { "std::invalid_argument": "設定が不正、有効な feature の実装が無い、版や検出器が不一致の時" }
    }
    */
    Evaluator(
        EvaluatorConfig config,
        std::vector<std::shared_ptr<IEvalFeature>> features,
        std::shared_ptr<IPhaseDetector> detector = nullptr);

    // 設定を返す
    [[nodiscard]] const EvaluatorConfig& config() const noexcept;
    // 設定の hash を返す
    [[nodiscard]] const std::string& config_hash() const noexcept;
    // 評価器の版の文字列を返す
    [[nodiscard]] const std::string& version() const noexcept;

    /*
    {
      "責務": { "Evaluator::evaluate": "盤面を side の視点で評価し、内訳を返す" },
      "処理": [
        "盤面サイズに一致する profile を探す（無ければ例外。他サイズの profile は使わない）",
        "phase の座標を求め、feature ごとに weight を補間する",
        "有効な feature の値を求め、非有限・[-1, 1] 外なら例外にする",
        "寄与と interaction の寄与を足して total にする"
      ],
      "引数": { "board": "評価する盤面", "side": "score の視点" },
      "戻り値": { "ScoreBreakdown": "内訳" },
      "副作用": "なし",
      "エラー": { "std::invalid_argument": "対応する profile が無い時", "std::runtime_error": "feature が不正な値を返した時" }
    }
    */
    [[nodiscard]] ScoreBreakdown evaluate(const Board& board, Player side) const;

    /*
    {
      "責務": { "Evaluator::evaluate_candidates": "合法手ごとに、着手後の局面を side の視点で評価した内訳を返す（candidate score breakdown API）" },
      "引数": { "board": "root の盤面", "side": "着手する側（score の視点でもある）" },
      "戻り値": { "vector<CandidateBreakdown>": "legal_moves の順の内訳" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] std::vector<CandidateBreakdown> evaluate_candidates(const Board& board, Player side) const;

private:
    EvaluatorConfig config_;
    std::string config_hash_;
    std::string version_;
    std::vector<std::shared_ptr<IEvalFeature>> features_;  // config.features と同じ順（無効で実装が無ければ nullptr）
    std::shared_ptr<IPhaseDetector> detector_;
};

/*
{
  "責務": { "breakdown_total_matches": "内訳の total が component の寄与の総和と一致するかを確かめる" },
  "引数": { "breakdown": "確かめる内訳" },
  "戻り値": { "bool": "features→interactions の順に足した総和と total がビット単位で等しく、無効 feature の寄与が 0 なら true" },
  "副作用": "なし"
}
*/
[[nodiscard]] bool breakdown_total_matches(const ScoreBreakdown& breakdown);

/*
{
  "責務": { "to_fixed_color_score": "side 視点の score を、固定の色（黒など）の視点へ変換する" },
  "引数": { "score": "side から見た score", "side": "score の視点", "color": "変換先の色" },
  "戻り値": { "double": "color 視点の score（side と color が同じなら同値、違えば符号反転）" },
  "副作用": "なし"
}
*/
[[nodiscard]] double to_fixed_color_score(double score, Player side, Player color) noexcept;

/*
{
  "責務": { "breakdown_diagnostics": "内訳を inspect 用のキーと文字列の組にする（evalcore.* の名前）" },
  "引数": { "breakdown": "診断する内訳" },
  "戻り値": { "vector<AIDiagnostic>": "version・hash・phase・feature ごとの値・total" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<AIDiagnostic> breakdown_diagnostics(const ScoreBreakdown& breakdown);

}  // namespace kadoka::othello::evalcore
