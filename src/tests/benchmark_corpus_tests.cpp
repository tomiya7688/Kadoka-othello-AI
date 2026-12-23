#include <cstddef>
#include <fstream>
#include <functional>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/benchmark_corpus.hpp"
#include "kadoka_othello/data_roles.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::benchmark;

namespace {

/*
{
  "責務": { "read_text_file": "テキストファイルを丸ごと読む" },
  "引数": { "path": "読むファイルの場所" },
  "戻り値": { "string": "ファイルの内容" },
  "エラー": { "runtime_error": "開けない時" },
  "副作用": "なし"
}
*/
std::string read_text_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("ファイルを開けない: " + path);
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

/*
{
  "責務": { "expect_throw": "関数が例外を投げることを確かめる" },
  "引数": {
    "action": "実行する処理",
    "label": "失敗時に出す説明"
  },
  "エラー": { "runtime_error": "例外が投げられなかった時" },
  "副作用": "なし"
}
*/
void expect_throw(const std::function<void()>& action, const std::string& label) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("例外が投げられるべき箇所で投げられなかった: " + label);
}

/*
{
  "責務": { "corpus_file_text": "リポジトリの固定 corpus ファイルの内容を読む" },
  "戻り値": { "string": "corpus の JSON 全文" },
  "エラー": { "runtime_error": "ファイルを開けない時" },
  "副作用": "なし"
}
*/
std::string corpus_file_text() {
    // Windows の autocrlf 付き checkout では行末が CRLF になるため、LF に揃えてから比べる
    std::string text = read_text_file(std::string(KADOKA_REPO_ROOT) + "/evaluation/benchmark-corpus/benchmark_corpus_v1.json");
    std::string normalized;
    normalized.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;
        normalized.push_back(text[i]);
    }
    return normalized;
}

/*
{
  "責務": { "test_generation_is_deterministic": "同じ seed から、同じ並びと内容の corpus が作られ、契約を満たすことを確かめる" },
  "処理": [
    "2 回生成して、直列化の結果が一致することを確かめる",
    "生成した corpus を verify_benchmark_corpus で確かめる"
  ],
  "副作用": "なし"
}
*/
void test_generation_is_deterministic() {
    const std::vector<BenchmarkEntry> first = generate_benchmark_corpus();
    const std::vector<BenchmarkEntry> second = generate_benchmark_corpus();
    KADOKA_REQUIRE(serialize_benchmark_corpus(first) == serialize_benchmark_corpus(second));
    verify_benchmark_corpus(first);
}

/*
{
  "責務": { "test_committed_file_matches_generator": "リポジトリの corpus ファイルが、生成結果と 1 バイトも違わないことを確かめる" },
  "処理": ["生成結果を直列化した文字列と、evaluation/benchmark-corpus の JSON を比べる"],
  "副作用": "なし"
}
*/
void test_committed_file_matches_generator() {
    const std::string expected = serialize_benchmark_corpus(generate_benchmark_corpus());
    KADOKA_REQUIRE(corpus_file_text() == expected);
}

/*
{
  "責務": { "test_parse_roundtrip_and_verify": "固定ファイルを読み直し、直列化すると元の文字列に戻り、契約を満たすことを確かめる" },
  "処理": [
    "ファイルを parse し、直列化の結果がファイルと一致することを確かめる",
    "読んだ局面を verify_benchmark_corpus で確かめる"
  ],
  "副作用": "なし"
}
*/
void test_parse_roundtrip_and_verify() {
    const std::string text = corpus_file_text();
    const std::vector<BenchmarkEntry> entries = parse_benchmark_corpus(text);
    KADOKA_REQUIRE(serialize_benchmark_corpus(entries) == text);
    verify_benchmark_corpus(entries);
}

/*
{
  "責務": { "test_coverage_and_exact_subset": "盤サイズ 3 種・全分類の網羅と、exact annotation の付与範囲を確かめる" },
  "処理": [
    "盤サイズは 6・8・10 の 3 種だけ",
    "10x10 には exact annotation が無く、一辺 8 以下で空きマスが 12 以下の局面には必ず付く"
  ],
  "副作用": "なし"
}
*/
void test_coverage_and_exact_subset() {
    const std::vector<BenchmarkEntry> entries = parse_benchmark_corpus(corpus_file_text());
    std::set<std::size_t> sizes;
    std::size_t exact_count = 0;
    for (const BenchmarkEntry& entry : entries) {
        sizes.insert(entry.board.size());
        const std::size_t empties = entry.board.size() * entry.board.size() -
                                    entry.board.count(Cell::Black) - entry.board.count(Cell::White);
        const bool should_have_exact = entry.board.size() <= 8 && empties <= kExactEmptiesLimit;
        KADOKA_REQUIRE(should_have_exact == entry.exact.has_value());
        if (entry.exact) {
            ++exact_count;
        }
    }
    KADOKA_REQUIRE((sizes == std::set<std::size_t>{6, 8, 10}));
    KADOKA_REQUIRE(exact_count > 0);
}

