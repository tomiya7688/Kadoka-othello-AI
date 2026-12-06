#pragma once

#include "kadoka_othello/types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::othello {

inline constexpr const char* kCandidateCoverageFormat = "kadoka.candidate_coverage.v1";

/*
{
  "責務": { "CandidateReason": "候補手が選ばれた理由を表す。1手に複数の理由が付くことがある" },
  "補足": [
    "Full: 合法手が上限以下のため全合法手を評価する",
    "TopK: 手の並び順（ordering）の上位 k 手",
    "Played: 棋譜の着手（合法な時だけ）",
    "PolicyTop: 方策（policy）の上位 k 手",
    "Negative: 上位以外から乱数（seed 固定）で選んだ負例",
    "HardNegative: 上位以外の危険そうな手から、負例の枠の一部として選んだ手"
  ]
}
*/
enum class CandidateReason : std::uint8_t {
    Full = 0,
    TopK = 1,
    Played = 2,
    PolicyTop = 3,
    Negative = 4,
    HardNegative = 5,
};

/*
{
  "責務": { "CoverageMode": "候補 coverage の大きな決定を表す" },
  "補足": [
    "None: 合法手が無い",
    "Full: 合法手が上限以下で、全部を評価する",
    "Partial: 合法手が上限を超え、理由付きで一部だけを評価する"
  ]
}
*/
enum class CoverageMode : std::uint8_t {
    None = 0,
    Full = 1,
    Partial = 2,
};

/*
{
  "責務": { "MoveScore": "手ごとの点数（方策・並び順）を保持する" },
  "フィールド": {
    "move": "対象の手",
    "score": "点数。有限の値であること。方策は 0 以上、並び順は任意の実数"
  }
}
*/
struct MoveScore {
    Position move{};
    double score{};
};

/*
{
  "責務": { "CandidateCoverageBudget": "1局面あたりの候補上限と、top-k・負例の割合を表す" },
  "フィールド": {
    "max_candidates": "1局面で評価する手の上限。合法手がこれ以下なら全合法手を評価する。0 は不可",
    "top_k": "並び順の上位から選ぶ手の数（上限まで）",
    "policy_top_k": "方策の上位から選ぶ手の数（方策が無ければ選ばない）",
    "negative_ratio_percent": "合法手数に対する負例の割合（%）。切り上げ。0 から 100 まで",
    "hard_negative_ratio_percent": "合法手数に対する危険そうな手（hard negative）の割合（%）。切り上げ。負例の枠の内側に充てる。0 から 100 まで",
    "negative_count": "負例の目標数を直接指定する（#205）。指定時は negative_ratio_percent より優先する。空なら割合で決める。上限や残りの手で届かない分は decision.negative_shortfall に残す"
  },
  "補足": [
    "既定値は max_candidates 12・top_k 6・policy_top_k 2・負例 20%・hard negative 5% とする（保守的な値）",
    "negative_count を指定した時、全合法手を評価する（Full）なら負例の目標は 0 とする（全手を評価するため負例の区別が無い）",
    "負例の枠は top-k より先に確保し、上位だけで枠が埋まらないようにする",
    "hard negative は負例の枠を超えない。危険な手が無ければ枠の分は通常の負例になる"
  ]
}
*/
struct CandidateCoverageBudget {
    std::size_t max_candidates{12};
    std::size_t top_k{6};
    std::size_t policy_top_k{2};
    std::size_t negative_ratio_percent{20};
    std::size_t hard_negative_ratio_percent{5};
    // 負例の目標数を直接指定する（#205）。空なら negative_ratio_percent から決める
    std::optional<std::size_t> negative_count{};
};

/*
{
  "責務": { "CandidateCoverageInput": "候補 coverage の純粋関数への入力を保持する" },
  "フィールド": {
    "legal_moves": "合法手の全体。重複は不可。順序は問わない",
    "played_move": "棋譜の着手。合法手に含まれない時は候補にせず、決定に記録する",
    "ordering": "top-k 用の並び順の点数。空なら手の位置の昇順を使う",
    "policy": "policy-top 用の方策。空なら policy-top は選ばない",
    "dangerous_moves": "hard negative 用の危険そうな手（hard_negative.hpp の dangerous_looking_moves で盤面から求める）。空なら hard negative は選ばない。合法手でない手は無視する",
    "budget": "候補上限と割合",
    "game_id / ply": "乱数 stream の識別子（SeedContext に渡す）",
    "root_seed": "根の seed。同じ入力と seed なら同じ結果になる"
  },
  "補足": ["入力は盤面を持たない。合法手と点数だけで決まる純粋な選択である"]
}
*/
struct CandidateCoverageInput {
    std::vector<Position> legal_moves;
    std::optional<Position> played_move;
    std::vector<MoveScore> ordering;
    std::vector<MoveScore> policy;
    std::vector<Position> dangerous_moves;
    CandidateCoverageBudget budget{};
    std::string game_id;
    std::uint64_t ply{};
    std::uint64_t root_seed{1};
};

/*
{
  "責務": { "CoverageCandidate": "選ばれた1手と、その手を選んだ理由の集合を保持する" },
  "フィールド": {
    "move": "選ばれた手",
    "reasons": "選んだ理由。CandidateReason の昇順で重複しない"
  }
}
*/
struct CoverageCandidate {
    Position move{};
    std::vector<CandidateReason> reasons;
};

