#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/defensive_label.hpp"
#include "kadoka_othello/teacher_quality.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

// blame horizon の最大値（崩壊の何手前まで責任を割り当てるか）。1 は崩壊を起こした手だけを指す
inline constexpr std::size_t kBlameHorizonMax = 4;

// 反実仮想（代替手の評価）が無い時の信頼度の係数。差分だけの近似は確からしさを半分に割り引く
inline constexpr double kBlameProxyConfidenceFactor = 0.5;

/*
{
  "責務": { "BlameBasis": "責任の根拠（regret をどう求めたか）を表す。根拠が強いほど信頼度が高い" },
  "補足": [
    "Exact: 完全読みの教師で、代替手の評価も完全読みから得た ground truth",
    "Counterfactual: 代替手の評価がある（探索で求めた反実仮想）",
    "DeltaProxy: 代替手の評価が無く、前後の評価の差だけで近似した（信頼度を割り引く）"
  ]
}
*/
enum class BlameBasis {
    Exact = 0,
    Counterfactual = 1,
    DeltaProxy = 2,
};

/*
{
  "責務": { "BlameTrajectoryPly": "対局の1手分の評価（着手・着手後の評価・同局面の最善代替手の評価）を表す" },
  "処理": [
    "評価はすべてルート局面の手番側の視点で、大きいほどルートの手番側に有利とする",
    "best_alternative_eval は着手前の局面で、この手以外の最善手の評価。無ければ反実仮想は無い"
  ],
  "フィールド": {
    "ply": "ルート局面からの手数（0 始まり・連続であること）",
    "move": "この手の座標（盤内）",
    "eval_after": "この手を指した後の評価（有限値）",
    "best_alternative_eval": "着手前の局面で、この手以外の最善手の評価（有限値。無ければ空）"
  }
}
*/
struct BlameTrajectoryPly {
    std::size_t ply{0};
    Position move{};
    double eval_after{0.0};
    std::optional<double> best_alternative_eval;
};

/*
{
  "責務": { "BlameTrajectory": "1つの対局の軌跡（ルートからの評価の列）と、その評価の出所を表す。崩壊の原因手を探す入力である" },
  "処理": [
    "崩壊は、ルートの評価から collapse の閾値以上下がった最初の手とする",
    "品質が T0 で exact が真の時は ground truth（完全読み）とみなす"
  ],
  "フィールド": {
    "trajectory_id": "軌跡の ID（ラベルに残す）",
    "board_size": "盤面の一辺（6・8・10 のいずれか）",
    "quality": "評価の教師の品質（T4 は不可）",
    "exact": "完全読みの結果なら真（T0 の時だけ真）",
    "root_eval": "ルート局面の評価（崩壊の基準。有限値）",
    "plies": "ルートから順に並べた手の列"
  }
}
*/
struct BlameTrajectory {
    std::string trajectory_id;
    std::size_t board_size{0};
    TeacherQuality quality{TeacherQuality::T0Exact};
    bool exact{false};
    double root_eval{0.0};
    std::vector<BlameTrajectoryPly> plies;
};

/*
{
  "責務": { "BlameLabelRow": "原因候補の1手について、blame horizon ごとの責任の目標・根拠・信頼度を表す" },
  "処理": [
    "blame_horizon h は崩壊の手を 1 とした時、この手から数えて h 手以内に崩壊が起きるかの枠",
    "punishment_depth d は、この手から崩壊の手までの手数（崩壊の手は 1）。d が h 以下の行だけ責任を持つ",
    "blame = severity ÷ d。severity は regret ÷ collapse の閾値を 1 で頭打ちにした値（0〜1）",
    "confidence は品質の基準値に、根拠が差分の近似なら kBlameProxyConfidenceFactor を掛けたもの"
  ],
  "フィールド": {
    "trajectory_id": "元の軌跡の ID",
    "ply": "この手の手数（ルートから）",
    "move": "この手の座標",
    "blame_horizon": "責任を割り当てる枠（1〜kBlameHorizonMax）",
    "punishment_depth": "この手から崩壊の手までの手数（1 始まり）",
    "regret": "この手の regret（0 以上）",
    "severity": "regret を collapse の閾値で割り、1 で頭打ちにした値（0〜1）",
    "blame": "この枠での責任の目標（0〜1）",
    "basis": "責任の根拠（Exact・Counterfactual・DeltaProxy）",
    "label_source": "教師の出所（防御型ラベルと同じ名前の集合）",
    "exact": "完全読みの ground truth なら真",
    "confidence": "ラベルの信頼度（0〜1）"
  }
}
*/
struct BlameLabelRow {
    std::string trajectory_id;
    std::size_t ply{0};
    Position move{};
    std::size_t blame_horizon{0};
    std::size_t punishment_depth{0};
    double regret{0.0};
    double severity{0.0};
    double blame{0.0};
    BlameBasis basis{BlameBasis::DeltaProxy};
    DefensiveLabelSource label_source{DefensiveLabelSource::SingleEngine};
    bool exact{false};
    double confidence{0.0};
};

