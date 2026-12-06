#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "kadoka_othello/candidate_score_bundle.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::book_proposal {

// Book 提案の書式の識別子（#287）
inline constexpr const char* kBookProposalFormat = "kadoka.book_proposal.v1";

/*
{
  "責務": { "ProposalType": "提案が Champion の book に対して何をするかを表す（#287）" },
  "処理": [
    "add は Champion に無い局面への新しい固定手",
    "supersede は promoted の entry を別の手に置き換える（#483 の手続きが必要）",
    "retire は entry を外す（現在の生成では作らない。書式のために予約）"
  ]
}
*/
enum class ProposalType : std::uint8_t {
    Add,
    Supersede,
    Retire,
};

/*
{
  "責務": { "Eligibility": "提案が昇格の候補として使えるかを表す（#287）" },
  "処理": [
    "eligible は全条件を満たす。昇格の審査（#70 の gate）へ渡せる",
    "hold は条件を満たさないが、データを足せば再評価できる",
    "reject は seed の保護など、恒久的に採用しない"
  ]
}
*/
enum class Eligibility : std::uint8_t {
    Eligible,
    Hold,
    Reject,
};

/*
{
  "責務": { "proposal_type_name": "ProposalType を JSON 用の文字列にする（#287）" },
  "引数": { "type": "提案の種類" },
  "戻り値": { "string": "add・supersede・retire のいずれか" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
[[nodiscard]] std::string proposal_type_name(ProposalType type);

/*
{
  "責務": { "eligibility_name": "Eligibility を JSON 用の文字列にする（#287）" },
  "引数": { "eligibility": "適格性" },
  "戻り値": { "string": "eligible・hold・reject のいずれか" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
[[nodiscard]] std::string eligibility_name(Eligibility eligibility);

/*
{
  "責務": { "ChampionEntryView": "Champion の book の 1 entry を読み取り専用で表す（#287）" },
  "フィールド": {
    "move": "正準形の座標での固定手",
    "seed_locked": "seed の定石から固定された entry なら true（変更には hard reject）",
    "entry_id": "entry の識別子"
  }
}
*/
struct ChampionEntryView {
    Position move{};
    bool seed_locked{false};
    std::string entry_id;
};

/*
{
  "責務": { "ProposalProfile": "提案の適格性の閾値を保持する。頻出局面だからといって緩めない（#287）" },
  "フィールド": {
    "min_agreement": "consensus を支持する完了 engine の割合の下限（confidence の代わりに使う）",
    "max_regret": "提案手の regret の最大値の上限（engine ごと最大）",
    "max_disagreement": "engine 間の不一致（1 - agreement）の上限",
    "max_unresolved_reasons": "partial の bundle で許す未完了理由の数の上限"
  }
}
*/
struct ProposalProfile {
    double min_agreement{0.8};
    double max_regret{0.5};
    double max_disagreement{0.25};
    std::size_t max_unresolved_reasons{1};
};

/*
{
  "責務": { "ProposalContext": "提案を作る時点の Champion の状態と安全に関する監査結果を保持する（#287）" },
  "フィールド": {
    "champion_checksum": "現在の Champion の book の checksum。bundle の版と違えば stale",
    "generation": "提案を作る世代番号",
    "champion": "局面キーから Champion の entry への読み取り専用の対応",
    "worst_reply_risk": "局面キーごとの最悪応手の危険フラグ（#480 の監査結果。true なら hold）"
  }
}
*/
struct ProposalContext {
    std::string champion_checksum;
    std::uint64_t generation{0};
    std::map<std::string, ChampionEntryView> champion;
    std::map<std::string, bool> worst_reply_risk;
};

/*
{
  "責務": { "BookProposal": "Champion とは別の提案 artifact の 1 件（#287）" },
  "フィールド": {
    "proposal_id": "提案の識別子（局面キーと手から決まる）",
    "base_champion_checksum": "提案を作った時点の Champion の checksum",
    "position_key": "局面キー",
    "proposed_move": "提案する固定手（正準形の座標）",
    "score_bundle_ref": "根拠の bundle の参照（局面キーと book の版）",
    "type": "add・supersede・retire",
    "eligibility": "eligible・hold・reject",
    "reasons": "hold・reject の理由コードの一覧。eligible なら空",
    "created_generation": "作られた世代番号"
  },
  "補足": ["提案の生成は Champion を変えない。昇格は #70 の gate と #289 の atomic promotion の範囲"]
}
*/
struct BookProposal {
    std::string proposal_id;
    std::string base_champion_checksum;
    std::string position_key;
    Position proposed_move{};
    std::string score_bundle_ref;
    ProposalType type{ProposalType::Add};
    Eligibility eligibility{Eligibility::Hold};
    std::vector<std::string> reasons;
    std::uint64_t created_generation{0};
};

