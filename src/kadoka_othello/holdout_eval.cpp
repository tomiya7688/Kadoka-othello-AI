#include "kadoka_othello/holdout_eval.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

#include "kadoka_othello/bitboard_exact.hpp"
#include "kadoka_othello/board_size.hpp"
#include "kadoka_othello/exact_solver.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/strong_search.hpp"

namespace kadoka::othello::holdout {

namespace {

/*
{
  "責務": { "splitmix64": "64 bit の値を決定的に混ぜる" },
  "処理": ["定数で乗算とシフトを行う標準の splitmix64 を使う"],
  "引数": { "value": "混ぜる値" },
  "戻り値": { "uint64_t": "混ぜた値" }
}
*/
std::uint64_t splitmix64(std::uint64_t value) {
    std::uint64_t z = value + 0x9e3779b97f4a7c15ULL;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "fnv1a64": "文字列を FNV-1a 64 bit で畳み込む" },
  "引数": { "text": "畳み込む文字列" },
  "戻り値": { "uint64_t": "ハッシュ値" }
}
*/
std::uint64_t fnv1a64(std::string_view text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char ch : text) {
        hash ^= static_cast<unsigned char>(ch);
        hash *= 1099511628211ULL;
    }
    return hash;
}

/*
{
  "責務": { "terminal_disc_difference": "終局の局面を、手番側視点の石数差で返す" },
  "処理": ["perspective の石数マイナス相手の石数を返す（空きマスは数えない）"],
  "引数": {
    "board": "終局の盤面",
    "perspective": "視点の側"
  },
  "戻り値": { "int": "石数差" }
}
*/
int terminal_disc_difference(const Board& board, Player perspective) {
    return static_cast<int>(board.count(to_cell(perspective))) -
        static_cast<int>(board.count(to_cell(opponent(perspective))));
}

// 置換表の大きさの上限。超えたら全て消す（ノード数で決まるため決定的）（#207）
constexpr std::size_t kExactTableLimit = std::size_t{1} << 22;

/*
{
  "責務": { "ExactKey": "置換表の鍵。盤面を D4 対称の代表形にそろえ、手番と直前パスの有無を含める（#207）" },
  "フィールド": {
    "black": "黒石のビット。マスの index（row * size + col）を 64 ビット 2 語で表す",
    "white": "白石のビット（black と同じ表し方）",
    "side": "手番（黒なら 1、白なら 2）",
    "previous_pass": "直前の手がパスだったか"
  },
  "補足": ["盤の一辺が 11 まで（121 マス）の盤面に対応する。対称変換の代表形は、対称な局面を同じ鍵にする"]
}
*/
struct ExactKey {
    std::array<std::uint64_t, 2> black{};
    std::array<std::uint64_t, 2> white{};
    std::uint8_t side{};
    bool previous_pass{};

    bool operator==(const ExactKey& other) const noexcept {
        return black == other.black && white == other.white && side == other.side &&
            previous_pass == other.previous_pass;
    }
};

/*
{
  "責務": { "ExactKeyHash": "ExactKey を置換表の添字に使うハッシュ値にする（#207）" },
  "処理": ["各ビット語を splitmix64 で順に混ぜ、手番と直前パスを最後に混ぜる"],
  "引数": { "key": "ハッシュする鍵" },
  "戻り値": { "size_t": "ハッシュ値（同じ鍵なら同じ値）" }
}
*/
struct ExactKeyHash {
    std::size_t operator()(const ExactKey& key) const noexcept {
        std::uint64_t hash = splitmix64(key.black[0]);
        hash = splitmix64(hash ^ key.black[1]);
        hash = splitmix64(hash ^ key.white[0]);
        hash = splitmix64(hash ^ key.white[1]);
        const std::uint64_t flags = (static_cast<std::uint64_t>(key.side) << 1U) |
            (key.previous_pass ? 1U : 0U);
        return static_cast<std::size_t>(splitmix64(hash ^ flags));
    }
};