/*
{
  "責務": { "CandidateCoverageDecision": "coverage の決定と、その根拠になった数値を保持する" },
  "フィールド": {
    "mode": "None・Full・Partial のいずれか",
    "decision_reason": "決定の理由（no_legal_move・within_budget・budget_limited）",
    "branching": "合法手の数（分岐数）",
    "max_candidates / top_k / policy_top_k / negative_ratio_percent / hard_negative_ratio_percent": "使った budget の値",
    "negative_quota": "負例として確保した枠の数（hard negative を含む）",
    "hard_negative_quota": "負例の枠のうち危険そうな手に充てる枠の数",
    "negative_target": "負例の目標数（固定数または割合から決めた数）。全合法手を評価する時は 0（#205）",
    "negative_selected": "実際に選んだ負例の数（hard negative を含む）（#205）",
    "negative_shortfall": "目標に届かなかった負例の数（目標 - 選んだ数。上限と残りの手で決まる）（#205）",
    "negative_count_fixed": "負例の数を直接指定したか（#205）",
    "dangerous_count": "合法手のうち危険そうな手の数",
    "played_included": "棋譜の着手を候補に入れたか",
    "ignored_score_count": "合法手でない手に付いていた点数として無視した件数",
    "seed_context": "乱数 stream の正準な文字列（serialize_seed_context の結果）",
    "candidate_order": "候補の並び順の名前（move_position_ascending:v1）"
  }
}
*/
struct CandidateCoverageDecision {
    CoverageMode mode{CoverageMode::None};
    std::string decision_reason;
    std::size_t branching{};
    std::size_t max_candidates{};
    std::size_t top_k{};
    std::size_t policy_top_k{};
    std::size_t negative_ratio_percent{};
    std::size_t hard_negative_ratio_percent{};
    std::size_t negative_quota{};
    std::size_t hard_negative_quota{};
    std::size_t negative_target{};
    std::size_t negative_selected{};
    std::size_t negative_shortfall{};
    bool negative_count_fixed{false};
    std::size_t dangerous_count{};
    bool played_included{false};
    std::size_t ignored_score_count{};
    std::string seed_context;
    std::string candidate_order;
};

/*
{
  "責務": { "CandidateCoverage": "選ばれた候補の一覧（手の位置の昇順）と決定をまとめて保持する" },
  "フィールド": {
    "candidates": "選ばれた手。手の位置の昇順",
    "decision": "決定と根拠"
  }
}
*/
struct CandidateCoverage {
    std::vector<CoverageCandidate> candidates;
    CandidateCoverageDecision decision;
};

/*
{
  "責務": { "candidate_reason_name": "候補の理由を artifact 用の固定文字列へ変換する" },
  "引数": { "reason": "変換する理由" },
  "戻り値": { "string_view": "full・top_k・played・policy_top・negative のいずれか" }
}
*/
[[nodiscard]] std::string_view candidate_reason_name(CandidateReason reason) noexcept;

/*
{
  "責務": { "select_candidate_coverage": "合法手・棋譜の着手・点数・budget から評価する手を決定論的に選ぶ" },
  "引数": { "input": "選択の入力。変更しない" },
  "戻り値": { "CandidateCoverage": "選んだ手（位置の昇順）と理由・決定" },
  "処理": [
    "合法手が0件なら None とし、候補を空にする",
    "合法手が max_candidates 以下なら Full とし、全合法手を Full 理由で選ぶ",
    "それ以外は Partial とし、棋譜の着手・方策の上位・並び順の上位を上限まで選ぶ",
    "負例の枠（合法手数 × 割合、切り上げ）は上位の選択より先に確保する",
    "負例は上位以外の手から、SeedContext（purpose=sampling）の乱数で選ぶ",
    "負例の枠のうち hard_negative 用の分（合法手数 × hard 割合、切り上げ、枠を超えない）は、上位以外の危険そうな手から先に選ぶ",
    "残りの負例の枠は、hard negative を除いた上位以外の手から選ぶ",
    "乱数は mt19937_64 の出力を剰余で使い、標準ライブラリ実装に依らず同じ結果になるようにする"
  ],
  "エラー": [
    "legal_moves に重複がある、max_candidates が 0、negative_ratio_percent または hard_negative_ratio_percent が 100 を超える場合は std::invalid_argument",
    "点数が有限でない、または方策が負の場合は std::invalid_argument",
    "game_id は空でよいが、乱数の文脈の作成に失敗した場合は std::invalid_argument"
  ],
  "副作用": "なし",
  "補足": [
    "合法手でない手の点数は無視し、decision.ignored_score_count に数える",
    "棋譜の着手が合法手に無ければ候補に入れず、decision.played_included を false にする",
    "同じ入力と root_seed から常に同じ結果になる"
  ]
}
*/
[[nodiscard]] CandidateCoverage select_candidate_coverage(const CandidateCoverageInput& input);

/*
{
  "責務": { "candidate_coverage_to_json": "候補 coverage を kadoka.candidate_coverage.v1 の1行 JSON 文字列にする" },
  "引数": { "coverage": "書き出す coverage" },
  "戻り値": { "string": "JSON 文字列（改行なし）" },
  "補足": ["relabel 記録の形式（kadoka.relabel_record.v2）は変更しない（この JSON は記録に含めない）"]
}
*/
[[nodiscard]] std::string candidate_coverage_to_json(const CandidateCoverage& coverage);

} // namespace kadoka::othello
