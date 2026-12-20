#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/score_value.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::edge_corner {

// 辺・隅の周辺マスの分類。人間が定義した少数の区分で、棋譜からは学習しない
enum class EdgeCategory : std::uint8_t {
    None,       // 辺でも X でも C でもない内側のマス
    Corner,     // 隅（4 つ）
    XSquare,    // 隅の斜め隣（X。4 つ）
    CSquare,    // 隅の辺方向の隣（C。8 つ）
    EdgeOther,  // 上記以外の辺のマス
};

// 隅の所有者。手番側から見た区分
enum class CornerOwner : std::uint8_t {
    Empty,     // 空き
    Own,       // 手番側の石
    Opponent,  // 相手の石
};

/*
{
  "責務": { "EdgeCornerWeights": "隅・X/C・辺の各 feature の weight を保持する。初期値であり、最終値は評価による調整で決める" },
  "フィールド": {
    "corner_gain": "今回の手で隅を取った時の加点（1 隅あたり）",
    "corner_concession": "新たに相手が隅へ打てるようになった数 1 つあたりの減点",
    "corner_denial": "相手が着手前に打てた隅を、着手後に打てなくした数 1 つあたりの加点",
    "corner_forcing": "着手後に手番側だけが打てる隅の数 1 つあたりの加点（隅の脅し）",
    "unsafe_xc": "隅が空の X/C を打ち、相手が着手後に隅へ打てる時の減点",
    "safe_xc": "安全な X/C（隅が既に埋まる、または相手が隅へ打てない）の加点",
    "corner_connected_edge": "隅から連続する同色の辺の石の差（手番側 - 相手）1 つあたりの加点",
    "edge_gap": "辺で両隣が埋まった空きマス 1 つあたりの減点",
    "dangerous_edge": "隅から連続しない手番側の辺の石（隣に空きがある）1 つあたりの減点",
    "edge_takeover": "相手が着手後に辺（隅を除く）へ打てる手 1 手あたりの減点"
  },
  "補足": [
    "既定値は初期値であり、最終値は評価による調整で決める。魔法の数で隠さずこの構造体に明示する",
    "全ての値は有限の実数であること（validate_edge_corner_config で検査する）"
  ]
}
*/
struct EdgeCornerWeights {
    double corner_gain{8.0};
    double corner_concession{10.0};
    double corner_denial{4.0};
    double corner_forcing{1.0};
    double unsafe_xc{6.0};
    double safe_xc{0.5};
    double corner_connected_edge{0.5};
    double edge_gap{0.5};
    double dangerous_edge{0.5};
    double edge_takeover{0.3};
};

/*
{
  "責務": { "EdgeCornerConfig": "隅・X/C・辺の評価器の識別子と weight を保持する。評価結果の再現に必要な設定をまとめる" },
  "フィールド": {
    "profile_id": "評価 profile の識別子（英数字と _ . - のみ。空は不可）",
    "profile_version": "評価 profile の版（1 以上）",
    "weights": "各 feature の weight"
  }
}
*/
struct EdgeCornerConfig {
    std::string profile_id{"edge_corner_v1"};
    std::uint32_t profile_version{1};
    EdgeCornerWeights weights{};
};

/*
{
  "責務": { "EdgeCornerContributions": "weight を掛けた寄与を項目ごとに保持する。合計が raw_score になる" },
  "フィールド": {
    "corner_gain": "隅を取る寄与（正）",
    "corner_concession": "隅を渡す寄与（負）",
    "corner_denial": "隅を打たせない寄与（正）",
    "corner_forcing": "隅の脅しの寄与（正）",
    "unsafe_xc": "危険な X/C の寄与（負）",
    "safe_xc": "安全な X/C の寄与（正）",
    "corner_connected_edge": "隅に連なる辺の寄与（符号は手番側の有利）",
    "edge_gap": "辺の空きの寄与（負）",
    "dangerous_edge": "危険な辺の石の寄与（負）",
    "edge_takeover": "相手の辺への手の寄与（負）"
  }
}
*/
struct EdgeCornerContributions {
    double corner_gain{0.0};
    double corner_concession{0.0};
    double corner_denial{0.0};
    double corner_forcing{0.0};
    double unsafe_xc{0.0};
    double safe_xc{0.0};
    double corner_connected_edge{0.0};
    double edge_gap{0.0};
    double dangerous_edge{0.0};
    double edge_takeover{0.0};
};

