#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::batched_search {

/*
{
  "責務": { "NetworkRequest": "policy/value ネットワークへ渡す 1 局面分の入力（盤面・手番・合法手の mask）" },
  "フィールド": {
    "board": "評価する局面（コピーして持つ）",
    "side": "評価する局面の手番",
    "legal": "合法手（この並びに policy の各要素が対応する）"
  }
}
*/
struct NetworkRequest {
    Board board;
    Player side{Player::Black};
    std::vector<Position> legal;
};

/*
{
  "責務": { "NetworkOutput": "policy/value ネットワークの 1 局面分の出力" },
  "フィールド": {
    "policy": "合法手と同じ長さの非負の値（合計 0 なら一様分布として扱う。正規化は探索側で行う）",
    "value": "手番側から見た価値（0 は負け、0.5 は互角、1 は勝ち）"
  }
}
*/
struct NetworkOutput {
    std::vector<double> policy;
    double value{0.5};
};

/*
{
  "責務": { "PolicyValueNetwork": "batch で policy/value を返す推論器の境界。学習はしない（合成の固定関数でも実装できる）" },
  "処理": [
    "evaluate_batch は入力と同じ数・同じ順の出力を返す",
    "同じ入力に対して、batch で呼んでも 1 件ずつ呼んでも同じ出力を返すことを前提とする",
    "max_batch_size は 1 回の呼び出しで受け付ける局面数の上限（探索側が chunk に分ける）",
    "fingerprint は推論器のモデル版を識別する文字列（結果の記録に使う）"
  ],
  "補足": ["キャンセルと deadline は探索側（BatchedSearchConfig）で扱い、推論器は関与しない"]
}
*/
class PolicyValueNetwork {
public:
    virtual ~PolicyValueNetwork() = default;

    /*
    {
      "責務": { "evaluate_batch": "複数局面を 1 回の推論呼び出しで評価する" },
      "引数": { "requests": "評価する局面の列（空でも可。空なら空を返す）" },
      "戻り値": { "vector<NetworkOutput>": "requests と同じ長さ・同じ順" },
      "補足": ["呼び出し回数は探索の metrics に数える（推論回数の比較のため）"]
    }
    */
    [[nodiscard]] virtual std::vector<NetworkOutput> evaluate_batch(const std::vector<NetworkRequest>& requests) = 0;

    /*
    {
      "責務": { "max_batch_size": "1 回の evaluate_batch で受け付ける局面数の上限（1 以上）" },
      "戻り値": { "size_t": "上限の局面数" }
    }
    */
    [[nodiscard]] virtual std::size_t max_batch_size() const noexcept = 0;

    /*
    {
      "責務": { "fingerprint": "推論器のモデル版を識別する文字列を返す" },
      "戻り値": { "string": "モデル版の識別子（空でない）" }
    }
    */
    [[nodiscard]] virtual std::string fingerprint() const = 0;
};

/*
{
  "責務": { "SyntheticPolicyValueNetwork": "盤面と手番から決まる合成の固定関数で policy/value を返す推論器。学習はせず、テストと比較に使う" },
  "処理": [
    "盤面の大きさ・各マスの石・手番を FNV-1a でハッシュし、その値から policy の重みと value を決める",
    "同じ入力には常に同じ出力を返す（状態を持たない。呼び出し回数だけを数える）",
    "policy の重みは合法手ごとに決め、value は 0.25 から 0.75 の範囲に入る"
  ],
  "補足": ["学習データ・学習済みモデルは使わない。リポジトリに学習済みの値を入れない"]
}
*/
class SyntheticPolicyValueNetwork final : public PolicyValueNetwork {
public:
    /*
    {
      "責務": { "SyntheticPolicyValueNetwork": "推論器を作る。上限 batch を設定する" },
      "引数": { "max_batch": "1 回の呼び出しで受け付ける局面数の上限（1 以上、0 は 1 として扱う）" }
    }
    */
    explicit SyntheticPolicyValueNetwork(std::size_t max_batch = 64);

