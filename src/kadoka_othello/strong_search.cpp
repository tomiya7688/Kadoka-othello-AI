#include "kadoka_othello/strong_search.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/move_ordering.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/zobrist.hpp"

namespace kadoka::othello::strong_search {

namespace {

// 標準の 8x8 重み。角を高く、角の隣（X/C マス）を低くする
constexpr std::array<int, 64> kStandardWeights8x8{
    100, -20, 10, 5, 5, 10, -20, 100,
    -20, -50, -2, -2, -2, -2, -50, -20,
    10, -2, -1, -1, -1, -1, -2, 10,
    5, -2, -1, -1, -1, -1, -2, 5,
    5, -2, -1, -1, -1, -1, -2, 5,
    10, -2, -1, -1, -1, -1, -2, 10,
    -20, -50, -2, -2, -2, -2, -50, -20,
    100, -20, 10, 5, 5, 10, -20, 100,
};

// 根の全窓（値の範囲を広く取り、オーバーフローを避けるため半分にする）
constexpr int kFullLow = std::numeric_limits<int>::min() / 2;
constexpr int kFullHigh = std::numeric_limits<int>::max() / 2;

/*
{
  "責務": { "terminal_disc_difference": "終局の局面を、視点の側の石数差で返す" },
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

/*
{
  "責務": { "root_score": "根の1手の値を ScoreValue にする（手番側視点・重み付き評価の尺度）" },
  "引数": { "value": "評価値" },
  "戻り値": { "ScoreValue": "意味は Heuristic、視点は SideToMove、確からしさは Estimated" }
}
*/
ScoreValue root_score(int value) {
    ScoreValue score;
    score.value = static_cast<double>(value);
    score.semantic = ScoreSemantic::Heuristic;
    score.perspective = ScorePerspective::SideToMove;
    score.certainty = ScoreCertainty::Estimated;
    score.scale_id = kWeightedScaleId;
    return score;
}

/*
{
  "責務": { "ordered_root_moves": "前の反復の最善手を先頭に置いた根の手の並びを作る（同点の決め方を決定的にする）" },
  "引数": {
    "legal": "合法手（生成順）",
    "previous_best": "前の反復の最善手。無ければ空"
  },
  "戻り値": { "vector<Position>": "前の最善手を先頭に、残りは生成順のまま" }
}
*/
std::vector<Position> ordered_root_moves(
    const std::vector<Position>& legal,
    const std::optional<Position>& previous_best) {
    std::vector<Position> order;
    order.reserve(legal.size());
    // 前の最善手が合法手にある時だけ先頭に置く（通常は必ずある）
    const bool has_previous = previous_best &&
        std::find(legal.begin(), legal.end(), *previous_best) != legal.end();
    if (has_previous) {
        order.push_back(*previous_best);
    }
    for (const Position move : legal) {
        if (has_previous && move == *previous_best) continue;
        order.push_back(move);
    }
    return order;
}

}  // namespace

/*
{
  "責務": { "weighted_static_evaluation": "盤面を、視点の側の重み付き石の合計で評価する（葉の評価）" },
  "処理": [
    "8x8 は標準の重み、それ以外の盤面は全マス1の重みを使う",
    "視点の側の石は加算し、相手の石は減算する"
  ],
  "引数": {
    "board": "評価する盤面",
    "perspective": "視点の側"
  },
  "戻り値": { "int": "評価値。大きいほど視点の側が有利" }
}
*/
int weighted_static_evaluation(const Board& board, Player perspective) {
    const std::size_t size = board.size();
    const bool standard = size == 8;
    const Cell own = to_cell(perspective);
    const Cell other = to_cell(opponent(perspective));
    int score = 0;
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            const Cell cell = board.at(Position{row, col});
            if (cell == Cell::Empty) continue;
            const int weight = standard ? kStandardWeights8x8[row * 8 + col] : 1;
            if (cell == own) {
                score += weight;
            } else if (cell == other) {
                score -= weight;
            }
        }
    }
    return score;
}

