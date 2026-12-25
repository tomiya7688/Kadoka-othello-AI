#include "kadoka_othello/pure_monte_carlo.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <stdexcept>
#include <string>
#include <system_error>

#include "kadoka_othello/gumbel_allocation.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/selective_allocation.hpp"
#include "kadoka_othello/search_budget.hpp"
#include "kadoka_othello/time_control.hpp"

namespace kadoka::othello {
namespace {

// profile の識別子の接頭辞と接尾辞（kadoka.pure_monte_carlo.<ms>ms）
constexpr std::string_view kProfileIdPrefix = "kadoka.pure_monte_carlo.";
constexpr std::string_view kProfileIdSuffix = "ms";
// 制限時間の上限（60 秒）。これを超える profile は受理しない
constexpr std::uint64_t kMaxProfileTimeLimitMs = 60000;

/*
{
  "責務": { "steady_clock_ms": "steady_clock の時間差をミリ秒の実数で返す" },
  "引数": { "from": "開始時刻", "to": "終了時刻" },
  "戻り値": { "double": "経過時間（ミリ秒）" }
}
*/
double elapsed_milliseconds(
    std::chrono::steady_clock::time_point from,
    std::chrono::steady_clock::time_point to) noexcept {
    return std::chrono::duration<double, std::milli>(to - from).count();
}

}  // namespace

/*
{
  "責務": { "select_best_candidate": "候補の成績から最良の候補の添字を選ぶ（#139）" },
  "処理": [
    "試行数が 0 の候補は選ばない",
    "勝率が最も高い候補を選ぶ",
    "勝率が同じなら平均終局石差が大きい候補を選ぶ",
    "それも同じなら試行数が多い候補を選ぶ",
    "それも同じなら添字（合法手の順序）が小さい候補を選ぶ"
  ],
  "引数": { "candidates": "候補の成績。合法手の順序で並んでいること" },
  "戻り値": { "optional<size_t>": "選んだ候補の添字。試行された候補が無ければ空" }
}
*/
std::optional<std::size_t> select_best_candidate(
    const std::vector<PureMonteCarloCandidateStats>& candidates) noexcept {
    std::optional<std::size_t> best;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const playout::PlayoutStats& current = candidates[index].stats;
        if (current.playouts == 0) continue;
        if (!best) {
            best = index;
            continue;
        }
        const playout::PlayoutStats& incumbent = candidates[*best].stats;
        const double current_rate = current.win_rate();
        const double incumbent_rate = incumbent.win_rate();
        // 勝率・石差・試行数の順に比べ、全て同じなら先に見た添字を残す（順序は決定的）
        if (current_rate > incumbent_rate) {
            best = index;
        } else if (current_rate == incumbent_rate) {
            const double current_diff = current.mean_disc_diff();
            const double incumbent_diff = incumbent.mean_disc_diff();
            if (current_diff > incumbent_diff ||
                (current_diff == incumbent_diff && current.playouts > incumbent.playouts)) {
                best = index;
            }
        }
    }
    return best;
}

/*
{
  "責務": { "pure_monte_carlo_profile_id": "時間制限から profile の識別子を作る（#139）" },
  "処理": ["kadoka.pure_monte_carlo.<ms>ms の形式の文字列を返す"],
  "引数": { "time_limit_ms": "1手の制限時間（ミリ秒）" },
  "戻り値": { "string": "profile の識別子" }
}
*/
std::string pure_monte_carlo_profile_id(std::uint64_t time_limit_ms) {
    return std::string(kProfileIdPrefix) + std::to_string(time_limit_ms) + std::string(kProfileIdSuffix);
}

