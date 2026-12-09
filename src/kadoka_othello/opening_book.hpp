#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/canonical_family.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/seed_context.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::opening {

// 定石 adapter が扱う盤面の一辺。6x6・10x10 の定石は対象外
inline constexpr std::size_t kOpeningBookBoardSize = 8;

// 標準の開始局面の石数。手数は（石数 - この値）で数える
inline constexpr std::size_t kInitialDiscCount = 4;

/*
{
  "責務": { "BookCandidate": "定石の候補1手を保持する。move は正準形（canonical）の座標で持つ" },
  "フィールド": {
    "move": "正準形の座標での手",
    "weight": "選択の重み（有限で 0 より大きい）。勝率・方策・頻度のどれかは book schema で固定する",
    "confidence": "任意の信頼度（有限）。未提供なら空",
    "exact": "exact entry（値が確定している）かどうか。意味は #391 の contract に従う",
    "forced": "forced entry（唯一の手として扱う）かどうか"
  }
}
*/
struct BookCandidate {
    Position move{};
    double weight{1.0};
    std::optional<double> confidence;
    bool exact{false};
    bool forced{false};
};

/*
{
  "責務": { "BookEntry": "正準形の局面1つと、その局面の定石候補の一覧を保持する" },
  "フィールド": {
    "canonical": "正準形の局面（PositionIdentity）。canonicalize_position_identity の結果と一致している必要がある",
    "candidates": "候補一覧。1つ以上必要。手の重複は許さない"
  }
}
*/
struct BookEntry {
    PositionIdentity canonical;
    std::vector<BookCandidate> candidates;
};

// 定石の候補の選び方。deterministic は重みが最大の手、weighted は重みに従って抽選する
enum class SelectionMode : std::uint8_t {
    Deterministic,
    Weighted,
};

/*
{
  "責務": { "OpeningBookConfig": "定石 adapter の動作設定を保持する。config の fingerprint に含まれる" },
  "フィールド": {
    "enabled": "false なら定石を引かず、最初から midgame へ渡す（book disabled profile）",
    "opening_max_ply": "この手数（0 始まり）を超えたら定石を使わない。#327 の phase policy の値を渡す",
    "reenter_book": "false なら一度 miss した対局は以降 midgame に固定する（標準）。true は研究 profile",
    "selection": "候補の選び方"
  },
  "補足": ["opening_max_ply は既定値を持たない。値の出どころ（#327）を呼び出し側で明示させるため"]
}
*/
struct OpeningBookConfig {
    bool enabled{true};
    std::size_t opening_max_ply{0};
    bool reenter_book{false};
    SelectionMode selection{SelectionMode::Deterministic};
};

/*
{
  "責務": { "OpeningBook": "正準形をキーにした定石の表を保持する。読み込み時に全体を検査し、不正なら作らない（fail closed）" },
  "フィールド": {
    "board_size": "盤面の一辺（8 のみ）",
    "rules": "勝敗規則の識別子。表の全 entry はこの規則で作られている",
    "entries": "正準形の書式をキーにした entry の表（順序が安定するよう map で持つ）",
    "fingerprint": "表の内容の fingerprint（fnv1a64:<16桁>）。候補の順序と値が同じなら同じ値"
  },
  "補足": ["表の内容（定石の中身）の作成と読み込みは #440 / #391 の範囲で、この型は受け取った entry を検査して保持するだけ"]
}
*/
class OpeningBook {
public:
    /*
    {
      "責務": { "from_entries": "entry の一覧から定石の表を作る。不正な entry が1つでもあれば例外にする" },
      "処理": [
        "盤面の一辺が 8 であることを確認する",
        "各 entry の正準形を確認する（canonicalize しても変わらないこと）",
        "候補が 1 つ以上あり、手が盤内・重複なし・重みが有限で 0 より大きいことを確認する",
        "候補の手が正準形の盤面で合法であることを確認する",
        "同じ正準形の entry が 2 つあれば拒否する",
        "表の fingerprint を作る"
      ],
      "引数": {
        "board_size": "盤面の一辺",
        "rules": "表の勝敗規則",
        "entries": "entry の一覧"
      },
      "戻り値": { "OpeningBook": "検査済みの定石の表" },
      "エラー": { "std::invalid_argument": "盤面が 8x8 でない、正準形でない、候補が不正・非合法、キーが重複、のいずれか" }
    }
    */
    static OpeningBook from_entries(std::size_t board_size, RulesetIdentity rules,
                                    std::vector<BookEntry> entries);

