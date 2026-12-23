#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::simple_learning {

// 経路の schema の版の識別子。serialize の出力に入り、parse は別の版を拒否する（#249）
inline constexpr std::string_view kPathHistorySchemaV1 = "kadoka.simple_learning.path_history.v1";

/*
{
  "責務": { "PathStep": "経路の 1 手（着手または pass）を保持する（#249）" },
  "フィールド": {
    "pass": "true なら pass。false なら着手",
    "position": "着手の座標（行・列）。pass の時は {0, 0} に揃える"
  },
  "補足": "手番（誰が指したか）は経路の根の手番と添字の偶奇から決まるため、ここには持たない"
}
*/
struct PathStep {
    bool pass{false};
    Position position{};

    bool operator==(const PathStep& other) const noexcept {
        return pass == other.pass && position == other.position;
    }
    bool operator!=(const PathStep& other) const noexcept { return !(*this == other); }
};

/*
{
  "責務": { "PathHistoryRecord": "盤面の大きさ・根の手番・経路（着手と pass の列）を保持する schema（#249）" },
  "フィールド": {
    "board_size": "盤面の一辺（偶数で 4 以上 32 以下）",
    "root_side": "経路の最初の手番（経路の添字 0 を指す側）",
    "steps": "着手順の経路。添字 i の手は、i が偶数なら root_side、奇数なら相手が指す"
  },
  "補足": [
    "手番は pass を含めて必ず交互になる。pass は『その側に合法手が無い』ことを表す明示の手",
    "手数（ply）は steps の長さで、pass も 1 手として数える",
    "座標で持つため、盤面の一辺が違っても同じ schema で扱える（既存の PathHistory の policy 添字は 10x10 専用）"
  ]
}
*/
struct PathHistoryRecord {
    std::size_t board_size{8};
    Player root_side{Player::Black};
    std::vector<PathStep> steps;

    bool operator==(const PathHistoryRecord& other) const noexcept {
        return board_size == other.board_size && root_side == other.root_side && steps == other.steps;
    }
    bool operator!=(const PathHistoryRecord& other) const noexcept { return !(*this == other); }
};

// 経路の見方。full は全体、last_n は直近 N 手（pass を含む）を見る
enum class PathViewKind {
    kFull,
    kLastN,
};

/*
{
  "責務": { "RouteIdentityOptions": "経路の同一性を作る時の見方（全体か直近 N 手）を保持する（#249）" },
  "フィールド": {
    "view": "全体（kFull）か直近 N 手（kLastN）",
    "last_n": "kLastN の時の N。0 なら空の見方になる。経路より長ければ全手を使う"
  }
}
*/
struct RouteIdentityOptions {
    PathViewKind view{PathViewKind::kFull};
    std::size_t last_n{0};
};

// 経路の同一性を求める hook の型。既定は route_identity を使う（#249）
using RouteIdentityHook = std::function<std::uint64_t(const PathHistoryRecord&)>;

/*
{
  "責務": { "make_empty_path_history": "手を持たない空の経路を作る（empty history、手数 0）（#249）" },
  "処理": [
    "盤面の一辺を is_valid_board_size で確かめる",
    "経路の steps を空にして返す"
  ],
  "引数": {
    "board_size": "盤面の一辺（偶数で 4 以上 32 以下）",
    "root_side": "経路の最初の手番"
  },
  "戻り値": { "PathHistoryRecord": "空の経路" },
  "エラー": { "invalid_argument": "盤面の一辺が受理できない時" }
}
*/
[[nodiscard]] PathHistoryRecord make_empty_path_history(std::size_t board_size, Player root_side);

/*
{
  "責務": { "validate_path_history": "経路の構造（盤面の一辺・座標の範囲・pass の座標）を確かめる（#249）" },
  "処理": [
    "盤面の一辺が受理できる値か確かめる",
    "着手の座標が盤面の内側か確かめる",
    "pass の座標が {0, 0} か確かめる"
  ],
  "引数": { "record": "確かめる経路" },
  "副作用": "なし（問題があれば例外にする）",
  "エラー": { "invalid_argument": "盤面の一辺・座標・pass の表現のいずれかが不正な時" },
  "補足": "合法手かどうかは見ない。合法性は replay_path_history で確かめる"
}
*/
void validate_path_history(const PathHistoryRecord& record);

/*
{
  "責務": { "step_player": "経路の添字 index の手を指す側を、根の手番と偶奇から求める（#249）" },
  "処理": [
    "index が偶数なら root_side を返す",
    "index が奇数なら root_side の相手を返す"
  ],
  "引数": {
    "record": "経路",
    "index": "経路の添字（0 始まり）"
  },
  "戻り値": { "Player": "その手を指す側（pass を含む）" }
}
*/
[[nodiscard]] Player step_player(const PathHistoryRecord& record, std::size_t index);

/*
{
  "責務": { "path_ply": "経路の手数（pass を含む）を返す（#249）" },
  "引数": { "record": "経路" },
  "戻り値": { "size_t": "steps の長さ。空の経路は 0" }
}
*/
[[nodiscard]] std::size_t path_ply(const PathHistoryRecord& record);

/*
{
  "責務": { "path_pass_count": "経路に含まれる pass の数を返す（#249）" },
  "引数": { "record": "経路" },
  "戻り値": { "size_t": "pass の step の数" }
}
*/
[[nodiscard]] std::size_t path_pass_count(const PathHistoryRecord& record);

