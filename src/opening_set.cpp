#include "kadoka_othello/opening_set.hpp"

#include <stdexcept>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello {
namespace {

// キーと値を長さ付きで書く。区切りの位置で別の集合と混ざらない
std::string field(const std::string& key, const std::string& value) {
    return std::to_string(key.size()) + ":" + key + "=" + std::to_string(value.size()) + ":" + value + "\n";
}

bool supported_size(std::size_t size) {
    return size == 6 || size == 8 || size == 10;
}

}  // namespace

void validate_opening_set(const OpeningSet& set, std::size_t board_size) {
    if (set.name.empty()) {
        throw std::invalid_argument("opening set requires a name");
    }
    if (set.version == 0) {
        throw std::invalid_argument("opening set version must be at least 1");
    }
    if (!supported_size(board_size)) {
        throw std::invalid_argument("opening sets support only 6, 8 and 10 board sizes");
    }
    for (std::size_t index = 0; index < set.openings.size(); ++index) {
        Board board(board_size);
        board.reset();
        Player side = Player::Black;
        for (const Position& move : set.openings[index]) {
            const std::vector<Position> legal = rules::legal_moves(board, side);
            bool allowed = false;
            for (const Position& candidate : legal) {
                if (candidate == move) allowed = true;
            }
            if (!allowed) {
                throw std::invalid_argument("opening " + std::to_string(index) + " has an illegal move for the position");
            }
            rules::apply_move(board, move, side);
            side = opponent(side);
        }
    }
}

std::string opening_set_fingerprint(const OpeningSet& set, std::size_t board_size) {
    validate_opening_set(set, board_size);
    std::string text;
    text += field("name", set.name);
    text += field("version", std::to_string(set.version));
    text += field("board_size", std::to_string(board_size));
    text += field("openings.count", std::to_string(set.openings.size()));
    for (std::size_t index = 0; index < set.openings.size(); ++index) {
        std::string moves;
        for (const Position& move : set.openings[index]) {
            moves += std::to_string(move.row) + "," + std::to_string(move.col) + ";";
        }
        text += field("openings." + std::to_string(index), moves);
    }
    return fingerprint_bytes("kadoka.opening_set.v1\n" + text);
}

std::vector<PairedGame> paired_schedule(const OpeningSet& set) {
    std::vector<PairedGame> schedule;
    for (std::size_t index = 0; index < set.openings.size(); ++index) {
        schedule.push_back(PairedGame{index, true});
        schedule.push_back(PairedGame{index, false});
    }
    return schedule;
}

}  // namespace kadoka::othello
