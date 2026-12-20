#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::stable {

/*
{
  "責務": { "StableCertainty": "マスの安定性の確からしさを表す。Proven は反転しないことを証明できた石、Estimated は証明できず heuristic で安定とみなした石" },
  "フィールド": {
    "None": "安定とみなさない（空きマス・不安定な石）",
    "Proven": "証明済み（角・角から連なる辺・保守的な不動点の判定）。反転しない",
    "Estimated": "証明はできないが、8 近傍がすべて埋まっているため安定の見込みが高い石（heuristic）"
  },
  "補足": ["Proven と Estimated は診断と score で必ず分けて扱う。Estimated を Proven と偽装しない"]
}
*/
enum class StableCertainty : std::uint8_t {
    None,
    Proven,
    Estimated,
};

/*
{
  "責務": { "StableWeights": "確定石・推定安定石の差に掛ける基準 weight を保持する" },
  "フィールド": {
    "proven": "証明済みの石数差に掛ける weight（有限・0 以上）",
    "estimated": "推定安定石の石数差に掛ける weight（有限・0 以上）。証明できない分の信用を下げるため既定値は小さい"
  }
}
*/
struct StableWeights {
    double proven{1.0};
    double estimated{0.25};
};

/*
{
  "責務": { "StableConfig": "安定石評価の識別子・推定の有効条件・weight を保持する。評価結果の再現に必要な設定をまとめる" },
  "フィールド": {
    "profile_id": "評価 profile の識別子（英数字と _ . - のみ。空は不可）",
    "profile_version": "評価 profile の版（1 以上）",
    "estimate_enabled": "証明できない石のうち推定安定石を数えるか。false なら証明済みの石だけを数える",
    "weights": "証明済みと推定の各石数差の weight"
  }
}
*/
struct StableConfig {
    std::string profile_id{"stable_v1"};
    std::uint32_t profile_version{1};
    bool estimate_enabled{true};
    StableWeights weights{};
};

/*
{
  "責務": { "StableCounts": "安定石の数を、手番側と相手側に分け、証明済み・角・辺・推定の種類ごとに保持する" },
  "フィールド": {
    "proven_own": "証明済みの手番側の石数（角と辺を含む）",
    "proven_opponent": "証明済みの相手側の石数（角と辺を含む）",
    "corner_own": "手番側の角の石数（角は常に証明済み）",
    "corner_opponent": "相手側の角の石数",
    "edge_own": "角から連なる辺の石数（角を除く。証明済み）の手番側の数",
    "edge_opponent": "角から連なる辺の石数（角を除く。証明済み）の相手側の数",
    "estimated_own": "推定安定石の手番側の石数（証明済みは含まない）",
    "estimated_opponent": "推定安定石の相手側の石数（証明済みは含まない）"
  },
  "補足": ["推定安定石は証明済みに含めない。証明済みの数だけで判断すれば false positive は作らない"]
}
*/
struct StableCounts {
    std::size_t proven_own{0};
    std::size_t proven_opponent{0};
    std::size_t corner_own{0};
    std::size_t corner_opponent{0};
    std::size_t edge_own{0};
    std::size_t edge_opponent{0};
    std::size_t estimated_own{0};
    std::size_t estimated_opponent{0};
};

/*
{
  "責務": { "StableEvaluation": "安定石評価の結果（マスごとの確からしさ・石数・差・正規化 score）を保持する" },
  "フィールド": {
    "marks": "マスごとの StableCertainty（行優先。盤面のマス数と同じ長さ）",
    "counts": "手番側と相手側の石数の内訳",
    "proven_diff": "証明済みの石数差（手番側 - 相手側）。exact に証明できた範囲",
    "estimated_diff": "推定安定石の石数差（手番側 - 相手側）。heuristic",
    "corner_diff": "角の石数差（手番側 - 相手側）",
    "edge_diff": "角から連なる辺の石数差（手番側 - 相手側）",
    "normalized_score": "(proven * proven_diff + estimated * estimated_diff) / マス数を [-1, 1] に収めた値（手番側から見た値）"
  },
  "補足": ["normalized_score は証明済みと推定を重み付きで足すが、診断では proven_diff と estimated_diff を別に出す"]
}
*/
struct StableEvaluation {
    std::vector<StableCertainty> marks;
    StableCounts counts{};
    int proven_diff{0};
    int estimated_diff{0};
    int corner_diff{0};
    int edge_diff{0};
    double normalized_score{0.0};
};

