#include "kadoka_othello/relabel.hpp"
#include "kadoka_othello/json_escape.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <charconv>
#include <iomanip>
#include <map>
#include <limits>
#include <optional>
#include <ostream>
#include <set>
#include <sstream>
#include <system_error>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <utility>

#include "kadoka_othello/engine_pool.hpp"
#include "kadoka_othello/exact_handoff.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/hard_negative.hpp"
#include "kadoka_othello/package_loader.hpp"
#include "kadoka_othello/relabel_checkpoint_file.hpp"
#include "kadoka_othello/relabel_planner.hpp"
#include "kadoka_othello/relabel_record_schema.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/teacher_label.hpp"

namespace kadoka::othello {
namespace {

constexpr std::array<std::pair<int, int>, 8> kDirections{{
    {-1, -1}, {-1, 0}, {-1, 1},
    {0, -1},            {0, 1},
    {1, -1},   {1, 0},  {1, 1},
}};

bool is_legal_position(
    Position move,
    const std::vector<Position>& legal_moves) {
    return std::find(
               legal_moves.begin(),
               legal_moves.end(),
               move) != legal_moves.end();
}

const char* player_name(Player player) noexcept {
    return player == Player::Black ? "black" : "white";
}

void write_position_or_null(
    std::ostringstream& out,
    const std::optional<Position>& move) {
    if (!move) {
        out << "null";
        return;
    }
    out << "{\"row\":" << move->row
        << ",\"col\":" << move->col << '}';
}

/*
{
  "責務": { "exact_score": "完全読みの石差を ScoreValue にする（DiscDifference・Exact・側番視点）" },
  "引数": { "disc_difference": "側番視点の最終石差" },
  "戻り値": { "ScoreValue": "石差を表す確定スコア" },
  "補足": ["scale_id は relabel の完全読み値を示す固定識別子"]
}
*/
ScoreValue exact_score(double disc_difference) {
    ScoreValue score;
    score.value = disc_difference;
    score.semantic = ScoreSemantic::DiscDifference;
    score.perspective = ScorePerspective::SideToMove;
    score.certainty = ScoreCertainty::Exact;
    score.scale_id = "relabel.exact_disc_difference.v1";
    return score;
}

/*
{
  "責務": { "engine_score": "engine 候補の値を ScoreValue にする" },
  "処理": [
    "候補の value と、AICandidate に記録された意味・視点をそのまま使う",
    "確かさは推定（Estimated）とする"
  ],
  "引数": { "candidate": "engine が返した候補" },
  "戻り値": { "ScoreValue": "engine 由来の推定スコア" }
}
*/
ScoreValue engine_score(const AICandidate& candidate) {
    ScoreValue score;
    score.value = candidate.value;
    score.semantic = candidate.value_semantic;
    score.perspective = candidate.value_perspective;
    score.certainty = ScoreCertainty::Estimated;
    score.scale_id = "relabel.engine_value.v1";
    return score;
}

/*
{
  "責務": { "score_number": "任意の ScoreValue から数値部分だけを取り出す" },
  "引数": { "score": "取り出し元。空の場合もある" },
  "戻り値": { "optional<double>": "値があれば数値、無ければ空" }
}
*/
std::optional<double> score_number(const std::optional<ScoreValue>& score) {
    if (score) return score->value;
    return std::nullopt;
}

/*
{
  "責務": { "write_optional_double": "任意の数値を JSON へ書き出す" },
  "引数": { "out": "出力先", "value": "書き出す値" }
}
*/
void write_optional_double(
    std::ostringstream& out,
    const std::optional<double>& value) {
    if (value) out << std::setprecision(17) << *value;
    else out << "null";
}

/*
{
  "責務": { "write_optional_score": "任意の ScoreValue を v2 の JSON オブジェクト（値・意味・視点・確かさ・scale_id）へ書き出す（#206）" },
  "引数": { "out": "出力先", "score": "書き出す値" }
}
*/
void write_optional_score(
    std::ostringstream& out,
    const std::optional<ScoreValue>& score) {
    // 値は意味・視点・確かさ・scale と一緒に書く（v2。#206）。無い時は null
    if (!score) {
        out << "null";
        return;
    }
    out << "{\"value\":";
    write_optional_double(out, std::optional<double>(score->value));
    out << ",\"semantic\":\"" << to_string(score->semantic) << "\"";
    out << ",\"perspective\":\"" << to_string(score->perspective) << "\"";
    out << ",\"certainty\":\"" << to_string(score->certainty) << "\"";
    out << ",\"scale_id\":\"" << json_escape_string(score->scale_id) << "\"}";
}

void write_optional_u64(
    std::ostringstream& out,
    const std::optional<std::uint64_t>& value) {
    if (value) out << *value;
    else out << "null";
}

void write_optional_size(
    std::ostringstream& out,
    const std::optional<std::size_t>& value) {
    if (value) out << *value;
    else out << "null";
}

void write_metrics(
    std::ostringstream& out,
    const AIMoveMetrics& metrics) {
    out << "{\"nodes\":";
    write_optional_u64(out, metrics.nodes);
    out << ",\"simulations\":";
    write_optional_u64(out, metrics.simulations);
    out << ",\"depth\":";
    write_optional_size(out, metrics.depth);
    out << ",\"search_effort\":";
    write_optional_double(out, metrics.search_effort);
    out << ",\"elapsed_ms\":";
    write_optional_double(out, metrics.elapsed_ms);
    out << '}';
}

std::uint64_t mix64(std::uint64_t value) noexcept {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30U)) *
        0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) *
        0x94d049bb133111ebULL;
    return value ^ (value >> 31U);
}

std::uint64_t hash_text(
    std::uint64_t seed,
    std::string_view text) noexcept {
    std::uint64_t value = seed;
    for (const unsigned char ch : text) {
        value ^= static_cast<std::uint64_t>(ch);
        value *= 1099511628211ULL;
    }
    return value;
}

std::uint64_t relabel_engine_seed(
    const RelabelEngineSpec& spec,
    const RelabelPosition& position,
    std::size_t engine_index) noexcept {
    std::uint64_t value = mix64(
        spec.seed ^
        (static_cast<std::uint64_t>(position.ply) << 32U) ^
        static_cast<std::uint64_t>(engine_index + 1));
    value = hash_text(value, position.game_id);
    return value == 0 ? 1 : value;
}

bool in_bounds_signed(
    const Board& board,
    int row,
    int col) noexcept {
    return row >= 0 && col >= 0 &&
        row < static_cast<int>(board.size()) &&
        col < static_cast<int>(board.size());
}

std::size_t frontier_count(
    const Board& board,
    Player player) {
    std::size_t count = 0;
    const Cell own = to_cell(player);
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            const Position position{row, col};
            if (board.at(position) != own) continue;

            bool frontier = false;
            for (const auto [dr, dc] : kDirections) {
                const int next_row = static_cast<int>(row) + dr;
                const int next_col = static_cast<int>(col) + dc;
                if (!in_bounds_signed(
                        board,
                        next_row,
                        next_col)) {
                    continue;
                }
                if (board.at({
                        static_cast<std::size_t>(next_row),
                        static_cast<std::size_t>(next_col)}) ==
                    Cell::Empty) {
                    frontier = true;
                    break;
                }
            }
            if (frontier) ++count;
        }
    }
    return count;
}

std::size_t potential_mobility(
    const Board& board,
    Player player) {
    const Cell enemy = to_cell(opponent(player));
    std::size_t count = 0;
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            const Position position{row, col};
            if (board.at(position) != Cell::Empty) continue;

            bool touches_enemy = false;
            for (const auto [dr, dc] : kDirections) {
                const int next_row = static_cast<int>(row) + dr;
                const int next_col = static_cast<int>(col) + dc;
                if (!in_bounds_signed(
                        board,
                        next_row,
                        next_col)) {
                    continue;
                }
                if (board.at({
                        static_cast<std::size_t>(next_row),
                        static_cast<std::size_t>(next_col)}) ==
                    enemy) {
                    touches_enemy = true;
                    break;
                }
            }
            if (touches_enemy) ++count;
        }
    }
    return count;
}

std::size_t stable_corner_edge_estimate(
    const Board& board,
    Player player) {
    if (board.size() == 0) return 0;

    const Cell own = to_cell(player);
    const std::size_t last = board.size() - 1;
    const std::array<Position, 4> corners{{
        {0, 0},
        {0, last},
        {last, 0},
        {last, last},
    }};

    std::vector<bool> counted(
        board.size() * board.size(),
        false);
    auto mark = [&](Position position) {
        counted[position.row * board.size() + position.col] =
            true;
    };

    for (const Position corner : corners) {
        if (board.at(corner) != own) continue;
        mark(corner);

        const int row_dir =
            corner.row == 0 ? 1 : -1;
        const int col_dir =
            corner.col == 0 ? 1 : -1;

        for (int step = 1;
             step < static_cast<int>(board.size());
             ++step) {
            const int row =
                static_cast<int>(corner.row) +
                row_dir * step;
            if (!in_bounds_signed(
                    board,
                    row,
                    static_cast<int>(corner.col))) {
                break;
            }
            const Position position{
                static_cast<std::size_t>(row),
                corner.col,
            };
            if (board.at(position) != own) break;
            mark(position);
        }

        for (int step = 1;
             step < static_cast<int>(board.size());
             ++step) {
            const int col =
                static_cast<int>(corner.col) +
                col_dir * step;
            if (!in_bounds_signed(
                    board,
                    static_cast<int>(corner.row),
                    col)) {
                break;
            }
            const Position position{
                corner.row,
                static_cast<std::size_t>(col),
            };
            if (board.at(position) != own) break;
            mark(position);
        }
    }

    return static_cast<std::size_t>(
        std::count(counted.begin(), counted.end(), true));
}

std::size_t legal_corner_count(
    const Board& board,
    Player player) {
    const std::size_t last = board.size() - 1;
    const std::array<Position, 4> corners{{
        {0, 0},
        {0, last},
        {last, 0},
        {last, last},
    }};

    std::size_t count = 0;
    for (const Position corner : corners) {
        if (rules::is_legal_move(
                board,
                corner,
                player)) {
            ++count;
        }
    }
    return count;
}