/*
{
  "責務": { "ExactBounds": "置換表に保存する局面の値の範囲（下限と上限）と最善手を保持する（#207）" },
  "フィールド": {
    "lower": "真の値の下限",
    "upper": "真の値の上限（下限と等しければ厳密値）",
    "best_index": "下限を作った最善手の、代表形の盤での index（row * size + col）。無ければ -1。並べ替えの先頭に使う"
  }
}
*/
struct ExactBounds {
    int lower{std::numeric_limits<int>::min() / 2};
    int upper{std::numeric_limits<int>::max() / 2};
    int best_index{-1};
};

/*
{
  "責務": { "ExactChild": "根以外の探索で、指した後の局面と並べ替えの情報を保持する（#207）" },
  "フィールド": {
    "move": "指した手",
    "board": "指した後の盤面",
    "opponent_mobility": "指した後の相手の合法手の数（並べ替えの基準）",
    "canonical_index": "その手を代表形の盤へ写した時の index（置換表の最善手と比べる）"
  }
}
*/
struct ExactChild {
    Position move;
    Board board;
    std::size_t opponent_mobility{};
    int canonical_index{-1};
};

/*
{
  "責務": { "ExactKeyed": "置換表の鍵と、その鍵を作った対称変換の番号を組にして保持する（#207）" },
  "フィールド": {
    "key": "代表形の鍵",
    "transform": "代表形を作った D4 対称変換の番号（0 から 7）"
  }
}
*/
struct ExactKeyed {
    ExactKey key;
    int transform{0};
};

/*
{
  "責務": { "transform_position": "盤の D4 対称変換（8 通り）の1つで、マスの位置を写す（#207）" },
  "処理": [
    "bit 0 が立っていれば行を反転し、bit 1 が立っていれば列を反転する",
    "bit 2 が立っていれば、先に行と列を入れ替える"
  ],
  "引数": {
    "position": "写す前のマス",
    "size": "盤の一辺",
    "transform": "変換の番号（0 から 7）"
  },
  "戻り値": { "Position": "写した後のマス" }
}
*/
Position transform_position(Position position, std::size_t size, int transform) {
    std::size_t row = position.row;
    std::size_t col = position.col;
    if ((transform & 4) != 0) {
        std::swap(row, col);
    }
    if ((transform & 1) != 0) {
        row = size - 1 - row;
    }
    if ((transform & 2) != 0) {
        col = size - 1 - col;
    }
    return Position{row, col};
}

/*
{
  "責務": { "make_exact_key": "局面の置換表の鍵を、D4 対称の 8 通りのうち最小の代表形で作る（#207）" },
  "処理": [
    "盤の石を黒と白のビットに直す",
    "8 通りの対称変換で写した鍵を作り、黒・白のビットの辞書順で最小のものを採る",
    "手番と直前パスの有無は変換しないので、そのまま鍵に入れる"
  ],
  "引数": {
    "board": "盤面",
    "side": "手番",
    "previous_pass": "直前の手がパスだったか"
  },
  "戻り値": { "ExactKeyed": "代表形の鍵と、それを作った対称変換の番号" },
  "エラー": { "std::logic_error": "盤が 121 マスを超える（鍵のビットに入らない）" },
  "補足": ["値（手番側から見た石数差）は盤の対称変換で変わらないので、対称な局面は同じ置換表の値を共有できる"]
}
*/
ExactKeyed make_exact_key(const Board& board, Player side, bool previous_pass) {
    const std::size_t size = board.size();
    // 二乗が overflow しても上限超過として扱う
    if (saturating_square_cell_count(size) > 2 * 64) {
        throw std::logic_error("exact key received a board larger than 121 cells");
    }
    struct Stone {
        Position position;
        bool black;
    };
    std::vector<Stone> stones;
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            const Cell cell = board.at(Position{row, col});
            if (cell == Cell::Black) {
                stones.push_back(Stone{Position{row, col}, true});
            } else if (cell == Cell::White) {
                stones.push_back(Stone{Position{row, col}, false});
            }
        }
    }

    ExactKeyed best;
    bool has_best = false;
    for (int transform = 0; transform < 8; ++transform) {
        ExactKey candidate;
        candidate.side = static_cast<std::uint8_t>(side == Player::Black ? 1 : 2);
        candidate.previous_pass = previous_pass;
        for (const Stone& stone : stones) {
            const Position moved = transform_position(stone.position, size, transform);
            const std::size_t index = moved.row * size + moved.col;
            auto& words = stone.black ? candidate.black : candidate.white;
            words[index / 64] |= std::uint64_t{1} << (index % 64);
        }
        const auto order_key = [](const ExactKey& key) {
            return std::make_tuple(key.black[0], key.black[1], key.white[0], key.white[1]);
        };
        if (!has_best || order_key(candidate) < order_key(best.key)) {
            best = ExactKeyed{candidate, transform};
            has_best = true;
        }
    }
    return best;
}

