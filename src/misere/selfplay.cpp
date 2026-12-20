#include "misere/selfplay.hpp"

#include <stdexcept>
#include <utility>

#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/board_size.hpp"
#include "misere/features.hpp"

namespace kadoka::othello::misere {
namespace {

/*
{
  "責務": { "snapshot_cells": "盤面のマスを行優先の列にする" },
  "引数": { "board": "対象の盤面" },
  "戻り値": { "vector": "マスの並び（行優先）" }
}
*/
std::vector<Cell> snapshot_cells(const Board& board) {
    std::vector<Cell> cells;
    cells.reserve(board.size() * board.size());
    for (std::size_t r = 0; r < board.size(); ++r) {
        for (std::size_t c = 0; c < board.size(); ++c) {
            cells.push_back(board.at(Position{r, c}));
        }
    }
    return cells;
}

/*
{
  "責務": { "choose_move": "方策に従って合法手から 1 手を選ぶ" },
  "処理": [
    "Random は合法手から乱数で一様に選ぶ",
    "BaselineGreedy は各子局面を固定基準で評価し、最大の手を選ぶ（同点は並び順で先のもの）"
  ],
  "引数": {
    "board": "現在の盤面",
    "side": "手番側",
    "moves": "合法手（空でないこと）",
    "policy": "使う方策",
    "rng": "乱数源（Random の時のみ消費する）"
  },
  "戻り値": { "Position": "選んだ着手" },
  "エラー": { "invalid_argument": "合法手が空の時" }
}
*/
Position choose_move(
    const Board& board,
    Player side,
    const std::vector<Position>& moves,
    SelfPlayPolicy policy,
    DeterministicRng& rng) {
    if (moves.empty()) {
        throw std::invalid_argument("choose_move requires at least one legal move");
    }
    if (policy == SelfPlayPolicy::Random) {
        return moves[rng.index(moves.size())];
    }

    const PhaseWeights weights = baseline_weights();
    Position best = moves.front();
    double best_value = 0.0;
    for (std::size_t i = 0; i < moves.size(); ++i) {
        Board child = board;
        rules::apply_move(child, moves[i], side);
        const double value = evaluate_linear(weights, child, side);
        if (i == 0 || value > best_value) {
            best = moves[i];
            best_value = value;
        }
    }
    return best;
}

}  // namespace

/*
{
  "責務": { "DeterministicRng": "処理系に依存しない SplitMix64 の乱数。同じ seed なら同じ列を返す（#320）" },
  "処理": ["seed をそのまま内部状態にする"],
  "引数": { "seed": "乱数の seed" }
}
*/
DeterministicRng::DeterministicRng(std::uint64_t seed) noexcept
    : state_(seed) {}

/*
{
  "責務": { "next": "次の 64 bit 乱数を返す（SplitMix64）" },
  "処理": ["内部状態を黄金比の定数で進め、混合関数で撹拌して返す"],
  "副作用": "内部状態を進める",
  "戻り値": { "uint64_t": "乱数" }
}
*/
std::uint64_t DeterministicRng::next() noexcept {
    state_ += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state_;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "index": "0 以上 n 未満の添字を返す（剰余による、処理系に依存しない実装）" },
  "引数": { "n": "選択肢の数（1 以上）" },
  "戻り値": { "size_t": "添字" },
  "エラー": { "invalid_argument": "n が 0 の時" }
}
*/
std::size_t DeterministicRng::index(std::size_t n) {
    if (n == 0) {
        throw std::invalid_argument("DeterministicRng::index requires n >= 1");
    }
    return static_cast<std::size_t>(next() % static_cast<std::uint64_t>(n));
}