std::optional<RelabelCandidateEvaluation>
find_engine_candidate(
    const AIInspection& inspection,
    Position move) {
    for (const auto& candidate : inspection.candidates) {
        if (candidate.move == move) {
            RelabelCandidateEvaluation result;
            result.move = move;
            result.value = engine_score(candidate);
            result.policy = candidate.policy;
            result.q = candidate.q;
            return result;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "CoverageSelectionContext": "候補 coverage の選択に必要な局面の情報と budget を保持する" },
  "フィールド": {
    "board": "手を指す前の盤面。危険そうな手の判定に使う。変更しない",
    "side": "手番。危険そうな手の判定で、手を指す側になる",
    "played_move": "棋譜の着手（元のラベルの selected_move）。無ければ played は付かない",
    "game_id / ply": "乱数 stream の識別子（SeedContext に渡す）",
    "root_seed": "根の seed。relabel_positions の sampler_seed を使う",
    "budget": "候補 coverage の budget（RelabelBudget::coverage_budget）"
  }
}
*/
struct CoverageSelectionContext {
    const Board* board{nullptr};
    Player side{Player::Black};
    std::optional<Position> played_move;
    std::string game_id;
    std::uint64_t ply{};
    std::uint64_t root_seed{};
    CandidateCoverageBudget budget{};
};

/*
{
  "責務": { "filter_coverage_candidates": "候補 coverage で選んだ手だけを、エンジンの評価と合わせて返す" },
  "引数": {
    "inspection": "エンジンの検査結果。点数と方策は合法手の候補だけを使う",
    "legal_moves": "合法手の全体",
    "context": "選択の局面情報と budget",
    "coverage_json": "選択の記録（kadoka.candidate_coverage.v1）を書き出す先"
  },
  "戻り値": { "vector<RelabelCandidateEvaluation>": "選ばれた手の評価。エンジンが返していない手は値の無い評価にする" },
  "副作用": "coverage_json に選択の記録を入れる",
  "エラー": "候補 coverage の入力が不正な時は std::invalid_argument（select_candidate_coverage と同じ）",
  "補足": [
    "点数はエンジンの評価値（並び順）と方策を使う。同じ手が複数あれば最初の1件だけ使う",
    "危険そうな手は盤面から dangerous_looking_moves で求める。学習器には依らない",
    "同じ局面・同じ seed なら、エンジンごとに同じ負例を選ぶ"
  ]
}
*/
std::vector<RelabelCandidateEvaluation>
filter_coverage_candidates(
    const AIInspection& inspection,
    const std::vector<Position>& legal_moves,
    const CoverageSelectionContext& context,
    std::optional<std::string>& coverage_json) {
    CandidateCoverageInput input;
    input.legal_moves = legal_moves;
    input.played_move = context.played_move;
    input.budget = context.budget;
    input.game_id = context.game_id;
    input.ply = context.ply;
    input.root_seed = context.root_seed;
    input.dangerous_moves =
        dangerous_looking_moves(
            *context.board,
            context.side,
            legal_moves);

    std::vector<Position> seen;
    for (const auto& candidate : inspection.candidates) {
        if (!is_legal_position(
                candidate.move,
                legal_moves) ||
            is_legal_position(
                candidate.move,
                seen)) {
            continue;
        }
        seen.push_back(candidate.move);
        const std::optional<double> score =
            score_number(engine_score(candidate));
        if (score && std::isfinite(*score)) {
            input.ordering.push_back(
                MoveScore{candidate.move, *score});
        }
        if (std::isfinite(candidate.policy) &&
            candidate.policy >= 0.0) {
            input.policy.push_back(
                MoveScore{candidate.move, candidate.policy});
        }
    }

    const CandidateCoverage coverage =
        select_candidate_coverage(input);
    coverage_json = candidate_coverage_to_json(coverage);

    std::vector<RelabelCandidateEvaluation> result;
    result.reserve(coverage.candidates.size());
    for (const auto& chosen : coverage.candidates) {
        const auto candidate =
            find_engine_candidate(
                inspection,
                chosen.move);
        result.push_back(
            candidate
                ? *candidate
                : RelabelCandidateEvaluation{chosen.move});
    }
    return result;
}

std::vector<RelabelCandidateEvaluation>
filter_engine_candidates(
    const AIInspection& inspection,
    const std::vector<Position>& legal_moves,
    RelabelCandidateMode mode,
    std::size_t top_k,
    const CoverageSelectionContext& coverage_context,
    std::optional<std::string>& coverage_json) {
    std::vector<RelabelCandidateEvaluation> result;

    if (mode == RelabelCandidateMode::AllLegal) {
        result.reserve(legal_moves.size());
        for (const Position move : legal_moves) {
            const auto candidate =
                find_engine_candidate(inspection, move);
            if (candidate) {
                result.push_back(*candidate);
            } else {
                result.push_back(
                    RelabelCandidateEvaluation{move});
            }
        }
        return result;
    }

    if (mode == RelabelCandidateMode::Coverage) {
        return filter_coverage_candidates(
            inspection,
            legal_moves,
            coverage_context,
            coverage_json);
    }

    if (top_k == 0) {
        throw std::invalid_argument(
            "TopK relabel mode requires top_k > 0");
    }

    for (const auto& candidate : inspection.candidates) {
        if (!is_legal_position(
                candidate.move,
                legal_moves)) {
            continue;
        }
        result.push_back(RelabelCandidateEvaluation{
            candidate.move,
            engine_score(candidate),
            candidate.policy,
            candidate.q,
            false,
        });
    }

    std::stable_sort(
        result.begin(),
        result.end(),
        [](const RelabelCandidateEvaluation& lhs,
           const RelabelCandidateEvaluation& rhs) {
            const double lhs_value =
                score_number(lhs.value).value_or(
                    -std::numeric_limits<double>::infinity());
            const double rhs_value =
                score_number(rhs.value).value_or(
                    -std::numeric_limits<double>::infinity());
            return lhs_value > rhs_value;
        });

    if (result.size() > top_k) {
        result.resize(top_k);
    }

    const auto selected_move =
        ai_output_selected_move(inspection.output);
    if (selected_move &&
        is_legal_position(
            *selected_move,
            legal_moves)) {
        const bool selected_present =
            std::any_of(
                result.begin(),
                result.end(),
                [&](const RelabelCandidateEvaluation& item) {
                    return item.move ==
                        *selected_move;
                });
        if (!selected_present) {
            RelabelCandidateEvaluation selected{
                *selected_move,
            };
            if (result.size() < top_k) {
                result.push_back(std::move(selected));
            } else if (!result.empty()) {
                result.back() = std::move(selected);
            }
        }
    }
    return result;
}

struct ExactSearchContext {
    std::uint64_t max_nodes{};
    std::uint64_t nodes{};
    std::chrono::steady_clock::time_point deadline;
    bool exhausted{false};
};

bool exact_budget_available(
    ExactSearchContext& context) {
    if (context.nodes >= context.max_nodes) {
        context.exhausted = true;
        return false;
    }
    if (std::chrono::steady_clock::now() >=
        context.deadline) {
        context.exhausted = true;
        return false;
    }
    return true;
}

int terminal_disc_difference(
    const Board& board,
    Player perspective) {
    return static_cast<int>(
               board.count(to_cell(perspective))) -
        static_cast<int>(
            board.count(to_cell(opponent(perspective))));
}

std::optional<int> exact_search(
    const Board& board,
    Player side_to_move,
    Player perspective,
    bool previous_pass,
    int alpha,
    int beta,
    ExactSearchContext& context) {
    if (!exact_budget_available(context)) {
        return std::nullopt;
    }
    ++context.nodes;

    const auto legal =
        rules::legal_moves(board, side_to_move);
    if (legal.empty()) {
        if (previous_pass ||
            !rules::has_legal_move(
                board,
                opponent(side_to_move))) {
            return terminal_disc_difference(
                board,
                perspective);
        }
        return exact_search(
            board,
            opponent(side_to_move),
            perspective,
            true,
            alpha,
            beta,
            context);
    }

    const bool maximizing =
        side_to_move == perspective;
    int best = maximizing
        ? std::numeric_limits<int>::min()
        : std::numeric_limits<int>::max();

    for (const Position move : legal) {
        Board child = board;
        if (!rules::apply_move(
                child,
                move,
                side_to_move)) {
            throw std::logic_error(
                "exact solver received illegal generated move");
        }

        const auto child_value = exact_search(
            child,
            opponent(side_to_move),
            perspective,
            false,
            alpha,
            beta,
            context);
        if (!child_value) return std::nullopt;

        if (maximizing) {
            best = std::max(best, *child_value);
            alpha = std::max(alpha, best);
        } else {
            best = std::min(best, *child_value);
            beta = std::min(beta, best);
        }
        if (beta <= alpha) break;
    }
    return best;
}

/*
{
  "責務": { "count_odd_empty_regions": "空きマスの4近傍の連結領域のうち、マス数が奇数の領域の数を数える（#207）" },
  "処理": [
    "盤面のサイズに依らず、空きマスだけを見て4近傍で塊を作る（石の色は見ない）",
    "塊のマス数が奇数なら数える"
  ],
  "引数": { "board": "数える盤面" },
  "戻り値": { "size_t": "奇数の空き領域の数" },
  "副作用": "なし",
  "補足": ["empty_region.hpp の分解は 8x8 専用のため、6x6・10x10 でも使えるようにこの関数で数える"]
}
*/
std::size_t count_odd_empty_regions(const Board& board) {
    const std::size_t side = board.size();
    std::vector<bool> visited(side * side, false);
    std::size_t odd_regions = 0;
    for (std::size_t row = 0; row < side; ++row) {
        for (std::size_t col = 0; col < side; ++col) {
            const std::size_t start = row * side + col;
            if (visited[start] ||
                board.at(Position{row, col}) != Cell::Empty) {
                continue;
            }
            // 深さ優先で4近傍の空きマスをたどり、塊のマス数を数える
            std::size_t size = 0;
            std::vector<Position> stack{Position{row, col}};
            visited[start] = true;
            while (!stack.empty()) {
                const Position current = stack.back();
                stack.pop_back();
                ++size;
                const std::array<std::pair<int, int>, 4> steps{{
                    {-1, 0}, {1, 0}, {0, -1}, {0, 1},
                }};
                for (const auto& [dr, dc] : steps) {
                    const long long nr = static_cast<long long>(current.row) + dr;
                    const long long nc = static_cast<long long>(current.col) + dc;
                    if (nr < 0 || nc < 0 ||
                        nr >= static_cast<long long>(side) ||
                        nc >= static_cast<long long>(side)) {
                        continue;
                    }
                    const Position next{
                        static_cast<std::size_t>(nr),
                        static_cast<std::size_t>(nc)};
                    const std::size_t index = next.row * side + next.col;
                    if (visited[index] ||
                        board.at(next) != Cell::Empty) {
                        continue;
                    }
                    visited[index] = true;
                    stack.push_back(next);
                }
            }
            if (size % 2 == 1) {
                ++odd_regions;
            }
        }
    }
    return odd_regions;
}

RelabelExactResult run_exact_relabel(
    const CoreState& state,
    const std::vector<Position>& legal_moves,
    std::uint64_t max_nodes,
    std::chrono::steady_clock::time_point deadline) {
    RelabelExactResult result;
    result.attempted = true;
    if (max_nodes == 0) {
        result.budget_exhausted = true;
        return result;
    }

    Board board = board_from_core_state(state);
    ExactSearchContext context{
        max_nodes,
        0,
        deadline,
        false,
    };

    if (legal_moves.empty()) {
        const auto value = exact_search(
            board,
            state.side_to_move,
            state.side_to_move,
            false,
            std::numeric_limits<int>::min() / 2,
            std::numeric_limits<int>::max() / 2,
            context);
        result.nodes = context.nodes;
        result.budget_exhausted = context.exhausted;
        if (value) {
            result.completed = true;
            result.final_disc_difference = *value;
        }
        return result;
    }

    bool complete = true;
    int best_value =
        std::numeric_limits<int>::min();
    std::optional<Position> best_move;

    for (const Position move : legal_moves) {
        if (!exact_budget_available(context)) {
            complete = false;
            break;
        }

        Board child = board;
        if (!rules::apply_move(
                child,
                move,
                state.side_to_move)) {
            throw std::logic_error(
                "exact solver candidate became illegal");
        }

        const auto value = exact_search(
            child,
            opponent(state.side_to_move),
            state.side_to_move,
            false,
            std::numeric_limits<int>::min() / 2,
            std::numeric_limits<int>::max() / 2,
            context);
        if (!value) {
            complete = false;
            break;
        }

        RelabelCandidateEvaluation candidate;
        candidate.move = move;
        candidate.value = exact_score(
            static_cast<double>(*value));
        candidate.exact = true;
        result.candidates.push_back(
            std::move(candidate));

        if (!best_move || *value > best_value) {
            best_value = *value;
            best_move = move;
        }
    }

    result.nodes = context.nodes;
    result.budget_exhausted =
        context.exhausted || !complete;
    result.completed =
        complete &&
        result.candidates.size() ==
            legal_moves.size();
    if (result.completed && best_move) {
        result.selected_move = best_move;
        result.final_disc_difference = best_value;
    }
    return result;
}

const RelabelBoardParameters&
find_relabel_parameters(
    const std::vector<RelabelBoardParameters>& parameters,
    std::size_t board_size) {
    for (const auto& item : parameters) {
        if (item.board_size == board_size) return item;
    }
    throw std::invalid_argument(
        "missing relabel parameters for board size " +
        std::to_string(board_size));
}

RelabelDisagreement compute_disagreement(
    const std::vector<RelabelEngineResult>& engines) {
    RelabelDisagreement disagreement;

    std::vector<Position> moves;
    std::vector<double> selected_values;
    std::vector<Position> unique_moves;

    for (const auto& engine : engines) {
        if (!engine.selected_move_legal) continue;
        moves.push_back(engine.selected_move);

        if (std::find(
                unique_moves.begin(),
                unique_moves.end(),
                engine.selected_move) ==
            unique_moves.end()) {
            unique_moves.push_back(
                engine.selected_move);
        }

        for (const auto& candidate : engine.candidates) {
            if (candidate.move ==
                    engine.selected_move &&
                score_number(candidate.value)) {
                selected_values.push_back(
                    *score_number(candidate.value));
                break;
            }
        }
    }

    disagreement.move_disagreement =
        move_disagreement(moves);
    disagreement.selected_value_stddev =
        value_disagreement_stddev(
            selected_values);
    disagreement.distinct_selected_moves =
        unique_moves.size();
    return disagreement;
}

/*
{
  "責務": {
    "derive_after_label": "局面の after label を導出する。完全読みが完了していれば exact を使い、engine の結果が全て揃っている時だけ engine の best を使う（#51）"
  },
  "引数": {
    "exact": "完全読みの結果",
    "engines": "今回の局面で得た engine の結果（設定順）",
    "engine_set_complete": "engine の結果が設定の数だけ揃っているか。false の時は engine 由来の label を作らない"
  },
  "戻り値": { "RelabelDerivedLabel": "導出した label。作れなければ selected_move・value は空" },
  "副作用": "なし",
  "補足": [
    "engine の一部だけでは engine 設定の順に依存するため、label を作らない（予算境界で結果が変わらないようにする）"
  ]
}
*/
RelabelDerivedLabel derive_after_label(
    const RelabelExactResult& exact,
    const std::vector<RelabelEngineResult>& engines,
    bool engine_set_complete) {
    RelabelDerivedLabel label;

    // 完全読みが終わっていれば、手が無い局面（パス・終局）でも値は exact を使う（#207）
    if (exact.completed &&
        exact.final_disc_difference) {
        label.selected_move =
            exact.selected_move;
        label.value = exact_score(
            static_cast<double>(*exact.final_disc_difference));
        label.exact = true;
        label.source =
            "exact_endgame";
        return label;
    }

    // engine の一部だけでは、engine 設定の順に依らず1つの label を決められない。作らずに返す
    if (!engine_set_complete) {
        return label;
    }

    const RelabelEngineResult* best = nullptr;
    for (const auto& engine : engines) {
        if (!engine.selected_move_legal) continue;
        if (best == nullptr ||
            engine.rating > best->rating ||
            (engine.rating == best->rating &&
             engine.rating_deviation <
                 best->rating_deviation)) {
            best = &engine;
        }
    }

    if (best != nullptr) {
        label.selected_move =
            best->selected_move;
        label.source =
            "engine:" + best->model_id +
            "@" + best->model_version;
        for (const auto& candidate : best->candidates) {
            if (candidate.move ==
                    best->selected_move &&
                candidate.value) {
                label.value = candidate.value;
                break;
            }
        }
    }
    return label;
}

std::string provenance_engine(
    const RelabelEngineResult& engine) {
    std::ostringstream out;
    out << "engine="
        << engine.model_id
        << '@' << engine.model_version
        << ";rating=" << std::setprecision(17)
        << engine.rating
        << ";rd=" << engine.rating_deviation;
    if (!engine.search_config.empty()) {
        out << ";search=" << engine.search_config;
    }
    return out.str();
}

// 中断再開に使う exact の work item の engine_id（種類は WorkKind::Exact で表す）
constexpr const char* kExactWorkEngineId = "exact-endgame";

// 選ばれた1局面の計画。work item の key と、上限確認に使う情報を持つ
/*
{
  "責務": {
    "SelectionPlan": "選ばれた1局面の計画（work item の key と、上限確認に使う判定材料）を保持する"
  },
  "フィールド": {
    "family_id": "局面の正準 family_id",
    "legal_count": "合法手数",
    "full_mode": "全合法手を使う局面か（AllLegal、または Coverage で合法手が上限以下）",
    "exact_candidate": "exact を計画に入れるか",
    "engine_keys": "エンジンの番号順の work item key",
    "exact_key": "exact の work item key（exact_candidate の時だけ空でない）",
    "has_pending": "未完了の work item を含むか",
    "has_skipped": "完了済みの work item を含むか",
    "teacher_plan_json": "teacher_plan 有効時の計画の JSON（指紋に入れる）。無効時は空",
    "suppressed": "teacher_plan の計画が予算超過で、この局面を実行しないか（work item を作らない）"
  }
}
*/
struct SelectionPlan {
    std::uint64_t family_id{};
    std::size_t legal_count{};
    // 全合法手を使う局面か（AllLegal、または Coverage で合法手が上限以下。計画有効時は計画の FullLegal）
    bool full_mode{false};
    bool exact_candidate{false};
    // エンジンの番号順の key
    std::vector<std::string> engine_keys;
    // exact の key（exact_candidate の時だけ空でない）
    std::string exact_key;
    bool has_pending{false};
    bool has_skipped{false};
    // teacher_plan 有効時の計画の JSON。run_id の指紋に入れ、候補モードの違いで再開を誤らないようにする（#205）
    std::string teacher_plan_json;
    // teacher_plan の計画が予算超過なら真。この局面は実行せず、work item も作らない（#205）
    bool suppressed{false};
};

// checkpoint 付きの run の実行状態。上限の消費量と未完了の key を持つ
/*
{
  "責務": {
    "ResumableRun": "checkpoint 付きの run の実行状態を保持する。上限の消費量と未完了の key を管理する"
  },
  "フィールド": {
    "path": "checkpoint ファイルのパス",
    "run_id": "今回の run の識別子",
    "checkpoint": "記録中の checkpoint",
    "pending_keys": "今回実行する work item の key の集合",
    "saved_results": "完了済みの work item の key から、保存された結果（JSON）への対応",
    "run_usage": "run 全体の消費量（完了済みを含む）",
    "position_usage": "選ばれた局面ごとの消費量（完了済みを含む）",
    "position_limits": "局面単位の上限",
    "run_limits": "run 単位の上限"
  }
}
*/
struct ResumableRun {
    std::string path;
    std::string run_id;
    RelabelCheckpoint checkpoint;
    std::set<std::string> pending_keys;
    // 完了済みの work item の key から保存済みの結果（JSON）への対応。完了済みを記録へ戻すために使う
    std::map<std::string, std::string> saved_results;
    BudgetUsage run_usage;
    // 選ばれた局面ごとの消費量（checkpoint の完了済み分を含む）
    std::vector<BudgetUsage> position_usage;
    WorkBudgetLimits position_limits;
    WorkBudgetLimits run_limits;
};

// 上限超過による打ち切りの範囲。Run は run 全体、Position はその局面だけを止める
/*
{
  "責務": {
    "StopScope": "上限超過による打ち切りの範囲を表す"
  },
  "補足": [
    "Run は run 全体を止める。Position はその局面の残りだけを止め、次の局面へ進む"
  ]
}
*/
enum class StopScope {
    None,
    Position,
    Run,
};

/*
{
  "責務": {
    "StopDecision": "上限確認の結果。打ち切りの範囲と、超過した上限を保持する"
  },
  "フィールド": {
    "scope": "打ち切りの範囲（None なら続行できる）",
    "verdict": "超過した上限（None の時は Allowed）"
  }
}
*/
struct StopDecision {
    StopScope scope{StopScope::None};
    BudgetVerdict verdict{BudgetVerdict::Allowed};
};

/*
{
  "責務": {
    "to_whole_ms": "経過時間（ミリ秒・小数）を消費量の整数ミリ秒に変換する"
  },
  "引数": {
    "ms": "変換する経過時間（ミリ秒）"
  },
  "戻り値": {
    "uint64_t": "四捨五入した整数ミリ秒。0 以下と NaN は 0"
  },
  "副作用": "なし"
}
*/
std::uint64_t to_whole_ms(double ms) noexcept {
    if (!(ms > 0.0)) {
        return 0;
    }
    return static_cast<std::uint64_t>(std::llround(ms));
}

/*
{
  "責務": {
    "uses_full_candidates": "局面が全合法手を評価する（full）かを判定する"
  },
  "引数": {
    "budget": "候補モードと coverage の上限",
    "legal_count": "合法手数"
  },
  "戻り値": {
    "bool": "AllLegal なら true、Coverage で合法手数が上限以下なら true、それ以外は false"
  },
  "副作用": "なし"
}
*/
bool uses_full_candidates(
    const RelabelBudget& budget,
    std::size_t legal_count) noexcept {
    if (budget.candidate_mode ==
        RelabelCandidateMode::AllLegal) {
        return true;
    }
    if (budget.candidate_mode ==
        RelabelCandidateMode::Coverage) {
        return legal_count <=
            budget.coverage_budget.max_candidates;
    }
    return false;
}

/*
{
  "責務": {
    "exact_candidate_for": "局面を exact 完全読みの対象にするかを、既存の判定と同じ式で決める"
  },
  "引数": {
    "budget": "exact の有効設定を含む budget",
    "relabel_parameters": "盤面サイズごとの閾値",
    "board_size": "盤面サイズ",
    "empty_count": "空きマス数"
  },
  "戻り値": {
    "bool": "enable_exact_endgame が真で、空きマス数が閾値以下なら true"
  },
  "副作用": "なし"
}
*/
bool exact_candidate_for(
    const RelabelBudget& budget,
    const std::vector<RelabelBoardParameters>&
        relabel_parameters,
    std::size_t board_size,
    std::size_t empty_count) {
    const auto& board_parameters =
        find_relabel_parameters(
            relabel_parameters,
            board_size);
    return budget.enable_exact_endgame &&
        empty_count <=
            board_parameters.exact_endgame_empty_threshold;
}

// exact の版と設定を provenance の1行にする（#207）。記録の schema は変えず、文字列として運ぶ
/*
{
  "責務": {
    "exact_solver_provenance": "exact solver の名前・版・盤面サイズ・空きマスの閾値・ノード上限を provenance の1行にする（#207）"
  },
  "処理": [
    "solver の名前と版（kExactSolverName・kExactSolverVersion）を書く",
    "盤面サイズと、exact の対象にする空きマス数の閾値を書く",
    "この run の exact ノード上限（budget.max_exact_nodes）を書く。呼び出しごとの残りの量ではない",
    "締切（時間）は書かない。時間は実行ごとに変わり、記録の再現性を壊すため"
  ],
  "引数": {
    "board_size": "盤面の一辺",
    "empty_threshold": "exact の対象にする空きマス数の上限",
    "node_limit": "この run の exact ノード上限"
  },
  "戻り値": { "string": "exact_solver=<名前>/<版>;board_size=…;empty_threshold=…;node_limit=… の形式の1行" },
  "副作用": "なし"
}
*/
std::string exact_solver_provenance(
    std::size_t board_size,
    std::size_t empty_threshold,
    std::uint64_t node_limit) {
    std::ostringstream out;
    out << "exact_solver=" << kExactSolverName << '/' << kExactSolverVersion
        << ";board_size=" << board_size
        << ";empty_threshold=" << empty_threshold
        << ";node_limit=" << node_limit;
    return out.str();
}

// 1局面の計画（teacher_plan）を作る。runner と checkpoint の準備が同じ式を使うため、ここに1つだけ置く（#205）
/*
{
  "責務": {
    "plan_for_position": "1局面ぶんの計画の入力を組み、plan_relabel_position で計画を作る（#205）"
  },
  "処理": [
    "局面の盤面解析から空きマス数を求め、exact の対象かを既存の判定（exact_candidate_for）で決める",
    "計画の入力（盤面サイズ・合法手数・engine 数・負例の枠・要求レベル・seed・上限）を組む",
    "plan_relabel_position で計画を作る。予算超過の時も計画を返す（呼び出し側が status で判別する）"
  ],
  "引数": {
    "budget": "exact の有効設定を含む budget",
    "policy": "計画の設定（teacher_plan）",
    "input": "計画する局面",
    "legal_move_count": "その局面の合法手数",
    "engine_count": "評価に使う engine の数",
    "relabel_parameters": "盤面サイズごとの閾値",
    "sampler_seed": "選択の seed。計画の work id と負例の決定に使う"
  },
  "戻り値": { "RelabelPlan": "計画" },
  "エラー": { "std::invalid_argument": "plan_relabel_position が拒否する時（盤面サイズ・engine 数など）" },
  "副作用": "なし"
}
*/
RelabelPlan plan_for_position(
    const RelabelBudget& budget,
    const RelabelTeacherPlanPolicy& policy,
    const RelabelInput& input,
    std::size_t legal_move_count,
    std::size_t engine_count,
    const std::vector<RelabelBoardParameters>& relabel_parameters,
    std::uint64_t sampler_seed) {
    const CoreState& state = input.position.state;
    const auto analysis = analyze_relabel_position(state);
    RelabelPlanRequest request;
    request.position_id =
        input.position.game_id + "@" +
        std::to_string(input.position.ply);
    request.board_size = state.board_size;
    request.legal_move_count = legal_move_count;
    request.exact_candidate = exact_candidate_for(
        budget,
        relabel_parameters,
        state.board_size,
        analysis.empty_count);
    request.enable_exact = budget.enable_exact_endgame;
    request.engine_count = engine_count;
    request.top_k = budget.top_k;
    request.negative_count = policy.negative_count;
    request.requested_level = policy.requested_level;
    request.seed = sampler_seed;
    request.limits = policy.limits;
    request.nodes_per_engine_call = policy.nodes_per_engine_call;
    request.elapsed_ms_per_engine_call = policy.elapsed_ms_per_engine_call;
    request.exact_nodes_estimate = policy.exact_nodes_estimate;
    return plan_relabel_position(request);
}

// run_id の元になる入力の指紋を作る。上限値（max_* や checkpoint の上限）は含めない。
// 含めると、上限を上げて再開できなくなるため
/*
{
  "責務": {
    "relabel_run_fingerprint": "run_id の元になる入力の指紋（16桁の hex）を作る。同じ入力なら同じ値になる"
  },
  "処理": [
    "sampler_seed・候補モード・top_k・coverage・exact の有効設定を書く",
    "teacher_plan が有効な時は、候補モードの代わりに計画の設定（要求レベル・負例・見込み）を書き、coverage は書かない（#205）",
    "盤面サイズごとの閾値とエンジンの識別・設定を書く",
    "選ばれた局面の入力番号・game_id・ply・family_id・source を書く。teacher_plan 有効時は局面ごとの計画の JSON も書く（#205）",
    "全体を FNV-1a 64 bit の hex にする"
  ],
  "引数": {
    "inputs": "選ばれた局面（選択順）。run_id の指紋にはこの順で書く",
    "selected_indices": "選ばれた局面の入力全体での番号（選択順）",
    "plans": "選ばれた局面の計画（family_id を使う）",
    "manifests": "エンジンの manifest",
    "engines": "エンジンの指定",
    "relabel_parameters": "盤面サイズごとの閾値",
    "budget": "候補モードなど作業に効く設定",
    "sampler_seed": "選択の seed"
  },
  "戻り値": {
    "string": "16桁の小文字 hex の run_id の元"
  },
  "副作用": "なし",
  "補足": [
    "上限値（max_* や checkpoint の上限）は含めない。含めると、上限を上げて再開できなくなるため"
  ]
}
*/
std::string relabel_run_fingerprint(
    const std::vector<RelabelInput>& inputs,
    const std::vector<std::size_t>& selected_indices,
    const std::vector<SelectionPlan>& plans,
    const std::vector<AIPackageManifest>& manifests,
    const std::vector<RelabelEngineSpec>& engines,
    const std::vector<RelabelBoardParameters>&
        relabel_parameters,
    const RelabelBudget& budget,
    std::uint64_t sampler_seed) {
    std::ostringstream out;
    out << "kadoka.relabel_run.v1\n";
    out << "sampler_seed=" << sampler_seed << '\n';
    if (budget.teacher_plan) {
        // 計画が有効な時は候補モードを計画が局面ごとに決めるため、候補モードと coverage の設定は入れない（#205）
        const RelabelTeacherPlanPolicy& policy = *budget.teacher_plan;
        out << "candidate_mode=teacher_plan\n";
        out << "teacher_plan="
            << static_cast<int>(policy.requested_level) << ','
            << policy.negative_count << ','
            << policy.nodes_per_engine_call << ','
            << policy.elapsed_ms_per_engine_call << ','
            << policy.exact_nodes_estimate << '\n';
        // 負例の数は計画の固定数（#205）。旧版（割合で負例を選んでいた checkpoint）とは取り違えないよう版を入れる
        out << "negative_selection=fixed_count:v1\n";
    } else {
        out << "candidate_mode="
            << static_cast<int>(budget.candidate_mode) << '\n';
    }
    out << "top_k=" << budget.top_k << '\n';
    if (!budget.teacher_plan) {
        const auto& coverage = budget.coverage_budget;
        out << "coverage="
            << coverage.max_candidates << ','
            << coverage.top_k << ','
            << coverage.policy_top_k << ','
            << coverage.negative_ratio_percent << ','
            << coverage.hard_negative_ratio_percent << '\n';
    }
    out << "exact_endgame="
        << (budget.enable_exact_endgame ? 1 : 0) << '\n';
    // exact の版を入れ、版が違う完了済みの exact 結果を再利用しないようにする（#207）
    out << "exact_solver=" << kExactSolverName << '/' << kExactSolverVersion
        << ";handoff=" << kExactHandoffPolicyVersion << '\n';
    for (const auto& parameters : relabel_parameters) {
        out << "board=" << parameters.board_size << ','
            << parameters.exact_endgame_empty_threshold
            << '\n';
    }
    for (std::size_t i = 0; i < engines.size(); ++i) {
        const auto& spec = engines[i];
        out << "engine=" << manifests[i].id << '@'
            << manifests[i].version
            << ",seed=" << spec.seed
            << ",rating=" << spec.rating
            << ",rd=" << spec.rating_deviation
            << ",config=" << spec.search_config << '\n';
    }
    for (std::size_t k = 0; k < selected_indices.size(); ++k) {
        const auto& position =
            inputs[k].position;
        out << "selected=" << selected_indices[k] << ','
            << position.game_id << ','
            << position.ply << ','
            << plans[k].family_id << ','
            << position.source_dataset_id << '\n';
        if (budget.teacher_plan) {
            // 局面ごとの計画（候補モード・教師レベル・見込み・超過の理由）を入れる（#205）
            out << "plan=" << plans[k].teacher_plan_json << '\n';
        }
    }
    return fnv1a64_hex(out.str());
}

// checkpoint に保存する work item の結果（engine・exact）の JSON 化と読み戻し（#209 の根本対応）。
// 記録の JSON（relabel_record_to_json）とは別の形式で、スコアの意味・視点・確かさまで読み戻せるようにする
/*
{
  "責務": { "checkpoint_number": "有限な数値を、読み戻すと同じ値になる文字列にする" },
  "引数": { "value": "書く数値" },
  "戻り値": { "string": "17 桁の有効数字で書いた数値" },
  "エラー": { "std::runtime_error": "NaN や無限大の時（JSON に書けず、結果を失うため）" },
  "副作用": "なし"
}
*/
std::string checkpoint_number(double value) {
    if (!std::isfinite(value)) {
        throw std::runtime_error("checkpoint に書けない非有限の数値があります");
    }
    std::ostringstream out;
    out << std::setprecision(17) << value;
    return out.str();
}

/*
{
  "責務": { "checkpoint_u64": "64 bit 整数を精度を失わない10進数の文字列にする" },
  "引数": { "value": "書く整数" },
  "戻り値": { "string": "引用符で囲んだ10進数" },
  "副作用": "なし"
}
*/
std::string checkpoint_u64(std::uint64_t value) {
    return "\"" + std::to_string(value) + "\"";
}

/*
{
  "責務": { "checkpoint_bool": "真偽値を JSON の true・false にする" },
  "引数": { "value": "書く真偽値" },
  "戻り値": { "string": "true または false" },
  "副作用": "なし"
}
*/
std::string checkpoint_bool(bool value) {
    return value ? "true" : "false";
}

/*
{
  "責務": { "checkpoint_optional": "任意の値を、あれば render で書き、無ければ null にする" },
  "引数": {
    "value": "書く任意の値",
    "render": "値を JSON にする関数"
  },
  "戻り値": { "string": "JSON の値（null を含む）" },
  "副作用": "なし"
}
*/
template <typename T, typename Render>
std::string checkpoint_optional(const std::optional<T>& value, Render render) {
    return value ? render(*value) : std::string("null");
}

/*
{
  "責務": { "checkpoint_position": "盤上の位置を {row, col} の JSON にする" },
  "引数": { "position": "書く位置" },
  "戻り値": { "string": "JSON オブジェクト" },
  "副作用": "なし"
}
*/
std::string checkpoint_position(const Position& position) {
    return "{\"row\":" + std::to_string(position.row) +
        ",\"col\":" + std::to_string(position.col) + "}";
}

/*
{
  "責務": { "checkpoint_score": "ScoreValue を値・意味・視点・確かさ・尺度 ID の JSON にする" },
  "引数": { "score": "書くスコア" },
  "戻り値": { "string": "JSON オブジェクト" },
  "副作用": "なし"
}
*/
std::string checkpoint_score(const ScoreValue& score) {
    return "{\"value\":" + checkpoint_number(score.value) +
        ",\"semantic\":" + json_quote(to_string(score.semantic)) +
        ",\"perspective\":" + json_quote(to_string(score.perspective)) +
        ",\"certainty\":" + json_quote(to_string(score.certainty)) +
        ",\"scale_id\":" + json_quote(score.scale_id) + "}";
}

/*
{
  "責務": { "checkpoint_candidates": "候補評価の並びを JSON の配列にする（順序を保つ）" },
  "引数": { "candidates": "書く候補の並び" },
  "戻り値": { "string": "JSON 配列" },
  "副作用": "なし"
}
*/
std::string checkpoint_candidates(
    const std::vector<RelabelCandidateEvaluation>& candidates) {
    std::string json = "[";
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (i != 0) json += ",";
        const RelabelCandidateEvaluation& candidate = candidates[i];
        json += "{\"move\":" + checkpoint_position(candidate.move) +
            ",\"value\":" + checkpoint_optional(candidate.value, checkpoint_score) +
            ",\"policy\":" + checkpoint_optional(candidate.policy, checkpoint_number) +
            ",\"q\":" + checkpoint_optional(candidate.q, checkpoint_number) +
            ",\"exact\":" + checkpoint_bool(candidate.exact) + "}";
    }
    return json + "]";
}