/*
{
  "責務": { "ExactContext": "厳密読みの探索中のノード数・ノード上限・置換表を保持する（#207）" },
  "フィールド": {
    "max_nodes": "ノード上限",
    "nodes": "これまでに使ったノード数",
    "exhausted": "上限に達して打ち切ったか",
    "table": "置換表。局面の鍵から、その局面の値の下限と上限を引く"
  }
}
*/
struct ExactContext {
    std::uint64_t max_nodes{};
    std::uint64_t nodes{};
    bool exhausted{false};
    std::unordered_map<ExactKey, ExactBounds, ExactKeyHash> table;
};

/*
{
  "責務": { "exact_budget_available": "あと1ノード使えるかを確かめ、使えなければ打ち切りを記録する" },
  "引数": { "context": "探索の文脈" },
  "戻り値": { "bool": "使えるなら true" },
  "副作用": { "context": "上限に達していれば exhausted を真にする" }
}
*/
bool exact_budget_available(ExactContext& context) {
    if (context.nodes >= context.max_nodes) {
        context.exhausted = true;
        return false;
    }
    return true;
}

/*
{
  "責務": { "exact_negamax": "手番側の視点で、終局までの石数差を置換表付きの negamax（alpha-beta）で求める（#207）" },
  "処理": [
    "手番側に合法手が無い時は、相手も打てない（または直前がパス）なら終局とし、石数差を返す。そうでなければパスして相手番にする",
    "置換表に窓の外で決まる値があれば、探索せずにその値を返す",
    "合法手を、指した後に相手の合法手が少ない順に並べる（同数なら盤のマス順で安定）",
    "並べた順に指し、最大を取る。窓が閉じたら打ち切る",
    "求めた値が窓のどちら側かで、下限・上限・厳密値のいずれかを置換表に書く"
  ],
  "引数": {
    "board": "現在の盤面",
    "side": "現在の手番（値の視点）",
    "previous_pass": "直前の手がパスだったか",
    "alpha": "下限の窓",
    "beta": "上限の窓",
    "context": "ノード数・上限・置換表"
  },
  "戻り値": { "optional<int>": "手番側から見た石数差。打ち切りの時は空" },
  "副作用": { "context": "ノード数を増やし、置換表に値の範囲を書き込む" },
  "エラー": { "std::logic_error": "生成した合法手が適用できない（実装の不整合）" },
  "補足": [
    "置換表の値は窓の外では範囲にすぎない（fail-soft）。範囲の意味を崩さないよう、窓の元の値で判定して書く",
    "置換表が上限に達したら全て消す（ノード数で決まるので決定的）"
  ]
}
*/
std::optional<int> exact_negamax(
    const Board& board,
    Player side,
    bool previous_pass,
    int alpha,
    int beta,
    ExactContext& context) {
    if (!exact_budget_available(context)) {
        return std::nullopt;
    }
    ++context.nodes;

    const Player opp = opponent(side);
    const auto legal = rules::legal_moves(board, side);
    if (legal.empty()) {
        if (previous_pass || !rules::has_legal_move(board, opp)) {
            return terminal_disc_difference(board, side);
        }
        const auto passed = exact_negamax(board, opp, true, -beta, -alpha, context);
        if (!passed) {
            return std::nullopt;
        }
        return -*passed;
    }

    const ExactKeyed keyed = make_exact_key(board, side, previous_pass);
    const ExactKey& key = keyed.key;
    int hint_index = -1;
    const auto found = context.table.find(key);
    if (found != context.table.end()) {
        const ExactBounds& known = found->second;
        if (known.lower >= beta) {
            return known.lower;
        }
        if (known.upper <= alpha) {
            return known.upper;
        }
        if (known.lower == known.upper) {
            return known.lower;
        }
        hint_index = known.best_index;
    }

    // 指した後の相手の合法手が少ない順に並べる（相手を早く詰ませる手を先に読む）
    std::vector<ExactChild> children;
    children.reserve(legal.size());
    for (const Position move : legal) {
        Board child = board;
        if (!rules::apply_move(child, move, side)) {
            throw std::logic_error("exact search received an illegal generated move");
        }
        const std::size_t mobility = rules::legal_moves(child, opp).size();
        const Position canonical = transform_position(move, board.size(), keyed.transform);
        children.push_back(ExactChild{move, std::move(child), mobility,
            static_cast<int>(canonical.row * board.size() + canonical.col)});
    }
    // 置換表の最善手を先頭にし、残りは相手の合法手が少ない順に並べる（同数なら盤のマス順で安定）
    std::stable_sort(children.begin(), children.end(), [hint_index](const ExactChild& lhs, const ExactChild& rhs) {
        const bool lhs_hint = lhs.canonical_index == hint_index;
        const bool rhs_hint = rhs.canonical_index == hint_index;
        if (lhs_hint != rhs_hint) {
            return lhs_hint;
        }
        return lhs.opponent_mobility < rhs.opponent_mobility;
    });

    const int alpha_original = alpha;
    const int beta_original = beta;
    int best = std::numeric_limits<int>::min() / 2;
    int best_canonical = -1;
    bool first = true;
    for (const ExactChild& child : children) {
        int value = 0;
        if (first) {
            // 最善と見込む最初の手は全窓で読む
            const auto child_value = exact_negamax(child.board, opp, false, -beta, -alpha, context);
            if (!child_value) {
                return std::nullopt;
            }
            value = -*child_value;
            first = false;
        } else {
            // 2 手目以降は、alpha を上回るかだけを狭い窓で確かめる（PVS）
            const auto probe = exact_negamax(child.board, opp, false, -alpha - 1, -alpha, context);
            if (!probe) {
                return std::nullopt;
            }
            value = -*probe;
            // 狭い窓で alpha を上回り、かつ窓の中なら、その手だけ全窓で読み直して正確な値を取る
            if (value > alpha && value < beta) {
                const auto exact_child = exact_negamax(child.board, opp, false, -beta, -alpha, context);
                if (!exact_child) {
                    return std::nullopt;
                }
                value = -*exact_child;
            }
        }
        if (value > best) {
            best = value;
            best_canonical = child.canonical_index;
        }
        alpha = std::max(alpha, best);
        if (beta <= alpha) {
            break;
        }
    }

    // 窓に対する結果で、下限・上限・厳密値のどれを書くかを決める（元の窓で判定する）
    ExactBounds bounds{std::numeric_limits<int>::min() / 2, std::numeric_limits<int>::max() / 2};
    if (best <= alpha_original) {
        bounds.upper = best;
    } else if (best >= beta_original) {
        bounds.lower = best;
        bounds.best_index = best_canonical;
    } else {
        bounds.lower = best;
        bounds.upper = best;
        bounds.best_index = best_canonical;
    }
    if (context.table.size() >= kExactTableLimit) {
        context.table.clear();
    }
    ExactBounds& slot = context.table[key];
    slot.lower = std::max(slot.lower, bounds.lower);
    slot.upper = std::min(slot.upper, bounds.upper);
    if (bounds.best_index >= 0) {
        slot.best_index = bounds.best_index;
    }
    return best;
}
}  // namespace

