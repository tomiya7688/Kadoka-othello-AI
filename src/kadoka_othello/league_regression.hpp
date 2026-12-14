#pragma once

#include "kadoka_othello/league.hpp"
#include "kadoka_othello/league_registry.hpp"
#include "kadoka_othello/league_scheduler.hpp"

#include <cstddef>
#include <iosfwd>
#include <string>
#include <vector>

namespace kadoka::othello {

inline constexpr const char* kLeagueRegressionFormat = "kadoka.league_regression.v1";

/*
{
  "責務": { "LeagueRegressionRow": "現チャンピオンと1つの履歴参加者の組の結果を表す（#197）" },
  "フィールド": {
    "champion_participant_id・opponent_participant_id": "組の両側の参加者 ID",
    "opponent_checkpoint_id": "履歴参加者の世代 ID。無ければ空",
    "games・wins・losses・draws": "チャンピオンの側から数えた対局数と勝敗。games は三つの和",
    "score": "勝ち 1・引き分け 0.5 の平均",
    "champion_failures・opponent_failures":
"時間切れ・異常終了・中断・再試行上限の投了で負けた回数。負けた側に帰属させる"
  },
  "補足": ["Unknown（v1 の記録）の失敗は数えない。投了扱いの対局は勝敗にも含める（#194）"]
}
*/
struct LeagueRegressionRow {
    std::string champion_participant_id;
    std::string opponent_participant_id;
    std::string opponent_checkpoint_id;
    std::size_t games{};
    std::size_t wins{};
    std::size_t losses{};
    std::size_t draws{};
    double score{};
    std::size_t champion_failures{};
    std::size_t opponent_failures{};
};

/*
{
  "責務": { "LeagueRegressionReport": "1 盤面の回帰結果の成果物を表す（#197）" },
  "フィールド": {
    "board_size": "盤面の一辺",
    "rating_pool": "Rating の単位の canonical text（rating_pool_key_text）",
    "rows": "組ごとの結果。champion_participant_id・opponent_participant_id の順に並ぶ"
  },
  "補足": ["同じ対局記録からは、同じバイト列の報告になる。Rating は含めない（Rating は Registry に保存する）"]
}
*/
struct LeagueRegressionReport {
    std::size_t board_size{};
    std::string rating_pool;
    std::vector<LeagueRegressionRow> rows;
};

/*
{
  "責務": { "build_league_regression_report": "回帰の対局記録から、組ごとの結果の報告を作る（#197）" },
  "処理": [
    "組の一覧から、対局が無い組も含めた行を先に作る",
    "各対局を、チャンピオンと履歴参加者の組の行へ数える。どちらの色でも同じ行に入る",
    "負けた側の失敗理由が Unknown 以外なら、その側の失敗として数える"
  ],
  "引数": {
    "registry": "組の参加者を引く Registry",
    "board_size": "盤面の一辺",
    "pairings": "run_registry_schedule に渡した組。first が Champion、second が HallOfFame",
    "result": "run_registry_schedule の結果"
  },
  "戻り値": "組ごとの結果の報告",
  "エラー": "組の対局が組の一覧に無い、または勝敗が記録と一致しない時は std::runtime_error"
}
*/
[[nodiscard]] LeagueRegressionReport build_league_regression_report(const LeagueRegistry& registry,
                                                                    std::size_t board_size,
                                                                    const std::vector<LeagueRegistryPairing>& pairings,
                                                                    const LeagueRunResult& result);

/*
{
  "責務": { "write_league_regression_json": "回帰の報告を kadoka.league_regression.v1 の JSON として書く（#197）" },
  "引数": {
    "report": "書く報告",
    "output": "書き出し先"
  },
  "補足": ["キーの順と数値の書式を固定し、同じ報告から同じバイト列を出す"]
}
*/
void write_league_regression_json(const LeagueRegressionReport& report, std::ostream& output);

/*
{
  "責務": { "require_league_registry_complete": "読めない行が一つでもある Registry では、回帰を開始させない（#197）" },
  "処理": [
    "unavailable が空なら何もしない",
    "空でない時は、読めなかった参加者の ID と理由を並べて例外にする"
  ],
  "引数": { "loaded": "read_league_registry_jsonl_checked の結果" },
  "エラー": "unavailable が空でない時は std::runtime_error。何も対局せず、Registry も書き換えない（fail closed）"
}
*/
void require_league_registry_complete(const LeagueRegistryLoadResult& loaded);

} // namespace kadoka::othello