    /*
    {
      "責務": { "find": "正準形の局面に対応する entry を探す" },
      "処理": ["正準形の書式をキーにして表を引く"],
      "引数": { "canonical": "正準形の局面（canonicalize_position_identity の結果の canonical）" },
      "戻り値": { "const BookEntry*": "見つかれば entry、無ければ nullptr" },
      "補足": ["戻り値の寿命は表の寿命と同じ"]
    }
    */
    [[nodiscard]] const BookEntry* find(const PositionIdentity& canonical) const;

    /*
    {
      "責務": { "fingerprint": "表の fingerprint を返す" },
      "戻り値": { "string": "fnv1a64:<16桁の16進数>" }
    }
    */
    [[nodiscard]] const std::string& fingerprint() const noexcept { return fingerprint_; }

    /*
    {
      "責務": { "size": "表に入っている entry の数を返す" },
      "戻り値": { "size_t": "entry の数" }
    }
    */
    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }

    /*
    {
      "責務": { "board_size": "表の盤面の一辺を返す（8 のみ）" },
      "戻り値": { "size_t": "盤面の一辺" }
    }
    */
    [[nodiscard]] std::size_t board_size() const noexcept { return board_size_; }

    /*
    {
      "責務": { "rules": "表が対象とする勝敗規則と規則の版を返す（#399 の envelope の規則に使う）" },
      "戻り値": { "RulesetIdentity": "表の規則の同一性" }
    }
    */
    [[nodiscard]] RulesetIdentity rules() const noexcept { return rules_; }

private:
    /*
    {
      "責務": { "OpeningBook": "from_entries 以外から作らせない。検査は from_entries が行う" }
    }
    */
    OpeningBook(std::size_t board_size, RulesetIdentity rules,
                std::map<std::string, BookEntry> entries, std::string fingerprint);

    std::size_t board_size_{kOpeningBookBoardSize};
    RulesetIdentity rules_{};
    std::map<std::string, BookEntry> entries_;
    std::string fingerprint_;
};

// 定石の参照結果の種類。miss は正常な状態で、corrupt は entry はあるが使える手が無い異常
enum class BookLookupKind : std::uint8_t {
    Hit,
    Miss,
    Corrupt,
};

/*
{
  "責務": { "BookLookup": "局面を定石の表で引いた結果を保持する。候補の手は元の盤面の座標へ戻してある" },
  "フィールド": {
    "kind": "hit・miss・corrupt のどれか",
    "canonical_transform": "元の局面から正準形へ移した対称変換。miss でも埋める",
    "candidates": "元の盤面で合法な候補だけを、元の座標で持つ",
    "entry_candidate_count": "entry の候補数（不正な候補を含む）。miss は 0",
    "invalid_candidate_count": "元の盤面で非合法と判定して捨てた候補の数"
  }
}
*/
struct BookLookup {
    BookLookupKind kind{BookLookupKind::Miss};
    BoardSymmetry canonical_transform{BoardSymmetry::Identity};
    std::vector<BookCandidate> candidates;
    std::size_t entry_candidate_count{0};
    std::size_t invalid_candidate_count{0};
};