/*
{
  "責務": { "EdgeCornerInteraction": "他の評価（parity・終盤など）と組み合わせるための入力を保持する。この評価器では weight を持たない" },
  "フィールド": {
    "corner_race": "着手後に手番側が打てる隅の数 - 相手が打てる隅の数（正なら手番側が隅で有利）",
    "xc_safety": "X/C 着手の安全度。危険なら -1、安全なら 1、X/C 以外や判定不能なら 0",
    "edge_stability": "隅に連なる手番側の辺の石数 - 危険な辺の石数（大きいほど辺が安定する見込み）"
  },
  "補足": ["全て手番側から見た値。他の評価と足す時は呼び出し側が weight を決める"]
}
*/
struct EdgeCornerInteraction {
    int corner_race{0};
    int xc_safety{0};
    int edge_stability{0};
};

/*
{
  "責務": { "CandidateEdgeCorner": "候補手 1 手について、隅・X/C・辺の raw feature・寄与・score を保持する" },
  "フィールド": {
    "move": "候補手の位置",
    "category": "候補手のマスの区分（EdgeCategory）",
    "corner_gain": "今回の手で隅を取った数（0 か 1）",
    "own_corners_after": "着手後の手番側の隅の数",
    "opp_corners_after": "着手後の相手の隅の数",
    "opp_corner_access_before": "着手前に相手が打てる隅の数（診断用の基準）",
    "opp_corner_access_after": "着手後に相手が打てる隅の数",
    "own_corner_access_after": "着手後に手番側が打てる隅の数（相手の応手を挟まない近似）",
    "corner_concession": "着手前には相手が打てず、着手後に打てる隅の数",
    "corner_denial": "着手前には相手が打てたが、着手後に打てない隅の数",
    "corner_forcing": "着手後に手番側だけが打てる隅の数",
    "is_xc": "候補手が X か C か",
    "associated_corner": "候補手が X/C の時の対応する隅（それ以外は空）",
    "associated_corner_owner_after": "対応する隅の着手後の所有者（X/C 以外は Empty）",
    "xc_unsafe": "隅が着手前に空き、着手後に相手が隅へ打てる X/C か",
    "xc_safe": "安全な X/C か（隅が既に埋まる、または着手後に相手が隅へ打てない）",
    "corner_connected_own": "手番側の隅から連続する辺の石数（隅は含まない）",
    "corner_connected_opp": "相手の隅から連続する辺の石数（隅は含まない）",
    "edge_gap_count": "辺で両隣が埋まった空きマスの数（隅を含む辺の上で数える）",
    "dangerous_edge_count": "隅から連続せず、辺の上で隣に空きがある手番側の辺の石の数（EdgeOther のみ）",
    "edge_takeover_opp_moves": "着手後に相手が打てる辺の手の数（隅を除く）",
    "interaction": "他の評価と組み合わせるための入力",
    "contributions": "項目ごとの寄与",
    "raw_score": "寄与の合計。大きいほど手番側に良い",
    "score": "raw_score を ScoreValue として表した値（Heuristic・SideToMove・Estimated）"
  },
  "補足": ["全て手番側から見た値。隅の到達可能性は着手後の盤面で 1 手分だけ見る（探索はしない）"]
}
*/
struct CandidateEdgeCorner {
    Position move{};
    EdgeCategory category{EdgeCategory::None};
    int corner_gain{0};
    std::size_t own_corners_after{0};
    std::size_t opp_corners_after{0};
    std::size_t opp_corner_access_before{0};
    std::size_t opp_corner_access_after{0};
    std::size_t own_corner_access_after{0};
    std::size_t corner_concession{0};
    std::size_t corner_denial{0};
    std::size_t corner_forcing{0};
    bool is_xc{false};
    std::optional<Position> associated_corner;
    CornerOwner associated_corner_owner_after{CornerOwner::Empty};
    bool xc_unsafe{false};
    bool xc_safe{false};
    std::size_t corner_connected_own{0};
    std::size_t corner_connected_opp{0};
    std::size_t edge_gap_count{0};
    std::size_t dangerous_edge_count{0};
    std::size_t edge_takeover_opp_moves{0};
    EdgeCornerInteraction interaction{};
    EdgeCornerContributions contributions{};
    double raw_score{0.0};
    ScoreValue score{};
};

/*
{
  "責務": { "validate_edge_corner_config": "隅・X/C・辺の評価設定を検査し、不正なら例外にする（fail closed）" },
  "処理": [
    "profile_id が空でなく、英数字と _ . - だけからなることを確認する",
    "profile_version が 1 以上であることを確認する",
    "全 weight が有限であることを確認する"
  ],
  "引数": { "config": "検査する設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件のどれかに反する時" }
}
*/
void validate_edge_corner_config(const EdgeCornerConfig& config);

