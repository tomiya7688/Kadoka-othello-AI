#include "kadoka_othello/playout.hpp"

#include <vector>

#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::playout {
namespace {

/*
{
  "責務": { "disc_diff_for_root": "終局の石差を視点側の符号へ直す" },
  "処理": ["視点が黒なら黒白差、白なら白黒差を返す"],
  "引数": { "result": "終局結果", "root": "視点となる手番" },
  "戻り値": { "int64": "視点側から見た石差" }
}
*/
std::int64_t disc_diff_for_root(const GameResult& result, Player root) noexcept {
    const auto black = static_cast<std::int64_t>(result.black_discs);
    const auto white = static_cast<std::int64_t>(result.white_discs);
    return root == Player::Black ? black - white : white - black;
}

/*
{
  "責務": { "RootOutcome": "終局結果が視点側にとって勝ち・負け・引き分けのどれかを表す" }
}
*/
enum class RootOutcome { Win, Loss, Draw };

/*
{
  "責務": { "outcome_for_root": "終局結果を視点側の勝敗へ直す。勝者は石数と規則から決め直す" },
  "処理": ["decide_winner で勝者を決め、引き分けか、視点側の勝ちか負けかを返す"],
  "引数": { "result": "終局結果", "root": "視点となる手番", "variant": "勝敗規則" },
  "戻り値": { "RootOutcome": "視点側の結果" }
}
*/
RootOutcome outcome_for_root(const GameResult& result, Player root, GameVariant variant) noexcept {
    const Winner winner = decide_winner(result.black_discs, result.white_discs, variant);
    if (winner == Winner::Draw) return RootOutcome::Draw;
    const bool root_is_black = root == Player::Black;
    const bool black_won = winner == Winner::Black;
    return black_won == root_is_black ? RootOutcome::Win : RootOutcome::Loss;
}

}  // namespace

/*
{
  "責務": { "PlayoutStats::win_rate": "視点側の勝率（引き分けは 0.5 勝）を返す" },
  "処理": ["(wins + draws / 2) / playouts を返す", "playouts が 0 の時は 0 を返す"],
  "戻り値": { "double": "0 以上 1 以下の勝率" }
}
*/
double PlayoutStats::win_rate() const noexcept {
    if (playouts == 0) return 0.0;
    const double points = static_cast<double>(wins) + 0.5 * static_cast<double>(draws);
    return points / static_cast<double>(playouts);
}

/*
{
  "責務": { "PlayoutStats::mean_disc_diff": "視点側から見た平均終局石差を返す" },
  "処理": ["disc_diff_sum を playouts で割る", "playouts が 0 の時は 0 を返す"],
  "戻り値": { "double": "平均終局石差" }
}
*/
double PlayoutStats::mean_disc_diff() const noexcept {
    if (playouts == 0) return 0.0;
    return static_cast<double>(disc_diff_sum) / static_cast<double>(playouts);
}

/*
{
  "責務": { "record_playout": "1回の playout の終局結果を、視点側の成績へ加算する（#139）" },
  "処理": [
    "勝敗は decide_winner で決め、視点側の勝ち・負け・引き分けを数える",
    "石差は視点側から見た符号で disc_diff_sum へ加える",
    "playouts を1増やす"
  ],
  "引数": {
    "stats": "加算先の成績",
    "result": "playout の終局結果（石数と勝者）",
    "root": "成績の視点となる手番",
    "variant": "勝敗規則の種類"
  },
  "副作用": "stats を更新する",
  "補足": ["勝者の判定は GameResult.winner を使わず、石数と規則から再判定する"]
}
*/
void record_playout(
    PlayoutStats& stats,
    const GameResult& result,
    Player root,
    GameVariant variant) noexcept {
    switch (outcome_for_root(result, root, variant)) {
        case RootOutcome::Win:
            ++stats.wins;
            break;
        case RootOutcome::Loss:
            ++stats.losses;
            break;
        case RootOutcome::Draw:
            ++stats.draws;
            break;
    }
    stats.disc_diff_sum += disc_diff_for_root(result, root);
    ++stats.playouts;
}

/*
{
  "責務": { "run_random_playout": "盤面を複製し、両者が合法手を持たなくなるまで一様ランダムに手を打って終局させる（#139）" },
  "処理": [
    "現在の手番に合法手があれば、その中から一様ランダムに1手選んで打つ",
    "合法手が無ければパスし、相手番へ移る",
    "両者が続けてパスした時、または盤が埋まった時に終局とする",
    "終局時の石数と decide_winner による勝者を返す"
  ],
  "引数": {
    "board": "playout の出発局面（呼び出し側の盤面は変更しない）",
    "to_move": "出発局面の手番",
    "variant": "勝敗規則の種類",
    "rng": "乱数源。同じ状態から同じ seed なら同じ終局になる"
  },
  "戻り値": { "GameResult": "終局時の黒白の石数と勝者" },
  "副作用": "rng の内部状態を進める。盤面の複製を1つ作る",
  "補足": ["合法手の生成と着手は rules の共通実装を使い、評価関数や定石は使わない"]
}
*/
GameResult run_random_playout(
    const Board& board,
    Player to_move,
    GameVariant variant,
    std::mt19937_64& rng) {
    Board work = board;
    Player turn = to_move;
    // 直前の手番がパスしたかどうか。続けてパスした時に終局とする
    bool previous_passed = false;
    std::vector<Position> moves;

    while (true) {
        moves = rules::legal_moves(work, turn);
        if (moves.empty()) {
            if (previous_passed) break;
            previous_passed = true;
            turn = opponent(turn);
            continue;
        }
        previous_passed = false;

        // 合法手から一様に1手選ぶ（剰余を使うと偏るため、分布の関数に任せる）
        std::uniform_int_distribution<std::size_t> pick(0, moves.size() - 1);
        const Position chosen = moves[pick(rng)];
        rules::apply_move(work, chosen, turn);
        turn = opponent(turn);
    }

    GameResult result;
    result.black_discs = work.count(Cell::Black);
    result.white_discs = work.count(Cell::White);
    result.winner = decide_winner(result.black_discs, result.white_discs, variant);
    return result;
}

}  // namespace kadoka::othello::playout
