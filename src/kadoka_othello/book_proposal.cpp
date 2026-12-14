#include "kadoka_othello/book_proposal.hpp"

#include <algorithm>
#include <set>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello::book_proposal {

namespace {

// 位置の順序（行優先）
bool pos_less(const Position& a, const Position& b) {
    return a.row != b.row ? a.row < b.row : a.col < b.col;
}

bool pos_equal(const Position& a, const Position& b) {
    return a.row == b.row && a.col == b.col;
}

// FNV-1a 64 bit。提案の識別子に使う（版が変わるまで値は変わらない）
std::string fnv_hex(const std::string& text) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const unsigned char byte : text) {
        hash ^= byte;
        hash *= 0x100000001b3ULL;
    }
    std::ostringstream out;
    out << std::hex;
    out.width(16);
    out.fill('0');
    out << hash;
    return out.str();
}

// 提案の一覧を JSON の配列の文字列にする
std::string strings_json(const std::vector<std::string>& items) {
    std::string out = "[";
    for (std::size_t i = 0; i < items.size(); ++i) {
        out += (i == 0 ? "" : ", ") + json_quote(items[i]);
    }
    return out + "]";
}

}  // namespace

/*
{
  "責務": { "proposal_type_name": "ProposalType を JSON 用の文字列にする（#287）" },
  "引数": { "type": "提案の種類" },
  "戻り値": { "string": "add・supersede・retire のいずれか" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
std::string proposal_type_name(ProposalType type) {
    switch (type) {
        case ProposalType::Add: return "add";
        case ProposalType::Supersede: return "supersede";
        case ProposalType::Retire: return "retire";
    }
    throw std::invalid_argument("book proposal: 未知の提案の種類です");
}

/*
{
  "責務": { "eligibility_name": "Eligibility を JSON 用の文字列にする（#287）" },
  "引数": { "eligibility": "適格性" },
  "戻り値": { "string": "eligible・hold・reject のいずれか" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
std::string eligibility_name(Eligibility eligibility) {
    switch (eligibility) {
        case Eligibility::Eligible: return "eligible";
        case Eligibility::Hold: return "hold";
        case Eligibility::Reject: return "reject";
    }
    throw std::invalid_argument("book proposal: 未知の適格性です");
}

/*
{
  "責務": { "make_proposal": "bundle から Book 提案を 1 件作る。Champion は変更しない（#287）" },
  "処理": [
    "seed_locked の entry と同じ局面なら reject（seed_locked_conflict）",
    "bundle が unresolved なら reject（bundle_unresolved）。版が違えば stale_base で hold",
    "consensus が無ければ hold（no_consensus）",
    "Champion に同じ手があれば hold（unchanged）、別の手の entry があれば supersede として hold（supersede_flow_pending）、無ければ add",
    "partial は未完了理由の数が上限以下の時だけ通す（partial_over_limit）",
    "提案手の評価数・regret の最大・agreement・disagreement・最悪応手の危険を閾値と比べ、超えたら hold にする",
    "reject が無く理由も無ければ eligible にする"
  ],
  "引数": { "bundle": "候補スコア bundle", "context": "Champion の状態と監査結果", "profile": "閾値" },
  "戻り値": { "BookProposal": "提案。Champion は変わらない" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "局面キーが空、または bundle に合法手が無い時" }
}
*/
BookProposal make_proposal(
    const candidate_score::CandidateScoreBundle& bundle,
    const ProposalContext& context,
    const ProposalProfile& profile) {
    if (bundle.position_key.empty() || bundle.legal_moves.empty()) {
        throw std::invalid_argument("book proposal: 局面キーまたは合法手が空です");
    }
    BookProposal p;
    p.position_key = bundle.position_key;
    p.base_champion_checksum = context.champion_checksum;
    p.score_bundle_ref = bundle.position_key + "@" + bundle.book_version;
    p.created_generation = context.generation;
    p.proposed_move = bundle.consensus_move.value_or(bundle.legal_moves.front());
    p.proposal_id = "prop-" + fnv_hex(p.position_key + "|" + std::to_string(p.proposed_move.row) + "," +
                                      std::to_string(p.proposed_move.col));

    bool reject = false;
    auto hold = [&](const std::string& reason) { p.reasons.push_back(reason); };

    // seed の保護と unresolved は恒久的に採用しない
    const auto champion_it = context.champion.find(p.position_key);
    if (champion_it != context.champion.end() && champion_it->second.seed_locked) {
        reject = true;
        hold("seed_locked_conflict");
    }
    if (bundle.status == candidate_score::BundleStatus::Unresolved) {
        reject = true;
        hold("bundle_unresolved");
    }
    if (bundle.book_version != context.champion_checksum) {
        hold("stale_base");
    }

    if (!bundle.consensus_move.has_value()) {
        hold("no_consensus");
    }

    // 追加か置き換えか、変わらないか
    p.type = ProposalType::Add;
    if (champion_it != context.champion.end()) {
        if (pos_equal(champion_it->second.move, p.proposed_move)) {
            hold("unchanged");
        } else {
            p.type = ProposalType::Supersede;
            hold("supersede_flow_pending");
        }
    }

    if (bundle.status == candidate_score::BundleStatus::Partial &&
        bundle.unresolved_reasons.size() > profile.max_unresolved_reasons) {
        hold("partial_over_limit");
    }

    // 提案手の評価の質
    const candidate_score::MoveScore* score = nullptr;
    for (const auto& m : bundle.moves) {
        if (pos_equal(m.move, p.proposed_move)) score = &m;
    }
    if (score == nullptr || score->evaluated_engines == 0) {
        hold("unevaluated");
    } else if (score->regret_max > profile.max_regret) {
        hold("regret_over_limit");
    }
    if (bundle.agreement < profile.min_agreement) {
        hold("low_agreement");
    }
    if (bundle.disagreement > profile.max_disagreement) {
        hold("disagreement_over_limit");
    }

    // 最悪応手の危険（#480 の監査）が立っている局面は採用しない
    const auto risk = context.worst_reply_risk.find(p.position_key);
    if (risk != context.worst_reply_risk.end() && risk->second) {
        hold("worst_reply_risk");
    }

    if (reject) {
        p.eligibility = Eligibility::Reject;
    } else {
        p.eligibility = p.reasons.empty() ? Eligibility::Eligible : Eligibility::Hold;
    }
    return p;
}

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
std::vector<BookProposal> resolve_conflicts(std::vector<BookProposal> proposals) {
    std::sort(proposals.begin(), proposals.end(), [](const BookProposal& a, const BookProposal& b) {
        if (a.position_key != b.position_key) return a.position_key < b.position_key;
        if (!pos_equal(a.proposed_move, b.proposed_move)) return pos_less(a.proposed_move, b.proposed_move);
        return a.proposal_id < b.proposal_id;
    });

    // 同じ局面・同じ手の重複は 1 件にする
    std::vector<BookProposal> unique;
    for (auto& p : proposals) {
        if (!unique.empty() && unique.back().position_key == p.position_key &&
            pos_equal(unique.back().proposed_move, p.proposed_move)) {
            continue;
        }
        unique.push_back(std::move(p));
    }

    // 局面ごとに手の種類と base の版を見て衝突を付ける
    for (std::size_t begin = 0; begin < unique.size();) {
        std::size_t end = begin;
        while (end < unique.size() && unique[end].position_key == unique[begin].position_key) ++end;
        std::set<std::pair<std::size_t, std::size_t>> moves;
        std::set<std::string> bases;
        for (std::size_t i = begin; i < end; ++i) {
            moves.insert({unique[i].proposed_move.row, unique[i].proposed_move.col});
            bases.insert(unique[i].base_champion_checksum);
        }
        for (std::size_t i = begin; i < end; ++i) {
            BookProposal& p = unique[i];
            if (p.eligibility == Eligibility::Reject) continue;
            if (moves.size() > 1) {
                p.eligibility = Eligibility::Hold;
                if (std::find(p.reasons.begin(), p.reasons.end(), "conflicting_proposals") == p.reasons.end()) {
                    p.reasons.push_back("conflicting_proposals");
                }
            }
            if (bases.size() > 1) {
                p.eligibility = Eligibility::Hold;
                if (std::find(p.reasons.begin(), p.reasons.end(), "stale_base") == p.reasons.end()) {
                    p.reasons.push_back("stale_base");
                }
            }
        }
        begin = end;
    }
    return unique;
}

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
ProposalDiff diff_against_champion(
    const std::map<std::string, ChampionEntryView>& champion,
    const std::vector<BookProposal>& proposals) {
    ProposalDiff diff;
    std::set<std::string> touched;
    for (const auto& p : proposals) {
        if (p.eligibility != Eligibility::Eligible) continue;
        switch (p.type) {
            case ProposalType::Add:
                diff.added.push_back(p.position_key);
                break;
            case ProposalType::Supersede:
                diff.changed.push_back(p.position_key);
                touched.insert(p.position_key);
                break;
            case ProposalType::Retire:
                diff.retired.push_back(p.position_key);
                touched.insert(p.position_key);
                break;
        }
    }
    for (const auto& [key, entry] : champion) {
        if (touched.count(key) == 0) diff.untouched.push_back(key);
    }
    std::sort(diff.added.begin(), diff.added.end());
    std::sort(diff.changed.begin(), diff.changed.end());
    std::sort(diff.retired.begin(), diff.retired.end());
    return diff;
}

/*
{
  "責務": { "proposal_diff_to_json": "差分を kadoka.book_proposal.v1 の diff の JSON 文字列にする（#287）" },
  "引数": { "diff": "差分" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "副作用": "なし"
}
*/
std::string proposal_diff_to_json(const ProposalDiff& diff) {
    std::ostringstream out;
    out << "{\n  \"format\": " << json_quote(kBookProposalFormat) << ",\n";
    out << "  \"added\": " << strings_json(diff.added) << ",\n";
    out << "  \"changed\": " << strings_json(diff.changed) << ",\n";
    out << "  \"retired\": " << strings_json(diff.retired) << ",\n";
    out << "  \"untouched\": " << strings_json(diff.untouched) << "\n}\n";
    return out.str();
}

}  // namespace kadoka::othello::book_proposal