/*
{
  "責務": { "parse_pure_monte_carlo_profile_id": "profile の識別子から制限時間（ミリ秒）を読む（#139）" },
  "処理": [
    "kadoka.pure_monte_carlo.<ms>ms の形式だけを受理する",
    "ms は 1 以上 60000 以下の 10 進の桁だけを許す（符号・空白・先頭の 0 は拒否）"
  ],
  "引数": { "id": "読む識別子" },
  "戻り値": { "optional<uint64_t>": "制限時間（ミリ秒）。形式が違う時は空" }
}
*/
std::optional<std::uint64_t> parse_pure_monte_carlo_profile_id(std::string_view id) noexcept {
    if (id.size() <= kProfileIdPrefix.size() + kProfileIdSuffix.size()) return std::nullopt;
    if (id.substr(0, kProfileIdPrefix.size()) != kProfileIdPrefix) return std::nullopt;
    if (id.substr(id.size() - kProfileIdSuffix.size()) != kProfileIdSuffix) return std::nullopt;

    const std::string_view digits = id.substr(
        kProfileIdPrefix.size(),
        id.size() - kProfileIdPrefix.size() - kProfileIdSuffix.size());
    // 先頭の 0 と符号・空白は受理しない（同じ profile を二通りに書けないようにする）
    if (digits.empty() || digits.front() == '0') return std::nullopt;

    std::uint64_t parsed = 0;
    const char* first = digits.data();
    const char* last = digits.data() + digits.size();
    const auto result = std::from_chars(first, last, parsed, 10);
    if (result.ec != std::errc{} || result.ptr != last) return std::nullopt;
    if (parsed == 0 || parsed > kMaxProfileTimeLimitMs) return std::nullopt;
    return parsed;
}

/*
{
  "責務": { "make_pure_monte_carlo_config": "profile の識別子と seed から設定を作る（#139）" },
  "処理": ["識別子を解析し、制限時間を設定へ入れる", "解析できない識別子は空を返す"],
  "引数": { "id": "profile の識別子", "seed": "playout の seed" },
  "戻り値": { "optional<PureMonteCarloConfig>": "設定。識別子が不正なら空" }
}
*/
std::optional<PureMonteCarloConfig> make_pure_monte_carlo_config(std::string_view id, std::uint64_t seed) noexcept {
    const std::optional<std::uint64_t> time_limit_ms = parse_pure_monte_carlo_profile_id(id);
    if (!time_limit_ms) return std::nullopt;
    PureMonteCarloConfig config;
    config.time_limit_ms = *time_limit_ms;
    config.seed = seed;
    return config;
}

/*
{
  "責務": { "PureMonteCarloAI::PureMonteCarloAI": "設定を検査して純粋モンテカルロ AI を作る（#139）" },
  "処理": [
    "time_limit_ms が 0 なら拒否する",
    "max_simulations が指定されていて 0 なら拒否する",
    "seed が 0 なら OS の乱数で乱数源を初期化する（既存の RandomAI と同じ規約）",
    "配分が GumbelSequentialHalving で gumbel_top_k が 2 未満なら拒否する（#166）"
  ],
  "引数": { "config": "時間制限・試行上限・seed・配分方式" },
  "エラー": { "invalid_argument": "制限時間または試行上限が 0 の時。Gumbel の k が 2 未満の時" }
}
*/
PureMonteCarloAI::PureMonteCarloAI(PureMonteCarloConfig config)
    : config_(config),
      rng_(config.seed == 0 ? std::random_device{}() : config.seed) {
    if (config_.time_limit_ms == 0) {
        throw std::invalid_argument("PureMonteCarloAI time_limit_ms must be positive");
    }
    if (config_.max_simulations && *config_.max_simulations == 0) {
        throw std::invalid_argument("PureMonteCarloAI max_simulations must be positive when set");
    }
    if (config_.allocation == PureMonteCarloAllocation::GumbelSequentialHalving && config_.gumbel_top_k < 2) {
        throw std::invalid_argument("PureMonteCarloAI gumbel_top_k must be at least 2");
    }
    if (config_.allocation == PureMonteCarloAllocation::SelectiveNarrowing) {
        // Selective 配分の設定を検査する（#89）。信頼区間の係数は負や非有限だと意味を失う
        if (config_.selective_initial_visits == 0) {
            throw std::invalid_argument("PureMonteCarloAI selective_initial_visits must be positive");
        }
        if (config_.selective_min_survivors == 0) {
            throw std::invalid_argument("PureMonteCarloAI selective_min_survivors must be positive");
        }
        if (!std::isfinite(config_.selective_confidence_z) || config_.selective_confidence_z < 0.0) {
            throw std::invalid_argument("PureMonteCarloAI selective_confidence_z must be finite and non-negative");
        }
        if (config_.selective_adaptive) {
            // adaptive 配分の方針を検査する（#90）。floor が 0 だと候補が観測されず、share が範囲外だと guard が働かない
            if (config_.selective_exploration_floor == 0) {
                throw std::invalid_argument("PureMonteCarloAI selective_exploration_floor must be positive");
            }
            if (!std::isfinite(config_.selective_max_share) || config_.selective_max_share <= 0.0 ||
                config_.selective_max_share > 1.0) {
                throw std::invalid_argument("PureMonteCarloAI selective_max_share must be in (0, 1]");
            }
        }
    }
}

