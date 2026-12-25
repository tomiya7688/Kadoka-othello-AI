#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/teacher_quality.hpp"
#include "kadoka_othello/training_sample.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

// 蒸留目標（DistillTarget）の書式版。書き出しだけを持つ（読み込みは次の単位）
inline constexpr int kDistillTargetVersion = 1;
// 蒸留目標の JSON の format 名
inline constexpr std::string_view kDistillTargetFormat = "kadoka.distill_target.v1";

/*
{
  "責務": { "DistillPolicySource": "policy 目標をどの元から作るかを表す。同じ教師ラベルでも元を変えれば別の目標になる" },
  "補足": [
    "TeacherPolicy: 教師ラベルの candidate.policy_target をそのまま使う（合計 1 に再正規化する）",
    "QSoftmax: 候補の Q（q が無ければ value）を温度つき softmax にかけて作る",
    "Visits: 呼び出し側が渡した訪問数（探索の visit 分布）を正規化する",
    "TeacherBestUniform: teacher_best_set（同点の最善手）の一様分布"
  ]
}
*/
enum class DistillPolicySource {
    TeacherPolicy = 0,
    QSoftmax = 1,
    Visits = 2,
    TeacherBestUniform = 3,
};

/*
{
  "責務": { "DistillRecipe": "教師ラベルから蒸留目標を作る時の規則（再現に必要な値をすべて持つ）" },
  "フィールド": {
    "recipe_id": "規則の識別子。空は不可。出力の JSON に入り、同じ規則で作った目標を追跡できる",
    "policy_source": "policy 目標の元（DistillPolicySource）",
    "q_temperature": "QSoftmax の温度。0 より大きく有限であること。小さいほど最善手へ集中する",
    "value_scale": "評価値と石数差を [-1, 1] へ写す割る数。0 より大きく有限であること（既定は 8x8 の石数 64）",
    "root_value_weight": "value 目標での根の評価値の重み（0 以上 1 以下）。残りは終局の石数差（T0 のみ持つ）の重み",
    "alternative_regret_threshold": "代替手の基準。選んだ手以外で regret がこの値以下の手を代替手にする（0 以上で有限）"
  }
}
*/
struct DistillRecipe {
    std::string recipe_id{"distill-default-v1"};
    DistillPolicySource policy_source{DistillPolicySource::QSoftmax};
    double q_temperature{1.0};
    double value_scale{64.0};
    double root_value_weight{1.0};
    double alternative_regret_threshold{0.0};
};

/*
{
  "責務": { "DistillVisitCount": "探索の訪問数を1手ぶん保持する（Visits の policy 元に使う）" },
  "フィールド": {
    "move": "対象の手（教師ラベルの候補であること）",
    "visits": "この手の訪問数"
  }
}
*/
struct DistillVisitCount {
    Position move{};
    std::uint64_t visits{0};
};

/*
{
  "責務": { "DistillActionTarget": "候補1手ぶんの教師目標（policy・Q・regret・最善手・代替手の印）を保持する" },
  "フィールド": {
    "move": "対象の手",
    "policy": "規則で決めた policy 目標の確率（支持外の手は 0）",
    "q": "Q の目標値（候補の q、無ければ value）。どちらも無ければ空",
    "regret": "最善値との差（候補の regret）。無ければ空",
    "teacher_best": "教師の最善値の同点集合に入るか",
    "alternative": "選んだ手以外で regret が代替手の基準以下か"
  }
}
*/
struct DistillActionTarget {
    Position move{};
    double policy{0.0};
    std::optional<double> q;
    std::optional<double> regret;
    bool teacher_best{false};
    bool alternative{false};
};

/*
{
  "責務": { "DistillTarget": "1局面ぶんの蒸留目標（policy・Q・value・代替手・出所と探索の記録）を保持する" },
  "フィールド": {
    "label_id / label_version": "元の教師ラベルの識別子と版",
    "recipe_id": "使った規則の識別子（DistillRecipe::recipe_id）",
    "board_size": "盤面の一辺（6・8・10）",
    "teacher_quality": "元の教師の品質（T0〜T4）",
    "target_source": "目標の出所（品質から決まる）",
    "exact": "完全読みの結果なら真",
    "selected_move": "教師の代表手。無ければ空",
    "policy_source": "使った policy 元",
    "policy_available": "policy 目標を作れたか。偽なら actions の policy は全て 0",
    "policy_unavailable_reason": "policy が作れなかった理由（作れた時は空）",
    "actions": "候補ごとの目標（候補の順序を保つ）",
    "alternative_moves": "代替手の一覧（actions の alternative が真の手）",
    "root_value / terminal_value / value": "根の評価値・終局の石数差を value_scale で [-1, 1] へ写した値と、その重み付き混合（value）。無ければ空",
    "engine_count": "選んだ手を評価した評価元の数",
    "value_stddev": "選んだ手の評価元間の標準偏差（生の尺度）。不確かさの目安。無ければ空",
    "search_depth / search_nodes / stable_depth_count": "T1 の探索記録（strong_search）の完了深さ・ノード数・安定深さ数。無ければ空",
    "excluded_value_count": "教師ラベル側で採用基準に合わず捨てた評価値の数"
  },
  "補足": [
    "policy と Q と value は別フィールドで持ち、混ぜ方は recipe で決める",
    "出力は validate_distill_target が検査してから書く"
  ]
}
*/
struct DistillTarget {
    int schema_version{kDistillTargetVersion};
    std::string label_id;
    int label_version{1};
    std::string recipe_id;
    std::size_t board_size{0};
    TeacherQuality teacher_quality{TeacherQuality::T4OutcomeOnly};
    TargetSource target_source{TargetSource::Terminal};
    bool exact{false};
    std::optional<Position> selected_move;
    DistillPolicySource policy_source{DistillPolicySource::QSoftmax};
    bool policy_available{false};
    std::string policy_unavailable_reason;
    std::vector<DistillActionTarget> actions;
    std::vector<Position> alternative_moves;
    std::optional<double> root_value;
    std::optional<double> terminal_value;
    std::optional<double> value;
    std::size_t engine_count{0};
    std::optional<double> value_stddev;
    std::optional<std::uint32_t> search_depth;
    std::optional<std::uint64_t> search_nodes;
    std::optional<std::uint32_t> stable_depth_count;
    std::size_t excluded_value_count{0};
};

