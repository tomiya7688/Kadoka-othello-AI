#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::custom_book {

// 特定定石 book の runtime artifact の書式の識別子（#284）
inline constexpr const char* kCustomOpeningBookFormat = "kadoka.custom_opening_book.v1";

// 対応する盤面の一辺。6x6・8x8・10x10 の正方形盤
[[nodiscard]] bool is_supported_board_size(std::size_t board_size) noexcept;

/*
{
  "責務": { "EntryOrigin": "source entry がどの経路で入ったかを表す（#284）" },
  "処理": [
    "seed_locked は seed の定石から固定された entry を表す。変更には supersede の手続きが要る",
    "promoted は proposal を gate を通して昇格した entry を表す"
  ]
}
*/
enum class EntryOrigin : std::uint8_t {
    SeedLocked,
    Promoted,
};

/*
{
  "責務": { "TrustLevel": "entry の値の信頼の段階を表す（#284）" },
  "処理": [
    "manual は人手で入れた手（検証は手の合法性のみ）",
    "searched は探索で選んだ手",
    "exact は exact endgame で確定した手"
  ]
}
*/
enum class TrustLevel : std::uint8_t {
    Manual,
    Searched,
    Exact,
};

/*
{
  "責務": { "entry_origin_name": "EntryOrigin を書式用の snake_case 文字列にする" },
  "引数": { "origin": "経路" },
  "戻り値": { "string": "seed_locked または promoted" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
[[nodiscard]] std::string entry_origin_name(EntryOrigin origin);

/*
{
  "責務": { "trust_level_name": "TrustLevel を書式用の snake_case 文字列にする" },
  "引数": { "trust": "信頼の段階" },
  "戻り値": { "string": "manual・searched・exact のいずれか" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
[[nodiscard]] std::string trust_level_name(TrustLevel trust);

/*
{
  "責務": { "SourceEntry": "監査用の source artifact の1件。provenance と lineage を持つ（#284）" },
  "フィールド": {
    "entry_id": "entry の識別子（book 内で一意）",
    "position": "正準形の局面（canonicalize_position_identity の結果と一致している必要がある）",
    "fixed_move": "正準形の座標での固定手。champion の entry は必ず 1 つ",
    "origin": "seed_locked または promoted",
    "lineage_ids": "entry が通ってきた route・経路の識別子の一覧（牛・飛び出し牛など）",
    "parent_book_version": "この entry を作った時点の親 book の版（seed は空）",
    "analysis_ref": "解析結果への参照（任意）",
    "trust_level": "値の信頼の段階",
    "created_generation": "作られた世代番号",
    "supersedes": "置き換えた旧 entry の識別子（任意）"
  },
  "補足": ["複数候補は book 本体ではなく proposal artifact に置く"]
}
*/
struct SourceEntry {
    std::string entry_id;
    PositionIdentity position;
    Position fixed_move{};
    EntryOrigin origin{EntryOrigin::Promoted};
    std::vector<std::string> lineage_ids;
    std::string parent_book_version;
    std::optional<std::string> analysis_ref;
    TrustLevel trust_level{TrustLevel::Manual};
    std::uint64_t created_generation{0};
    std::optional<std::string> supersedes;
};

/*
{
  "責務": { "RuntimeBookHeader": "runtime artifact の見出し。版と checksum の由来を持つ（#284）" },
  "フィールド": {
    "book_id": "book の識別子（空は不可）",
    "generation": "世代番号",
    "code_version": "book を作ったコードの版",
    "seed_checksum": "seed の定石の checksum（seed が無ければ空）",
    "source_checksum": "source artifact から決定的に作った checksum（compile が設定する）",
    "parent_book_version": "親 book の版（無ければ空）",
    "rules": "勝敗規則の識別子。全 entry はこの規則で作られる",
    "board_sizes": "book が対象とする盤面の一辺の一覧（昇順・重複なし）"
  }
}
*/
struct RuntimeBookHeader {
    std::string book_id;
    std::uint64_t generation{0};
    std::string code_version;
    std::string seed_checksum;
    std::string source_checksum;
    std::string parent_book_version;
    RulesetIdentity rules;
    std::vector<std::size_t> board_sizes;
};

