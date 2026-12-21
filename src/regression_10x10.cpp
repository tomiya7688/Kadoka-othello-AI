#include "kadoka_othello/regression_10x10.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iomanip>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/character_band.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/package_loader.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/sha256.hpp"
#include "simple_learning/mlp10.hpp"

namespace kadoka::othello {
namespace {

// 盤面の一辺（この suite は 10x10 専用）
constexpr std::size_t kSide = 10;
// 開始局面の生成に使う固定 seed（10x10_opening_set_v1 の出所）
constexpr std::uint64_t kOpeningSourceSeed = 0x10A0E10C0FFEEULL;
// 開始局面の生成器の識別名と規則
constexpr const char* kOpeningGenerator =
    "kadoka.opening_generator.v1;splitmix64;ply=4..12;mix=strong(position-weight top3)/random;"
    "exclude=pass,terminal,forced-only;dedup=symmetry-canonical";
// 振る舞いの記録で固定する seed
constexpr std::uint64_t kBehaviorSeed = 4242;

/*
{
  "責務": { "SplitMix": "決定的な乱数列を作る。標準ライブラリの分布は処理系で結果が変わるため使わない（#317）" },
  "フィールド": { "state": "内部状態" },
  "補足": ["同じ seed なら、どの処理系でも同じ列になる"]
}
*/
struct SplitMix {
    std::uint64_t state;
    // 次の 64 bit を返す
    std::uint64_t next() noexcept {
        state += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    // 0 以上 bound 未満の値を返す（bound は 1 以上）
    std::size_t below(std::size_t bound) noexcept { return static_cast<std::size_t>(next() % bound); }
};

/*
{
  "責務": { "mix_seed": "seed と添字から、別の領域の seed を決定的に作る（#317）" },
  "引数": { "seed": "元の seed", "index": "添字", "domain": "領域を分ける定数" },
  "戻り値": { "uint64_t": "混ぜた seed" }
}
*/
std::uint64_t mix_seed(std::uint64_t seed, std::uint64_t index, std::uint64_t domain) noexcept {
    SplitMix rng{seed ^ (index * 0xD6E8FEB86659FD93ULL) ^ (domain * 0xA0761D6478BD642FULL)};
    rng.next();
    return rng.next();
}

/*
{
  "責務": { "sha256_prefixed": "文字列の SHA-256 を『sha256:<64桁>』にする（#317）" },
  "引数": { "text": "入力" },
  "戻り値": { "string": "fingerprint" }
}
*/
std::string sha256_prefixed(const std::string& text) { return "sha256:" + sha256_hex(text); }

/*
{
  "責務": { "num": "double を固定の桁数の文字列にする（#317）" },
  "処理": ["非有限の値は null にする", "負のゼロは 0 にそろえる"],
  "引数": { "value": "値" },
  "戻り値": { "string": "小数 6 桁の文字列。非有限は null" }
}
*/
std::string num(double value) {
    if (!std::isfinite(value)) return "null";
    if (value == 0.0) value = 0.0;
    std::ostringstream out;
    out << std::fixed << std::setprecision(6) << value;
    return out.str();
}

// 値が未設定なら null、あれば num で書く
std::string num_opt(const std::optional<double>& value) { return value ? num(*value) : "null"; }

// 値が未設定なら null、あれば整数で書く
std::string uint_opt(const std::optional<std::uint64_t>& value) {
    return value ? std::to_string(*value) : "null";
}

/*
{
  "責務": { "jstr": "JSON の文字列として書く（引用符・制御文字を退避する）（#317）" },
  "引数": { "value": "文字列" },
  "戻り値": { "string": "前後の引用符を含む JSON 文字列" }
}
*/
std::string jstr(const std::string& value) {
    std::string out = "\"";
    for (const char ch : value) {
        switch (ch) {
        case '\\': out += "\\\\"; break;
        case '"': out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: out += ch; break;
        }
    }
    out += "\"";
    return out;
}

/*
{
  "責務": { "position_weight": "開始局面の生成で『強い側』が使う、盤面の位置の重みを返す（#317）" },
  "処理": ["角を最も高く、角の斜め隣（X）を最も低く、角の隣（C）を低く、辺を少し高くする"],
  "引数": { "position": "マス" },
  "戻り値": { "int": "重み" }
}
*/
int position_weight(Position position) noexcept {
    const std::size_t last = kSide - 1;
    const bool row_edge = position.row == 0 || position.row == last;
    const bool col_edge = position.col == 0 || position.col == last;
    if (row_edge && col_edge) return 100;
    const bool row_near = position.row == 1 || position.row == last - 1;
    const bool col_near = position.col == 1 || position.col == last - 1;
    if (row_near && col_near) return -40;
    if ((row_edge && col_near) || (col_edge && row_near)) return -20;
    if (row_edge || col_edge) return 5;
    return 0;
}

/*
{
  "責務": { "choose_opening_move": "開始局面の生成で 1 手を選ぶ（#317）" },
  "処理": ["強い側は位置の重みの上位 3 手から、ランダムな側は全合法手から乱数で選ぶ"],
  "引数": { "legal": "合法手（空でない）", "strong": "強い側か", "rng": "乱数" },
  "戻り値": { "Position": "選んだ手" }
}
*/
Position choose_opening_move(std::vector<Position> legal, bool strong, SplitMix& rng) {
    if (!strong) return legal[rng.below(legal.size())];
    std::stable_sort(legal.begin(), legal.end(), [](Position a, Position b) {
        return position_weight(a) > position_weight(b);
    });
    return legal[rng.below(std::min<std::size_t>(3, legal.size()))];
}

/*
{
  "責務": { "canonical_key": "局面を対称変換で正準化した文字列にする（重複の判定に使う）（#317）" },
  "引数": { "game": "対局" },
  "戻り値": { "string": "正準形の文字列" }
}
*/
std::string canonical_key(const Game& game) {
    const PositionIdentity identity = make_position_identity(game.board(), game.current_player(), game.ruleset());
    return serialize_position_identity(canonicalize_position_identity(identity).canonical);
}

/*
{
  "責務": { "pair_score": "1 局の結果を、指定した側から見た得点にする（#317）" },
  "引数": { "game": "対局の記録", "as_black": "見る側が黒か" },
  "戻り値": { "double": "勝ち 1・引き分け 0.5・負け 0" }
}
*/
double pair_score(const LeagueGameRecord& game, bool as_black) noexcept {
    if (game.outcome == LeagueGameOutcome::Draw) return 0.5;
    const bool black_won = game.outcome == LeagueGameOutcome::BlackWin;
    return black_won == as_black ? 1.0 : 0.0;
}

/*
{
  "責務": { "format_detail": "検査の詳細を『名前=値』の並びにする（#317）" },
  "引数": { "parts": "文字列の並び" },
  "戻り値": { "string": "空白区切り" }
}
*/
std::string join_detail(const std::vector<std::string>& parts) {
    std::string out;
    for (const std::string& part : parts) {
        if (!out.empty()) out += " ";
        out += part;
    }
    return out;
}

// 小数 4 桁の文字列（検査の詳細用）
std::string d4(double value) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(4) << value;
    return out.str();
}

/*
{
  "責務": { "interval_check": "『first が 0.5 を超えるか』を区間から判定する（#317）" },
  "処理": ["下限が 0.5 を超えれば Pass", "上限が 0.5 以下なら Fail", "それ以外は Undetermined"],
  "引数": { "name": "検査の名前", "interval": "区間", "min_pairs": "証拠の下限", "extra": "詳細に足す文字列" },
  "戻り値": { "GateCheck": "検査結果" },
  "補足": ["対の数が下限に満たない時は、区間が合格でも Undetermined にする"]
}
*/
GateCheck interval_check(const std::string& name, const ScoreInterval& interval, std::size_t min_pairs) {
    GateCheck check;
    check.name = name;
    const std::string numbers = join_detail({"pairs=" + std::to_string(interval.pairs), "mean=" + d4(interval.mean),
                                             "lower=" + d4(interval.lower), "upper=" + d4(interval.upper)});
    if (interval.pairs < min_pairs) {
        check.verdict = GateVerdict::Undetermined;
        check.detail = "insufficient_evidence " + numbers + " min_pairs=" + std::to_string(min_pairs);
    } else if (interval.lower > 0.5) {
        check.verdict = GateVerdict::Pass;
        check.detail = numbers;
    } else if (interval.upper <= 0.5) {
        check.verdict = GateVerdict::Fail;
        check.detail = "not_above_half " + numbers;
    } else {
        check.verdict = GateVerdict::Undetermined;
        check.detail = "interval_contains_half " + numbers;
    }
    return check;
}

/*
{
  "責務": { "environment_check": "実行環境の fingerprint があるかを検査する（#402）" },
  "引数": { "fingerprint": "実行環境の fingerprint" },
  "戻り値": { "GateCheck": "空なら Undetermined" }
}
*/
GateCheck environment_check(const std::string& fingerprint) {
    GateCheck check{"execution_environment", GateVerdict::Pass, fingerprint};
    if (fingerprint.empty()) {
        check.verdict = GateVerdict::Undetermined;
        check.detail = "environment_fingerprint_missing";
    }
    return check;
}

/*
{
  "責務": { "range_check": "値が範囲に入るかを検査する。値が無ければ Undetermined（#317）" },
  "引数": { "name": "検査の名前", "value": "値", "low・high": "範囲（両端を含む）" },
  "戻り値": { "GateCheck": "検査結果" }
}
*/
GateCheck range_check(const std::string& name, const std::optional<double>& value, double low, double high) {
    GateCheck check{name, GateVerdict::Pass, ""};
    if (!value) {
        check.verdict = GateVerdict::Undetermined;
        check.detail = "not_measured";
        return check;
    }
    check.detail = "value=" + d4(*value) + " range=[" + d4(low) + "," + d4(high) + "]";
    if (!(*value >= low && *value <= high)) check.verdict = GateVerdict::Fail;
    return check;
}

/*
{
  "責務": { "diag_value": "inspect の診断から key の値を読む。無ければ空（#317）" },
  "引数": { "inspection": "診断", "key": "キー" },
  "戻り値": { "string": "値" }
}
*/
std::string diag_value(const AIInspection& inspection, const std::string& key) {
    for (const AIDiagnostic& diagnostic : inspection.diagnostics) {
        if (diagnostic.key == key) return diagnostic.value;
    }
    return {};
}

/*
{
  "責務": { "participants_effective_config": "報告の実効設定の fingerprint を作る（profile の固定値と参加者の実効設定）（#317）" },
  "引数": { "profile": "profile", "records": "参加者の記録" },
  "戻り値": { "string": "sha256:<64桁>" }
}
*/
std::string effective_config_of(const RegressionProfile& profile, const std::vector<RegressionParticipantRecord>& records) {
    std::ostringstream text;
    text << "kadoka.regression_config.v1\n"
         << "suite_version=" << kRegressionSuiteVersion << "\n"
         << "profile=" << profile.id << "@" << profile.version << "\n"
         << "min_pairs=" << profile.min_pairs << " max_pairs=" << profile.max_pairs
         << " pairs_per_seed=" << profile.pairs_per_seed << "\n"
         << "z=" << num(profile.z_one_sided) << " max_rd=" << num(profile.max_rd)
         << " holdout_margin=" << num(profile.holdout_margin) << "\n"
         << "max_model_bytes=" << profile.max_model_bytes << " max_latency_p95_us=" << num(profile.max_latency_p95_us)
         << " ratio=" << num(profile.max_latency_regression_ratio)
         << " allocs=" << profile.max_allocations_per_think << "\n";
    for (const RegressionParticipantRecord& record : records) {
        text << "participant=" << record.effective_config_fingerprint << "\n";
    }
    return sha256_prefixed(text.str());
}

}  // namespace

std::string_view regression_family_id(RegressionFamily family) noexcept {
    switch (family) {
    case RegressionFamily::EvaluateLearning: return "kadoka.evaluate_learning";
    case RegressionFamily::SimpleLearning: return "kadoka.simple_learning";
    case RegressionFamily::ObakeKadoka: return "kadoka.obake_kadoka";
    case RegressionFamily::ObakeMaru: return "kadoka.obake_maru";
    }
    return "";
}

bool regression_family_supported(RegressionFamily family) noexcept {
    return family != RegressionFamily::EvaluateLearning;
}

void require_regression_family_supported(RegressionFamily family) {
    if (!regression_family_supported(family)) {
        throw std::invalid_argument(std::string("regression family is unsupported on 10x10: ") +
                                    std::string(regression_family_id(family)) +
                                    " (no 10x10 package exists; not substituted)");
    }
}

std::string_view gate_verdict_name(GateVerdict verdict) noexcept {
    switch (verdict) {
    case GateVerdict::Pass: return "pass";
    case GateVerdict::Fail: return "fail";
    case GateVerdict::Undetermined: return "undetermined";
    case GateVerdict::Unsupported: return "unsupported";
    case GateVerdict::NotApplicable: return "not_applicable";
    }
    return "";
}

GateResult combine_gate_checks(std::vector<GateCheck> checks) {
    GateResult result;
    bool any_unsupported = false;
    bool any_fail = false;
    bool any_undetermined = false;
    bool any_counted = false;
    for (const GateCheck& check : checks) {
        if (check.verdict == GateVerdict::NotApplicable) continue;
        any_counted = true;
        if (check.verdict == GateVerdict::Unsupported) any_unsupported = true;
        if (check.verdict == GateVerdict::Fail) any_fail = true;
        if (check.verdict == GateVerdict::Undetermined) any_undetermined = true;
        if (check.verdict != GateVerdict::Pass) {
            result.reasons.push_back(check.name + ": " + std::string(gate_verdict_name(check.verdict)) + " " +
                                     check.detail);
        }
    }
    if (!any_counted) {
        result.verdict = GateVerdict::Undetermined;
    } else if (any_unsupported) {
        result.verdict = GateVerdict::Unsupported;
    } else if (any_fail) {
        result.verdict = GateVerdict::Fail;
    } else if (any_undetermined) {
        result.verdict = GateVerdict::Undetermined;
    } else {
        result.verdict = GateVerdict::Pass;
    }
    result.checks = std::move(checks);
    return result;
}

RegressionProfile regression_profile(std::string_view id) {
    RegressionProfile profile;
    profile.id = std::string(id);
    if (id == kProfileSimpleLightweight) {
        // Simple Learning の昇格用。探索なし・モデル 1 MiB 未満・latency の回帰上限あり
        profile.max_latency_p95_us = 2000.0;
        return profile;
    }
    if (id == kProfileEvaluateStandard) {
        // Evaluate Learning 用。同じ時間・探索の予算で baseline と比べる（10x10 版の package が無く未対応）
        profile.max_latency_p95_us = 50000.0;
        return profile;
    }
    if (id == kProfileObakeCharacter) {
        profile.max_latency_p95_us = 5000.0;
        // 実測から決めた暫定値（doc/regression-10x10.md に実測を記録）
        profile.maru_random_radius = 120.0;
        profile.kadoka_max_above_random = 400.0;
        profile.diversity_floor = 0.30;
        profile.kadoka_invalid_per_call_min = 0.25;
        profile.kadoka_invalid_per_call_max = 1.25;
        profile.maru_invalid_per_call_min = 0.25;
        profile.maru_invalid_per_call_max = 1.25;
        profile.character_failure_rate_max = 0.02;
        return profile;
    }
    throw std::invalid_argument("unknown regression profile: " + std::string(id));
}

OpeningArtifact generate_opening_artifact_10x10_v1() {
    OpeningArtifact artifact;
    artifact.set.name = "10x10_opening_set_v1";
    artifact.set.version = 1;
    artifact.source_seed = kOpeningSourceSeed;
    artifact.generator = kOpeningGenerator;

    SplitMix rng{kOpeningSourceSeed};
    std::set<std::string> seen;
    constexpr std::size_t kTarget = 64;
    constexpr std::size_t kMaxAttempts = 50000;
    for (std::size_t attempt = 0; attempt < kMaxAttempts && artifact.set.openings.size() < kTarget; ++attempt) {
        Game game(kSide);
        const std::size_t plies = 4 + rng.below(9);
        // 黒と白の方針を試行ごとに混ぜる（強い×強い・強い×ランダム・ランダム×強い・ランダム×ランダム）
        const bool black_strong = (attempt & 1U) != 0;
        const bool white_strong = (attempt & 2U) != 0;
        std::vector<Position> moves;
        bool ok = true;
        for (std::size_t ply = 0; ply < plies && ok; ++ply) {
            if (game.status() != GameStatus::Playing || game.can_pass()) {
                ok = false;
                break;
            }
            const Player mover = game.current_player();
            const Position move = choose_opening_move(game.legal_moves(), mover == Player::Black ? black_strong : white_strong, rng);
            if (!game.play(move)) {
                ok = false;
                break;
            }
            moves.push_back(move);
            // 次の手番が同じ側（相手がパス）なら、交互に打つ手順ではないので捨てる
            if (game.status() == GameStatus::Playing && game.current_player() == mover) ok = false;
        }
        if (!ok || game.status() != GameStatus::Playing || game.can_pass() || game.legal_moves().size() < 2) continue;
        if (!seen.insert(canonical_key(game)).second) continue;
        artifact.set.openings.push_back(std::move(moves));
    }
    if (artifact.set.openings.size() != kTarget) {
        throw std::runtime_error("opening generator could not collect 64 positions");
    }

    artifact.set_fingerprint = opening_set_fingerprint(artifact.set, kSide);
    std::ostringstream text;
    text << "kadoka.opening_artifact.v1\n"
         << "set_fingerprint=" << artifact.set_fingerprint << "\n"
         << "source_seed=" << artifact.source_seed << "\n"
         << "generator=" << artifact.generator << "\n"
         << "source_models=" << artifact.source_model_fingerprints.size() << "\n";
    artifact.fingerprint = sha256_prefixed(text.str());
    return artifact;
}

std::string opening_artifact_json(const OpeningArtifact& artifact) {
    std::ostringstream out;
    out << "{\n"
        << "  \"schema\": \"kadoka.10x10_opening_artifact.v1\",\n"
        << "  \"name\": " << jstr(artifact.set.name) << ",\n"
        << "  \"version\": " << artifact.set.version << ",\n"
        << "  \"board_size\": " << kSide << ",\n"
        << "  \"source_seed\": " << artifact.source_seed << ",\n"
        << "  \"generator\": " << jstr(artifact.generator) << ",\n"
        << "  \"source_model_fingerprints\": [";
    for (std::size_t i = 0; i < artifact.source_model_fingerprints.size(); ++i) {
        out << (i == 0 ? "" : ", ") << jstr(artifact.source_model_fingerprints[i]);
    }
    out << "],\n"
        << "  \"set_fingerprint\": " << jstr(artifact.set_fingerprint) << ",\n"
        << "  \"fingerprint\": " << jstr(artifact.fingerprint) << ",\n"
        << "  \"openings\": [\n";
    for (std::size_t i = 0; i < artifact.set.openings.size(); ++i) {
        out << "    [";
        const auto& moves = artifact.set.openings[i];
        for (std::size_t j = 0; j < moves.size(); ++j) {
            out << (j == 0 ? "" : ", ") << "[" << moves[j].row << "," << moves[j].col << "]";
        }
        out << "]" << (i + 1 < artifact.set.openings.size() ? "," : "") << "\n";
    }
    out << "  ]\n}\n";
    return out.str();
}

std::vector<std::uint64_t> regression_seed_set(std::size_t count) {
    std::vector<std::uint64_t> seeds;
    seeds.reserve(count);
    for (std::size_t i = 0; i < count; ++i) seeds.push_back(mix_seed(0x5EED10ULL, i, 1));
    return seeds;
}

ScoreInterval score_interval(const std::vector<double>& pair_scores, double z) {
    if (!std::isfinite(z) || z < 0.0) throw std::invalid_argument("score_interval z must be finite and non-negative");
    ScoreInterval interval;
    interval.pairs = pair_scores.size();
    if (pair_scores.empty()) {
        interval.lower = 0.0;
        interval.upper = 1.0;
        return interval;
    }
    double sum = 0.0;
    for (const double score : pair_scores) {
        if (!std::isfinite(score) || score < 0.0 || score > 1.0) {
            throw std::invalid_argument("pair score must be within 0..1");
        }
        sum += score;
    }
    const double n = static_cast<double>(pair_scores.size());
    interval.mean = sum / n;
    double squares = 0.0;
    for (const double score : pair_scores) squares += (score - interval.mean) * (score - interval.mean);
    // 標本が 1 つだけの時は分散が決まらないので、区間を全体にする
    if (pair_scores.size() < 2) {
        interval.lower = 0.0;
        interval.upper = 1.0;
        return interval;
    }
    interval.standard_error = std::sqrt(squares / (n - 1.0) / n);
    interval.lower = std::max(0.0, interval.mean - z * interval.standard_error);
    interval.upper = std::min(1.0, interval.mean + z * interval.standard_error);
    return interval;
}

RegressionPoolState make_regression_pool(
    const std::vector<RegressionParticipantSpec>& specs, const std::vector<LeaguePairing>& pairings,
    const OpeningArtifact& opening, const std::string& execution_environment) {
    if (execution_environment.empty()) {
        throw std::invalid_argument("regression requires an execution environment fingerprint input");
    }
    if (specs.size() < 2 || pairings.empty()) {
        throw std::invalid_argument("regression pool requires two participants and one pairing");
    }
    RegressionPoolState state;
    for (const RegressionParticipantSpec& spec : specs) {
        LeagueParticipantConfig config;
        config.manifest_path = spec.manifest_path;
        config.board_size = kSide;
        config.seed = spec.seed;
        config.config_hash = spec.config_hash;
        state.participants.push_back(load_league_participant(config));
        state.labels.push_back(spec.label);
    }
    for (const LeaguePairing& pairing : pairings) {
        if (pairing.first >= specs.size() || pairing.second >= specs.size() || pairing.first == pairing.second) {
            throw std::invalid_argument("regression pairing references an invalid participant");
        }
    }
    state.pairings = pairings;
    state.ratings.assign(specs.size(), LeagueRating{});
    state.pair_scores.assign(pairings.size(), {});
    state.opening_set_fingerprint = opening.fingerprint;
    state.execution_environment = execution_environment;
    return state;
}

void play_regression_seeds(
    RegressionPoolState& state, const OpeningArtifact& opening, const std::vector<std::uint64_t>& seeds) {
    for (const std::uint64_t seed : seeds) {
        for (std::size_t index = 0; index < opening.set.openings.size(); ++index) {
            LeagueRunConfig config;
            config.games_per_color = 1;
            config.seed = mix_seed(seed, index, 2);
            config.collect_metrics = true;
            config.time_profile = state.time_profile;
            config.opening_set = state.opening_set_fingerprint;
            config.execution_environment = state.execution_environment;
            config.opening_moves = opening.set.openings[index];
            LeagueRunResult result =
                run_league_schedule(state.participants, state.ratings, state.pairings, config);
            // 組ごとに 2 局（先に書いた側が黒・白の順）が並ぶ
            for (std::size_t p = 0; p < state.pairings.size(); ++p) {
                const double as_black = pair_score(result.games[2 * p], true);
                const double as_white = pair_score(result.games[2 * p + 1], false);
                state.pair_scores[p].push_back((as_black + as_white) / 2.0);
            }
            // table は rating 順に並ぶため、participant_id で元の順へ戻す
            for (const LeagueTableEntry& entry : result.table) {
                for (std::size_t i = 0; i < state.participants.size(); ++i) {
                    if (state.participants[i].participant_id == entry.participant.participant_id) {
                        state.ratings[i] = entry.rating;
                    }
                }
            }
            for (LeagueGameRecord& game : result.games) state.games.push_back(std::move(game));
        }
        state.seeds_used.push_back(seed);
    }
}

RegressionMatchup summarize_regression_matchup(const RegressionPoolState& state, std::size_t pairing_index, double z) {
    if (pairing_index >= state.pairings.size()) throw std::invalid_argument("regression pairing index out of range");
    const LeaguePairing pairing = state.pairings[pairing_index];
    const LeagueParticipant& first = state.participants[pairing.first];
    const LeagueParticipant& second = state.participants[pairing.second];
    RegressionMatchup matchup;
    matchup.first_label = state.labels[pairing.first];
    matchup.second_label = state.labels[pairing.second];
    matchup.first_participant_id = first.participant_id;
    matchup.second_participant_id = second.participant_id;
    matchup.score = score_interval(state.pair_scores[pairing_index], z);
    matchup.pairs = state.pair_scores[pairing_index].size();
    double disc_total = 0.0;
    for (const LeagueGameRecord& game : state.games) {
        const bool first_black = game.black_participant_id == first.participant_id;
        const bool first_white = game.white_participant_id == first.participant_id;
        const bool second_black = game.black_participant_id == second.participant_id;
        const bool second_white = game.white_participant_id == second.participant_id;
        if (!((first_black && second_white) || (first_white && second_black))) continue;
        ++matchup.games;
        const double first_score = pair_score(game, first_black);
        if (first_score == 1.0) ++matchup.first_wins;
        else if (first_score == 0.0) ++matchup.first_losses;
        else ++matchup.draws;
        const double black = static_cast<double>(game.black_discs);
        const double white = static_cast<double>(game.white_discs);
        disc_total += first_black ? black - white : white - black;
    }
    matchup.mean_disc_difference = matchup.games == 0 ? 0.0 : disc_total / static_cast<double>(matchup.games);
    matchup.first_rating = state.ratings[pairing.first];
    matchup.second_rating = state.ratings[pairing.second];
    matchup.glicko_delta = matchup.first_rating.rating - matchup.second_rating.rating;
    return matchup;
}

std::optional<std::uint64_t> regression_model_bytes(const AIPackageManifest& manifest) {
    if (manifest.id == regression_family_id(RegressionFamily::SimpleLearning)) {
        return static_cast<std::uint64_t>(simple_learning::kParameterCount) * sizeof(float);
    }
    if (manifest.model.empty()) return std::nullopt;
    std::error_code error;
    const std::filesystem::path path = std::filesystem::path(manifest.source_directory) / manifest.model;
    const std::uintmax_t size = std::filesystem::file_size(path, error);
    if (error) return std::nullopt;
    return static_cast<std::uint64_t>(size);
}

std::vector<RegressionParticipantRecord> regression_participant_records(
    const RegressionPoolState& state, const std::vector<std::string>& families) {
    const LeagueMetricsSummary summary = summarize_league_games(state.games);
    std::vector<RegressionParticipantRecord> records;
    for (std::size_t i = 0; i < state.participants.size(); ++i) {
        const LeagueParticipant& participant = state.participants[i];
        RegressionParticipantRecord record;
        record.label = state.labels[i];
        record.family = i < families.size() ? families[i] : std::string();
        record.participant_id = participant.participant_id;
        record.package_fingerprint = participant.fingerprints.package;
        record.effective_config_fingerprint = participant.fingerprints.effective_config;
        record.participant_fingerprint = participant.fingerprints.participant;
        record.model_bytes = regression_model_bytes(participant.manifest);
        record.rating = state.ratings[i];
        for (const LeagueParticipantMetrics& metrics : summary.participants) {
            if (metrics.participant_id != participant.participant_id) continue;
            record.games = metrics.games;
            const double failures = static_cast<double>(metrics.timeouts + metrics.ai_errors +
                                                        metrics.ai_cancellations + metrics.retry_limit_forfeits);
            record.failure_rate = metrics.games == 0 ? 0.0 : failures / static_cast<double>(metrics.games);
            record.invalid_attempts = metrics.invalid_attempts;
            record.invalid_per_call = metrics.invalid_attempts_per_ai_call;
            record.latency_p50_us = metrics.latency_p50_us;
            record.latency_p95_us = metrics.latency_p95_us;
            record.score = metrics.score;
            record.mean_disc_difference = metrics.mean_disc_difference;
        }
        records.push_back(std::move(record));
    }
    return records;
}

BehaviorTrace trace_obake_behavior(
    const std::string& manifest_path, RegressionFamily family, const OpeningArtifact& opening, std::size_t positions,
    std::size_t calls, std::uint64_t seed) {
    if (family != RegressionFamily::ObakeKadoka && family != RegressionFamily::ObakeMaru) {
        throw std::invalid_argument("behavior trace supports only Obake Kadoka and Obake Maru");
    }
    if (calls < 2) throw std::invalid_argument("behavior trace requires at least 2 calls per position");
    const std::size_t count = std::min(positions, opening.set.openings.size());
    const LoadedAIPackage package = load_ai_package(load_ai_manifest(manifest_path));
    const std::unique_ptr<IAIEngine> engine =
        package.create_match_instance(MatchAIContext{"regression-trace", "trace", seed});
    BehaviorTrace trace;
    trace.family = std::string(regression_family_id(family));
    trace.seed = seed;
    trace.calls_per_position = calls;
    trace.positions = count;
    trace.reject_memory_ok = true;
    for (std::size_t index = 0; index < count; ++index) {
        Game game(kSide);
        for (const Position& move : opening.set.openings[index]) {
            if (!game.play(move)) throw std::invalid_argument("opening move is illegal in behavior trace");
        }
        std::set<std::pair<std::size_t, std::size_t>> distinct;
        for (std::size_t call = 0; call < calls; ++call) {
            const AIInspection inspection =
                engine->inspect(AIInput{&game.board(), game.current_player(), {}, game.ruleset()});
            const auto selected = ai_output_selected_move(inspection.output);
            if (!selected) throw std::invalid_argument("behavior trace: engine returned no move");
            bool rejected = false;
            if (family == RegressionFamily::ObakeKadoka) {
                const std::string value = diag_value(inspection, "inferred_rejected_attempts");
                if (value.empty()) throw std::invalid_argument("behavior trace: missing inferred_rejected_attempts");
                rejected = value != "0";
            } else {
                const std::string value = diag_value(inspection, "last_rejected");
                if (value.empty()) throw std::invalid_argument("behavior trace: missing last_rejected");
                rejected = value == "true";
            }
            // reject-memory: 同じ盤面が続く間、初回は推定なし・2 回目以降は推定あり
            if (rejected != (call != 0)) trace.reject_memory_ok = false;
            trace.moves.push_back(*selected);
            trace.rejected_flags.push_back(rejected);
            distinct.insert({selected->row, selected->col});
        }
        trace.distinct_squares += distinct.size();
        trace.attempts += calls;
    }
    trace.diversity = trace.attempts == 0 ? 0.0 : static_cast<double>(trace.distinct_squares) / static_cast<double>(trace.attempts);
    return trace;
}

std::string behavior_trace_json(const BehaviorTrace& trace) {
    std::ostringstream out;
    out << "{\n  \"schema\": \"kadoka.10x10_behavior_trace.v1\",\n"
        << "  \"family\": " << jstr(trace.family) << ",\n"
        << "  \"seed\": " << trace.seed << ",\n"
        << "  \"positions\": " << trace.positions << ",\n"
        << "  \"calls_per_position\": " << trace.calls_per_position << ",\n"
        << "  \"distinct_squares\": " << trace.distinct_squares << ",\n"
        << "  \"attempts\": " << trace.attempts << ",\n"
        << "  \"diversity\": " << num(trace.diversity) << ",\n"
        << "  \"reject_memory_ok\": " << (trace.reject_memory_ok ? "true" : "false") << ",\n"
        << "  \"trace\": [\n";
    for (std::size_t p = 0; p < trace.positions; ++p) {
        out << "    {\"moves\": [";
        for (std::size_t c = 0; c < trace.calls_per_position; ++c) {
            const Position move = trace.moves[p * trace.calls_per_position + c];
            out << (c == 0 ? "" : ", ") << "[" << move.row << "," << move.col << "]";
        }
        out << "], \"rejected\": [";
        for (std::size_t c = 0; c < trace.calls_per_position; ++c) {
            out << (c == 0 ? "" : ", ") << (trace.rejected_flags[p * trace.calls_per_position + c] ? 1 : 0);
        }
        out << "]}" << (p + 1 < trace.positions ? "," : "") << "\n";
    }
    out << "  ]\n}\n";
    return out.str();
}

GateResult evaluate_simple_gate(const SimpleGateInput& input, const RegressionProfile& profile) {
    std::vector<GateCheck> checks;
    const RegressionMatchup& matchup = input.matchup;
    GateCheck score = interval_check("score_lower_bound_vs_kadoka", matchup.score, profile.min_pairs);
    if (score.verdict == GateVerdict::Undetermined && matchup.score.pairs >= profile.min_pairs) {
        score.detail += input.reached_limit ? " at_pair_limit" : " needs_more_pairs";
    }
    checks.push_back(score);

    GateCheck delta{"glicko_delta", GateVerdict::Pass, "delta=" + d4(matchup.glicko_delta)};
    if (!(matchup.glicko_delta > 0.0)) delta.verdict = GateVerdict::Fail;
    checks.push_back(delta);

    GateCheck deviation{"rating_deviation", GateVerdict::Pass,
                        "rd=" + d4(input.candidate.rating.deviation) + " max=" + d4(profile.max_rd)};
    if (!(input.candidate.rating.deviation <= profile.max_rd)) deviation.verdict = GateVerdict::Undetermined;
    checks.push_back(deviation);

    GateCheck invalid{"invalid_proposals", GateVerdict::Pass,
                      "count=" + std::to_string(input.candidate.invalid_attempts)};
    if (input.candidate.invalid_attempts != 0) invalid.verdict = GateVerdict::Fail;
    checks.push_back(invalid);

    GateCheck failures{"timeout_failure", GateVerdict::Pass, "rate=" + d4(input.candidate.failure_rate)};
    if (input.candidate.failure_rate != 0.0) failures.verdict = GateVerdict::Fail;
    checks.push_back(failures);

    GateCheck holdout{"holdout_no_severe_regression", GateVerdict::Pass, ""};
    if (!input.holdout) {
        holdout.verdict = GateVerdict::Undetermined;
        holdout.detail = "holdout_not_run";
    } else {
        holdout.detail = "holdout_mean=" + d4(input.holdout->mean) + " main_mean=" + d4(matchup.score.mean) +
                         " margin=" + d4(profile.holdout_margin);
        if (input.holdout->mean < matchup.score.mean - profile.holdout_margin) holdout.verdict = GateVerdict::Fail;
    }
    checks.push_back(holdout);

    GateCheck size{"model_size", GateVerdict::Pass, ""};
    if (!input.candidate.model_bytes) {
        size.verdict = GateVerdict::Undetermined;
        size.detail = "model_size_not_measured";
    } else {
        size.detail = "bytes=" + std::to_string(*input.candidate.model_bytes) + " limit=" + std::to_string(profile.max_model_bytes);
        if (*input.candidate.model_bytes >= profile.max_model_bytes) size.verdict = GateVerdict::Fail;
    }
    checks.push_back(size);

    GateCheck latency = range_check("latency_p95_absolute", input.candidate.latency_p95_us, 0.0, profile.max_latency_p95_us);
    checks.push_back(latency);

    GateCheck allocations{"allocations_per_think", GateVerdict::Pass, ""};
    if (!input.resources.allocations_per_think) {
        allocations.verdict = GateVerdict::Undetermined;
        allocations.detail = "not_measured";
    } else {
        allocations.detail = "count=" + std::to_string(*input.resources.allocations_per_think) +
                             " limit=" + std::to_string(profile.max_allocations_per_think);
        if (*input.resources.allocations_per_think > profile.max_allocations_per_think) allocations.verdict = GateVerdict::Fail;
    }
    checks.push_back(allocations);

    GateCheck relative{"latency_regression_vs_champion", GateVerdict::NotApplicable, "no_champion_baseline"};
    if (input.resources.baseline_latency_p95_us) {
        if (input.environment_fingerprint.empty() ||
            input.resources.baseline_environment_fingerprint != input.environment_fingerprint) {
            relative.verdict = GateVerdict::Undetermined;
            relative.detail = "baseline_environment_mismatch";
        } else if (!input.candidate.latency_p95_us) {
            relative.verdict = GateVerdict::Undetermined;
            relative.detail = "candidate_latency_missing";
        } else {
            const double limit = *input.resources.baseline_latency_p95_us * profile.max_latency_regression_ratio;
            relative.verdict = *input.candidate.latency_p95_us <= limit ? GateVerdict::Pass : GateVerdict::Fail;
            relative.detail = "candidate=" + d4(*input.candidate.latency_p95_us) + " limit=" + d4(limit);
        }
    }
    checks.push_back(relative);
    checks.push_back(environment_check(input.environment_fingerprint));
    return combine_gate_checks(std::move(checks));
}

GateResult evaluate_obake_gate(const ObakeGateInput& input, const RegressionProfile& profile) {
    std::vector<GateCheck> checks;
    checks.push_back(interval_check("order_maru_below_kadoka_score", input.kadoka_vs_maru.score, profile.min_pairs));

    GateCheck order{"order_maru_below_kadoka_rating", GateVerdict::Pass,
                    "maru=" + d4(input.maru_rating) + " kadoka=" + d4(input.kadoka_rating)};
    if (!(input.maru_rating < input.kadoka_rating)) order.verdict = GateVerdict::Fail;
    checks.push_back(order);

    CharacterRatings ratings{input.random_rating, input.maru_rating, input.kadoka_rating,
                             input.learned_reference_rating.value_or(0.0)};
    CharacterBandOptions options;
    options.random_radius = profile.maru_random_radius;
    options.board_size = kSide;
    const CharacterBandReport maru_band = check_random_neighborhood_below_kadoka(input.maru_rating, ratings, options);
    GateCheck maru{"maru_band_random_neighborhood", maru_band.passed ? GateVerdict::Pass : GateVerdict::Fail,
                   "distance_from_random=" + d4(maru_band.distance_from_random)};
    for (const std::string& reason : maru_band.reasons) maru.detail += " " + reason;
    checks.push_back(maru);

    GateCheck kadoka{"kadoka_band_between_maru_and_learned", GateVerdict::Undetermined, "learned_reference_missing"};
    if (input.learned_reference_rating) {
        const CharacterBandReport band = check_maru_kadoka_evaluate_band(input.kadoka_rating, ratings, options);
        kadoka.verdict = band.passed ? GateVerdict::Pass : GateVerdict::Fail;
        kadoka.detail = "learned_reference=" + d4(*input.learned_reference_rating);
        for (const std::string& reason : band.reasons) kadoka.detail += " " + reason;
    }
    checks.push_back(kadoka);

    // target band を超えて強くなりすぎた Kadoka は不合格にする（単純な優勢では昇格しない）
    GateCheck over{"kadoka_not_over_target_band", GateVerdict::Pass,
                   "above_random=" + d4(input.kadoka_rating - input.random_rating) +
                       " max=" + d4(profile.kadoka_max_above_random)};
    if (input.kadoka_rating - input.random_rating > profile.kadoka_max_above_random) over.verdict = GateVerdict::Fail;
    checks.push_back(over);

    for (const bool is_kadoka : {true, false}) {
        const std::string name = is_kadoka ? "kadoka" : "maru";
        const std::optional<bool>& fixture = is_kadoka ? input.kadoka_fixture_matches : input.maru_fixture_matches;
        GateCheck check{name + "_fixed_seed_fixture", GateVerdict::Pass, "matches"};
        if (!fixture) {
            check.verdict = GateVerdict::Undetermined;
            check.detail = "fixture_not_checked";
        } else if (!*fixture) {
            check.verdict = GateVerdict::Fail;
            check.detail = "fixture_mismatch";
        }
        checks.push_back(check);

        const BehaviorTrace& trace = is_kadoka ? input.kadoka_trace : input.maru_trace;
        GateCheck diversity{name + "_diversity_floor", trace.diversity >= profile.diversity_floor ? GateVerdict::Pass : GateVerdict::Fail,
                            "diversity=" + d4(trace.diversity) + " floor=" + d4(profile.diversity_floor)};
        checks.push_back(diversity);

        const RegressionParticipantRecord& record = is_kadoka ? input.kadoka : input.maru;
        checks.push_back(range_check(name + "_invalid_attempts_per_call", record.invalid_per_call,
                                     is_kadoka ? profile.kadoka_invalid_per_call_min : profile.maru_invalid_per_call_min,
                                     is_kadoka ? profile.kadoka_invalid_per_call_max : profile.maru_invalid_per_call_max));

        GateCheck memory{name + "_reject_memory", trace.reject_memory_ok ? GateVerdict::Pass : GateVerdict::Fail,
                         trace.reject_memory_ok ? "first_call_clean_then_inferred" : "reject_memory_violated"};
        checks.push_back(memory);

        // character 自身の投了（再試行の上限）は性格の一部なので、範囲で見る。範囲外なら回帰として不合格にする
        checks.push_back(range_check(name + "_failure_rate", record.failure_rate, 0.0, profile.character_failure_rate_max));
    }
    checks.push_back(environment_check(input.environment_fingerprint));
    return combine_gate_checks(std::move(checks));
}

GateResult evaluate_evaluate_gate() {
    return combine_gate_checks({GateCheck{"evaluate_learning_10x10_package", GateVerdict::Unsupported,
                                          "evaluate_learning_10x10_package_missing"}});
}

std::string regression_execution_environment() {
    std::ostringstream out;
#if defined(__clang__)
    out << "compiler=clang-" << __clang_major__ << "." << __clang_minor__;
#elif defined(__GNUC__)
    out << "compiler=gcc-" << __GNUC__ << "." << __GNUC_MINOR__;
#elif defined(_MSC_VER)
    out << "compiler=msvc-" << _MSC_VER;
#else
    out << "compiler=unknown";
#endif
#if defined(_WIN32)
    out << ";os=windows";
#elif defined(__APPLE__)
    out << ";os=macos";
#elif defined(__linux__)
    out << ";os=linux";
#else
    out << ";os=unknown";
#endif
    out << ";pointer_bits=" << sizeof(void*) * 8;
#if defined(NDEBUG)
    out << ";assertions=off";
#else
    out << ";assertions=on";
#endif
#if defined(__OPTIMIZE__)
    out << ";optimized=1";
#else
    out << ";optimized=0";
#endif
    out << ";hardware_threads=" << std::thread::hardware_concurrency();
    return out.str();
}

void finalize_regression_report(RegressionReport& report) {
    std::ostringstream seeds;
    seeds << "kadoka.seed_set.v1\n";
    for (const std::uint64_t seed : report.seeds) seeds << seed << "\n";
    report.seed_set_fingerprint = sha256_prefixed(seeds.str());
    report.execution_environment_fingerprint = sha256_prefixed("kadoka.execution_environment.v1\n" + report.execution_environment);
    report.time_config_fingerprint = sha256_prefixed("kadoka.time_config.v1\n" + report.time_profile);
    report.effective_config_fingerprint = effective_config_of(regression_profile(report.profile_id), report.participants);
    report.result_fingerprint = sha256_prefixed(regression_report_json(report, false));
    report.report_fingerprint.clear();
    report.report_fingerprint = sha256_prefixed(regression_report_json(report, true));
}

std::string regression_report_json(const RegressionReport& report, bool include_measurements) {
    std::ostringstream out;
    out << "{\n"
        << "  \"schema\": " << jstr(std::string(kRegressionSchema)) << ",\n"
        << "  \"suite_version\": " << kRegressionSuiteVersion << ",\n"
        << "  \"profile\": {\"id\": " << jstr(report.profile_id) << ", \"version\": " << report.profile_version << "},\n"
        << "  \"rating_pool\": " << jstr(report.rating_pool) << ",\n"
        << "  \"opening_set_fingerprint\": " << jstr(report.opening_set_fingerprint) << ",\n"
        << "  \"opening_artifact_fingerprint\": " << jstr(report.opening_artifact_fingerprint) << ",\n"
        << "  \"seed_set\": {\"fingerprint\": " << jstr(report.seed_set_fingerprint) << ", \"seeds\": [";
    for (std::size_t i = 0; i < report.seeds.size(); ++i) out << (i == 0 ? "" : ", ") << report.seeds[i];
    out << "]},\n"
        << "  \"execution_environment\": {\"fingerprint\": " << jstr(report.execution_environment_fingerprint)
        << ", \"text\": " << jstr(report.execution_environment) << "},\n"
        << "  \"time_profile\": {\"label\": " << jstr(report.time_profile)
        << ", \"fingerprint\": " << jstr(report.time_config_fingerprint) << "},\n"
        << "  \"effective_config_fingerprint\": " << jstr(report.effective_config_fingerprint) << ",\n"
        << "  \"pair_limits\": {\"min\": " << report.min_pairs << ", \"max\": " << report.max_pairs << "},\n"
        << "  \"participants\": [\n";
    for (std::size_t i = 0; i < report.participants.size(); ++i) {
        const RegressionParticipantRecord& p = report.participants[i];
        out << "    {\"label\": " << jstr(p.label) << ", \"family\": " << jstr(p.family)
            << ", \"participant_id\": " << jstr(p.participant_id)
            << ", \"package_fingerprint\": " << jstr(p.package_fingerprint)
            << ", \"effective_config_fingerprint\": " << jstr(p.effective_config_fingerprint)
            << ", \"participant_fingerprint\": " << jstr(p.participant_fingerprint)
            << ", \"model_bytes\": " << uint_opt(p.model_bytes) << ", \"games\": " << p.games
            << ", \"score\": " << num(p.score) << ", \"mean_disc_difference\": " << num(p.mean_disc_difference)
            << ", \"failure_rate\": " << num(p.failure_rate) << ", \"invalid_attempts\": " << p.invalid_attempts
            << ", \"invalid_attempts_per_call\": " << num_opt(p.invalid_per_call)
            << ", \"glicko\": {\"rating\": " << num(p.rating.rating) << ", \"rd\": " << num(p.rating.deviation)
            << ", \"volatility\": " << num(p.rating.volatility) << "}";
        if (include_measurements) {
            out << ", \"latency_us\": {\"median\": " << num_opt(p.latency_p50_us) << ", \"p95\": " << num_opt(p.latency_p95_us) << "}";
        }
        out << "}" << (i + 1 < report.participants.size() ? "," : "") << "\n";
    }
    out << "  ],\n  \"matchups\": [\n";
    for (std::size_t i = 0; i < report.matchups.size(); ++i) {
        const RegressionMatchup& m = report.matchups[i];
        out << "    {\"first\": " << jstr(m.first_label) << ", \"second\": " << jstr(m.second_label)
            << ", \"pairs\": " << m.pairs << ", \"games\": " << m.games
            << ", \"wdl\": {\"wins\": " << m.first_wins << ", \"draws\": " << m.draws << ", \"losses\": " << m.first_losses << "}"
            << ", \"score\": {\"mean\": " << num(m.score.mean) << ", \"standard_error\": " << num(m.score.standard_error)
            << ", \"lower\": " << num(m.score.lower) << ", \"upper\": " << num(m.score.upper) << "}"
            << ", \"disc_difference\": " << num(m.mean_disc_difference)
            << ", \"glicko\": {\"first_rating\": " << num(m.first_rating.rating) << ", \"first_rd\": " << num(m.first_rating.deviation)
            << ", \"second_rating\": " << num(m.second_rating.rating) << ", \"second_rd\": " << num(m.second_rating.deviation)
            << ", \"delta\": " << num(m.glicko_delta) << "}}" << (i + 1 < report.matchups.size() ? "," : "") << "\n";
    }
    out << "  ],\n  \"character\": {";
    std::size_t index = 0;
    for (const auto& [key, value] : report.character) {
        out << (index++ == 0 ? "" : ", ") << jstr(key) << ": " << num(value);
    }
    out << "},\n  \"behavior\": [\n";
    for (std::size_t i = 0; i < report.behavior.size(); ++i) {
        const BehaviorTrace& b = report.behavior[i];
        out << "    {\"family\": " << jstr(b.family) << ", \"seed\": " << b.seed << ", \"positions\": " << b.positions
            << ", \"calls\": " << b.calls_per_position << ", \"diversity\": " << num(b.diversity)
            << ", \"reject_memory_ok\": " << (b.reject_memory_ok ? "true" : "false")
            << ", \"trace_fingerprint\": " << jstr(sha256_prefixed(behavior_trace_json(b))) << "}"
            << (i + 1 < report.behavior.size() ? "," : "") << "\n";
    }
    out << "  ]";
    if (include_measurements) {
        out << ",\n  \"resources\": {\"allocations_per_think\": " << uint_opt(report.resources.allocations_per_think)
            << ", \"baseline_latency_p95_us\": " << num_opt(report.resources.baseline_latency_p95_us)
            << ", \"baseline_environment_fingerprint\": " << jstr(report.resources.baseline_environment_fingerprint) << "},\n"
            << "  \"gate\": {\"result\": " << jstr(std::string(gate_verdict_name(report.gate.verdict))) << ", \"checks\": [\n";
        for (std::size_t i = 0; i < report.gate.checks.size(); ++i) {
            const GateCheck& c = report.gate.checks[i];
            out << "    {\"name\": " << jstr(c.name) << ", \"result\": " << jstr(std::string(gate_verdict_name(c.verdict)))
                << ", \"detail\": " << jstr(c.detail) << "}" << (i + 1 < report.gate.checks.size() ? "," : "") << "\n";
        }
        out << "  ], \"reasons\": [";
        for (std::size_t i = 0; i < report.gate.reasons.size(); ++i) out << (i == 0 ? "" : ", ") << jstr(report.gate.reasons[i]);
        out << "]},\n  \"result_fingerprint\": " << jstr(report.result_fingerprint)
            << ",\n  \"report_fingerprint\": " << jstr(report.report_fingerprint);
    }
    out << "\n}\n";
    return out.str();
}

void write_regression_report_immutable(const std::string& path, const RegressionReport& report) {
    const std::string text = regression_report_json(report, true);
    // "wbx" は既存のファイルがあれば失敗する（上書きしない）。b を付けて Windows でも LF のまま書く
    std::FILE* file = std::fopen(path.c_str(), "wbx");
    if (file == nullptr) {
        throw std::runtime_error("regression report already exists or cannot be created: " + path);
    }
    const std::size_t written = std::fwrite(text.data(), 1, text.size(), file);
    const int closed = std::fclose(file);
    if (written != text.size() || closed != 0) {
        throw std::runtime_error("failed to write regression report: " + path);
    }
    std::error_code error;
    std::filesystem::permissions(path,
                                 std::filesystem::perms::owner_read | std::filesystem::perms::group_read |
                                     std::filesystem::perms::others_read,
                                 std::filesystem::perm_options::replace, error);
}

namespace {

/*
{
  "責務": { "make_base_report": "pool から、profile 共通の報告の骨組みを作る（#317）" },
  "引数": { "profile": "profile", "state": "pool", "opening": "開始局面", "options": "実行設定", "families": "参加者ごとの family" },
  "戻り値": { "RegressionReport": "gate・fingerprint 以外を埋めた報告" }
}
*/
RegressionReport make_base_report(
    const RegressionProfile& profile, const RegressionPoolState& state, const OpeningArtifact& opening,
    const RegressionSuiteOptions& options, const std::vector<std::string>& families) {
    RegressionReport report;
    report.profile_id = profile.id;
    report.profile_version = profile.version;
    report.participants = regression_participant_records(state, families);
    report.rating_pool = rating_pool_key_text(RatingPoolKey{kSide});
    report.opening_set_fingerprint = opening.set_fingerprint;
    report.opening_artifact_fingerprint = opening.fingerprint;
    report.seeds = state.seeds_used;
    report.execution_environment = state.execution_environment;
    report.time_profile = state.time_profile;
    report.min_pairs = profile.min_pairs;
    report.max_pairs = profile.max_pairs;
    report.resources = options.resources;
    return report;
}

/*
{
  "責務": { "resolve_environment": "実行設定から実行環境の文字列を決める（#317）" },
  "引数": { "options": "実行設定" },
  "戻り値": { "string": "指定があればそれ、無ければ現在の環境" }
}
*/
std::string resolve_environment(const RegressionSuiteOptions& options) {
    return options.execution_environment.empty() ? regression_execution_environment() : options.execution_environment;
}

/*
{
  "責務": { "manifest_of": "packages_dir から package の manifest の場所を作る（#317）" },
  "引数": { "options": "実行設定", "name": "package のフォルダ名" },
  "戻り値": { "string": "manifest.json のパス" }
}
*/
std::string manifest_of(const RegressionSuiteOptions& options, const std::string& name) {
    return (std::filesystem::path(options.packages_dir) / name / "manifest.json").string();
}

/*
{
  "責務": { "play_in_stages": "最小の証拠から段階的に seed を足し、判定できるか上限に達するまで打つ（#317）" },
  "処理": [
    "最初に min_pairs 相当の seed 数を打ち、以後は倍にする",
    "指定した組の区間が 0.5 から外れた時、または上限に達した時に止める"
  ],
  "引数": { "state": "pool", "opening": "開始局面", "profile": "profile", "cap_pairs": "この実行の対の上限", "decisive_pairing": "判定に使う組の添字" },
  "戻り値": { "bool": "上限に達して止まったら true" },
  "副作用": "state に対局を足す"
}
*/
bool play_in_stages(RegressionPoolState& state, const OpeningArtifact& opening, const RegressionProfile& profile,
                    std::size_t cap_pairs, std::size_t decisive_pairing) {
    const std::size_t per_seed = opening.set.openings.size();
    const std::size_t max_seeds = std::max<std::size_t>(1, std::min(cap_pairs, profile.max_pairs) / per_seed);
    const std::vector<std::uint64_t> all_seeds = regression_seed_set(max_seeds);
    std::size_t target = std::min(max_seeds, std::max<std::size_t>(1, profile.min_pairs / per_seed));
    std::size_t done = 0;
    while (true) {
        const std::vector<std::uint64_t> batch(all_seeds.begin() + static_cast<std::ptrdiff_t>(done),
                                               all_seeds.begin() + static_cast<std::ptrdiff_t>(target));
        play_regression_seeds(state, opening, batch);
        done = target;
        const ScoreInterval interval = score_interval(state.pair_scores[decisive_pairing], profile.z_one_sided);
        if (interval.lower > 0.5 || interval.upper <= 0.5) return false;
        if (done >= max_seeds) return true;
        target = std::min(max_seeds, done * 2);
    }
}

}  // namespace

RegressionReport run_simple_lightweight_suite(const RegressionSuiteOptions& options, const OpeningArtifact& opening) {
    require_regression_family_supported(RegressionFamily::SimpleLearning);
    const RegressionProfile profile = regression_profile(kProfileSimpleLightweight);
    const std::string environment = resolve_environment(options);
    const std::vector<RegressionParticipantSpec> specs{
        {"simple_learning", manifest_of(options, "simple_learning"), 1, "regression.simple.v1"},
        {"obake_kadoka", manifest_of(options, "obake_kadoka"), 1, "regression.simple.v1"},
    };
    RegressionPoolState state = make_regression_pool(specs, {LeaguePairing{0, 1}}, opening, environment);
    const bool reached_limit = play_in_stages(state, opening, profile, options.max_pairs, 0);

    // 主評価と重ならない seed 集合（holdout）で、同じ組をもう一度打つ
    RegressionPoolState holdout_state = make_regression_pool(specs, {LeaguePairing{0, 1}}, opening, environment);
    std::vector<std::uint64_t> holdout_seeds;
    for (std::size_t i = 0; i < options.holdout_seeds; ++i) holdout_seeds.push_back(mix_seed(0x401D0071ULL, i, 3));
    play_regression_seeds(holdout_state, opening, holdout_seeds);

    RegressionReport report = make_base_report(
        profile, state, opening, options, {std::string(regression_family_id(RegressionFamily::SimpleLearning)),
                                           std::string(regression_family_id(RegressionFamily::ObakeKadoka))});
    report.matchups.push_back(summarize_regression_matchup(state, 0, profile.z_one_sided));
    const RegressionMatchup holdout = summarize_regression_matchup(holdout_state, 0, profile.z_one_sided);

    SimpleGateInput input;
    input.matchup = report.matchups.front();
    input.reached_limit = reached_limit;
    if (holdout.pairs > 0) input.holdout = holdout.score;
    input.candidate = report.participants.front();
    input.resources = options.resources;
    input.environment_fingerprint = environment;
    report.gate = evaluate_simple_gate(input, profile);
    report.character["holdout_pairs"] = static_cast<double>(holdout.pairs);
    report.character["holdout_score_mean"] = holdout.score.mean;
    finalize_regression_report(report);
    return report;
}

RegressionReport run_obake_character_suite(
    const RegressionSuiteOptions& options, const OpeningArtifact& opening, std::optional<bool> kadoka_fixture_matches,
    std::optional<bool> maru_fixture_matches) {
    require_regression_family_supported(RegressionFamily::ObakeKadoka);
    require_regression_family_supported(RegressionFamily::ObakeMaru);
    const RegressionProfile profile = regression_profile(kProfileObakeCharacter);
    const std::string environment = resolve_environment(options);
    const std::vector<RegressionParticipantSpec> specs{
        {"random", manifest_of(options, "random"), 1, "regression.obake.v1"},
        {"obake_maru", manifest_of(options, "obake_maru"), 1, "regression.obake.v1"},
        {"obake_kadoka", manifest_of(options, "obake_kadoka"), 1, "regression.obake.v1"},
        {"simple_learning", manifest_of(options, "simple_learning"), 1, "regression.obake.v1"},
    };
    // 総当たり（6 組）。Kadoka（2）対 Maru（1）の組で、順序の判定に使う
    const std::vector<LeaguePairing> pairings{{2, 1}, {2, 0}, {1, 0}, {3, 2}, {3, 0}, {3, 1}};
    RegressionPoolState state = make_regression_pool(specs, pairings, opening, environment);
    play_in_stages(state, opening, profile, options.max_pairs, 0);

    RegressionReport report = make_base_report(
        profile, state, opening, options,
        {"", std::string(regression_family_id(RegressionFamily::ObakeMaru)),
         std::string(regression_family_id(RegressionFamily::ObakeKadoka)),
         std::string(regression_family_id(RegressionFamily::SimpleLearning))});
    for (std::size_t p = 0; p < pairings.size(); ++p) {
        report.matchups.push_back(summarize_regression_matchup(state, p, profile.z_one_sided));
    }

    ObakeGateInput input;
    input.kadoka_vs_maru = report.matchups.front();
    input.random_rating = state.ratings[0].rating;
    input.maru_rating = state.ratings[1].rating;
    input.kadoka_rating = state.ratings[2].rating;
    input.learned_reference_rating = state.ratings[3].rating;
    input.maru = report.participants[1];
    input.kadoka = report.participants[2];
    input.kadoka_trace = trace_obake_behavior(manifest_of(options, "obake_kadoka"), RegressionFamily::ObakeKadoka, opening,
                                              options.behavior_positions, options.behavior_calls, kBehaviorSeed);
    input.maru_trace = trace_obake_behavior(manifest_of(options, "obake_maru"), RegressionFamily::ObakeMaru, opening,
                                            options.behavior_positions, options.behavior_calls, kBehaviorSeed);
    input.kadoka_fixture_matches = kadoka_fixture_matches;
    input.maru_fixture_matches = maru_fixture_matches;
    input.environment_fingerprint = environment;
    report.behavior = {input.kadoka_trace, input.maru_trace};
    report.character["random_rating"] = input.random_rating;
    report.character["maru_rating"] = input.maru_rating;
    report.character["kadoka_rating"] = input.kadoka_rating;
    report.character["learned_reference_rating"] = *input.learned_reference_rating;
    report.character["kadoka_diversity"] = input.kadoka_trace.diversity;
    report.character["maru_diversity"] = input.maru_trace.diversity;
    report.character["kadoka_invalid_per_call"] = input.kadoka.invalid_per_call.value_or(std::nan(""));
    report.character["maru_invalid_per_call"] = input.maru.invalid_per_call.value_or(std::nan(""));
    report.gate = evaluate_obake_gate(input, profile);
    finalize_regression_report(report);
    return report;
}

RegressionReport run_evaluate_standard_suite(const RegressionSuiteOptions& options) {
    const RegressionProfile profile = regression_profile(kProfileEvaluateStandard);
    RegressionReport report;
    report.profile_id = profile.id;
    report.profile_version = profile.version;
    report.rating_pool = rating_pool_key_text(RatingPoolKey{kSide});
    report.execution_environment = resolve_environment(options);
    report.time_profile = "unspecified";
    report.min_pairs = profile.min_pairs;
    report.max_pairs = profile.max_pairs;
    report.gate = evaluate_evaluate_gate();
    finalize_regression_report(report);
    return report;
}

}  // namespace kadoka::othello
