#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "kadoka_othello/package.hpp"
#include "kadoka_othello/package_import.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

namespace fs = std::filesystem;

/*
{
  "責務": { "make_work_dir": "テストごとに空の作業ディレクトリを作る" },
  "処理": ["temp 配下に一意な名前のディレクトリを作る", "既存なら消して作り直す"],
  "引数": { "name": "作業ディレクトリの識別名" },
  "戻り値": { "path": "作成した作業ディレクトリ" },
  "副作用": { "temp 配下": "同名の既存ディレクトリを削除する" }
}
*/
fs::path make_work_dir(const std::string& name) {
    fs::path dir = kadoka::othello::test::temp_root() / ("kadoka_import_test_" + name);
    fs::remove_all(dir);
    fs::create_directories(dir);
    return dir;
}

/*
{
  "責務": { "write_text": "テスト用の source ファイルを書く" },
  "処理": ["ファイルを開く", "本文を書く"],
  "引数": { "path": "書き出す先", "body": "本文" },
  "戻り値": { "path": "書いたファイルの path" },
  "エラー": { "std::runtime_error": "ファイルを開けない" }
}
*/
fs::path write_text(const fs::path& path, const std::string& body) {
    std::ofstream out(path);
    if (!out) throw std::runtime_error("cannot write test file: " + path.string());
    out << body;
    return path;
}

AIPackageImportRequest make_request(const fs::path& source, const fs::path& destination, bool copy_source) {
    AIPackageImportRequest request;
    request.source_path = source.string();
    request.destination_directory = destination.string();
    request.id = "test.import";
    request.name = "Import Test";
    request.interface_type = AIPackageInterface::ExternalProcess;
    request.copy_source = copy_source;
    return request;
}

/*
{
  "責務": { "test_copy_source_true_entry_resolves": "copy_source=true の manifest entry が package 内で解決し、load できることを確かめる" },
  "処理": [
    "source を作って import する",
    "manifest を load し entry を source_directory 基準で解決する",
    "解決先が package 内の copy を指すことを確かめる"
  ],
  "副作用": { "temp 配下": "作業ディレクトリを作る" },
  "エラー": { "テスト失敗": "KADOKA_REQUIRE に違反した時 std::runtime_error を投げる" }
}
*/
void test_copy_source_true_entry_resolves() {
    const fs::path dir = make_work_dir("copy_true");
    const fs::path source = write_text(dir / "engine.sh", "#!/bin/sh\n");
    const fs::path package = dir / "package";

    const std::string manifest_path = import_ai_package(make_request(source, package, true));
    const AIPackageManifest manifest = load_ai_manifest(manifest_path);

    const fs::path resolved = fs::path(manifest.source_directory) / manifest.entry;
    KADOKA_REQUIRE(manifest.entry == "engine.sh");
    KADOKA_REQUIRE(fs::exists(resolved));
    KADOKA_REQUIRE(fs::equivalent(resolved, package / "engine.sh"));
}

/*
{
  "責務": { "test_copy_source_false_entry_resolves": "copy_source=false の manifest entry が元の source に解決し、load できることを確かめる" },
  "処理": [
    "source を作り copy_source=false で import する",
    "manifest を load し entry が絶対 path の source であることを確かめる",
    "entry の解決先が存在することを確かめる"
  ],
  "副作用": { "temp 配下": "作業ディレクトリを作る" },
  "エラー": { "テスト失敗": "KADOKA_REQUIRE に違反した時 std::runtime_error を投げる" }
}
*/
void test_copy_source_false_entry_resolves() {
    const fs::path dir = make_work_dir("copy_false");
    const fs::path source = write_text(dir / "engine.sh", "#!/bin/sh\n");
    const fs::path package = dir / "package";

    const std::string manifest_path = import_ai_package(make_request(source, package, false));
    const AIPackageManifest manifest = load_ai_manifest(manifest_path);

    KADOKA_REQUIRE(fs::path(manifest.entry).is_absolute());
    KADOKA_REQUIRE(fs::equivalent(manifest.entry, source));
    KADOKA_REQUIRE(fs::is_regular_file(manifest.entry));
    KADOKA_REQUIRE(!fs::exists(package / "engine.sh"));
}

/*
{
  "責務": { "test_missing_source_is_rejected_without_manifest": "存在しない source では成功扱いにせず、manifest を作らない" },
  "処理": [
    "存在しない source で copy_source=false の import を試す",
    "例外が出ることを確かめる",
    "manifest.json が作られていないことを確かめる"
  ],
  "副作用": { "temp 配下": "作業ディレクトリを作る" },
  "エラー": { "テスト失敗": "KADOKA_REQUIRE に違反した時 std::runtime_error を投げる" }
}
*/
void test_missing_source_is_rejected_without_manifest() {
    const fs::path dir = make_work_dir("missing");
    const fs::path package = dir / "package";

    bool threw = false;
    try {
        import_ai_package(make_request(dir / "absent.sh", package, false));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
    KADOKA_REQUIRE(!fs::exists(package / "manifest.json"));
}

/*
{
  "責務": { "test_directory_source_is_rejected": "通常ファイルでない source（ディレクトリ）を拒否する" },
  "処理": ["ディレクトリを source にして import を試す", "例外が出ることを確かめる"],
  "副作用": { "temp 配下": "作業ディレクトリを作る" },
  "エラー": { "テスト失敗": "KADOKA_REQUIRE に違反した時 std::runtime_error を投げる" }
}
*/
void test_directory_source_is_rejected() {
    const fs::path dir = make_work_dir("directory");
    const fs::path source_dir = dir / "not_a_file";
    fs::create_directories(source_dir);

    bool threw = false;
    try {
        import_ai_package(make_request(source_dir, dir / "package", false));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

}  // namespace

int main() {
    try {
        test_copy_source_true_entry_resolves();
        test_copy_source_false_entry_resolves();
        test_missing_source_is_rejected_without_manifest();
        test_directory_source_is_rejected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "package import tests: OK\n";
    return 0;
}
