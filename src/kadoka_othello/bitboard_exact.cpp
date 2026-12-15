#include "kadoka_othello/bitboard_exact.hpp"

#include <algorithm>
#include <array>
#include <utility>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::bitboard_exact {
namespace {

// 盤の列 0 と列 7 のビット（8 マス幅の固定配置で、横方向の折り返しを防ぐ）（#207）
constexpr std::uint64_t kColumn0 = 0x0101010101010101ULL;
constexpr std::uint64_t kColumn7 = 0x8080808080808080ULL;
constexpr std::uint64_t kAllBits = ~std::uint64_t{0};

// 窓の無限大の代わり。石差は盤のマス数の範囲（最大 64）に収まるので十分大きい（#207）
constexpr int kInfinity = 1000;

// 置換表の大きさの上限（2 の冪乗）。max_nodes から決まり、超えても決定的に上書きする（#207）
constexpr std::size_t kMaxTableBits = 22;

/*
{
  "責務": { "Direction": "8 方向の1つを、ビットの添字の差と、移動元に掛けるマスクで表す（#207）" },
  "フィールド": {
    "offset": "1 マス進んだ時のビット添字の差（8 マス幅の配置。正なら左シフト、負なら右シフト）",
    "source_mask": "この方向へ動ける移動元のマス。横の端から折り返さないように使う"
  }
}
*/
struct Direction {
    int offset;
    std::uint64_t source_mask;
};

/*
{
  "責務": { "kDirections": "盤の 8 方向の定義。横方向は列 7 や列 0 からの折り返しをマスクで止める（#207）" },
  "補足": ["一辺が 8 以下の盤では、外へ出たビットは有効マスとの積で必ず落ちる"]
}
*/
constexpr std::array<Direction, 8> kDirections{{
    {-8, kAllBits},
    {8, kAllBits},
    {1, ~kColumn7},
    {-1, ~kColumn0},
    {-7, ~kColumn7},
    {-9, ~kColumn0},
    {9, ~kColumn7},
    {7, ~kColumn0},
}};

/*
{
  "責務": { "shift": "ビット集合を1方向へ1マス動かす（移動元のマスクを先に掛ける）" },
  "引数": {
    "bits": "動かすマス集合",
    "direction": "方向"
  },
  "戻り値": { "uint64_t": "動かした後のマス集合（有効マスとの積は呼び出し側で行う）" }
}
*/
inline std::uint64_t shift(std::uint64_t bits, const Direction& direction) {
    const std::uint64_t source = bits & direction.source_mask;
    return direction.offset > 0 ? source << direction.offset : source >> -direction.offset;
}

/*
{
  "責務": { "popcount64": "ビットの立っている数を数える（移植性のため標準の組み込みに頼らない）" },
  "引数": { "bits": "数えるビット集合" },
  "戻り値": { "int": "立っているビットの数" }
}
*/
int popcount64(std::uint64_t bits) {
    bits = bits - ((bits >> 1) & 0x5555555555555555ULL);
    bits = (bits & 0x3333333333333333ULL) + ((bits >> 2) & 0x3333333333333333ULL);
    bits = (bits + (bits >> 4)) & 0x0f0f0f0f0f0f0f0fULL;
    return static_cast<int>((bits * 0x0101010101010101ULL) >> 56);
}

/*
{
  "責務": { "lowest_index": "立っているビットのうち最も小さい添字を返す（ビットは非0であること）" },
  "引数": { "bits": "非0のビット集合" },
  "戻り値": { "int": "最小の添字（0 から 63）" }
}
*/
int lowest_index(std::uint64_t bits) {
#if defined(_MSC_VER)
    unsigned long index = 0;
    _BitScanForward64(&index, bits);
    return static_cast<int>(index);
#elif defined(__GNUC__) || defined(__clang__)
    return __builtin_ctzll(bits);
#else
    int index = 0;
    while ((bits & 1ULL) == 0) {
        bits >>= 1;
        ++index;
    }
    return index;
#endif
}

/*
{
  "責務": { "mix64": "64 bit の値を決定的に混ぜ、置換表の添字に使えるようにする" },
  "処理": ["MurmurHash3 の fmix64 と同じ定数で混ぜる"],
  "引数": { "value": "混ぜる値" },
  "戻り値": { "uint64_t": "混ぜた値" }
}
*/
std::uint64_t mix64(std::uint64_t value) {
    value ^= value >> 33;
    value *= 0xff51afd7ed558ccdULL;
    value ^= value >> 33;
    value *= 0xc4ceb9fe1a85ec53ULL;
    value ^= value >> 33;
    return value;
}

/*
{
  "責務": { "transformed_square": "盤の D4 対称変換の1つで、マスの添字（row * 8 + col）を写す" },
  "処理": ["変換の bit 2 が立っていれば行と列を入れ替え、bit 0 で行を、bit 1 で列を反転する（配列版の transform_position と同じ規則）"],
  "引数": {
    "square": "写す前のマスの添字",
    "size": "盤の一辺",
    "transform": "変換の番号（0 から 7）"
  },
  "戻り値": { "size_t": "写した後のマスの添字" }
}
*/
std::size_t transformed_square(std::size_t square, std::size_t size, int transform) {
    std::size_t row = square / 8;
    std::size_t col = square % 8;
    if ((transform & 4) != 0) {
        std::swap(row, col);
    }
    if ((transform & 1) != 0) {
        row = size - 1 - row;
    }
    if ((transform & 2) != 0) {
        col = size - 1 - col;
    }
    return row * 8 + col;
}

/*
{
  "責務": { "valid_mask": "一辺 size の盤が占めるマスのビット集合を作る" },
  "引数": { "size": "盤の一辺（8 以下）" },
  "戻り値": { "uint64_t": "有効マスのビット集合（マスの添字は row * 8 + col）" }
}
*/
std::uint64_t valid_mask(std::size_t size) {
    std::uint64_t mask = 0;
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            mask |= std::uint64_t{1} << (row * 8 + col);
        }
    }
    return mask;
}