/*
{
  "責務": { "HoldoutSummary::best_match_rate": "最善手一致率を返す" },
  "戻り値": { "double": "best_match / evaluated。evaluated が0なら 0" }
}
*/
double HoldoutSummary::best_match_rate() const {
    if (evaluated == 0) return 0.0;
    return static_cast<double>(best_match) / static_cast<double>(evaluated);
}

/*
{
  "責務": { "HoldoutSummary::wdl_match_rate": "勝敗の符号の一致率を返す" },
  "戻り値": { "double": "wdl_match / evaluated。evaluated が0なら 0" }
}
*/
double HoldoutSummary::wdl_match_rate() const {
    if (evaluated == 0) return 0.0;
    return static_cast<double>(wdl_match) / static_cast<double>(evaluated);
}

/*
{
  "責務": { "HoldoutSummary::regret_mean": "regret の平均を返す" },
  "戻り値": { "double": "regret_sum / evaluated。evaluated が0なら 0" }
}
*/
double HoldoutSummary::regret_mean() const {
    if (evaluated == 0) return 0.0;
    return static_cast<double>(regret_sum) / static_cast<double>(evaluated);
}

/*
{
  "責務": { "assign_game_split": "対局IDから train・holdout のどちらに入れるかを決める" },
  "処理": [
    "holdout_permille が 1000 を超えれば拒否する",
    "game_id の FNV-1a と seed を splitmix64 で混ぜ、1000 で割った余りで側を決める"
  ],
  "引数": {
    "game_id": "対局の識別子",
    "rule": "分割規則"
  },
  "戻り値": { "HoldoutSide": "その対局の側" },
  "エラー": { "std::invalid_argument": "holdout_permille が 1000 を超える" }
}
*/
HoldoutSide assign_game_split(std::string_view game_id, const HoldoutSplitRule& rule) {
    if (rule.holdout_permille > 1000) {
        throw std::invalid_argument("holdout_permille must be at most 1000");
    }
    const std::uint64_t key = splitmix64(fnv1a64(game_id) ^ splitmix64(rule.seed));
    return key % 1000 < rule.holdout_permille ? HoldoutSide::Holdout : HoldoutSide::Train;
}

