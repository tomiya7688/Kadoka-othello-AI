#include "kadoka_othello/book_promotion_gate.hpp"

#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/json_escape.hpp"

namespace kadoka::othello::book_gate {

namespace {

// 比較の許容誤差。浮動小数の丸めで境界の合否が変わらないようにする
constexpr double kEpsilon = 1e-12;

// 割合・差が有限で 0〜1 の範囲にあることを確かめる
void validate_rate(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " は有限で 0〜1 の範囲にしてください");
    }
}

// 数値を固定の精度で文字列にする（報告の detail に使う）
std::string num(double value) {
    std::ostringstream out;
    out << std::setprecision(6) << value;
    return out.str();
}

// JSON の文字列として引用符で囲んで返す
std::string quoted(std::string_view value) {
    return "\"" + json_escape_string(value) + "\"";
}

// 対戦成績の内訳が games と一致することを確かめ、得点率（勝ち 1・引き分け 0.5）を返す
double match_score(const dan_gate::MatchStat& stat, const char* name) {
    if (stat.games != stat.wins + stat.draws + stat.losses) {
        throw std::invalid_argument(std::string(name) + " の games は wins + draws + losses と一致させてください");
    }
    if (stat.games == 0) return 0.0;
    return (static_cast<double>(stat.wins) + 0.5 * static_cast<double>(stat.draws)) /
           static_cast<double>(stat.games);
}

// 1 つの route の証拠の割合を検査する
void validate_route(const RouteStats& r, const std::string& route) {
    const std::string prefix = "route " + route + ": ";
    validate_rate(r.score_rate, (prefix + "score_rate").c_str());
    validate_rate(r.book_coverage, (prefix + "book_coverage").c_str());
    validate_rate(r.first_offbook_rate, (prefix + "first_offbook_rate").c_str());
    validate_rate(r.offbook_score_rate, (prefix + "offbook_score_rate").c_str());
    validate_rate(r.major_blunder_rate, (prefix + "major_blunder_rate").c_str());
    if (!std::isfinite(r.mean_book_plies) || r.mean_book_plies < 0.0) {
        throw std::invalid_argument(prefix + "mean_book_plies は 0 以上の有限値にしてください");
    }
    if (!std::isfinite(r.mean_disc_diff)) {
        throw std::invalid_argument(prefix + "mean_disc_diff は有限値にしてください");
    }
}

// 判定条件を 1 件追加し、不合格なら理由コードを failed に重複なく残す
void add_check(BookGateReport& report, BookGateCheck check) {
    if (!check.passed) {
        bool seen = false;
        for (const auto& f : report.failed) {
            if (f == check.reason) seen = true;
        }
        if (!seen) report.failed.push_back(check.reason);
    }
    report.checks.push_back(std::move(check));
}

// 固定の checksum と読んだ checksum が一致し、空でないことを確かめて判定条件を作る
BookGateCheck check_version_pinned(const std::string& side,
                                   const std::string& pinned,
                                   const std::string& loaded) {
    BookGateCheck c;
    c.name = "version_pinned";
    c.route = side;
    c.passed = !pinned.empty() && pinned == loaded;
    if (!c.passed) c.reason = "version_unpinned";
    c.detail = side + ": pinned=" + pinned + " loaded=" + loaded;
    return c;
}

// route が一覧にあり、対局数が最小対局数以上かを返す（無い route は false）
bool route_has_evidence(const std::map<std::string, RouteStats>& routes,
                        const std::string& route,
                        std::size_t min_games) {
    const auto it = routes.find(route);
    return it != routes.end() && it->second.games >= min_games;
}

}  // namespace