    /*
    {
      "責務": { "evaluate_batch": "各局面を合成の固定関数で評価し、呼び出し回数と局面数を数える" },
      "引数": { "requests": "評価する局面の列" },
      "戻り値": { "vector<NetworkOutput>": "requests と同じ長さ・同じ順" },
      "副作用": "呼び出し回数と局面数を加算する"
    }
    */
    [[nodiscard]] std::vector<NetworkOutput> evaluate_batch(const std::vector<NetworkRequest>& requests) override;

    /*
    {
      "責務": { "max_batch_size": "コンストラクタで決めた上限を返す" },
      "戻り値": { "size_t": "上限の局面数" }
    }
    */
    [[nodiscard]] std::size_t max_batch_size() const noexcept override;

    /*
    {
      "責務": { "fingerprint": "合成推論器の版の識別子を返す" },
      "戻り値": { "string": "synthetic-policy-value:v1" }
    }
    */
    [[nodiscard]] std::string fingerprint() const override;

    /*
    {
      "責務": { "inference_calls": "evaluate_batch の呼び出し回数を返す" },
      "戻り値": { "uint64": "呼び出し回数" }
    }
    */
    [[nodiscard]] std::uint64_t inference_calls() const noexcept;

    /*
    {
      "責務": { "inference_positions": "評価した局面の総数を返す" },
      "戻り値": { "uint64": "局面の総数" }
    }
    */
    [[nodiscard]] std::uint64_t inference_positions() const noexcept;

private:
    std::size_t max_batch_;
    std::uint64_t calls_{0};
    std::uint64_t positions_{0};
};

/*
{
  "責務": { "BatchedSearchConfig": "breadth-first batched 探索の設定。試行上限・波の幅・探索係数・メモリ上限・deadline・キャンセルを持つ" },
  "フィールド": {
    "simulation_budget": "試行の上限（選択 1 回が 1 試行。衝突も試行に数える）。1 以上",
    "wave_size": "1 波で同時に集める葉の数（1 以上）。1 は逐次（PUCT 相当）の基準。超える分は chunk に分けて推論する",
    "exploration_c": "探索係数 c（U = c · P · √N_parent / (1 + N_child)）",
    "max_nodes": "木のノード数の上限（メモリ上限）。展開でこれを超えそうになった時点で探索を止める",
    "deadline": "この時刻を過ぎたら、次の波の前に止める（省略時は無し）",
    "cancel": "true になったら、次の波の前に止める（省略時は無し）"
  },
  "補足": ["deadline と cancel は波の境界だけで見る。波の途中では止めない（木を途中で壊さないため）"]
}
*/
struct BatchedSearchConfig {
    std::uint64_t simulation_budget{256};
    std::size_t wave_size{8};
    double exploration_c{1.0};
    std::size_t max_nodes{1000000};
    std::optional<std::chrono::steady_clock::time_point> deadline;
    const std::atomic<bool>* cancel{nullptr};
};

/*
{
  "責務": { "StopReason": "探索が止まった理由" },
  "値": {
    "BudgetExhausted": "試行の上限に達した",
    "Deadline": "deadline を過ぎた",
    "Cancelled": "キャンセルが要求された",
    "MemoryCap": "木のノード数の上限に達した",
    "NoLegalMove": "根に合法手が無く、探索しなかった"
  }
}
*/
enum class StopReason {
    BudgetExhausted,
    Deadline,
    Cancelled,
    MemoryCap,
    NoLegalMove,
};

/*
{
  "責務": { "BatchedSearchMetrics": "1 回の探索で集めた計測値。推論の回数・バッチの大きさ・木の大きさを持つ" },
  "フィールド": {
    "simulations": "木に戻した試行（葉の評価と逆伝播が済んだもの）の数。根の訪問数と一致する",
    "collisions": "同じ波の中で同じ葉を選んだ試行の数（逆伝播しない）",
    "waves": "波の数",
    "inference_calls": "policy/value 推論器の evaluate_batch 呼び出し回数（根の展開を含む）",
    "inference_positions": "推論器が評価した局面の総数",
    "terminal_leaves": "終局の葉の数（推論せず、石差から価値を決めた）",
    "max_depth": "選択が到達した最大の深さ（根は 0）",
    "node_count": "探索後の木のノード数（根を含む）"
  }
}
*/
struct BatchedSearchMetrics {
    std::uint64_t simulations{0};
    std::uint64_t collisions{0};
    std::uint64_t waves{0};
    std::uint64_t inference_calls{0};
    std::uint64_t inference_positions{0};
    std::uint64_t terminal_leaves{0};
    std::uint64_t max_depth{0};
    std::size_t node_count{0};

