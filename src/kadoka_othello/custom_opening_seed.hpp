#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/custom_opening_book.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::custom_book {

// seed route 文書の書式の識別子（Issue #65）
inline constexpr const char* kSeedOpeningRoutesFormat = "kadoka.seed_opening_routes.v1";

/*
{
  "責務": { "SeedRouteKind": "seed route が入口か、入口の後の分岐かを表す（#65）" },
  "処理": [
    "entry は初期局面から始まる入口。親を持たない",
    "branch は親 route の transcript を接頭辞に持つ分岐。親を必ず指す"
  ]
}
*/
enum class SeedRouteKind : std::uint8_t {
    Entry,
    Branch,
};

/*
{
  "責務": { "SeedRoute": "座標 transcript を正本にした seed の 1 route（#65）" },
  "フィールド": {
    "route_id": "route の識別子（文書内で一意）",
    "kind": "entry（入口）または branch（分岐）",
    "label": "人が読むための名前。定石名ではなく合成 fixture の名前を書く",
    "parent_route_id": "branch の親 route の識別子（entry は無し）",
    "ai_side": "book が手を固定する側（B か W）。この側の手だけが entry になり、相手の手は経路をたどるための入力",
    "transcript": "初期局面からの座標列（例 d3・c4）。黒番から始まり、手番は交互に変わる"
  },
  "補足": [
    "パス（手番の飛ばし）は表現しない。手番に合法手が無い局面が続く transcript は拒否する",
    "同じ局面で手番が ai_side の route が固定する手は 1 つに定まる。相手の手の違いは別の局面になり、分岐として並ぶ"
  ]
}
*/
struct SeedRoute {
    std::string route_id;
    SeedRouteKind kind{SeedRouteKind::Entry};
    std::string label;
    std::optional<std::string> parent_route_id;
    Player ai_side{Player::Black};
    std::vector<std::string> transcript;
};

/*
{
  "責務": { "SeedRouteFile": "seed route 文書の全体。読み込み時に検査済みの値だけを持つ（#65）" },
  "フィールド": {
    "book_id": "seed book の識別子",
    "rules": "勝敗規則。全 route はこの規則で replay する",
    "provenance": "由来の表示。合成 fixture の文書は synthetic_fixture と書く",
    "routes": "route の一覧（文書の出現順）",
    "seed_checksum": "文書の本文（テキスト全体）の sha256。sha256:<64桁>"
  }
}
*/
struct SeedRouteFile {
    std::string book_id;
    RulesetIdentity rules;
    std::string provenance;
    std::vector<SeedRoute> routes;
    std::string seed_checksum;
};

/*
{
  "責務": { "ReplayStep": "transcript の 1 手を replay した結果。手の前の局面を持つ（#65）" },
  "フィールド": {
    "ply": "手数（1 始まり）",
    "side": "この手を打つ手番",
    "move": "元の盤面の座標での手",
    "before": "この手を打つ前の局面の同一性（正準形ではない）"
  }
}
*/
struct ReplayStep {
    std::size_t ply{0};
    Player side{Player::Black};
    Position move{};
    PositionIdentity before;
};

/*
{
  "責務": { "parse_seed_routes": "seed route 文書の JSON を厳密に読み、replay の検査まで行う（fail closed）（#65）" },
  "処理": [
    "parse_json_strict で読み、未知のキー・型の不一致・書式の版違いを拒否する",
    "validate_seed_routes で route 間の整合（親子・識別子の重複・合流の固定手）と全手順の replay を検査する",
    "seed_checksum を本文の sha256 で作る"
  ],
  "引数": { "text": "JSON 文字列" },
  "戻り値": { "SeedRouteFile": "検査済みの seed route 文書" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "書式・型・整合・replay のいずれかが不正な時" }
}
*/
[[nodiscard]] SeedRouteFile parse_seed_routes(std::string_view text);

/*
{
  "責務": { "replay_route": "route の transcript を初期局面から合法手として replay する（validator の中心）（#65）" },
  "処理": [
    "標準の初期局面から黒番で始める",
    "各座標が盤内で、手番の合法手であることを確かめる。非合法なら拒否する",
    "手ごとに手の前の局面と手番を記録し、手番を交代する"
  ],
  "引数": {
    "route": "検査する route",
    "rules": "勝敗規則"
  },
  "戻り値": { "vector<ReplayStep>": "手ごとの記録（transcript と同じ長さ）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "座標の形式不正、盤外、非合法手、空の transcript のいずれか" }
}
*/
[[nodiscard]] std::vector<ReplayStep> replay_route(const SeedRoute& route, RulesetIdentity rules);

