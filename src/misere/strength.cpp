#include "misere/strength.hpp"

#include <chrono>
#include <cmath>
#include <limits>
#include <stdexcept>

#include "kadoka_othello/game.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/board_size.hpp"

namespace kadoka::othello::misere {
namespace {

// Wilson 区間の 95% に対応する z 値
constexpr double kZ95 = 1.96;

/*
{
  "責務": { "is_corner_cell": "盤面の (row, col) が隅かを判定する（強度基準の標準評価用）" },
  "引数": { "n": "盤面の一辺", "r": "行", "c": "列" },
  "戻り値": { "bool": "隅なら真" }
}
*/
bool is_corner_cell(std::size_t n, std::size_t r, std::size_t c) noexcept {
    return (r == 0 || r == n - 1) && (c == 0 || c == n - 1);
}

/*
{
  "責務": { "standard_eval": "標準オセロの固定評価（石数差 + 4 × 角差）を手番側視点で返す（単純反転基準用）" },
  "処理": ["石数差と角差を、側視点の差分として足し合わせる"],
  "引数": { "board": "評価する盤面", "side": "評価する側" },
  "戻り値": { "double": "側視点の標準評価（高いほど標準オセロで有利）" }
}
*/
double standard_eval(const Board& board, Player side) {
    const Cell own = to_cell(side);
    const Cell other = to_cell(opponent(side));
    const std::size_t n = board.size();
    double disc_diff = 0.0;
    double corner_diff = 0.0;
    for (std::size_t r = 0; r < n; ++r) {
        for (std::size_t c = 0; c < n; ++c) {
            const Cell cell = board.at(Position{r, c});
            const double sign = cell == own ? 1.0 : (cell == other ? -1.0 : 0.0);
            disc_diff += sign;
            if (is_corner_cell(n, r, c)) corner_diff += sign;
        }
    }
    return disc_diff + 4.0 * corner_diff;
}

/*
{
  "責務": { "pick_by_score": "子局面の点数が最大（maximize）または最小の合法手を選ぶ（同点は並び順で先のもの）" },
  "引数": {
    "board": "現在の盤面",
    "side": "手番側",
    "moves": "合法手（空でないこと）",
    "maximize": "真なら最大、偽なら最小を選ぶ",
    "score": "子局面と手番側から点数を求める関数"
  },
  "戻り値": { "Position": "選んだ手" }
}
*/
template <typename Score>
Position pick_by_score(
    const Board& board,
    Player side,
    const std::vector<Position>& moves,
    bool maximize,
    Score score) {
    Position best = moves.front();
    double best_value = 0.0;
    for (std::size_t i = 0; i < moves.size(); ++i) {
        Board child = board;
        rules::apply_move(child, moves[i], side);
        const double value = score(child, side);
        if (i == 0 || (maximize ? value > best_value : value < best_value)) {
            best = moves[i];
            best_value = value;
        }
    }
    return best;
}

/*
{
  "責務": { "run_one_game": "1 局を指定した 2 方策と色で最後まで進め、A の勝敗と手の時間を返す（#325）" },
  "処理": [
    "負けオセロの Game で進め、合法手が無い手番はパスする",
    "先頭の opening_plies 手は、組の seed から決まる乱択の合法手を両者が指す",
    "A の手番の 1 手ごとに時間を計る"
  ],
  "引数": {
    "a": "方策 A",
    "b": "方策 B",
    "board_size": "盤面の一辺",
    "a_is_black": "A が黒番なら真",
    "seed": "この局の乱数 seed",
    "opening_plies": "乱択の開始手数",
    "a_micros": "A の手の合計時間（出力に加算する）",
    "a_moves": "A の手数（出力に加算する）"
  },
  "戻り値": { "int": "A から見て +1 勝ち、0 引き分け、−1 負け" },
  "エラー": { "logic_error": "方策が非合法手を返した時、または終局しなかった時" }
}
*/
int run_one_game(
    const MovePicker& a,
    const MovePicker& b,
    std::size_t board_size,
    bool a_is_black,
    std::uint64_t seed,
    std::size_t opening_plies,
    double& a_micros,
    std::size_t& a_moves) {
    Game game(board_size, RulesetIdentity{GameVariant::Misere, 1});
    DeterministicRng rng_a(seed);
    DeterministicRng rng_b(seed + 1000003ULL);
    DeterministicRng rng_open(seed + 2000003ULL);

    const std::size_t guard_limit = square_cell_count(board_size) * 4 + 8;
    std::size_t steps = 0;
    while (game.status() == GameStatus::Playing) {
        if (++steps > guard_limit) throw std::logic_error("match exceeded the ply guard");
        const Player side = game.current_player();

        // 開始局面を組の seed で散らす（組内の 2 局は同じ乱択になるので色の比較が公平）
        if (game.ply() < opening_plies) {
            const auto opening = game.legal_moves();
            if (!opening.empty()) {
                if (!game.play(opening[rng_open.index(opening.size())])) {
                    throw std::logic_error("opening move was illegal");
                }
                continue;
            }
        }

        const bool is_a = (side == Player::Black) == a_is_black;
        const MovePicker& picker = is_a ? a : b;
        DeterministicRng& rng = is_a ? rng_a : rng_b;

        const auto start = std::chrono::steady_clock::now();
        const std::optional<Position> move = picker(game.board(), side, rng);
        if (is_a) {
            a_micros += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
            ++a_moves;
        }

        if (!move.has_value()) {
            if (!game.pass()) throw std::logic_error("match could not pass");
            continue;
        }
        if (!game.play(*move)) throw std::logic_error("match policy returned an illegal move");
    }

    const auto result = game.result();
    if (!result.has_value()) throw std::logic_error("match finished without a result");
    if (result->winner == Winner::Draw) return 0;
    const Winner a_color = a_is_black ? Winner::Black : Winner::White;
    return result->winner == a_color ? 1 : -1;
}

}  // namespace

/*
{
  "責務": { "make_random_picker": "合法手から一様に選ぶ方策を作る（#325 の Random 基準）" },
  "戻り値": { "MovePicker": "Random 方策" }
}
*/
MovePicker make_random_picker() {
    return [](const Board& board, Player side, DeterministicRng& rng) -> std::optional<Position> {
        const auto moves = rules::legal_moves(board, side);
        if (moves.empty()) return std::nullopt;
        return moves[rng.index(moves.size())];
    };
}

/*
{
  "責務": { "make_disc_only_picker": "着手後の自分の石数が最も少なくなる手を選ぶ方策を作る（#325 の石数基準）" },
  "処理": ["各合法手の子局面の自分の石数を比べ、最小の手を選ぶ（同点は並び順で先のもの）"],
  "戻り値": { "MovePicker": "石数基準の方策" }
}
*/
MovePicker make_disc_only_picker() {
    return [](const Board& board, Player side, DeterministicRng&) -> std::optional<Position> {
        const auto moves = rules::legal_moves(board, side);
        if (moves.empty()) return std::nullopt;
        const Cell own = to_cell(side);
        return pick_by_score(board, side, moves, false,
            [own](const Board& child, Player) {
                return static_cast<double>(child.count(own));
            });
    };
}

/*
{
  "責務": { "make_standard_negation_picker": "標準オセロの評価を単純に負号で使う方策を作る（#325 の単純反転基準）" },
  "処理": [
    "標準評価 S を子局面で手番側視点に計算し、負号を取った −S が最大の手（S が最小の手）を選ぶ"
  ],
  "戻り値": { "MovePicker": "標準評価の単純反転方策" }
}
*/
MovePicker make_standard_negation_picker() {
    return [](const Board& board, Player side, DeterministicRng&) -> std::optional<Position> {
        const auto moves = rules::legal_moves(board, side);
        if (moves.empty()) return std::nullopt;
        // −S の最大は S の最小と同じ（負号の方策）
        return pick_by_score(board, side, moves, true,
            [](const Board& child, Player s) {
                return -standard_eval(child, s);
            });
    };
}

/*
{
  "責務": { "make_runtime_picker": "負けオセロ Runtime を方策として包む（#325）" },
  "引数": { "runtime": "包む Runtime（寿命は呼び出し側が保証する）" },
  "戻り値": { "MovePicker": "Runtime の choose_move を使う方策" }
}
*/
MovePicker make_runtime_picker(const MisereRuntime& runtime) {
    return [&runtime](const Board& board, Player side, DeterministicRng&) -> std::optional<Position> {
        return runtime.choose_move(board, side).move;
    };
}

/*
{
  "責務": { "play_gate_match": "2 つの方策を色の入れ替えで対戦させ、A の成績を集計する（#325）" },
  "処理": [
    "2 局を 1 組にし、組内で A の手番色を入れ替える",
    "組の seed は共通にして、同じ条件で比べる。先頭の数手は組の seed で乱択し、決定的な方策の重複対局を避ける",
    "得点率の Wilson 下限を求める（引き分けは半分の勝ちとして扱う近似）"
  ],
  "引数": {
    "a": "方策 A",
    "b": "方策 B",
    "config": "対戦条件"
  },
  "戻り値": { "MatchResult": "A の成績" },
  "エラー": { "logic_error": "方策が非合法手を返した時" }
}
*/
MatchResult play_gate_match(
    const MovePicker& a,
    const MovePicker& b,
    const MatchConfig& config) {
    MatchResult result;
    double a_micros = 0.0;
    std::size_t a_moves = 0;
    for (std::size_t g = 0; g < config.games; ++g) {
        const std::uint64_t seed = config.base_seed + static_cast<std::uint64_t>(g / 2);
        const bool a_is_black = (g % 2) == 0;
        const int outcome = run_one_game(a, b, config.board_size, a_is_black, seed, config.opening_plies, a_micros, a_moves);
        ++result.games;
        if (outcome > 0) ++result.a_wins;
        else if (outcome < 0) ++result.a_losses;
        else ++result.draws;
    }

    if (result.games > 0) {
        const double n = static_cast<double>(result.games);
        const double successes = static_cast<double>(result.a_wins) + 0.5 * static_cast<double>(result.draws);
        result.score_rate = successes / n;

        // Wilson 下限
        const double z2 = kZ95 * kZ95;
        const double p = result.score_rate;
        const double center = p + z2 / (2.0 * n);
        const double margin = kZ95 * std::sqrt(p * (1.0 - p) / n + z2 / (4.0 * n * n));
        result.wilson_lower = (center - margin) / (1.0 + z2 / n);
    }
    if (a_moves > 0) {
        result.avg_move_micros_a = a_micros / static_cast<double>(a_moves);
    }
    return result;
}

/*
{
  "責務": { "passes_strength_gate": "対戦成績が強さゲート（十分な局数と 95% 下限が 0.5 超）を満たすかを判定する（#325）" },
  "引数": {
    "result": "学習済み候補と固定基準の対戦成績",
    "min_games": "必要な最小対局数"
  },
  "戻り値": { "bool": "局数が足り、得点率の 95% Wilson 下限が 0.5 を超えれば真" }
}
*/
bool passes_strength_gate(const MatchResult& result, std::size_t min_games) {
    return result.games >= min_games && result.wilson_lower > 0.5;
}

}  // namespace kadoka::othello::misere