/*
{
  "責務": { "RuntimeEntry": "runtime の 1 局面分の固定手と出所。hot path で使う最小の情報（#284）" },
  "フィールド": {
    "position": "正準形の局面。盤面・手番・盤面サイズの正本で、局面キーはここから作る",
    "fixed_move": "正準形の座標での固定手",
    "entry_id": "source entry の識別子（監査との対応に使う）",
    "lineage_ids": "lineage の一覧（監査用。lookup の判定には使わない）"
  }
}
*/
struct RuntimeEntry {
    PositionIdentity position;
    Position fixed_move{};
    std::string entry_id;
    std::vector<std::string> lineage_ids;
};

/*
{
  "責務": { "RuntimeBook": "正準形の局面キーで引く runtime の book。読み込み時に全体を検査する（#284）" },
  "フィールド": {
    "header": "見出し",
    "entries": "局面キー（serialize_position_identity の文字列）から entry への対応。順序が安定するよう map で持つ",
    "content_checksum": "本文の sha256（sha256:<64桁>）。版ではなくこの値を同一性の根拠にする"
  },
  "補足": ["content_checksum は serialize_runtime_book が本文から計算し直すため、ここに入れた値を信じない"]
}
*/
struct RuntimeBook {
    RuntimeBookHeader header;
    std::map<std::string, RuntimeEntry> entries;
    std::string content_checksum;
};

/*
{
  "責務": { "make_runtime_position_key": "盤面・手番・規則から、book の局面キーになる正準形の文字列を作る（#284）" },
  "処理": [
    "make_position_identity で局面の同一性を作る",
    "canonicalize_position_identity で正準形にする",
    "serialize_position_identity で文字列にする"
  ],
  "引数": { "board": "盤面（6・8・10 の正方形）", "side_to_move": "手番", "rules": "勝敗規則" },
  "戻り値": { "string": "局面キー。手順・時間・経路は含まない" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string make_runtime_position_key(const Board& board, Player side_to_move,
                                                    RulesetIdentity rules);

/*
{
  "責務": { "compile_runtime_book": "source entry から runtime book を決定的に作る。不正な entry が 1 つでもあれば例外にする（#284）" },
  "処理": [
    "盤面サイズが対応範囲内で、board_sizes と entry の盤面が一致することを確認する",
    "各 entry の盤面が正準形であり、手番と石の配置が有効なことを確認する",
    "固定手が盤内で、その局面で合法であることを確認する",
    "局面キーが重複する entry を拒否する（seed_locked の衝突を含む）",
    "source の決定的な文字列から source_checksum を作る",
    "runtime の entry を作り、本文から content_checksum を計算する"
  ],
  "引数": {
    "header": "見出し（source_checksum は無視して作り直す）",
    "source": "source entry の一覧"
  },
  "戻り値": { "RuntimeBook": "検査済みの runtime book" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "見出しが不正、盤面が対応外、非正準、非合法、キー重複のいずれか" }
}
*/
[[nodiscard]] RuntimeBook compile_runtime_book(RuntimeBookHeader header,
                                               const std::vector<SourceEntry>& source);

/*
{
  "責務": { "compute_content_checksum": "runtime book の本文（content_checksum を除く）の sha256 を返す（#284）" },
  "処理": ["本文を固定の書式の文字列にし、sha256 で hex にする"],
  "引数": { "book": "runtime book" },
  "戻り値": { "string": "sha256:<64桁の小文字 16 進数>" },
  "副作用": "なし",
  "補足": ["同じ内容なら再 build しても同じ値になる。版の文字列より優先して同一性を判定する"]
}
*/
[[nodiscard]] std::string compute_content_checksum(const RuntimeBook& book);

/*
{
  "責務": { "serialize_runtime_book": "runtime book を kadoka.custom_opening_book.v1 の JSON 文字列にする" },
  "処理": [
    "本文を固定の順序で書き、compute_content_checksum の値を content_checksum として付ける"
  ],
  "引数": { "book": "runtime book" },
  "戻り値": { "string": "JSON 文字列" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "book の内容が不正な時（compile を通っていない値）" }
}
*/
[[nodiscard]] std::string serialize_runtime_book(const RuntimeBook& book);