// 公開の2関数から呼ぶ本体の前方宣言（定義は後ろの無名名前空間にある）
namespace {
std::optional<int> negamax_impl(
    const Board& board,
    Player side_to_move,
    std::size_t depth,
    int alpha,
    int beta,
    bool previous_pass,
    SearchCounter& counter,
    std::vector<Position>* pv,
    TranspositionTable* table,
    bool use_pvs,
    const std::vector<Position>* pv_hint);
}  // namespace

/*
{
  "責務": { "negamax_fixed_depth": "手番側視点で、固定深さの alpha-beta による値を求める。PV と上限つきの探索の共有部品" },
  "処理": [
    "ノード数を1増やし、上限に達していれば打ち切りを記録して空を返す",
    "両者とも打てない時は終局とし、石数差に kTerminalScale を掛けた値を返す（直前がパスなら終局扱い）",
    "手番側に合法手が無ければパスして相手番にする（深さは減らさない）",
    "深さが0なら weighted_static_evaluation で葉の値を返す",
    "合法手を順に指し、alpha-beta で枝を刈る。最善を更新した手の後ろの PV を pv に書く"
  ],
  "引数": {
    "board": "盤面",
    "side_to_move": "手番",
    "depth": "残りの深さ（根の手を指した後の手数）",
    "alpha": "下限の窓",
    "beta": "上限の窓",
    "previous_pass": "直前の手がパスだったか",
    "counter": "ノード数と上限。上限に達すると打ち切りを記録する",
    "pv": "主要変化の書き出し先。null なら書かない。パスは含まない",
    "table": "置換表。null なら置換表を使わない。使う時は残り深さが一致する件だけで値を打ち切る"
  },
  "戻り値": { "optional<int>": "手番側視点の値。打ち切られた時は空" },
  "副作用": { "counter": "ノード数が増え、上限に達したら exhausted が真になる", "pv": "呼ぶたびに内容を置き換える", "table": "結果を格納し、統計を増やす（打ち切られた節は格納しない）" },
  "補足": [
    "窓を全窓（kFullLow・kFullHigh）にした根の値は、その深さの厳密な値になる",
    "pv は枝刈りの後の最善の筋で、窓の内側の値に対してだけ正確である",
    "置換表で打ち切った節の pv は、その節の最善手1手だけになる（節の続きは格納していない）"
  ]
}
*/
std::optional<int> negamax_fixed_depth(
    const Board& board,
    Player side_to_move,
    std::size_t depth,
    int alpha,
    int beta,
    bool previous_pass,
    SearchCounter& counter,
    std::vector<Position>* pv,
    TranspositionTable* table,
    const std::vector<Position>* pv_hint) {
    return negamax_impl(board, side_to_move, depth, alpha, beta, previous_pass, counter, pv, table, false, pv_hint);
}

/*
{
  "責務": { "negamax_pvs_fixed_depth": "negamax_fixed_depth と同じ値を、PVS（null-window と再探索）で求める" },
  "処理": [
    "最初の子は窓のまま読み、2つ目以降の子はまず null-window（alpha, alpha+1）で読む",
    "null-window の結果が窓の内側で上がった時だけ、窓を広げて読み直す",
    "それ以外は negamax_fixed_depth と同じ（置換表・PV・ノード上限・期限の扱いも同じ）"
  ],
  "引数": "negamax_fixed_depth と同じ",
  "戻り値": { "optional<int>": "手番側視点の値。打ち切られた時は空" },
  "副作用": "negamax_fixed_depth と同じ",
  "補足": [
    "窓の内側の値は厳密で、窓の外側は境界になる（fail-soft）。全窓の根の値は negamax_fixed_depth と一致する",
    "PV は最善の手の筋で、窓の内側の値に対してだけ正確である"
  ]
}
*/
std::optional<int> negamax_pvs_fixed_depth(
    const Board& board,
    Player side_to_move,
    std::size_t depth,
    int alpha,
    int beta,
    bool previous_pass,
    SearchCounter& counter,
    std::vector<Position>* pv,
    TranspositionTable* table) {
    return negamax_impl(board, side_to_move, depth, alpha, beta, previous_pass, counter, pv, table, true, nullptr);
}

