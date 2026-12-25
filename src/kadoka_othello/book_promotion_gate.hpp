#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "kadoka_othello/dan_strength_gate.hpp"

namespace kadoka::othello::book_gate {

// Book 昇格 gate の判定規則の版。判定規則を変えたら版を上げる（#70）
inline constexpr const char* kBookPromotionGateVersion = "book_promotion_gate.v1";

// Book 昇格 gate の報告形式の識別子（JSON の format 欄）（#70）
inline constexpr const char* kBookPromotionReportFormat = "kadoka.book_promotion_gate.v1";

/*
{
  "責務": { "RouteStats": "1 つの route（牛定石・飛び出し牛など）の、候補の視点での対局成績と Book の使われ方を保持する（#70）" },
  "フィールド": {
    "games": "route の対局数。0 の時は判定に使えない",
    "score_rate": "候補の得点率（勝ち 1・引き分け 0.5・負け 0。0〜1）",
    "book_coverage": "route の局面のうち Book に命中した割合（0〜1）。coverage 増加の検査に使う",
    "mean_book_plies": "Book 内の平均滞在手数（0 以上の有限値）",
    "first_offbook_rate": "Book から初めて非命中になった対局の割合（0〜1）",
    "offbook_games": "非命中の後（first-offbook の後）を持つ対局数。fallback が打った対局",
    "offbook_score_rate": "非命中の後の対局での候補の得点率（0〜1）。offbook_games が 0 の時は無視する",
    "major_blunder_rate": "大悪手（大幅な eval 低下）を打った割合（0〜1）",
    "mean_disc_diff": "候補の平均石差（参考値。有限値）"
  },
  "補足": ["割合は 0〜1 の有限値。範囲外は検査で拒否する"]
}
*/
struct RouteStats {
    std::size_t games{0};
    double score_rate{0.0};
    double book_coverage{0.0};
    double mean_book_plies{0.0};
    double first_offbook_rate{0.0};
    std::size_t offbook_games{0};
    double offbook_score_rate{0.0};
    double major_blunder_rate{0.0};
    double mean_disc_diff{0.0};
};

/*
{
  "責務": { "BookEvidence": "Champion Book と Candidate Book の比較に使う判定材料を保持する（#70）" },
  "フィールド": {
    "pinned_champion_checksum": "Champion Book の固定した content_checksum（比較の前に決めておく値）",
    "pinned_candidate_checksum": "Candidate Book の固定した content_checksum",
    "loaded_champion_checksum": "評価の実行で実際に読んだ Champion Book の content_checksum",
    "loaded_candidate_checksum": "評価の実行で実際に読んだ Candidate Book の content_checksum",
    "champion_fallback_id": "Champion 側の fallback model の識別子（Book と分けて記録する）",
    "candidate_fallback_id": "Candidate 側の fallback model の識別子。Book だけを変えた時は Champion と同じ",
    "routes": "route 名から、Champion と Candidate の RouteStats への対応",
    "frontier_holdout": "holdout frontier 上の候補対 Champion の対戦成績（paired A/B）。学習に使った局面とは別",
    "training_positions": "Candidate の学習・調整に使った局面キーの集合",
    "holdout_positions": "holdout frontier の局面キーの集合。training_positions と交わってはならない",
    "global_benchmark": "global fallback benchmark 上の候補対 Champion の対戦成績",
    "p95_think_us": "候補の p95 思考時間（マイクロ秒）。未計測なら空"
  },
  "補足": ["loaded と pinned が一致しないと version 固定の検査で不合格になる"]
}
*/
struct BookEvidence {
    std::string pinned_champion_checksum;
    std::string pinned_candidate_checksum;
    std::string loaded_champion_checksum;
    std::string loaded_candidate_checksum;
    std::string champion_fallback_id;
    std::string candidate_fallback_id;
    std::map<std::string, RouteStats> champion_routes;
    std::map<std::string, RouteStats> candidate_routes;
    dan_gate::MatchStat frontier_holdout;
    std::set<std::string> training_positions;
    std::set<std::string> holdout_positions;
    dan_gate::MatchStat global_benchmark;
    std::optional<double> p95_think_us;
};

/*
{
  "責務": { "BookGateProfile": "Book 昇格 gate の判定規則と閾値を保持する。profile ごとに固定し、報告に版を残す（#70）" },
  "フィールド": {
    "version": "判定規則の版。報告に必ず残す",
    "required_routes": "必須の route。Champion と Candidate の両方に必要。既定は牛定石・飛び出し牛・野うさぎ・先行対牛",
    "min_route_games": "route ごとの最小対局数。未満は insufficient_evidence",
    "min_offbook_games": "非命中の後の対局の最小数。未満は insufficient_evidence",
    "min_holdout_games": "holdout frontier の最小対局数。未満は insufficient_evidence",
    "min_frontier_gain": "holdout frontier の得点率が 0.5 を上回る最小の差。0.5 + この値 以上を要求する",
    "max_route_score_drop": "route ごとの得点率の Champion からの低下の上限（絶対値）",
    "max_offbook_score_drop": "非命中の後の得点率の Champion からの低下の上限（絶対値）",
    "max_blunder_increase": "route ごとの大悪手率の Champion からの増加の上限（絶対値）。既定 0 は増やさないことを要求する",
    "global_margin": "global benchmark の非劣性の余裕。得点率が 0.5 - この値 以上であることを要求する",
    "max_p95_think_us": "p95 思考時間の上限（マイクロ秒）。未設定なら latency は不合格（計測前は通さない）"
  },
  "補足": ["既定値は初期値。実測後に見直すときは version を上げる。閾値は validate_profile で有限値・範囲を検査する"]
}
*/
struct BookGateProfile {
    std::string version{kBookPromotionGateVersion};
    std::vector<std::string> required_routes{"牛定石", "飛び出し牛", "野うさぎ", "先行対牛"};
    std::size_t min_route_games{50};
    std::size_t min_offbook_games{20};
    std::size_t min_holdout_games{200};
    double min_frontier_gain{0.02};
    double max_route_score_drop{0.02};
    double max_offbook_score_drop{0.02};
    double max_blunder_increase{0.0};
    double global_margin{0.02};
    std::optional<double> max_p95_think_us;
};

/*
{
  "責務": { "BookGateCheck": "1 つの判定条件の結果を保持する（#70）" },
  "フィールド": {
    "name": "判定条件の名前（version_pinned・route_regression など。報告と設計書で一致させる）",
    "route": "判定した route の名前。route に依らない条件は空",
    "passed": "条件を満たせば true",
    "reason": "不合格の機械可読な理由コード（空なら合格）",
    "detail": "人が読むための補足（数値の内訳）"
  },
  "補足": ["reason は insufficient_evidence・version_unpinned・fallback_unrecorded・holdout_leaked・route_regressed・route_blunder_increased・offbook_regressed・coverage_without_score_gain・frontier_not_improved・global_regressed・latency_over_budget・latency_unmeasured のいずれか"]
}
*/
struct BookGateCheck {
    std::string name;
    std::string route;
    bool passed{false};
    std::string reason;
    std::string detail;
};

/*
{
  "責務": { "BookGateReport": "Book 昇格 gate の判定結果を保持する。failed が 1 件でもあれば昇格させない（#70）" },
  "フィールド": {
    "promotable": "全条件を満たせば true。false なら Candidate Book を昇格させない（hard fail）",
    "profile_version": "使った判定規則の版",
    "checks": "判定条件ごとの結果",
    "failed": "不合格の条件の機械可読な理由コードの一覧（重複は除く。合格なら空）"
  },
  "補足": ["#41 の apply_decision へ渡す判定の reasons には failed をそのまま使える（to_promotion_reasons）"]
}
*/
struct BookGateReport {
    bool promotable{false};
    std::string profile_version;
    std::vector<BookGateCheck> checks;
    std::vector<std::string> failed;
};

/*
{
  "責務": { "validate_book_gate_profile": "閾値が有限で範囲内かを確かめ、外れていれば例外にする（#70）" },
  "処理": [
    "割合・差の閾値（min_frontier_gain・max_route_score_drop・max_offbook_score_drop・max_blunder_increase・global_margin）が有限で 0〜1 の範囲にあることを確かめる",
    "max_p95_think_us を設定する時は有限で 0 より大きいことを確かめる",
    "required_routes が空でなく、重複が無いことを確かめる",
    "version が空でないことを確かめる"
  ],
  "引数": { "profile": "検査する判定規則" },
  "戻り値": { "void": "なし" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "閾値が有限でない・範囲外・route が空か重複・version が空の時" }
}
*/
void validate_book_gate_profile(const BookGateProfile& profile);

/*
{
  "責務": { "evaluate_book_promotion_gate": "Champion Book と Candidate Book の証拠を profile と比べ、昇格可否と理由を返す（#70）" },
  "処理": [
    "version 固定: 固定した checksum と実際に読んだ checksum が両方一致し、空でないことを確かめる",
    "fallback の記録: Champion と Candidate の fallback model の識別子が空でないことを確かめる（Book と model の変更を分けて追跡する）",
    "holdout 隔離: holdout frontier の局面と学習に使った局面が交わらないことを確かめる",
    "route の揃い: required_routes が Champion と Candidate の両方にあることを確かめる（無ければ insufficient_evidence）",
    "route ごと: 対局数が足りるか確かめ、得点率の低下が上限以下かを確かめる（全体平均では隠さない）",
    "route ごと: 非命中の後の対局の得点率の低下が上限以下かを確かめ、大悪手率の増加が上限以下かを確かめる",
    "coverage: Book coverage が増えたのに holdout frontier の得点率が 0.5 を超えない時は、coverage だけの増加として不合格にする",
    "holdout frontier: 候補の得点率が 0.5 + min_frontier_gain 以上であることを確かめる（改善の確認）",
    "global benchmark: 候補の得点率が 0.5 - global_margin 以上であることを確かめる",
    "latency: p95 思考時間が上限以下であることを確かめる（未計測・上限未設定は不合格）",
    "全条件を満たす時だけ promotable にする。確認は全部行い、途中で止めない"
  ],
  "引数": {
    "profile": "判定規則。呼ぶ前に validate_book_gate_profile で検査される",
    "evidence": "Book の比較に使う判定材料"
  },
  "戻り値": { "BookGateReport": "判定結果。failed は機械可読な理由の一覧" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "profile の閾値が不正な時、対戦成績の内訳（games と勝ち負け引き分けの和）が一致しない時、割合が有限でない・0〜1 の範囲外の時" },
  "補足": ["対局の成績は候補の視点で持つ。Book に命中しない局面は fallback が打つ前提で、非命中の後の対局を別に数える"]
}
*/
[[nodiscard]] BookGateReport evaluate_book_promotion_gate(
    const BookGateProfile& profile,
    const BookEvidence& evidence);

/*
{
  "責務": { "to_promotion_reasons": "gate の報告を #41 の PromotionDecision.reasons に入れる文字列の一覧にする（#70・#5 への接続）" },
  "処理": [
    "promotable なら book_gate:passed の 1 件を返す",
    "promotable でなければ failed の各理由コードを book_gate:<理由> の形にして返す"
  ],
  "引数": { "report": "Book 昇格 gate の判定結果" },
  "戻り値": { "vector<string>": "判定の理由の一覧。promoted と合わせて PromotionDecision に入れる" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<std::string> to_promotion_reasons(const BookGateReport& report);

/*
{
  "責務": { "book_gate_report_to_json": "判定結果を kadoka.book_promotion_gate.v1 の JSON 文字列にする（昇格・棄却の理由を機械可読に残す・#70）" },
  "処理": [
    "format・profile_version・promotable・failed・checks の順に固定の順序で書く",
    "checks は name・route・passed・reason・detail を書く"
  ],
  "引数": { "report": "判定結果" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string book_gate_report_to_json(const BookGateReport& report);

}  // namespace kadoka::othello::book_gate