/*
{
  "責務": { "lookup_book": "盤面と手番から正準形を作り、定石の表を引いて、元の盤面の合法な候補へ戻す" },
  "処理": [
    "盤面と手番から局面の同一性を作り、canonicalize_position_identity で正準形にする",
    "正準形で表を引く。entry が無ければ miss にする",
    "候補の手を canonical_transform の逆変換で元の座標へ戻す",
    "元の盤面で合法な候補だけを残す。非合法な候補は数えて捨てる",
    "残りが 0 件なら corrupt にする。1 件以上なら hit にする"
  ],
  "引数": {
    "book": "定石の表",
    "board": "現在の盤面（8x8）",
    "side_to_move": "手番",
    "rules": "現在の勝敗規則"
  },
  "戻り値": { "BookLookup": "参照結果" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面が 8x8 でない時" },
  "補足": ["board・side_to_move・規則だけを入力にする。Core API の合法手一覧や book key は受け取らない"]
}
*/
[[nodiscard]] BookLookup lookup_book(
    const OpeningBook& book,
    const Board& board,
    Player side_to_move,
    RulesetIdentity rules);

/*
{
  "責務": { "select_book_candidate": "合法な候補の中から1手を選ぶ。deterministic は重み最大、weighted は seed に従う抽選" },
  "処理": [
    "候補を手の位置（行優先 index）の昇順に並べる（CandidateOrderPolicy::MovePositionAscendingV1）",
    "deterministic は重みが最大の候補を選ぶ。同点は位置が小さい方を選ぶ",
    "weighted は kSeedPurposeOpeningChoice の stream から 1 つ乱数を引き、重みの累積和で選ぶ"
  ],
  "引数": {
    "candidates": "合法な候補（1 件以上）",
    "mode": "選び方",
    "seed": "weighted の時の seed 文脈（purpose は opening_choice にする）。deterministic では使わない"
  },
  "戻り値": { "BookCandidate": "選んだ候補（元の座標の move）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "候補が空、weighted で seed が無い時" },
  "補足": ["weighted の乱数は evaluator の乱数（#331）と別の stream を使う"]
}
*/
[[nodiscard]] BookCandidate select_book_candidate(
    std::vector<BookCandidate> candidates,
    SelectionMode mode,
    const std::optional<SeedContext>& seed);

/*
{
  "責務": { "OpeningBookAI": "局面の序盤を定石で指し、定石を外れたら midgame の評価器へ handoff する AI（#326）" },
  "フィールド": {
    "package_id": "実体の識別子（id() の値）",
    "book": "定石の表（読み込み時に検査済み）",
    "config": "動作設定",
    "fallback": "midgame の評価器。miss・phase 終了・disabled の時に使う。ランダム手へ逃げないため必ず与える",
    "root_seed": "対局の root seed（start_game で受け取る）",
    "game_id": "対局の識別子（start_game で受け取る）",
    "book_closed": "一度 book を外れたか（sticky book-off の状態）"
  },
  "補足": [
    "think() は手と判断結果だけを返し、inspect() は診断と候補も作る",
    "定石の一手は元の盤面で合法性を再確認してから返す。失敗時は illegal な手を返さず Error にする"
  ]
}
*/
class OpeningBookAI final : public IAIEngine {
public:
    /*
    {
      "責務": { "OpeningBookAI": "定石の表・設定・midgame の fallback から定石 AI を作る" },
      "引数": {
        "package_id": "実体の識別子",
        "book": "検査済みの定石の表",
        "config": "動作設定",
        "fallback": "midgame の評価器（null は不可）"
      },
      "エラー": { "std::invalid_argument": "fallback が null の時" }
    }
    */
    OpeningBookAI(std::string package_id, OpeningBook book, OpeningBookConfig config,
                  std::unique_ptr<IAIEngine> fallback);

    /*
    {
      "責務": { "id": "実体の識別子を返す" },
      "戻り値": { "string": "コンストラクタで与えた package_id" }
    }
    */
    [[nodiscard]] std::string id() const override;

