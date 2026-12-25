#include "kadoka_othello/fixed_response_candidate.hpp"

#include <algorithm>
#include <iomanip>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello::fixed_response_candidate {

namespace {

// 位置の順序（行優先）。同点の決め方に使う
bool pos_less(const Position& a, const Position& b) {
    return a.row != b.row ? a.row < b.row : a.col < b.col;
}

bool pos_equal(const Position& a, const Position& b) {
    return a.row == b.row && a.col == b.col;
}

// 手が合法手の一覧に含まれるか
bool contains_move(const std::vector<Position>& moves, const Position& move) {
    return std::any_of(moves.begin(), moves.end(), [&](const Position& m) { return pos_equal(m, move); });
}

// 浮動小数の書式（JSON の数値。同じ入力なら同じ文字列になるよう桁数を固定する）
std::string num(double value) {
    std::ostringstream out;
    out << std::setprecision(12) << value;
    return out.str();
}

// 評価の値の並びから、最善の手と 2 位の値の差を求める（同点は位置が小さい方を最善とする）
struct ExactBest {
    Position move{};
    double margin{0.0};
};

// exact の値から最善手と、2 位との値の差を決める。値が空なら呼ばない
ExactBest exact_best_of(const std::vector<candidate_score::EngineMoveValue>& values) {
    const candidate_score::EngineMoveValue* best = &values.front();
    for (const auto& v : values) {
        if (v.value > best->value || (v.value == best->value && pos_less(v.move, best->move))) {
            best = &v;
        }
    }
    ExactBest out;
    out.move = best->move;
    std::optional<double> second;
    for (const auto& v : values) {
        if (pos_equal(v.move, best->move)) continue;
        if (!second || v.value > *second) second = v.value;
    }
    out.margin = second ? best->value - *second : 0.0;
    return out;
}

// 候補の順位ベースの値：評価した engine ごとの 1 / 順位 の平均（評価していない engine は数えない）
double rank_score_of(const candidate_score::MoveScore& move_score) {
    double sum = 0.0;
    std::size_t count = 0;
    for (std::size_t rank : move_score.ranks) {
        if (rank == 0) continue;
        sum += 1.0 / static_cast<double>(rank);
        ++count;
    }
    return count == 0 ? 0.0 : sum / static_cast<double>(count);
}

// 判定の理由を、拒否と保留に分けて集める
struct Verdict {
    std::vector<std::string> rejects;
    std::vector<std::string> holds;
};

// 手の表示用の文字列 [row,col]
std::string move_text(const Position& p) {
    return "[" + std::to_string(p.row) + "," + std::to_string(p.col) + "]";
}

}  // namespace

std::string candidate_decision_name(CandidateDecision decision) {
    switch (decision) {
        case CandidateDecision::Accept:
            return "accept";
        case CandidateDecision::Hold:
            return "hold";
        case CandidateDecision::Reject:
            return "reject";
    }
    throw std::invalid_argument("fixed response: 未知の判定です");
}

FixedResponseCandidate build_fixed_response_candidate(
    const candidate_score::CandidateScoreBundle& bundle,
    const CandidateSource& source,
    const CandidatePolicy& policy) {
    // 入力の検査：版と由来が無い候補は作らない。局面キーと正準形の局面が食い違えば別の局面の候補になる
    if (source.route_id.empty()) {
        throw std::invalid_argument("fixed response: route_id が空です");
    }
    if (source.candidate_version.empty()) {
        throw std::invalid_argument("fixed response: candidate_version が空です");
    }
    if (serialize_position_identity(source.position) != bundle.position_key) {
        throw std::invalid_argument("fixed response: 局面キーと position が一致しません");
    }

    FixedResponseCandidate c;
    c.position_key = bundle.position_key;
    c.route_id = source.route_id;
    c.source_ids = source.source_ids;
    c.candidate_version = source.candidate_version;
    c.position = source.position;
    // evaluator の版と設定は engine_id の昇順のまま残す（監査で再現するため）
    for (const auto& r : bundle.engine_results) {
        c.evaluator_versions.push_back(r.provenance.engine_id + "@" + r.provenance.engine_version + "|" +
                                       r.provenance.search_config);
    }

    Verdict verdict;

    // exact の完全読みがあれば、それを最優先にする（推定の engine の多数決より優先）
    const auto& exact = bundle.exact_result;
    if (exact && exact->complete && exact->exact && exact->failure.empty() && !exact->values.empty()) {
        const ExactBest best = exact_best_of(exact->values);
        c.proposed_move = best.move;
        c.exact = true;
        c.confidence = 1.0;
        c.disagreement = 0.0;
        c.score = 1.0;
        c.regret_margin = best.margin;
        if (!contains_move(bundle.legal_moves, best.move)) {
            verdict.rejects.push_back("illegal_move");
        }
    } else {
        c.confidence = bundle.agreement;
        c.disagreement = bundle.disagreement;

        if (bundle.status == candidate_score::BundleStatus::Unresolved) {
            verdict.rejects.push_back("bundle_unresolved");
        } else if (bundle.status == candidate_score::BundleStatus::Partial && !policy.allow_partial) {
            verdict.holds.push_back("partial_bundle");
        }

        if (!bundle.consensus_move) {
            verdict.holds.push_back("no_consensus");
        } else if (!contains_move(bundle.legal_moves, *bundle.consensus_move)) {
            verdict.rejects.push_back("illegal_move");
        } else {
            c.proposed_move = *bundle.consensus_move;

            // 一致の割合と不一致の両方を見る。engine 間の食い違いを多数決で消さない
            if (c.confidence < policy.min_confidence) {
                verdict.holds.push_back("low_confidence");
            }
            if (c.disagreement > policy.max_disagreement) {
                verdict.holds.push_back("high_disagreement");
            }

            const candidate_score::MoveScore* chosen = nullptr;
            for (const auto& m : bundle.moves) {
                if (pos_equal(m.move, c.proposed_move)) chosen = &m;
            }
            if (chosen == nullptr) {
                verdict.rejects.push_back("illegal_move");
            } else {
                c.score = rank_score_of(*chosen);
                if (chosen->regret_max > policy.max_regret) {
                    verdict.holds.push_back("regret_over_limit");
                }

                // 2 位の手（評価した手のうち提案手以外で regret の中央値が最小）との差を保存する
                const candidate_score::MoveScore* runner_up = nullptr;
                for (const auto& m : bundle.moves) {
                    if (pos_equal(m.move, c.proposed_move) || m.evaluated_engines == 0) continue;
                    if (runner_up == nullptr || m.regret_median < runner_up->regret_median) runner_up = &m;
                }
                if (runner_up != nullptr) {
                    c.regret_margin = runner_up->regret_median - chosen->regret_median;
                    if (c.regret_margin < policy.min_regret_margin) {
                        verdict.holds.push_back("small_regret_margin");
                    }
                }
            }
        }
    }

    // 拒否は保留より優先する。理由は拒否・保留の順に並べる
    c.reasons = verdict.rejects;
    c.reasons.insert(c.reasons.end(), verdict.holds.begin(), verdict.holds.end());
    if (!verdict.rejects.empty()) {
        c.decision = CandidateDecision::Reject;
    } else if (!verdict.holds.empty()) {
        c.decision = CandidateDecision::Hold;
    } else {
        c.decision = CandidateDecision::Accept;
    }
    return c;
}