/*
{
  "責務": { "legal_moves": "手番側（mover）の合法手のマス集合を、シフトとビット演算で作る" },
  "処理": [
    "各方向について、手番側の石から相手の石が連なる方向へ伸ばす",
    "連なった相手石の先の空きマスが合法手になる",
    "連なりの長さは一辺 8 の盤で最大 6 なので、追加の伸ばしは 5 回で足りる"
  ],
  "引数": {
    "mover": "手番側の石",
    "opp": "相手の石",
    "valid": "有効マスのビット集合"
  },
  "戻り値": { "uint64_t": "合法手のマス集合" }
}
*/
std::uint64_t legal_moves(std::uint64_t mover, std::uint64_t opp, std::uint64_t valid) {
    const std::uint64_t empty = valid & ~(mover | opp);
    std::uint64_t moves = 0;
    for (const Direction& direction : kDirections) {
        std::uint64_t run = shift(mover, direction) & opp;
        for (int step = 0; step < 5; ++step) {
            run |= shift(run, direction) & opp;
        }
        moves |= shift(run, direction) & empty;
    }
    return moves & valid;
}

/*
{
  "責務": { "flips_for_move": "手番側が1マスに指した時に裏返る相手の石を、8 方向の光線で求める" },
  "処理": [
    "各方向へ、相手の石が連なる間は伸ばす",
    "連なりの先が手番側の石なら、その連なりを裏返す。空きや盤の外なら裏返さない"
  ],
  "引数": {
    "move_bit": "指すマス1つのビット",
    "mover": "手番側の石",
    "opp": "相手の石"
  },
  "戻り値": { "uint64_t": "裏返るマスのビット集合（指すマスは含まない）" }
}
*/
std::uint64_t flips_for_move(std::uint64_t move_bit, std::uint64_t mover, std::uint64_t opp) {
    std::uint64_t flips = 0;
    for (const Direction& direction : kDirections) {
        std::uint64_t ray = 0;
        std::uint64_t cursor = shift(move_bit, direction);
        while ((cursor & opp) != 0) {
            ray |= cursor;
            cursor = shift(cursor, direction);
        }
        if ((cursor & mover) != 0) {
            flips |= ray;
        }
    }
    return flips;
}

