#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/slime_memory.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::slime {

/*
{
  "責務": { "RecallTiming": "想起にかかる仮想時間の定数。経路が長いほど遅くなる" },
  "フィールド": {
    "base_delay_ticks": "想起を始めるまでの固定の遅れ",
    "signal_delay_ticks": "経路の魔素1つを伝わるのに要する時間",
    "thinking_deadline_ticks": "思考期限。想起時間がこれを超えると、記憶はあっても想起できない"
  },
  "補足": [
    "想起時間 = base_delay_ticks + 経路長 * signal_delay_ticks",
    "時計は実時間ではなく仮想時間（tick）なので、テストは再現する"
  ]
}
*/
struct RecallTiming {
    std::uint64_t base_delay_ticks{2};
    std::uint64_t signal_delay_ticks{1};
    std::uint64_t thinking_deadline_ticks{16};
};

/*
{
  "責務": { "recall_delay_ticks": "経路長から想起までの仮想時間を求める" },
  "処理": ["基礎の遅れに、経路長と信号の遅れの積を足す"],
  "引数": {
    "timing": "想起の定数",
    "path_length": "記憶の経路長"
  },
  "戻り値": { "uint64_t": "想起に要する仮想時間" }
}
*/
[[nodiscard]] std::uint64_t recall_delay_ticks(const RecallTiming& timing, std::size_t path_length);

/*
{
  "責務": { "VirtualClock": "思考に使った仮想時間を数える決定的な時計" },
  "フィールド": { "now_": "これまでに使った仮想時間" },
  "補足": ["実時間を読まないので、同じ入力なら必ず同じ値になる"]
}
*/
class VirtualClock {
public:
    /*
    {
      "責務": { "now": "使った仮想時間を返す" },
      "戻り値": { "uint64_t": "使った仮想時間（tick）" }
    }
    */
    [[nodiscard]] std::uint64_t now() const noexcept;

    /*
    {
      "責務": { "advance": "仮想時間を進める" },
      "処理": ["now_ に ticks を足す"],
      "引数": { "ticks": "進める量" },
      "副作用": { "now_": "増える" }
    }
    */
    void advance(std::uint64_t ticks) noexcept;

private:
    std::uint64_t now_{0};
};

/*
{
  "責務": { "RecallCandidate": "局面に紐づく1件の候補記憶と、その想起までの仮想時間" },
  "フィールド": {
    "memory_id": "候補の記憶の識別子",
    "move": "記憶された指し手",
    "arrival_ticks": "想起が届くまでの仮想時間"
  }
}
*/
struct RecallCandidate {
    MemoryId memory_id{kNoMemory};
    Move move{};
    std::uint64_t arrival_ticks{0};
};

/*
{
  "責務": { "RecallScan": "局面の候補を集めた結果と、合法手ガードで除いた件数" },
  "フィールド": {
    "candidates": "合法な指し手の候補（識別子順）",
    "illegal_skipped": "記憶されていたが、今の合法手に無い指し手として除いた件数"
  }
}
*/
struct RecallScan {
    std::vector<RecallCandidate> candidates;
    std::size_t illegal_skipped{0};
};

/*
{
  "責務": { "LookupResult": "局面の想起の結果。指し手が無い時は弱いフォールバックの指し手を入れる" },
  "フィールド": {
    "outcome": "想起の結果の種類",
    "move": "選んだ指し手。合法手が無ければ空",
    "fallback_used": "フォールバックの指し手を使ったか",
    "memory_id": "想起の対象になった記憶。無ければ kNoMemory",
    "arrival_ticks": "選んだ記憶の想起時間。無ければ 0",
    "illegal_skipped": "合法手ガードで除いた件数"
  }
}
*/
struct LookupResult {
    RecallOutcome outcome{RecallOutcome::Miss};
    std::optional<Move> move;
    bool fallback_used{false};
    MemoryId memory_id{kNoMemory};
    std::uint64_t arrival_ticks{0};
    std::size_t illegal_skipped{0};
};

/*
{
  "責務": { "scan_recall_candidates": "局面と同じ記憶を探し、合法な指し手だけを想起候補にする" },
  "処理": [
    "局面の同一性を文字列にし、記憶の局面と比べる",
    "記憶の指し手が合法手に無ければ除き、件数を数える",
    "残りの記憶に、経路長から想起時間を付ける"
  ],
  "引数": {
    "store": "記憶表",
    "query": "探す局面の同一性（規則・寸法・手番・盤面）",
    "legal_moves": "今の局面の合法手",
    "timing": "想起の定数"
  },
  "戻り値": { "RecallScan": "候補と除いた件数" },
  "補足": ["候補は記憶の識別子順に並ぶ（同じ入力で同じ順序になるため）"]
}
*/
[[nodiscard]] RecallScan scan_recall_candidates(
    const SlimeMemoryStore& store,
    const PositionIdentity& query,
    const std::vector<Move>& legal_moves,
    const RecallTiming& timing);

/*
{
  "責務": { "choose_weak_fallback": "記憶が無い・期限切れの時に、合法手から乱数で弱い指し手を選ぶ" },
  "処理": ["合法手が無ければ nullopt を返す", "乱数で1手選ぶ"],
  "引数": {
    "legal_moves": "今の局面の合法手",
    "rng": "乱数源（記憶表の乱数を渡すと、保存と読込で同じ列になる）"
  },
  "戻り値": { "optional<Move>": "選んだ手。合法手が無ければ nullopt" }
}
*/
[[nodiscard]] std::optional<Move> choose_weak_fallback(
    const std::vector<Move>& legal_moves,
    SlimeRng& rng);

/*
{
  "責務": { "lookup_position": "局面の記憶から、最初に届いた指し手を選ぶ。届かなければフォールバックする" },
  "処理": [
    "scan_recall_candidates で候補を集める",
    "候補が無ければ Miss としてフォールバックする",
    "想起時間が最も短い候補を選ぶ（同時刻は記憶の識別子が小さい方）",
    "想起時間が思考期限を超えれば RememberedNotRecalled とし、思考時間は期限まで使ったとして時計を進める",
    "期限内なら Hit とし、想起時間まで時計を進める",
    "結果を記憶表の想起の累計に記録する"
  ],
  "引数": {
    "store": "記憶表（累計と乱数を更新する）",
    "query": "探す局面の同一性",
    "legal_moves": "今の局面の合法手",
    "timing": "想起の定数",
    "clock": "思考時間を進める仮想時計"
  },
  "戻り値": { "LookupResult": "結果。指し手が選べなければ move は空" },
  "副作用": {
    "store": "想起の累計と乱数の状態が変わる",
    "clock": "思考に使った仮想時間だけ進む"
  },
  "補足": [
    "想起できなかった記憶は消さない（RememberedNotRecalled の状態を残す）",
    "合法手が無い局面では move は空になる"
  ]
}
*/
[[nodiscard]] LookupResult lookup_position(
    SlimeMemoryStore& store,
    const PositionIdentity& query,
    const std::vector<Move>& legal_moves,
    const RecallTiming& timing,
    VirtualClock& clock);


}  // namespace kadoka::othello::slime
