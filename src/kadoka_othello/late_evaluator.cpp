#include "kadoka_othello/late_evaluator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::late {
namespace {

// 評価 scale の識別子（ScoreValue の scale_id に入れる）
constexpr const char* kHeuristicScaleId = "late.heuristic.v1";
constexpr const char* kExactTerminalScaleId = "late.exact_terminal.v1";

// heuristic の寄与の上限（絶対値）。終局の順位（kTerminalStep）より十分小さく保つ
constexpr double kHeuristicClamp = 500.0;

// 終局の順位 1 段の幅。Win = +2、Draw = +1、Loss = -1 に掛ける
constexpr double kTerminalStep = 1000.0;

// 8 方向のうち、確定石の判定に使う 4 本の線（横・縦・斜め 2 本）
constexpr std::array<std::pair<int, int>, 4> kLineDirections{{
    {0, 1},
    {1, 0},
    {1, 1},
    {1, -1},
}};

/*
{
  "責務": { "format_fixed": "数値を小数点以下 6 桁の固定書式の文字列にする（診断と canonical 用）" },
  "引数": { "value": "変換する値" },
  "戻り値": { "string": "固定書式の文字列" }
}
*/
std::string format_fixed(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.6f", value);
    return std::string(buffer);
}

/*
{
  "責務": { "wdl_name": "LateWdl を診断用の固定文字列にする" },
  "引数": { "wdl": "変換する勝敗" },
  "戻り値": { "string_view": "none・win・draw・loss のいずれか" }
}
*/
std::string_view wdl_name(LateWdl wdl) {
    switch (wdl) {
        case LateWdl::Win: return "win";
        case LateWdl::Draw: return "draw";
        case LateWdl::Loss: return "loss";
        case LateWdl::None: break;
    }
    return "none";
}

/*
{
  "責務": { "status_name": "ForcedLineStatus を診断用の固定文字列にする" },
  "引数": { "status": "変換する状態" },
  "戻り値": { "string_view": "列挙名と対応する固定文字列" }
}
*/
std::string_view status_name(ForcedLineStatus status) {
    switch (status) {
        case ForcedLineStatus::Disabled: return "disabled";
        case ForcedLineStatus::Terminal: return "terminal";
        case ForcedLineStatus::BranchStopped: return "branch_stopped";
        case ForcedLineStatus::CapReached: return "cap_reached";
        case ForcedLineStatus::NotForced: return "not_forced";
    }
    return "disabled";
}

/*
{
  "責務": { "bool_text": "真偽値を診断用の 1 か 0 にする" },
  "引数": { "value": "変換する値" },
  "戻り値": { "string": "true なら 1、false なら 0" }
}
*/
std::string bool_text(bool value) {
    return value ? "1" : "0";
}

/*
{
  "責務": { "is_valid_profile_char": "profile_id に使える文字（英数字と _ . -）かを判定する" },
  "引数": { "c": "判定する文字" },
  "戻り値": { "bool": "使えるなら true" }
}
*/
bool is_valid_profile_char(char c) {
    const bool alnum = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    return alnum || c == '_' || c == '.' || c == '-';
}

/*
{
  "責務": { "finite_nonnegative": "値が有限で 0 以上かを判定する" },
  "引数": { "value": "判定する値" },
  "戻り値": { "bool": "有限で 0 以上なら true" }
}
*/
bool finite_nonnegative(double value) {
    return std::isfinite(value) && value >= 0.0;
}

}  // namespace

void validate_late_config(const LateConfig& config) {
    if (config.profile_id.empty()) {
        throw std::invalid_argument("late の profile_id が空です");
    }
    if (!std::all_of(config.profile_id.begin(), config.profile_id.end(), is_valid_profile_char)) {
        throw std::invalid_argument("late の profile_id に使えない文字があります");
    }
    if (config.profile_version < 1) {
        throw std::invalid_argument("late の profile_version は 1 以上である必要があります");
    }
    if (config.max_forced_plies > kMaxForcedPliesLimit) {
        throw std::invalid_argument("late の max_forced_plies が上限を超えています");
    }
    if (!finite_nonnegative(config.weights.disc_weight) ||
        !finite_nonnegative(config.weights.stable_weight) ||
        !finite_nonnegative(config.weights.parity_weight)) {
        throw std::invalid_argument("late の weight は有限で 0 以上である必要があります");
    }
}

