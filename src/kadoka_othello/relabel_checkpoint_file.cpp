#include "kadoka_othello/relabel_checkpoint_file.hpp"

#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace kadoka::othello {

std::string fnv1a64_hex(std::string_view text) {
    // FNV-1a 64 bit。決定的で、処理系に依存しない
    std::uint64_t value = 14695981039346656037ULL;
    for (const unsigned char ch : text) {
        value ^= static_cast<std::uint64_t>(ch);
        value *= 1099511628211ULL;
    }
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out(16, '0');
    for (int i = 15; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = kDigits[value & 0xFU];
        value >>= 4U;
    }
    return out;
}

CheckpointFileLoad load_relabel_checkpoint_file(
    const std::string& path) {
    CheckpointFileLoad load;

    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        load.status = CheckpointFileStatus::Missing;
        return load;
    }

    std::ifstream input(path, std::ios::in | std::ios::binary);
    if (!input) {
        load.status = CheckpointFileStatus::Rejected;
        load.rejection_reason = "checkpoint ファイルを開けません";
        return load;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    if (input.bad()) {
        load.status = CheckpointFileStatus::Rejected;
        load.rejection_reason = "checkpoint ファイルを読めません";
        return load;
    }
    load.raw_text = buffer.str();

    try {
        load.checkpoint =
            relabel_checkpoint_from_json(load.raw_text);
        load.status = CheckpointFileStatus::Loaded;
    } catch (const std::exception& error) {
        // 旧形式・破損は読み替えず、呼び出し側が最初から実行する
        load.status = CheckpointFileStatus::Rejected;
        load.rejection_reason = error.what();
        load.checkpoint = RelabelCheckpoint{};
    }
    return load;
}

void write_relabel_checkpoint_file(
    const std::string& path,
    const RelabelCheckpoint& checkpoint) {
    // 先に JSON を作る。内容が不正なら一時ファイルにも触れない
    const std::string text =
        relabel_checkpoint_to_json(checkpoint) + "\n";
    const std::string temporary = path + ".tmp";

    {
        std::ofstream output(
            temporary,
            std::ios::out | std::ios::trunc | std::ios::binary);
        if (!output) {
            throw std::runtime_error(
                "checkpoint の一時ファイルを作れません: " +
                temporary);
        }
        output << text;
        output.flush();
        if (!output) {
            throw std::runtime_error(
                "checkpoint の一時ファイルへ書けません: " +
                temporary);
        }
    }

    std::error_code ec;
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        std::filesystem::remove(temporary, ec);
        throw std::runtime_error(
            "checkpoint を置き換えできません: " + path);
    }
}

}  // namespace kadoka::othello
