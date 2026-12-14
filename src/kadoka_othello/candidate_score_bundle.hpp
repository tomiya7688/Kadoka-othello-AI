#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/types.hpp"

namespace kadoka::othello::candidate_score {

// 候補スコア bundle の書式の識別子（#286）
inline constexpr const char* kCandidateScoreBundleFormat = "kadoka.candidate_score_bundle.v1";

/*
{
  "責務": { "BundleStatus": "bundle の完成度を表す。complete・partial・unresolved のどれか（#286）" },
  "処理": [
    "complete は全 engine が全合法手を評価し、失敗が無い",
    "partial は一部の engine または一部の手が欠けるが、完了した engine が 1 つ以上ある",
    "unresolved は完了した engine が 1 つも無い。Book 候補の判定には使えない"
  ]
}
*/
enum class BundleStatus : std::uint8_t {
    Complete,
    Partial,
    Unresolved,
};

/*
{
  "責務": { "bundle_status_name": "BundleStatus を JSON 用の文字列にする（#286）" },
  "引数": { "status": "完成度" },
  "戻り値": { "string": "complete・partial・unresolved のいずれか" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
[[nodiscard]] std::string bundle_status_name(BundleStatus status);

/*
{
  "責務": { "EngineProvenance": "engine の実行条件を再現できるように保存する（#286）" },
  "フィールド": {
    "engine_id": "engine の識別子（空は不可）",
    "engine_version": "engine の版（空は不可）",
    "search_config": "探索設定の識別子や要約（空は不可）",
    "seed": "engine の乱数 seed",
    "sampler_seed": "局面の抽出に使った sampler の seed（無ければ空）"
  },
  "補足": ["provenance が欠けた engine の結果は bundle に入れない（例外）"]
}
*/
struct EngineProvenance {
    std::string engine_id;
    std::string engine_version;
    std::string search_config;
    std::uint64_t seed{0};
    std::optional<std::uint64_t> sampler_seed;
};

/*
{
  "責務": { "EngineMoveValue": "engine が 1 つの合法手に付けた値（AI 手番視点。大きいほど良い）を保持する（#286）" },
  "フィールド": {
    "move": "評価した手",
    "value": "有限な評価値。engine ごとに尺度が違うため、bundle では生の平均に使わない"
  }
}
*/
struct EngineMoveValue {
    Position move{};
    double value{0.0};
};

/*
{
  "責務": { "EngineResult": "1 局面に対する 1 engine の評価結果（#286）" },
  "フィールド": {
    "provenance": "実行条件",
    "values": "評価できた手の値の一覧。手の重複は不可",
    "complete": "全合法手を評価できたか",
    "nodes": "探索ノード数（計測できない時は 0）",
    "time_ms": "探索時間（ミリ秒。計測できない時は 0）",
    "exact": "exact endgame の完全読みか。true の値は推定と別の field に保存する",
    "failure": "失敗理由（失敗が無ければ空）"
  }
}
*/
struct EngineResult {
    EngineProvenance provenance;
    std::vector<EngineMoveValue> values;
    bool complete{false};
    std::uint64_t nodes{0};
    double time_ms{0.0};
    bool exact{false};
    std::string failure;
};

/*
{
  "責務": { "MoveScore": "1 つの合法手について、engine をまたいだ順位と regret の要約を保持する（#286）" },
  "フィールド": {
    "move": "合法手",
    "ranks": "engine ごとの順位（1 が最善）。評価できなかった engine の位置は 0",
    "regret_max": "engine ごとの regret（最善値 - この手の値）の最大。0 以上",
    "regret_median": "regret の中央値（評価できた engine のみ）",
    "regret_p90": "regret の 90 パーセンタイル（最近順位法）",
    "evaluated_engines": "この手を評価した engine の数"
  },
  "補足": ["raw value の平均は持たない。engine 間で比べるのは順位と regret だけ"]
}
*/
struct MoveScore {
    Position move{};
    std::vector<std::size_t> ranks;
    double regret_max{0.0};
    double regret_median{0.0};
    double regret_p90{0.0};
    std::size_t evaluated_engines{0};
};

/*
{
  "責務": { "CandidateScoreBundle": "1 局面の候補手の評価をまとめた artifact。推定と exact を別に保存する（#286）" },
  "フィールド": {
    "position_key": "局面キー（book の正準形の文字列）",
    "book_version": "評価時点の book の版（checksum）",
    "lineage_ids": "局面に到達した route の識別子（監査用）",
    "status": "complete・partial・unresolved のどれか",
    "unresolved_reasons": "未完了の理由の一覧（engine_failed:<id>・missing_moves:<id>・no_complete_engine）",
    "legal_moves": "局面の合法手（位置の昇順）",
    "engine_results": "engine ごとの結果（engine_id の昇順）",
    "moves": "合法手ごとの順位と regret の要約（legal_moves と同じ順）",
    "consensus_move": "完了した engine の最善手の多数決（同点は位置が小さい方）。無ければ空",
    "agreement": "consensus_move を最善とした完了 engine の割合（0〜1）",
    "disagreement": "1 - agreement（0〜1）",
    "exact_result": "exact endgame の結果（無ければ空）。推定の regret には混ぜない"
  },
  "補足": ["bundle は Champion を変えない。Book の提案は #287 の BookProposal が作る"]
}
*/
struct CandidateScoreBundle {
    std::string position_key;
    std::string book_version;
    std::vector<std::string> lineage_ids;
    BundleStatus status{BundleStatus::Unresolved};
    std::vector<std::string> unresolved_reasons;
    std::vector<Position> legal_moves;
    std::vector<EngineResult> engine_results;
    std::vector<MoveScore> moves;
    std::optional<Position> consensus_move;
    double agreement{0.0};
    double disagreement{1.0};
    std::optional<EngineResult> exact_result;
};

/*
{
  "責務": { "build_candidate_score_bundle": "合法手と engine の結果から bundle を作る。engine の欠落や失敗は bundle を壊さず unresolved_reasons に残す（#286）" },
  "処理": [
    "engine_id の重複と provenance の欠落を拒否する",
    "値が有限か、手が合法手の中にあるか、手の重複が無いかを確かめる",
    "完了した engine ごとに、値の大きい順に順位を付け、各手の regret（最善値 - 値）を作る",
    "手ごとに regret の最大・中央値・90 パーセンタイルと、評価した engine 数を作る",
    "完了した engine の最善手の多数決を consensus_move にし、agreement と disagreement を作る",
    "exact の結果は exact_result に別に入れ、推定の計算には使わない",
    "完了した engine が 0 なら unresolved、全 engine が全手を評価したら complete、それ以外は partial にする"
  ],
  "引数": {
    "position_key": "局面キー",
    "book_version": "評価時点の book の版",
    "lineage_ids": "lineage の一覧",
    "legal_moves": "局面の合法手",
    "engine_results": "engine の結果",
    "exact_result": "exact endgame の結果（無ければ空）"
  },
  "戻り値": { "CandidateScoreBundle": "作った bundle" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "provenance の欠落、engine_id の重複、非有限の値、非合法手、手の重複、合法手が空の時" }
}
*/
[[nodiscard]] CandidateScoreBundle build_candidate_score_bundle(
    std::string position_key,
    std::string book_version,
    std::vector<std::string> lineage_ids,
    std::vector<Position> legal_moves,
    std::vector<EngineResult> engine_results,
    std::optional<EngineResult> exact_result);

/*
{
  "責務": { "FrontierPosition": "relabel の対象になる frontier 局面 1 件（#286）" },
  "フィールド": {
    "position_key": "局面キー",
    "book_version": "book の版",
    "lineage_ids": "lineage の一覧",
    "legal_moves": "合法手",
    "payload": "engine に渡す局面の文字列（盤面・手番などの表現。runner は中身を解釈しない）"
  }
}
*/
struct FrontierPosition {
    std::string position_key;
    std::string book_version;
    std::vector<std::string> lineage_ids;
    std::vector<Position> legal_moves;
    std::string payload;
};

/*
{
  "責務": { "EngineEvaluator": "1 局面を 1 engine で評価する関数。例外は runner が失敗として記録する（#286）" },
  "引数": { "position": "評価する frontier 局面" },
  "戻り値": { "EngineResult": "評価結果" }
}
*/
using EngineEvaluator = std::function<EngineResult(const FrontierPosition& position)>;

/*
{
  "責務": { "NamedEngine": "provenance つきの engine。失敗した時も engine_id で報告できるようにする（#286）" },
  "フィールド": {
    "provenance": "engine の実行条件（失敗の記録にも使う）",
    "evaluate": "評価関数"
  }
}
*/
struct NamedEngine {
    EngineProvenance provenance;
    EngineEvaluator evaluate;
};

/*
{
  "責務": { "RelabelBatchReport": "バッチの件数の要約を保持する（#286）" },
  "フィールド": {
    "total": "局面数",
    "complete": "complete の bundle 数",
    "partial": "partial の bundle 数",
    "unresolved": "unresolved の bundle 数"
  }
}
*/
struct RelabelBatchReport {
    std::size_t total{0};
    std::size_t complete{0};
    std::size_t partial{0};
    std::size_t unresolved{0};
};

/*
{
  "責務": { "run_relabel_batch": "frontier 局面を engine の列で評価し、局面キーの昇順に bundle を作る（#286）" },
  "処理": [
    "局面を position_key の昇順に並べる（入力の順序に依らず同じ結果になる）",
    "各局面で全 engine を呼ぶ。例外は engine_failed として失敗の結果にする",
    "build_candidate_score_bundle で bundle を作り、件数の要約を数える"
  ],
  "引数": {
    "positions": "frontier 局面の一覧",
    "engines": "provenance つきの engine の一覧",
    "exact_engine": "exact endgame の engine（無ければ null）",
    "report": "件数の要約の出力先（null 可）"
  },
  "戻り値": { "std::vector<CandidateScoreBundle>": "局面キーの昇順の bundle" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "局面キーが重複する時" }
}
*/
[[nodiscard]] std::vector<CandidateScoreBundle> run_relabel_batch(
    std::vector<FrontierPosition> positions,
    const std::vector<NamedEngine>& engines,
    const NamedEngine* exact_engine,
    RelabelBatchReport* report);

/*
{
  "責務": { "candidate_score_bundle_to_json": "bundle を kadoka.candidate_score_bundle.v1 の JSON 文字列にする（#286）" },
  "引数": { "bundle": "bundle" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string candidate_score_bundle_to_json(const CandidateScoreBundle& bundle);

}  // namespace kadoka::othello::candidate_score
