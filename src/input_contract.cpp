#include "kadoka_othello/input_contract.hpp"

#include <stdexcept>
#include <string>
#include <string_view>

#include "kadoka_othello/artifact_fingerprint.hpp"

namespace kadoka::othello {
namespace {

// キーと値を長さ付きで書く。区切りの位置によって別の契約と混ざらない（#406）
std::string field(std::string_view key, const std::string& value) {
    return std::to_string(key.size()) + ":" + std::string(key) + "=" +
           std::to_string(value.size()) + ":" + value + "\n";
}

bool is_known_perspective(const std::string& perspective) {
    return perspective == "side_to_move" || perspective == "black" || perspective == "white";
}

}  // namespace

void validate_input_contract(const InputContract& contract) {
    if (contract.name.empty()) {
        throw std::invalid_argument("input contract requires a name");
    }
    if (contract.board_size == 0) {
        throw std::invalid_argument("input contract board_size must be at least 1");
    }
    if (contract.input_size == 0) {
        throw std::invalid_argument("input contract input_size must be at least 1");
    }
    if (contract.move_encoding.empty()) {
        throw std::invalid_argument("input contract requires a move_encoding");
    }
    if (!is_known_perspective(contract.perspective)) {
        throw std::invalid_argument("input contract perspective is not known: " + contract.perspective);
    }
}

std::string input_contract_fingerprint(const InputContract& contract) {
    validate_input_contract(contract);
    std::string text;
    text += field("name", contract.name);
    text += field("board_size", std::to_string(contract.board_size));
    text += field("input_size", std::to_string(contract.input_size));
    text += field("move_encoding", contract.move_encoding);
    text += field("perspective", contract.perspective);
    return fingerprint_bytes("kadoka.input_contract.v1\n" + text);
}

void check_input_contract_compatible(const InputContract& trained, const InputContract& runtime) {
    validate_input_contract(trained);
    validate_input_contract(runtime);
    if (trained.name != runtime.name) {
        throw std::invalid_argument("input contract name differs: " + trained.name + " and " + runtime.name);
    }
    if (trained.board_size != runtime.board_size) {
        throw std::invalid_argument("input contract board_size differs");
    }
    if (trained.input_size != runtime.input_size) {
        throw std::invalid_argument("input contract input_size differs");
    }
    if (trained.move_encoding != runtime.move_encoding) {
        throw std::invalid_argument("input contract move_encoding differs");
    }
    if (trained.perspective != runtime.perspective) {
        throw std::invalid_argument("input contract perspective differs");
    }
}

}  // namespace kadoka::othello