/*
{
  "責務": { "PureMonteCarloAI::id": "AI の識別子を返す（時間制限は含まない）" },
  "戻り値": { "string": "kadoka.pure_monte_carlo" },
  "補足": ["時間制限は診断の time_limit_ms と package の id で区別する"]
}
*/
std::string PureMonteCarloAI::id() const {
    return std::string(kPureMonteCarloEngineId);
}

/*
{
  "責務": { "PureMonteCarloAI::think": "1手を決めて AIOutput を返す（#139）" },
  "処理": ["search を行い、判断結果と試行数を AIOutput へ入れる"],
  "引数": { "input": "盤面・手番・時間の情報" },
  "戻り値": { "AIOutput": "判断結果（Move か Pass）と試行数" },
  "副作用": "乱数の状態を進める",
  "エラー": { "invalid_argument": "盤面が無い時" }
}
*/
AIOutput PureMonteCarloAI::think(const AIInput& input) {
    const PureMonteCarloSearchResult result = search(input);
    AIOutput output;
    output.decision = result.decision;
    output.metrics.simulations = result.total_playouts;
    return output;
}

/*
{
  "責務": { "PureMonteCarloAI::inspect": "1手の判断と、候補別の成績・診断を返す（#139）" },
  "処理": [
    "search の結果を AIOutput へ写す",
    "候補ごとに勝率を value（WinDrawLoss 尺度）、試行割合を policy として入れる",
    "候補別の試行数・勝敗・平均石差を診断の candidate に文字列で入れる"
  ],
  "引数": { "input": "盤面・手番・時間の情報" },
  "戻り値": { "AIInspection": "判断・候補・診断" },
  "副作用": "乱数の状態を進める",
  "補足": ["試行数が 0 の候補（上限が候補数より少ない時など）は value を 0.5（中立）とし、policy を 0 とする"]
}
*/
AIInspection PureMonteCarloAI::inspect(const AIInput& input) {
    const PureMonteCarloSearchResult result = search(input);
    AIInspection inspection;
    inspection.output.decision = result.decision;
    inspection.output.metrics.simulations = result.total_playouts;

    inspection.diagnostics.push_back({"engine", id()});
    inspection.diagnostics.push_back({"strategy", "uniform_random_playout_win_rate"});
    inspection.diagnostics.push_back({"time_limit_ms", std::to_string(config_.time_limit_ms)});
    inspection.diagnostics.push_back({"legal_move_count", std::to_string(result.candidates.size())});
    inspection.diagnostics.push_back({"simulations", std::to_string(result.total_playouts)});
    inspection.diagnostics.push_back({"fallback", result.fallback ? "true" : "false"});
    if (config_.allocation == PureMonteCarloAllocation::SelectiveNarrowing) {
        // Selective 配分の時だけ追加する（既定の round-robin の診断は変えない）#89
        inspection.diagnostics.push_back({
            "allocation",
            result.selective_final_candidates >= 1 ? "selective_narrowing" : "round_robin_fallback",
        });
        inspection.diagnostics.push_back({
            "selective_policy",
            config_.selective_policy == selective_allocation::SurvivorPolicy::TopK ? "top_k" : "confidence_bound",
        });
        inspection.diagnostics.push_back({"selective_initial_visits", std::to_string(config_.selective_initial_visits)});
        inspection.diagnostics.push_back({"selective_min_survivors", std::to_string(config_.selective_min_survivors)});
        inspection.diagnostics.push_back({"selective_stages", std::to_string(result.selective_stages)});
        inspection.diagnostics.push_back({"selective_final_candidates", std::to_string(result.selective_final_candidates)});
        inspection.diagnostics.push_back({"selective_adaptive", config_.selective_adaptive ? "true" : "false"});
        if (config_.selective_adaptive) {
            inspection.diagnostics.push_back({"selective_exploration_floor", std::to_string(config_.selective_exploration_floor)});
            inspection.diagnostics.push_back({"selective_close_extra", std::to_string(config_.selective_close_extra)});
            inspection.diagnostics.push_back({"selective_max_share", std::to_string(config_.selective_max_share)});
            inspection.diagnostics.push_back({"selective_max_stage_visits", std::to_string(result.selective_max_stage_visits)});
        }
    }
    if (config_.allocation == PureMonteCarloAllocation::GumbelSequentialHalving) {
        // Gumbel 配分の時だけ追加する（既定の round-robin の診断は変えない）
        inspection.diagnostics.push_back({
            "allocation",
            result.gumbel_candidates >= 2 ? "gumbel_sequential_halving" : "round_robin_fallback",
        });
        inspection.diagnostics.push_back({"gumbel_top_k", std::to_string(config_.gumbel_top_k)});
        inspection.diagnostics.push_back({"gumbel_candidates", std::to_string(result.gumbel_candidates)});
        inspection.diagnostics.push_back({"halving_rounds", std::to_string(result.halving_rounds)});
    }

    for (const PureMonteCarloCandidateStats& candidate : result.candidates) {
        AICandidate out;
        out.move = candidate.move;
        const bool tried = candidate.stats.playouts > 0;
        out.value = tried ? candidate.stats.win_rate() : 0.5;
        out.policy = result.total_playouts == 0
            ? 0.0
            : static_cast<double>(candidate.stats.playouts) / static_cast<double>(result.total_playouts);
        out.value_semantic = ScoreSemantic::WinDrawLoss;
        out.value_perspective = ScorePerspective::SideToMove;
        inspection.candidates.push_back(out);

        inspection.diagnostics.push_back({
            "candidate",
            std::to_string(candidate.move.row) + "," + std::to_string(candidate.move.col) +
                " playouts=" + std::to_string(candidate.stats.playouts) +
                " wins=" + std::to_string(candidate.stats.wins) +
                " losses=" + std::to_string(candidate.stats.losses) +
                " draws=" + std::to_string(candidate.stats.draws) +
                " mean_disc_diff=" + std::to_string(candidate.stats.mean_disc_diff()),
        });
    }
    return inspection;
}