/*
{
  "責務": { "validate_stable_config": "安定石評価の設定を検査し、不正なら例外にする（fail closed）" },
  "処理": [
    "profile_id が空でなく、英数字と _ . - だけからなることを確認する",
    "profile_version が 1 以上であることを確認する",
    "全 weight が有限で 0 以上であることを確認する"
  ],
  "引数": { "config": "検査する設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件のどれかに反する時" }
}
*/
void validate_stable_config(const StableConfig& config);

/*
{
  "責務": { "compute_proven_mask": "証明できる確定石（反転しない石）を、盤面全体について求める" },
  "処理": [
    "空きでない石のうち、4 本の線の各々で「片側が盤外」か「同色の確定石が隣にある」ものを確定石に加える",
    "増えなくなるまで繰り返す（最小不動点）。角は盤外の側があるため自動的に確定石になる"
  ],
  "引数": { "board": "判定する盤面" },
  "戻り値": { "vector<bool>": "行優先で、確定石なら true（マス数と同じ長さ）" },
  "副作用": "なし",
  "補足": [
    "証明は保守的。隣の確定石は反転しないので、同じ線上の石も反転しない（帰納）",
    "全線が埋まっている場合の判定は含めない（late evaluator と同じ規則を保つため。false negative になりうる）"
  ]
}
*/
[[nodiscard]] std::vector<bool> compute_proven_mask(const Board& board);

/*
{
  "責務": { "compute_corner_edge_mask": "角から同色で連なる辺の石（角を含む）を求める" },
  "処理": [
    "各角について、空きでなければ角を加える",
    "角から辺に沿って、角と同色の石が続く限り加える（両方向）"
  ],
  "引数": { "board": "判定する盤面" },
  "戻り値": { "vector<bool>": "行優先で、角から連なる辺（角を含む）なら true" },
  "副作用": "なし",
  "補足": ["辺の石は辺に沿う方向にしか反転しないため、角から同色で連なる部分は証明できる。compute_proven_mask の部分集合になる"]
}
*/
[[nodiscard]] std::vector<bool> compute_corner_edge_mask(const Board& board);

/*
{
  "責務": { "analyze_stable": "手番側から見た安定石の数・差・正規化 score を求める" },
  "処理": [
    "設定を検査する",
    "証明済みの mask と角から連なる辺の mask を求める",
    "証明済みでない空きでない石のうち、8 近傍がすべて埋まっている石を、estimate_enabled の時だけ Estimated とする（盤外は埋まっているとみなす）",
    "マスごとに数え、証明済み・推定の差を取る",
    "正規化 score = (proven * proven_diff + estimated * estimated_diff) / マス数 を [-1, 1] に収める"
  ],
  "引数": {
    "board": "評価する盤面",
    "side": "手番のプレイヤー（own の色）",
    "config": "安定石評価の設定"
  },
  "戻り値": { "StableEvaluation": "マスごとの確からしさ・石数・差・score" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "設定が不正な時" }
}
*/
[[nodiscard]] StableEvaluation analyze_stable(
    const Board& board,
    Player side,
    const StableConfig& config);

/*
{
  "責務": { "stable_diagnostics": "安定石評価の診断を、inspect 用のキーと文字列の組にする（stable.* の名前）" },
  "処理": [
    "proven_diff・estimated_diff・corner_diff・edge_diff を stable.* の名前で並べる",
    "stable.components に、各項目の確からしさ（proven は証明、estimated は heuristic）を書く",
    "最後に normalized_score を付ける",
    "数値は小数点以下 6 桁の固定書式にする（score のみ）"
  ],
  "引数": { "evaluation": "診断する評価結果" },
  "戻り値": { "vector<AIDiagnostic>": "キーと値の組（キーの順は上の順）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<AIDiagnostic> stable_diagnostics(const StableEvaluation& evaluation);

}  // namespace kadoka::othello::stable
