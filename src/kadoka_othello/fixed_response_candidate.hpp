#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "kadoka_othello/book_proposal.hpp"
#include "kadoka_othello/candidate_score_bundle.hpp"
#include "kadoka_othello/custom_opening_book.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::fixed_response_candidate {

// 固定応答候補の書式の識別子（#68）
inline constexpr const char* kFixedResponseCandidateFormat = "kadoka.fixed_response_candidate.v1";

/*
{
  "責務": { "CandidateDecision": "固定応答候補を採用するかを表す（#68）" },
  "処理": [
    "accept は全ての閾値を満たし、差分 Book の候補にできる",
    "hold は閾値を満たさない。評価を増やせば再判定できる",
    "reject は bundle が使えない、または合法手でないなど、恒久的に採用しない"
  ]
}
*/
enum class CandidateDecision : std::uint8_t {
    Accept,
    Hold,
    Reject,
};

/*
{
  "責務": { "candidate_decision_name": "CandidateDecision を JSON 用の文字列にする（#68）" },
  "引数": { "decision": "判定" },
  "戻り値": { "string": "accept・hold・reject のいずれか" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
[[nodiscard]] std::string candidate_decision_name(CandidateDecision decision);

/*
{
  "責務": { "CandidatePolicy": "固定応答候補の採用の閾値を保持する。既定は厳しめに置き、頻出局面だからといって緩めない（#68）" },
  "フィールド": {
    "min_confidence": "完了した engine のうち consensus 手を最善とした割合（agreement）の下限",
    "max_disagreement": "engine 間の不一致（1 - agreement）の上限",
    "max_regret": "提案手の engine ごとの regret の最大（regret_max）の上限",
    "min_regret_margin": "提案手と 2 位の手の regret の中央値の差の下限（2 位が無い時は判定しない）",
    "allow_partial": "partial の bundle から候補を作ってよいか。false なら hold にする"
  },
  "補足": ["暫定の既定値。変えた時は検査の期待値を同時に更新する"]
}
*/
struct CandidatePolicy {
    double min_confidence{0.8};
    double max_disagreement{0.25};
    double max_regret{0.5};
    double min_regret_margin{0.05};
    bool allow_partial{false};
};

/*
{
  "責務": { "CandidateSource": "候補の由来を表す。route・データ・版・正準形の局面を持つ（#68）" },
  "フィールド": {
    "route_id": "候補を作った route の識別子（空は不可）",
    "candidate_version": "候補の版（空は不可）。同じ入力なら同じ版を付ける",
    "source_ids": "由来の dataset・game の識別子の一覧（監査用）",
    "position": "正準形の局面の同一性。serialize した文字列が bundle の局面キーと一致する必要がある"
  }
}
*/
struct CandidateSource {
    std::string route_id;
    std::string candidate_version;
    std::vector<std::string> source_ids;
    PositionIdentity position;
};

/*
{
  "責務": { "FixedResponseCandidate": "frontier 局面の再評価から作る固定応答候補 1 件。評価の証跡と判定を保持する（#68）" },
  "フィールド": {
    "position_key": "局面キー（bundle と同じ）",
    "proposed_move": "提案する固定手（正準形の座標。合法手であることを検証済み）",
    "route_id": "route の識別子",
    "source_ids": "由来の dataset・game の識別子",
    "evaluator_versions": "engine ごとの『engine_id@engine_version|search_config』の一覧（engine_id の昇順）",
    "score": "順位ベースの値。評価した engine ごとの 1 / 順位 の平均（生の評価値の平均は使わない）",
    "disagreement": "engine 間の不一致（1 - agreement）",
    "confidence": "agreement（完了した engine のうち提案手を最善とした割合）",
    "regret_margin": "2 位の手との regret の中央値の差。exact の時は exact の値の差",
    "exact": "exact endgame の完全読みから決めた手か",
    "candidate_version": "候補の版",
    "position": "正準形の局面の同一性（差分 Book の作成に使う）",
    "decision": "accept・hold・reject のどれか",
    "reasons": "hold・reject の理由コードの一覧。accept なら空"
  }
}
*/
struct FixedResponseCandidate {
    std::string position_key;
    Position proposed_move{};
    std::string route_id;
    std::vector<std::string> source_ids;
    std::vector<std::string> evaluator_versions;
    double score{0.0};
    double disagreement{1.0};
    double confidence{0.0};
    double regret_margin{0.0};
    bool exact{false};
    std::string candidate_version;
    PositionIdentity position;
    CandidateDecision decision{CandidateDecision::Hold};
    std::vector<std::string> reasons;
};