bool late_evaluation_enabled(double late_alpha, const LateConfig& config) {
    validate_late_config(config);
    if (!std::isfinite(late_alpha) || late_alpha < 0.0 || late_alpha > 1.0) {
        throw std::invalid_argument("late_alpha は 0 ～ 1 の有限値である必要があります");
    }
    return late_alpha > 0.0;
}

ProvenStableCounts count_proven_stable(const Board& board, Player side) {
    const std::size_t n = board.size();
    // 確定石の判定。最初は空（角は後の反復で直ちに確定する）
    std::vector<bool> stable(n * n, false);
    const Cell own_cell = to_cell(side);

    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t row = 0; row < n; ++row) {
            for (std::size_t col = 0; col < n; ++col) {
                const std::size_t index = row * n + col;
                const Cell cell = board.at(Position{row, col});
                if (cell == Cell::Empty || stable[index]) {
                    continue;
                }
                // 4 本の線の各々で、片側が盤外か、同色の確定石が隣にある必要がある
                bool all_axes_blocked = true;
                for (const auto& [dr, dc] : kLineDirections) {
                    bool blocked = false;
                    for (int sign : {-1, 1}) {
                        const long long nr = static_cast<long long>(row) + sign * dr;
                        const long long nc = static_cast<long long>(col) + sign * dc;
                        const long long sz = static_cast<long long>(n);
                        if (nr < 0 || nc < 0 || nr >= sz || nc >= sz) {
                            blocked = true;
                            break;
                        }
                        const std::size_t neighbor = static_cast<std::size_t>(nr) * n + static_cast<std::size_t>(nc);
                        if (stable[neighbor] &&
                            board.at(Position{static_cast<std::size_t>(nr), static_cast<std::size_t>(nc)}) == cell) {
                            blocked = true;
                            break;
                        }
                    }
                    if (!blocked) {
                        all_axes_blocked = false;
                        break;
                    }
                }
                if (all_axes_blocked) {
                    stable[index] = true;
                    changed = true;
                }
            }
        }
    }

    ProvenStableCounts counts{};
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            if (!stable[row * n + col]) {
                continue;
            }
            const Cell cell = board.at(Position{row, col});
            if (cell == own_cell) {
                ++counts.own;
            } else {
                ++counts.opponent;
            }
        }
    }
    return counts;
}

