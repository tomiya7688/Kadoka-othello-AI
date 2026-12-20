#include "kadoka_othello/slime_curriculum.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/board_size.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::slime {

namespace {

/*
{
  "責務": { "shuffle_deterministic": "乱数の種から決まる順序で並べ替える（処理系に依存しないFisher-Yates）" },
  "引数": { "items": "並べ替える一覧", "rng": "乱数源" }
}
*/
template <typename T>
void shuffle_deterministic(std::vector<T>& items, std::mt19937_64& rng) {
    for (std::size_t i = items.size(); i > 1; --i) {
        const std::size_t j = static_cast<std::size_t>(rng() % i);
        std::swap(items[i - 1], items[j]);
    }
}

/*
{
  "責務": { "position_key": "盤面と手番から、局面を表す文字列を作る" },
  "引数": { "board": "盤面", "side": "手番" },
  "戻り値": { "string": "同じ盤面・手番なら同じ文字列" }
}
*/
std::string position_key(const Board& board, Player side) {
    std::string key = side == Player::Black ? "B:" : "W:";
    const std::size_t size = board.size();
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            switch (board.at(Position{row, col})) {
                case Cell::Black: key += 'B'; break;
                case Cell::White: key += 'W'; break;
                default: key += '.'; break;
            }
        }
    }
    return key;
}

/*
{
  "責務": { "move_key": "指し手の座標を文字列にする" },
  "引数": { "move": "指し手" },
  "戻り値": { "string": "row,col の形式" }
}
*/
std::string move_key(Position move) {
    return std::to_string(move.row) + "," + std::to_string(move.col);
}

/*
{
  "責務": { "is_square_board": "盤の寸法が正方形か調べる" },
  "引数": { "state": "盤面の状態" },
  "戻り値": { "bool": "正方形で、セル数が一辺の2乗に一致すれば true" }
}
*/
bool is_square_board(const CoreState& state) {
    return state.board_size > 0 && state.cells.size() == saturating_square_cell_count(state.board_size);
}

/*
{
  "責務": { "transform_core_state": "盤面の状態のセルを対称変換する" },
  "処理": ["変換先の座標へ各セルを移す", "手番・時刻・規則はそのまま残す"],
  "引数": { "state": "変換前の状態", "kind": "変換の種類" },
  "戻り値": { "CoreState": "変換後の状態" },
  "エラー": { "std::invalid_argument": "盤が正方形でない" }
}
*/
CoreState transform_core_state(const CoreState& state, SymmetryKind kind) {
    if (!is_square_board(state)) {
        throw std::invalid_argument("slime curriculum: 対称変換は正方形盤だけ");
    }
    CoreState result = state;
    const std::size_t size = state.board_size;
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            const Position to = transform_position(Position{row, col}, size, kind);
            result.cells[to.row * size + to.col] = state.cells[row * size + col];
        }
    }
    return result;
}

}  // namespace

std::string_view symmetry_name(SymmetryKind kind) noexcept {
    switch (kind) {
        case SymmetryKind::Identity: return "identity";
        case SymmetryKind::Rot90: return "rot90";
        case SymmetryKind::Rot180: return "rot180";
        case SymmetryKind::Rot270: return "rot270";
        case SymmetryKind::FlipHorizontal: return "flip_h";
        case SymmetryKind::FlipVertical: return "flip_v";
        case SymmetryKind::Diagonal: return "diag";
        case SymmetryKind::AntiDiagonal: return "anti_diag";
    }
    return "identity";
}

std::vector<SymmetryKind> symmetry_set(std::size_t count) {
    switch (count) {
        case 1: return {SymmetryKind::Identity};
        case 2: return {SymmetryKind::Identity, SymmetryKind::FlipHorizontal};
        case 4:
            return {SymmetryKind::Identity, SymmetryKind::Rot90, SymmetryKind::Rot180,
                    SymmetryKind::Rot270};
        case 8: return {kAllSymmetries.begin(), kAllSymmetries.end()};
        default: break;
    }
    throw std::invalid_argument("slime curriculum: 対称の倍率は 1, 2, 4, 8 のいずれか");
}

Position transform_position(Position position, std::size_t board_size, SymmetryKind kind) {
    if (board_size == 0 || position.row >= board_size || position.col >= board_size) {
        throw std::invalid_argument("slime curriculum: 座標が盤の外");
    }
    const std::size_t r = position.row;
    const std::size_t c = position.col;
    const std::size_t last = board_size - 1;
    switch (kind) {
        case SymmetryKind::Identity: return {r, c};
        case SymmetryKind::Rot90: return {c, last - r};
        case SymmetryKind::Rot180: return {last - r, last - c};
        case SymmetryKind::Rot270: return {last - c, r};
        case SymmetryKind::FlipHorizontal: return {r, last - c};
        case SymmetryKind::FlipVertical: return {last - r, c};
        case SymmetryKind::Diagonal: return {c, r};
        case SymmetryKind::AntiDiagonal: return {last - c, last - r};
    }
    return {r, c};
}

