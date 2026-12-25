#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/bitboard_exact.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/dataset_pool.hpp"
#include "kadoka_othello/family_split.hpp"
#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/teacher_label_dataset.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::weak_solved {

// 検証用 exact book 1 件の書式の識別子（Issue #172）
inline constexpr const char* kVerifiedExactBookFormat = "kadoka.verified_exact_book.v1";
// 外部オラクルの公開結果を1行で受け取る書式の識別子。外部データは同梱しない（受け口の形式だけ定める）
inline constexpr const char* kExternalOracleFormat = "kadoka.external_oracle_result.v1";
// 検証に使う完全読みエンジンの識別子（provenance に残す）
inline constexpr const char* kVerificationEngineId = "kadoka.bitboard_exact.v1";
// 石差の尺度の識別子。relabel の exact と同じ尺度を使う
inline constexpr const char* kExactDiscScaleId = "relabel.exact_disc_difference.v1";

/*
{
  "責務": { "ImportOrigin": "検証用 book の1件がどの経路で入ったかを表す（Issue #172）" },
  "処理": [
    "self_solved は Kadoka 自前の完全読みで求めた値。外部データを使わない",
    "imported_public_result は外部の公開結果を読み、自前の完全読みで検証した（または検証を省いた）値"
  ]
}
*/
enum class ImportOrigin : std::uint8_t {
    SelfSolved,
    ImportedPublicResult,
};

/*
{
  "責務": { "SourceProvenance": "値の出所（source・版・ライセンス・入力の checksum）を保持する（Issue #172）" },
  "フィールド": {
    "source_name": "出所の名前。自前の完全読みなら kadoka_self_solved",
    "source_version": "出所の版。自前の完全読みなら検証エンジンの識別子",
    "license": "出所のライセンス表記。外部の入力では必ず空でない値を要求する",
    "source_checksum": "入力1行の fnv1a64 checksum（fnv1a64:<16桁>）。自前の完全読みでは空"
  },
  "補足": ["外部データの本体はリポジトリに入れない。ここには出所の記録だけを残す"]
}
*/
struct SourceProvenance {
    std::string source_name;
    std::string source_version;
    std::string license;
    std::string source_checksum;
};

/*
{
  "責務": { "VerificationRecord": "値をどう検証したかを保持する（Issue #172）" },
  "フィールド": {
    "engine_id": "検証に使った完全読みエンジンの識別子",
    "max_nodes": "検証に与えたノード上限",
    "self_verified": "自前の完全読みと一致を確かめたか。false の時は外部の値をそのまま記録している"
  }
}
*/
struct VerificationRecord {
    std::string engine_id;
    std::uint64_t max_nodes{};
    bool self_verified{false};
};

/*
{
  "責務": { "VerifiedExactEntry": "検証用 book の1局面。exact の値・最善手の集合・全合法手の値・出所・検証を持つ（Issue #172）" },
  "フィールド": {
    "board_size": "盤の一辺（6 か 8。board-size identity として必須）",
    "board_text": "盤面の文字列（行優先・長さは一辺の2乗。X は黒、O は白、- は空）",
    "side": "手番（Black か White）",
    "disc_difference": "手番側視点の最終石差（exact の値）",
    "best_moves": "最善値を持つ手の集合（座標の昇順）。空は不可",
    "move_values": "exact で求まった手ごとの値。自前の完全読みなら全合法手、外部の取り込みでは最善手だけ",
    "nodes": "検証に使ったノード数（自前の完全読みの時だけ意味を持つ。取り込みでは 0）",
    "origin": "値の経路",
    "provenance": "出所",
    "verification": "検証の記録",
    "checksum": "entry の本体（checksum を除く正準の JSON 文字列）の fnv1a64"
  },
  "補足": [
    "値は手番側視点の石差で、bitboard_exact の意味と同じ",
    "局面の同一性は board_text と side で決まる。family_id は教師ラベルへ変換する時に作る"
  ]
}
*/
struct VerifiedExactEntry {
    std::size_t board_size{8};
    std::string board_text;
    Player side{Player::Black};
    int disc_difference{};
    std::vector<Position> best_moves;
    std::vector<bitboard_exact::BitboardExactMove> move_values;
    std::uint64_t nodes{};
    ImportOrigin origin{ImportOrigin::SelfSolved};
    SourceProvenance provenance;
    VerificationRecord verification;
    std::string checksum;
};

/*
{
  "責務": { "ExternalOracleRecord": "外部オラクルの公開結果を1行ぶん保持する。取り込み前の生の値（検証前）" },
  "フィールド": {
    "board_size": "盤の一辺",
    "board_text": "盤面の文字列（X・O・-）",
    "side": "手番",
    "disc_difference": "手番側視点の石差",
    "best_moves": "最善手の列（a1 形式の文字列）",
    "provenance": "出所（source_checksum は入力行から求める）"
  }
}
*/
struct ExternalOracleRecord {
    std::size_t board_size{8};
    std::string board_text;
    Player side{Player::Black};
    int disc_difference{};
    std::vector<std::string> best_moves;
    SourceProvenance provenance;
};

