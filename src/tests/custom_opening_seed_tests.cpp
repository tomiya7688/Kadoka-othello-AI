#include "kadoka_othello/custom_opening_seed.hpp"

#include <algorithm>
#include <exception>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/rules.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::custom_book;

namespace {

// 関数が指定の例外を投げることを確かめる
template <typename Ex, typename Fn>
void expect_throw(Fn fn) {
    bool thrown = false;
    try {
        fn();
    } catch (const Ex&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

// リポジトリ内の seed fixture を丸ごと読む
std::string read_fixture() {
    std::ifstream in(std::string(KADOKA_REPO_ROOT) + "/evaluation/opening-seed/seed_routes_v1.json");
    KADOKA_REQUIRE(in.good());
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// 盤面の文字列（行優先の . B W）から盤面を作る
Board board_from_string(std::size_t n, const std::string& text) {
    Board board(n);
    for (std::size_t r = 0; r < n; ++r) {
        for (std::size_t c = 0; c < n; ++c) {
            const char ch = text[r * n + c];
            const Cell cell = ch == 'B' ? Cell::Black : (ch == 'W' ? Cell::White : Cell::Empty);
            board.set(Position{r, c}, cell);
        }
    }
    return board;
}

// 座標を列挙した手順（例 d3）を、転置した座標の手順にする（盤面の転置と同じ写像）
std::string transpose_coordinate(const std::string& text) {
    // 列の文字（a–h）が行の番号に、行の番号（1–8）が列の文字になる
    std::string out = "??";
    out[0] = static_cast<char>('a' + (text[1] - '1'));
    out[1] = static_cast<char>('1' + (text[0] - 'a'));
    return out;
}

// 転置した route を元の route と同じ構造で作る（親の参照は _t を付ける）
SeedRoute transposed(const SeedRoute& route) {
    SeedRoute out = route;
    out.route_id = route.route_id + "_t";
    if (route.parent_route_id) {
        out.parent_route_id = *route.parent_route_id + "_t";
    }
    for (auto& move : out.transcript) {
        move = transpose_coordinate(move);
    }
    return out;
}

// 文字列の中の最初の一致を置き換える（改変 fixture を作るため）
std::string replace_once(std::string text, const std::string& from, const std::string& to) {
    const std::size_t at = text.find(from);
    KADOKA_REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

// 3 入口が fixture として読み込め、route の種類と親子が正しい
void test_fixture_loads_three_entries_and_branches() {
    const SeedRouteFile file = parse_seed_routes(read_fixture());
    KADOKA_REQUIRE(file.book_id == "kadoka_specific_seed_synthetic_v1");
    KADOKA_REQUIRE(file.provenance == "synthetic_fixture");
    KADOKA_REQUIRE(file.routes.size() == 5);
    const auto entries = std::count_if(file.routes.begin(), file.routes.end(), [](const SeedRoute& r) {
        return r.kind == SeedRouteKind::Entry;
    });
    KADOKA_REQUIRE(entries == 3);
    const SeedRoute& branch = find_seed_route(file, "r4_ushi_teijo");
    KADOKA_REQUIRE(branch.kind == SeedRouteKind::Branch);
    KADOKA_REQUIRE(branch.parent_route_id.has_value() && *branch.parent_route_id == "r2_ushi");
    KADOKA_REQUIRE(file.seed_checksum.rfind("sha256:", 0) == 0);
}

// 全 route の全手順が初期局面から合法手として replay できる
void test_every_route_replays_legally() {
    const SeedRouteFile file = parse_seed_routes(read_fixture());
    for (const SeedRoute& route : file.routes) {
        const auto steps = replay_route(route, file.rules);
        KADOKA_REQUIRE(steps.size() == route.transcript.size());
        KADOKA_REQUIRE(steps.front().ply == 1);
        KADOKA_REQUIRE(steps.front().side == Player::Black);
    }
}

// 牛定石への固定応答（白大量取り）は、その局面で白の合法手のうち反転数が最大の手になっている
void test_white_branch_replies_are_max_flip() {
    const SeedRouteFile file = parse_seed_routes(read_fixture());
    const std::vector<std::string> branch_ids = {"r4_ushi_teijo", "r5_tobidashi_ushi"};
    for (const std::string& id : branch_ids) {
        const SeedRoute& route = find_seed_route(file, id);
        const auto steps = replay_route(route, file.rules);
        const ReplayStep& reply = steps.back();
        KADOKA_REQUIRE(reply.side == Player::White);
        // 最後の手の直前の盤面を再現する
        Board before = board_from_string(8, "........" "........" "........" "...WB..." "...BW..." "........" "........" "........");
        for (std::size_t i = 0; i + 1 < steps.size(); ++i) {
            KADOKA_REQUIRE(rules::apply_move(before, steps[i].move, steps[i].side));
        }
        const std::size_t played = rules::flips_for_move(before, reply.move, Player::White).size();
        for (const Position legal : rules::legal_moves(before, Player::White)) {
            KADOKA_REQUIRE(rules::flips_for_move(before, legal, Player::White).size() <= played);
        }
    }
}

// 転置した route だけの文書も、元の文書と同じ正準形の局面と固定手になる（対称形を重複登録しない）
// 初期局面は転置で自分自身に写るため、白番の route（初期局面の後の相手の手から始まる）だけで確かめる
void test_transposed_routes_normalize_to_same_entries() {
    const SeedRouteFile full = parse_seed_routes(read_fixture());
    SeedRouteFile file = full;
    file.routes.clear();
    for (const SeedRoute& route : full.routes) {
        if (route.ai_side == Player::White) {
            file.routes.push_back(route);
        }
    }
    KADOKA_REQUIRE(file.routes.size() == 3);
    SeedRouteFile mirrored = file;
    mirrored.routes.clear();
    for (const SeedRoute& route : file.routes) {
        mirrored.routes.push_back(transposed(route));
    }
    auto as_set = [](const std::vector<SourceEntry>& entries) {
        std::vector<std::string> out;
        for (const SourceEntry& e : entries) {
            out.push_back(serialize_position_identity(e.position) + "|" + std::to_string(e.fixed_move.row) + "," +
                          std::to_string(e.fixed_move.col));
        }
        std::sort(out.begin(), out.end());
        return out;
    };
    KADOKA_REQUIRE(as_set(build_seed_source_entries(mirrored)) == as_set(build_seed_source_entries(file)));
}

// 同じ初期局面に別の固定手を持つ転置コピーを足すと、局面の固定手が食い違うので拒否する
void test_mirrored_copy_added_to_original_conflicts() {
    const SeedRouteFile file = parse_seed_routes(read_fixture());
    SeedRouteFile combined = file;
    combined.routes.push_back(transposed(find_seed_route(file, "r1_nousagi")));
    expect_throw<std::invalid_argument>([&] { (void)build_seed_source_entries(combined); });
}

// 3 入口と 2 分岐の entry が、ai_side の手だけ runtime book に登録される
void test_book_registers_ai_side_moves_of_all_routes() {
    const SeedRouteFile file = parse_seed_routes(read_fixture());
    const RuntimeBook book = build_seed_runtime_book(file, "test", 1);
    KADOKA_REQUIRE(!book.entries.empty());
    for (const SeedRoute& route : file.routes) {
        for (const ReplayStep& step : replay_route(route, file.rules)) {
            if (step.side != route.ai_side) continue;
            const CanonicalPositionIdentity canon = canonicalize_position_identity(step.before);
            KADOKA_REQUIRE(book.entries.count(serialize_position_identity(canon.canonical)) == 1);
        }
    }
}

// route_id 単位の回帰: 各 route の全 ai_side 手が lookup で同じ手に戻る（対称形を含む）
void test_route_regression_by_id_hits_fixed_moves() {
    const SeedRouteFile file = parse_seed_routes(read_fixture());
    const RuntimeBook book = build_seed_runtime_book(file, "test", 1);
    for (const SeedRoute& route : file.routes) {
        for (const ReplayStep& step : replay_route(route, file.rules)) {
            if (step.side != route.ai_side) continue;
            const Board board = board_from_string(8, step.before.board);
            const CustomLookupResult hit = lookup_runtime_book(book, board, step.side, file.rules);
            KADOKA_REQUIRE(hit.kind == CustomLookupKind::Hit);
            KADOKA_REQUIRE(hit.move == step.move);
        }
    }
}

// 1 手だけ改変した fixture（非合法手）を validator が拒否する
void test_tampered_illegal_move_is_rejected() {
    const std::string text = replace_once(read_fixture(), "\"d2\"]", "\"h8\"]");
    expect_throw<std::invalid_argument>([&] { (void)parse_seed_routes(text); });
}

// 同じ初期局面で別の固定手を持つ route は、合流の固定手の食い違いとして拒否する
void test_conflicting_fixed_move_at_merge_is_rejected() {
    SeedRouteFile file = parse_seed_routes(read_fixture());
    SeedRoute conflict;
    conflict.route_id = "r9_conflict";
    conflict.kind = SeedRouteKind::Entry;
    conflict.label = "衝突の検査用（合成）";
    conflict.ai_side = Player::Black;
    conflict.transcript = {"f5"};
    file.routes.push_back(conflict);
    expect_throw<std::invalid_argument>([&] { (void)build_seed_source_entries(file); });
}

// route 報告は手数と同じ行数になり、正準形の hash を含む。seed book の版は content_checksum で決まる
void test_reports_show_route_steps_and_book_version() {
    const SeedRouteFile file = parse_seed_routes(read_fixture());
    const SeedRoute& route = find_seed_route(file, "r1_nousagi");
    const std::string report = format_route_report(route, file.rules);
    KADOKA_REQUIRE(report.find("route=r1_nousagi kind=entry") == 0);
    KADOKA_REQUIRE(report.find("ply=1 side=B move=d3 position_hash=") != std::string::npos);
    KADOKA_REQUIRE(std::count(report.begin(), report.end(), '\n') == static_cast<long>(route.transcript.size() + 1));

    const RuntimeBook book = build_seed_runtime_book(file, "test", 1);
    const std::string book_report = format_seed_book_report(file, book);
    KADOKA_REQUIRE(book_report.find("content_checksum=sha256:") != std::string::npos);
    KADOKA_REQUIRE(book_report.find("seed_checksum=sha256:") != std::string::npos);
    KADOKA_REQUIRE(book_report.find("version=kadoka_specific_seed_synthetic_v1@g1#sha256:") != std::string::npos);
    // 同じ入力なら同じ版になる
    const RuntimeBook again = build_seed_runtime_book(file, "test", 1);
    KADOKA_REQUIRE(again.content_checksum == book.content_checksum);
    require_pinned_version(again, book.content_checksum);
}

// 未知の書式の版・未知のキー・不正な ai_side を拒否する（fail closed）
void test_unknown_format_key_and_side_are_rejected() {
    const std::string text = read_fixture();
    expect_throw<std::invalid_argument>([&] {
        (void)parse_seed_routes(replace_once(text, "kadoka.seed_opening_routes.v1", "kadoka.seed_opening_routes.v9"));
    });
    expect_throw<std::invalid_argument>([&] {
        (void)parse_seed_routes(replace_once(text, "\"provenance\"", "\"unknown_key\": 1, \"provenance\""));
    });
    expect_throw<std::invalid_argument>([&] {
        (void)parse_seed_routes(replace_once(text, "\"ai_side\": \"W\",\n      \"transcript\": [\"d3\", \"c3\"]",
                                             "\"ai_side\": \"X\",\n      \"transcript\": [\"d3\", \"c3\"]"));
    });
}

}  // namespace

int main() {
    try {
        test_fixture_loads_three_entries_and_branches();
        test_every_route_replays_legally();
        test_white_branch_replies_are_max_flip();
        test_transposed_routes_normalize_to_same_entries();
        test_mirrored_copy_added_to_original_conflicts();
        test_book_registers_ai_side_moves_of_all_routes();
        test_route_regression_by_id_hits_fixed_moves();
        test_tampered_illegal_move_is_rejected();
        test_conflicting_fixed_move_at_merge_is_rejected();
        test_reports_show_route_steps_and_book_version();
        test_unknown_format_key_and_side_are_rejected();
    } catch (const std::exception& ex) {
        std::cerr << "custom_opening_seed_tests failed: " << ex.what() << '\n';
        return 1;
    }
    std::cout << "custom_opening_seed_tests passed\n";
    return 0;
}