/*
{
  "責務": { "engine_result_to_checkpoint_json": "完了した engine の結果を checkpoint に保存する JSON 文字列にする" },
  "処理": [
    "kind を engine にし、モデルの識別子・版・レーティング・seed・選んだ手・計測値を書く",
    "候補と診断は順序を保って書く。診断は配列にして重複するキーも残す"
  ],
  "引数": { "engine": "保存する engine の結果" },
  "戻り値": { "string": "JSON オブジェクトの文字列" },
  "エラー": { "std::runtime_error": "NaN や無限大の数値を含む時" },
  "副作用": "なし",
  "補足": ["読み戻した結果は記録の出力と同じ内容になる（engine_result_from_checkpoint_json を参照）"]
}
*/
std::string engine_result_to_checkpoint_json(const RelabelEngineResult& engine) {
    std::string json = "{\"kind\":\"engine\"";
    json += ",\"model_id\":" + json_quote(engine.model_id);
    json += ",\"model_version\":" + json_quote(engine.model_version);
    json += ",\"rating\":" + checkpoint_number(engine.rating);
    json += ",\"rating_deviation\":" + checkpoint_number(engine.rating_deviation);
    json += ",\"search_config\":" + json_quote(engine.search_config);
    json += ",\"seed\":" + checkpoint_u64(engine.seed);
    json += ",\"selected_move\":" + checkpoint_position(engine.selected_move);
    json += ",\"selected_move_legal\":" + checkpoint_bool(engine.selected_move_legal);
    json += ",\"metrics\":{\"nodes\":" +
        checkpoint_optional(engine.metrics.nodes, checkpoint_u64);
    json += ",\"simulations\":" +
        checkpoint_optional(engine.metrics.simulations, checkpoint_u64);
    json += ",\"depth\":" + checkpoint_optional(
        engine.metrics.depth,
        [](std::size_t value) { return std::to_string(value); });
    json += ",\"search_effort\":" +
        checkpoint_optional(engine.metrics.search_effort, checkpoint_number);
    json += ",\"elapsed_ms\":" +
        checkpoint_optional(engine.metrics.elapsed_ms, checkpoint_number);
    json += "}";
    json += ",\"candidates\":" + checkpoint_candidates(engine.candidates);
    json += ",\"diagnostics\":[";
    for (std::size_t i = 0; i < engine.diagnostics.size(); ++i) {
        if (i != 0) json += ",";
        json += "{\"key\":" + json_quote(engine.diagnostics[i].key) +
            ",\"value\":" + json_quote(engine.diagnostics[i].value) + "}";
    }
    json += "]}";
    return json;
}

/*
{
  "責務": { "exact_result_to_checkpoint_json": "exact の結果を checkpoint に保存する JSON 文字列にする" },
  "引数": { "exact": "保存する exact の結果" },
  "戻り値": { "string": "JSON オブジェクトの文字列" },
  "エラー": { "std::runtime_error": "NaN や無限大の数値を含む時" },
  "副作用": "なし"
}
*/
std::string exact_result_to_checkpoint_json(const RelabelExactResult& exact) {
    std::string json = "{\"kind\":\"exact\"";
    json += ",\"attempted\":" + checkpoint_bool(exact.attempted);
    json += ",\"completed\":" + checkpoint_bool(exact.completed);
    json += ",\"budget_exhausted\":" + checkpoint_bool(exact.budget_exhausted);
    json += ",\"nodes\":" + checkpoint_u64(exact.nodes);
    json += ",\"selected_move\":" +
        checkpoint_optional(exact.selected_move, checkpoint_position);
    json += ",\"final_disc_difference\":" + checkpoint_optional(
        exact.final_disc_difference,
        [](int value) { return std::to_string(value); });
    json += ",\"candidates\":" + checkpoint_candidates(exact.candidates);
    json += "}";
    return json;
}

/*
{
  "責務": { "result_member": "JSON オブジェクトから項目を取り出す。無ければ拒否する" },
  "引数": {
    "object": "読むオブジェクト",
    "key": "項目の名前"
  },
  "戻り値": { "JsonValue": "項目の値（null もありうる）" },
  "エラー": { "std::invalid_argument": "オブジェクトでない、または項目が無い時" },
  "副作用": "なし"
}
*/
const JsonValue& result_member(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("checkpoint の結果はオブジェクトである必要があります");
    }
    const JsonValue* value = object.find(key);
    if (value == nullptr) {
        throw std::invalid_argument("checkpoint の結果に項目がありません: " + std::string(key));
    }
    return *value;
}

/*
{
  "責務": { "result_array": "JSON の値を配列として取り出す。配列でなければ拒否する" },
  "引数": { "value": "読む値" },
  "戻り値": { "vector<JsonValue>": "配列の要素" },
  "エラー": { "std::invalid_argument": "配列でない時" },
  "副作用": "なし"
}
*/
const std::vector<JsonValue>& result_array(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("checkpoint の結果は配列である必要があります");
    }
    return value.array;
}

