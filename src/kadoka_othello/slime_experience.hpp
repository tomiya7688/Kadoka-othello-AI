#pragma once

#include <cstddef>
#include <vector>

#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/slime_memory.hpp"

namespace kadoka::othello::slime {

/*
{
  "責務": { "ExperienceImportOptions": "棋譜から記憶を作る時の由来と、同じ経験を繰り返す回数を指定する" },
  "フィールド": {
    "source": "取り込む手の由来（教師データか、自己の出力か）",
    "repeat_exposure": "同じ局面と指し手を経験させる回数。1以上"
  },
  "補足": [
    "2回目以降の経験は、記憶の複製ではなく再経験として扱う"
  ]
}
*/
struct ExperienceImportOptions {
    ExperienceSource source{ExperienceSource::Teacher};
    std::size_t repeat_exposure{1};
};

/*
{
  "責務": { "ExperienceImportSummary": "取り込みの件数の内訳" },
  "フィールド": {
    "games": "取り込んだ棋譜の件数",
    "moves": "経験にした指し手の件数（繰り返しを含まない）",
    "passes": "パスとして数えた件数。パスは経験にしない",
    "inserted": "新しく配置された記憶の件数",
    "refreshed": "既存記憶の再経験の件数",
    "unplaced": "配置できず残らなかった件数"
  }
}
*/
struct ExperienceImportSummary {
    std::size_t games{0};
    std::size_t moves{0};
    std::size_t passes{0};
    std::size_t inserted{0};
    std::size_t refreshed{0};
    std::size_t unplaced{0};
};

/*
{
  "責務": { "import_game_record": "1局の棋譜から、局面と指し手の経験を記憶表へ入れる" },
  "処理": [
    "棋譜を検証し、先頭の盤面から手順どおりに再生する",
    "指し手の事象ごとに、その時点の局面と指し手の組を作る",
    "合法性を確かめてから盤面を進め、手番を入れ替える",
    "パスは、本当に打てる手が無い時だけ受け付け、経験にしない",
    "経験を repeat_exposure 回、記憶表へ挿入する"
  ],
  "引数": {
    "store": "経験を入れる記憶表",
    "record": "取り込む棋譜",
    "options": "由来と繰り返し回数"
  },
  "戻り値": { "ExperienceImportSummary": "取り込みの内訳" },
  "副作用": { "store": "記憶が増える、または再経験で経路が張り直される" },
  "エラー": {
    "std::invalid_argument": "棋譜が検証に通らない、盤面が無い、非合法手、打てるのにパスした、繰り返し回数が0"
  },
  "補足": [
    "棋譜の終局や投了などの事象は、手順の再生に影響しないため無視する"
  ]
}
*/
ExperienceImportSummary import_game_record(
    SlimeMemoryStore& store,
    const GameRecord& record,
    const ExperienceImportOptions& options);

/*
{
  "責務": { "import_game_records": "複数の棋譜を順に取り込み、内訳を合算する" },
  "処理": ["棋譜ごとに import_game_record を呼び、件数を足す"],
  "引数": {
    "store": "経験を入れる記憶表",
    "records": "取り込む棋譜の一覧",
    "options": "由来と繰り返し回数"
  },
  "戻り値": { "ExperienceImportSummary": "合算した内訳" },
  "エラー": { "std::invalid_argument": "いずれかの棋譜が取り込めない（それまでの分は残る）" }
}
*/
ExperienceImportSummary import_game_records(
    SlimeMemoryStore& store,
    const std::vector<GameRecord>& records,
    const ExperienceImportOptions& options);

}  // namespace kadoka::othello::slime