/*
{
  "責務": { "ImportOptions": "外部結果の取り込みで、自前の完全読みによる検証を行うかと、その予算を指定する" },
  "フィールド": {
    "self_verify": "自前の完全読みで値と最善手の集合を照合するか（既定は真）",
    "max_nodes": "検証の完全読みのノード上限。上限で打ち切ったら検証できなかったとして拒否する"
  }
}
*/
struct ImportOptions {
    bool self_verify{true};
    std::uint64_t max_nodes{200000000ULL};
};

/*
{
  "責務": { "fnv1a64_checksum": "文字列の fnv1a64 を fnv1a64:<16桁> の形で返す（検証用 book の checksum に使う）" },
  "引数": { "text": "ハッシュする文字列" },
  "戻り値": { "string": "fnv1a64:<16桁>の16進表記" },
  "副作用": "なし",
  "補足": ["同じ入力なら同じ値になる。暗号学的な用途には使わない（改変の検出のみ）"]
}
*/
[[nodiscard]] std::string fnv1a64_checksum(std::string_view text);

/*
{
  "責務": { "parse_board_text": "盤面の文字列を Board へ変換する。サイズと文字を厳密に確かめる" },
  "処理": [
    "一辺が 6 か 8 でなければ拒否する（bitboard_exact の対応範囲に合わせ、10 以上は扱わない）",
    "長さが一辺の2乗と一致しなければ拒否する",
    "文字は X（黒）・O（白）・-（空）だけを受け付ける"
  ],
  "引数": {
    "board_size": "盤の一辺（6 か 8）",
    "board_text": "盤面の文字列"
  },
  "戻り値": { "Board": "読んだ盤面" },
  "エラー": { "std::invalid_argument": "一辺が対応外、長さ不一致、未知の文字の時" },
  "副作用": "なし"
}
*/
[[nodiscard]] Board parse_board_text(std::size_t board_size, std::string_view board_text);

/*
{
  "責務": { "board_to_text": "Board を検証用 book の盤面の文字列へ変換する（parse_board_text の逆）" },
  "引数": { "board": "変換する盤面" },
  "戻り値": { "string": "行優先の文字列（X・O・-）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string board_to_text(const Board& board);

/*
{
  "責務": { "solve_verified_entry": "自前の完全読みで局面の exact 値・最善手・全合法手の値を求め、検証用 book の entry にする" },
  "処理": [
    "盤面サイズを確かめ（6 か 8）、手番側に合法手が無い局面は拒否する",
    "bitboard_exact::solve_root を max_nodes の上限で実行する",
    "上限に達して completed でなければ拒否する（部分結果を exact として残さない）",
    "最善手の集合（同点を全て）を座標の昇順に並べ、checksum を付ける"
  ],
  "引数": {
    "board": "局面の盤面",
    "side": "手番",
    "max_nodes": "完全読みのノード上限"
  },
  "戻り値": { "VerifiedExactEntry": "origin が self_solved・self_verified が真の entry" },
  "エラー": { "std::invalid_argument": "盤面サイズが対応外、または合法手が無い時", "std::runtime_error": "ノード上限で完全読みが終わらなかった時" },
  "副作用": "なし"
}
*/
[[nodiscard]] VerifiedExactEntry solve_verified_entry(
    const Board& board,
    Player side,
    std::uint64_t max_nodes);

/*
{
  "責務": { "parse_external_oracle_line": "外部オラクルの公開結果の1行（kadoka.external_oracle_result.v1）を厳密に読む" },
  "処理": [
    "parse_json_strict で読み、format が書式の識別子と一致するか確かめる",
    "board_size・board・side・value（整数）・best_moves（a1 形式の配列）・出所（source_name・source_version・license）を必須とする",
    "未知のキー・重複キーは parse_json_strict が拒否する",
    "source_checksum は入力行の fnv1a64 で埋める"
  ],
  "引数": { "line": "JSON の1行" },
  "戻り値": { "ExternalOracleRecord": "読んだ生の値（まだ検証していない）" },
  "エラー": { "std::invalid_argument": "書式・必須項目・型・値の範囲が不正な時" },
  "副作用": "なし"
}
*/
[[nodiscard]] ExternalOracleRecord parse_external_oracle_line(std::string_view line);