/*
{
  "責務": { "result_string": "JSON の値を文字列として取り出す。文字列でなければ拒否する" },
  "引数": { "value": "読む値" },
  "戻り値": { "string": "文字列" },
  "エラー": { "std::invalid_argument": "文字列でない時" },
  "副作用": "なし"
}
*/
std::string result_string(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("checkpoint の結果は文字列である必要があります");
    }
    return value.string;
}

/*
{
  "責務": { "result_bool": "JSON の値を真偽値として取り出す。真偽値でなければ拒否する" },
  "引数": { "value": "読む値" },
  "戻り値": { "bool": "真偽値" },
  "エラー": { "std::invalid_argument": "真偽値でない時" },
  "副作用": "なし"
}
*/
bool result_bool(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Bool) {
        throw std::invalid_argument("checkpoint の結果は真偽値である必要があります");
    }
    return value.boolean;
}

/*
{
  "責務": { "result_number": "JSON の値を数値として取り出す。数値でなければ拒否する" },
  "引数": { "value": "読む値" },
  "戻り値": { "double": "数値" },
  "エラー": { "std::invalid_argument": "数値でない時" },
  "副作用": "なし"
}
*/
double result_number(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Number) {
        throw std::invalid_argument("checkpoint の結果は数値である必要があります");
    }
    return value.number;
}

/*
{
  "責務": { "result_size": "JSON の値を非負の整数として取り出す" },
  "引数": { "value": "読む値" },
  "戻り値": { "size_t": "整数" },
  "エラー": { "std::invalid_argument": "非負の整数でない、または大きすぎる時" },
  "副作用": "なし"
}
*/
std::size_t result_size(const JsonValue& value) {
    const double number = result_number(value);
    if (number < 0.0 || std::floor(number) != number ||
        number > 9007199254740992.0) {
        throw std::invalid_argument("checkpoint の結果は非負の整数である必要があります");
    }
    return static_cast<std::size_t>(number);
}

/*
{
  "責務": { "result_int": "JSON の値を int の整数として取り出す" },
  "引数": { "value": "読む値" },
  "戻り値": { "int": "整数" },
  "エラー": { "std::invalid_argument": "整数でない、または int に収まらない時" },
  "副作用": "なし"
}
*/
int result_int(const JsonValue& value) {
    const double number = result_number(value);
    if (std::floor(number) != number ||
        number < static_cast<double>(std::numeric_limits<int>::min()) ||
        number > static_cast<double>(std::numeric_limits<int>::max())) {
        throw std::invalid_argument("checkpoint の結果は int の整数である必要があります");
    }
    return static_cast<int>(number);
}

/*
{
  "責務": { "result_u64": "10進数の文字列から64bit 整数を取り出す（精度を失わない）" },
  "引数": { "value": "読む値（10進数の文字列）" },
  "戻り値": { "uint64_t": "整数" },
  "エラー": { "std::invalid_argument": "文字列でない、空、数字以外を含む、または範囲外の時" },
  "副作用": "なし"
}
*/
std::uint64_t result_u64(const JsonValue& value) {
    const std::string text = result_string(value);
    std::uint64_t out = 0;
    const char* first = text.data();
    const char* last = text.data() + text.size();
    const auto parsed = std::from_chars(first, last, out);
    if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != last) {
        throw std::invalid_argument("checkpoint の結果の整数が不正です");
    }
    return out;
}

/*
{
  "責務": { "result_optional": "null なら空、それ以外は read で読んだ値を入れる" },
  "引数": {
    "value": "読む値（null もありうる）",
    "read": "値を読む関数"
  },
  "戻り値": { "optional": "読んだ値、または null の時は空" },
  "エラー": { "std::invalid_argument": "read が拒否した時" },
  "副作用": "なし"
}
*/
template <typename Read>
auto result_optional(const JsonValue& value, Read read)
    -> std::optional<decltype(read(value))> {
    if (value.kind == JsonValue::Kind::Null) {
        return std::nullopt;
    }
    return read(value);
}

/*
{
  "責務": { "result_position": "JSON の {row, col} から盤上の位置を読む" },
  "引数": { "value": "読む値" },
  "戻り値": { "Position": "位置" },
  "エラー": { "std::invalid_argument": "形式が違う時" },
  "副作用": "なし"
}
*/
Position result_position(const JsonValue& value) {
    Position position;
    position.row = result_size(result_member(value, "row"));
    position.col = result_size(result_member(value, "col"));
    return position;
}

/*
{
  "責務": { "result_score": "JSON から ScoreValue を読み戻す（意味・視点・確かさを含む）" },
  "引数": { "value": "読む値" },
  "戻り値": { "ScoreValue": "スコア" },
  "エラー": { "std::invalid_argument": "形式が違う、または意味・視点・確かさの名前が不明な時" },
  "副作用": "なし"
}
*/
ScoreValue result_score(const JsonValue& value) {
    ScoreValue score;
    score.value = result_number(result_member(value, "value"));
    const auto semantic = parse_score_semantic(result_string(result_member(value, "semantic")));
    const auto perspective = parse_score_perspective(result_string(result_member(value, "perspective")));
    const auto certainty = parse_score_certainty(result_string(result_member(value, "certainty")));
    if (!semantic || !perspective || !certainty) {
        throw std::invalid_argument("checkpoint の結果のスコアの名前が不明です");
    }
    score.semantic = *semantic;
    score.perspective = *perspective;
    score.certainty = *certainty;
    score.scale_id = result_string(result_member(value, "scale_id"));
    return score;
}

/*
{
  "責務": { "result_candidates": "JSON の候補の配列を読み戻す（順序を保つ）" },
  "引数": { "value": "読む配列" },
  "戻り値": { "vector<RelabelCandidateEvaluation>": "候補の並び" },
  "エラー": { "std::invalid_argument": "形式が違う時" },
  "副作用": "なし"
}
*/
std::vector<RelabelCandidateEvaluation> result_candidates(const JsonValue& value) {
    std::vector<RelabelCandidateEvaluation> candidates;
    for (const JsonValue& row : result_array(value)) {
        RelabelCandidateEvaluation candidate;
        candidate.move = result_position(result_member(row, "move"));
        candidate.value = result_optional(result_member(row, "value"), result_score);
        candidate.policy = result_optional(result_member(row, "policy"), result_number);
        candidate.q = result_optional(result_member(row, "q"), result_number);
        candidate.exact = result_bool(result_member(row, "exact"));
        candidates.push_back(std::move(candidate));
    }
    return candidates;
}

/*
{
  "責務": { "engine_result_from_checkpoint_json": "checkpoint に保存された engine の結果を読み戻す" },
  "処理": [
    "kind が engine であることを確かめる",
    "保存時と同じ項目を読み、候補と診断の順序を保つ"
  ],
  "引数": { "text": "保存された JSON 文字列" },
  "戻り値": { "RelabelEngineResult": "読み戻した engine の結果" },
  "エラー": { "std::invalid_argument": "JSON が不正、形式が違う、または項目が欠ける時" },
  "副作用": "なし"
}
*/
RelabelEngineResult engine_result_from_checkpoint_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (result_string(result_member(root, "kind")) != "engine") {
        throw std::invalid_argument("checkpoint の結果が engine の形式ではありません");
    }
    RelabelEngineResult engine;
    engine.model_id = result_string(result_member(root, "model_id"));
    engine.model_version = result_string(result_member(root, "model_version"));
    engine.rating = result_number(result_member(root, "rating"));
    engine.rating_deviation = result_number(result_member(root, "rating_deviation"));
    engine.search_config = result_string(result_member(root, "search_config"));
    engine.seed = result_u64(result_member(root, "seed"));
    engine.selected_move = result_position(result_member(root, "selected_move"));
    engine.selected_move_legal = result_bool(result_member(root, "selected_move_legal"));
    const JsonValue& metrics = result_member(root, "metrics");
    engine.metrics.nodes = result_optional(result_member(metrics, "nodes"), result_u64);
    engine.metrics.simulations = result_optional(result_member(metrics, "simulations"), result_u64);
    engine.metrics.depth = result_optional(result_member(metrics, "depth"), result_size);
    engine.metrics.search_effort = result_optional(result_member(metrics, "search_effort"), result_number);
    engine.metrics.elapsed_ms = result_optional(result_member(metrics, "elapsed_ms"), result_number);
    engine.candidates = result_candidates(result_member(root, "candidates"));
    for (const JsonValue& row : result_array(result_member(root, "diagnostics"))) {
        AIDiagnostic diagnostic;
        diagnostic.key = result_string(result_member(row, "key"));
        diagnostic.value = result_string(result_member(row, "value"));
        engine.diagnostics.push_back(std::move(diagnostic));
    }
    return engine;
}

/*
{
  "責務": { "exact_result_from_checkpoint_json": "checkpoint に保存された exact の結果を読み戻す" },
  "引数": { "text": "保存された JSON 文字列" },
  "戻り値": { "RelabelExactResult": "読み戻した exact の結果" },
  "エラー": { "std::invalid_argument": "JSON が不正、形式が違う、または項目が欠ける時" },
  "副作用": "なし"
}
*/
RelabelExactResult exact_result_from_checkpoint_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (result_string(result_member(root, "kind")) != "exact") {
        throw std::invalid_argument("checkpoint の結果が exact の形式ではありません");
    }
    RelabelExactResult exact;
    exact.attempted = result_bool(result_member(root, "attempted"));
    exact.completed = result_bool(result_member(root, "completed"));
    exact.budget_exhausted = result_bool(result_member(root, "budget_exhausted"));
    exact.nodes = result_u64(result_member(root, "nodes"));
    exact.selected_move = result_optional(result_member(root, "selected_move"), result_position);
    exact.final_disc_difference = result_optional(result_member(root, "final_disc_difference"), result_int);
    exact.candidates = result_candidates(result_member(root, "candidates"));
    return exact;
}

/*
{
  "責務": { "validate_saved_work_results": "checkpoint の各完了済み結果が、読み戻せる正しい形かを確かめる" },
  "処理": [
    "engine の結果は engine の形式で読め、モデルの識別子が work item の engine_id と一致すること",
    "exact の結果は exact の形式で読めること"
  ],
  "引数": { "checkpoint": "確かめる checkpoint" },
  "エラー": { "std::invalid_argument": "上の規則に反する時（この checkpoint は使わず最初から実行する）" },
  "副作用": "なし",
  "補足": ["結果が壊れた checkpoint を使うと、再開後の記録が欠けるため、fail closed にする"]
}
*/
void validate_saved_work_results(const RelabelCheckpoint& checkpoint) {
    for (const CompletedWorkItem& entry : checkpoint.completed) {
        if (entry.item.kind == WorkKind::Engine) {
            const RelabelEngineResult engine =
                engine_result_from_checkpoint_json(entry.result_json);
            if (engine.model_id != entry.item.engine_id) {
                throw std::invalid_argument("checkpoint の engine 結果のモデルが work item と一致しません");
            }
        } else {
            static_cast<void>(exact_result_from_checkpoint_json(entry.result_json));
        }
    }
}

// checkpoint ファイルを読み、今回の run に使うものを決める
// 戻り値の status は disabled 以外の resumed・fresh・restarted_after_invalid_checkpoint
/*
{
  "責務": {
    "ResolvedCheckpoint": "checkpoint ファイルを読んだ後に、今回の run で使う checkpoint と状態を保持する"
  },
  "フィールド": {
    "checkpoint": "今回の run が使う checkpoint（完了集合は空のこともある）",
    "status": "resumed・fresh・restarted_after_invalid_checkpoint のいずれか",
    "rejection": "旧 checkpoint を読めなかった理由（restarted の時だけ）"
  }
}
*/
struct ResolvedCheckpoint {
    RelabelCheckpoint checkpoint;
    std::string status;
    std::string rejection;
};

/*
{
  "責務": {
    "resolve_checkpoint": "checkpoint ファイルの状態から、今回の run が使う checkpoint を決める"
  },
  "処理": [
    "無ければ、完了集合が空の fresh として base_run_id を使う",
    "読めて今回の入力の run なら resumed として使う",
    "読めて別の run なら、上書きしないよう拒否する",
    "旧形式・破損なら使わず、破損内容の識別子を付けた新しい run_id で最初から実行する"
  ],
  "引数": {
    "path": "checkpoint ファイルのパス",
    "base_run_id": "入力の指紋から作った run_id"
  },
  "戻り値": {
    "ResolvedCheckpoint": "使う checkpoint と状態"
  },
  "エラー": {
    "std::invalid_argument": "読めた checkpoint の run_id が今回の入力と一致しない時"
  },
  "副作用": "ファイルを読むだけで書き換えない"
}
*/
ResolvedCheckpoint resolve_checkpoint(
    const std::string& path,
    const std::string& base_run_id) {
    CheckpointFileLoad load =
        load_relabel_checkpoint_file(path);
    if (load.status == CheckpointFileStatus::Loaded) {
        // 今回の入力の run（base_run_id、または再開世代を付けた識別子）だけを受け入れる
        const std::string& found = load.checkpoint.run_id;
        const bool same_run =
            found == base_run_id ||
            (found.size() > base_run_id.size() &&
             found.compare(
                 0,
                 base_run_id.size(),
                 base_run_id) == 0 &&
             found[base_run_id.size()] == '-');
        if (!same_run) {
            throw std::invalid_argument(
                "checkpoint の run_id が今回の入力と一致しません。"
                "別の run の checkpoint を上書きしないため中止します: " +
                path);
        }
        // 完了済みの結果が読めない checkpoint は、記録を欠くため使わない（fail closed）
        try {
            validate_saved_work_results(load.checkpoint);
            return {
                std::move(load.checkpoint),
                "resumed",
                std::string{},
            };
        } catch (const std::invalid_argument& error) {
            load.rejection_reason = error.what();
        }
    } else if (load.status == CheckpointFileStatus::Missing) {
        return {
            RelabelCheckpoint{base_run_id, {}},
            "fresh",
            std::string{},
        };
    }
    // 旧形式・破損は読み替えない。完了集合は空にし、破損内容の識別子を付けた新しい run_id で最初から実行する
    return {
        RelabelCheckpoint{
            base_run_id + "-" +
                fnv1a64_hex(load.raw_text),
            {},
        },
        "restarted_after_invalid_checkpoint",
        load.rejection_reason,
    };
}

