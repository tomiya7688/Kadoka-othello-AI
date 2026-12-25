#include "kadoka_othello/defensive_regression_gate.hpp"

#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello::defensive_gate {

namespace {

// 割合が有限で 0〜1 の範囲にあることを確かめる
void validate_rate(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " は有限で 0〜1 の範囲にしてください");
    }
}

// 防御指標の割合をすべて検査する
void validate_metrics(const DefensiveMetrics& m) {
    validate_rate(m.major_blunder_rate, "major_blunder_rate");
    validate_rate(m.catastrophic_rate, "catastrophic_rate");
    validate_rate(m.false_safe_rate, "false_safe_rate");
    validate_rate(m.false_risk_rate, "false_risk_rate");
    validate_rate(m.best_set_recall, "best_set_recall");
    if (m.exact_accuracy.has_value()) validate_rate(*m.exact_accuracy, "exact_accuracy");
    if (!std::isfinite(m.mean_regret) || m.mean_regret < 0.0) {
        throw std::invalid_argument("mean_regret は 0 以上の有限値にしてください");
    }
}

// 数値を固定の精度で文字列にする（JSON の数値として使う）
std::string num(double value) {
    std::ostringstream out;
    out << std::setprecision(12) << value;
    return out.str();
}

// 不合格の条件を1件追加し、理由コードを failed に重複なく残す
void add_check(DefensiveGateReport& report, DefensiveGateCheck check) {
    if (!check.passed) {
        bool seen = false;
        for (const auto& f : report.failed) {
            if (f == check.reason) seen = true;
        }
        if (!seen) report.failed.push_back(check.reason);
    }
    report.checks.push_back(std::move(check));
}

// 盤面サイズ別の証拠を探す。無ければ null
const BoardEvidence* find_board(const std::vector<BoardEvidence>& evidence, std::size_t board_size) {
    for (const auto& e : evidence) {
        if (e.board_size == board_size) return &e;
    }
    return nullptr;
}

}  // namespace

