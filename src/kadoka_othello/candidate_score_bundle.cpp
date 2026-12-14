#include "kadoka_othello/candidate_score_bundle.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello::candidate_score {

namespace {

// 位置の順序（行優先）。同点の決め方に使う
bool pos_less(const Position& a, const Position& b) {
    return a.row != b.row ? a.row < b.row : a.col < b.col;
}

bool pos_equal(const Position& a, const Position& b) {
    return a.row == b.row && a.col == b.col;
}

// provenance の必須項目を確かめる
void check_provenance(const EngineProvenance& p) {
    if (p.engine_id.empty() || p.engine_version.empty() || p.search_config.empty()) {
        throw std::invalid_argument("candidate score: engine の provenance が不足しています");
    }
}

// 数値を固定の精度の文字列にする（JSON の数値）
std::string num(double value) {
    std::ostringstream out;
    out << std::setprecision(12) << value;
    return out.str();
}

// 値の並びの k 番目（0 始まり）の最近順位のパーセンタイルを返す。要素は昇順に並べておく
double nearest_rank(const std::vector<double>& sorted, std::size_t percent) {
    if (sorted.empty()) return 0.0;
    std::size_t rank = (percent * sorted.size() + 99) / 100;  // ceil(percent * n / 100)
    if (rank == 0) rank = 1;
    return sorted[std::min(rank, sorted.size()) - 1];
}

// 失敗した結果を作る（例外や不正な出力を bundle を壊さず記録する）
EngineResult failed_result(const EngineProvenance& provenance, std::string reason) {
    EngineResult r;
    r.provenance = provenance;
    r.failure = std::move(reason);
    return r;
}

// 1 engine の結果を検査し、不正なら失敗の結果にして返す（runner 用）
EngineResult sanitize(const NamedEngine& engine, const std::vector<Position>& legal, EngineResult result) {
    result.provenance = engine.provenance;
    if (!result.failure.empty()) return result;
    std::set<std::pair<std::size_t, std::size_t>> seen;
    for (const auto& v : result.values) {
        const bool is_legal = std::any_of(legal.begin(), legal.end(),
                                          [&](const Position& p) { return pos_equal(p, v.move); });
        if (!is_legal || !std::isfinite(v.value) || !seen.insert({v.move.row, v.move.col}).second) {
            return failed_result(engine.provenance, "invalid_values");
        }
    }
    return result;
}

}  // namespace