/*
{
  "責務": { "PureMonteCarloAI::search": "1手の探索を行い、候補別の成績と計測値を返す（#139）" },
  "処理": [
    "盤面の合法手を列挙し、0 個なら Pass、1 個なら playout を行わず返す",
    "期限は設定の制限時間と input.time_control の判断期限の早い方にする",
    "期限を過ぎていなければ、候補を順に1回ずつ playout して次の round へ進む",
    "配分が round-robin の時は、候補を順に1回ずつ playout する。GumbelSequentialHalving の時は Gumbel Top-k と Sequential Halving で候補を絞りながら playout する（#166）",
        "SelectiveNarrowing の時は、全合法手へ initial_visits 回ずつ初期均等 sampling してから、段階ごとに policy で候補を絞る（#89）。試行上限が候補数未満なら round-robin へ戻す",
    "期限切れか playout 上限で止め、select_best_candidate で手を選ぶ（Gumbel と Selective の時は生き残った候補の中から選ぶ）",
    "playout を1回も完了できなければ、先頭の合法手を fallback として返す"
  ],
  "引数": { "input": "盤面・手番・時間の情報" },
  "戻り値": { "PureMonteCarloSearchResult": "判断結果と候補別の成績" },
  "副作用": "乱数の状態を進める。壁時計を読む",
  "エラー": { "invalid_argument": "盤面が無い時" },
  "補足": [
    "期限の判定は playout を1回始める前に行い、始めた playout は最後まで実行する（1 playout は盤面の残り手数で有限）",
    "playout 上限が候補数より少ない時は、先頭側の候補ほど試行が多くなる"
  ]
}
*/
PureMonteCarloSearchResult PureMonteCarloAI::search(const AIInput& input) {
    if (input.board == nullptr) {
        throw std::invalid_argument("PureMonteCarloAI requires board input");
    }
    PureMonteCarloSearchResult result;

    const std::vector<Position> legal = rules::legal_moves(*input.board, input.side_to_move);
    if (legal.empty()) {
        result.decision = decision_pass();
        return result;
    }
    result.candidates.reserve(legal.size());
    for (const Position move : legal) {
        result.candidates.push_back({move, {}});
    }
    if (legal.size() == 1) {
        // 合法手が1つなら、評価しても選択は変わらないため playout を省略する
        result.decision = decision_from_move(legal.front());
        return result;
    }

    const auto started = std::chrono::steady_clock::now();
    SearchDeadline deadline;
    deadline.deadline = started + std::chrono::milliseconds(config_.time_limit_ms);
    // 対局側の判断期限が早ければ、そちらを優先する（時間管理の整合）
    if (input.time_control && input.time_control->decision_deadline &&
        *input.time_control->decision_deadline < *deadline.deadline) {
        deadline.deadline = *input.time_control->decision_deadline;
    }

    // 候補1つに playout を1回加算する（round-robin と Gumbel 配分で共通）
    const auto play_once = [&](PureMonteCarloCandidateStats& candidate) {
        // 候補を打った後の局面から、視点は現在の手番として playout の成績を集計する
        Board after = *input.board;
        rules::apply_move(after, candidate.move, input.side_to_move);
        const GameResult outcome = playout::run_random_playout(
            after,
            opponent(input.side_to_move),
            input.rules.variant,
            rng_);
        playout::record_playout(candidate.stats, outcome, input.side_to_move, input.rules.variant);
        ++result.total_playouts;
    };
    // 期限か試行上限に達したかを判定する（新しい playout を始める前に呼ぶ）
    const auto budget_spent = [&]() {
        if (deadline.is_expired(std::chrono::steady_clock::now())) return true;
        return config_.max_simulations && result.total_playouts >= *config_.max_simulations;
    };

    // Gumbel 配分は、候補数が 2 以上残る時だけ使う。試行上限が小さい時は round-robin へ戻す（低予算の fallback）
    const std::size_t gumbel_m = config_.allocation == PureMonteCarloAllocation::GumbelSequentialHalving
        ? gumbel_allocation::gumbel_candidate_count(legal.size(), config_.gumbel_top_k, config_.max_simulations)
        : 0;
    const bool use_gumbel = gumbel_m >= 2;
    // Selective 配分は、試行上限が候補数以上の時だけ使う。全合法手を最低1回観測するため、足りない時は round-robin へ戻す（#89）
    const bool use_selective = config_.allocation == PureMonteCarloAllocation::SelectiveNarrowing &&
        (!config_.max_simulations || *config_.max_simulations >= legal.size());

    // Gumbel 配分で最後まで残る候補の添字（昇順）。round-robin の時は使わない
    std::vector<std::size_t> survivors;
    if (use_gumbel) {
        result.gumbel_candidates = gumbel_m;
        // Top-k に選ばれなかった候補は一度も playout を受けない（永久除外）
        survivors = gumbel_allocation::gumbel_top_k_indices(legal.size(), gumbel_m, rng_);
        const std::size_t phases = gumbel_allocation::sequential_halving_phase_count(gumbel_m);
        bool spent = false;
        for (std::size_t phase = 0; phase < phases && !spent; ++phase) {
            const std::uint64_t visits = gumbel_allocation::sequential_halving_visits_per_candidate(
                config_.max_simulations, phases, survivors.size());
            // 段階の途中で期限か上限に達したら、その時点の残り候補から選ぶ
            for (const std::size_t index : survivors) {
                for (std::uint64_t visit = 0; visit < visits && !spent; ++visit) {
                    if (budget_spent()) {
                        spent = true;
                        break;
                    }
                    play_once(result.candidates[index]);
                }
                if (spent) break;
            }
            if (spent) break;
            if (survivors.size() > 1) {
                std::vector<playout::PlayoutStats> stats;
                stats.reserve(result.candidates.size());
                for (const PureMonteCarloCandidateStats& candidate : result.candidates) {
                    stats.push_back(candidate.stats);
                }
                survivors = gumbel_allocation::halve_survivors(stats, survivors);
                ++result.halving_rounds;
            }
        }
    } else if (use_selective) {
        // Selective MC：初期均等 sampling の後、段階ごとに残った候補へ追加の playout を与えて policy で絞る（#89）
        survivors.resize(legal.size());
        std::iota(survivors.begin(), survivors.end(), std::size_t{0});
        bool spent = false;
        // 初期均等 sampling：全候補を round-robin で initial_visits 回ずつ打つ（期限が早ければ途中で止まる）
        for (std::uint64_t round = 0; round < config_.selective_initial_visits && !spent; ++round) {
            for (PureMonteCarloCandidateStats& candidate : result.candidates) {
                if (budget_spent()) {
                    spent = true;
                    break;
                }
                play_once(candidate);
            }
        }
        // 絞り込み：残った候補へ段階ごとに initial_visits 回ずつ追加し、policy で残す候補を減らす。下限に達したら止める
        while (!spent && survivors.size() > config_.selective_min_survivors) {
            std::vector<playout::PlayoutStats> stats;
            stats.reserve(result.candidates.size());
            for (const PureMonteCarloCandidateStats& candidate : result.candidates) {
                stats.push_back(candidate.stats);
            }
            // 段階ごとの割り当て。adaptive なら探索の最低保証・近い候補への追加・誤集中の guard を適用する（#90）
            std::vector<std::uint64_t> stage_visits(survivors.size(), config_.selective_initial_visits);
            if (config_.selective_adaptive) {
                selective_allocation::AdaptiveVisitParams params;
                params.exploration_floor = config_.selective_exploration_floor;
                params.close_extra = config_.selective_close_extra;
                params.max_share = config_.selective_max_share;
                params.confidence_z = config_.selective_confidence_z;
                stage_visits = selective_allocation::adaptive_stage_visits(stats, survivors, params);
                for (const std::uint64_t visits : stage_visits) {
                    result.selective_max_stage_visits = std::max(result.selective_max_stage_visits, visits);
                }
            }
            for (std::size_t slot = 0; slot < survivors.size() && !spent; ++slot) {
                const std::size_t index = survivors[slot];
                for (std::uint64_t visit = 0; visit < stage_visits[slot] && !spent; ++visit) {
                    if (budget_spent()) {
                        spent = true;
                        break;
                    }
                    play_once(result.candidates[index]);
                }
            }
            if (spent) break;
            std::vector<std::size_t> next = selective_allocation::narrow_survivors(
                stats,
                survivors,
                config_.selective_policy,
                config_.selective_min_survivors,
                config_.selective_confidence_z);
            // 絞れた段階だけ数える（絞れない段階は、残りの候補へ追加の観測を与えて次の段階で再挑戦する）
            if (next.size() < survivors.size()) ++result.selective_stages;
            survivors = std::move(next);
        }
        // 最後まで残った候補で、残りの予算（期限か試行上限）を使い切る
        while (!spent) {
            for (const std::size_t index : survivors) {
                if (budget_spent()) {
                    spent = true;
                    break;
                }
                play_once(result.candidates[index]);
            }
        }
        result.selective_final_candidates = survivors.size();
    } else {
        // round-robin：候補を順に1回ずつ playout し、期限か上限まで round を繰り返す
        bool stop = false;
        while (!stop) {
            for (PureMonteCarloCandidateStats& candidate : result.candidates) {
                if (budget_spent()) {
                    stop = true;
                    break;
                }
                play_once(candidate);
            }
        }
    }

    const auto finished = std::chrono::steady_clock::now();
    result.elapsed_ms = elapsed_milliseconds(started, finished);
    if (result.elapsed_ms > 0.0) {
        result.simulations_per_sec =
            static_cast<double>(result.total_playouts) * 1000.0 / result.elapsed_ms;
    }

    std::optional<std::size_t> best;
    if (use_gumbel || use_selective) {
        // 生き残った候補の中から、round-robin と同じ選択規則で選ぶ（survivors は昇順なので添字の順も保たれる）
        std::vector<PureMonteCarloCandidateStats> finalists;
        finalists.reserve(survivors.size());
        for (const std::size_t index : survivors) {
            finalists.push_back(result.candidates[index]);
        }
        const std::optional<std::size_t> pick = select_best_candidate(finalists);
        if (pick) best = survivors[*pick];
    } else {
        best = select_best_candidate(result.candidates);
    }
    if (!best) {
        // 期限切れで1回も playout できなかった。先頭の合法手は必ず返す
        result.fallback = true;
        result.decision = decision_from_move(legal.front());
    } else {
        result.decision = decision_from_move(result.candidates[*best].move);
    }
    return result;
}

}  // namespace kadoka::othello
