#include "kadoka_othello/position_source.hpp"

#include <algorithm>
#include <istream>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>

namespace kadoka::othello {

namespace {

// 現在読んでいる対局の状態。対局が切り替わるまでの情報だけを持つ
struct CurrentGame {
    std::string game_id;
    std::size_t last_ply{};
    bool has_state{false};
};

// 盤面サイズの指定を検査し、判定に使う集合を作る
std::unordered_set<std::size_t> validated_size_set(
    const std::vector<std::size_t>& board_sizes) {
    std::unordered_set<std::size_t> sizes;
    for (const std::size_t size : board_sizes) {
        if (!is_supported_position_source_board_size(size)) {
            throw std::invalid_argument(
                "position source supports only board sizes 6, 8 and 10");
        }
        sizes.insert(size);
    }
    return sizes;
}

// 1行を parse する。失敗時は行番号を付けて runtime_error にする
BoardStateRecord parse_line_with_number(const std::string& line,
                                        std::size_t line_number) {
    try {
        return parse_board_state_record_json(line);
    } catch (const std::exception& error) {
        throw std::runtime_error(
            "board state line " + std::to_string(line_number) +
            " is invalid: " + error.what());
    }
}

}  // namespace

bool is_supported_position_source_board_size(std::size_t board_size) noexcept {
    return board_size == 6 || board_size == 8 || board_size == 10;
}

PositionSourceStats stream_position_source(
    std::istream& board_state_input,
    const PositionSourceOptions& options,
    const std::function<void(PositionSourceItem&&)>& visitor) {
    // 盤面サイズの指定が不正なら、入力を読む前に拒否する
    const auto sizes = validated_size_set(options.board_sizes);

    PositionSourceStats stats;
    CurrentGame current;
    // 閉じた対局の game_id の集合。局面は持たない
    std::unordered_set<std::string> finished_games;
    std::string line;
    std::size_t line_number = 0;

    while (std::getline(board_state_input, line)) {
        ++line_number;
        if (line.empty()) continue;
        ++stats.lines;

        BoardStateRecord record = parse_line_with_number(line, line_number);

        // 対局の切り替わりを検査する。同じ game_id は連続して並んでいなければならない
        if (!current.has_state || current.game_id != record.game_id) {
            // 新しい対局に入る時、その game_id が既に終えた対局でないことを確かめる。
            // 保持するのは game_id の集合だけで、局面は保持しない
            if (finished_games.count(record.game_id) > 0) {
                throw std::runtime_error(
                    "board state line " + std::to_string(line_number) +
                    ": game records must be contiguous by game_id");
            }
            if (current.has_state) {
                finished_games.insert(current.game_id);
            }
            current.game_id = record.game_id;
            current.last_ply = record.ply;
            current.has_state = true;
            ++stats.games;
        } else if (record.ply <= current.last_ply) {
            throw std::runtime_error(
                "board state line " + std::to_string(line_number) +
                ": ply must increase within a game");
        } else {
            current.last_ply = record.ply;
        }

        const bool size_ok =
            sizes.empty() || sizes.count(record.state.board_size) > 0;
        const bool variant_ok =
            !options.variant.has_value() ||
            record.state.rules.variant == *options.variant;

        if (!size_ok || !variant_ok) {
            ++stats.filtered_out;
            continue;
        }

        ++stats.accepted;
        PositionSourceItem item;
        item.position_id = record.game_id + "@" + std::to_string(record.ply);
        item.record = std::move(record);
        visitor(std::move(item));
    }

    return stats;
}

}  // namespace kadoka::othello