/*
{
  "責務": { "TableEntry": "置換表の1件。局面の鍵（手番側と相手の石）と、値の下限・上限・最善手を持つ（#207）" },
  "フィールド": {
    "mover": "手番側の石（鍵の一部）",
    "opp": "相手の石（鍵の一部）",
    "lower": "真の値の下限",
    "upper": "真の値の上限（下限と等しければ厳密値）",
    "best": "下限を作った最善手のマスの添字（row * 8 + col）。無ければ -1",
    "used": "この件が使われているか"
  },
  "補足": ["鍵は完全な石の配置なので、ハッシュが衝突しても鍵の比較で誤用しない"]
}
*/
struct TableEntry {
    std::uint64_t mover{};
    std::uint64_t opp{};
    int lower{-kInfinity};
    int upper{kInfinity};
    int best{-1};
    bool used{false};
};

/*
{
  "責務": { "SearchContext": "1回の根の探索でのノード数・上限・置換表を保持する（#207）" },
  "フィールド": {
    "valid": "有効マスのビット集合",
    "max_nodes": "ノード上限",
    "nodes": "これまでに使ったノード数",
    "exhausted": "上限に達して打ち切ったか",
    "table": "置換表（固定の大きさ）",
    "table_mask": "置換表の添字を取る為のマスク"
  }
}
*/
struct SearchContext {
    std::uint64_t valid{};
    std::uint64_t max_nodes{};
    std::uint64_t nodes{};
    bool exhausted{false};
    std::vector<TableEntry> table;
    std::uint64_t table_mask{};
    // D4 対称変換ごとの、マスの添字の写し先（row * 8 + col の添字）
    std::array<std::array<int, 64>, 8> symmetry{};
};

/*
{
  "責務": { "CanonicalKey": "置換表の鍵。D4 対称変換で代表形にそろえた石の配置と、その変換の番号を持つ（#207）" },
  "フィールド": {
    "mover": "代表形での手番側の石",
    "opp": "代表形での相手の石",
    "transform": "代表形を作った対称変換の番号（0 から 7）"
  }
}
*/
struct CanonicalKey {
    std::uint64_t mover{};
    std::uint64_t opp{};
    int transform{0};
};

/*
{
  "責務": { "Child": "1手指した後の局面と、並べ替えに使う情報を保持する（#207）" },
  "フィールド": {
    "mover": "指した後の手番（相手）の石",
    "opp": "指した後の相手（元の手番側）の石",
    "square": "指したマスの添字（row * 8 + col）",
    "mobility": "指した後の手番（相手）の合法手の数（並べ替えの基準）",
    "hint": "置換表の最善手と同じマスか"
  }
}
*/
struct Child {
    std::uint64_t mover{};
    std::uint64_t opp{};
    int square{};
    int mobility{};
    bool hint{};
};

/*
{
  "責務": { "budget_available": "あと1ノード使えるかを確かめ、使えなければ打ち切りを記録する" },
  "引数": { "context": "探索の文脈" },
  "戻り値": { "bool": "使えるなら true" },
  "副作用": { "context": "上限に達していれば exhausted を真にする" }
}
*/
bool budget_available(SearchContext& context) {
    if (context.nodes >= context.max_nodes) {
        context.exhausted = true;
        return false;
    }
    return true;
}

/*
{
  "責務": { "table_index": "局面の鍵から置換表の添字を作る" },
  "引数": {
    "mover": "手番側の石",
    "opp": "相手の石",
    "mask": "置換表の添字マスク"
  },
  "戻り値": { "size_t": "置換表の添字" }
}
*/
std::size_t table_index(std::uint64_t mover, std::uint64_t opp, std::uint64_t mask) {
    return static_cast<std::size_t>(mix64(mix64(mover) ^ (opp * 0x9e3779b97f4a7c15ULL)) & mask);
}

/*
{
  "責務": { "apply_symmetry": "石の集合を、マスの写し先の表で写す" },
  "引数": {
    "bits": "写す石の集合",
    "map": "マスの添字から写した後の添字への表"
  },
  "戻り値": { "uint64_t": "写した後の石の集合" }
}
*/
std::uint64_t apply_symmetry(std::uint64_t bits, const std::array<int, 64>& map) {
    std::uint64_t out = 0;
    for (; bits != 0; bits &= bits - 1) {
        out |= std::uint64_t{1} << map[static_cast<std::size_t>(lowest_index(bits))];
    }
    return out;
}