/*
{
  "責務": { "make_proposal": "bundle から Book 提案を 1 件作る。Champion は変更しない（#287）" },
  "処理": [
    "seed_locked の entry と同じ局面なら reject（seed_locked_conflict）",
    "bundle の版が Champion の checksum と違えば hold（stale_base）、unresolved なら reject（bundle_unresolved）",
    "consensus が無ければ hold（no_consensus）",
    "Champion に同じ手があれば hold（unchanged）、別の手の promoted entry があれば supersede として hold（supersede_flow_pending）、無ければ add にする",
    "partial は未完了理由の数が上限以下の時だけ通す（partial_over_limit）",
    "agreement・提案手の regret の最大・disagreement・最悪応手の危険フラグを閾値と比べ、超えたら hold にする",
    "理由が 1 つも無ければ eligible にする"
  ],
  "引数": { "bundle": "候補スコア bundle", "context": "Champion の状態と監査結果", "profile": "閾値" },
  "戻り値": { "BookProposal": "提案。Champion は変わらない" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "局面キーが空、または bundle に合法手が無い時" }
}
*/
[[nodiscard]] BookProposal make_proposal(
    const candidate_score::CandidateScoreBundle& bundle,
    const ProposalContext& context,
    const ProposalProfile& profile);

/*
{
  "責務": { "resolve_conflicts": "同じ局面に対する提案の衝突を解決する。勝者は選ばず、矛盾する提案は全て hold にする（#287）" },
  "処理": [
    "局面キーと手で並べ、同じ局面・同じ手の重複は 1 件にする（proposal_id の小さい方を残す）",
    "同じ局面で手が 2 種類以上ある提案は、reject 以外を hold（conflicting_proposals）にする",
    "同じ局面の提案で base_champion_checksum が 1 つでも違えば、その局面の提案は stale として hold にする（stale_base）"
  ],
  "引数": { "proposals": "提案の一覧" },
  "戻り値": { "vector<BookProposal>": "衝突を解決した提案（局面キー・手の昇順）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<BookProposal> resolve_conflicts(std::vector<BookProposal> proposals);

/*
{
  "責務": { "ProposalDiff": "eligible な提案を Champion に適用した場合の差分を、機械可読な形で保持する（#287）" },
  "フィールド": {
    "added": "追加される局面キー",
    "changed": "置き換えられる局面キー（supersede）",
    "retired": "外される局面キー",
    "untouched": "Champion のうち変わらない局面キー"
  },
  "補足": ["差分は eligible の提案だけで作る。hold と reject は差分に入れない"]
}
*/
struct ProposalDiff {
    std::vector<std::string> added;
    std::vector<std::string> changed;
    std::vector<std::string> retired;
    std::vector<std::string> untouched;
};

/*
{
  "責務": { "diff_against_champion": "eligible な提案の差分を Champion と比べて作る（#287）" },
  "処理": [
    "eligible の add を added、supersede を changed、retire を retired に入れる",
    "Champion の局面のうち差分に入らないものを untouched に入れる",
    "各一覧は局面キーの昇順にする"
  ],
  "引数": { "champion": "Champion の entry（読み取り専用）", "proposals": "衝突解決済みの提案" },
  "戻り値": { "ProposalDiff": "差分" },
  "副作用": "なし"
}
*/
[[nodiscard]] ProposalDiff diff_against_champion(
    const std::map<std::string, ChampionEntryView>& champion,
    const std::vector<BookProposal>& proposals);

/*
{
  "責務": { "proposal_diff_to_json": "差分を kadoka.book_proposal.v1 の diff の JSON 文字列にする（#287）" },
  "引数": { "diff": "差分" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string proposal_diff_to_json(const ProposalDiff& diff);

}  // namespace kadoka::othello::book_proposal