/*
{
  "責務": { "classify_edge_square": "マスを隅・X・C・辺の他のマス・内側のどれかに分類する（8x8 専用）" },
  "処理": [
    "四隅は Corner",
    "隅の斜め隣（1 か 6 の行と列の組）は XSquare",
    "隅の辺方向の隣（行か列が 0 か 7 で、もう一方が 1 か 6）は CSquare",
    "行か列が 0 か 7 のそれ以外は EdgeOther、その他は None"
  ],
  "引数": { "position": "分類するマス（row と col は 0 ～ 7）" },
  "戻り値": { "EdgeCategory": "マスの区分" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "row または col が 8 以上の時" }
}
*/
[[nodiscard]] EdgeCategory classify_edge_square(Position position);

/*
{
  "責務": { "evaluate_edge_corner_candidate": "指定した合法手 1 手を、隅・X/C・辺の観点から評価する" },
  "処理": [
    "設定と盤面を検査し、盤面が 8x8 で手が合法かを確かめる",
    "着手前後の盤面で、隅の所有・相手と手番側が打てる隅を数え、隅の譲渡・拒否・脅しを求める",
    "X/C の場合は対応する隅の状態から安全性を判定する",
    "着手後の盤面で、隅から連続する辺の石・辺の空き・危険な辺の石・相手の辺への手を数える",
    "寄与を weight で作り、raw_score と ScoreValue にする"
  ],
  "引数": {
    "board": "評価する局面の盤面（8x8）",
    "side": "手番のプレイヤー",
    "move": "評価する候補手",
    "config": "評価の設定"
  },
  "戻り値": { "CandidateEdgeCorner": "候補の raw feature・寄与・score" },
  "副作用": "なし（board は変更しない）",
  "エラー": {
    "std::invalid_argument": "盤面が 8x8 でない、設定が不正、または move が合法手でない時",
    "std::domain_error": "raw_score が有限でない時"
  },
  "補足": ["探索はしない。相手の応手は 1 手分の到達可能性だけを見る"]
}
*/
[[nodiscard]] CandidateEdgeCorner evaluate_edge_corner_candidate(
    const Board& board,
    Player side,
    Position move,
    const EdgeCornerConfig& config);

/*
{
  "責務": { "evaluate_edge_corner": "手番側の全合法手を隅・X/C・辺の観点から評価し、候補ごとの結果を返す" },
  "処理": [
    "設定と盤面を検査する",
    "rules::legal_moves で合法手を派生し、合法手の順序のまま候補ごとに評価する"
  ],
  "引数": {
    "board": "評価する局面の盤面（8x8）",
    "side": "手番のプレイヤー",
    "config": "評価の設定"
  },
  "戻り値": { "vector<CandidateEdgeCorner>": "合法手ごとの評価。合法手が無い時は空" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面・設定が不正な時", "std::domain_error": "raw_score が有限でない時" }
}
*/
[[nodiscard]] std::vector<CandidateEdgeCorner> evaluate_edge_corner(
    const Board& board,
    Player side,
    const EdgeCornerConfig& config);

/*
{
  "責務": { "select_best_edge_corner_candidate": "評価結果のうち raw_score が最大の候補の添字を返す" },
  "処理": ["先頭から見て、raw_score が最大で最初に現れた候補を選ぶ（同点は先頭を優先する）"],
  "引数": { "candidates": "evaluate_edge_corner の結果" },
  "戻り値": { "optional<size_t>": "候補の添字。候補が無い時は空" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::optional<std::size_t> select_best_edge_corner_candidate(
    const std::vector<CandidateEdgeCorner>& candidates);

/*
{
  "責務": { "edge_corner_diagnostics": "候補 1 手の隅・X/C・辺の診断を、inspect 用のキーと文字列の組にする（edge_corner.* の名前）" },
  "処理": [
    "区分・隅の数・到達可能な隅の数・X/C の状態・辺の連結・空き・危険・相手の辺への手を edge_corner.* の名前で並べる",
    "寄与（edge_corner.contribution.*）と interaction の入力を並べる",
    "数値は小数点以下 6 桁の固定書式、整数はそのまま出す",
    "最後に edge_corner.score を付ける"
  ],
  "引数": { "evaluation": "診断する候補の評価結果" },
  "戻り値": { "vector<AIDiagnostic>": "キーと値の組（キーの順は上の順）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<AIDiagnostic> edge_corner_diagnostics(const CandidateEdgeCorner& evaluation);

}  // namespace kadoka::othello::edge_corner