/*
{
  "責務": { "import_external_oracle": "外部オラクルの値を検証して検証用 book の entry にする（自前の完全読みと照合できる）" },
  "処理": [
    "出所のライセンス表記と source_name・source_version が空でないか確かめる",
    "盤面を parse_board_text で読み、best_moves の各手が合法かを確かめる（flips が空の手は不正）",
    "self_verify が真なら bitboard_exact で完全読みし、石差と最善手の集合が一致するか確かめる。一致しなければ拒否する",
    "self_verify が偽なら外部の値をそのまま記録し、self_verified を偽にする（検証していないことを残す）",
    "一致したら origin を imported_public_result とし、checksum を付ける"
  ],
  "引数": {
    "record": "parse_external_oracle_line の結果",
    "options": "自前の完全読みによる検証の指定"
  },
  "戻り値": { "VerifiedExactEntry": "取り込んだ entry" },
  "エラー": {
    "std::invalid_argument": "出所が空、盤面が不正、最善手が不正（非合法）の時",
    "std::runtime_error": "自前の完全読みと値または最善手が一致しない時、ノード上限で検証できなかった時"
  },
  "副作用": "なし"
}
*/
[[nodiscard]] VerifiedExactEntry import_external_oracle(
    const ExternalOracleRecord& record,
    const ImportOptions& options);

/*
{
  "責務": { "verified_entry_to_json": "検証用 book の entry を1行の JSON（kadoka.verified_exact_book.v1）にする" },
  "処理": [
    "checksum を含めた全項目を固定の順序で書く",
    "checksum は entry の正準の本体（checksum を除く）から作った値を書く"
  ],
  "引数": { "entry": "書き出す entry" },
  "戻り値": { "string": "改行を含まない JSON 文字列" },
  "エラー": { "std::invalid_argument": "best_moves が空、または盤面が不正な時" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string verified_entry_to_json(const VerifiedExactEntry& entry);

/*
{
  "責務": { "verified_entry_from_json": "検証用 book の1行を読み、checksum と内容を検査する" },
  "処理": [
    "parse_json_strict で読み、format が書式の識別子と一致するか確かめる",
    "各項目を型どおりに読み、盤面・最善手・手の値の整合（最善手は値の最大で、手は合法）を確かめる",
    "読んだ内容から正準の本体を作り直し、記録された checksum と一致するか確かめる"
  ],
  "引数": { "text": "JSON の1行" },
  "戻り値": { "VerifiedExactEntry": "読んだ entry" },
  "エラー": { "std::invalid_argument": "書式が不正、checksum が一致しない、整合が取れない時" },
  "副作用": "なし"
}
*/
[[nodiscard]] VerifiedExactEntry verified_entry_from_json(std::string_view text);

/*
{
  "責務": { "to_teacher_label": "検証用 book の entry を、teacher dataset の教師ラベル（T0・exact）へ変換する" },
  "処理": [
    "盤面と手番から family_id と正準形を作り、ラベルへ入れる",
    "quality は T0、exact は真、selected_move は最善手の先頭、teacher_best_set は最善手の集合にする",
    "best_value は石差の尺度（DiscDifference・Exact・手番側視点）で作る",
    "move_values の各手を候補にし、regret は最善値との差とする（engine_count は 1）",
    "final_disc_difference に石差を入れる"
  ],
  "引数": {
    "entry": "変換する検証用 entry",
    "label_id": "作成するラベルの識別子。空は不可"
  },
  "戻り値": { "TeacherLabel": "T0 の教師ラベル。teacher_label_to_json で書き出せる" },
  "エラー": { "std::invalid_argument": "label_id が空、または entry が不正な時" },
  "副作用": "なし",
  "補足": ["取り込みで最善手だけしか分からない entry は、候補が最善手だけになる（他の手の値は作らない）"]
}
*/
[[nodiscard]] TeacherLabel to_teacher_label(
    const VerifiedExactEntry& entry,
    std::string label_id);

/*
{
  "責務": { "BookRegressionReport": "検証用 book の再検証（exact 回帰）の結果を保持する（Issue #172）" },
  "フィールド": {
    "checked": "再検証した entry の件数",
    "passed": "石差と最善手の集合が一致した件数",
    "failures": "一致しなかった entry の説明（盤面と理由）。空なら全件一致"
  },
  "補足": ["failures が空でも checked が 0 なら検証は行っていない"]
}
*/
struct BookRegressionReport {
    std::size_t checked{};
    std::size_t passed{};
    std::vector<std::string> failures;
};