GameRecord transform_game_record(const GameRecord& record, SymmetryKind kind) {
    GameRecord result = record;
    result.game_id = record.game_id + "#" + std::string(symmetry_name(kind));
    for (BoardStateRecord& state : result.board_states) {
        state.game_id = result.game_id;
        state.state = transform_core_state(state.state, kind);
    }
    for (GameAuxRecord& event : result.aux_events) {
        event.game_id = result.game_id;
        if (event.action && event.action->type == GameAuxActionType::Move && event.action->move) {
            if (record.board_states.empty() || !is_square_board(record.board_states.front().state)) {
                throw std::invalid_argument("slime curriculum: 対称変換は正方形盤だけ");
            }
            const std::size_t size = record.board_states.front().state.board_size;
            event.action->move = transform_position(*event.action->move, size, kind);
        }
    }
    return result;
}

std::vector<GameRecord> augment_game_record(const GameRecord& record, std::size_t count) {
    std::vector<GameRecord> result;
    for (SymmetryKind kind : symmetry_set(count)) {
        result.push_back(transform_game_record(record, kind));
    }
    return result;
}

std::vector<ReplayedMove> replay_record_moves(const GameRecord& record) {
    if (record.board_states.empty()) {
        throw std::invalid_argument("slime curriculum: 先頭の盤面が無い");
    }
    const CoreState& first = record.board_states.front().state;
    Board board = board_from_core_state(first);
    Player side = first.side_to_move;

    std::vector<ReplayedMove> moves;
    for (const GameAuxRecord& event : record.aux_events) {
        const bool is_move = is_move_event_type(event.event_type);
        const bool is_pass = event.event_type == "pass";
        if (!is_move && !is_pass) {
            continue;
        }
        if (is_pass) {
            if (rules::has_legal_move(board, side)) {
                throw std::invalid_argument("slime curriculum: 打てる手があるのにパスされている");
            }
            side = opponent(side);
            continue;
        }
        if (!event.action || !event.action->move) {
            throw std::invalid_argument("slime curriculum: 指し手の事象に座標が無い");
        }
        const Position move = *event.action->move;
        if (!rules::is_legal_move(board, move, side)) {
            throw std::invalid_argument("slime curriculum: 非合法手の棋譜");
        }
        ReplayedMove replayed;
        replayed.game_id = record.game_id;
        replayed.board = board;
        replayed.side = side;
        replayed.move = move;
        moves.push_back(replayed);
        rules::apply_move(board, move, side);
        side = opponent(side);
    }
    return moves;
}

SamePositionAudit audit_same_position_moves(const std::vector<GameRecord>& records) {
    SamePositionAudit audit;
    for (const GameRecord& record : records) {
        for (const ReplayedMove& move : replay_record_moves(record)) {
            auto& moves = audit.move_counts[position_key(move.board, move.side)];
            moves[move_key(move.move)]++;
        }
    }
    for (const auto& [key, moves] : audit.move_counts) {
        if (moves.size() >= 2) {
            audit.conflicting_positions++;
        }
    }
    return audit;
}

TeacherSelection select_teacher_games(
    const std::vector<TeacherCandidate>& pool,
    const TeacherSelectOptions& options) {
    TeacherSelection selection;
    for (const TeacherCandidate& candidate : pool) {
        if (options.board_size != 0 && candidate.board_size != options.board_size) {
            selection.rejected_size++;
            continue;
        }
        if (options.exclude_severe_blunder && candidate.has_severe_blunder) {
            selection.rejected_blunder++;
            continue;
        }
        selection.accepted.push_back(candidate);
    }
    return selection;
}

std::vector<GameRecord> plain_records(const TeacherSelection& selection) {
    std::vector<GameRecord> records;
    records.reserve(selection.accepted.size());
    for (const TeacherCandidate& candidate : selection.accepted) {
        records.push_back(candidate.record);
    }
    return records;
}