/*
{
  "責務": { "validate_seed_routes": "route 文書の整合を検査する。replay と合流の固定手の一致を確かめる（#65）" },
  "処理": [
    "route_id の空と重複を拒否する",
    "branch は親を必ず持ち、親の transcript を接頭辞に持ち、ai_side が親と同じことを確かめる",
    "各 route を replay_route で検査する",
    "build_seed_source_entries を呼び、同一の正準形の局面で固定手が食い違えば拒否する"
  ],
  "引数": { "file": "検査する seed route 文書" },
  "戻り値": { "なし": "検査が通った時だけ正常に返る" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上記のいずれかに当たった時" }
}
*/
void validate_seed_routes(const SeedRouteFile& file);

/*
{
  "責務": { "build_seed_source_entries": "全 route の各局面を source entry にする。対称形は正準形に寄せ、同じ局面は 1 件にまとめる（#65）" },
  "処理": [
    "各 route を replay し、手番が ai_side の手だけについて、手の前の局面の正準形と、正準形の座標での固定手を作る",
    "同じ正準形の局面が既にあり固定手が同じなら、lineage_ids に route を足して 1 件のままにする",
    "同じ正準形の局面で固定手が違えば拒否する（seed 同士の衝突）"
  ],
  "引数": { "file": "検査済みの seed route 文書" },
  "戻り値": { "vector<SourceEntry>": "seed_locked の source entry の一覧（entry_id は出現順の連番）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "replay 不正、または合流の固定手が食い違う時" }
}
*/
[[nodiscard]] std::vector<SourceEntry> build_seed_source_entries(const SeedRouteFile& file);

/*
{
  "責務": { "build_seed_runtime_book": "seed route 文書から runtime book を作る（#65）" },
  "処理": [
    "build_seed_source_entries で source entry を作る",
    "見出し（book_id・seed_checksum・規則・盤面サイズ 8）を入れて compile_runtime_book に渡す"
  ],
  "引数": {
    "file": "検査済みの seed route 文書",
    "code_version": "book を作ったコードの版",
    "generation": "世代番号"
  },
  "戻り値": { "RuntimeBook": "検査済みの runtime book" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "compile の検査に落ちた時" }
}
*/
[[nodiscard]] RuntimeBook build_seed_runtime_book(const SeedRouteFile& file, const std::string& code_version,
                                                  std::uint64_t generation);

/*
{
  "責務": { "format_route_report": "route を人が読む手順と、手ごとの正準局面の hash の表にする（#65）" },
  "処理": [
    "1 行目に route_id・kind・label を書く",
    "手ごとに手数・手番・座標・正準形の局面の hash（16 桁の 16 進数）を 1 行で書く"
  ],
  "引数": { "route": "表にする route", "rules": "勝敗規則" },
  "戻り値": { "string": "改行区切りの表。末尾は改行" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "replay に失敗した時" }
}
*/
[[nodiscard]] std::string format_route_report(const SeedRoute& route, RulesetIdentity rules);

/*
{
  "責務": { "format_seed_book_report": "seed book の版（hash と version）を出力する（#65）" },
  "処理": [
    "book_id・generation・seed_checksum・content_checksum・version の label・entry 数を 1 項目ずつ書く"
  ],
  "引数": {
    "file": "検査済みの seed route 文書",
    "book": "file から作った runtime book"
  },
  "戻り値": { "string": "key=value の行の並び。末尾は改行" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string format_seed_book_report(const SeedRouteFile& file, const RuntimeBook& book);

/*
{
  "責務": { "find_seed_route": "route_id で route を探す（回帰 test の単位）（#65）" },
  "引数": { "file": "検査済みの seed route 文書", "route_id": "探す識別子" },
  "戻り値": { "SeedRoute": "見つかった route への参照" },
  "エラー": { "std::invalid_argument": "無い route_id の時" }
}
*/
[[nodiscard]] const SeedRoute& find_seed_route(const SeedRouteFile& file, std::string_view route_id);

}  // namespace kadoka::othello::custom_book