/*
{
  "責務": { "canonical_key": "局面を D4 対称の 8 通りのうち最小の代表形にして、置換表の鍵を作る（#207）" },
  "処理": [
    "8 通りの対称変換で手番側と相手の石を写す",
    "手番側・相手の石の組の辞書順で最小のものを代表形に採る",
    "値は盤の対称変換で変わらないので、対称な局面は同じ置換表の件を共有できる"
  ],
  "引数": {
    "mover": "手番側の石",
    "opp": "相手の石",
    "context": "対称変換の表を持つ探索の文脈"
  },
  "戻り値": { "CanonicalKey": "代表形の鍵と、それを作った変換の番号" }
}
*/
CanonicalKey canonical_key(std::uint64_t mover, std::uint64_t opp, const SearchContext& context) {
    CanonicalKey best{mover, opp, 0};
    for (int transform = 1; transform < 8; ++transform) {
        const auto& map = context.symmetry[static_cast<std::size_t>(transform)];
        const std::uint64_t candidate_mover = apply_symmetry(mover, map);
        const std::uint64_t candidate_opp = apply_symmetry(opp, map);
        if (candidate_mover < best.mover || (candidate_mover == best.mover && candidate_opp < best.opp)) {
            best = CanonicalKey{candidate_mover, candidate_opp, transform};
        }
    }
    return best;
}

/*
{
  "責務": { "negamax": "手番側の視点で、終局までの石数差をビットボードの alpha-beta（置換表・PVS）で求める（#207）" },
  "処理": [
    "手番側に合法手が無い時は、相手も打てない（または直前がパス）なら終局として石数差を返す。そうでなければパスして相手番にする",
    "置換表に窓の外で決まる値があれば、探索せずにその値を返す",
    "合法手を、指した後の相手の合法手が少ない順に並べる（置換表の最善手を先頭、同数なら盤のマス順）",
    "最初の手は全窓で読み、2 手目以降は狭い窓で alpha を上回るかを確かめ、上回った時だけ全窓で読み直す",
    "求めた値が窓のどちら側かで、下限・上限・厳密値のいずれかを置換表に書く"
  ],
  "引数": {
    "mover": "手番側の石",
    "opp": "相手の石",
    "previous_pass": "直前の手がパスだったか",
    "alpha": "下限の窓",
    "beta": "上限の窓",
    "context": "ノード数・上限・置換表"
  },
  "戻り値": { "optional<int>": "手番側から見た石数差。打ち切りの時は空" },
  "副作用": { "context": "ノード数を増やし、置換表に値の範囲を書き込む" },
  "補足": [
    "直前のパスは、手番側に合法手が無い時の終局判定にしか使わない。合法手がある局面の値は直前のパスによらないため、鍵に入れなくてよい",
    "置換表の値は窓の外では範囲にすぎない（fail-soft）。窓の元の値で判定して書く"
  ]
}
*/
std::optional<int> negamax(
    std::uint64_t mover,
    std::uint64_t opp,
    bool previous_pass,
    int alpha,
    int beta,
    SearchContext& context) {
    if (!budget_available(context)) {
        return std::nullopt;
    }
    ++context.nodes;

    const std::uint64_t moves = legal_moves(mover, opp, context.valid);
    if (moves == 0) {
        if (previous_pass || legal_moves(opp, mover, context.valid) == 0) {
            return popcount64(mover) - popcount64(opp);
        }
        const auto passed = negamax(opp, mover, true, -beta, -alpha, context);
        if (!passed) {
            return std::nullopt;
        }
        return -*passed;
    }

    const CanonicalKey key = canonical_key(mover, opp, context);
    const std::size_t index = table_index(key.mover, key.opp, context.table_mask);
    int hint = -1;
    {
        const TableEntry& known = context.table[index];
        if (known.used && known.mover == key.mover && known.opp == key.opp) {
            if (known.lower >= beta) {
                return known.lower;
            }
            if (known.upper <= alpha) {
                return known.upper;
            }
            if (known.lower == known.upper) {
                return known.lower;
            }
            hint = known.best;
        }
    }

    // 指した後の相手の合法手が少ない順に並べる。置換表の最善手は先頭にする
    std::array<Child, 64> children{};
    std::size_t count = 0;
    for (std::uint64_t bits = moves; bits != 0; bits &= bits - 1) {
        const int square = lowest_index(bits);
        const std::uint64_t move_bit = std::uint64_t{1} << square;
        const std::uint64_t flips = flips_for_move(move_bit, mover, opp);
        Child& child = children[count++];
        child.mover = opp & ~flips;
        child.opp = mover | move_bit | flips;
        child.square = square;
        child.mobility = popcount64(legal_moves(child.mover, child.opp, context.valid));
        child.hint = context.symmetry[static_cast<std::size_t>(key.transform)][static_cast<std::size_t>(square)] == hint;
    }
    std::sort(children.begin(), children.begin() + static_cast<std::ptrdiff_t>(count),
        [](const Child& lhs, const Child& rhs) {
            if (lhs.hint != rhs.hint) {
                return lhs.hint;
            }
            if (lhs.mobility != rhs.mobility) {
                return lhs.mobility < rhs.mobility;
            }
            return lhs.square < rhs.square;
        });

    const int alpha_original = alpha;
    const int beta_original = beta;
    int best = -kInfinity;
    int best_square = -1;
    bool first = true;
    for (std::size_t i = 0; i < count; ++i) {
        const Child& child = children[i];
        int value = 0;
        if (first) {
            // 最善と見込む最初の手は全窓で読む
            const auto child_value = negamax(child.mover, child.opp, false, -beta, -alpha, context);
            if (!child_value) {
                return std::nullopt;
            }
            value = -*child_value;
            first = false;
        } else {
            // 2 手目以降は、alpha を上回るかだけを狭い窓で確かめる（PVS）
            const auto probe = negamax(child.mover, child.opp, false, -alpha - 1, -alpha, context);
            if (!probe) {
                return std::nullopt;
            }
            value = -*probe;
            if (value > alpha && value < beta) {
                const auto exact_child = negamax(child.mover, child.opp, false, -beta, -alpha, context);
                if (!exact_child) {
                    return std::nullopt;
                }
                value = -*exact_child;
            }
        }
        if (value > best) {
            best = value;
            best_square = child.square;
        }
        alpha = std::max(alpha, best);
        if (beta <= alpha) {
            break;
        }
    }

    // 元の窓で判定して、下限・上限・厳密値のどれを書くかを決める
    int lower = -kInfinity;
    int upper = kInfinity;
    int stored_best = -1;
    if (best <= alpha_original) {
        upper = best;
    } else if (best >= beta_original) {
        lower = best;
        stored_best = best_square;
    } else {
        lower = best;
        upper = best;
        stored_best = best_square;
    }
    // 置換表の最善手は代表形の添字で持つ（並べ替えの比較も代表形で行う）
    if (stored_best >= 0) {
        stored_best = context.symmetry[static_cast<std::size_t>(key.transform)][static_cast<std::size_t>(stored_best)];
    }
    TableEntry& slot = context.table[index];
    if (slot.used && slot.mover == key.mover && slot.opp == key.opp) {
        slot.lower = std::max(slot.lower, lower);
        slot.upper = std::min(slot.upper, upper);
        if (stored_best >= 0) {
            slot.best = stored_best;
        }
    } else {
        slot = TableEntry{key.mover, key.opp, lower, upper, stored_best, true};
    }
    return best;
}