/*
{
  "責務": { "append_path_step": "経路の末尾に 1 手（着手または pass）を足す（#249）" },
  "処理": [
    "追加後の経路を validate_path_history で確かめる",
    "問題がなければ steps の末尾に足す"
  ],
  "引数": {
    "record": "足す先の経路（問題があれば変更しない）",
    "step": "足す 1 手"
  },
  "副作用": "record の steps が 1 つ増える",
  "エラー": { "invalid_argument": "追加後の経路が不正な時（座標が盤面の外・pass の座標が不正など）" }
}
*/
void append_path_step(PathHistoryRecord& record, const PathStep& step);

/*
{
  "責務": { "path_view": "見方に従って経路の手の列を取り出す（#249）" },
  "処理": [
    "kFull なら全手を順に返す",
    "kLastN なら末尾から last_n 手を、着手順のまま返す（経路より長ければ全手）"
  ],
  "引数": {
    "record": "経路",
    "options": "見方（全体か直近 N 手）"
  },
  "戻り値": { "vector<PathStep>": "見方に含まれる手の列（着手順）" }
}
*/
[[nodiscard]] std::vector<PathStep> path_view(const PathHistoryRecord& record, const RouteIdentityOptions& options);

/*
{
  "責務": { "replay_path_history": "開始局面から経路を指し直し、各手の合法性と pass の条件を確かめて最終局面を返す（#249）" },
  "処理": [
    "経路を validate_path_history で確かめる",
    "開始局面の一辺が経路の board_size と一致するか確かめる",
    "添字順に、着手は is_legal_move（その側）の時だけ apply_move する",
    "pass は、その側に合法手が無い（has_legal_move が false）時だけ受理し、盤面は変えない"
  ],
  "引数": {
    "record": "経路",
    "start": "開始局面（一辺は record.board_size と同じ）"
  },
  "戻り値": { "Board": "経路を指し終えた後の盤面" },
  "エラー": { "invalid_argument": "盤面の一辺が一致しない、非合法な着手、条件に合わない pass のいずれか" }
}
*/
[[nodiscard]] Board replay_path_history(const PathHistoryRecord& record, const Board& start);

/*
{
  "責務": { "serialize_path_history": "経路を版付きの JSON 文字列にする（#249）" },
  "処理": [
    "schema・board_size・root_side・steps の順に JSON を組み立てる",
    "各 step は player（その側）と pass を持つ。着手は row・col、pass は行・列を持たない"
  ],
  "引数": { "record": "経路" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "エラー": { "invalid_argument": "経路が validate_path_history で不正とされる時" },
  "補足": "同じ経路なら必ず同じ文字列になる（決定的）"
}
*/
[[nodiscard]] std::string serialize_path_history(const PathHistoryRecord& record);

/*
{
  "責務": { "parse_path_history": "serialize_path_history の出力を読み、経路に戻す（#249）" },
  "処理": [
    "厳密な JSON として読む",
    "schema が kPathHistorySchemaV1 と一致するか確かめる（別の版は拒否）",
    "各 step の player が step_player と一致するか確かめる",
    "validate_path_history で構造を確かめる"
  ],
  "引数": { "text": "serialize_path_history が返した JSON 文字列" },
  "戻り値": { "PathHistoryRecord": "読み戻した経路" },
  "エラー": { "invalid_argument": "JSON が不正、版が違う、フィールドが欠ける・型が違う、手番が交互でない、または構造が不正な時" }
}
*/
[[nodiscard]] PathHistoryRecord parse_path_history(std::string_view text);

/*
{
  "責務": { "route_identity": "経路の同一性を 64 bit で求める（既定の route identity hook の中身）（#249）" },
  "処理": [
    "盤面の一辺・根の手番を、固定のバイト順（リトルエンディアン）で FNV-1a に流す",
    "見方に含まれる各手について、pass の有無・行・列を同じ規則で流す",
    "見方の手数も流す。見方の種類（全体か直近 N 手か）は流さない（同じ見方の手の列なら同じ値になる）"
  ],
  "引数": {
    "record": "経路",
    "options": "見方（全体か直近 N 手）"
  },
  "戻り値": { "uint64": "経路の同一性。同じ入力なら実行や環境に依らず同じ値になる" },
  "補足": [
    "盤面を入れない。同じ最終局面でも経路が違えば値が違う（full 見方の時）",
    "last_n の見方では、直近 N 手より前の経路は値に入らない（見方の定義どおり）。N が経路の手数以上なら全体と同じ値になる"
  ]
}
*/
[[nodiscard]] std::uint64_t route_identity(const PathHistoryRecord& record, const RouteIdentityOptions& options);

/*
{
  "責務": { "make_route_identity_hook": "見方を固定した route identity hook（関数）を作る（#249）" },
  "処理": ["options を値で持つ関数を返す。呼び出すと route_identity を options で求める"],
  "引数": { "options": "見方（全体か直近 N 手）" },
  "戻り値": { "RouteIdentityHook": "経路から同一性を求める関数" }
}
*/
[[nodiscard]] RouteIdentityHook make_route_identity_hook(const RouteIdentityOptions& options);

}  // namespace kadoka::othello::simple_learning
