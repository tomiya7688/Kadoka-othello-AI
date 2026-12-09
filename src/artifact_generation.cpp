#include "kadoka_othello/artifact_generation.hpp"

#include <stdexcept>
#include <system_error>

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

}  // namespace kadoka::othello