/*
{
  "責務": { "load_bits": "盤を、手番側と相手の石のビット集合に直す" },
  "処理": ["各マスの石を、手番側の色と相手の色で振り分け、マスの添字は row * 8 + col にする"],
  "引数": {
    "board": "盤面（一辺は 8 以下）",
    "side": "手番",
    "mover": "出力。手番側の石のビット集合",
    "opp": "出力。相手の石のビット集合"
  },
  "副作用": { "mover": "書き換える", "opp": "書き換える" }
}
*/
void load_bits(const Board& board, Player side, std::uint64_t& mover, std::uint64_t& opp) {
    const Cell mine = to_cell(side);
    const Cell theirs = to_cell(opponent(side));
    const std::size_t size = board.size();
    mover = 0;
    opp = 0;
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            const Cell cell = board.at(Position{row, col});
            const std::uint64_t bit = std::uint64_t{1} << (row * 8 + col);
            if (cell == mine) {
                mover |= bit;
            } else if (cell == theirs) {
                opp |= bit;
            }
        }
    }
}

}  // namespace

/*
{
  "責務": { "supports_board_size": "ビットボード版が扱える盤面サイズかを返す" },
  "処理": ["一辺が 8 以下なら true"],
  "引数": { "size": "盤の一辺" },
  "戻り値": { "bool": "扱えれば true" }
}
*/
bool supports_board_size(std::size_t size) noexcept {
    return size <= 8;
}