namespace {

/*
{
  "責務": { "negamax_impl": "固定深さの alpha-beta（use_pvs で PVS）の本体。公開の2関数から呼ばれる" },
  "処理": [
    "公開の negamax_fixed_depth と同じ手順で値を求める（置換表・終局・パス・PV の扱いも同じ）",
    "use_pvs が真なら、2つ目以降の子を null-window で読み、窓の内側で上がった時だけ再探索する"
  ],
  "引数": {
    "board": "盤面",
    "side_to_move": "手番",
    "depth": "残りの深さ",
    "alpha": "下限の窓",
    "beta": "上限の窓",
    "previous_pass": "直前の手がパスだったか",
    "counter": "ノード数と上限・期限",
    "pv": "主要変化の書き出し先。null なら書かない",
    "table": "置換表。null なら使わない",
    "use_pvs": "真なら PVS で子を読む"
  },
  "戻り値": { "optional<int>": "手番側視点の値。打ち切られた時は空" },
  "副作用": { "counter": "ノード数が増える", "pv": "呼ぶたびに内容を置き換える", "table": "結果を格納する" }
}
*/
std::optional<int> negamax_impl(
    const Board& board,
    Player side_to_move,
    std::size_t depth,
    int alpha,
    int beta,
    bool previous_pass,
    SearchCounter& counter,
    std::vector<Position>* pv,
    TranspositionTable* table,
    bool use_pvs,
    const std::vector<Position>* pv_hint) {
    // 上限に達していれば、このノードを読まずに打ち切りを記録する
    if (counter.nodes >= counter.max_nodes) {
        counter.exhausted = true;
        return std::nullopt;
    }
    // 期限・キャンセルは、設定された時だけ見る（無い時は従来と同じ）。打ち切った節は格納しない
    if (counter.deadline) {
        if (counter.deadline->cancelled) {
            counter.exhausted = true;
            counter.cancel_hit = true;
            return std::nullopt;
        }
        if (counter.deadline->deadline && counter.nodes % kDeadlineCheckInterval == 0) {
            const auto now = counter.now_fn ? counter.now_fn() : SearchDeadline::Clock::now();
            if (counter.deadline->is_expired(now)) {
                counter.exhausted = true;
                counter.deadline_hit = true;
                return std::nullopt;
            }
        }
    }
    ++counter.nodes;
    if (pv) pv->clear();

    const auto legal = rules::legal_moves(board, side_to_move);
    if (legal.empty()) {
        if (previous_pass || !rules::has_legal_move(board, opponent(side_to_move))) {
            return kTerminalScale * terminal_disc_difference(board, side_to_move);
        }
        // パスは深さを減らさず、相手番の値の符号を反転して返す
        const auto passed = negamax_impl(
            board,
            opponent(side_to_move),
            depth,
            -beta,
            -alpha,
            true,
            counter,
            pv,
            table,
            use_pvs,
            nullptr);
        if (!passed) return std::nullopt;
        return -*passed;
    }
    if (depth == 0) {
        return weighted_static_evaluation(board, side_to_move);
    }

    // 置換表を使う時は、同じ局面の件を探してから、件の最善手を先頭に置いて読む
    std::uint64_t key = 0;
    std::optional<Position> table_move;
    std::vector<Position> ordered = legal;
    const int original_alpha = alpha;
    if (table) {
        key = zobrist::zobrist_hash(board, side_to_move, previous_pass);
        const auto found = table->probe(key, board.size(), static_cast<std::uint32_t>(depth));
        if (found) {
            // 残り深さが一致する件だけ値で打ち切る。浅い件・深い件の値は、この節の値とは違う
            if (found->depth == depth) {
                const int stored = found->score;
                const bool cut = found->bound == TranspositionBound::Exact ||
                    (found->bound == TranspositionBound::Lower && stored >= beta) ||
                    (found->bound == TranspositionBound::Upper && stored <= alpha);
                if (cut) {
                    table->record_cutoff();
                    if (pv) {
                        pv->clear();
                        // 件の最善手が合法手にある時だけ pv に書く（衝突した件の手は採用しない）
                        if (found->best_move && std::find(legal.begin(), legal.end(), *found->best_move) != legal.end()) {
                            pv->push_back(*found->best_move);
                        }
                    }
                    return stored;
                }
            }
            if (found->best_move && std::find(legal.begin(), legal.end(), *found->best_move) != legal.end()) {
                table_move = found->best_move;
                ordered = ordered_root_moves(legal, table_move);
            }
        }
    }

    // 並べ替えを有効にした時は、非学習の点数で読む順を決める（値は変わらず、枝刈りの量だけが変わる）
    if (counter.ordering && counter.ordering->enabled) {
        // 前の反復の PV の手は、この節の合法手にある時だけ使う
        std::optional<Position> pv_move;
        if (pv_hint && !pv_hint->empty()) pv_move = pv_hint->front();
        ordered = move_ordering::order_moves(
            board,
            side_to_move,
            legal,
            *counter.ordering,
            table_move,
            pv_move,
            counter.ordering_stats);
    }

    int best = std::numeric_limits<int>::min() / 2;
    std::optional<Position> best_move;
    std::vector<Position> best_line;
    for (std::size_t index = 0; index < ordered.size(); ++index) {
        const Position move = ordered[index];
        Board child = board;
        if (!rules::apply_move(child, move, side_to_move)) {
            throw std::logic_error("strong search received an illegal generated move");
        }
        // PV の手順は、読んでいる手と先頭が一致する時だけ子の節へ渡す
        std::vector<Position> child_hint;
        if (pv_hint && !pv_hint->empty() && pv_hint->front() == move) {
            child_hint.assign(pv_hint->begin() + 1, pv_hint->end());
        }
        std::vector<Position> child_line;
        std::optional<int> child_value;
        if (use_pvs && index > 0) {
            // 2つ目以降は null-window で読み、窓の内側で上がった時だけ窓を広げて読み直す
            child_value = negamax_impl(
                child,
                opponent(side_to_move),
                depth - 1,
                -(alpha + 1),
                -alpha,
                false,
                counter,
                pv ? &child_line : nullptr,
                table,
                true,
                &child_hint);
            if (!child_value) return std::nullopt;
            const int probe = -*child_value;
            if (probe > alpha && probe < beta) {
                child_line.clear();
                child_value = negamax_impl(
                    child,
                    opponent(side_to_move),
                    depth - 1,
                    -beta,
                    -alpha,
                    false,
                    counter,
                    pv ? &child_line : nullptr,
                    table,
                    true,
                    &child_hint);
            }
        } else {
            child_value = negamax_impl(
                child,
                opponent(side_to_move),
                depth - 1,
                -beta,
                -alpha,
                false,
                counter,
                pv ? &child_line : nullptr,
                table,
                use_pvs,
                &child_hint);
        }
        if (!child_value) return std::nullopt;
        const int value = -*child_value;
        if (value > best) {
            best = value;
            best_move = move;
            if (pv) {
                best_line.clear();
                best_line.push_back(move);
                best_line.insert(best_line.end(), child_line.begin(), child_line.end());
            }
        }
        alpha = std::max(alpha, best);
        if (alpha >= beta) {
            // 枝刈りの統計（読んだ順の番号）を書く。並べ替えの有無に関わらず数える
            move_ordering::record_cutoff(counter.ordering_stats, index);
            break;
        }
    }
    if (pv) *pv = std::move(best_line);

    if (table) {
        // 窓の外に出た結果は境界として格納する。窓の内側の結果だけが正確な値になる
        TranspositionEntry entry;
        entry.key = key;
        entry.board_size = board.size();
        entry.depth = static_cast<std::uint32_t>(depth);
        entry.score = best;
        if (best <= original_alpha) {
            entry.bound = TranspositionBound::Upper;
        } else if (best >= beta) {
            entry.bound = TranspositionBound::Lower;
        } else {
            entry.bound = TranspositionBound::Exact;
        }
        entry.best_move = best_move ? best_move : table_move;
        table->store(entry);
    }
    return best;
}

}  // namespace

