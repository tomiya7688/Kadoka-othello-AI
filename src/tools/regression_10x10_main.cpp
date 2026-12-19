// 10x10 の 4 family の regression suite を実行して、結果 artifact（kadoka.10x10_regression.v1）を書く（Issue #317）。
//
//   kadoka_regression_10x10 run <profile-id> <out.json> --packages <dir> [--fixtures <dir>] [--max-pairs N]
//   kadoka_regression_10x10 write-fixtures <dir> --packages <dir>
//   kadoka_regression_10x10 opening <out.json>
//
// 終了コード: 0 = Pass、1 = エラー、2 = Fail、3 = Undetermined、4 = Unsupported

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <new>
#include <sstream>
#include <string>
#include <vector>

#include "kadoka_othello/game.hpp"
#include "kadoka_othello/package_loader.hpp"
#include "kadoka_othello/regression_10x10.hpp"

namespace {

// 確保の回数を数えるための計数（この実行ファイルだけで有効。1 手あたりの動的確保の実測に使う）
std::atomic<bool> g_counting{false};
std::atomic<std::uint64_t> g_allocation_count{0};

/*
{
  "責務": { "counted_alloc": "確保の回数を数えながら確保する（#317）" },
  "引数": { "size": "確保するバイト数" },
  "戻り値": { "void*": "確保した領域" },
  "エラー": { "bad_alloc": "確保できない時" }
}
*/
void* counted_alloc(std::size_t size) {
    if (g_counting.load()) g_allocation_count.fetch_add(1);
    void* pointer = std::malloc(size == 0 ? 1 : size);
    if (pointer == nullptr) throw std::bad_alloc();
    return pointer;
}

}  // namespace