/*
{
  "責務": { "verified_book_to_jsonl": "検証用 book の entry 列を JSON Lines（1行1 entry）にする" },
  "処理": [
    "盤の一辺が全件で同じか確かめる（6x6 と 8x8 を1つの book に混ぜない）",
    "同じ盤面・同じ手番の entry が重複していないか確かめる",
    "各 entry を verified_entry_to_json で1行にし、改行で連結する"
  ],
  "引数": { "entries": "書き出す entry 列" },
  "戻り値": { "string": "各行が改行で終わる JSON Lines" },
  "エラー": { "std::invalid_argument": "盤の一辺が混在する、重複がある、または entry が不正な時" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string verified_book_to_jsonl(const std::vector<VerifiedExactEntry>& entries);

/*
{
  "責務": { "verified_book_from_jsonl": "検証用 book の JSON Lines を読み、entry 列にする（各行の checksum と整合を検査する）" },
  "処理": [
    "空行は読み飛ばす",
    "各行を verified_entry_from_json で読む",
    "盤の一辺の混在と、同じ盤面・手番の重複を拒否する"
  ],
  "引数": { "text": "JSON Lines の全文" },
  "戻り値": { "std::vector<VerifiedExactEntry>": "読んだ entry 列（ファイルの行順）" },
  "エラー": { "std::invalid_argument": "いずれかの行が不正、盤の一辺の混在、重複の時" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<VerifiedExactEntry> verified_book_from_jsonl(std::string_view text);

/*
{
  "責務": { "write_verified_book_file": "検証用 book を1つのファイルへ書く。既存のファイルは上書きしない" },
  "処理": [
    "path に同名のファイルが既にあれば拒否する",
    "verified_book_to_jsonl の内容を path + .tmp へ書き、成功したら rename で正式な名前へ置く",
    "書き込みに失敗したら一時ファイルを消して拒否する"
  ],
  "引数": {
    "path": "書き出すファイルのパス",
    "entries": "書き出す entry 列"
  },
  "戻り値": "なし",
  "エラー": {
    "std::runtime_error": "既存のファイルがある、または書き込み・置き換えに失敗した時",
    "std::invalid_argument": "entry 列が verified_book_to_jsonl の規則に反する時"
  },
  "副作用": "path に1ファイルを作る。失敗時は一時ファイルを消す"
}
*/
void write_verified_book_file(const std::string& path, const std::vector<VerifiedExactEntry>& entries);

/*
{
  "責務": { "check_verified_book_regression": "検証用 book の各 entry を自前の完全読みで解き直し、石差と最善手の集合が記録どおりかを確かめる（exact 回帰）" },
  "処理": [
    "entry ごとに、盤面と手番から solve_verified_entry を max_nodes の上限で実行する",
    "石差と最善手の集合が記録と一致すれば passed を増やす",
    "不一致、またはノード上限で完全読みが終わらなかった entry は failures に盤面と理由を書く（例外で止めない）"
  ],
  "引数": {
    "entries": "再検証する entry 列",
    "max_nodes": "完全読みのノード上限"
  },
  "戻り値": { "BookRegressionReport": "件数と不一致の説明" },
  "エラー": "なし（entry ごとの失敗は failures に残す）",
  "副作用": "なし"
}
*/
[[nodiscard]] BookRegressionReport check_verified_book_regression(
    const std::vector<VerifiedExactEntry>& entries,
    std::uint64_t max_nodes);

/*
{
  "責務": { "make_verified_teacher_split": "検証用 book の entry 列を教師ラベルにし、family 単位で train と validation に分けた派生 Dataset Entry を作る（ファイルへは書かない）" },
  "処理": [
    "entry 列が空、盤の一辺が混在、出所のライセンスが entry 間で違う時は拒否する",
    "各 entry を to_teacher_label で T0 の教師ラベルにする（label_id は dataset_prefix と連番）",
    "親の Dataset Entry（source_type は weak_solved_import、game_id は全件）を作る",
    "make_family_split_teacher_datasets で family 単位の分割にする。train と validation は dataset_prefix の -train と -validation"
  ],
  "引数": {
    "entries": "教師ラベルにする検証用 entry 列",
    "dataset_prefix": "派生 Dataset Entry の ID の接頭辞。空は不可",
    "created_at": "派生 Entry の作成時刻",
    "rule": "分割規則（seed と validation の比率）"
  },
  "戻り値": { "TeacherLabelDatasetEntries": "派生 Entry 2件と書き出し内容" },
  "エラー": {
    "std::invalid_argument": "entry 列が空、接頭辞が空、盤の一辺・ライセンスが混在、または entry が不正な時",
    "std::runtime_error": "分割の結果どちらかの側が空になる時（make_family_split_teacher_datasets の規則）"
  },
  "副作用": "なし。ファイルへは書かない",
  "補足": ["同じ family の局面は同じ側に入る（対称形の漏えいを避ける）。validation は train と重ならない"]
}
*/
[[nodiscard]] TeacherLabelDatasetEntries make_verified_teacher_split(
    const std::vector<VerifiedExactEntry>& entries,
    const std::string& dataset_prefix,
    const std::string& created_at,
    const FamilySplitRule& rule);

}  // namespace kadoka::othello::weak_solved