/*
{
  "責務": { "run_iterative_deepening": "決定的な反復深化探索を深さ1から行い、深さごとの結果を StrongSearchTrace に書き出す" },
  "処理": [
    "深さ d ごとに、根の全合法手を全窓で d 手まで読み、各手の値（その深さの値）と PV を求める",
    "最善手は値の最大の手。同点は反復の並びで先に出た手（前の反復の最善手を先頭にする）",
    "反復が最後まで終わったら completed を真にして書き、次の深さへ進む",
    "ノード上限に達した反復は completed を偽にして書き、そこで止める",
    "max_depth まで完了したら止める"
  ],
  "引数": {
    "state": "根の局面（手番側が指す）",
    "options": "打ち切り条件（最大の深さ・ノード上限）",
    "table": "置換表。null なら使わない。使う時は探索の開始時に世代を進め、結果は値を変えずに探索量だけを減らす"
  },
  "戻り値": { "StrongSearchTrace": "開始した順（浅い順）の反復の記録。根に合法手が無い時は反復を書かない" },
  "副作用": "なし",
  "補足": [
    "根の値は手番側視点の重み付き評価（kWeightedScaleId）で、境界は下限・上限とも値そのものにする",
    "table が null の時は置換表を使わない。使う時も根の値・根の最善手は使わない時と同じになる（置換表は探索量だけを変える）",
    "完了した反復は StrongSearchRecord へ変換して judge_strong_search に渡せる"
  ]
}
*/
StrongSearchTrace run_iterative_deepening(
    const CoreState& state,
    const StrongSearchOptions& options,
    TranspositionTable* table,
    move_ordering::OrderingStats* ordering_stats) {
    StrongSearchTrace trace;
    const Board root = board_from_core_state(state);
    const Player side = state.side_to_move;
    const auto legal = rules::legal_moves(root, side);
    if (legal.empty()) {
        return trace;
    }
    if (table) {
        // 探索1回ごとに世代を進め、前の探索の件を置き換えやすくする
        table->new_generation();
    }
    // PVS か窓を使う時は根も alpha-beta の窓で読む（既定の全窓の探索は根の値を厳密に保つ）
    const bool root_pruning = options.use_pvs || options.aspiration_window > 0;
    SearchCounter counter{options.max_nodes, 0, false};
    counter.deadline = options.deadline;
    counter.ordering = &options.ordering;
    counter.ordering_stats = ordering_stats;
    // 前の反復の PV。次の反復の子の節で、並べ替えの PV の手に使う
    std::vector<Position> previous_pv;
    counter.now_fn = options.now_fn;
    std::optional<Position> previous_best;
    std::optional<int> previous_value;
    for (std::uint32_t depth = 1; depth <= options.max_depth; ++depth) {
        StrongSearchTraceIteration iteration;
        iteration.depth = depth;
        // 前の反復が完了していれば、その値の前後の窓から読む（深さ1と窓なしは全窓）
        int window_low = kFullLow;
        int window_high = kFullHigh;
        if (options.aspiration_window > 0 && previous_value) {
            window_low = *previous_value - static_cast<int>(options.aspiration_window);
            window_high = *previous_value + static_cast<int>(options.aspiration_window);
        }
        bool complete = true;
        std::optional<Position> best_move;
        int best_value = 0;
        std::vector<Position> best_pv;
        std::vector<StrongSearchRootValue> root_values;
        // 窓の外に出た時は全窓で読み直す（最善手の値が窓の内側にあれば採用する）
        bool accepted = false;
        while (!accepted) {
            best_move.reset();
            best_value = 0;
            best_pv.clear();
            root_values.clear();
            int alpha_root = window_low;
            for (const Position move : ordered_root_moves(legal, previous_best)) {
                Board child = root;
                if (!rules::apply_move(child, move, side)) {
                    throw std::logic_error("strong search received an illegal root candidate");
                }
                std::vector<Position> line;
                const int root_alpha = root_pruning ? alpha_root : kFullLow;
                const int root_beta = root_pruning ? window_high : kFullHigh;
                std::vector<Position> root_hint;
                if (!previous_pv.empty() && previous_pv.front() == move) {
                    root_hint.assign(previous_pv.begin() + 1, previous_pv.end());
                }
                const auto child_value = negamax_impl(
                    child,
                    opponent(side),
                    depth - 1,
                    -root_beta,
                    -root_alpha,
                    false,
                    counter,
                    &line,
                    table,
                    options.use_pvs,
                    &root_hint);
                if (!child_value) {
                    complete = false;
                    break;
                }
                const int value = -*child_value;
                StrongSearchRootValue record;
                record.move = move;
                record.value = root_score(value);
                // 窓の内側の値だけ厳密。窓の外は境界（窓なしの探索では常に厳密）
                if (!root_pruning || (value > root_alpha && value < root_beta)) {
                    record.lower_bound = static_cast<double>(value);
                    record.upper_bound = static_cast<double>(value);
                } else if (value <= root_alpha) {
                    record.upper_bound = static_cast<double>(value);
                } else {
                    record.lower_bound = static_cast<double>(value);
                }
                root_values.push_back(record);
                if (!best_move || value > best_value) {
                    best_move = move;
                    best_value = value;
                    best_pv.clear();
                    best_pv.push_back(move);
                    best_pv.insert(best_pv.end(), line.begin(), line.end());
                }
                if (root_pruning) {
                    alpha_root = std::max(alpha_root, best_value);
                    // 窓の上限に届いたら、この反復は窓の外と分かるので以降の手は読まない
                    if (best_value >= window_high) break;
                }
            }
            if (!complete) break;
            const bool full_window = window_low == kFullLow && window_high == kFullHigh;
            accepted = full_window || (best_value > window_low && best_value < window_high);
            if (!accepted) {
                window_low = kFullLow;
                window_high = kFullHigh;
            }
        }
        if (!complete) {
            // 途中で止まった反復は記録だけ残す。前の最善手を代表手にし、PV と根の値は空にする
            iteration.best_move = previous_best ? *previous_best : legal.front();
            iteration.nodes = counter.nodes;
            iteration.completed = false;
            trace.iterations.push_back(std::move(iteration));
            break;
        }
        iteration.best_move = *best_move;
        iteration.pv = std::move(best_pv);
        iteration.nodes = counter.nodes;
        iteration.completed = true;
        iteration.root_values = std::move(root_values);
        previous_best = iteration.best_move;
        previous_value = best_value;
        previous_pv = iteration.pv;
        trace.iterations.push_back(std::move(iteration));
    }
    return trace;
}

/*
{
  "責務": { "last_completed_best_move": "探索の記録から、最後に完了した反復の最善手を返す（強い教師の手）" },
  "処理": ["completed が真の反復のうち最後のものの best_move を返す"],
  "引数": { "trace": "探索の深さごとの記録" },
  "戻り値": { "optional<Position>": "完了した反復の最善手。完了した反復が無ければ空" },
  "副作用": "なし"
}
*/
std::optional<Position> last_completed_best_move(const StrongSearchTrace& trace) {
    for (auto it = trace.iterations.rbegin(); it != trace.iterations.rend(); ++it) {
        if (it->completed) {
            return it->best_move;
        }
    }
    return std::nullopt;
}

}  // namespace kadoka::othello::strong_search