/*
{
  "責務": { "solve_root": "手番側の全合法手について、終局までの厳密な石差をビットボードの完全読みで求める" },
  "処理": [
    "盤を手番側と相手のビットに直す",
    "合法手ごとに、その手を指した後の局面を全窓で読む（配列版と同じ規約）",
    "ノード数の合計が max_nodes に達したら打ち切り、completed を偽にする"
  ],
  "引数": {
    "board": "根の盤面（一辺は 8 以下）",
    "side": "根の手番（この側が指す）",
    "max_nodes": "全合法手の合計ノード上限。0 なら直ちに打ち切る"
  },
  "戻り値": { "BitboardExactResult": "厳密値の結果" },
  "エラー": { "std::invalid_argument": "盤の一辺が 8 を超える" },
  "補足": [
    "置換表の大きさは max_nodes から決める（2 の冪乗で上限 2^20）",
    "合法手の並びは盤のマス順（row-major）で、配列版と同じ"
  ]
}
*/
BitboardExactResult solve_root(const Board& board, Player side, std::uint64_t max_nodes) {
    if (!supports_board_size(board.size())) {
        throw std::invalid_argument("bitboard exact search supports boards up to 8x8");
    }
    BitboardExactResult result;
    if (max_nodes == 0) {
        result.budget_exhausted = true;
        return result;
    }

    std::uint64_t mover = 0;
    std::uint64_t opp = 0;
    load_bits(board, side, mover, opp);
    SearchContext context;
    context.valid = valid_mask(board.size());
    context.max_nodes = max_nodes;

    const std::uint64_t root_moves = legal_moves(mover, opp, context.valid);
    if (root_moves == 0) {
        // 合法手が無い根は求める対象が無いため完了扱いにし、評価からは合法手が無い件として外す
        result.completed = true;
        return result;
    }

    std::size_t table_bits = 10;
    while (table_bits < kMaxTableBits && (std::uint64_t{1} << table_bits) < max_nodes) {
        ++table_bits;
    }
    for (int transform = 0; transform < 8; ++transform) {
        for (std::size_t square = 0; square < 64; ++square) {
            context.symmetry[static_cast<std::size_t>(transform)][square] =
                static_cast<int>(transformed_square(square, board.size(), transform));
        }
    }
    context.table.assign(std::size_t{1} << table_bits, TableEntry{});
    context.table_mask = (std::uint64_t{1} << table_bits) - 1;

    bool complete = true;
    for (std::uint64_t bits = root_moves; bits != 0; bits &= bits - 1) {
        const int square = lowest_index(bits);
        const std::uint64_t move_bit = std::uint64_t{1} << square;
        const std::uint64_t flips = flips_for_move(move_bit, mover, opp);
        // 子局面は相手番。返る値は相手の視点なので、根の手番側の視点に直す
        const auto value = negamax(
            opp & ~flips,
            mover | move_bit | flips,
            false,
            -kInfinity,
            kInfinity,
            context);
        if (!value) {
            complete = false;
            break;
        }
        result.moves.push_back(BitboardExactMove{
            Position{static_cast<std::size_t>(square / 8), static_cast<std::size_t>(square % 8)},
            -*value});
    }

    result.nodes = context.nodes;
    result.budget_exhausted = context.exhausted || !complete;
    result.completed = complete;
    if (!complete) {
        result.moves.clear();
    }
    return result;
}

/*
{
  "責務": { "exact_completion_status": "ビットボード版の完全読みの結果を、探索の停止理由（CompletionStatus）へ写す" },
  "処理": ["completed が真なら Complete、偽なら NodeLimit を返す"],
  "引数": { "result": "solve_root が返した完全読みの結果" },
  "戻り値": { "CompletionStatus": "Complete か NodeLimit" },
  "副作用": "なし"
}
*/
CompletionStatus exact_completion_status(const BitboardExactResult& result) {
    // 完了していない結果は、打ち切りの理由がノード上限しか無いため NodeLimit とする
    return result.completed ? CompletionStatus::Complete : CompletionStatus::NodeLimit;
}

}  // namespace kadoka::othello::bitboard_exact