/*
{
  "責務": { "bundle_status_name": "BundleStatus を JSON 用の文字列にする（#286）" },
  "引数": { "status": "完成度" },
  "戻り値": { "string": "complete・partial・unresolved のいずれか" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
std::string bundle_status_name(BundleStatus status) {
    switch (status) {
        case BundleStatus::Complete: return "complete";
        case BundleStatus::Partial: return "partial";
        case BundleStatus::Unresolved: return "unresolved";
    }
    throw std::invalid_argument("candidate score: 未知の status です");
}

/*
{
  "責務": { "build_candidate_score_bundle": "合法手と engine の結果から bundle を作る。engine の欠落や失敗は bundle を壊さず unresolved_reasons に残す（#286）" },
  "処理": [
    "局面キーと合法手を検査し、合法手を行優先に並べる",
    "engine_id の重複と provenance の欠落を拒否する",
    "値が有限で、手が合法手の中にあり、手が重複しないことを確かめる",
    "値の大きい順に順位を付け、各手の regret（最善値 - 値）を engine ごとに作り、手ごとに要約する",
    "使える engine の最善手の多数決を consensus_move にし、agreement と disagreement を作る",
    "exact の結果は exact_result に別に入れ、推定の計算には使わない",
    "使える engine が 0 なら unresolved、全 engine が全手を完了したら complete、それ以外は partial にする"
  ],
  "引数": {
    "position_key": "局面キー",
    "book_version": "評価時点の book の版",
    "lineage_ids": "lineage の一覧",
    "legal_moves": "局面の合法手",
    "engine_results": "engine の結果",
    "exact_result": "exact endgame の結果（無ければ空）"
  },
  "戻り値": { "CandidateScoreBundle": "作った bundle" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "provenance の欠落、engine_id の重複、非有限の値、非合法手、手の重複、合法手が空の時" }
}
*/
CandidateScoreBundle build_candidate_score_bundle(
    std::string position_key,
    std::string book_version,
    std::vector<std::string> lineage_ids,
    std::vector<Position> legal_moves,
    std::vector<EngineResult> engine_results,
    std::optional<EngineResult> exact_result) {
    if (position_key.empty()) {
        throw std::invalid_argument("candidate score: 局面キーが空です");
    }
    if (legal_moves.empty()) {
        throw std::invalid_argument("candidate score: 合法手が空です");
    }
    std::sort(legal_moves.begin(), legal_moves.end(), pos_less);
    for (std::size_t i = 1; i < legal_moves.size(); ++i) {
        if (pos_equal(legal_moves[i - 1], legal_moves[i])) {
            throw std::invalid_argument("candidate score: 合法手が重複しています");
        }
    }

    CandidateScoreBundle bundle;
    bundle.position_key = std::move(position_key);
    bundle.book_version = std::move(book_version);
    bundle.lineage_ids = std::move(lineage_ids);
    bundle.legal_moves = legal_moves;

    std::sort(engine_results.begin(), engine_results.end(),
              [](const EngineResult& a, const EngineResult& b) {
                  return a.provenance.engine_id < b.provenance.engine_id;
              });
    std::set<std::string> ids;
    for (const auto& r : engine_results) {
        check_provenance(r.provenance);
        if (!ids.insert(r.provenance.engine_id).second) {
            throw std::invalid_argument("candidate score: engine_id が重複しています");
        }
        std::set<std::pair<std::size_t, std::size_t>> seen;
        for (const auto& v : r.values) {
            const bool is_legal = std::any_of(legal_moves.begin(), legal_moves.end(),
                                              [&](const Position& p) { return pos_equal(p, v.move); });
            if (!is_legal) throw std::invalid_argument("candidate score: 合法手でない手の値があります");
            if (!std::isfinite(v.value)) throw std::invalid_argument("candidate score: 値が有限ではありません");
            if (!seen.insert({v.move.row, v.move.col}).second) {
                throw std::invalid_argument("candidate score: 手の値が重複しています");
            }
        }
    }
    if (exact_result.has_value()) check_provenance(exact_result->provenance);

    // 使える engine: 失敗が無く、値が 1 つ以上ある engine
    std::size_t usable = 0;
    bool all_complete = true;
    for (const auto& r : engine_results) {
        const bool can_use = r.failure.empty() && !r.values.empty();
        if (!can_use) {
            all_complete = false;
            bundle.unresolved_reasons.push_back(
                r.failure.empty() ? "no_values:" + r.provenance.engine_id
                                  : "engine_failed:" + r.provenance.engine_id);
            continue;
        }
        ++usable;
        if (!(r.values.size() == legal_moves.size() && r.complete)) {
            all_complete = false;
            bundle.unresolved_reasons.push_back("missing_moves:" + r.provenance.engine_id);
        }
    }

    // 手ごとの順位と regret を作る（使える engine だけ）
    std::map<std::pair<std::size_t, std::size_t>, std::vector<double>> regrets;
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> evaluated;
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> votes;
    for (const auto& r : engine_results) {
        if (!(r.failure.empty() && !r.values.empty())) continue;
        std::vector<EngineMoveValue> order = r.values;
        std::sort(order.begin(), order.end(), [](const EngineMoveValue& a, const EngineMoveValue& b) {
            if (a.value != b.value) return a.value > b.value;
            return pos_less(a.move, b.move);
        });
        const double best = order.front().value;
        ++votes[{order.front().move.row, order.front().move.col}];
        for (std::size_t i = 0; i < order.size(); ++i) {
            const auto key = std::make_pair(order[i].move.row, order[i].move.col);
            regrets[key].push_back(std::max(0.0, best - order[i].value));
            ++evaluated[key];
        }
    }

    for (const Position& m : legal_moves) {
        const auto key = std::make_pair(m.row, m.col);
        MoveScore score;
        score.move = m;
        score.evaluated_engines = evaluated[key];
        // engine ごとの順位（評価できなかった engine は 0）。engine の並びは engine_results の順
        for (const auto& r : engine_results) {
            std::size_t rank = 0;
            if (r.failure.empty() && !r.values.empty()) {
                std::vector<EngineMoveValue> order = r.values;
                std::sort(order.begin(), order.end(), [](const EngineMoveValue& a, const EngineMoveValue& b) {
                    if (a.value != b.value) return a.value > b.value;
                    return pos_less(a.move, b.move);
                });
                for (std::size_t i = 0; i < order.size(); ++i) {
                    if (pos_equal(order[i].move, m)) rank = i + 1;
                }
            }
            score.ranks.push_back(rank);
        }
        std::vector<double> rs = regrets[key];
        std::sort(rs.begin(), rs.end());
        if (!rs.empty()) {
            score.regret_max = rs.back();
            score.regret_median = nearest_rank(rs, 50);
            score.regret_p90 = nearest_rank(rs, 90);
        }
        bundle.moves.push_back(score);
    }

    // 最善手の多数決。同点は位置が小さい方
    bundle.agreement = 0.0;
    bundle.disagreement = 1.0;
    if (usable > 0) {
        std::size_t best_votes = 0;
        Position best_move = legal_moves.front();
        for (const Position& m : legal_moves) {
            const auto it = votes.find({m.row, m.col});
            const std::size_t v = it == votes.end() ? 0 : it->second;
            if (v > best_votes) {
                best_votes = v;
                best_move = m;
            }
        }
        if (best_votes > 0) {
            bundle.consensus_move = best_move;
            bundle.agreement = static_cast<double>(best_votes) / static_cast<double>(usable);
            bundle.disagreement = 1.0 - bundle.agreement;
        }
    }

    bundle.exact_result = std::move(exact_result);
    if (usable == 0) {
        bundle.status = BundleStatus::Unresolved;
        bundle.unresolved_reasons.push_back("no_complete_engine");
    } else if (all_complete) {
        bundle.status = BundleStatus::Complete;
    } else {
        bundle.status = BundleStatus::Partial;
    }
    bundle.engine_results = std::move(engine_results);
    return bundle;
}