/*
{
  "責務": { "play_misere_game": "負けオセロの 1 局を、指定した方策と seed で最後まで自己対戦する（#320）" },
  "処理": [
    "規則は負けオセロ（Misere）の Game を使い、標準規則の状態には触れない",
    "手番ごとに合法手を列挙し、方策で手を選ぶ。合法手が無ければ強制パスとして記録する",
    "行動直前の局面を記録し、終局後に結果と出所を付ける"
  ],
  "引数": {
    "board_size": "盤面の一辺",
    "seed": "この局の乱数 seed",
    "policy_black": "黒の方策",
    "policy_white": "白の方策",
    "game_index": "生成の中で何局目か"
  },
  "戻り値": { "MisereGameRecord": "1 局の記録" },
  "エラー": { "invalid_argument": "盤面サイズが不正な時" }
}
*/
MisereGameRecord play_misere_game(
    std::size_t board_size,
    std::uint64_t seed,
    SelfPlayPolicy policy_black,
    SelfPlayPolicy policy_white,
    std::size_t game_index) {
    const RulesetIdentity rules{GameVariant::Misere, 1};
    Game game(board_size, rules);
    DeterministicRng rng(seed);

    MisereGameRecord record;
    record.provenance = Provenance{seed, policy_black, board_size, rules.rules_version, game_index};

    // 無限ループ防止の上限（同一局で手数がマス数を超えることは無い）
    const std::size_t guard_limit = square_cell_count(board_size) * 4 + 8;
    while (game.status() == GameStatus::Playing) {
        if (record.positions.size() > guard_limit) {
            throw std::logic_error("misere self-play exceeded the ply guard");
        }
        const Player side = game.current_player();
        const SelfPlayPolicy policy = side == Player::Black ? policy_black : policy_white;
        const auto moves = game.legal_moves();

        PositionSample sample;
        sample.cells = snapshot_cells(game.board());
        sample.side_to_move = side;
        sample.ply = game.ply();

        if (moves.empty()) {
            sample.pass_forced = true;
            record.positions.push_back(std::move(sample));
            ++record.pass_count;
            if (!game.pass()) {
                throw std::logic_error("misere self-play failed to pass");
            }
            continue;
        }

        const Position action = choose_move(game.board(), side, moves, policy, rng);
        sample.action = action;
        record.positions.push_back(std::move(sample));
        if (!game.play(action)) {
            throw std::logic_error("misere self-play produced an illegal move");
        }
    }

    const auto result = game.result();
    if (!result.has_value()) {
        throw std::logic_error("misere self-play finished without a result");
    }
    record.result = *result;
    return record;
}

/*
{
  "責務": { "generate_misere_games": "設定どおりに複数局の自己対戦記録を生成する（#320）" },
  "処理": ["局 i の seed を base_seed + i として play_misere_game を順に呼ぶ"],
  "引数": { "config": "生成条件" },
  "戻り値": { "vector": "局ごとの記録（生成順）" }
}
*/
std::vector<MisereGameRecord> generate_misere_games(const SelfPlayConfig& config) {
    std::vector<MisereGameRecord> records;
    records.reserve(config.games);
    for (std::size_t i = 0; i < config.games; ++i) {
        records.push_back(play_misere_game(
            config.board_size,
            config.base_seed + static_cast<std::uint64_t>(i),
            config.policy_black,
            config.policy_white,
            i));
    }
    return records;
}

/*
{
  "責務": { "build_training_samples": "1 局の記録から、各局面の学習用サンプルを作る（#320）" },
  "処理": [
    "各局面について、その手番側から見た最終 WDL を決める（負けオセロなので石数の少ない側が勝ち）",
    "（相手の石数 − 手番側の石数）を総マス数で割った値を disc_diff_target とする",
    "パスで強制された局面も手番側視点でサンプルに含める"
  ],
  "引数": { "record": "1 局の記録" },
  "戻り値": { "vector": "学習用サンプル（局面順）" }
}
*/
std::vector<TrainingSample> build_training_samples(const MisereGameRecord& record) {
    std::vector<TrainingSample> samples;
    samples.reserve(record.positions.size());

    const double cells = static_cast<double>(record.provenance.board_size * record.provenance.board_size);

    for (const PositionSample& position : record.positions) {
        const bool black_to_move = position.side_to_move == Player::Black;
        const double own = static_cast<double>(black_to_move ? record.result.black_discs : record.result.white_discs);
        const double other = static_cast<double>(black_to_move ? record.result.white_discs : record.result.black_discs);

        const Winner own_win = black_to_move ? Winner::Black : Winner::White;
        int wdl = 0;
        if (record.result.winner != Winner::Draw) {
            wdl = record.result.winner == own_win ? 1 : -1;
        }

        TrainingSample sample;
        sample.cells = position.cells;
        sample.side_to_move = position.side_to_move;
        sample.wdl = wdl;
        sample.disc_diff_target = (other - own) / cells;
        sample.ply = position.ply;
        samples.push_back(std::move(sample));
    }
    return samples;
}

}  // namespace kadoka::othello::misere