// 計画を作り、checkpoint から再開の状態を組み立てる
/*
{
  "責務": {
    "prepare_resumable_run": "選ばれた局面の work item を計画し、checkpoint から再開する run の状態を組み立てる"
  },
  "処理": [
    "各局面の family_id・合法手数・full の判定・exact の判定を求める",
    "エンジンごとと exact の work item を計画の順に並べる",
    "run_id を決めて checkpoint を解決し、plan_resume で pending と skipped を分ける",
    "完了済みの消費量を局面ごとに再計算し、run 全体の消費量には carried_usage を使う",
    "batch に checkpoint の状態と skipped の数を書く"
  ],
  "引数": {
    "budget": "checkpoint の設定を含む budget",
    "inputs": "選ばれた局面（選択順）。run_id の指紋にはこの順で書く",
    "selected_indices": "選ばれた局面の入力全体での番号（選択順）",
    "manifests": "エンジンの manifest",
    "engines": "エンジンの指定",
    "relabel_parameters": "盤面サイズごとの閾値",
    "sampler_seed": "選択の seed",
    "plans": "局面ごとの計画（出力）",
    "batch": "結果（状態の欄を書く）"
  },
  "戻り値": {
    "ResumableRun": "この run の実行状態"
  },
  "エラー": {
    "std::invalid_argument": "同じ family の局面が入力に2件以上ある時、上限が不正な時、checkpoint の run_id が合わない時"
  },
  "副作用": "batch の checkpoint 関連の欄を書く"
}
*/
ResumableRun prepare_resumable_run(
    const RelabelBudget& budget,
    const std::vector<RelabelInput>& inputs,
    const std::vector<std::size_t>& selected_indices,
    const std::vector<AIPackageManifest>& manifests,
    const std::vector<RelabelEngineSpec>& engines,
    const std::vector<RelabelBoardParameters>&
        relabel_parameters,
    std::uint64_t sampler_seed,
    std::vector<SelectionPlan>& plans,
    RelabelBatchResult& batch) {
    const RelabelCheckpointOptions& options =
        budget.checkpoint;
    validate_work_budget_limits(options.position_limits);
    validate_work_budget_limits(options.run_limits);

    plans.assign(selected_indices.size(), SelectionPlan{});
    std::vector<WorkItem> planned;
    std::set<std::uint64_t> families;
    for (std::size_t k = 0; k < selected_indices.size(); ++k) {
        const RelabelInput& input = inputs[k];
        const Board board =
            board_from_core_state(input.position.state);
        const Player side =
            input.position.state.side_to_move;
        SelectionPlan& plan = plans[k];

        plan.family_id = teacher_label_family_id(
            board,
            side,
            input.position.state.rules);
        // 同じ family は同じ work item の key になるため、1つの run に入れない
        if (!families.insert(plan.family_id).second) {
            throw std::invalid_argument(
                "checkpoint を使う run では、同じ family の局面を入力に含められません");
        }
        const std::vector<Position> legal_moves =
            rules::legal_moves(board, side);
        plan.legal_count = legal_moves.size();
        if (budget.teacher_plan) {
            // 計画が有効な時は、候補モードと予算の判定を計画で決める（runner と同じ式）（#205）
            const RelabelPlan teacher = plan_for_position(
                budget,
                *budget.teacher_plan,
                input,
                legal_moves.size(),
                engines.size(),
                relabel_parameters,
                sampler_seed);
            plan.teacher_plan_json = relabel_plan_to_json(teacher);
            plan.suppressed =
                teacher.status == RelabelPlanStatus::OverBudget;
            plan.full_mode =
                teacher.mode == RelabelPlanMode::FullLegal;
        } else {
            plan.full_mode =
                uses_full_candidates(budget, plan.legal_count);
        }
        const auto analysis =
            analyze_relabel_position(input.position.state);
        plan.exact_candidate = exact_candidate_for(
            budget,
            relabel_parameters,
            input.position.state.board_size,
            analysis.empty_count);
        if (plan.suppressed) {
            // 予算超過の局面は実行しないため、work item を作らない（runner が理由を残して飛ばす）
            plan.full_mode = false;
            plan.exact_candidate = false;
            continue;
        }

        for (const auto& manifest : manifests) {
            WorkItem item{
                plan.family_id,
                manifest.id,
                WorkKind::Engine,
            };
            plan.engine_keys.push_back(work_item_key(item));
            planned.push_back(std::move(item));
        }
        if (plan.exact_candidate) {
            WorkItem item{
                plan.family_id,
                kExactWorkEngineId,
                WorkKind::Exact,
            };
            plan.exact_key = work_item_key(item);
            planned.push_back(std::move(item));
        }
    }

    const std::string base_run_id =
        relabel_run_fingerprint(
            inputs,
            selected_indices,
            plans,
            manifests,
            engines,
            relabel_parameters,
            budget,
            sampler_seed);
    ResolvedCheckpoint resolved =
        resolve_checkpoint(
            options.checkpoint_path,
            base_run_id);
    const ResumePlan resume = plan_resume(
        resolved.checkpoint,
        resolved.checkpoint.run_id,
        planned);

    ResumableRun run;
    run.path = options.checkpoint_path;
    run.run_id = resolved.checkpoint.run_id;
    run.checkpoint = std::move(resolved.checkpoint);
    for (const auto& done : run.checkpoint.completed) {
        run.saved_results[work_item_key(done.item)] = done.result_json;
    }
    run.position_limits = options.position_limits;
    run.run_limits = options.run_limits;
    run.run_usage = resume.carried_usage;

    std::set<std::string> skipped_keys;
    for (const auto& item : resume.skipped) {
        skipped_keys.insert(work_item_key(item));
    }
    for (const auto& item : resume.pending) {
        run.pending_keys.insert(work_item_key(item));
    }

    // 局面単位の消費量は、完了済みの分を同じ family から再計算する
    run.position_usage.assign(plans.size(), BudgetUsage{});
    std::size_t carried_full_legal = 0;
    for (std::size_t k = 0; k < plans.size(); ++k) {
        SelectionPlan& plan = plans[k];
        for (const auto& done : run.checkpoint.completed) {
            if (done.item.family_id == plan.family_id) {
                run.position_usage[k] = charge_work_item(
                    run.position_usage[k],
                    done.item,
                    done.usage);
            }
        }
        const auto contains =
            [](const std::set<std::string>& keys,
               const std::vector<std::string>& list,
               const std::string& exact) {
                for (const auto& key : list) {
                    if (keys.count(key) != 0) return true;
                }
                return !exact.empty() &&
                    keys.count(exact) != 0;
            };
        plan.has_skipped = contains(
            skipped_keys,
            plan.engine_keys,
            plan.exact_key);
        plan.has_pending = contains(
            run.pending_keys,
            plan.engine_keys,
            plan.exact_key);
        // 完了済みの局面は前の run で full-legal を使用済みとして数える（二重計上しない）
        if (plan.full_mode && plan.has_skipped) {
            ++carried_full_legal;
        }
    }
    run.run_usage.full_legal_uses = carried_full_legal;

    batch.checkpoint_status = resolved.status;
    batch.checkpoint_run_id = run.run_id;
    batch.checkpoint_rejection = resolved.rejection;
    batch.skipped_work_items = resume.skipped.size();
    return run;
}

/*
{
  "責務": {
    "is_pending": "work item が今回の run で実行すべき（未完了の）ものかを判定する"
  },
  "引数": {
    "run": "この run の実行状態",
    "key": "判定する work item の key"
  },
  "戻り値": {
    "bool": "pending の集合に含まれれば true"
  },
  "副作用": "なし"
}
*/
bool is_pending(
    const ResumableRun& run,
    const std::string& key) {
    return run.pending_keys.count(key) != 0;
}

// 上限を確かめる。run 全体の超過を先に見て、次に局面単位を見る
/*
{
  "責務": {
    "decide_stop": "現在の消費量で続行してよいかを、run 全体と局面単位の上限から判定する"
  },
  "処理": [
    "run 全体の消費量を上限と比べ、超えていれば Run を返す",
    "次に、選ばれた局面の消費量を局面単位の上限と比べ、超えていれば Position を返す"
  ],
  "引数": {
    "run": "この run の実行状態",
    "selection_index": "局面の番号（選択順）"
  },
  "戻り値": {
    "StopDecision": "打ち切りの範囲と超過した上限。超えていなければ scope は None"
  },
  "副作用": "なし"
}
*/
StopDecision decide_stop(
    const ResumableRun& run,
    std::size_t selection_index) {
    const BudgetVerdict run_verdict = check_budget_usage(
        run.run_limits,
        run.run_usage);
    if (run_verdict != BudgetVerdict::Allowed) {
        return {StopScope::Run, run_verdict};
    }
    const BudgetVerdict position_verdict =
        check_budget_usage(
            run.position_limits,
            run.position_usage[selection_index]);
    if (position_verdict != BudgetVerdict::Allowed) {
        return {StopScope::Position, position_verdict};
    }
    return {};
}

// 完了した1件の消費量を加え（charge）、checkpoint に記録し、ファイルへ書き出す
/*
{
  "責務": {
    "record_completed_work": "完了した1件の消費量を加え、checkpoint に記録し、ファイルへ書き出す"
  },
  "処理": [
    "run 全体の消費量と局面の消費量に charge_work_item で加える",
    "checkpoint に record_completed_work_item で記録する",
    "write_relabel_checkpoint_file で一時ファイル経由で書き出す"
  ],
  "引数": {
    "run": "この run の実行状態（更新する）",
    "selection_index": "局面の番号（選択順）",
    "item": "完了した work item",
    "usage": "その消費量"
  },
  "副作用": "checkpoint ファイルを置き換える",
  "エラー": {
    "std::invalid_argument": "記録できない（重複・run_id の不一致）時",
    "std::runtime_error": "ファイルへ書けない時"
  }
}
*/
void record_completed_work(
    ResumableRun& run,
    std::size_t selection_index,
    const WorkItem& item,
    const WorkItemUsage& usage,
    const std::string& result_json) {
    run.run_usage =
        charge_work_item(run.run_usage, item, usage);
    run.position_usage[selection_index] =
        charge_work_item(
            run.position_usage[selection_index],
            item,
            usage);
    run.checkpoint = record_completed_work_item(
        run.checkpoint,
        run.run_id,
        item,
        usage,
        result_json);
    run.saved_results[work_item_key(item)] = result_json;
    write_relabel_checkpoint_file(
        run.path,
        run.checkpoint);
}

void validate_relabel_input(
    const RelabelInput& input) {
    if (input.position.game_id.empty()) {
        throw std::invalid_argument(
            "relabel position requires game_id");
    }
    if (input.position.state.board_size !=
        input.confidence.board_size) {
        throw std::invalid_argument(
            "relabel confidence board_size mismatch");
    }
    if (input.position.game_id !=
        input.confidence.game_id ||
        input.position.ply !=
            input.confidence.ply) {
        throw std::invalid_argument(
            "relabel confidence sample must match game_id + ply");
    }
}

}  // namespace

/*
{
  "責務": { "check_relabel_input": "1件の relabel 入力が有効かを検査する（公開。CLI が入力を1件ずつ読む時に使う）（#209）" },
  "引数": { "input": "検査する入力" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "入力が不正な時は std::invalid_argument（validate_relabel_input と同じ）"
}
*/
void check_relabel_input(const RelabelInput& input) {
    validate_relabel_input(input);
}


RelabelPosition make_relabel_position(
    const BoardStateRecord& state,
    RelabelOriginalLabel original_label,
    std::string source_dataset_id) {
    RelabelPosition position;
    position.game_id = state.game_id;
    position.ply = state.ply;
    position.state = state.state;
    position.original_label =
        std::move(original_label);
    position.source_dataset_id =
        std::move(source_dataset_id);
    return position;
}

std::vector<RelabelBoardParameters>
default_relabel_board_parameters() {
    return {
        RelabelBoardParameters{6, 12},
        RelabelBoardParameters{8, 14},
        RelabelBoardParameters{10, 10},
    };
}

RelabelBoardAnalysis analyze_relabel_position(
    const CoreState& state) {
    const Board board =
        board_from_core_state(state);
    const Player self =
        state.side_to_move;
    const Player other =
        opponent(self);

    RelabelBoardAnalysis analysis;
    analysis.legal_move_count =
        rules::legal_moves(board, self).size();
    analysis.opponent_legal_move_count =
        rules::legal_moves(board, other).size();
    analysis.potential_mobility_self =
        potential_mobility(board, self);
    analysis.potential_mobility_opponent =
        potential_mobility(board, other);
    analysis.frontier_self =
        frontier_count(board, self);
    analysis.frontier_opponent =
        frontier_count(board, other);
    analysis.stable_corner_self =
        stable_corner_edge_estimate(
            board,
            self);
    analysis.stable_corner_opponent =
        stable_corner_edge_estimate(
            board,
            other);
    analysis.empty_count =
        board.count(Cell::Empty);
    analysis.mobility_difference =
        static_cast<int>(analysis.legal_move_count) -
        static_cast<int>(
            analysis.opponent_legal_move_count);
    analysis.potential_mobility_difference =
        static_cast<int>(
            analysis.potential_mobility_self) -
        static_cast<int>(
            analysis.potential_mobility_opponent);
    analysis.frontier_difference =
        static_cast<int>(analysis.frontier_self) -
        static_cast<int>(
            analysis.frontier_opponent);
    analysis.stable_corner_difference =
        static_cast<int>(
            analysis.stable_corner_self) -
        static_cast<int>(
            analysis.stable_corner_opponent);
    analysis.corner_availability_difference =
        static_cast<int>(
            legal_corner_count(board, self)) -
        static_cast<int>(
            legal_corner_count(board, other));
    analysis.parity =
        analysis.empty_count % 2 == 0 ? 1 : -1;
    return analysis;
}

/*
{
  "責務": {
    "relabel_positions": "選ばれた局面を教師に変換する。checkpoint が無効なら従来どおり、有効なら pending の work item だけを実行して記録する"
  },
  "処理": [
    "engine の metadata（rating・RD・manifest_path）を、読み込みや計画の前に検査する（#57）",
    "選択と manifest の読み込みを行う",
    "checkpoint が有効なら計画と再開の状態を準備する",
    "局面ごとに full-legal の上限を確かめてから、エンジン・exact を work item 単位で実行する",
    "各 work item は、実行前に上限を確かめ、実行後に消費を加えて記録し、再び上限を確かめる",
    "上限を超えたら、局面の残りか run 全体を止め、理由を batch に残す"
  ],
  "引数": {
    "inputs": "入力局面",
    "engines": "エンジンの指定",
    "confidence_calculator": "信頼度の計算器",
    "confidence_parameters": "信頼度の盤面パラメータ",
    "relabel_parameters": "盤面サイズごとの閾値",
    "budget": "上限と候補モード・checkpoint の設定",
    "sampler_seed": "選択の seed"
  },
  "戻り値": {
    "RelabelBatchResult": "記録・上限の結果と checkpoint の状態"
  },
  "エラー": {
    "std::invalid_argument": "入力・予算が不正な時、または checkpoint が別の run のものな時"
  },
  "副作用": "checkpoint が有効な時は checkpoint ファイルを書き換える"
}
*/
std::vector<Position> exact_optimal_moves(
    const RelabelExactResult& exact) {
    std::vector<Position> moves;
    if (!exact.completed) {
        return moves;
    }
    std::optional<double> best;
    for (const RelabelCandidateEvaluation& candidate : exact.candidates) {
        const std::optional<double> value = score_number(candidate.value);
        if (value && (!best || *value > *best)) {
            best = value;
        }
    }
    if (!best) {
        return moves;
    }
    for (const RelabelCandidateEvaluation& candidate : exact.candidates) {
        const std::optional<double> value = score_number(candidate.value);
        if (value && *value == *best) {
            moves.push_back(candidate.move);
        }
    }
    return moves;
}

std::optional<std::string> exact_mismatch_reason(
    const RelabelEngineResult& engine,
    const RelabelExactResult& exact,
    const std::vector<Position>& legal_moves) {
    // 完全読みが無い、または手が無い局面では比べる相手が無い
    if (!exact.completed || legal_moves.empty()) {
        return std::nullopt;
    }
    if (!engine.selected_move_legal) {
        return std::string("illegal_move");
    }
    std::optional<double> best;
    std::optional<double> chosen;
    for (const RelabelCandidateEvaluation& candidate : exact.candidates) {
        const std::optional<double> value = score_number(candidate.value);
        if (!value) {
            continue;
        }
        if (!best || *value > *best) {
            best = value;
        }
        if (candidate.move == engine.selected_move) {
            chosen = value;
        }
    }
    if (!chosen || !best) {
        return std::string("unknown_move");
    }
    if (*chosen < *best) {
        return "not_optimal:exact=" +
            std::to_string(static_cast<long long>(*chosen)) +
            ";best=" +
            std::to_string(static_cast<long long>(*best));
    }
    return std::nullopt;
}

RelabelBatchResult relabel_positions(
    const std::vector<RelabelInput>& inputs,
    const std::vector<RelabelEngineSpec>& engines,
    const IConfidenceCalculator& confidence_calculator,
    const std::vector<ConfidenceBoardParameters>&
        confidence_parameters,
    const std::vector<RelabelBoardParameters>&
        relabel_parameters,
    const RelabelBudget& budget,
    std::uint64_t sampler_seed) {
    // API を直接呼んでも、非有限の rating や不正な RD は計画・読み込み・実行の前に拒否する（#57）。上限 0 の早期 return より前に行う
    for (const auto& engine : engines) {
        validate_relabel_engine_spec(engine);
    }
    if (budget.max_positions == 0) return {};
    if (engines.empty() &&
        !budget.enable_exact_endgame) {
        throw std::invalid_argument(
            "relabeling requires engines or exact solver");
    }
    if (budget.candidate_mode ==
            RelabelCandidateMode::TopK &&
        budget.top_k == 0) {
        throw std::invalid_argument(
            "TopK relabel mode requires top_k > 0");
    }
    if (budget.candidate_mode ==
            RelabelCandidateMode::Coverage &&
        budget.coverage_budget.max_candidates == 0) {
        throw std::invalid_argument(
            "Coverage relabel mode requires max_candidates > 0");
    }
    for (const auto& input : inputs) {
        validate_relabel_input(input);
    }

    // 同じ (game_id, ply) の2件目以降は再評価に入れず、理由を残す（#208）
    std::vector<RelabelSuppressedInput> suppressed_inputs;
    std::vector<std::size_t> unique_indices;
    unique_indices.reserve(inputs.size());
    {
        std::set<std::pair<std::string, std::size_t>> seen_positions;
        for (std::size_t i = 0; i < inputs.size(); ++i) {
            const RelabelPosition& position =
                inputs[i].position;
            if (seen_positions.insert(
                    {position.game_id, position.ply})
                    .second) {
                unique_indices.push_back(i);
                continue;
            }
            suppressed_inputs.push_back(
                RelabelSuppressedInput{
                    i,
                    position.game_id,
                    position.ply,
                    "duplicate_game_ply",
                });
        }
    }

    // 再評価の選択は plan_reanalysis_queue（priority・random audit・quota・source 飢餓防止）で行う（#208）
    // 来歴に使う source が無い入力は、まとめて既定の source として扱う
    constexpr std::string_view kUnspecifiedSource =
        "unspecified";
    std::vector<ReanalysisInput> reanalysis_inputs;
    reanalysis_inputs.reserve(unique_indices.size());
    for (const std::size_t index : unique_indices) {
        const RelabelInput& input = inputs[index];
        ReanalysisInput item;
        item.source_id =
            input.position.source_dataset_id.empty()
                ? std::string(kUnspecifiedSource)
                : input.position.source_dataset_id;
        item.sample = input.confidence;
        item.compute_cost = 1.0;
        reanalysis_inputs.push_back(std::move(item));
    }
    ReanalysisBudget reanalysis_budget;
    reanalysis_budget.max_samples =
        std::min(
            budget.max_positions,
            unique_indices.size());
    reanalysis_budget.quota = budget.reanalysis_quota;
    const ReanalysisPlan reanalysis_plan =
        plan_reanalysis_queue(
            reanalysis_inputs,
            confidence_calculator,
            confidence_parameters,
            budget.reanalysis_policy,
            reanalysis_budget,
            sampler_seed);
    const std::string reanalysis_plan_json =
        reanalysis_plan_to_json(reanalysis_plan);

    std::vector<ReanalysisSelection> selections;
    selections.reserve(reanalysis_plan.items.size());
    for (const ReanalysisPlanItem& item :
         reanalysis_plan.items) {
        ReanalysisSelection selection;
        // 計画の番号は unique_indices の位置なので、入力の番号へ戻す
        selection.sample_index =
            unique_indices[item.input_index];
        selection.estimate = item.estimate;
        selection.random_audit =
            item.stage == ReanalysisStage::kRandomAudit;
        selections.push_back(selection);
    }

    // 選ばれた局面だけを取り出す。選択の番号は取り出した後の位置に直し、元の入力の番号は run_id の指紋用に残す
    std::vector<RelabelInput> selected_inputs;
    std::vector<std::size_t> input_ordinals;
    std::vector<ReanalysisSelection> selected_selections;
    selected_inputs.reserve(selections.size());
    input_ordinals.reserve(selections.size());
    selected_selections.reserve(selections.size());
    for (std::size_t k = 0; k < selections.size(); ++k) {
        ReanalysisSelection selection = selections[k];
        input_ordinals.push_back(selection.sample_index);
        selected_inputs.push_back(inputs[selection.sample_index]);
        selection.sample_index = k;
        selected_selections.push_back(selection);
    }
    return relabel_selected_positions(
        selected_inputs,
        input_ordinals,
        selected_selections,
        std::move(suppressed_inputs),
        reanalysis_plan_json,
        confidence_calculator.id(),
        engines,
        relabel_parameters,
        budget,
        sampler_seed);
}