/*
{
  "責務": { "policy_source_name": "policy 元を JSON 用の固定文字列にする" },
  "引数": { "source": "変換する policy 元" },
  "戻り値": { "string_view": "teacher_policy・q_softmax・visits・teacher_best_uniform のいずれか" }
}
*/
[[nodiscard]] std::string_view policy_source_name(DistillPolicySource source) noexcept;

/*
{
  "責務": { "validate_distill_recipe": "規則の値が範囲内か（温度・尺度・重み・閾値・識別子）を確かめる" },
  "引数": { "recipe": "確かめる規則" },
  "エラー": { "invalid_argument": "識別子が空、温度・尺度が 0 以下または有限でない、重みが 0〜1 の外、閾値が負または有限でない時" }
}
*/
void validate_distill_recipe(const DistillRecipe& recipe);

/*
{
  "責務": { "validate_distill_target": "蒸留目標の不変条件（盤内・重複なし・確率の合計・範囲・代替手の整合）を確かめる" },
  "処理": [
    "盤面サイズが 6・8・10 のいずれかであることを確かめる",
    "policy が使えた時は、確率が 0 以上 1 以下で有限、合計が 1（許容誤差 1e-6）であることを確かめる",
    "手が盤内で重複せず、Q・regret が有限であることを確かめる",
    "value 系の値が有るなら有限で -1 以上 1 以下であることを確かめる",
    "代替手は actions の手で、選んだ手と一致しないことを確かめる"
  ],
  "引数": { "target": "確かめる蒸留目標" },
  "エラー": { "invalid_argument": "いずれかの不変条件を満たさない時（理由を含む）" }
}
*/
void validate_distill_target(const DistillTarget& target);

/*
{
  "責務": { "build_distill_target": "教師ラベルと規則から、policy・Q・value・代替手・出所を持つ蒸留目標を作る（#170）" },
  "処理": [
    "規則と盤面サイズを確かめる",
    "候補ごとに Q（q、無ければ value）・regret・最善手の印を写す",
    "規則の policy 元で policy 目標を作る。作れない時は理由を残し、policy は全て 0 にする",
    "根の評価値（best_value）と終局の石数差（T0 のみ）を value_scale で [-1, 1] へ写し、root_value_weight で混ぜて value にする",
    "選んだ手以外で regret が閾値以下の手を代替手にする",
    "作った目標を validate_distill_target で検査してから返す"
  ],
  "引数": {
    "label": "元の教師ラベル",
    "recipe": "作り方の規則",
    "visits": "探索の訪問数（policy 元が Visits の時だけ使う。候補の手であること）"
  },
  "戻り値": { "DistillTarget": "作った蒸留目標" },
  "副作用": "なし（入力を変更しない）",
  "エラー": { "invalid_argument": "規則が不正・盤面サイズが対象外・訪問数の手が候補に無い時、または検査で落ちる時" }
}
*/
[[nodiscard]] DistillTarget build_distill_target(
    const TeacherLabel& label,
    const DistillRecipe& recipe,
    const std::vector<DistillVisitCount>& visits);

/*
{
  "責務": { "distill_target_to_json": "蒸留目標を1行の JSON 文字列にする。キーの順序は固定し、同じ目標なら同じ文字列になる（#170）" },
  "処理": [
    "検査してから書く（不正な目標は書かない）",
    "数値は 17 桁で書く"
  ],
  "引数": { "target": "書き出す蒸留目標" },
  "戻り値": { "string": "1行の JSON 文字列" },
  "エラー": { "invalid_argument": "目標が検査で落ちる時" }
}
*/
[[nodiscard]] std::string distill_target_to_json(const DistillTarget& target);

}  // namespace kadoka::othello