ForcedLineResult resolve_forced_line(
    const Board& board,
    Player to_move,
    Player root,
    const LateConfig& config) {
    validate_late_config(config);

    // 無効な時の cap は 0。それでも即時の終局判定は行う（pass が必要な step は数えない）
    const std::size_t cap = config.forced_line_enabled ? config.max_forced_plies : 0;

    Board work = board;
    Player current = to_move;
    std::size_t steps = 0;
    ForcedLineResult result{};
    bool terminal = false;

    while (true) {
        const Player other = opponent(current);
        if (!rules::has_legal_move(work, current)) {
            if (!rules::has_legal_move(work, other)) {
                // 両者とも打てない: 実際の終局
                terminal = true;
                result.status = ForcedLineStatus::Terminal;
                break;
            }
            // 手番側だけ pass する強制の step
            if (steps >= cap) {
                result.status = steps == 0 ? ForcedLineStatus::NotForced : ForcedLineStatus::CapReached;
                break;
            }
            ++steps;
            current = other;
            continue;
        }

        const std::vector<Position> moves = rules::legal_moves(work, current);
        if (moves.size() >= 2) {
            // 分岐は探索しない。ここで止める
            result.status = steps == 0 ? ForcedLineStatus::NotForced : ForcedLineStatus::BranchStopped;
            break;
        }
        if (steps >= cap) {
            result.status = steps == 0 ? ForcedLineStatus::NotForced : ForcedLineStatus::CapReached;
            break;
        }
        // 選択肢が 1 つの手だけを適用する
        rules::apply_move(work, moves.front(), current);
        ++steps;
        current = other;
    }

    result.plies = steps;
    if (!terminal) {
        return result;
    }

    result.terminal = true;
    const int my_discs = static_cast<int>(work.count(to_cell(root)));
    const int opp_discs = static_cast<int>(work.count(to_cell(opponent(root))));
    const int empties = static_cast<int>(work.count(Cell::Empty));
    int final_diff = my_discs - opp_discs;
    // 残りの空きは勝者の石として数える（引き分けは 0 のまま）
    if (final_diff > 0) {
        final_diff += empties;
    } else if (final_diff < 0) {
        final_diff -= empties;
    }
    result.exact_final_disc_diff = final_diff;
    if (final_diff > 0) {
        result.wdl = LateWdl::Win;
    } else if (final_diff < 0) {
        result.wdl = LateWdl::Loss;
    } else {
        result.wdl = LateWdl::Draw;
    }
    return result;
}

CandidateLate evaluate_late_candidate(
    const Board& board,
    Player side,
    Position move,
    double late_alpha,
    const LateConfig& config,
    const parity::ParityConfig& parity_config) {
    validate_late_config(config);
    parity::validate_parity_config(parity_config);
    if (!std::isfinite(late_alpha) || late_alpha < 0.0 || late_alpha > 1.0) {
        throw std::invalid_argument("late_alpha は 0 ～ 1 の有限値である必要があります");
    }
    if (!rules::is_legal_move(board, move, side)) {
        throw std::invalid_argument("late 評価の候補手が合法手ではありません");
    }

    CandidateLate result{};
    result.move = move;
    result.late_alpha = late_alpha;

    // 候補適用後の石差と確定石差（手番側の視点）
    Board after = board;
    rules::apply_move(after, move, side);
    const int my_discs = static_cast<int>(after.count(to_cell(side)));
    const int opp_discs = static_cast<int>(after.count(to_cell(opponent(side))));
    result.disc_diff_after = my_discs - opp_discs;
    const ProvenStableCounts stable = count_proven_stable(after, side);
    result.proven_stable_delta = static_cast<int>(stable.own) - static_cast<int>(stable.opponent);

    // parity は phase で止めず、late でも一定の weight で残す（石数 greedy へ戻さない）
    result.parity_score = parity::evaluate_parity_candidate(board, side, move, parity_config).parity_score;
    result.parity_component = config.weights.parity_weight * result.parity_score;

    // 候補適用後の局面から、選択肢の無い強制列だけを追う
    result.forced_line = resolve_forced_line(after, opponent(side), side, config);
    result.exact_terminal = result.forced_line.terminal;

    if (result.exact_terminal) {
        // 終局は exact な勝敗と石差で決める。heuristic は加えない（#384）
        const int rank = result.forced_line.wdl == LateWdl::Win    ? 2
                         : result.forced_line.wdl == LateWdl::Draw ? 1
                                                                   : -1;
        result.heuristic_score = 0.0;
        result.terminal_bonus = rank * kTerminalStep + result.forced_line.exact_final_disc_diff;
        result.late_score = result.terminal_bonus;
        result.score.value = static_cast<double>(result.forced_line.exact_final_disc_diff);
        result.score.semantic = ScoreSemantic::DiscDifference;
        result.score.perspective = ScorePerspective::SideToMove;
        result.score.certainty = ScoreCertainty::Exact;
        result.score.scale_id = kExactTerminalScaleId;
    } else {
        // heuristic は alpha で disc と stable を重み付けし、parity は一定で足す
        const double raw = late_alpha * (config.weights.disc_weight * result.disc_diff_after +
                                         config.weights.stable_weight * result.proven_stable_delta) +
                           result.parity_component;
        result.heuristic_clamped = std::fabs(raw) > kHeuristicClamp;
        result.heuristic_score = std::clamp(raw, -kHeuristicClamp, kHeuristicClamp);
        result.terminal_bonus = 0.0;
        result.late_score = result.heuristic_score;
        result.score.value = result.late_score;
        result.score.semantic = ScoreSemantic::Heuristic;
        result.score.perspective = ScorePerspective::SideToMove;
        result.score.certainty = ScoreCertainty::Estimated;
        result.score.scale_id = kHeuristicScaleId;
    }

    if (!std::isfinite(result.late_score)) {
        throw std::domain_error("late_score が有限ではありません");
    }
    return result;
}