/*
{
  "責務": { "build_fixed_response_candidate": "bundle から固定応答候補を 1 件作る。Champion は使わず、評価の値だけで判定する（#68）" },
  "処理": [
    "入力を検査する（route_id・candidate_version が空、局面キーと position が一致しない時は invalid_argument）",
    "exact の完全読みがあれば、その最善手（同点は位置が小さい方）を提案手にし、confidence を 1 にする（exact 優先）",
    "exact が無ければ bundle の unresolved は reject、partial は policy.allow_partial が偽なら hold にする",
    "consensus_move が無ければ hold（no_consensus）、合法手に無ければ reject（illegal_move）",
    "agreement が下限未満なら hold（low_confidence）、不一致が上限超なら hold（high_disagreement）",
    "提案手の regret_max が上限を超えたら hold（regret_over_limit）",
    "2 位の手の regret の中央値との差が下限未満なら hold（small_regret_margin）",
    "理由が 1 つも無ければ accept にする。不一致を多数決で消さず、閾値で判定する"
  ],
  "引数": {
    "bundle": "候補スコア bundle（正準形の局面と合法手）",
    "source": "候補の由来",
    "policy": "採用の閾値"
  },
  "戻り値": { "FixedResponseCandidate": "候補。decision と reasons に判定を入れる" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "route_id・candidate_version が空、または局面キーと position の対応が合わない時" }
}
*/
[[nodiscard]] FixedResponseCandidate build_fixed_response_candidate(
    const candidate_score::CandidateScoreBundle& bundle,
    const CandidateSource& source,
    const CandidatePolicy& policy);

/*
{
  "責務": { "DiffBookPlan": "accept された候補から作る差分 Book の材料。Champion を変えず、無条件の上書きもしない（#68）" },
  "フィールド": {
    "entries": "差分 Book に入れる source entry（accept で、Champion に無い局面だけ）",
    "conflicts": "Champion に別の手の entry がある局面の position key。上書きせず保留にする",
    "skipped": "accept でない候補の position key。または同じ局面で手が割れた候補の position key"
  },
  "補足": ["entries は compile_runtime_book に渡すと、合法性と局面キーの重複が検査される"]
}
*/
struct DiffBookPlan {
    std::vector<custom_book::SourceEntry> entries;
    std::vector<std::string> conflicts;
    std::vector<std::string> skipped;
};

/*
{
  "責務": { "build_diff_book_plan": "候補の一覧から差分 Book の材料を作る。既存 entry は上書きしない（#68）" },
  "処理": [
    "accept 以外の候補は skipped に入れる",
    "同じ局面で手が 2 種類以上ある accept 候補は、全部 skipped に入れる（勝者を選ばない）",
    "Champion に同じ局面で別の手の entry があれば conflicts に入れ、entries には入れない",
    "Champion に同じ手の entry がある局面は entries に入れない（変更なし）",
    "残った候補を、局面キーの昇順で entries にする。entry の origin は promoted、trust は exact なら exact、それ以外は searched"
  ],
  "引数": {
    "candidates": "固定応答候補の一覧",
    "champion": "Champion の局面キーから entry への読み取り専用の対応",
    "parent_book_version": "差分の親になる Book の版（空可）",
    "generation": "entry を作る世代番号"
  },
  "戻り値": { "DiffBookPlan": "差分 Book の材料" },
  "副作用": "なし"
}
*/
[[nodiscard]] DiffBookPlan build_diff_book_plan(
    const std::vector<FixedResponseCandidate>& candidates,
    const std::map<std::string, book_proposal::ChampionEntryView>& champion,
    const std::string& parent_book_version,
    std::uint64_t generation);

/*
{
  "責務": { "fixed_response_candidate_to_json": "候補を kadoka.fixed_response_candidate.v1 の JSON 文字列にする（#68）" },
  "引数": { "candidate": "候補" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定。同じ入力なら同じ文字列）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string fixed_response_candidate_to_json(const FixedResponseCandidate& candidate);

}  // namespace kadoka::othello::fixed_response_candidate
