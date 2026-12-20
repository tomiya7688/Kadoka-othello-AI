#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/artifact_envelope.hpp"
#include "kadoka_othello/ai_decision.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/score_value.hpp"

namespace kadoka::othello {

// ModelRecord の形式の識別名（v1 は読み取りだけに使い、書き出しは v2 のみ）
inline constexpr std::string_view kModelRecordV1 = "kadoka.model_record.v1";
inline constexpr std::string_view kModelRecordV2 = "kadoka.model_record.v2";
// 手の表現の版。行と列の組（row/col）で手を表す
inline constexpr std::string_view kMoveEncodingRowColV1 = "kadoka.move.row_col.v1";
// 入力契約の識別名。ModelRecord の盤面は kadoka.core_state.v1 と同じ意味で読む
inline constexpr std::string_view kInputContractCoreStateV1 = "kadoka.core_state.v1";

/*
{
  "責務": { "CandidateEvaluation": "候補手の評価を型付きのスコアで保持する（#446）" },
  "フィールド": {
    "move": "候補の手",
    "value": "候補の value（semantic・perspective・scale を持つ ScoreValue）",
    "policy": "方策の確率（0 以上 1 以下）",
    "q": "Q があれば型付きのスコア。無ければ空"
  }
}
*/
struct CandidateEvaluation {
    Position move{};
    ScoreValue value{};
    double policy{};
    std::optional<ScoreValue> q;
};

/*
{
  "責務": { "ModelRecordIdentity": "記録を作った成果物と入力契約の同一性を保持する（#446）" },
  "フィールド": {
    "model_fingerprint": "モデルの semantic fingerprint（fnv1a64:<16桁>）。不明なら空",
    "code_fingerprint": "記録を作ったコードの fingerprint。不明なら空",
    "config_fingerprint": "有効な設定の fingerprint。不明なら空",
    "feature_fingerprint": "特徴量・入力契約の fingerprint。不明なら空",
    "input_contract": "入力契約の識別名",
    "move_encoding": "手の表現の版"
  },
  "補足": ["空の fingerprint は未知を表し、書き出しでは null になる", "fingerprint は同一性の判定にだけ使い、場所の情報を持たない"]
}
*/
struct ModelRecordIdentity {
    std::string model_fingerprint;
    std::string code_fingerprint;
    std::string config_fingerprint;
    std::string feature_fingerprint;
    std::string input_contract{std::string(kInputContractCoreStateV1)};
    std::string move_encoding{std::string(kMoveEncodingRowColV1)};
};

/*
{
  "責務": { "ModelRecord": "AI 開発・Dataset 変換用の中立な1局面の記録。v2 で variant・判断結果・スコアの意味・同一性を加えた（#446）" },
  "フィールド": {
    "format_version": "記録の形式の版。書き出しは kadoka.model_record.v2",
    "model_id": "モデルの識別名",
    "game_id": "対局の識別名",
    "ply": "手数（pass を含む。Game Record と同じ数え方）",
    "board_size": "盤面の一辺",
    "player": "手番",
    "board": "盤面（0 空・1 黒・2 白）",
    "ruleset": "規則の同一性（勝敗規則の種類と規則の版）",
    "legal_moves": "手番の合法手（派生情報）",
    "decision": "AI の判断結果。Pass・Error などは手を捏造せず種類で表す",
    "candidates": "候補一覧。型付きのスコアを持つ",
    "identity": "モデル・コード・設定・入力契約の同一性",
    "diagnostics_schema_version": "診断の形式の版",
    "diagnostics": "診断の key/value"
  },
  "補足": [
    "decision が Move 以外なら手を持たない（selected_move を捏造しない）",
    "v1 の記録は parse_model_record で読み、v2 へ移行する（移行の規則は doc/model-data.md）"
  ]
}
*/
struct ModelRecord {
    std::string format_version{std::string(kModelRecordV2)};
    std::string model_id;
    std::string game_id;
    std::size_t ply{};
    std::size_t board_size{};
    Player player{Player::Black};
    std::vector<Cell> board;
    RulesetIdentity ruleset{};
    std::vector<Position> legal_moves;
    AIDecision decision{decision_error("not_set", "AI decision was not set")};
    std::vector<CandidateEvaluation> candidates;
    ModelRecordIdentity identity;
    std::uint32_t diagnostics_schema_version{kAIInspectionSchemaVersion};
    std::vector<AIDiagnostic> diagnostics;
};

class IModelDataCodec {
public:
    virtual ~IModelDataCodec() = default;

