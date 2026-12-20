#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/evaluator_core.hpp"
#include "kadoka_othello/types.hpp"

// handcrafted feature の ablation runner と比較 report（Issue #188）。
// 各 feature・interaction を 1 つずつ無効化した設定（one-feature-off）と、1 つだけ有効にした設定（one-feature-only、任意）を
// 同じ局面集合・同じ決定的な手順で評価し、baseline からの差を集計する。
// 対局を行わないため League/Glicko・勝敗は扱わない（後続 Issue）。ここで扱うのは盤面上の score の差だけ。
// 全ての値は手番側（side）視点で、局面は seed から決定的に作る。外部の棋譜・学習データは読まない。
namespace kadoka::othello::ablation {

// ablation report の schema 版。出力の形や意味を変える時に上げる
inline constexpr std::uint32_t kAblationSchemaVersion = 1;

/*
{
  "責務": { "AblationOptions": "ablation の条件（盤面サイズ・seed・局面数）を保持する。同じ値なら同じ局面集合になる" },
  "フィールド": {
    "board_sizes": "評価する盤面の一辺の一覧（偶数・4 以上・重複なし。既定は 6・8・10）",
    "seed": "局面生成の seed",
    "games_per_size": "盤面サイズごとに生成する対局数（1 以上）",
    "samples_per_game": "1 対局から取る局面数（1 以上 8 以下）。手数の等間隔の位置で取る",
    "include_feature_only": "true なら one-feature-only の設定も評価する"
  }
}
*/
struct AblationOptions {
    std::vector<std::size_t> board_sizes{6, 8, 10};
    std::uint64_t seed{1};
    std::size_t games_per_size{4};
    std::size_t samples_per_game{4};
    bool include_feature_only{false};
};

/*
{
  "責務": { "AblationPosition": "評価に使う 1 局面を保持する" },
  "フィールド": {
    "board_size": "盤面の一辺",
    "ply": "対局開始からの手数（局面を取った位置）",
    "board": "局面の盤面"
  }
}
*/
struct AblationPosition {
    std::size_t board_size{0};
    std::size_t ply{0};
    Board board{8};
};

/*
{
  "責務": { "AblationVariant": "1 つの評価設定（baseline・one-feature-off・interaction-off・one-feature-only のいずれか）を保持する" },
  "フィールド": {
    "name": "設定の名前（一意。例: feature_off:mobility）",
    "kind": "baseline・feature_off・interaction_off・feature_only のどれか",
    "target": "無効化・限定の対象の識別子（baseline は空）",
    "config": "評価設定",
    "config_hash": "設定の hash（evaluator_config_hash の値）"
  }
}
*/
struct AblationVariant {
    std::string name;
    std::string kind;
    std::string target;
    evalcore::EvaluatorConfig config;
    std::string config_hash;
};

/*
{
  "責務": { "SizeImpact": "1 つの設定の、盤面サイズ別の baseline からの差を保持する" },
  "フィールド": {
    "board_size": "盤面の一辺",
    "positions": "評価した局面数（手番視点は 2 つずつ数える）",
    "mean_abs_delta": "baseline との total の差の絶対値の平均",
    "sign_flip_rate": "baseline と total の符号（正・負・0）が変わった割合（0 から 1）",
    "mean_abs_target_contribution": "baseline における対象の寄与の絶対値の平均（interaction は interaction の寄与）",
    "max_abs_target_in_variant": "設定での対象の寄与の絶対値の最大（one-feature-off なら必ず 0）"
  }
}
*/
struct SizeImpact {
    std::size_t board_size{0};
    std::size_t positions{0};
    double mean_abs_delta{0.0};
    double sign_flip_rate{0.0};
    double mean_abs_target_contribution{0.0};
    double max_abs_target_in_variant{0.0};
};

/*
{
  "責務": { "VariantImpact": "1 つの設定の、全盤面サイズ合計の影響と採否の材料を保持する" },
  "フィールド": {
    "name": "設定の名前",
    "kind": "設定の種類",
    "target": "対象の識別子",
    "config_hash": "設定の hash",
    "per_size": "盤面サイズ別の影響（盤面サイズの昇順）",
    "mean_abs_delta": "全盤面サイズ合計の平均の絶対差",
    "sign_flip_rate": "全盤面サイズ合計の符号変化の割合",
    "verdict": "feature_off・interaction_off の判定。no_effect（baseline と全局面で total が一致）か affects_score。baseline・feature_only は none",
    "latency_us_per_eval": "1 回の評価の平均時間（マイクロ秒。環境依存のため判定には使わない）"
  }
}
*/
struct VariantImpact {
    std::string name;
    std::string kind;
    std::string target;
    std::string config_hash;
    std::vector<SizeImpact> per_size;
    double mean_abs_delta{0.0};
    double sign_flip_rate{0.0};
    std::string verdict;
    double latency_us_per_eval{0.0};
};

/*
{
  "責務": { "AblationReport": "ablation の結果全体（条件・局面数・baseline の hash・設定ごとの影響）を保持する" },
  "フィールド": {
    "schema_version": "report の schema 版（kAblationSchemaVersion）",
    "evaluator_version": "評価器の版の文字列",
    "baseline_config_hash": "baseline の設定 hash",
    "options": "評価に使った条件",
    "position_count": "局面数（盤面サイズ合計）",
    "variants": "設定ごとの影響（baseline を先頭にし、以降は設定の順）"
  }
}
*/
struct AblationReport {
    std::uint32_t schema_version{kAblationSchemaVersion};
    std::string evaluator_version;
    std::string baseline_config_hash;
    AblationOptions options;
    std::size_t position_count{0};
    std::vector<VariantImpact> variants;
};

/*
{
  "責務": { "build_handcrafted_features": "既存の handcrafted feature を evalcore の feature I/F に接続した一覧を作る" },
  "処理": [
    "mobility は position_mobility の正規化した差を使う",
    "stable は make_stable_feature（既存の安定石評価）を使う",
    "edge_corner は 8x8 の隅の所有差を使う（classify_edge_square が 8x8 専用のため、他のサイズは 0）",
    "parity は空き領域の奇偶数の差を使う（手番に依存しない簡易版。empty_region が 8x8 専用のため他のサイズは 0）",
    "tempo_disc は石差の成分だけを使う（tempo 成分は候補手単位のため本 runner では扱わない）"
  ],
  "戻り値": { "vector<shared_ptr<IEvalFeature>>": "id 昇順の feature 実装（版は全て 1）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<std::shared_ptr<evalcore::IEvalFeature>> build_handcrafted_features();

/*
{
  "責務": { "build_handcrafted_baseline_config": "handcrafted feature の baseline 設定（6・8・10 の profile、mobility×stable の interaction を含む）を作る" },
  "処理": ["knot は空きマス数 0（終盤）・盤面面積の半分・盤面面積（序盤）の 3 行。weight は手書きの固定値"],
  "戻り値": { "EvaluatorConfig": "検査済みの baseline 設定" },
  "副作用": "なし"
}
*/
[[nodiscard]] evalcore::EvaluatorConfig build_handcrafted_baseline_config();

/*
{
  "責務": { "build_ablation_variants": "baseline から、one-feature-off・interaction-off（と任意で one-feature-only）の設定一覧を作る" },
  "処理": [
    "先頭は baseline（kind=baseline）",
    "feature ごとに enabled=false の設定を作る（feature_off）",
    "interaction ごとに interaction を取り除いた設定を作る（interaction_off）",
    "include_feature_only なら、その feature だけ有効で interaction を持たない設定を作る（feature_only）"
  ],
  "引数": { "baseline": "baseline 設定", "include_feature_only": "one-feature-only を含めるか" },
  "戻り値": { "vector<AblationVariant>": "設定の一覧（名前は一意）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "baseline が不正な時" }
}
*/
[[nodiscard]] std::vector<AblationVariant> build_ablation_variants(
    const evalcore::EvaluatorConfig& baseline,
    bool include_feature_only);

/*
{
  "責務": { "build_ablation_positions": "seed と条件から、決定的な局面集合を作る（対局は合法手の乱択で進める）" },
  "処理": [
    "盤面サイズごとに games_per_size 局の対局を、splitmix64 の乱数で進める",
    "手数が面積の等間隔の位置（面積 × k / (samples_per_game + 1)）で局面を取る",
    "着手できない側は手番を渡し、両者とも着手できなければ対局を終える"
  ],
  "引数": { "options": "条件" },
  "戻り値": { "vector<AblationPosition>": "盤面サイズの指定順に並んだ局面" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "条件が不正な時（盤面サイズ・局面数）" }
}
*/
[[nodiscard]] std::vector<AblationPosition> build_ablation_positions(const AblationOptions& options);

/*
{
  "責務": { "validate_ablation_options": "条件を検査する（fail closed）" },
  "処理": [
    "盤面サイズが空でなく、偶数・4 以上・重複なしであること",
    "games_per_size が 1 以上、samples_per_game が 1 以上 8 以下であること"
  ],
  "引数": { "options": "検査する条件" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件に反する時" }
}
*/
void validate_ablation_options(const AblationOptions& options);

/*
{
  "責務": { "run_ablation": "与えた baseline・feature 実装・局面集合で ablation を行い、report を作る（決定的）" },
  "処理": [
    "baseline と各設定の Evaluator を作る（検査は構築時）",
    "各局面を両方の手番視点で評価し、内訳の整合（breakdown_total_matches）を確かめる",
    "baseline からの total の差・符号変化・対象の寄与を盤面サイズ別に集計する",
    "feature_off の対象の寄与が 0 であることを確かめ、違えば例外にする"
  ],
  "引数": {
    "options": "条件（局面集合の生成に使う）",
    "baseline": "baseline 設定",
    "features": "feature 実装（有効・無効を問わず、設定の全 feature の実装を含むこと）"
  },
  "戻り値": { "AblationReport": "集計した report" },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "条件・設定・feature 実装が不正な時",
    "std::runtime_error": "内訳の整合が崩れた時、または無効化した feature に寄与が残った時"
  }
}
*/
[[nodiscard]] AblationReport run_ablation(
    const AblationOptions& options,
    const evalcore::EvaluatorConfig& baseline,
    const std::vector<std::shared_ptr<evalcore::IEvalFeature>>& features);

/*
{
  "責務": { "run_handcrafted_ablation": "handcrafted feature の baseline と実装で run_ablation を行う（既定の入口）" },
  "引数": { "options": "条件" },
  "戻り値": { "AblationReport": "report" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "条件が不正な時" }
}
*/
[[nodiscard]] AblationReport run_handcrafted_ablation(const AblationOptions& options);

/*
{
  "責務": { "ablation_report_to_json": "report を機械可読な JSON 文字列にする（キーの順は固定）" },
  "処理": ["include_timing が false なら latency_us_per_eval を出さない（決定的な比較のため）"],
  "引数": { "report": "report", "include_timing": "latency を含めるか" },
  "戻り値": { "string": "JSON 文字列" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string ablation_report_to_json(const AblationReport& report, bool include_timing);

/*
{
  "責務": { "ablation_report_to_text": "report を人間が読む表の文字列にする" },
  "引数": { "report": "report" },
  "戻り値": { "string": "設定ごとの平均差・符号変化・判定を並べた文字列" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string ablation_report_to_text(const AblationReport& report);

}  // namespace kadoka::othello::ablation
