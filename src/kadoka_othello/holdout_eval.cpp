#include "kadoka_othello/holdout_eval.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <string>

#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::holdout {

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

// 終局の評価を葉の評価より十分大きくして、勝敗を優先させる係数
constexpr int kTerminalScale = 1000;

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

/*
{
  "責務": { "ExactContext": "厳密読みの探索中のノード数とノード上限を保持する" },
  "フィールド": {
    "max_nodes": "ノード上限",
    "nodes": "これまでに使ったノード数",
    "exhausted": "上限に達して打ち切ったか"
  }
}
*/
struct ExactContext {
    std::uint64_t max_nodes{};
    std::uint64_t nodes{};
    bool exhausted{false};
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
  "責務": { "exact_search": "手番側の視点で、終局までの石数差を全窓の alpha-beta で求める" },
  "処理": [
    "手番側に合法手が無い時は、相手も打てない（または直前がパス）なら終局とし、石数差を返す。そうでなければパスして相手番にする",
    "合法手を順に指し、最大（手番側）か最小（相手側）を取る",
    "上限に達したら空を返して全体を打ち切る"
  ],
  "引数": {
    "board": "現在の盤面",
    "side_to_move": "現在の手番",
    "perspective": "値を見る側（根の手番側）",
    "previous_pass": "直前の手がパスだったか",
    "alpha": "下限の窓",
    "beta": "上限の窓",
    "context": "ノード数と上限"
  },
  "戻り値": { "optional<int>": "石数差。打ち切りの時は空" },
  "エラー": { "std::logic_error": "生成した合法手が適用できない（実装の不整合）" }
}
*/
std::optional<int> exact_search(
    const Board& board,
    Player side_to_move,
    Player perspective,
    bool previous_pass,
    int alpha,
    int beta,
    ExactContext& context) {
    if (!exact_budget_available(context)) {
        return std::nullopt;
    }
    ++context.nodes;

    const auto legal = rules::legal_moves(board, side_to_move);
    if (legal.empty()) {
        if (previous_pass || !rules::has_legal_move(board, opponent(side_to_move))) {
            return terminal_disc_difference(board, perspective);
        }
        return exact_search(
            board,
            opponent(side_to_move),
            perspective,
            true,
            alpha,
            beta,
            context);
    }

    const bool maximizing = side_to_move == perspective;
    int best = maximizing ? std::numeric_limits<int>::min()
                          : std::numeric_limits<int>::max();

    for (const Position move : legal) {
        Board child = board;
        if (!rules::apply_move(child, move, side_to_move)) {
            throw std::logic_error("exact search received an illegal generated move");
        }
        const auto child_value = exact_search(
            child,
            opponent(side_to_move),
            perspective,
            false,
            alpha,
            beta,
            context);
        if (!child_value) {
            return std::nullopt;
        }
        if (maximizing) {
            best = std::max(best, *child_value);
            alpha = std::max(alpha, best);
        } else {
            best = std::min(best, *child_value);
            beta = std::min(beta, best);
        }
        if (beta <= alpha) {
            break;
        }
    }
    return best;
}

/*
{
  "責務": { "static_evaluation": "盤面を、視点の側の重み付き石の合計で評価する" },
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
int static_evaluation(const Board& board, Player perspective) {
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

/*
{
  "責務": { "reference_search": "参照教師の固定深さ探索。手番側視点の値を返す" },
  "処理": [
    "両者とも打てない時は、石数差に係数を掛けて終局の値にする",
    "深さが0の時は葉評価を返す",
    "合法手を順に指し、alpha-beta で枝を刈る（パスは直前がパスなら終局扱い）"
  ],
  "引数": {
    "board": "盤面",
    "side_to_move": "手番",
    "depth": "残りの深さ",
    "alpha": "下限の窓",
    "beta": "上限の窓",
    "previous_pass": "直前の手がパスだったか"
  },
  "戻り値": { "int": "手番側視点の値" }
}
*/
int reference_search(
    const Board& board,
    Player side_to_move,
    std::size_t depth,
    int alpha,
    int beta,
    bool previous_pass) {
    const auto legal = rules::legal_moves(board, side_to_move);
    if (legal.empty()) {
        if (previous_pass || !rules::has_legal_move(board, opponent(side_to_move))) {
            return kTerminalScale * terminal_disc_difference(board, side_to_move);
        }
        return -reference_search(
            board,
            opponent(side_to_move),
            depth,
            -beta,
            -alpha,
            true);
    }
    if (depth == 0) {
        return static_evaluation(board, side_to_move);
    }

    int best = std::numeric_limits<int>::min() / 2;
    for (const Position move : legal) {
        Board child = board;
        if (!rules::apply_move(child, move, side_to_move)) {
            throw std::logic_error("reference search received an illegal generated move");
        }
        const int value = -reference_search(
            child,
            opponent(side_to_move),
            depth - 1,
            -beta,
            -alpha,
            false);
        best = std::max(best, value);
        alpha = std::max(alpha, best);
        if (alpha >= beta) {
            break;
        }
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
  "責務": { "solve_exact_root": "手番側の全合法手について、終局までの厳密な石差を求める" },
  "処理": [
    "合法手を順に、指した後の局面を全窓で完全読みする",
    "ノード数の合計が max_nodes に達したら、そこで打ち切って completed を偽にする"
  ],
  "引数": {
    "state": "根の局面（手番側が指す）",
    "max_nodes": "全合法手の合計ノード上限"
  },
  "戻り値": { "ExactRootResult": "厳密値の結果" },
  "エラー": { "std::logic_error": "生成した合法手が適用できない（実装の不整合）" }
}
*/
ExactRootResult solve_exact_root(const CoreState& state, std::uint64_t max_nodes) {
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

    ExactContext context{max_nodes, 0, false};
    constexpr int kFullLow = std::numeric_limits<int>::min() / 2;
    constexpr int kFullHigh = std::numeric_limits<int>::max() / 2;
    bool complete = true;
    for (const Position move : legal) {
        Board child = board;
        if (!rules::apply_move(child, move, state.side_to_move)) {
            throw std::logic_error("exact root received an illegal candidate");
        }
        const auto value = exact_search(
            child,
            opponent(state.side_to_move),
            state.side_to_move,
            false,
            kFullLow,
            kFullHigh,
            context);
        if (!value) {
            complete = false;
            break;
        }
        result.moves.push_back(ExactMoveValue{move, *value});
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
        // 最善を更新できるかだけを見るため、現在の最善を下限にした窓で探す
        const int value = -reference_search(
            child,
            opponent(state.side_to_move),
            depth,
            -kFullHigh,
            -best,
            false);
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