std::vector<CandidateLate> evaluate_late(
    const Board& board,
    Player side,
    double late_alpha,
    const LateConfig& config,
    const parity::ParityConfig& parity_config) {
    validate_late_config(config);
    parity::validate_parity_config(parity_config);
    if (!std::isfinite(late_alpha) || late_alpha < 0.0 || late_alpha > 1.0) {
        throw std::invalid_argument("late_alpha は 0 ～ 1 の有限値である必要があります");
    }
    const std::vector<Position> moves = rules::legal_moves(board, side);
    std::vector<CandidateLate> results;
    results.reserve(moves.size());
    for (const Position move : moves) {
        results.push_back(evaluate_late_candidate(board, side, move, late_alpha, config, parity_config));
    }
    return results;
}

std::optional<std::size_t> select_best_late_candidate(const std::vector<CandidateLate>& candidates) {
    if (candidates.empty()) {
        return std::nullopt;
    }
    std::size_t best = 0;
    for (std::size_t i = 1; i < candidates.size(); ++i) {
        // 同点は先に現れた候補を残す（strict な比較）
        if (candidates[i].late_score > candidates[best].late_score) {
            best = i;
        }
    }
    return best;
}

std::vector<AIDiagnostic> late_diagnostics(const CandidateLate& evaluation) {
    const ForcedLineResult& forced = evaluation.forced_line;
    std::string exact_diff = "none";
    if (forced.terminal) {
        exact_diff = std::to_string(forced.exact_final_disc_diff);
    }
    return {
        {"late.late_alpha", format_fixed(evaluation.late_alpha)},
        {"late.disc_diff_after", std::to_string(evaluation.disc_diff_after)},
        {"late.proven_stable_delta", std::to_string(evaluation.proven_stable_delta)},
        {"late.parity_component", format_fixed(evaluation.parity_component)},
        {"late.heuristic", format_fixed(evaluation.heuristic_score)},
        {"late.heuristic_clamped", bool_text(evaluation.heuristic_clamped)},
        {"late.forced_line_plies", std::to_string(forced.plies)},
        {"late.forced_line_status", std::string(status_name(forced.status))},
        {"late.forced_line_terminal", bool_text(forced.terminal)},
        {"late.terminal_wdl", std::string(wdl_name(forced.wdl))},
        {"late.exact_final_disc_diff", exact_diff},
        {"late.late_score", format_fixed(evaluation.late_score)},
    };
}

std::string canonical_late_config(const LateConfig& config) {
    return "kadoka.late.v1|profile_id=" + config.profile_id +
           "|profile_version=" + std::to_string(config.profile_version) +
           "|forced_line_enabled=" + bool_text(config.forced_line_enabled) +
           "|max_forced_plies=" + std::to_string(config.max_forced_plies) +
           "|disc_weight=" + format_fixed(config.weights.disc_weight) +
           "|stable_weight=" + format_fixed(config.weights.stable_weight) +
           "|parity_weight=" + format_fixed(config.weights.parity_weight);
}

std::string late_config_fingerprint(const LateConfig& config) {
    return fingerprint_bytes(canonical_late_config(config));
}

}  // namespace kadoka::othello::late
