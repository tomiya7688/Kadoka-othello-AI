#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/dan_diagnostics.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::dan {

/*
{
  "責務": { "DanFixture": "人間型の behavior fixture 1 件を保持する。盤面と設定と relation assertion の列（#332）" },
  "フィールド": {
    "id": "fixture の識別子（英数字・-・_ のみ）",
    "tier": "fast（通常 CI）か extended（拡張 CI）",
    "fixture_version": "fixture の版（1 以上）",
    "source_kind": "provenance の種類（artificial・human_lesson・game_record のいずれか）",
    "created_by": "作成者の識別子。個人情報は書かない",
    "expected_theory": "期待する理論の説明",
    "phase_profile": "phase profile の名前（builtin の中から選ぶ）",
    "selection_profile": "選択 profile の名前（deterministic・dan_like_standard・low_variance）",
    "seed": "候補選択の root seed",
    "side": "手番（Black か White）",
    "board": "盤面。8x8 の行の並び（. 空き・B 黒・W 白）",
    "assertions": "relation assertion の JSON 値の列"
  },
  "補足": ["盤面は canonical CoreState ではなく行の文字列で持つ。CoreState 形式への移行は後続で行う"]
}
*/
struct DanFixture {
    std::string id;
    std::string tier;
    std::uint32_t fixture_version{1};
    std::string source_kind;
    std::string created_by;
    std::string expected_theory;
    std::string phase_profile;
    std::string selection_profile;
    std::uint64_t seed{0};
    Player side{Player::Black};
    Board board{8};
    std::vector<JsonValue> assertions;
};

/*
{
  "責務": { "DanAssertionOutcome": "1 件の relation assertion の結果を保持する（#332）" },
  "フィールド": {
    "type": "assertion の種類",
    "passed": "成立したか",
    "detail": "成立しなかった時の理由、または判定に使った値"
  }
}
*/
struct DanAssertionOutcome {
    std::string type;
    bool passed{false};
    std::string detail;
};

/*
{
  "責務": { "load_dan_fixture": "JSON 文字列から fixture を読む。未知の assertion 種類と不正な項目は拒否する（fail closed）（#332）" },
  "処理": [
    "parse_json_strict で読み、必須の項目（id・tier・provenance・phase_profile・selection_profile・side・board・assertions）を確認する",
    "board は 8 行 8 列で、. B W 以外の文字を拒否する",
    "assertion の type が実装済みの種類（phase_is・phase_weight_range・score_gt・feature_lt・feature_gt・candidate_eligible・forbidden_move・preferred_any_of・selected_score_gap_max）以外なら拒否する"
  ],
  "引数": { "json_text": "fixture の JSON 文字列" },
  "戻り値": { "DanFixture": "読んだ fixture" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "書式・項目・盤面・assertion の種類のどれかが不正な時" }
}
*/
[[nodiscard]] DanFixture load_dan_fixture(std::string_view json_text);

/*
{
  "責務": { "run_dan_fixture": "fixture の盤面から phase を決め、inspect_dan で trace を作る（#332）" },
  "処理": [
    "phase_profile の名前から builtin の phase profile を探す。book は使わない（定石の fixture は後続）",
    "phase_input_from_board と detect_phase で phase を決める",
    "selection_profile の名前から選択 profile を作り、seed を root seed とする seed 文脈を作る",
    "inspect_dan で trace を作る"
  ],
  "引数": { "fixture": "読み込み済みの fixture" },
  "戻り値": { "DanTrace": "fixture の trace" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "profile の名前が不正な時、評価器が例外を投げた時" }
}
*/
[[nodiscard]] DanTrace run_dan_fixture(const DanFixture& fixture);

/*
{
  "責務": { "check_dan_fixture": "trace に対して fixture の assertion を順に検査する（#332）" },
  "処理": [
    "各 assertion の type ごとに trace の値を読み、期待と比べる",
    "exact な手ではなく、score の大小・feature の大小・候補の対象判定・phase で関係を検査する",
    "成立しなかった assertion も含めて全件の結果を返す（途中で止めない）"
  ],
  "引数": {
    "fixture": "検査する fixture",
    "trace": "run_dan_fixture の結果"
  },
  "戻り値": { "vector<DanAssertionOutcome>": "assertion ごとの結果。入力の順に並ぶ" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "assertion の値が不正な時（手の記号・phase 名・feature 名が無い等）" }
}
*/
[[nodiscard]] std::vector<DanAssertionOutcome> check_dan_fixture(const DanFixture& fixture, const DanTrace& trace);

}  // namespace kadoka::othello::dan