    /*
    {
      "責務": { "average_batch_size": "推論 1 回あたりの平均局面数を返す" },
      "戻り値": { "double": "推論局面数 ÷ 推論回数。推論が無ければ 0" }
    }
    */
    [[nodiscard]] double average_batch_size() const noexcept;
};

/*
{
  "責務": { "BatchedRootMove": "根の合法手 1 つ分の成績。訪問数・根側から見た平均価値・prior・posterior policy を持つ" },
  "フィールド": {
    "move": "根の着手",
    "visits": "この着手の辺を通った試行数",
    "value": "根の手番側から見た平均価値。試行が無い時は、根の推論の価値",
    "prior": "ネットワークの policy（合法手の中で正規化したもの）",
    "posterior": "posterior policy（prior と平均価値から作る。合計 1）"
  }
}
*/
struct BatchedRootMove {
    Position move{};
    std::uint64_t visits{0};
    double value{0.5};
    double prior{0.0};
    double posterior{0.0};
};

/*
{
  "責務": { "BatchedSearchResult": "探索の結果。選んだ手・根の合法手ごとの成績・計測値・止まった理由・推論器の版を持つ" },
  "フィールド": {
    "best_move": "選んだ手（訪問数が最大。同数なら平均価値、それも同じなら合法手の順序が早い方）。合法手が無い時は空",
    "root_moves": "根の合法手ごとの成績（合法手の列挙順）",
    "metrics": "計測値",
    "stop_reason": "止まった理由",
    "network_fingerprint": "使った推論器の版の識別子"
  }
}
*/
struct BatchedSearchResult {
    std::optional<Position> best_move;
    std::vector<BatchedRootMove> root_moves;
    BatchedSearchMetrics metrics;
    StopReason stop_reason{StopReason::BudgetExhausted};
    std::string network_fingerprint;
};

/*
{
  "責務": { "run_batched_search": "根から breadth-first に葉を波ごとに集め、推論を batch にまとめて評価し、価値を逆伝播する探索（Issue #167）" },
  "処理": [
    "根を 1 回推論して展開し、以後は波を繰り返す（波 1 つは wave_size 個の選択・同時の推論・展開・逆伝播）",
    "選択は PUCT 形（U = c · P · √N_parent / (1 + N_child)）で行い、同じ波の中では選んだ経路に仮想の訪問（負けの扱い）を入れて散らす",
    "同じ波で同じ葉を選んだ試行は衝突として数え、逆伝播しない",
    "終局の葉は推論せず、石差から価値を決める。展開の子は合法手ごとに作り、prior は合法手の中で正規化する",
    "展開で木のノード数が max_nodes を超えるなら、その波の後で MemoryCap として止める",
    "波の境界で deadline・cancel を見て止める",
    "根の訪問数の多い手を選び、posterior（prior × exp(4 × Q) の正規化）を各手に付ける"
  ],
  "引数": {
    "root_board": "根の盤面（呼び出し側の盤面は変更しない）",
    "root_side": "根の手番",
    "network": "policy/value 推論器（呼び出し中に状態が変わる）",
    "config": "探索の設定"
  },
  "戻り値": { "BatchedSearchResult": "選んだ手・根の成績・計測値・止まった理由・推論器の版" },
  "副作用": "推論器の呼び出し回数を増やす（推論器側の状態）",
  "エラー": {
    "invalid_argument": "simulation_budget が 0、wave_size が 0、max_nodes が 0 の時"
  },
  "補足": [
    "推論器が受け付ける batch の上限を超える wave は chunk に分けて推論する。結果は分けても変わらない",
    "逐次（wave_size = 1）の基準と比べて、推論回数が減る（batch の効果）。強さの比較は実対局で行う（本関数の範囲外）"
  ]
}
*/
[[nodiscard]] BatchedSearchResult run_batched_search(
    const Board& root_board,
    Player root_side,
    PolicyValueNetwork& network,
    const BatchedSearchConfig& config);

}  // namespace kadoka::othello::batched_search