/*
{
  "責務": { "relabel_selected_positions": "選ばれた局面を教師に変換する。選択は済んでいる前提で、checkpoint・engine・exact の実行と記録だけを行う（#209 bounded memory）" },
  "処理": [
    "engine の設定・manifest を検査して読み込む",
    "checkpoint が有効なら、選ばれた局面の計画と再開の状態を準備する",
    "選択の順に、完了済みの work item は保存済みの結果を戻し、残りを実行して記録する"
  ],
  "引数": {
    "selected_inputs": "選ばれた局面（選択順）。全入力は持たない",
    "input_ordinals": "選ばれた局面の入力全体での番号（選択順）。checkpoint の run_id の指紋に使う",
    "selections": "選択。sample_index は selected_inputs の位置",
    "suppressed_inputs": "選択の前に除外した入力（理由つき）",
    "reanalysis_plan_json": "再評価計画の provenance（記録の batch に残す）",
    "calculator_id": "推定に使った calculator の識別子（provenance に残す）",
    "engines": "engine の指定",
    "relabel_parameters": "盤面size別の閾値",
    "budget": "上限・候補モード・checkpoint の設定",
    "sampler_seed": "選択と候補の seed"
  },
  "戻り値": { "RelabelBatchResult": "記録・上限の結果と checkpoint の状態" },
  "エラー": { "std::invalid_argument": "engine の指定・予算が不正な時、または checkpoint が別の run のものな時" },
  "副作用": "checkpoint が有効な時は checkpoint ファイルを書き換える",
  "補足": ["入力全体を持たないため、メモリは選ばれた局面の数で決まる（局面数に比例しない）"]
}
*/
RelabelBatchResult relabel_selected_positions(
    const std::vector<RelabelInput>& selected_inputs,
    const std::vector<std::size_t>& input_ordinals,
    const std::vector<ReanalysisSelection>& selections,
    std::vector<RelabelSuppressedInput> suppressed_inputs,
    const std::string& reanalysis_plan_json,
    const std::string& calculator_id,
    const std::vector<RelabelEngineSpec>& engines,
    const std::vector<RelabelBoardParameters>& relabel_parameters,
    const RelabelBudget& budget,
    std::uint64_t sampler_seed) {
    if (engines.empty() &&
        !budget.enable_exact_endgame) {
        throw std::invalid_argument(
            "relabeling requires engines or exact solver");
    }
    if (budget.candidate_mode ==
            RelabelCandidateMode::TopK &&
        budget.top_k == 0) {
        throw std::invalid_argument(
            "TopK relabel mode requires top_k > 0");
    }
    if (budget.candidate_mode ==
            RelabelCandidateMode::Coverage &&
        budget.coverage_budget.max_candidates == 0) {
        throw std::invalid_argument(
            "Coverage relabel mode requires max_candidates > 0");
    }
    // 計画を使う時は engine が必要である。checkpoint とは併用できる（指紋に計画の内容を入れる・#205）
    if (budget.teacher_plan) {
        if (engines.empty()) {
            throw std::invalid_argument(
                "teacher_plan requires at least one engine");
        }
    }
    for (const auto& input : selected_inputs) {
        validate_relabel_input(input);
    }
    // 計測の繰り返し回数は 1 以上が必要である（#204）
    if (budget.benchmark_engines && budget.benchmark_repetitions == 0) {
        throw std::invalid_argument("benchmark_repetitions must be at least 1");
    }
    // engine の metadata を読み込みの前に検査する（#204）
    for (const auto& engine : engines) {
        validate_relabel_engine_spec(engine);
    }

    std::vector<AIPackageManifest> manifests;
    manifests.reserve(engines.size());
    for (const auto& engine : engines) {
        manifests.push_back(
            load_ai_manifest(
                engine.manifest_path));
    }

    // 同じ manifest（id と version が同じ）は1つの package として読み、run 中は再利用する（#204）
    std::vector<std::string> engine_keys;
    engine_keys.reserve(manifests.size());
    std::map<std::string, std::size_t> manifest_index_by_key;
    for (std::size_t i = 0; i < manifests.size(); ++i) {
        std::string key = manifests[i].id + "@" + manifests[i].version;
        manifest_index_by_key.emplace(key, i);
        engine_keys.push_back(std::move(key));
    }
    EngineAdapterPool<LoadedAIPackage> engine_pool(
        [&manifests, &manifest_index_by_key](const std::string& key) {
            return load_ai_package(manifests[manifest_index_by_key.at(key)]);
        });
    // 失敗した engine は局面ごとに何度も報告しない。報告済みの key を覚える
    std::set<std::string> reported_engine_failures;

    RelabelBatchResult batch;
    batch.selected_positions =
        selections.size();
    batch.suppressed_inputs =
        std::move(suppressed_inputs);
    batch.reanalysis_plan_json =
        reanalysis_plan_json;
    batch.records.reserve(
        selections.size());

    // 計測（#204）。有効な時は、最初の入力の局面を probe として engine ごとに読み込みと評価の時間を測る。
    // 計測の評価は記録に使わず、結果（record）には入らない
    if (budget.benchmark_engines && !selected_inputs.empty()) {
        const RelabelInput& probe_input = selected_inputs.front();
        Board probe_board = board_from_core_state(probe_input.position.state);
        const AIInput probe_ai_input{
            &probe_board,
            probe_input.position.state.side_to_move,
            probe_input.position.state.time,
            probe_input.position.state.rules,
        };
        for (std::size_t engine_index = 0; engine_index < engine_keys.size(); ++engine_index) {
            const std::string engine_id = manifests[engine_index].id;
            const EngineBenchmarkReport one = benchmark_engine_pool<LoadedAIPackage>(
                engine_pool,
                {engine_keys[engine_index]},
                budget.benchmark_repetitions,
                [&](LoadedAIPackage& package) {
                    const auto engine = package.create_match_instance(MatchAIContext{"", engine_id, 1});
                    (void)inspect_ai(AIPackage{engine.get()}, probe_ai_input);
                });
            batch.engine_benchmark.samples.insert(
                batch.engine_benchmark.samples.end(), one.samples.begin(), one.samples.end());
        }
    }

    // checkpoint が無効（既定）の時は従来どおり動く。有効な時だけ計画と上限確認を行う
    const bool checkpoint_enabled =
        !budget.checkpoint.checkpoint_path.empty();
    std::vector<SelectionPlan> plans;
    ResumableRun resumable;
    if (checkpoint_enabled) {
        std::vector<std::size_t> selected_indices;
        selected_indices.reserve(selections.size());
        for (const auto& selection : selections) {
            selected_indices.push_back(
                input_ordinals[selection.sample_index]);
        }
        resumable = prepare_resumable_run(
            budget,
            selected_inputs,
            selected_indices,
            manifests,
            engines,
            relabel_parameters,
            sampler_seed,
            plans,
            batch);
        batch.work_usage = resumable.run_usage;
    }

    const auto start =
        std::chrono::steady_clock::now();
    const auto deadline =
        start +
        std::chrono::milliseconds(
            budget.max_elapsed_ms);

    for (std::size_t sel_index = 0;
         sel_index < selections.size();
         ++sel_index) {
        const auto& selection = selections[sel_index];
        if (std::chrono::steady_clock::now() >= deadline) {
            batch.elapsed_budget_exhausted = true;
            break;
        }
        if (checkpoint_enabled) {
            // 前の run から持ち越した消費量が既に上限を超えていれば、何も実行せず打ち切る
            const BudgetVerdict carried_verdict =
                check_budget_usage(
                    resumable.run_limits,
                    resumable.run_usage);
            if (carried_verdict != BudgetVerdict::Allowed) {
                batch.budget_stop_reason =
                    budget_verdict_name(carried_verdict);
                break;
            }
        }
        const SelectionPlan* plan =
            checkpoint_enabled ? &plans[sel_index] : nullptr;

        const RelabelInput& input =
            selected_inputs[selection.sample_index];
        Board board =
            board_from_core_state(
                input.position.state);
        const auto legal_moves =
            rules::legal_moves(
                board,
                input.position.state.side_to_move);

        ++batch.started_positions;
        RelabelRecord record;
        record.game_id =
            input.position.game_id;
        record.ply =
            input.position.ply;
        record.board_size =
            input.position.state.board_size;
        record.side_to_move =
            input.position.state.side_to_move;
        record.source_dataset_id =
            input.position.source_dataset_id;
        record.before =
            input.position.original_label;
        record.confidence_before =
            selection.estimate;
        record.board_analysis =
            analyze_relabel_position(
                input.position.state);
        record.legal_moves =
            legal_moves;
        record.provenance.push_back(
            "confidence_calculator=" +
            calculator_id);
        if (selection.random_audit) {
            record.provenance.push_back(
                "selection=random_high_confidence_audit");
        } else {
            record.provenance.push_back(
                "selection=priority");
        }

        // 計画が有効な時は、局面ごとの候補モードと予算の判定を計画で決める（#205）
        const auto position_started =
            std::chrono::steady_clock::now();
        const std::uint64_t engine_calls_before =
            batch.engine_calls;
        // 今回実行した分の nodes（完了済みの復元分は含めない。二重計上を防ぐため）（#205）
        std::uint64_t position_executed_nodes = 0;
        std::uint64_t position_executed_exact_nodes = 0;
        RelabelCandidateMode position_mode =
            budget.candidate_mode;
        std::size_t position_top_k = budget.top_k;
        CandidateCoverageBudget position_coverage =
            budget.coverage_budget;
        std::optional<RelabelPlan> position_plan;
        if (budget.teacher_plan) {
            // 計画は checkpoint の準備と同じ式で作る（指紋と実行の計画を一致させるため）（#205）
            const RelabelPlan plan = plan_for_position(
                budget,
                *budget.teacher_plan,
                input,
                legal_moves.size(),
                engines.size(),
                relabel_parameters,
                sampler_seed);
            if (plan.status == RelabelPlanStatus::OverBudget) {
                // 上限を超える局面は実行しない。抑止の理由は入力の番号つきで残す
                batch.suppressed_inputs.push_back(
                    RelabelSuppressedInput{
                        input_ordinals[sel_index],
                        record.game_id,
                        record.ply,
                        "over_budget:" + plan.overrun,
                    });
                continue;
            }
            // 計画の候補モードを、既存の候補選択の設定へ写す
            switch (plan.mode) {
                case RelabelPlanMode::FullLegal:
                    position_mode = RelabelCandidateMode::AllLegal;
                    break;
                case RelabelPlanMode::TopK:
                    position_mode = RelabelCandidateMode::TopK;
                    break;
                default:
                    // 負例を含む候補は coverage の選択に任せ、候補数は計画の見込みに合わせる。
                    // 上位の数と負例の数は計画の値を固定して使う（割合では決めない）（#205）
                    position_mode = RelabelCandidateMode::Coverage;
                    position_coverage.max_candidates = plan.candidate_count;
                    position_coverage.top_k = budget.top_k;
                    position_coverage.negative_count = budget.teacher_plan->negative_count;
                    break;
            }
            record.provenance.push_back(
                "teacher_plan=" + relabel_plan_to_json(plan));
            position_plan = plan;
        }

        bool stop_run = false;
        bool stop_position = false;
        std::string position_stop_reason;
        const auto apply_stop =
            [&](const StopDecision& decision) {
                if (decision.scope == StopScope::Run) {
                    stop_run = true;
                    batch.budget_stop_reason =
                        budget_verdict_name(decision.verdict);
                } else if (
                    decision.scope == StopScope::Position) {
                    stop_position = true;
                    position_stop_reason =
                        budget_verdict_name(decision.verdict);
                }
            };

        if (checkpoint_enabled &&
            plan->full_mode &&
            plan->has_pending &&
            !plan->has_skipped) {
            // full-legal は局面単位で一度だけ確かめる。超過時は別の候補モードへ落とさず打ち切る
            const BudgetVerdict admission =
                check_full_legal_admission(
                    resumable.position_limits,
                    resumable.run_limits,
                    resumable.run_usage,
                    plan->legal_count);
            if (admission != BudgetVerdict::Allowed) {
                batch.budget_stop_reason =
                    budget_verdict_name(admission);
                break;
            }
            ++resumable.run_usage.full_legal_uses;
        }

        bool executed_now = false;
        for (std::size_t engine_index = 0;
             engine_index < engines.size();
             ++engine_index) {
            // 完了済みの work item は再実行せず、消費量も加えない。保存済みの結果を記録へ戻す（#209）
            if (checkpoint_enabled &&
                !is_pending(
                    resumable,
                    plan->engine_keys[engine_index])) {
                const auto saved =
                    resumable.saved_results.find(
                        plan->engine_keys[engine_index]);
                if (saved == resumable.saved_results.end()) {
                    throw std::runtime_error(
                        "checkpoint に完了済み engine の結果がありません: " +
                        plan->engine_keys[engine_index]);
                }
                RelabelEngineResult restored =
                    engine_result_from_checkpoint_json(
                        saved->second);
                record.provenance.push_back(
                    provenance_engine(restored));
                record.engines.push_back(
                    std::move(restored));
                continue;
            }
            if (batch.engine_calls >=
                budget.max_engine_calls) {
                batch.engine_budget_exhausted = true;
                break;
            }
            if (std::chrono::steady_clock::now() >=
                deadline) {
                batch.elapsed_budget_exhausted = true;
                break;
            }

            if (checkpoint_enabled) {
                // 実行前に上限を確かめる。超過していれば、この work item は実行しない
                const StopDecision decision =
                    decide_stop(resumable, sel_index);
                if (decision.scope != StopScope::None) {
                    apply_stop(decision);
                    break;
                }
            }

            const auto& spec =
                engines[engine_index];
            const auto& manifest =
                manifests[engine_index];
            const std::uint64_t seed =
                relabel_engine_seed(
                    spec,
                    input.position,
                    engine_index);

            // package は run 中に1回だけ読み、以後は pool から再利用する（#204）。
            // 評価は batch_evaluate の hook を通す。この局面は1件だけを渡し、結果は同じ順で1件返る。
            // 読み込みに失敗した engine はこの局面では使わず、他の engine を続ける
            // 元の局面が持つ規則の識別子をそのまま AI 入力へ渡す
            const AIInput ai_input{
                &board,
                input.position.state.side_to_move,
                input.position.state.time,
                input.position.state.rules,
            };
            std::string pool_error;
            const auto engine_start =
                std::chrono::steady_clock::now();
            const std::vector<AIInspection> inspections =
                batch_evaluate<AIInspection, LoadedAIPackage, AIInput>(
                    engine_pool,
                    engine_keys[engine_index],
                    std::vector<AIInput>{ai_input},
                    [&manifest, seed](LoadedAIPackage& package, const std::vector<AIInput>& inputs) {
                        std::vector<AIInspection> results;
                        results.reserve(inputs.size());
                        for (const AIInput& one : inputs) {
                            // 1 局面 1 推論の単位で実体を作る。前の局面の状態を持ち越さない（#444）
                            const auto engine =
                                package.create_match_instance(
                                    MatchAIContext{"", manifest.id, seed});
                            results.push_back(
                                inspect_ai(
                                    AIPackage{engine.get()},
                                    one));
                        }
                        return results;
                    },
                    pool_error);
            if (inspections.empty()) {
                if (reported_engine_failures.insert(engine_keys[engine_index]).second) {
                    batch.engine_failures.push_back(
                        RelabelEngineFailure{manifest.id, manifest.version, pool_error});
                }
                continue;
            }
            const auto engine_end =
                std::chrono::steady_clock::now();
            AIInspection inspection = inspections.front();
            ++batch.engine_calls;

            RelabelEngineResult engine_result;
            engine_result.model_id =
                manifest.id;
            engine_result.model_version =
                manifest.version;
            engine_result.rating =
                spec.rating;
            engine_result.rating_deviation =
                spec.rating_deviation;
            engine_result.search_config =
                spec.search_config;
            engine_result.seed =
                seed;
            // 手を指さなかった判断（パス・失敗など）は手を持たず、合法とも数えない
            const auto selected_move =
                ai_output_selected_move(
                    inspection.output);
            engine_result.selected_move =
                selected_move.value_or(Position{});
            engine_result.selected_move_legal =
                selected_move.has_value() &&
                is_legal_position(
                    *selected_move,
                    legal_moves);
            engine_result.metrics =
                inspection.output.metrics;
            // 経過時間は Runtime が測る。AI の報告した search_effort とは混ぜない（#451）
            engine_result.metrics.elapsed_ms =
                std::chrono::duration<double, std::milli>(
                    engine_end -
                    engine_start).count();
            // 消費量は nodes（AI が報告した場合のみ）と Runtime が測った経過時間
            position_executed_nodes += engine_result.metrics.nodes.value_or(0);
            const WorkItemUsage engine_usage{
                engine_result.metrics.nodes.value_or(0),
                to_whole_ms(
                    engine_result.metrics.elapsed_ms
                        .value_or(0.0)),
            };
            const CoverageSelectionContext
                coverage_context{
                    &board,
                    input.position.state.side_to_move,
                    input.position.original_label.selected_move,
                    input.position.game_id,
                    static_cast<std::uint64_t>(
                        input.position.ply),
                    sampler_seed,
                    position_coverage,
                };
            std::optional<std::string>
                coverage_json;
            engine_result.candidates =
                filter_engine_candidates(
                    inspection,
                    legal_moves,
                    position_mode,
                    position_top_k,
                    coverage_context,
                    coverage_json);
            engine_result.diagnostics =
                std::move(
                    inspection.diagnostics);
            if (coverage_json) {
                // 候補 coverage の決定と理由は診断として残す（RelabelRecord の形式は変えない）
                engine_result.diagnostics.push_back(
                    AIDiagnostic{
                        "candidate_coverage",
                        *coverage_json,
                    });
            }

            // 結果の JSON は記録へ移す前に作る（移した後は空になる）
            const std::string engine_json =
                checkpoint_enabled
                    ? engine_result_to_checkpoint_json(
                          engine_result)
                    : std::string();
            record.provenance.push_back(
                provenance_engine(
                    engine_result));
            record.engines.push_back(
                std::move(
                    engine_result));
            executed_now = true;
            if (checkpoint_enabled) {
                // 消費を加えてから記録し、その後で上限を確かめる
                const WorkItem item{
                    plan->family_id,
                    manifests[engine_index].id,
                    WorkKind::Engine,
                };
                record_completed_work(
                    resumable,
                    sel_index,
                    item,
                    engine_usage,
                    engine_json);
                ++batch.completed_work_items;
                const StopDecision decision =
                    decide_stop(resumable, sel_index);
                if (decision.scope != StopScope::None) {
                    apply_stop(decision);
                    break;
                }
            }
        }

        record.disagreement =
            compute_disagreement(
                record.engines);

        const auto& board_parameters =
            find_relabel_parameters(
                relabel_parameters,
                record.board_size);
        const bool exact_candidate =
            budget.enable_exact_endgame &&
            record.board_analysis.empty_count <=
                board_parameters
                    .exact_endgame_empty_threshold;

        // 完了済みの exact は保存済みの結果を記録へ戻す（再実行しない）
        if (checkpoint_enabled &&
            !plan->exact_key.empty()) {
            const auto saved =
                resumable.saved_results.find(
                    plan->exact_key);
            if (saved != resumable.saved_results.end()) {
                record.exact =
                    exact_result_from_checkpoint_json(
                        saved->second);
                if (record.exact.attempted) {
                    record.provenance.push_back(
                        record.exact.completed
                            ? "exact_endgame=completed"
                            : "exact_endgame=incomplete");
                    // 復元した結果にも、今回の run の solver の版と設定を残す（#207）
                    record.provenance.push_back(exact_solver_provenance(
                        record.board_size,
                        board_parameters.exact_endgame_empty_threshold,
                        budget.max_exact_nodes));
                } else {
                    // 投入しないと決めた exact を、再開時も実行せず記録する
                    record.provenance.push_back("exact_handoff=recorded");
                }
            }
        }

        // exact の候補判定は計画と同じ式。checkpoint が有効な時は pending の exact だけを実行する
        bool exact_run =
            exact_candidate &&
            !batch.elapsed_budget_exhausted &&
            !stop_run &&
            !stop_position;
        if (checkpoint_enabled && exact_run) {
            if (!is_pending(resumable, plan->exact_key)) {
                exact_run = false;
            } else {
                const StopDecision decision =
                    decide_stop(resumable, sel_index);
                if (decision.scope != StopScope::None) {
                    apply_stop(decision);
                    exact_run = false;
                }
            }
        }

        // exact の投入判定（#207）。投入しない時は理由を provenance に残す。
        // 残りの nodes が 0 の時は従来どおり exact を試み、上限に達したことを記録する
        const std::uint64_t remaining_for_handoff =
            batch.exact_nodes >= budget.max_exact_nodes
                ? 0
                : budget.max_exact_nodes - batch.exact_nodes;
        if (exact_run && remaining_for_handoff > 0) {
            ExactHandoffInput handoff_input;
            handoff_input.board_size = record.board_size;
            handoff_input.empties = record.board_analysis.empty_count;
            handoff_input.legal_branching = legal_moves.size();
            handoff_input.odd_parity_regions =
                count_odd_empty_regions(board);
            handoff_input.remaining_nodes = remaining_for_handoff;
            // runner は置換表を共有しないため、常に温まっていない状態として見積もる
            handoff_input.tt_ready = false;
            handoff_input.empty_threshold =
                board_parameters.exact_endgame_empty_threshold;
            const ExactHandoffDecision handoff =
                decide_exact_handoff(handoff_input);
            if (!handoff.invest) {
                exact_run = false;
                record.provenance.push_back(
                    "exact_handoff=" + handoff.reason);
                if (checkpoint_enabled) {
                    // 投入しない exact は実行しない結果として完了させ、再開時も同じ結果を戻す
                    RelabelExactResult declined;
                    declined.attempted = false;
                    record_completed_work(
                        resumable,
                        sel_index,
                        WorkItem{
                            plan->family_id,
                            kExactWorkEngineId,
                            WorkKind::Exact,
                        },
                        WorkItemUsage{0, 0},
                        exact_result_to_checkpoint_json(declined));
                    ++batch.completed_work_items;
                    executed_now = true;
                }
            }
        }

        if (exact_run) {
            executed_now = true;
            const std::uint64_t remaining_nodes =
                batch.exact_nodes >=
                        budget.max_exact_nodes
                    ? 0
                    : budget.max_exact_nodes -
                        batch.exact_nodes;
            const auto exact_start =
                std::chrono::steady_clock::now();
            record.exact =
                run_exact_relabel(
                    input.position.state,
                    legal_moves,
                    remaining_nodes,
                    deadline);
            const auto exact_end =
                std::chrono::steady_clock::now();
            batch.exact_nodes +=
                record.exact.nodes;
            position_executed_exact_nodes += record.exact.nodes;
            if (record.exact.budget_exhausted) {
                batch.exact_node_budget_exhausted =
                    batch.exact_nodes >=
                    budget.max_exact_nodes;
                if (std::chrono::steady_clock::now() >=
                    deadline) {
                    batch.elapsed_budget_exhausted =
                        true;
                }
            }
            if (record.exact.attempted) {
                record.provenance.push_back(
                    record.exact.completed
                        ? "exact_endgame=completed"
                        : "exact_endgame=incomplete");
                record.provenance.push_back(exact_solver_provenance(
                    record.board_size,
                    board_parameters.exact_endgame_empty_threshold,
                    budget.max_exact_nodes));
            }
            if (checkpoint_enabled) {
                if (record.exact.budget_exhausted) {
                    // 途中で止まった exact は完了として記録しない（再開時にやり直す）
                    stop_run = true;
                    batch.budget_stop_reason =
                        "exact_budget_exhausted";
                } else {
                    const WorkItem item{
                        plan->family_id,
                        kExactWorkEngineId,
                        WorkKind::Exact,
                    };
                    record_completed_work(
                        resumable,
                        sel_index,
                        item,
                        WorkItemUsage{
                            record.exact.nodes,
                            to_whole_ms(
                                std::chrono::duration<
                                    double,
                                    std::milli>(
                                    exact_end -
                                    exact_start)
                                    .count()),
                        },
                        exact_result_to_checkpoint_json(
                            record.exact));
                    ++batch.completed_work_items;
                    const StopDecision decision =
                        decide_stop(resumable, sel_index);
                    apply_stop(decision);
                }
            }
        }

        // exact と engine の食い違いを、engine ごとの診断として残す（#207）
        if (record.exact.completed) {
            for (RelabelEngineResult& engine : record.engines) {
                const std::optional<std::string> reason =
                    exact_mismatch_reason(
                        engine,
                        record.exact,
                        legal_moves);
                if (reason) {
                    engine.diagnostics.push_back(
                        AIDiagnostic{"exact_mismatch", *reason});
                }
            }
        }

        // engine の結果が設定の数だけ揃った時だけ完全とみなす（予算・読み込み失敗で欠けると partial）（#51）
        record.engine_set_complete =
            record.engines.size() == engines.size();
        if (!record.engine_set_complete) {
            record.provenance.push_back("engine_set=partial");
        }
        record.after =
            derive_after_label(
                record.exact,
                record.engines,
                record.engine_set_complete);
        if (stop_position) {
            record.provenance.push_back(
                "checkpoint_budget=" +
                position_stop_reason);
        }
        // checkpoint が有効で、計画に work item があるのに今回1件も実行しなかった局面は出力しない
        // （前の run で完了済み、または上限で実行前に打ち切られた）。計画が空の局面は従来どおり出力する
        const bool has_planned_work =
            checkpoint_enabled &&
            (plan->has_skipped || plan->has_pending);
        const bool skip_record =
            has_planned_work && !executed_now;
        // 今回1件も実行しなかった局面は、見込みも実績も合計へ足さない（再開時の二重計上を防ぐ）（#205）
        if (position_plan && !skip_record) {
            // 見込みと実績を比べ、run 全体の合計へ足す（再開時は今回実行した分の実績と、その局面の見込み）（#205）
            const auto position_ended =
                std::chrono::steady_clock::now();
            batch.plan_telemetry = add_cost_telemetry(
                batch.plan_telemetry,
                compare_plan_to_actual(
                    *position_plan,
                    batch.engine_calls - engine_calls_before,
                    position_executed_nodes,
                    to_whole_ms(
                        std::chrono::duration<double, std::milli>(
                            position_ended - position_started)
                            .count()),
                    position_executed_exact_nodes));
        }
        if (!skip_record) {
            if (record.engine_set_complete) {
                ++batch.completed_positions;
            } else {
                ++batch.partial_positions;
            }
            batch.records.push_back(
                std::move(record));
        }

        if (batch.elapsed_budget_exhausted ||
            stop_run) {
            break;
        }
    }

    if (checkpoint_enabled) {
        batch.work_usage = resumable.run_usage;
    }
    const EnginePoolStats pool_stats = engine_pool.stats();
    batch.engine_package_loads = pool_stats.loads;
    batch.engine_package_reuses = pool_stats.reuses;
    return batch;
}

