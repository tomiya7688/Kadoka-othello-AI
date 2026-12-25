#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "kadoka_othello/book_proposal.hpp"
#include "kadoka_othello/candidate_score_bundle.hpp"
#include "kadoka_othello/opening_generation.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::opening_cycle {

// 1 周の報告の書式の識別子（#71）
inline constexpr const char* kOpeningCycleReportFormat = "kadoka.opening_cycle_report.v1";

/*
{
  "責務": { "Observation": "対局から集めた 1 件の観測。off-book の局面（frontier の候補）と、その出現頻度と不確かさを持つ（#71）" },
  "フィールド": {
    "position_key": "局面キー（book の正準形の文字列）",
    "route_id": "局面に到達した route の識別子。集約の時は , で連結する",
    "on_book": "Champion の book に載っている局面なら true。collect の段階で除く",
    "frequency": "観測された回数（1 以上）",
    "uncertainty": "engine 間の不確かさの指標（0〜1）。mine の順位付けに使う",
    "legal_moves": "局面の合法手。空の観測は collect で除く",
    "payload": "engine に渡す局面の文字列（runner は中身を解釈しない）"
  }
}
*/
struct Observation {
    std::string position_key;
    std::string route_id;
    bool on_book{false};
    std::size_t frequency{1};
    double uncertainty{0.0};
    std::vector<Position> legal_moves;
    std::string payload;
};

/*
{
  "責務": { "ChampionBook": "現在の正式版の book。局面キーから固定手への対応と版（checksum・世代）を持つ（#71）" },
  "フィールド": {
    "checksum": "entries から決まる book の checksum（sha256:<64桁>）",
    "generation": "この book の世代番号",
    "entries": "局面キーから entry への対応（読み取り専用の view と同じ形）"
  },
  "補足": ["promote の executor だけが次の版を作る。提案の段階は変えない"]
}
*/
struct ChampionBook {
    std::string checksum;
    std::uint64_t generation{0};
    std::map<std::string, book_proposal::ChampionEntryView> entries;
};

/*
{
  "責務": { "ModelResult": "train の段階が出す fallback model の結果。holdout の精度と global の退行を持つ（#71）" },
  "フィールド": {
    "checksum": "model の checksum（成果物の識別子）",
    "holdout_before": "Champion の holdout frontier 精度（0〜1）",
    "holdout_after": "candidate の holdout frontier 精度（0〜1）",
    "global_regression": "global fallback の退行量（0 以上。改善なら 0）"
  }
}
*/
struct ModelResult {
    std::string checksum;
    double holdout_before{0.0};
    double holdout_after{0.0};
    double global_regression{0.0};
};

/*
{
  "責務": { "TrainFunction": "eligible な提案から fallback model を学習し、holdout の結果を返す（#71）" },
  "処理": "学習器の本体は呼び出し側が渡す。本モジュールは学習器を持たない（#288 の未実装部分）",
  "引数": { "eligible": "eligible な提案の一覧", "champion": "現在の正式版の book" },
  "戻り値": { "ModelResult": "学習の結果" },
  "エラー": { "std::exception": "学習に失敗した時（train の段階が failed になる）" }
}
*/
using TrainFunction = std::function<ModelResult(const std::vector<book_proposal::BookProposal>& eligible,
                                                const ChampionBook& champion)>;

/*
{
  "責務": { "CycleOptions": "1 周の設定。段階の予算・閾値・engine・監査結果・seed を持つ（#71）" },
  "フィールド": {
    "seed_checksum": "seed route の checksum。build_bundle の結果と一致しなければ失敗する",
    "config_hash": "設定の hash（段階の識別子に入る）",
    "code_version": "コードの版（段階の識別子に入る）",
    "min_frequency": "mine が採用する最小の出現頻度",
    "max_frontier": "mine の budget。順位付け後にこの件数までしか relabel しない",
    "profile": "提案の適格性の閾値",
    "engines": "relabel に使う engine の一覧（provenance つき）",
    "worst_reply_risk": "局面キーごとの最悪応手の危険フラグ。載っていない局面は未監査として危険扱い（安全側）",
    "train": "fallback model の学習関数",
    "min_holdout_gain": "gate が要求する holdout 精度の改善量の下限",
    "max_global_regression": "gate が許す global の退行量の上限"
  }
}
*/
struct CycleOptions {
    std::string seed_checksum;
    std::string config_hash;
    std::string code_version;
    std::size_t min_frequency{2};
    std::size_t max_frontier{16};
    book_proposal::ProposalProfile profile{};
    std::vector<candidate_score::NamedEngine> engines;
    std::map<std::string, bool> worst_reply_risk;
    TrainFunction train;
    double min_holdout_gain{0.0};
    double max_global_regression{0.0};
};

/*
{
  "責務": { "CyclePayload": "段階の成果物の中身。次の段階は checksum からこれを読む。resume の時もここから読み直す（#71）" },
  "フィールド": {
    "observations": "collect・aggregate・mine の観測の一覧",
    "dropped_no_legal_moves": "collect が合法手が無いとして除いた件数",
    "off_book_count": "collect が残した off-book の観測の件数",
    "bundles": "relabel の bundle の一覧（局面キーの昇順）",
    "relabel": "relabel の件数の要約",
    "worst_reply_risk": "audit の段階で使った危険フラグ（frontier の局面だけ）",
    "proposals": "propose の段階の提案（resolve_conflicts 済み）",
    "eligible_count": "eligible な提案の数",
    "hold_count": "hold の提案の数",
    "reject_count": "reject の提案の数",
    "model": "train の段階の結果",
    "promotable": "gate の判定",
    "gate_reasons": "gate が不合格にした理由（合格なら空）",
    "champion": "promote の段階が作った次の正式版（promote 以外では空）"
  }
}
*/
struct CyclePayload {
    std::vector<Observation> observations;
    std::size_t dropped_no_legal_moves{0};
    std::size_t off_book_count{0};
    std::vector<candidate_score::CandidateScoreBundle> bundles;
    candidate_score::RelabelBatchReport relabel;
    std::map<std::string, bool> worst_reply_risk;
    std::vector<book_proposal::BookProposal> proposals;
    std::size_t eligible_count{0};
    std::size_t hold_count{0};
    std::size_t reject_count{0};
    ModelResult model;
    bool promotable{false};
    std::vector<std::string> gate_reasons;
    ChampionBook champion;
};