void* operator new(std::size_t size) { return counted_alloc(size); }
void* operator new[](std::size_t size) { return counted_alloc(size); }
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete[](void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { std::free(pointer); }

namespace {

using namespace kadoka::othello;

/*
{
  "責務": { "read_file": "ファイルの全体を文字列として読む（#317）" },
  "引数": { "path": "読むファイル" },
  "戻り値": { "optional 相当": "読めなければ空の optional" }
}
*/
std::optional<std::string> read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return std::nullopt;
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

/*
{
  "責務": { "measure_allocations_per_think": "Simple Learning の 1 手あたりの動的確保の回数を実測する（#317）" },
  "処理": [
    "開始局面ごとに実体を 1 つ作り、1 回目の think（初期化）を数えずに打つ",
    "2 回目以降の think の間だけ確保を数え、局面数で割る"
  ],
  "引数": { "manifest_path": "Simple Learning の manifest", "opening": "開始局面" },
  "戻り値": { "uint64_t": "確保の総数を呼び出し数で割って切り上げた値" }
}
*/
std::uint64_t measure_allocations_per_think(const std::string& manifest_path, const OpeningArtifact& opening) {
    const LoadedAIPackage package = load_ai_package(load_ai_manifest(manifest_path));
    const auto engine = package.create_match_instance(MatchAIContext{"alloc", "alloc", 1});
    std::uint64_t total = 0;
    std::uint64_t calls = 0;
    for (const auto& moves : opening.set.openings) {
        Game game(10);
        for (const Position& move : moves) game.play(move);
        const AIInput input{&game.board(), game.current_player(), {}, game.ruleset()};
        (void)engine->think(input);
        g_allocation_count.store(0);
        g_counting.store(true);
        (void)engine->think(input);
        g_counting.store(false);
        total += g_allocation_count.load();
        ++calls;
    }
    return calls == 0 ? 0 : (total + calls - 1) / calls;
}

// 使い方を表示する
void print_usage() {
    std::cerr << "usage:\n"
              << "  kadoka_regression_10x10 run <profile-id> <out.json> --packages <dir> [--fixtures <dir>] [--max-pairs N]\n"
              << "  kadoka_regression_10x10 write-fixtures <dir> --packages <dir>\n"
              << "  kadoka_regression_10x10 opening <out.json>\n";
}

}  // namespace

int main(int argc, char** argv) {
    try {
        std::vector<std::string> args(argv + 1, argv + argc);
        if (args.empty()) {
            print_usage();
            return 1;
        }
        auto option = [&args](const std::string& name) -> std::optional<std::string> {
            for (std::size_t i = 0; i + 1 < args.size(); ++i) {
                if (args[i] == name) return args[i + 1];
            }
            return std::nullopt;
        };
        const OpeningArtifact opening = generate_opening_artifact_10x10_v1();
        const std::string mode = args[0];
        if (mode == "opening" && args.size() >= 2) {
            std::ofstream out(args[1], std::ios::binary | std::ios::trunc);
            out << opening_artifact_json(opening);
            return 0;
        }
        const auto packages = option("--packages");
        if (!packages) {
            print_usage();
            return 1;
        }
        RegressionSuiteOptions options;
        options.packages_dir = *packages;
        const std::string kadoka_manifest = (std::filesystem::path(*packages) / "obake_kadoka" / "manifest.json").string();
        const std::string maru_manifest = (std::filesystem::path(*packages) / "obake_maru" / "manifest.json").string();
        const std::string kadoka_trace = behavior_trace_json(trace_obake_behavior(
            kadoka_manifest, RegressionFamily::ObakeKadoka, opening, options.behavior_positions, options.behavior_calls, 4242));
        const std::string maru_trace = behavior_trace_json(trace_obake_behavior(
            maru_manifest, RegressionFamily::ObakeMaru, opening, options.behavior_positions, options.behavior_calls, 4242));

        if (mode == "write-fixtures" && args.size() >= 2) {
            std::filesystem::create_directories(args[1]);
            std::ofstream(std::filesystem::path(args[1]) / "obake_behavior_kadoka.json", std::ios::binary) << kadoka_trace;
            std::ofstream(std::filesystem::path(args[1]) / "obake_behavior_maru.json", std::ios::binary) << maru_trace;
            return 0;
        }
        if (mode != "run" || args.size() < 3) {
            print_usage();
            return 1;
        }
        if (const auto cap = option("--max-pairs")) options.max_pairs = static_cast<std::size_t>(std::stoull(*cap));
        if (const auto env = option("--env")) options.execution_environment = *env;
        std::optional<bool> kadoka_fixture;
        std::optional<bool> maru_fixture;
        if (const auto dir = option("--fixtures")) {
            const auto kadoka_text = read_file(std::filesystem::path(*dir) / "obake_behavior_kadoka.json");
            const auto maru_text = read_file(std::filesystem::path(*dir) / "obake_behavior_maru.json");
            if (kadoka_text) kadoka_fixture = *kadoka_text == kadoka_trace;
            if (maru_text) maru_fixture = *maru_text == maru_trace;
        }

        const std::string profile = args[1];
        RegressionReport report;
        if (profile == kProfileSimpleLightweight) {
            options.resources.allocations_per_think =
                measure_allocations_per_think((std::filesystem::path(*packages) / "simple_learning" / "manifest.json").string(), opening);
            report = run_simple_lightweight_suite(options, opening);
        } else if (profile == kProfileObakeCharacter) {
            report = run_obake_character_suite(options, opening, kadoka_fixture, maru_fixture);
        } else if (profile == kProfileEvaluateStandard) {
            report = run_evaluate_standard_suite(options);
        } else {
            std::cerr << "unknown profile: " << profile << "\n";
            return 1;
        }
        write_regression_report_immutable(args[2], report);
        std::cout << "profile=" << report.profile_id << " gate=" << gate_verdict_name(report.gate.verdict)
                  << " result_fingerprint=" << report.result_fingerprint << "\n";
        for (const std::string& reason : report.gate.reasons) std::cout << "  " << reason << "\n";
        switch (report.gate.verdict) {
        case GateVerdict::Pass: return 0;
        case GateVerdict::Fail: return 2;
        case GateVerdict::Undetermined: return 3;
        default: return 4;
        }
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << "\n";
        return 1;
    }
}