/*
{
  "責務": { "parse_runtime_book": "JSON 文字列から runtime book を読み、全体を検査する（fail closed）（#284）" },
  "処理": [
    "厳密な JSON として読み、format が kadoka.custom_opening_book.v1 であることを確認する",
    "見出しの型と値を確認する",
    "各 entry の局面キーを、盤面・手番・盤面サイズから作り直して一致することを確認する（board/side mismatch）",
    "固定手が盤内・合法であることを確認する",
    "本文から checksum を計算し直して content_checksum と一致することを確認する"
  ],
  "引数": { "text": "JSON 文字列" },
  "戻り値": { "RuntimeBook": "検査済みの runtime book" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "形式の不一致・未知の版・型不正・キー不一致・非合法手・checksum 不一致のいずれか" }
}
*/
[[nodiscard]] RuntimeBook parse_runtime_book(std::string_view text);

/*
{
  "責務": { "BoardSymmetryInverse": "対称変換の逆変換を返す（正準形の手を元の盤面へ戻すのに使う）（#285）" },
  "引数": { "symmetry": "対称変換" },
  "戻り値": { "BoardSymmetry": "逆変換。Rotate90 と Rotate270 は互いに逆、その他は自分自身" },
  "副作用": "なし"
}
*/
[[nodiscard]] BoardSymmetry inverse_symmetry(BoardSymmetry symmetry) noexcept;

/*
{
  "責務": { "CustomLookupKind": "runtime book の参照結果の種類（#285）" },
  "処理": [
    "hit は局面があり、固定手が元の盤面で合法",
    "miss は局面が無い（通常の off-book）",
    "illegal は局面はあるが固定手が元の盤面で非合法。miss と区別して診断に残し、fallback へ切り替える"
  ]
}
*/
enum class CustomLookupKind : std::uint8_t {
    Hit,
    Miss,
    Illegal,
};

/*
{
  "責務": { "CustomLookupResult": "局面を runtime book で引いた結果（#285）" },
  "フィールド": {
    "kind": "hit・miss・illegal のどれか",
    "move": "元の盤面の座標での固定手（hit の時だけ有効）",
    "entry_id": "entry の識別子（hit・illegal の時）",
    "lineage_ids": "entry の lineage（hit・illegal の時）",
    "transform": "元の局面から正準形への対称変換"
  },
  "補足": ["book は変更しない。戻り値はコピーで、呼び出し側が book を書き換えることはない"]
}
*/
struct CustomLookupResult {
    CustomLookupKind kind{CustomLookupKind::Miss};
    Position move{};
    std::string entry_id;
    std::vector<std::string> lineage_ids;
    BoardSymmetry transform{BoardSymmetry::Identity};
};

/*
{
  "責務": { "lookup_runtime_book": "盤面と手番から正準形を作り、runtime book を引いて元の盤面の手へ戻す（stateless）（#285）" },
  "処理": [
    "盤面・手番・規則から局面キーを作る（時間・履歴は入力に含まれない）",
    "局面キーで entry を引く。無ければ miss",
    "固定手を正準形から元の盤面の座標へ逆変換する",
    "元の盤面で合法なら hit、非合法なら illegal を返す"
  ],
  "引数": {
    "book": "検査済みの runtime book（変更しない）",
    "board": "現在の盤面",
    "side_to_move": "手番",
    "rules": "勝敗規則"
  },
  "戻り値": { "CustomLookupResult": "参照結果" },
  "副作用": "なし（stateless）。対局中に一度外れたら再入場しない policy は #477 の範囲",
  "エラー": { "std::invalid_argument": "盤面サイズが対応外の時" }
}
*/
[[nodiscard]] CustomLookupResult lookup_runtime_book(const RuntimeBook& book, const Board& board,
                                                     Player side_to_move, RulesetIdentity rules);

/*
{
  "責務": { "book_version_label": "runtime book の版を対局ログ・モデル metadata に残す文字列にする（#64）" },
  "処理": ["book_id・generation・content_checksum を連結した固定の書式の文字列にする"],
  "引数": { "book": "検査済みの runtime book" },
  "戻り値": { "string": "<book_id>@g<generation>#<content_checksum>" },
  "副作用": "なし",
  "補足": ["版の判定は content_checksum で行う。label は人が読むための表示用"]
}
*/
[[nodiscard]] std::string book_version_label(const RuntimeBook& book);

/*
{
  "責務": { "require_pinned_version": "読み込んだ book の content_checksum が固定した値と一致することを確かめる（#64）" },
  "処理": [
    "book の content_checksum と expected_content_checksum を比べる",
    "一致しなければ例外にし、別の版の book を使わせない（fail closed）"
  ],
  "引数": {
    "book": "検査済みの runtime book",
    "expected_content_checksum": "model・package が固定した content_checksum（sha256:<64桁>）"
  },
  "戻り値": { "なし": "一致した時だけ正常に返る" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "checksum が一致しない時" }
}
*/
void require_pinned_version(const RuntimeBook& book, std::string_view expected_content_checksum);