/*
{
  "責務": { "CyclePayloadStore": "成果物の checksum から中身への対応。成功した段階の中身を残し、再実行の時に読み直せるようにする（#71）" },
  "補足": ["ArtifactStore（段階の識別子から checksum）と組で使う。同じ store を渡した再実行では、成功済みの段階は中身を読むだけにする"]
}
*/
using CyclePayloadStore = std::map<std::string, CyclePayload>;

/*
{
  "責務": { "OpeningCycleReport": "1 周の結果。世代の記録・正式版の前後・coverage・件数・判定を持つ（#71）" },
  "フィールド": {
    "run": "世代の実行の結果（段階の記録と provenance の checksum）",
    "champion_before": "周の開始時の正式版",
    "champion_after": "周の終了後の正式版。gate 不合格・失敗・dry-run の時は champion_before と同じ",
    "frontier_count": "mine が選んだ frontier 局面の数",
    "coverage_before": "frontier のうち champion_before に entry がある割合（frontier が 0 件の時は 0）",
    "coverage_after": "frontier のうち champion_after に entry がある割合（frontier が 0 件の時は 0）",
    "payload": "最後に読んだ段階の中身（監査用）"
  }
}
*/
struct OpeningCycleReport {
    opening_generation::GenerationRun run;
    ChampionBook champion_before;
    ChampionBook champion_after;
    std::size_t frontier_count{0};
    double coverage_before{0.0};
    double coverage_after{0.0};
    CyclePayload payload;
};

/*
{
  "責務": { "run_opening_cycle": "collect から promote までの 1 周を、段階の中身を次の段階へ渡しながら実行する（#71）" },
  "処理": [
    "collect: off-book の観測だけを残し、合法手の無い観測は除く",
    "aggregate: 局面キーごとに頻度を合計し、不確かさは最大を取り、route を連結する",
    "mine: 頻度と不確かさの積で順位を付け、min_frequency 以上を budget の件数まで選ぶ",
    "relabel: 選んだ局面を run_relabel_batch で engine に評価させる",
    "worst_reply_audit: 危険フラグを frontier の局面に対応させ、未監査は危険扱いにする",
    "propose: make_proposal で提案を作り、resolve_conflicts で衝突を hold にする",
    "train: 呼び出し側の学習関数で model を作る。学習関数が無ければ失敗にする",
    "build_bundle: seed の checksum を確かめ、eligible の提案から bundle の checksum を作る",
    "gate: eligible が 1 件以上、holdout の改善が下限以上、global の退行が上限以下の時だけ合格にする",
    "promote（任意）: gate が合格の時だけ、eligible の提案を次の正式版へ反映する",
    "各段階の中身は checksum を鍵に payloads へ保存し、次の段階は前段の checksum から読む"
  ],
  "引数": {
    "observations": "対局から集めた観測の一覧",
    "champion": "周の開始時の正式版",
    "options": "1 周の設定",
    "store": "段階の成果物の保存先（再実行時に同じ store を渡す）",
    "payloads": "成果物の中身の保存先（store と組で同じものを渡す）",
    "dry_run": "true なら promote しない"
  },
  "戻り値": { "OpeningCycleReport": "1 周の結果。champion は gate 合格の時だけ変わる" },
  "副作用": "store と payloads に成功した段階の情報を追加する。正式版の pointer は変えない（呼び出し側が champion_after を採用する）",
  "エラー": { "std::invalid_argument": "engine が空の時。段階の失敗（train 未設定を含む）は例外にせず、run の decision を failed にする" }
}
*/
[[nodiscard]] OpeningCycleReport run_opening_cycle(const std::vector<Observation>& observations,
                                                   const ChampionBook& champion, const CycleOptions& options,
                                                   opening_generation::ArtifactStore& store,
                                                   CyclePayloadStore& payloads, bool dry_run);

/*
{
  "責務": { "book_checksum_of": "book の entries から checksum を作る。局面キーの昇順に固定して hash にする（#71）" },
  "処理": ["局面キー・手の行・entry_id を昇順に連結し、sha256 にする。入力の順序には依らない"],
  "引数": { "entries": "局面キーから entry への対応" },
  "戻り値": { "string": "sha256:<64桁>" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string book_checksum_of(const std::map<std::string, book_proposal::ChampionEntryView>& entries);

/*
{
  "責務": { "opening_cycle_report_to_json": "1 周の結果を kadoka.opening_cycle_report.v1 の JSON にする（#71）" },
  "処理": [
    "generation の識別子・判定・正式版の前後の checksum と世代を書く",
    "frontier の件数・coverage の前後・提案の件数（eligible・hold・reject）・model の holdout 精度と global の退行を書く",
    "段階の記録を計画の順に書く（reused・state・failure を含む）"
  ],
  "引数": { "report": "1 周の結果" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string opening_cycle_report_to_json(const OpeningCycleReport& report);

}  // namespace kadoka::othello::opening_cycle