/*
{
  "責務": { "evaluate_defensive_regression_gate": "盤面サイズごとの証拠を profile と比べ、昇格可否と理由を返す（#283）" },
  "処理": [
    "必須の盤面・比較対象・slice の証拠が揃っているかを確認し、足りなければ insufficient_evidence にする",
    "各盤面・各比較対象で、大悪手率の相対低減と壊滅的な手の率の非増加を確認する",
    "候補の false-safe 率の絶対上限を確認する",
    "各比較対象との対戦で、得点率が 0.5 - strength_margin 以上であることを確認する",
    "over-defense slice ごとに normal Evaluate からの増加を確認する",
    "p95 思考時間の上限を確認する"
  ],
  "引数": { "profile": "判定規則", "evidence": "盤面サイズごとの判定材料" },
  "戻り値": { "DefensiveGateReport": "判定結果" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "割合が不正、または対戦成績の内訳が一致しない時" }
}
*/
DefensiveGateReport evaluate_defensive_regression_gate(
    const DefensiveGateProfile& profile,
    const std::vector<BoardEvidence>& evidence) {
    DefensiveGateReport report;
    report.profile_version = profile.version;

    // 入力の値を先に検査し、不正な入力では判定しない
    for (const auto& e : evidence) {
        validate_metrics(e.candidate);
        for (const auto& [name, m] : e.baselines) validate_metrics(m);
        for (const auto& [name, s] : e.paired_games) (void)dan_gate::score_rate_of(s);
        for (const auto& [name, r] : e.over_defense_candidate) validate_rate(r, "over_defense_candidate");
        for (const auto& [name, r] : e.over_defense_reference) validate_rate(r, "over_defense_reference");
    }

    // 1. 必須の証拠（盤面・比較対象・slice・件数・対局数）が揃っているか
    for (std::size_t board : profile.required_boards) {
        const BoardEvidence* e = find_board(evidence, board);
        DefensiveGateCheck coverage{"coverage", board, "", false, "", ""};
        if (e == nullptr) {
            coverage.reason = "insufficient_evidence";
            coverage.detail = "盤面サイズの証拠が無い";
            add_check(report, coverage);
            continue;
        }
        coverage.passed = true;
        if (e->candidate.samples < profile.min_samples) {
            coverage.passed = false;
            coverage.reason = "insufficient_evidence";
            coverage.detail = "局面数が " + std::to_string(e->candidate.samples) + " で下限未満";
        }
        add_check(report, coverage);
        for (const auto& base : profile.required_baselines) {
            // exact endgame accuracy は候補と比較対象の両方に必要。欠ければ判定しない
            DefensiveGateCheck exact_cov{"exact_accuracy_coverage", board, base, false, "", ""};
            auto base_it = e->baselines.find(base);
            if (!e->candidate.exact_accuracy.has_value() || base_it == e->baselines.end() ||
                !base_it->second.exact_accuracy.has_value()) {
                exact_cov.reason = "insufficient_evidence";
                exact_cov.detail = "exact endgame accuracy の証拠が無い";
            } else {
                exact_cov.passed = true;
            }
            add_check(report, exact_cov);
            DefensiveGateCheck c{"paired_evaluation", board, base, false, "", ""};
            auto b = e->baselines.find(base);
            auto p = e->paired_games.find(base);
            if (b == e->baselines.end() || p == e->paired_games.end()) {
                c.reason = "insufficient_evidence";
                c.detail = "比較対象の証拠が無い";
            } else if (p->second.games < profile.min_paired_games || b->second.samples < profile.min_samples) {
                c.reason = "insufficient_evidence";
                c.detail = "対局数または局面数が下限未満";
            } else {
                c.passed = true;
            }
            add_check(report, c);
        }
        for (const auto& slice : profile.required_slices) {
            DefensiveGateCheck c{"over_defense_coverage", board, slice, false, "", ""};
            if (e->over_defense_candidate.count(slice) == 0 || e->over_defense_reference.count(slice) == 0) {
                c.reason = "insufficient_evidence";
                c.detail = "slice の証拠が無い";
            } else {
                c.passed = true;
            }
            add_check(report, c);
        }
    }

    // 2. 盤面・比較対象ごとの大悪手と壊滅の比較、強さ、過剰防御、latency
    for (std::size_t board : profile.required_boards) {
        const BoardEvidence* e = find_board(evidence, board);
        if (e == nullptr) continue;
        const DefensiveMetrics& cand = e->candidate;

        for (const auto& base : profile.required_baselines) {
            auto b = e->baselines.find(base);
            if (b == e->baselines.end()) continue;
            const DefensiveMetrics& ref = b->second;

            // 大悪手率は相対低減を要求する。基準が 0 の時は増えないことだけを要求する
            DefensiveGateCheck blunder{"blunder_reduction", board, base, false, "", ""};
            const double limit = ref.major_blunder_rate > 0.0
                                     ? ref.major_blunder_rate * (1.0 - profile.min_blunder_reduction)
                                     : 0.0;
            blunder.passed = cand.major_blunder_rate <= limit;
            if (!blunder.passed) blunder.reason = "blunder_not_reduced";
            blunder.detail = "candidate=" + num(cand.major_blunder_rate) + " baseline=" + num(ref.major_blunder_rate);
            add_check(report, blunder);

            // 壊滅的な手の率は、比較対象より増えてはならない（collapse の非増加）
            DefensiveGateCheck collapse{"catastrophe_not_worse", board, base, false, "", ""};
            collapse.passed = cand.catastrophic_rate <= ref.catastrophic_rate;
            if (!collapse.passed) collapse.reason = "catastrophe_increased";
            collapse.detail = "candidate=" + num(cand.catastrophic_rate) + " baseline=" + num(ref.catastrophic_rate);
            add_check(report, collapse);

            // exact endgame accuracy は比較対象からの退行を上限以内に抑える（未計測は coverage で弾く）
            if (cand.exact_accuracy.has_value() && ref.exact_accuracy.has_value()) {
                DefensiveGateCheck exact{"exact_accuracy", board, base, false, "", ""};
                exact.passed = *cand.exact_accuracy >= *ref.exact_accuracy - profile.max_exact_accuracy_regression;
                if (!exact.passed) exact.reason = "exact_accuracy_regressed";
                exact.detail = "candidate=" + num(*cand.exact_accuracy) + " baseline=" + num(*ref.exact_accuracy);
                add_check(report, exact);
            }
        }

        // false-safe は比較対象に依らない絶対上限で守る
        DefensiveGateCheck safe{"false_safe_guard", board, "", false, "", ""};
        safe.passed = cand.false_safe_rate <= profile.max_false_safe_rate;
        if (!safe.passed) safe.reason = "false_safe_exceeded";
        safe.detail = "false_safe_rate=" + num(cand.false_safe_rate);
        add_check(report, safe);

        // 強さの非劣性。点推定の得点率が下限以上であることを要求する
        for (const auto& base : profile.required_baselines) {
            auto p = e->paired_games.find(base);
            if (p == e->paired_games.end() || p->second.games == 0) continue;
            DefensiveGateCheck strength{"strength_floor", board, base, false, "", ""};
            const double rate = dan_gate::score_rate_of(p->second);
            strength.passed = rate >= 0.5 - profile.strength_margin;
            if (!strength.passed) strength.reason = "strength_below_floor";
            strength.detail = "score_rate=" + num(rate) + " lower_bound=" +
                              num(dan_gate::wilson_lower_bound(p->second, profile.z));
            add_check(report, strength);
        }

        // 過剰防御は normal Evaluate からの増加で判定する
        for (const auto& slice : profile.required_slices) {
            auto c = e->over_defense_candidate.find(slice);
            auto r = e->over_defense_reference.find(slice);
            if (c == e->over_defense_candidate.end() || r == e->over_defense_reference.end()) continue;
            DefensiveGateCheck od{"over_defense", board, slice, false, "", ""};
            od.passed = c->second - r->second <= profile.max_over_defense_regression;
            if (!od.passed) od.reason = "over_defense_regressed";
            od.detail = "candidate=" + num(c->second) + " reference=" + num(r->second);
            add_check(report, od);
        }

        // latency は上限が無ければ合格にしない（計測前は通さない）
        if (profile.max_p95_think_us.has_value()) {
            DefensiveGateCheck lat{"latency", board, "", false, "", ""};
            if (!e->p95_think_us.has_value()) {
                lat.reason = "latency_unmeasured";
                lat.detail = "p95 の計測が無い";
            } else {
                lat.passed = *e->p95_think_us <= *profile.max_p95_think_us;
                if (!lat.passed) lat.reason = "latency_over_budget";
                lat.detail = "p95_think_us=" + num(*e->p95_think_us);
            }
            add_check(report, lat);
        } else {
            DefensiveGateCheck lat{"latency", board, "", false, "latency_unmeasured",
                                   "profile に上限が無い"};
            add_check(report, lat);
        }
    }

    // 全条件を満たす時だけ昇格可能にする。条件が 1 つも無い時も不可とする
    report.promotable = report.failed.empty() && !report.checks.empty();
    return report;
}

