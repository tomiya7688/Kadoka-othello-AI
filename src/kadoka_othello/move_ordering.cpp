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

}  // namespace

/*
{
  "責務": { "order_moves": "合法手を、非学習の点数で読む順に並べ替える。同点は生成順で決める（決定的）" },
  "処理": [
    "置換表の最善手が合法手にあり use_tt_move が真なら、それを先頭に置く。無ければ PV の手が合法手にあり use_pv_move が真なら、それを先頭に置く（合法手にない手は無視する）",
    "残りの手に点数を付ける。角は加点、相手をパスさせる手は加点、着手後の相手の合法手が少ないほど加点する（config で切り替え）",
    "先頭の手を除き、点数の高い順・同点は生成順で並べる"
  ],
  "引数": {
    "board": "盤面（着手前）",
    "side_to_move": "手番側",
    "legal": "手番側の合法手（生成順）",
    "config": "並べ替えの設定",
    "tt_move": "置換表の最善手。無い・合法手に無い時は空",
    "pv_move": "前の反復の主要変化の先頭の手。無い・合法手に無い時は空",
    "stats": "点数計算の回数を書く先。null なら数えない"
  },
  "戻り値": { "vector<Position>": "legal と同じ手を含む並び（要素数と内容は legal と一致する）" },
  "副作用": { "stats": "scored_moves と ordered_nodes を増やす" },
  "補足": [
    "並べ替えは探索の結果（値・最善手）を変えない。枝刈りの量だけを変える",
    "点数は盤面と手番だけから求め、学習値は使わない"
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
    OrderingStats* stats) {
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
        rest.push_back(Scored{legal[i], i, static_move_score(board, side_to_move, legal[i], config)});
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

}  // namespace kadoka::othello::move_ordering
