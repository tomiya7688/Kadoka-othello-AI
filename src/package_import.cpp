#include "kadoka_othello/package_import.hpp"
#include "kadoka_othello/json_escape.hpp"

#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace kadoka::othello {
namespace {

}  // namespace

std::string import_ai_package(const AIPackageImportRequest& request) {
    if (request.source_path.empty() || request.destination_directory.empty() ||
        request.id.empty() || request.name.empty()) {
        throw std::invalid_argument("AI import requires source, destination, id and name");
    }

    namespace fs = std::filesystem;
    const fs::path source = fs::absolute(request.source_path);
    if (!fs::exists(source)) {
        throw std::runtime_error("AI import source does not exist: " + source.string());
    }
    // entry は実行ファイルなので、通常ファイルでなければ manifest を書く前に拒否する
    if (!fs::is_regular_file(source)) {
        throw std::runtime_error("AI import source is not a regular file: " + source.string());
    }

    const fs::path package_dir = fs::absolute(request.destination_directory);
    fs::create_directories(package_dir);

    fs::path entry = source;
    if (request.copy_source) {
        entry = package_dir / source.filename();
        fs::copy_file(source, entry, fs::copy_options::overwrite_existing);
    }
    // copy_source=true は package 内の basename（manifest 基準で相対解決）を書く。
    // false は package 外の絶対 path を書く（loader は絶対 path をそのまま使う）。
    // basename のまま書くと package 内に存在しない entry になるため分岐する。
    const std::string entry_field =
        request.copy_source ? entry.filename().string() : entry.string();

    const fs::path manifest_path = package_dir / "manifest.json";
    std::ofstream output(manifest_path);
    if (!output) {
        throw std::runtime_error("failed to create manifest: " + manifest_path.string());
    }

    output << "{\n";
    output << "  \"id\": \"" << json_escape_string(request.id) << "\",\n";
    output << "  \"name\": \"" << json_escape_string(request.name) << "\",\n";
    output << "  \"version\": \"" << json_escape_string(request.version) << "\",\n";
    output << "  \"protocol_version\": 1,\n";
    output << "  \"board_sizes\": [";
    for (std::size_t i = 0; i < request.board_sizes.size(); ++i) {
        if (i != 0) output << ", ";
        output << request.board_sizes[i];
    }
    output << "],\n";
    output << "  \"interface\": \"" << package_interface_name(request.interface_type) << "\",\n";
    output << "  \"entry\": \"" << json_escape_string(entry_field) << "\",\n";
    output << "  \"capabilities\": [\"move\", \"inspection\"]\n";
    output << "}\n";

    return manifest_path.string();
}

}  // namespace kadoka::othello