/*
{
  "責務": { "run_relabel_batch": "frontier 局面を engine の列で評価し、局面キーの昇順に bundle を作る（#286）" },
  "処理": [
    "局面を position_key の昇順に並べる（入力の順序に依らず同じ結果になる）",
    "各局面で全 engine を呼ぶ。例外と不正な出力は、その engine の失敗として記録する",
    "build_candidate_score_bundle で bundle を作り、件数の要約を数える"
  ],
  "引数": {
    "positions": "frontier 局面の一覧",
    "engines": "provenance つきの engine の一覧",
    "exact_engine": "exact endgame の engine（無ければ null）",
    "report": "件数の要約の出力先（null 可）"
  },
  "戻り値": { "std::vector<CandidateScoreBundle>": "局面キーの昇順の bundle" },
  "副作用": "report に件数を書く",
  "エラー": { "std::invalid_argument": "局面キーが重複する時、または engine の provenance が不足する時" }
}
*/
std::vector<CandidateScoreBundle> run_relabel_batch(
    std::vector<FrontierPosition> positions,
    const std::vector<NamedEngine>& engines,
    const NamedEngine* exact_engine,
    RelabelBatchReport* report) {
    std::sort(positions.begin(), positions.end(),
              [](const FrontierPosition& a, const FrontierPosition& b) {
                  return a.position_key < b.position_key;
              });
    for (std::size_t i = 1; i < positions.size(); ++i) {
        if (positions[i - 1].position_key == positions[i].position_key) {
            throw std::invalid_argument("candidate score: 局面キーが重複しています");
        }
    }
    for (const auto& e : engines) check_provenance(e.provenance);
    if (exact_engine != nullptr) check_provenance(exact_engine->provenance);

    RelabelBatchReport counts;
    std::vector<CandidateScoreBundle> out;
    out.reserve(positions.size());
    for (const auto& pos : positions) {
        std::vector<EngineResult> results;
        for (const auto& engine : engines) {
            EngineResult r;
            try {
                r = sanitize(engine, pos.legal_moves, engine.evaluate(pos));
            } catch (const std::exception& ex) {
                r = failed_result(engine.provenance, std::string("exception: ") + ex.what());
            }
            results.push_back(std::move(r));
        }
        std::optional<EngineResult> exact;
        if (exact_engine != nullptr) {
            EngineResult r;
            try {
                r = sanitize(*exact_engine, pos.legal_moves, exact_engine->evaluate(pos));
            } catch (const std::exception& ex) {
                r = failed_result(exact_engine->provenance, std::string("exception: ") + ex.what());
            }
            exact = std::move(r);
        }
        CandidateScoreBundle bundle = build_candidate_score_bundle(
            pos.position_key, pos.book_version, pos.lineage_ids, pos.legal_moves,
            std::move(results), std::move(exact));
        ++counts.total;
        if (bundle.status == BundleStatus::Complete) ++counts.complete;
        if (bundle.status == BundleStatus::Partial) ++counts.partial;
        if (bundle.status == BundleStatus::Unresolved) ++counts.unresolved;
        out.push_back(std::move(bundle));
    }
    if (report != nullptr) *report = counts;
    return out;
}

