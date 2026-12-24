#include "kadoka_othello/move_ordering.hpp"

#include <algorithm>
#include <utility>

#include "kadoka_othello/mobility_features.hpp"

namespace kadoka::othello::move_ordering {

namespace {

// 点数の尺度。角・相手のパスは大きく加点し、相手の合法手数の差は小さい係数で効かせる
constexpr long long kCornerBonus = 10000;
constexpr long long kForcedPassBonus = 5000;
constexpr long long kMobilityWeight = 10;
// killer の手に与える加点。角・相手のパスより小さく、履歴より大きい
constexpr long long kKillerBonus = 3000;
// 履歴点を点数へ換算する除数（履歴点 / 8 を加点し、角・パス・相手の合法手数の差を大きく崩さない）
constexpr long long kHistoryDivisor = 8;
// 合成 prior の点数。辺の手は加点、X 打ち（角の斜め隣）は減点する（学習値ではない固定値）
constexpr long long kPriorEdgeWeight = 300;
constexpr long long kPriorXSquarePenalty = 300;

/*
{
  "責務": { "is_corner": "マスが盤の四隅のどれかか判定する" },
  "引数": {
    "board": "盤面（一辺の大きさを使う）",
    "position": "判定するマス"
  },
  "戻り値": { "bool": "四隅なら真" }
}
*/
bool is_corner(const Board& board, Position position) {
    const std::size_t last = board.size() - 1;
    const bool row_edge = position.row == 0 || position.row == last;
    const bool col_edge = position.col == 0 || position.col == last;
    return row_edge && col_edge;
}

/*
{
  "責務": { "static_move_score": "1手の非学習の点数を求める（角・相手のパス・相手の合法手の少なさ）" },
  "処理": [
    "角なら kCornerBonus を加点する（use_corner の時）",
    "着手後に相手の合法手が0なら kForcedPassBonus を加点する（use_forced_pass の時）",
    "着手後の相手の合法手数が少ないほど、盤面マス数との差に kMobilityWeight を掛けて加点する（use_mobility の時）"
  ],
  "引数": {
    "board": "着手前の盤面",
    "side_to_move": "手番側",
    "move": "点数を付ける手",
    "config": "並べ替えの設定"
  },
  "戻り値": { "long long": "点数。大きいほど先に読む" },
  "副作用": "なし",
  "補足": ["相手の合法手数は mobility_features の move_mobility から得る（同じ定義を重複させない）"]
}
*/
long long static_move_score(
    const Board& board,
    Player side_to_move,
    Position move,
    const MoveOrderingConfig& config) {
    long long score = 0;
    if (config.use_corner && is_corner(board, move)) {
        score += kCornerBonus;
    }
    if (config.use_forced_pass || config.use_mobility) {
        const mobility::MoveMobility after = mobility::move_mobility(board, side_to_move, move);
        if (config.use_forced_pass && after.opp_pass_after) {
            score += kForcedPassBonus;
        }
        if (config.use_mobility) {
            const long long area = static_cast<long long>(board.size() * board.size());
            score += (area - static_cast<long long>(after.opp_mobility_after)) * kMobilityWeight;
        }
    }
    return score;
}

/*
{
  "責務": { "search_heuristic_bonus": "探索中の history と killer による加点を求める（状態が無い時・設定が無効の時は 0）" },
  "処理": [
    "use_history が真なら、その手の履歴点を kHistoryDivisor で割った値を加点する",
    "use_killer が真で、深さが kMaxKillerDepth 未満かつ、その深さの killer の手のどれかと一致するなら kKillerBonus を加点する"
  ],
  "引数": {
    "board": "盤面（盤の一辺を使う。状態の盤の一辺と一致する時だけ履歴を使う）",
    "move": "点数を付ける手",
    "config": "並べ替えの設定",
    "heuristics": "探索中の状態。null なら 0",
    "depth": "この節の残り深さ"
  },
  "戻り値": { "long long": "加点の合計" },
  "副作用": "なし"
}
*/
long long search_heuristic_bonus(
    const Board& board,
    Position move,
    const MoveOrderingConfig& config,
    const SearchHeuristics* heuristics,
    std::size_t depth) {
    if (!heuristics) return 0;
    long long bonus = 0;
    const std::size_t size = board.size();
    if (config.use_history && heuristics->board_size == size) {
        const std::size_t index = move.row * size + move.col;
        if (index < heuristics->history.size()) {
            bonus += heuristics->history[index] / kHistoryDivisor;
        }
    }
    if (config.use_killer && depth < kMaxKillerDepth && depth < heuristics->killers.size()) {
        const auto& slots = heuristics->killers[depth];
        if ((slots[0] && *slots[0] == move) || (slots[1] && *slots[1] == move)) {
            bonus += kKillerBonus;
        }
    }
    return bonus;
}

}  // namespace

/*
{
  "責務": { "synthetic_prior_score": "合成の ML prior の点数を、盤面と手だけから固定の関数で求める（学習済みの重みは使わない）" },
  "処理": [
    "辺（角以外）の手は加点、角の隣の X 打ち（斜め隣）の手は減点する",
    "それ以外の手は 0 点。盤の一辺だけに依存し、乱数や状態を使わない"
  ],
  "引数": {
    "board": "盤面（着手前。一辺の大きさだけを使う）",
    "move": "点数を付ける手"
  },
  "戻り値": { "long long": "合成 prior の点数。大きいほど先に読む" },
  "副作用": "なし",
  "補足": ["接続の経路（use_prior の加点）を確かめるための合成値。学習済みの prior の代わりではない"]
}
*/
long long synthetic_prior_score(const Board& board, Position move) {
    const std::size_t last = board.size() - 1;
    // 角の隣の斜め（X 打ち）。盤が小さすぎて角と重なる時は対象外
    const bool x_square =
        last >= 2 &&
        ((move.row == 1 && move.col == 1) || (move.row == 1 && move.col == last - 1) ||
         (move.row == last - 1 && move.col == 1) || (move.row == last - 1 && move.col == last - 1));
    if (x_square) return -kPriorXSquarePenalty;
    const bool edge = move.row == 0 || move.row == last || move.col == 0 || move.col == last;
    if (edge && !is_corner(board, move)) return kPriorEdgeWeight;
    return 0;
}

/*
{
  "責務": { "is_tt_move_trusted": "置換表の件の最善手を並べ替えに使ってよいか判定する（stale_tt_filter の判定）" },
  "処理": [
    "stale_tt_filter が偽なら常に真",
    "真の時、現在の深さが件の深さ + stale_tt_depth_gap 以下なら真、超えるなら偽"
  ],
  "引数": {
    "config": "並べ替えの設定",
    "entry_depth": "置換表の件の残り深さ",
    "search_depth": "今回の探索の残り深さ"
  },
  "戻り値": { "bool": "並べ替えに使ってよければ真" },
  "副作用": "なし",
  "補足": ["打ち切りの判定には使わない。並べ替えの先頭の手だけを決める"]
}
*/
bool is_tt_move_trusted(
    const MoveOrderingConfig& config,
    std::uint32_t entry_depth,
    std::uint32_t search_depth) {
    if (!config.stale_tt_filter) return true;
    return static_cast<std::uint64_t>(search_depth) <=
           static_cast<std::uint64_t>(entry_depth) + static_cast<std::uint64_t>(config.stale_tt_depth_gap);
}

/*
{
  "責務": { "order_moves": "合法手を、非学習の点数で読む順に並べ替える。同点は生成順で決める（決定的）" },
  "処理": [
    "置換表の最善手が合法手にあり use_tt_move が真なら、それを先頭に置く。無ければ PV の手が合法手にあり use_pv_move が真なら、それを先頭に置く（合法手にない手は無視する）",
    "残りの手に点数を付ける。角は加点、相手をパスさせる手は加点、着手後の相手の合法手が少ないほど加点する（config で切り替え）",
    "heuristics が渡され use_history が真なら、その手の履歴点の 1/8 を加点する。use_killer が真で、同じ深さの killer の手なら加点する",
    "use_prior が真なら、合成 prior の点数（synthetic_prior_score）を加点する",
    "先頭の手を除き、点数の高い順・同点は生成順で並べる"
  ],
  "引数": {
    "board": "盤面（着手前）",
    "side_to_move": "手番側",
    "legal": "手番側の合法手（生成順）",
    "config": "並べ替えの設定",
    "tt_move": "置換表の最善手。無い・合法手に無い時は空",
    "pv_move": "前の反復の主要変化の先頭の手。無い・合法手に無い時は空",
    "stats": "点数計算の回数を書く先。null なら数えない",
    "heuristics": "探索中の history・killer の状態。null なら両方とも使わない",
    "depth": "この節の残り深さ（killer の鍵）"
  },
  "戻り値": { "vector<Position>": "legal と同じ手を含む並び（要素数と内容は legal と一致する）" },
  "副作用": { "stats": "scored_moves と ordered_nodes を増やす" },
  "補足": [
    "並べ替えは探索の結果（値・最善手）を変えない。枝刈りの量だけを変える",
    "点数は盤面と手番、および探索中の履歴だけから求め、学習値は使わない"
  ]
}
*/
std::vector<Position> order_moves(
    const Board& board,
    Player side_to_move,
    const std::vector<Position>& legal,
    const MoveOrderingConfig& config,
    const std::optional<Position>& tt_move,
    const std::optional<Position>& pv_move,
    OrderingStats* stats,
    const SearchHeuristics* heuristics,
    std::size_t depth) {
    if (stats) ++stats->ordered_nodes;

    // 置換表の最善手、無ければ PV の手を、合法手にある時だけ先頭に置く（衝突・古い件の手は採用しない）
    const auto is_legal = [&](const std::optional<Position>& move) {
        return move && std::find(legal.begin(), legal.end(), *move) != legal.end();
    };
    std::optional<Position> hash_move;
    if (config.use_tt_move && is_legal(tt_move)) {
        hash_move = tt_move;
    } else if (config.use_pv_move && is_legal(pv_move)) {
        hash_move = pv_move;
    }

    struct Scored {
        Position move;
        std::size_t generated_index;
        long long score;
    };
    std::vector<Scored> rest;
    rest.reserve(legal.size());
    for (std::size_t i = 0; i < legal.size(); ++i) {
        if (hash_move && legal[i] == *hash_move) continue;
        if (stats) ++stats->scored_moves;
        long long score = static_move_score(board, side_to_move, legal[i], config) +
                          search_heuristic_bonus(board, legal[i], config, heuristics, depth);
        if (config.use_prior) {
            score += synthetic_prior_score(board, legal[i]);
        }
        rest.push_back(Scored{legal[i], i, score});
    }
    // 点数の高い順、同点は生成順（安定な並べ替えと同じ結果になるよう生成順で決める）
    std::sort(rest.begin(), rest.end(), [](const Scored& a, const Scored& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.generated_index < b.generated_index;
    });

    std::vector<Position> order;
    order.reserve(legal.size());
    if (hash_move) order.push_back(*hash_move);
    for (const Scored& item : rest) {
        order.push_back(item.move);
    }
    return order;
}

/*
{
  "責務": { "record_cutoff": "枝刈りが起きた時の、読んだ手の番号を統計に書く" },
  "処理": [
    "cutoff_nodes を1増やす",
    "番号が0なら first_move_cutoffs を1増やす",
    "cutoff_index_sum に番号を足す"
  ],
  "引数": {
    "stats": "書く先。null なら何もしない",
    "move_index": "枝刈りが起きた手の読んだ順の番号（0 始まり）"
  },
  "戻り値": { "void": "なし" },
  "副作用": { "stats": "統計が増える" }
}
*/
void record_cutoff(OrderingStats* stats, std::size_t move_index) {
    if (!stats) return;
    ++stats->cutoff_nodes;
    if (move_index == 0) ++stats->first_move_cutoffs;
    stats->cutoff_index_sum += static_cast<std::uint64_t>(move_index);
}

/*
{
  "責務": { "record_cutoff_heuristics": "枝刈りを起こした手を、history（残り深さの2乗の加点）と、その深さの killer（直近2個）へ記録する" },
  "処理": [
    "盤の一辺が違えば、状態を作り直す",
    "その手の履歴点に depth の2乗を足す。上限 kHistoryLimit を超えたら、全マスの履歴点を半分にする",
    "depth が kMaxKillerDepth 未満なら、その深さの killer を更新する（先頭と同じ手なら何もしない。違えば先頭を2番目へ送り、この手を先頭にする）"
  ],
  "引数": {
    "heuristics": "書く先。null なら何もしない",
    "board": "盤面（盤の一辺を使う）",
    "move": "枝刈りを起こした手",
    "depth": "その節の残り深さ"
  },
  "戻り値": { "void": "なし" },
  "副作用": { "heuristics": "履歴点と killer が変わる" },
  "補足": ["整数だけで更新するため、同じ入力の探索は同じ結果になる（決定的）"]
}
*/
void record_cutoff_heuristics(SearchHeuristics* heuristics, const Board& board, Position move, std::size_t depth) {
    if (!heuristics) return;
    const std::size_t size = board.size();
    if (heuristics->board_size != size || heuristics->history.size() != size * size) {
        heuristics->board_size = size;
        heuristics->history.assign(size * size, 0);
        heuristics->killers.clear();
    }

    // 残り深さの2乗を履歴へ足す。上限を超えたら全マスを半分にして古い情報を薄める
    const long long weight = static_cast<long long>(depth) * static_cast<long long>(depth);
    const std::size_t index = move.row * size + move.col;
    heuristics->history[index] += weight;
    if (heuristics->history[index] > kHistoryLimit) {
        for (long long& value : heuristics->history) {
            value /= 2;
        }
    }

    // killer は深さごとに直近2個。先頭と同じ手なら変えない
    if (depth >= kMaxKillerDepth) return;
    if (heuristics->killers.size() <= depth) {
        heuristics->killers.resize(depth + 1);
    }
    auto& slots = heuristics->killers[depth];
    if (slots[0] && *slots[0] == move) return;
    slots[1] = slots[0];
    slots[0] = move;
}

}  // namespace kadoka::othello::move_ordering