std::string relabel_record_to_json(
    const RelabelRecord& record) {
    std::ostringstream out;
    out << std::setprecision(17);
    out << "{\"format\":\""
        << kRelabelRecordFormat << "\""
        << ",\"game_id\":\""
        << json_escape_string(record.game_id) << "\""
        << ",\"ply\":" << record.ply
        << ",\"board_size\":" << record.board_size
        << ",\"side_to_move\":\""
        << player_name(record.side_to_move) << "\""
        << ",\"source_dataset_id\":\""
        << json_escape_string(record.source_dataset_id) << "\"";
    out << ",\"engine_set_complete\":"
        << (record.engine_set_complete ? "true" : "false");

    out << ",\"before\":{\"selected_move\":";
    write_position_or_null(
        out,
        record.before.selected_move);
    out << ",\"value\":";
    write_optional_score(out, record.before.value);
    out << ",\"source\":\""
        << json_escape_string(record.before.source) << "\"}";

    out << ",\"confidence_before\":{"
        << "\"confidence\":"
        << record.confidence_before.confidence
        << ",\"uncertainty\":"
        << record.confidence_before.uncertainty
        << ",\"priority\":"
        << record.confidence_before.reanalysis_priority
        << ",\"exact_endgame_candidate\":"
        << (record.confidence_before
                    .exact_endgame_candidate
                ? "true"
                : "false")
        << '}';

    out << ",\"board_analysis\":{"
        << "\"legal_move_count\":"
        << record.board_analysis.legal_move_count
        << ",\"opponent_legal_move_count\":"
        << record.board_analysis
               .opponent_legal_move_count
        << ",\"potential_mobility_self\":"
        << record.board_analysis
               .potential_mobility_self
        << ",\"potential_mobility_opponent\":"
        << record.board_analysis
               .potential_mobility_opponent
        << ",\"frontier_self\":"
        << record.board_analysis.frontier_self
        << ",\"frontier_opponent\":"
        << record.board_analysis.frontier_opponent
        << ",\"stable_corner_self\":"
        << record.board_analysis.stable_corner_self
        << ",\"stable_corner_opponent\":"
        << record.board_analysis
               .stable_corner_opponent
        << ",\"empty_count\":"
        << record.board_analysis.empty_count
        << ",\"mobility_difference\":"
        << record.board_analysis.mobility_difference
        << ",\"potential_mobility_difference\":"
        << record.board_analysis
               .potential_mobility_difference
        << ",\"frontier_difference\":"
        << record.board_analysis.frontier_difference
        << ",\"stable_corner_difference\":"
        << record.board_analysis
               .stable_corner_difference
        << ",\"corner_availability_difference\":"
        << record.board_analysis
               .corner_availability_difference
        << ",\"parity\":"
        << record.board_analysis.parity
        << '}';

    out << ",\"legal_moves\":[";
    for (std::size_t i = 0;
         i < record.legal_moves.size();
         ++i) {
        if (i) out << ',';
        out << "{\"row\":"
            << record.legal_moves[i].row
            << ",\"col\":"
            << record.legal_moves[i].col
            << '}';
    }
    out << ']';

    out << ",\"engines\":[";
    for (std::size_t i = 0;
         i < record.engines.size();
         ++i) {
        if (i) out << ',';
        const auto& engine =
            record.engines[i];
        out << "{\"model_id\":\""
            << json_escape_string(engine.model_id)
            << "\",\"model_version\":\""
            << json_escape_string(engine.model_version)
            << "\",\"rating\":"
            << engine.rating
            << ",\"rating_deviation\":"
            << engine.rating_deviation
            << ",\"search_config\":\""
            << json_escape_string(engine.search_config)
            << "\",\"seed\":"
            << engine.seed
            << ",\"selected_move\":";
        write_position_or_null(
            out,
            engine.selected_move);
        out << ",\"selected_move_legal\":"
            << (engine.selected_move_legal
                    ? "true"
                    : "false")
            << ",\"metrics\":";
        write_metrics(out, engine.metrics);

        out << ",\"candidates\":[";
        for (std::size_t c = 0;
             c < engine.candidates.size();
             ++c) {
            if (c) out << ',';
            const auto& candidate =
                engine.candidates[c];
            out << "{\"move\":";
            write_position_or_null(
                out,
                candidate.move);
            out << ",\"value\":";
            write_optional_score(out, candidate.value);
            out << ",\"policy\":";
            write_optional_double(
                out,
                candidate.policy);
            out << ",\"q\":";
            write_optional_double(
                out,
                candidate.q);
            out << ",\"exact\":"
                << (candidate.exact
                        ? "true"
                        : "false")
                << '}';
        }
        out << ']';

        out << ",\"diagnostics\":{";
        for (std::size_t d = 0;
             d < engine.diagnostics.size();
             ++d) {
            if (d) out << ',';
            out << '\"'
                << json_escape_string(
                    engine.diagnostics[d].key)
                << "\":\""
                << json_escape_string(
                    engine.diagnostics[d].value)
                << '\"';
        }
        out << "}}";
    }
    out << ']';

    out << ",\"disagreement\":{"
        << "\"move\":"
        << record.disagreement.move_disagreement
        << ",\"selected_value_stddev\":"
        << record.disagreement
               .selected_value_stddev
        << ",\"distinct_selected_moves\":"
        << record.disagreement
               .distinct_selected_moves
        << '}';

    out << ",\"exact\":{"
        << "\"attempted\":"
        << (record.exact.attempted
                ? "true"
                : "false")
        << ",\"completed\":"
        << (record.exact.completed
                ? "true"
                : "false")
        << ",\"budget_exhausted\":"
        << (record.exact.budget_exhausted
                ? "true"
                : "false")
        << ",\"nodes\":"
        << record.exact.nodes
        << ",\"selected_move\":";
    write_position_or_null(
        out,
        record.exact.selected_move);
    out << ",\"final_disc_difference\":";
    if (record.exact.final_disc_difference) {
        out << *record.exact.final_disc_difference;
    } else {
        out << "null";
    }
    // 勝敗（WDL）は石差から決まる。手番側の視点で書く（#207）
    out << ",\"wdl\":";
    if (record.exact.final_disc_difference) {
        out << "\"" << exact_wdl_from_difference(*record.exact.final_disc_difference) << "\"";
    } else {
        out << "null";
    }
    out << ",\"candidates\":[";
    for (std::size_t i = 0;
         i < record.exact.candidates.size();
         ++i) {
        if (i) out << ',';
        const auto& candidate =
            record.exact.candidates[i];
        out << "{\"move\":";
        write_position_or_null(
            out,
            candidate.move);
        out << ",\"value\":";
        write_optional_score(out, candidate.value);
        out << ",\"exact\":true}";
    }
    out << "]}";

    out << ",\"after\":{\"selected_move\":";
    write_position_or_null(
        out,
        record.after.selected_move);
    out << ",\"value\":";
    write_optional_score(out, record.after.value);
    out << ",\"exact\":"
        << (record.after.exact
                ? "true"
                : "false")
        << ",\"source\":\""
        << json_escape_string(record.after.source)
        << "\"}";

    out << ",\"provenance\":[";
    for (std::size_t i = 0;
         i < record.provenance.size();
         ++i) {
        if (i) out << ',';
        out << '\"'
            << json_escape_string(
                record.provenance[i])
            << '\"';
    }
    out << "]}";
    return out.str();
}