/*
{
  "責務": { "candidate_score_bundle_to_json": "bundle を kadoka.candidate_score_bundle.v1 の JSON 文字列にする（#286）" },
  "引数": { "bundle": "bundle" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "副作用": "なし"
}
*/
std::string candidate_score_bundle_to_json(const CandidateScoreBundle& bundle) {
    std::ostringstream out;
    out << "{\n  \"format\": " << json_quote(kCandidateScoreBundleFormat) << ",\n";
    out << "  \"position_key\": " << json_quote(bundle.position_key) << ",\n";
    out << "  \"book_version\": " << json_quote(bundle.book_version) << ",\n";
    out << "  \"status\": " << json_quote(bundle_status_name(bundle.status)) << ",\n";
    out << "  \"unresolved_reasons\": [";
    for (std::size_t i = 0; i < bundle.unresolved_reasons.size(); ++i) {
        out << (i == 0 ? "" : ", ") << json_quote(bundle.unresolved_reasons[i]);
    }
    out << "],\n  \"consensus_move\": ";
    if (bundle.consensus_move) {
        out << "[" << bundle.consensus_move->row << "," << bundle.consensus_move->col << "]";
    } else {
        out << "null";
    }
    out << ",\n  \"agreement\": " << num(bundle.agreement)
        << ",\n  \"disagreement\": " << num(bundle.disagreement) << ",\n";
    out << "  \"engines\": [\n";
    for (std::size_t i = 0; i < bundle.engine_results.size(); ++i) {
        const auto& r = bundle.engine_results[i];
        out << "    {\"engine_id\": " << json_quote(r.provenance.engine_id)
            << ", \"engine_version\": " << json_quote(r.provenance.engine_version)
            << ", \"search_config\": " << json_quote(r.provenance.search_config)
            << ", \"seed\": " << r.provenance.seed
            << ", \"complete\": " << (r.complete ? "true" : "false")
            << ", \"exact\": " << (r.exact ? "true" : "false")
            << ", \"nodes\": " << r.nodes
            << ", \"values\": " << r.values.size()
            << ", \"failure\": " << json_quote(r.failure) << "}"
            << (i + 1 == bundle.engine_results.size() ? "\n" : ",\n");
    }
    out << "  ],\n  \"moves\": [\n";
    for (std::size_t i = 0; i < bundle.moves.size(); ++i) {
        const auto& m = bundle.moves[i];
        out << "    {\"move\": [" << m.move.row << "," << m.move.col << "], \"ranks\": [";
        for (std::size_t k = 0; k < m.ranks.size(); ++k) out << (k == 0 ? "" : ",") << m.ranks[k];
        out << "], \"regret_max\": " << num(m.regret_max)
            << ", \"regret_median\": " << num(m.regret_median)
            << ", \"regret_p90\": " << num(m.regret_p90)
            << ", \"evaluated_engines\": " << m.evaluated_engines << "}"
            << (i + 1 == bundle.moves.size() ? "\n" : ",\n");
    }
    out << "  ],\n  \"exact_result\": ";
    if (bundle.exact_result) {
        out << "{\"engine_id\": " << json_quote(bundle.exact_result->provenance.engine_id)
            << ", \"complete\": " << (bundle.exact_result->complete ? "true" : "false")
            << ", \"failure\": " << json_quote(bundle.exact_result->failure) << "}";
    } else {
        out << "null";
    }
    out << "\n}\n";
    return out.str();
}

}  // namespace kadoka::othello::candidate_score