/*
{
  "責務": { "defensive_gate_report_to_json": "判定結果を kadoka.defensive_regression_gate.v1 の JSON 文字列にする" },
  "引数": { "report": "判定結果" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "副作用": "なし"
}
*/
std::string defensive_gate_report_to_json(const DefensiveGateReport& report) {
    std::ostringstream out;
    out << "{\n";
    out << "  \"format\": " << json_quote(kDefensiveRegressionReportFormat) << ",\n";
    out << "  \"profile_version\": " << json_quote(report.profile_version) << ",\n";
    out << "  \"promotable\": " << (report.promotable ? "true" : "false") << ",\n";
    out << "  \"failed\": [";
    for (std::size_t i = 0; i < report.failed.size(); ++i) {
        out << (i == 0 ? "" : ", ") << json_quote(report.failed[i]);
    }
    out << "],\n";
    out << "  \"checks\": [\n";
    for (std::size_t i = 0; i < report.checks.size(); ++i) {
        const auto& c = report.checks[i];
        out << "    {\"name\": " << json_quote(c.name)
            << ", \"board_size\": " << c.board_size
            << ", \"baseline\": " << json_quote(c.baseline)
            << ", \"passed\": " << (c.passed ? "true" : "false")
            << ", \"reason\": " << json_quote(c.reason)
            << ", \"detail\": " << json_quote(c.detail) << "}"
            << (i + 1 == report.checks.size() ? "\n" : ",\n");
    }
    out << "  ]\n}\n";
    return out.str();
}

}  // namespace kadoka::othello::defensive_gate