/*
{
  "責務": { "validate_book_gate_profile": "閾値が有限で範囲内かを確かめ、外れていれば例外にする（#70）" },
  "処理": [
    "割合・差の閾値が有限で 0〜1 の範囲にあることを確かめる",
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
void validate_book_gate_profile(const BookGateProfile& profile) {
    if (profile.version.empty()) {
        throw std::invalid_argument("version は空にできません");
    }
    if (profile.required_routes.empty()) {
        throw std::invalid_argument("required_routes は 1 件以上必要です");
    }
    for (std::size_t i = 0; i < profile.required_routes.size(); ++i) {
        if (profile.required_routes[i].empty()) {
            throw std::invalid_argument("required_routes に空の route は入れられません");
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (profile.required_routes[j] == profile.required_routes[i]) {
                throw std::invalid_argument("required_routes に重複した route があります");
            }
        }
    }
    validate_rate(profile.min_frontier_gain, "min_frontier_gain");
    validate_rate(profile.max_route_score_drop, "max_route_score_drop");
    validate_rate(profile.max_offbook_score_drop, "max_offbook_score_drop");
    validate_rate(profile.max_blunder_increase, "max_blunder_increase");
    validate_rate(profile.global_margin, "global_margin");
    if (profile.max_p95_think_us.has_value()) {
        const double v = *profile.max_p95_think_us;
        if (!std::isfinite(v) || v <= 0.0) {
            throw std::invalid_argument("max_p95_think_us は有限で 0 より大きくしてください");
        }
    }
}

/*
{
  "責務": { "evaluate_book_promotion_gate": "Champion Book と Candidate Book の証拠を profile と比べ、昇格可否と理由を返す（#70）" },
  "処理": [
    "profile を検査する（不正なら例外）",
    "version 固定: Champion と Candidate の固定 checksum と読んだ checksum が一致し、空でないことを確かめる",
    "fallback の記録: 両方の fallback model の識別子が空でないことを確かめる",
    "holdout 隔離: holdout frontier の局面と学習に使った局面が交わらないことを確かめる",
    "route の揃い: required_routes が両方の側にあり、最小対局数を満たすことを確かめる（満たさなければ insufficient_evidence）",
    "route ごと: 得点率の低下・非命中の後の得点率の低下・大悪手率の増加がそれぞれの上限以下かを確かめる",
    "coverage: Book coverage が増えたのに holdout frontier の得点率が 0.5 を超えない時は coverage_without_score_gain にする",
    "holdout frontier: 得点率が 0.5 + min_frontier_gain 以上であることを確かめる",
    "global benchmark: 得点率が 0.5 - global_margin 以上であることを確かめる",
    "latency: p95 思考時間が上限以下であることを確かめる（未計測・上限未設定は不合格）",
    "全条件を満たす時だけ promotable にする。確認は全部行い、途中で止めない"
  ],
  "引数": {
    "profile": "判定規則",
    "evidence": "Book の比較に使う判定材料"
  },
  "戻り値": { "BookGateReport": "判定結果。failed は機械可読な理由の一覧" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "profile の閾値が不正な時、対戦成績の内訳が一致しない時、割合が有限でない・範囲外の時" },
  "補足": ["対局の成績は候補の視点で持つ。非命中の後の対局は fallback が打つ対局として別に数える"]
}
*/
BookGateReport evaluate_book_promotion_gate(
    const BookGateProfile& profile,
    const BookEvidence& evidence) {
    validate_book_gate_profile(profile);

    BookGateReport report;
    report.profile_version = profile.version;

    // Book の版を固定し、実行で読んだ版と一致することを確かめる
    add_check(report, check_version_pinned("champion", evidence.pinned_champion_checksum,
                                           evidence.loaded_champion_checksum));
    add_check(report, check_version_pinned("candidate", evidence.pinned_candidate_checksum,
                                           evidence.loaded_candidate_checksum));

    // Book と fallback model の版を別々に記録し、変更の原因を追えるようにする
    {
        BookGateCheck c;
        c.name = "fallback_recorded";
        c.passed = !evidence.champion_fallback_id.empty() && !evidence.candidate_fallback_id.empty();
        if (!c.passed) c.reason = "fallback_unrecorded";
        c.detail = "champion=" + evidence.champion_fallback_id +
                   " candidate=" + evidence.candidate_fallback_id;
        add_check(report, c);
    }

    // holdout frontier は学習・調整に使った局面と交わってはならない
    {
        BookGateCheck c;
        c.name = "holdout_isolated";
        c.passed = true;
        std::size_t shared = 0;
        for (const auto& key : evidence.holdout_positions) {
            if (evidence.training_positions.count(key) != 0) ++shared;
        }
        if (shared != 0) {
            c.passed = false;
            c.reason = "holdout_leaked";
        }
        c.detail = "shared=" + std::to_string(shared);
        add_check(report, c);
    }

    // 必須 route が両方の側にあり、対局数が足りるかを確かめる
    for (const auto& route : profile.required_routes) {
        const bool champion_ok = route_has_evidence(evidence.champion_routes, route, profile.min_route_games);
        const bool candidate_ok = route_has_evidence(evidence.candidate_routes, route, profile.min_route_games);
        BookGateCheck c;
        c.name = "route_evidence";
        c.route = route;
        c.passed = champion_ok && candidate_ok;
        if (!c.passed) c.reason = "insufficient_evidence";
        c.detail = "min_route_games=" + std::to_string(profile.min_route_games);
        add_check(report, c);
    }

    // route ごとに、得点率・非命中の後の得点率・大悪手率を Champion と比べる。全体平均では隠さない
    for (const auto& route : profile.required_routes) {
        const auto cit = evidence.champion_routes.find(route);
        const auto dit = evidence.candidate_routes.find(route);
        if (cit == evidence.champion_routes.end() || dit == evidence.candidate_routes.end()) continue;
        const RouteStats& champ = cit->second;
        const RouteStats& cand = dit->second;
        validate_route(champ, route);
        validate_route(cand, route);

        // 得点率の低下は route ごとに判定する（branch の退行は reject）
        {
            BookGateCheck c;
            c.name = "route_score";
            c.route = route;
            c.passed = cand.score_rate >= champ.score_rate - profile.max_route_score_drop - kEpsilon;
            if (!c.passed) c.reason = "route_regressed";
            c.detail = "champion=" + num(champ.score_rate) + " candidate=" + num(cand.score_rate) +
                       " max_drop=" + num(profile.max_route_score_drop);
            add_check(report, c);
        }

        // 非命中の後（fallback が打った後）の得点率。件数が足りなければ insufficient_evidence
        {
            BookGateCheck c;
            c.name = "offbook_score";
            c.route = route;
            const bool enough = champ.offbook_games >= profile.min_offbook_games &&
                                cand.offbook_games >= profile.min_offbook_games;
            if (!enough) {
                c.passed = false;
                c.reason = "insufficient_evidence";
            } else {
                c.passed = cand.offbook_score_rate >=
                           champ.offbook_score_rate - profile.max_offbook_score_drop - kEpsilon;
                if (!c.passed) c.reason = "offbook_regressed";
            }
            c.detail = "champion=" + num(champ.offbook_score_rate) + "(" + std::to_string(champ.offbook_games) +
                       ") candidate=" + num(cand.offbook_score_rate) + "(" + std::to_string(cand.offbook_games) + ")";
            add_check(report, c);
        }

        // 大悪手率は route ごとに増やさない
        {
            BookGateCheck c;
            c.name = "route_blunder";
            c.route = route;
            c.passed = cand.major_blunder_rate <= champ.major_blunder_rate + profile.max_blunder_increase + kEpsilon;
            if (!c.passed) c.reason = "route_blunder_increased";
            c.detail = "champion=" + num(champ.major_blunder_rate) + " candidate=" + num(cand.major_blunder_rate);
            add_check(report, c);
        }
    }

    // holdout frontier の paired A/B（候補対 Champion）。改善を確認する
    const double frontier_score = match_score(evidence.frontier_holdout, "frontier_holdout");
    {
        BookGateCheck c;
        c.name = "frontier_improved";
        const bool enough = evidence.frontier_holdout.games >= profile.min_holdout_games;
        if (!enough) {
            c.passed = false;
            c.reason = "insufficient_evidence";
        } else {
            c.passed = frontier_score >= 0.5 + profile.min_frontier_gain - kEpsilon;
            if (!c.passed) c.reason = "frontier_not_improved";
        }
        c.detail = "score=" + num(frontier_score) + " games=" + std::to_string(evidence.frontier_holdout.games);
        add_check(report, c);
    }

    // Book coverage だけが増えて勝率が上がらない candidate を reject する
    {
        double champ_cov = 0.0;
        double cand_cov = 0.0;
        for (const auto& route : profile.required_routes) {
            const auto cit = evidence.champion_routes.find(route);
            const auto dit = evidence.candidate_routes.find(route);
            if (cit == evidence.champion_routes.end() || dit == evidence.candidate_routes.end()) continue;
            champ_cov += cit->second.book_coverage;
            cand_cov += dit->second.book_coverage;
        }
        const std::size_t n = profile.required_routes.size();
        const double coverage_gain = (cand_cov - champ_cov) / static_cast<double>(n);
        BookGateCheck c;
        c.name = "coverage_gain_requires_score";
        c.passed = !(coverage_gain > kEpsilon && frontier_score < 0.5);
        if (!c.passed) c.reason = "coverage_without_score_gain";
        c.detail = "coverage_gain=" + num(coverage_gain) + " frontier_score=" + num(frontier_score);
        add_check(report, c);
    }

    // global fallback benchmark は非劣性だけを確かめる（全体の退行を見逃さない）
    {
        BookGateCheck c;
        c.name = "global_benchmark";
        const double score = match_score(evidence.global_benchmark, "global_benchmark");
        c.passed = score >= 0.5 - profile.global_margin - kEpsilon;
        if (!c.passed) c.reason = "global_regressed";
        c.detail = "score=" + num(score) + " games=" + std::to_string(evidence.global_benchmark.games);
        add_check(report, c);
    }

    // 推論時間は上限と比べる。計測も上限も無いものは通さない
    {
        BookGateCheck c;
        c.name = "latency";
        if (!profile.max_p95_think_us.has_value()) {
            c.passed = false;
            c.reason = "latency_unmeasured";
            c.detail = "max_p95_think_us が未設定";
        } else if (!evidence.p95_think_us.has_value()) {
            c.passed = false;
            c.reason = "latency_unmeasured";
            c.detail = "p95 思考時間が未計測";
        } else {
            c.passed = *evidence.p95_think_us <= *profile.max_p95_think_us + kEpsilon;
            if (!c.passed) c.reason = "latency_over_budget";
            c.detail = "p95_us=" + num(*evidence.p95_think_us) + " max_us=" + num(*profile.max_p95_think_us);
        }
        add_check(report, c);
    }

    report.promotable = report.failed.empty();
    return report;
}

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
std::vector<std::string> to_promotion_reasons(const BookGateReport& report) {
    if (report.promotable) return {"book_gate:passed"};
    std::vector<std::string> reasons;
    reasons.reserve(report.failed.size());
    for (const auto& f : report.failed) {
        reasons.push_back("book_gate:" + f);
    }
    return reasons;
}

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
std::string book_gate_report_to_json(const BookGateReport& report) {
    std::ostringstream out;
    out << "{\n";
    out << "  \"format\": " << quoted(kBookPromotionReportFormat) << ",\n";
    out << "  \"profile_version\": " << quoted(report.profile_version) << ",\n";
    out << "  \"promotable\": " << (report.promotable ? "true" : "false") << ",\n";
    out << "  \"failed\": [";
    for (std::size_t i = 0; i < report.failed.size(); ++i) {
        out << (i == 0 ? "" : ", ") << quoted(report.failed[i]);
    }
    out << "],\n";
    out << "  \"checks\": [\n";
    for (std::size_t i = 0; i < report.checks.size(); ++i) {
        const auto& c = report.checks[i];
        out << "    {\"name\": " << quoted(c.name)
            << ", \"route\": " << quoted(c.route)
            << ", \"passed\": " << (c.passed ? "true" : "false")
            << ", \"reason\": " << quoted(c.reason)
            << ", \"detail\": " << quoted(c.detail) << "}"
            << (i + 1 == report.checks.size() ? "\n" : ",\n");
    }
    out << "  ]\n}\n";
    return out.str();
}

}  // namespace kadoka::othello::book_gate