/*
{
  "責務": { "replay_game_states": "変換済みの局の初期局面から手順を再生し、各事象の後の局面を並べる" },
  "処理": [
    "先頭の BoardState（初期局面）を最初の要素にする",
    "aux_events を順に読み、move は手を指し、pass は手番だけを相手に替える",
    "指した後の手番は相手。各局面の ply は、その事象の ply をそのまま使う（事象の ply は指した後の手数）",
    "terminal で止める。event_type が未知の時は読み進めず、そこまでの局面を返す"
  ],
  "引数": { "record": "PGN 変換で得た GameRecord" },
  "戻り値": { "vector<BoardStateRecord>": "初期局面を含む、事象ごとの局面の並び" },
  "エラー": { "std::runtime_error": "再生できない手（記録の不整合）がある" }
}
*/
std::vector<BoardStateRecord> replay_game_states(const GameRecord& record) {
    if (record.board_states.empty()) {
        throw std::runtime_error("replay requires the initial BoardState");
    }
    const BoardStateRecord& start = record.board_states.front();
    Board board = board_from_core_state(start.state);
    Player side = start.state.side_to_move;

    std::vector<BoardStateRecord> states;
    states.push_back(start);
    for (const GameAuxRecord& event : record.aux_events) {
        if (event.event_type == "terminal") {
            break;
        }
        // Recorder の accepted_move と外部取り込みの move は同じ指し手として再生する（取り込みと揃える）
        if (is_move_event_type(event.event_type)) {
            if (!event.actor || !event.action || !event.action->move) {
                throw std::runtime_error("replay move event lacks actor or move");
            }
            if (!rules::apply_move(board, *event.action->move, *event.actor)) {
                throw std::runtime_error("replay move is not legal");
            }
            side = opponent(*event.actor);
        } else if (event.event_type == "pass") {
            if (!event.actor) {
                throw std::runtime_error("replay pass event lacks actor");
            }
            side = opponent(*event.actor);
        } else {
            break;
        }

        BoardStateRecord state;
        state.game_id = record.game_id;
        // 事象の ply は指した後の手数。そのまま局面の ply にする（Recorder と取り込みの規約）
        state.ply = event.ply;
        const CoreStateView view{&board, side, start.state.time, start.state.rules};
        state.state = make_core_state(view);
        states.push_back(std::move(state));
    }
    return states;
}