/*
{
  "責務": { "CustomOpeningBookAI": "局面が独自 book に登録されていれば固定手を返し、無ければ fallback の通常推論へ渡す AI（#64）" },
  "フィールド": {
    "package_id": "実体の識別子（id() の値）",
    "book": "検査済みの runtime book。変更しない",
    "fallback": "book 非命中・非合法 entry・対応外の盤面の時に使う通常推論の実体（null 不可）"
  },
  "処理": [
    "think は book を引き、hit なら固定手を返す。fallback の think は呼ばない",
    "miss・illegal・対応外の盤面は fallback の think の結果をそのまま返す",
    "判断の経路は診断（custom_book.hit・custom_book.version など）に残す"
  ],
  "補足": [
    "一般定石の手数や終了条件を使わず、book に局面があるかどうかだけで継続を決める",
    "対局をまたいだ状態は持たない（hit・miss は局面だけで決まる）"
  ]
}
*/
class CustomOpeningBookAI final : public IAIEngine {
public:
    /*
    {
      "責務": { "CustomOpeningBookAI": "book と fallback から独自定石 AI を作る" },
      "引数": {
        "package_id": "実体の識別子",
        "book": "検査済みの runtime book",
        "fallback": "通常推論の実体（null は不可）"
      },
      "エラー": { "std::invalid_argument": "fallback が null の時" }
    }
    */
    CustomOpeningBookAI(std::string package_id, RuntimeBook book, std::unique_ptr<IAIEngine> fallback);

    /*
    {
      "責務": { "id": "実体の識別子を返す" },
      "戻り値": { "string": "コンストラクタで与えた package_id" }
    }
    */
    [[nodiscard]] std::string id() const override;

    /*
    {
      "責務": { "think": "book に登録された固定手、または fallback の手を返す" },
      "処理": [
        "盤面が無い入力は Error の判断結果にする（例外は投げない）",
        "book を引き、hit なら固定手を AIOutput にして返す",
        "それ以外は fallback の think の結果を返す"
      ],
      "引数": { "input": "盤面・手番・規則" },
      "戻り値": { "AIOutput": "手または判断結果" },
      "副作用": "なし（stateless）"
    }
    */
    [[nodiscard]] AIOutput think(const AIInput& input) override;

    /*
    {
      "責務": { "inspect": "think と同じ判断を行い、book の診断を付けて返す" },
      "処理": [
        "think と同じ経路で判断する",
        "hit の時は診断だけを付けて返す。fallback の時は fallback の inspect に診断を足す"
      ],
      "引数": { "input": "盤面・手番・規則" },
      "戻り値": { "AIInspection": "判断と診断" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] AIInspection inspect(const AIInput& input) override;

    /*
    {
      "責務": { "start_game": "対局の開始を fallback へ伝える。book 側に対局の状態は無い" },
      "副作用": "fallback の start_game を呼ぶ"
    }
    */
    void start_game(const MatchAIContext& context) override;

    /*
    {
      "責務": { "end_game": "対局の終了を fallback へ伝える" },
      "副作用": "fallback の end_game を呼ぶ"
    }
    */
    void end_game() override;

private:
    /*
    {
      "責務": { "Decision": "1手の判断の結果。hit の手か、fallback へ回す理由を持つ" },
      "フィールド": {
        "hit": "book に当たり、固定手を使えるか",
        "move": "hit の時の固定手（元の盤面の座標）",
        "reason": "hit・miss・illegal・unsupported_board_size・invalid_input のどれか",
        "entry_id": "hit・illegal の時の entry の識別子"
      }
    }
    */
    struct Decision {
        bool hit{false};
        std::optional<Position> move;
        std::string reason;
        std::string entry_id;
    };

    /*
    {
      "責務": { "decide": "盤面から book の判断を求める（stateless）" },
      "引数": { "input": "盤面・手番・規則" },
      "戻り値": { "Decision": "判断の結果" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] Decision decide(const AIInput& input) const;

    std::string package_id_;
    RuntimeBook book_;
    std::unique_ptr<IAIEngine> fallback_;
};

}  // namespace kadoka::othello::custom_book