/*
{
  "責務": { "BlameBuild": "1つの軌跡から作った責任ラベルの行と、崩壊の位置を保持する" },
  "フィールド": {
    "collapse_ply": "崩壊の手の手数。崩壊が無ければ空",
    "rows": "原因候補の手ごと・blame horizon ごとの行（手の順、horizon の昇順）"
  }
}
*/
struct BlameBuild {
    std::optional<std::size_t> collapse_ply;
    std::vector<BlameLabelRow> rows;
};

/*
{
  "責務": { "validate_blame_trajectory": "軌跡が書式・範囲・有限性・品質と exact の対応を満たすか検査する" },
  "処理": [
    "盤面サイズは 6・8・10 のいずれか。品質は T4 でなく、exact は T0 の時だけ真",
    "ルートの評価と各手の評価・代替手の評価は有限値。手数は 0 から連続で、座標は盤内",
    "代替手の評価を持つ手は、その値が有限値であること"
  ],
  "引数": { "trajectory": "検査する軌跡" },
  "エラー": { "invalid_argument": "上の規則のどれかに違反する時" }
}
*/
void validate_blame_trajectory(const BlameTrajectory& trajectory);

/*
{
  "責務": { "find_collapse_ply": "ルートの評価から collapse の閾値以上下がった最初の手数を求める" },
  "処理": [
    "軌跡を検査してから、各手の評価を順に見る",
    "root_eval - eval_after が collapse の閾値以上になった最初の手を崩壊とする"
  ],
  "引数": { "trajectory": "検査済みの軌跡" },
  "戻り値": { "optional<size_t>": "崩壊の手数。崩壊が無ければ空" },
  "エラー": { "invalid_argument": "軌跡が検査に通らない時" }
}
*/
[[nodiscard]] std::optional<std::size_t> find_collapse_ply(const BlameTrajectory& trajectory);

/*
{
  "責務": { "build_blame_labels": "軌跡の崩壊の手から、原因候補の手ごとに blame horizon 別の責任ラベルを作る" },
  "処理": [
    "軌跡を検査し、崩壊の手を求める。崩壊が無ければ行を作らない",
    "崩壊の手（手数 c）より後の手は対象外。手数 j の手の punishment_depth は c - j + 1",
    "punishment_depth が kBlameHorizonMax 以下の手について、h = punishment_depth から kBlameHorizonMax まで行を作る",
    "regret は代替手の評価があればその差、無ければ前後の評価の差（悪化分）。負は 0 とする",
    "根拠は、代替手が無ければ DeltaProxy、完全読みの ground truth なら Exact、それ以外は Counterfactual",
    "信頼度は品質の基準値（T0〜T3）。DeltaProxy なら kBlameProxyConfidenceFactor を掛ける"
  ],
  "引数": { "trajectory": "元の軌跡" },
  "戻り値": { "BlameBuild": "崩壊の位置と作った行" },
  "エラー": { "invalid_argument": "軌跡が検査に通らない時" }
}
*/
[[nodiscard]] BlameBuild build_blame_labels(const BlameTrajectory& trajectory);

/*
{
  "責務": { "blame_basis_name": "根拠を JSON 用の固定文字列にする" },
  "引数": { "basis": "変換する根拠" },
  "戻り値": { "string_view": "exact・counterfactual・delta_proxy のいずれか" }
}
*/
[[nodiscard]] std::string_view blame_basis_name(BlameBasis basis) noexcept;

}  // namespace kadoka::othello