    [[nodiscard]] virtual std::string id() const = 0;
    virtual void write(std::ostream& output, const ModelRecord& record) const = 0;
};

class KadokaJsonlCodec final : public IModelDataCodec {
public:
    /*
    {
      "責務": { "id": "この codec の識別名を返す" },
      "戻り値": { "string": "kadoka.jsonl.v2" }
    }
    */
    [[nodiscard]] std::string id() const override;

    /*
    {
      "責務": { "write": "ModelRecord を v2 の1行の JSON として書く" },
      "処理": [
        "書く前に判断結果・候補のスコア・fingerprint を検査し、違反なら書かない",
        "Pass や Error では手を書かず、decision の種類で表す"
      ],
      "引数": {
        "output": "書き出し先",
        "record": "書く ModelRecord"
      },
      "副作用": "output へ1行を書く",
      "エラー": { "invalid_argument": "判断結果・スコア・fingerprint が契約を満たさない時" }
    }
    */
    void write(std::ostream& output, const ModelRecord& record) const override;
};

/*
{
  "責務": { "make_model_record": "対局の盤面と AI の解析結果から v2 の ModelRecord を作る" },
  "処理": [
    "判断結果は inspection.output.decision をそのまま写す",
    "候補の value と Q は candidate_value_score・candidate_q_score で型付きにする",
    "規則の同一性は game.ruleset() から取る",
    "ply は game.ply() から取る（pass を含み、Game Record の BoardState と同じ数え方）"
  ],
  "引数": {
    "game": "判断の時点の対局",
    "model_id": "モデルの識別名",
    "game_id": "対局の識別名",
    "inspection": "AI の解析結果",
    "identity": "モデル・コード・入力契約の同一性。省略時は未知"
  },
  "戻り値": { "ModelRecord": "v2 の記録" }
}
*/
[[nodiscard]] ModelRecord make_model_record(
    const Game& game,
    const std::string& model_id,
    const std::string& game_id,
    const AIInspection& inspection,
    const ModelRecordIdentity& identity = {});

/*
{
  "責務": { "parse_model_record": "ModelRecord を1行の JSON から読む。v1 と v2 の両方を受け付け、v2 の形で返す（#446）" },
  "処理": [
    "format が kadoka.model_record.v2 なら全項目を読む",
    "format が kadoka.model_record.v1 なら v2 へ移行する（下の補足）",
    "判断結果の種類に合わない項目（Pass に手がある等）は拒否する"
  ],
  "引数": { "line": "1行の JSON 文字列" },
  "戻り値": { "ModelRecord": "v2 の形の記録" },
  "エラー": { "invalid_argument": "JSON として不正・未知の format・契約違反の時" },
  "補足": [
    "v1 → v2 移行: 規則は標準（ruleset は standard・版 1）、同一性は空、診断の版は 1",
    "v1 の selected_move が合法手に含まれれば Move、含まれなければ Pass とする。v1 は Pass を 0,0 の手として書いていたため、合法手で判定する",
    "v1 の候補は Heuristic・SideToMove・Estimated・unspecified scale の ScoreValue に移す"
  ]
}
*/
[[nodiscard]] ModelRecord parse_model_record(std::string_view line);

/*
{
  "責務": { "model_artifact_ref": "ModelRecordIdentity のモデル fingerprint を、共有の ArtifactRef（種類は Model）へ変換する（#457）" },
  "処理": [
    "model_fingerprint が空（未知）なら参照を作らない",
    "値があれば fingerprint の形式を確かめ、Model の参照にする（locator は空）"
  ],
  "引数": { "identity": "モデル記録の同一性" },
  "戻り値": { "optional<ArtifactRef>": "未知なら空、既知なら Model の参照" },
  "エラー": { "invalid_argument": "model_fingerprint の形式が正しくない時" }
}
*/
[[nodiscard]] std::optional<ArtifactRef> model_artifact_ref(const ModelRecordIdentity& identity);

}  // namespace kadoka::othello