ReplaySchedule build_replay_schedule(
    const std::vector<GameRecord>& records,
    const CurriculumRecipe& recipe) {
    if (records.empty()) {
        throw std::invalid_argument("slime curriculum: 棋譜が空");
    }
    if (recipe.max_replay == 0) {
        throw std::invalid_argument("slime curriculum: 反復回数の上限は1以上");
    }

    // 遭遇頻度: その棋譜の各着手が pool 全体で出た回数の平均
    const SamePositionAudit audit = audit_same_position_moves(records);
    ReplaySchedule schedule;
    schedule.recipe = recipe;
    schedule.scores.reserve(records.size());
    for (const GameRecord& record : records) {
        double total = 0.0;
        std::size_t moves = 0;
        for (const ReplayedMove& move : replay_record_moves(record)) {
            total += static_cast<double>(audit.move_counts.at(position_key(move.board, move.side))
                                             .at(move_key(move.move)));
            ++moves;
        }
        schedule.scores.push_back(moves == 0 ? 0.0 : total / static_cast<double>(moves));
    }

    std::vector<std::size_t> repeats(records.size(), 1);
    if (recipe.mode != CurriculumMode::Once) {
        double mean = 0.0;
        for (double score : schedule.scores) {
            mean += score;
        }
        mean /= static_cast<double>(records.size());
        for (std::size_t i = 0; i < records.size(); ++i) {
            // 平均に対する倍率を反復回数にし、1 以上 max_replay 以下に収める
            const double ratio = mean > 0.0 ? schedule.scores[i] / mean : 1.0;
            const auto rounded = static_cast<std::size_t>(ratio < 1.0 ? 1.0 : std::ceil(ratio));
            repeats[i] = std::clamp<std::size_t>(rounded, 1, recipe.max_replay);
        }
    }

    std::size_t max_rounds = 1;
    for (std::size_t r : repeats) {
        max_rounds = std::max(max_rounds, r);
    }
    for (std::size_t round = 1; round <= max_rounds; ++round) {
        std::vector<std::size_t> indices;
        for (std::size_t i = 0; i < records.size(); ++i) {
            if (repeats[i] >= round) {
                indices.push_back(i);
            }
        }
        if (recipe.mode != CurriculumMode::Once) {
            std::mt19937_64 rng(recipe.seed + round);
            shuffle_deterministic(indices, rng);
        }
        for (std::size_t index : indices) {
            schedule.items.push_back(ReplayItem{index, false, round});
        }
    }

    if (recipe.mode == CurriculumMode::FrequencyWithFinalPolish || recipe.mode == CurriculumMode::RareMixed) {
        std::vector<std::size_t> final_indices;
        for (std::size_t i = 0; i < records.size(); ++i) {
            const bool frequent = schedule.scores[i] >= recipe.final_polish_threshold;
            const bool include = recipe.mode == CurriculumMode::FrequencyWithFinalPolish ? frequent : !frequent;
            if (include) {
                final_indices.push_back(i);
            }
        }
        std::mt19937_64 rng(recipe.seed ^ 0x9E3779B97F4A7C15ULL);
        shuffle_deterministic(final_indices, rng);
        if (recipe.mode == CurriculumMode::RareMixed) {
            // 頻度の低い棋譜は少量だけ残す（全体の1/4まで）
            const std::size_t limit = std::max<std::size_t>(1, records.size() / 4);
            if (final_indices.size() > limit) {
                final_indices.resize(limit);
            }
        }
        for (std::size_t index : final_indices) {
            schedule.items.push_back(ReplayItem{index, true, 1});
        }
    }

    schedule.total_records_fed = schedule.items.size();
    return schedule;
}

ExperienceImportSummary feed_replay_schedule(
    SlimeMemoryStore& store,
    const std::vector<GameRecord>& records,
    const ReplaySchedule& schedule,
    ExperienceSource source) {
    ExperienceImportSummary total;
    ExperienceImportOptions options;
    options.source = source;
    options.repeat_exposure = 1;
    for (const ReplayItem& item : schedule.items) {
        if (item.record_index >= records.size()) {
            throw std::invalid_argument("slime curriculum: 参照番号が範囲外");
        }
        const ExperienceImportSummary part = import_game_record(store, records[item.record_index], options);
        total.games += part.games;
        total.moves += part.moves;
        total.passes += part.passes;
        total.inserted += part.inserted;
        total.refreshed += part.refreshed;
        total.unplaced += part.unplaced;
    }
    return total;
}

std::vector<MixItem> build_mix_schedule(
    std::size_t teacher_count,
    std::size_t self_count,
    const MixRecipe& recipe) {
    if (teacher_count == 0) {
        throw std::invalid_argument("slime mix: 教師棋譜が無い");
    }
    if (recipe.generations == 0 || recipe.teacher_per_generation == 0) {
        throw std::invalid_argument("slime mix: 世代数と教師の件数は1以上");
    }
    if (recipe.self_per_generation > 0 && self_count == 0) {
        throw std::invalid_argument("slime mix: 自己出力棋譜が無いのに件数を指定した");
    }

    std::mt19937_64 rng(recipe.seed);
    std::vector<MixItem> items;
    for (std::size_t generation = 0; generation < recipe.generations; ++generation) {
        // 教師と自己出力を、世代ごとに乱数で一様に選ぶ（重複を許す）
        for (std::size_t k = 0; k < recipe.teacher_per_generation; ++k) {
            items.push_back(MixItem{false, static_cast<std::size_t>(rng() % teacher_count), generation});
        }
        for (std::size_t k = 0; k < recipe.self_per_generation; ++k) {
            items.push_back(MixItem{true, static_cast<std::size_t>(rng() % self_count), generation});
        }
    }
    if (recipe.final_teacher_refresh) {
        for (std::size_t k = 0; k < recipe.teacher_per_generation; ++k) {
            items.push_back(MixItem{false, static_cast<std::size_t>(rng() % teacher_count), recipe.generations});
        }
    }
    return items;
}

double mix_teacher_share(const std::vector<MixItem>& items) noexcept {
    if (items.empty()) {
        return 0.0;
    }
    const auto teacher = static_cast<double>(std::count_if(
        items.begin(), items.end(), [](const MixItem& item) { return !item.from_self; }));
    return teacher / static_cast<double>(items.size());
}

}  // namespace kadoka::othello::slime