/*
{
  "責務": { "test_tampered_entries_are_rejected": "tags・feature・安全手・exact・ID の改ざんと、形式の違反が検出されることを確かめる" },
  "処理": [
    "正しい corpus を 1 件ずつ壊し、verify か parse が例外を投げることを確かめる"
  ],
  "副作用": "なし"
}
*/
void test_tampered_entries_are_rejected() {
    const std::vector<BenchmarkEntry> base = parse_benchmark_corpus(corpus_file_text());
    KADOKA_REQUIRE(!base.empty());

    std::vector<BenchmarkEntry> dropped_tag = base;
    dropped_tag[0].tags.erase(dropped_tag[0].tags.begin());
    expect_throw([&] { verify_benchmark_corpus(dropped_tag); }, "tags の改ざん");

    std::vector<BenchmarkEntry> wrong_feature = base;
    wrong_feature[0].feature.mobility_side += 1;
    expect_throw([&] { verify_benchmark_corpus(wrong_feature); }, "feature の改ざん");

    std::vector<BenchmarkEntry> wrong_moves = base;
    if (!wrong_moves[0].move_split.safe_moves.empty()) {
        wrong_moves[0].move_split.safe_moves.pop_back();
    } else {
        wrong_moves[0].move_split.unsafe_moves.pop_back();
    }
    expect_throw([&] { verify_benchmark_corpus(wrong_moves); }, "安全手・危険手の改ざん");

    std::size_t exact_index = base.size();
    for (std::size_t i = 0; i < base.size(); ++i) {
        if (base[i].exact) {
            exact_index = i;
            break;
        }
    }
    KADOKA_REQUIRE(exact_index < base.size());
    std::vector<BenchmarkEntry> wrong_exact = base;
    wrong_exact[exact_index].exact->disc_difference += 2;
    expect_throw([&] { verify_benchmark_corpus(wrong_exact); }, "exact の改ざん");

    std::vector<BenchmarkEntry> duplicate_id = base;
    duplicate_id[1].id = duplicate_id[0].id;
    expect_throw([&] { verify_benchmark_corpus(duplicate_id); }, "ID の重複");

    std::vector<BenchmarkEntry> missing_quota = base;
    missing_quota.pop_back();
    expect_throw([&] { verify_benchmark_corpus(missing_quota); }, "枠の欠落");

    const std::string text = corpus_file_text();
    std::string bad_cell = text;
    const std::size_t rows_at = bad_cell.find("\"rows\":[\"");
    KADOKA_REQUIRE(rows_at != std::string::npos);
    bad_cell[rows_at + 9] = 'X';
    expect_throw([&] { static_cast<void>(parse_benchmark_corpus(bad_cell)); }, "盤の不正な文字");
}

/*
{
  "責務": { "test_format_rejects_training_use": "学習に使えると書かれた corpus と、形式名の違う corpus を読まないことを確かめる" },
  "副作用": "なし"
}
*/
void test_format_rejects_training_use() {
    const std::string text = corpus_file_text();
    std::string allowed = text;
    const std::string flag = "\"training_allowed\":false";
    const std::size_t at = allowed.find(flag);
    KADOKA_REQUIRE(at != std::string::npos);
    allowed.replace(at, flag.size(), "\"training_allowed\":true");
    expect_throw([&] { static_cast<void>(parse_benchmark_corpus(allowed)); }, "training_allowed が true");

    std::string wrong_format = text;
    const std::string format = "\"format\":\"kadoka.benchmark_corpus\"";
    wrong_format.replace(wrong_format.find(format), format.size(), "\"format\":\"other\"");
    expect_throw([&] { static_cast<void>(parse_benchmark_corpus(wrong_format)); }, "形式名が違う");
}

/*
{
  "責務": { "test_training_exclusion": "corpus の ID が training 役割に入ると、役割の検査で拒否されることを確かめる" },
  "処理": [
    "benchmark 役割は DataRole::Benchmark",
    "学習の対局と ID が重なれば check_role_disjoint が拒否する",
    "重ならなければ通る"
  ],
  "副作用": "なし"
}
*/
void test_training_exclusion() {
    const std::vector<BenchmarkEntry> entries = parse_benchmark_corpus(corpus_file_text());
    const RoleAssignment benchmark = benchmark_role_assignment(entries);
    KADOKA_REQUIRE(benchmark.role == DataRole::Benchmark);
    KADOKA_REQUIRE(benchmark.game_ids.size() == entries.size());

    RoleAssignment leaked;
    leaked.role = DataRole::Training;
    leaked.game_ids.insert(entries.front().id);
    expect_throw([&] { check_role_disjoint({leaked, benchmark}); }, "学習に corpus の局面が混入");

    RoleAssignment clean;
    clean.role = DataRole::Training;
    clean.game_ids.insert("training-game-not-in-corpus");
    check_role_disjoint({clean, benchmark});
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"generation_is_deterministic", test_generation_is_deterministic},
        {"committed_file_matches_generator", test_committed_file_matches_generator},
        {"parse_roundtrip_and_verify", test_parse_roundtrip_and_verify},
        {"coverage_and_exact_subset", test_coverage_and_exact_subset},
        {"tampered_entries_are_rejected", test_tampered_entries_are_rejected},
        {"format_rejects_training_use", test_format_rejects_training_use},
        {"training_exclusion", test_training_exclusion},
    };

    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[ OK ] " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "[FAIL] " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
