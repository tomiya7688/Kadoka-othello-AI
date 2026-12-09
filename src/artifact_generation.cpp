#include "kadoka_othello/artifact_generation.hpp"

#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <system_error>

#include "kadoka_othello/artifact_adapters.hpp"
#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/sha256.hpp"

namespace kadoka::othello {

void write_generation_atomically(
    const std::filesystem::path& final_directory,
    const std::function<void(const std::filesystem::path&)>& writer) {
    namespace fs = std::filesystem;
    if (fs::exists(final_directory)) {
        throw std::runtime_error("generation already exists; it is never overwritten");
    }
    const fs::path staging = fs::path(final_directory.string() + ".staging");
    std::error_code error;
    fs::remove_all(staging, error);  // 前の中断で残った一時のものは、今回の書き込みの前に消す
    fs::create_directories(staging, error);
    if (error) throw std::runtime_error("cannot create the staging directory");
    try {
        writer(staging);
    } catch (...) {
        fs::remove_all(staging, error);
        throw;
    }
    fs::rename(staging, final_directory, error);
    if (error) {
        fs::remove_all(staging, error);
        throw std::runtime_error("cannot publish the generation");
    }
}

void write_generation_manifest(
    const std::filesystem::path& directory,
    const ArtifactEnvelope& envelope,
    const std::vector<std::string>& file_names) {
    validate_envelope(envelope);
    std::string files;
    for (std::size_t index = 0; index < file_names.size(); ++index) {
        const std::string& name = file_names[index];
        // 名前は、この世代のディレクトリの中の単純な名前だけ（区切りや親への参照を許さない）
        if (name.empty() || name.find('/') != std::string::npos || name.find('\\') != std::string::npos ||
            name == "." || name == ".." || name == "generation.json") {
            throw std::invalid_argument("generation file name must be a plain name: " + name);
        }
        const std::string hash = sha256_of_file((directory / name).string());
        if (index > 0) files += ",";
        files += "{\"name\":\"" + name + "\",\"sha256\":\"" + hash + "\"}";
    }
    std::string out = "{\"format\":\"kadoka.generation.v1\",\"fingerprint\":\"" + envelope.fingerprint +
                      "\",\"type\":\"" + std::string(artifact_type_name(envelope.type)) + "\",\"files\":[" + files +
                      "]}\n";
    std::ofstream manifest(directory / "generation.json", std::ios::binary | std::ios::trunc);
    if (!manifest) throw std::runtime_error("cannot write generation.json");
    manifest << out;
}

void verify_generation_manifest(const std::filesystem::path& directory) {
    std::ifstream in(directory / "generation.json", std::ios::binary);
    if (!in) throw std::runtime_error("generation.json is missing");
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const JsonValue root = parse_json_strict(text);
    const JsonValue* format = root.find("format");
    const JsonValue* files = root.find("files");
    if (root.kind != JsonValue::Kind::Object || format == nullptr || format->string != "kadoka.generation.v1" ||
        files == nullptr || files->kind != JsonValue::Kind::Array) {
        throw std::runtime_error("generation.json has an unknown format");
    }
    for (const JsonValue& entry : files->array) {
        const JsonValue* name = entry.find("name");
        const JsonValue* recorded = entry.find("sha256");
        if (name == nullptr || recorded == nullptr) {
            throw std::runtime_error("generation.json file entry is incomplete");
        }
        const std::filesystem::path file = directory / name->string;
        std::error_code error;
        if (!std::filesystem::exists(file, error)) {
            throw std::runtime_error("generation file is missing: " + name->string);
        }
        if (sha256_of_file(file.string()) != recorded->string) {
            throw std::runtime_error("generation file changed since it was recorded: " + name->string);
        }
    }
}

}  // namespace kadoka::othello