    /*
    {
      "責務": { "think": "定石の手、または fallback の手を返す" },
      "処理": [
        "判断の経路（book・fallback・error）を決める。book を外れたら sticky に記録する",
        "book の経路なら選んだ手を AIOutput にする",
        "fallback の経路なら fallback の think を呼び、その結果をそのまま返す"
      ],
      "引数": { "input": "盤面・手番・規則" },
      "戻り値": { "AIOutput": "手または判断結果" },
      "副作用": "book を外れた時、以降の対局の手を midgame 固定にする状態を更新する",
      "エラー": "定石の候補が全て非合法な時は Error の判断結果（code: book_corrupt）。例外は投げない",
      "補足": ["合法手が 1 つだけの時は定石を引かず、その手を返す"]
    }
    */
    [[nodiscard]] AIOutput think(const AIInput& input) override;

    /*
    {
      "責務": { "inspect": "think と同じ判断を行い、定石の診断と候補を付けて返す" },
      "処理": [
        "think と同じ経路で判断する",
        "book の経路では book.* の診断を付ける。候補は作らない（定石の重みは尺度が確定していないため）",
        "fallback の経路では fallback の inspect の結果に book.* の診断を足す"
      ],
      "引数": { "input": "盤面・手番・規則" },
      "戻り値": { "AIInspection": "判断・候補・診断" },
      "副作用": "think と同じく sticky の状態を更新する"
    }
    */
    [[nodiscard]] AIInspection inspect(const AIInput& input) override;

    /*
    {
      "責務": { "start_game": "対局の seed と対局 ID を受け取り、sticky の状態を新しい対局用に戻す" },
      "処理": [
        "root_seed と game_id を保存する",
        "book_closed を false に戻す",
        "fallback の start_game を呼ぶ"
      ],
      "引数": { "context": "対局の文脈" },
      "副作用": "内部状態を変更する"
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
      "責務": { "Plan": "1手の判断の経路と、その理由・診断を保持する内部の値" },
      "フィールド": {
        "route": "book・fallback・error のどれか",
        "move": "book の経路で返す手",
        "error": "error の経路で返す判断結果",
        "diagnostics": "book.* の診断",
        "selected_weight": "選んだ候補の重み（book の時だけ）"
      }
    }
    */
    struct Plan {
        enum class Route : std::uint8_t { Book, Fallback, Error };
        Route route{Route::Fallback};
        std::optional<Position> move;
        std::optional<AIDecision> error;
        std::vector<AIDiagnostic> diagnostics;
    };

    /*
    {
      "責務": { "plan": "盤面から判断の経路を決め、sticky の状態を必要なら更新する" },
      "処理": [
        "book が無効なら fallback にする",
        "8x8 でなければ fallback にする",
        "合法手が無ければ error にする。1 つだけなら book の経路でその手を返す",
        "手数が opening_max_ply を超えたら book を閉じて fallback にする",
        "book を閉じていて reenter_book が false なら fallback にする",
        "定石を引き、miss なら book を閉じて fallback、corrupt なら error、hit なら選んだ手を返す"
      ],
      "引数": { "input": "盤面・手番・規則" },
      "戻り値": { "Plan": "判断の経路と診断" },
      "副作用": "miss・phase 終了の時に book_closed を true にする"
    }
    */
    [[nodiscard]] Plan plan(const AIInput& input);

    std::string package_id_;
    OpeningBook book_;
    OpeningBookConfig config_;
    std::unique_ptr<IAIEngine> fallback_;
    std::uint64_t root_seed_{0};
    std::string game_id_;
    bool book_closed_{false};
};

/*
{
  "責務": { "opening_config_fingerprint": "定石 adapter の設定の fingerprint を返す。re-entry の方針を含む（#326）" },
  "処理": ["設定を固定の書式の文字列にし、fingerprint_bytes で fingerprint にする"],
  "引数": { "config": "動作設定" },
  "戻り値": { "string": "fnv1a64:<16桁の16進数>" },
  "副作用": "なし",
  "補足": ["research profile で reenter_book を変えたら fingerprint も変わる"]
}
*/
[[nodiscard]] std::string opening_config_fingerprint(const OpeningBookConfig& config);

}  // namespace kadoka::othello::opening