DiffBookPlan build_diff_book_plan(
    const std::vector<FixedResponseCandidate>& candidates,
    const std::map<std::string, book_proposal::ChampionEntryView>& champion,
    const std::string& parent_book_version,
    std::uint64_t generation) {
    DiffBookPlan plan;
    // 局面キーごとに accept 候補を集める（キーの昇順になる）
    std::map<std::string, std::vector<const FixedResponseCandidate*>> accepted;
    for (const auto& c : candidates) {
        if (c.decision != CandidateDecision::Accept) {
            plan.skipped.push_back(c.position_key);
            continue;
        }
        accepted[c.position_key].push_back(&c);
    }

    for (const auto& [key, list] : accepted) {
        // 同じ局面で手が割れたら、勝者を選ばず全部 skipped にする
        std::set<std::pair<std::size_t, std::size_t>> distinct;
        for (const auto* c : list) distinct.insert({c->proposed_move.row, c->proposed_move.col});
        if (distinct.size() > 1) {
            plan.skipped.push_back(key);
            continue;
        }
        const FixedResponseCandidate& c = *list.front();

        // Champion に既に entry があれば上書きしない。同じ手なら変更なし、別の手なら保留（conflicts）
        const auto found = champion.find(key);
        if (found != champion.end()) {
            if (!pos_equal(found->second.move, c.proposed_move)) {
                plan.conflicts.push_back(key);
            }
            continue;
        }

        custom_book::SourceEntry entry;
        entry.entry_id = "fixed-response:" + key;
        entry.position = c.position;
        entry.fixed_move = c.proposed_move;
        entry.origin = custom_book::EntryOrigin::Promoted;
        entry.lineage_ids = {c.route_id};
        entry.parent_book_version = parent_book_version;
        entry.trust_level = c.exact ? custom_book::TrustLevel::Exact : custom_book::TrustLevel::Searched;
        entry.created_generation = generation;
        plan.entries.push_back(std::move(entry));
    }

    std::sort(plan.skipped.begin(), plan.skipped.end());
    plan.skipped.erase(std::unique(plan.skipped.begin(), plan.skipped.end()), plan.skipped.end());
    return plan;
}

std::string fixed_response_candidate_to_json(const FixedResponseCandidate& candidate) {
    std::ostringstream out;
    out << "{\n  \"format\": " << json_quote(kFixedResponseCandidateFormat) << ",\n";
    out << "  \"position_key\": " << json_quote(candidate.position_key) << ",\n";
    out << "  \"proposed_move\": " << move_text(candidate.proposed_move) << ",\n";
    out << "  \"route_id\": " << json_quote(candidate.route_id) << ",\n";
    out << "  \"candidate_version\": " << json_quote(candidate.candidate_version) << ",\n";
    out << "  \"source_ids\": [";
    for (std::size_t i = 0; i < candidate.source_ids.size(); ++i) {
        out << (i == 0 ? "" : ", ") << json_quote(candidate.source_ids[i]);
    }
    out << "],\n  \"evaluator_versions\": [";
    for (std::size_t i = 0; i < candidate.evaluator_versions.size(); ++i) {
        out << (i == 0 ? "" : ", ") << json_quote(candidate.evaluator_versions[i]);
    }
    out << "],\n  \"score\": " << num(candidate.score)
        << ",\n  \"disagreement\": " << num(candidate.disagreement)
        << ",\n  \"confidence\": " << num(candidate.confidence)
        << ",\n  \"regret_margin\": " << num(candidate.regret_margin)
        << ",\n  \"exact\": " << (candidate.exact ? "true" : "false")
        << ",\n  \"decision\": " << json_quote(candidate_decision_name(candidate.decision))
        << ",\n  \"reasons\": [";
    for (std::size_t i = 0; i < candidate.reasons.size(); ++i) {
        out << (i == 0 ? "" : ", ") << json_quote(candidate.reasons[i]);
    }
    out << "]\n}\n";
    return out.str();
}

}  // namespace kadoka::othello::fixed_response_candidate