/*
{
  "責務": { "count_empties": "盤面の空きマス数を数える" },
  "引数": { "state": "数える局面" },
  "戻り値": { "size_t": "空きマスの数" }
}
*/
std::size_t count_empties(const CoreState& state) {
    return static_cast<std::size_t>(
        std::count(state.cells.begin(), state.cells.end(), Cell::Empty));
}

/*
{
  "責務": { "in_empty_range": "局面の残り空きマス数が範囲に入るかを判定する" },
  "引数": {
    "state": "判定する局面",
    "range": "残り空きマス数の範囲"
  },
  "戻り値": { "bool": "範囲に入れば true" }
}
*/
bool in_empty_range(const CoreState& state, EmptyRange range) {
    const std::size_t empties = count_empties(state);
    return empties >= range.min_empties && empties <= range.max_empties;
}

/*
{
  "責務": { "solve_exact_root_reference": "配列版の完全読み。ビットボード版の参照実装として残す（#207）" },
  "処理": [
    "合法手を順に、指した後の局面を全窓で完全読みする",
    "ノード数の合計が max_nodes に達したら、そこで打ち切って completed を偽にする"
  ],
  "引数": {
    "state": "根の局面（手番側が指す）",
    "max_nodes": "全合法手の合計ノード上限"
  },
  "戻り値": { "ExactRootResult": "厳密値の結果" },
  "エラー": { "std::logic_error": "生成した合法手が適用できない（実装の不整合）" },
  "補足": ["solve_exact_root と値・ノード上限の意味は同じ。ノード数の内訳は置換表の鍵などが違うため一致しない"]
}
*/
ExactRootResult solve_exact_root_reference(const CoreState& state, std::uint64_t max_nodes) {
    ExactRootResult result;
    if (max_nodes == 0) {
        result.budget_exhausted = true;
        return result;
    }

    const Board board = board_from_core_state(state);
    const auto legal = rules::legal_moves(board, state.side_to_move);
    if (legal.empty()) {
        // 合法手が無い根は求める対象が無いため完了扱いにし、評価からは合法手が無い件として外す
        result.completed = true;
        return result;
    }

    ExactContext context{max_nodes, 0, false, {}};
    constexpr int kFullLow = std::numeric_limits<int>::min() / 2;
    constexpr int kFullHigh = std::numeric_limits<int>::max() / 2;
    bool complete = true;
    for (const Position move : legal) {
        Board child = board;
        if (!rules::apply_move(child, move, state.side_to_move)) {
            throw std::logic_error("exact root received an illegal candidate");
        }
        // 子局面は相手番。返る値は相手の視点なので、根の手番側の視点に直す
        const auto value = exact_negamax(
            child,
            opponent(state.side_to_move),
            false,
            kFullLow,
            kFullHigh,
            context);
        if (!value) {
            complete = false;
            break;
        }
        result.moves.push_back(ExactMoveValue{move, -*value});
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
  "責務": { "solve_exact_root": "手番側の全合法手について、終局までの厳密な石差を求める（ビットボード版）" },
  "処理": [
    "一辺が 8 以下の盤は standard_exact::BitboardExactSolver の契約経由で求める（#382）",
    "それより大きい盤は配列版の参照実装（solve_exact_root_reference）で求める",
    "根の手番側に合法手が無い局面（pass・終局）は、従来どおり探索せず完了扱い（nodes は 0）で返し、アダプタへ渡さない",
    "ノード数の合計が max_nodes に達したら、そこで打ち切って completed を偽にする"
  ],
  "引数": {
    "state": "根の局面（手番側が指す）",
    "max_nodes": "全合法手の合計ノード上限"
  },
  "戻り値": { "ExactRootResult": "厳密値の結果" },
  "エラー": { "std::logic_error": "生成した合法手が適用できない（実装の不整合）" },
  "補足": [
    "値と上限の意味は配列版と同じ。配列版との一致はテスト（bitboard_exact_tests）で確かめる（#207）",
    "アダプタは pass の根を相手番で解いて nodes を使うため、根が pass の局面だけは挙動が違う。結果を変えないためこの関数側で先に処理する"
  ]
}
*/
ExactRootResult solve_exact_root(const CoreState& state, std::uint64_t max_nodes) {
    const Board board = board_from_core_state(state);
    if (!bitboard_exact::supports_board_size(board.size())) {
        return solve_exact_root_reference(state, max_nodes);
    }
    ExactRootResult result;
    if (max_nodes == 0) {
        // 従来の solve_root と同じ。終局でも完了にしない
        result.budget_exhausted = true;
        return result;
    }
    if (!rules::has_legal_move(board, state.side_to_move)) {
        // 合法手が無い根は求める対象が無いため完了扱いにする（アダプタの pass 処理とは違うので渡さない）
        result.completed = true;
        return result;
    }

    standard_exact::ExactSolveRequest request;
    request.board = board;
    request.side = state.side_to_move;
    request.max_nodes = max_nodes;
    request.want_best_moves = false;
    request.want_move_values = true;
    const standard_exact::ExactSolveResult solved =
        standard_exact::BitboardExactSolver{}.solve(request);
    result.nodes = solved.nodes;
    result.completed = solved.exact;
    result.budget_exhausted = !solved.exact;
    for (const standard_exact::ExactMoveValue& move : solved.move_values) {
        result.moves.push_back(ExactMoveValue{move.move, move.disc_difference});
    }
    return result;
}

/*
{
  "責務": { "reference_teacher_move": "非 exact の参照教師として、固定深さの探索で手を1つ選ぶ" },
  "処理": [
    "合法手を順に、1手指した後の固定深さ探索の値で評価する",
    "最大の値の手を選ぶ。同点は先に出た手を残す"
  ],
  "引数": {
    "state": "根の局面",
    "depth": "根の手を指した後に探索する深さ（手数）。0 なら指した後の葉評価だけで選ぶ"
  },
  "戻り値": { "optional<Position>": "選んだ手。合法手が無い時は空" },
  "エラー": { "std::logic_error": "生成した合法手が適用できない（実装の不整合）" },
  "補足": ["評価の基準線であり、relabel の強い教師の代わりではない"]
}
*/
std::optional<Position> reference_teacher_move(const CoreState& state, std::size_t depth) {
    const Board board = board_from_core_state(state);
    const auto legal = rules::legal_moves(board, state.side_to_move);
    if (legal.empty()) {
        return std::nullopt;
    }

    constexpr int kFullLow = std::numeric_limits<int>::min() / 2;
    constexpr int kFullHigh = std::numeric_limits<int>::max() / 2;
    std::optional<Position> best_move;
    int best = kFullLow;
    for (const Position move : legal) {
        Board child = board;
        if (!rules::apply_move(child, move, state.side_to_move)) {
            throw std::logic_error("reference teacher received an illegal candidate");
        }
        // 最善を更新できるかだけを見るため、現在の最善を下限にした窓で探す（上限なしの共有探索）
        strong_search::SearchCounter counter;
        const auto child_value = strong_search::negamax_fixed_depth(
            child,
            opponent(state.side_to_move),
            depth,
            -kFullHigh,
            -best,
            false,
            counter,
            nullptr);
        if (!child_value) {
            throw std::logic_error("reference search stopped without a node limit");
        }
        const int value = -*child_value;
        if (!best_move || value > best) {
            best = value;
            best_move = move;
        }
    }
    return best_move;
}

/*
{
  "責務": { "score_teacher_move": "教師の手を厳密値と照合し、一致・符号・regret を求める" },
  "処理": [
    "最善値を全合法手の厳密値の最大として求める",
    "教師の手の厳密値を探し、無ければ空を返す",
    "regret は最善値マイナス教師の手の値、best_match は同じ値か、wdl_match は符号が一致するか"
  ],
  "引数": {
    "exact": "厳密読みの結果（moves が空なら空を返す）",
    "teacher_move": "教師の手"
  },
  "戻り値": { "optional<TeacherScore>": "照合結果。教師の手が合法手に無い時は空" }
}
*/
std::optional<TeacherScore> score_teacher_move(
    const ExactRootResult& exact,
    Position teacher_move) {
    if (exact.moves.empty()) {
        return std::nullopt;
    }
    int best_value = exact.moves.front().disc_difference;
    for (const ExactMoveValue& candidate : exact.moves) {
        best_value = std::max(best_value, candidate.disc_difference);
    }

    const auto found = std::find_if(
        exact.moves.begin(),
        exact.moves.end(),
        [teacher_move](const ExactMoveValue& candidate) {
            return candidate.move == teacher_move;
        });
    if (found == exact.moves.end()) {
        return std::nullopt;
    }

    const int value = found->disc_difference;
    TeacherScore score;
    score.regret = best_value - value;
    score.best_match = value == best_value;
    score.wdl_match = (value > 0) == (best_value > 0) && (value < 0) == (best_value < 0);
    return score;
}

/*
{
  "責務": { "add_to_summary": "1局面の照合結果を集計へ足す" },
  "処理": [
    "positions を1増やし、厳密読みの経過時間とノード数を足す",
    "厳密読みが完了していなければ excluded_budget、合法手が無ければ excluded_no_move を増やして終える",
    "教師の手が無い・合法手に無い時は illegal_teacher を増やす",
    "照合できた時は evaluated と一致件数・regret を足す"
  ],
  "引数": {
    "summary": "足す先の集計",
    "exact": "厳密読みの結果",
    "teacher_move": "教師の手。無ければ空",
    "exact_ms": "厳密読みの経過時間（ミリ秒）"
  },
  "副作用": { "summary": "件数・合計・最大値が更新される" }
}
*/
void add_to_summary(
    HoldoutSummary& summary,
    const ExactRootResult& exact,
    std::optional<Position> teacher_move,
    double exact_ms) {
    ++summary.positions;
    summary.exact_nodes += exact.nodes;
    summary.exact_ms_total += exact_ms;
    summary.exact_ms_max = std::max(summary.exact_ms_max, exact_ms);

    if (!exact.completed) {
        ++summary.excluded_budget;
        return;
    }
    if (exact.moves.empty()) {
        ++summary.excluded_no_move;
        return;
    }
    const std::optional<TeacherScore> score =
        teacher_move ? score_teacher_move(exact, *teacher_move) : std::nullopt;
    if (!score) {
        ++summary.illegal_teacher;
        return;
    }

    ++summary.evaluated;
    if (score->best_match) ++summary.best_match;
    if (score->wdl_match) ++summary.wdl_match;
    summary.regret_sum += static_cast<std::uint64_t>(score->regret);
    summary.regret_max = std::max(summary.regret_max, score->regret);
}

}  // namespace kadoka::othello::holdout