namespace {

/*
{
  "責務": { "record_score": "記録 JSON の数値（スコアの数値部分）を ScoreValue にする（#206）" },
  "処理": [
    "v1 の数値だけの記録は意味・視点・確かさを書かないため、既定値（Heuristic・側番視点・Estimated）を入れ、scale_id は空にする（記録に無いことを示す）",
    "v2 のオブジェクトは5項目をすべて読み、不正な意味・視点・確かさは拒否する",
    "数値は書き出しと同じなので、読み戻して書き直すと同じ JSON になる"
  ],
  "引数": { "value": "記録の数値" },
  "戻り値": { "ScoreValue": "数値だけを持つスコア" },
  "エラー": { "std::invalid_argument": "数値でない時" },
  "副作用": "なし"
}
*/
ScoreValue record_score(const JsonValue& value) {
    ScoreValue score;
    // v1 の数値だけの記録は既定値で変換する。scale_id は空のまま（記録に無いことを示す）
    if (value.kind == JsonValue::Kind::Number) {
        score.value = value.number;
        return score;
    }
    score.value = result_number(result_member(value, "value"));
    const auto semantic = parse_score_semantic(result_string(result_member(value, "semantic")));
    const auto perspective = parse_score_perspective(result_string(result_member(value, "perspective")));
    const auto certainty = parse_score_certainty(result_string(result_member(value, "certainty")));
    if (!semantic || !perspective || !certainty) {
        throw std::invalid_argument("relabel 記録の ScoreValue の意味・視点・確かさが不正です");
    }
    score.semantic = *semantic;
    score.perspective = *perspective;
    score.certainty = *certainty;
    score.scale_id = result_string(result_member(value, "scale_id"));
    return score;
}

/*
{
  "責務": { "record_u64": "記録 JSON の整数を、double を経由せず 64bit 整数として読む（#206）" },
  "処理": ["数値の元の字句を使い、2^53 を超える seed や nodes も失わない"],
  "引数": { "value": "読む数値" },
  "戻り値": { "uint64_t": "整数" },
  "エラー": { "std::invalid_argument": "数値でない、符号・小数・指数を含む、または範囲外の時" },
  "副作用": "なし"
}
*/
std::uint64_t record_u64(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Number) {
        throw std::invalid_argument("relabel 記録の整数は数値である必要があります");
    }
    const std::string& token = value.number_token;
    std::uint64_t out = 0;
    const char* last = token.data() + token.size();
    const auto parsed = std::from_chars(token.data(), last, out);
    if (token.empty() || parsed.ec != std::errc{} || parsed.ptr != last) {
        throw std::invalid_argument("relabel 記録の整数が不正です");
    }
    return out;
}

/*
{
  "責務": { "record_side": "記録の側番（black・white）を読む" },
  "引数": { "value": "読む文字列" },
  "戻り値": { "Player": "側番" },
  "エラー": { "std::invalid_argument": "black・white 以外の時" },
  "副作用": "なし"
}
*/
Player record_side(const JsonValue& value) {
    const std::string name = result_string(value);
    if (name == "black") return Player::Black;
    if (name == "white") return Player::White;
    throw std::invalid_argument("relabel 記録の側番が不正です: " + name);
}

/*
{
  "責務": { "record_candidates": "記録 JSON の候補の配列を読む（順序を保つ）" },
  "引数": { "value": "読む配列" },
  "戻り値": { "vector<RelabelCandidateEvaluation>": "候補の並び" },
  "エラー": { "std::invalid_argument": "形式が違う時" },
  "副作用": "なし"
}
*/
std::vector<RelabelCandidateEvaluation> record_candidates(const JsonValue& value) {
    std::vector<RelabelCandidateEvaluation> candidates;
    for (const JsonValue& row : result_array(value)) {
        RelabelCandidateEvaluation candidate;
        candidate.move = result_position(result_member(row, "move"));
        candidate.value = result_optional(result_member(row, "value"), record_score);
        candidate.policy = result_optional(result_member(row, "policy"), result_number);
        candidate.q = result_optional(result_member(row, "q"), result_number);
        candidate.exact = result_bool(result_member(row, "exact"));
        candidates.push_back(std::move(candidate));
    }
    return candidates;
}

/*
{
  "責務": { "record_engines": "記録 JSON の engine の配列を読む（engine 別の結果を潰さない）" },
  "引数": { "value": "読む配列" },
  "戻り値": { "vector<RelabelEngineResult>": "engine の結果の並び" },
  "エラー": { "std::invalid_argument": "形式が違う時" },
  "副作用": "なし"
}
*/
std::vector<RelabelEngineResult> record_engines(const JsonValue& value) {
    std::vector<RelabelEngineResult> engines;
    for (const JsonValue& row : result_array(value)) {
        RelabelEngineResult engine;
        engine.model_id = result_string(result_member(row, "model_id"));
        engine.model_version = result_string(result_member(row, "model_version"));
        engine.rating = result_number(result_member(row, "rating"));
        engine.rating_deviation = result_number(result_member(row, "rating_deviation"));
        engine.search_config = result_string(result_member(row, "search_config"));
        engine.seed = record_u64(result_member(row, "seed"));
        engine.selected_move = result_position(result_member(row, "selected_move"));
        engine.selected_move_legal = result_bool(result_member(row, "selected_move_legal"));
        const JsonValue& metrics = result_member(row, "metrics");
        engine.metrics.nodes = result_optional(result_member(metrics, "nodes"), record_u64);
        engine.metrics.simulations = result_optional(result_member(metrics, "simulations"), record_u64);
        engine.metrics.depth = result_optional(result_member(metrics, "depth"), result_size);
        engine.metrics.search_effort = result_optional(result_member(metrics, "search_effort"), result_number);
        engine.metrics.elapsed_ms = result_optional(result_member(metrics, "elapsed_ms"), result_number);
        engine.candidates = record_candidates(result_member(row, "candidates"));
        for (const auto& entry : result_member(row, "diagnostics").object) {
            AIDiagnostic diagnostic;
            diagnostic.key = entry.first;
            diagnostic.value = result_string(entry.second);
            engine.diagnostics.push_back(std::move(diagnostic));
        }
        engines.push_back(std::move(engine));
    }
    return engines;
}

/*
{
  "責務": { "record_exact_candidates": "記録 JSON の exact 候補の配列を読む（exact の候補は policy・q を書かない）" },
  "引数": { "value": "読む配列" },
  "戻り値": { "vector<RelabelCandidateEvaluation>": "候補の並び（policy・q は空）" },
  "エラー": { "std::invalid_argument": "形式が違う時" },
  "副作用": "なし"
}
*/
std::vector<RelabelCandidateEvaluation> record_exact_candidates(const JsonValue& value) {
    std::vector<RelabelCandidateEvaluation> candidates;
    for (const JsonValue& row : result_array(value)) {
        RelabelCandidateEvaluation candidate;
        candidate.move = result_position(result_member(row, "move"));
        candidate.value = result_optional(result_member(row, "value"), record_score);
        candidate.exact = result_bool(result_member(row, "exact"));
        candidates.push_back(std::move(candidate));
    }
    return candidates;
}

}  // namespace

std::string exact_wdl_from_difference(int final_disc_difference) {
    if (final_disc_difference > 0) return "win";
    if (final_disc_difference < 0) return "loss";
    return "draw";
}

RelabelRecord relabel_record_from_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    // 版（format）が v1 でなければ拒否する。未知の版を読み違えないため
    const std::string format = result_string(result_member(root, "format"));
    if (format != kRelabelRecordFormat && format != kRelabelRecordFormatV1) {
        throw std::invalid_argument("未対応の relabel 記録の版です");
    }

    RelabelRecord record;
    record.game_id = result_string(result_member(root, "game_id"));
    record.ply = result_size(result_member(root, "ply"));
    record.board_size = result_size(result_member(root, "board_size"));
    record.side_to_move = record_side(result_member(root, "side_to_move"));
    record.source_dataset_id = result_string(result_member(root, "source_dataset_id"));

    const JsonValue& before = result_member(root, "before");
    record.before.selected_move = result_optional(result_member(before, "selected_move"), result_position);
    record.before.value = result_optional(result_member(before, "value"), record_score);
    record.before.source = result_string(result_member(before, "source"));

    const JsonValue& confidence = result_member(root, "confidence_before");
    record.confidence_before.confidence = result_number(result_member(confidence, "confidence"));
    record.confidence_before.uncertainty = result_number(result_member(confidence, "uncertainty"));
    record.confidence_before.reanalysis_priority = result_number(result_member(confidence, "priority"));
    record.confidence_before.exact_endgame_candidate =
        result_bool(result_member(confidence, "exact_endgame_candidate"));

    const JsonValue& analysis = result_member(root, "board_analysis");
    RelabelBoardAnalysis& board = record.board_analysis;
    board.legal_move_count = result_size(result_member(analysis, "legal_move_count"));
    board.opponent_legal_move_count = result_size(result_member(analysis, "opponent_legal_move_count"));
    board.potential_mobility_self = result_size(result_member(analysis, "potential_mobility_self"));
    board.potential_mobility_opponent = result_size(result_member(analysis, "potential_mobility_opponent"));
    board.frontier_self = result_size(result_member(analysis, "frontier_self"));
    board.frontier_opponent = result_size(result_member(analysis, "frontier_opponent"));
    board.stable_corner_self = result_size(result_member(analysis, "stable_corner_self"));
    board.stable_corner_opponent = result_size(result_member(analysis, "stable_corner_opponent"));
    board.empty_count = result_size(result_member(analysis, "empty_count"));
    board.mobility_difference = result_int(result_member(analysis, "mobility_difference"));
    board.potential_mobility_difference = result_int(result_member(analysis, "potential_mobility_difference"));
    board.frontier_difference = result_int(result_member(analysis, "frontier_difference"));
    board.stable_corner_difference = result_int(result_member(analysis, "stable_corner_difference"));
    board.corner_availability_difference = result_int(result_member(analysis, "corner_availability_difference"));
    board.parity = result_int(result_member(analysis, "parity"));

    for (const JsonValue& move : result_array(result_member(root, "legal_moves"))) {
        record.legal_moves.push_back(result_position(move));
    }
    record.engines = record_engines(result_member(root, "engines"));
    // 旧い記録には無い。無ければ完全とみなす（旧い記録が partial だったかは判定できない）（#51）
    if (const JsonValue* complete = root.find("engine_set_complete");
        complete != nullptr && complete->kind != JsonValue::Kind::Null) {
        record.engine_set_complete = result_bool(*complete);
    }

    const JsonValue& disagreement = result_member(root, "disagreement");
    record.disagreement.move_disagreement = result_number(result_member(disagreement, "move"));
    record.disagreement.selected_value_stddev = result_number(result_member(disagreement, "selected_value_stddev"));
    record.disagreement.distinct_selected_moves = result_size(result_member(disagreement, "distinct_selected_moves"));

    const JsonValue& exact = result_member(root, "exact");
    record.exact.attempted = result_bool(result_member(exact, "attempted"));
    record.exact.completed = result_bool(result_member(exact, "completed"));
    record.exact.budget_exhausted = result_bool(result_member(exact, "budget_exhausted"));
    record.exact.nodes = record_u64(result_member(exact, "nodes"));
    record.exact.selected_move = result_optional(result_member(exact, "selected_move"), result_position);
    record.exact.final_disc_difference = result_optional(result_member(exact, "final_disc_difference"), result_int);
    // wdl は石差の派生値。書かれていれば石差と一致することを確かめる（#207）。旧い記録には無いので省略は許す
    if (const JsonValue* wdl = exact.find("wdl"); wdl != nullptr && wdl->kind != JsonValue::Kind::Null) {
        if (!record.exact.final_disc_difference ||
            result_string(*wdl) != exact_wdl_from_difference(*record.exact.final_disc_difference)) {
            throw std::invalid_argument("relabel 記録の exact の wdl が石差と一致しません");
        }
    }
    record.exact.candidates = record_exact_candidates(result_member(exact, "candidates"));

    const JsonValue& after = result_member(root, "after");
    record.after.selected_move = result_optional(result_member(after, "selected_move"), result_position);
    record.after.value = result_optional(result_member(after, "value"), record_score);
    record.after.exact = result_bool(result_member(after, "exact"));
    record.after.source = result_string(result_member(after, "source"));

    for (const JsonValue& item : result_array(result_member(root, "provenance"))) {
        record.provenance.push_back(result_string(item));
    }

    // 読み戻した記録も書き出し前と同じ schema 検査を通す（違反があれば拒否する）
    const std::vector<std::string> problems = validate_relabel_record_schema(record);
    if (!problems.empty()) {
        throw std::invalid_argument("relabel 記録が schema に違反しています: " + problems.front());
    }
    return record;
}

void write_relabel_jsonl(
    const RelabelBatchResult& result,
    std::ostream& output) {
    for (const auto& record : result.records) {
        output << relabel_record_to_json(record)
               << '\n';
    }
}

DatasetEntry make_relabelled_dataset_entry(
    const DatasetEntry& parent,
    std::string dataset_id,
    std::string relabel_run_id,
    std::string created_at,
    std::string relabel_artifact,
    const RelabelBatchResult& result) {
    if (relabel_run_id.empty()) {
        throw std::invalid_argument(
            "relabel_run_id must not be empty");
    }
    if (result.records.empty()) {
        throw std::invalid_argument(
            "cannot create relabel Dataset from empty result");
    }

    std::vector<std::string> game_ids;
    for (const auto& record : result.records) {
        if (std::find(
                game_ids.begin(),
                game_ids.end(),
                record.game_id) ==
            game_ids.end()) {
            game_ids.push_back(record.game_id);
        }
    }

    DatasetEntry derived = derive_dataset(
        parent,
        std::move(dataset_id),
        "relabelled",
        parent.usage,
        std::move(created_at),
        std::move(game_ids));

    std::ostringstream history;
    history << "run=" << relabel_run_id
            << ";format=" << kRelabelRecordFormat
            << ";records=" << result.records.size()
            << ";engine_calls=" << result.engine_calls
            << ";exact_nodes=" << result.exact_nodes;
    derived.provenance.relabel_history.push_back(
        history.str());

    if (!relabel_artifact.empty() &&
        std::find(
            derived.artifacts.begin(),
            derived.artifacts.end(),
            relabel_artifact) ==
            derived.artifacts.end()) {
        derived.artifacts.push_back(
            std::move(relabel_artifact));
    }
    return derived;
}

}  // namespace kadoka::othello
